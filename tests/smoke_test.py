"""Smoke test: verify build artifact, source layout and regression guards.

Run: python tests/smoke_test.py [path-to-exe]
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

SRC_FILES = [
    "src/main.c",
    "src/globals.c",
    "src/config.c",
    "src/gui.c",
    "src/system_ops.c",
    "src/guard.c",
    "src/logfile.c",
    "src/ipc.c",
    "src/hotkey.c",
    "src/selftest.c",
]
HEADER_FILES = [
    "include/common.h",
    "include/config.h",
    "include/gui.h",
    "include/resource.h",
    "include/system_ops.h",
    "include/guard.h",
    "include/logfile.h",
    "include/ipc.h",
    "include/hotkey.h",
    "include/selftest.h",
]


def check(cond, msg):
    print(("PASS" if cond else "FAIL") + f": {msg}")
    return cond


def read(rel):
    with open(os.path.join(ROOT, rel), encoding="utf-8", errors="ignore") as f:
        return f.read()


def strip_code(src):
    """Remove comments and string/char literals so brace counting is reliable."""
    out = []
    i, n = 0, len(src)
    while i < n:
        c = src[i]
        if c == "/" and i + 1 < n and src[i + 1] == "/":
            j = src.find("\n", i)
            i = n if j < 0 else j
        elif c == "/" and i + 1 < n and src[i + 1] == "*":
            j = src.find("*/", i + 2)
            i = n if j < 0 else j + 2
        elif c in "\"'":
            quote = c
            i += 1
            while i < n:
                if src[i] == "\\":
                    i += 2
                    continue
                if src[i] == quote:
                    i += 1
                    break
                i += 1
        else:
            out.append(c)
            i += 1
    return "".join(out)


def main():
    ok = True

    for rel in ["CMakeLists.txt", "README.md", "LICENSE", "resources/resource.rc"] + SRC_FILES + HEADER_FILES:
        ok &= check(os.path.isfile(os.path.join(ROOT, rel)), f"exists {rel}")

    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build", "Release", "ShutdownTray.exe")
    if os.path.isfile(exe):
        ok &= check(os.path.getsize(exe) > 0, f"exe non-empty ({exe})")
    else:
        print(f"SKIP: exe not found at {exe} (build first)")

    sources = {rel: read(rel) for rel in SRC_FILES}
    headers = {rel: read(rel) for rel in HEADER_FILES}
    gui = sources["src/gui.c"]
    main_c = sources["src/main.c"]
    ops = sources["src/system_ops.c"]
    globals_c = sources["src/globals.c"]
    resource_h = headers["include/resource.h"]
    resource_rc = read("resources/resource.rc")

    # --- 结构与语法健全性 ---
    for rel, text in list(sources.items()) + list(headers.items()):
        code = strip_code(text)
        ok &= check(code.count("{") == code.count("}"), f"braces balanced {rel}")
        ok &= check(code.count("(") == code.count(")"), f"parens balanced {rel}")

    # --- 全局状态收敛 ---
    leftover = re.findall(r"\b(?:g_config|g_hMainWindow|g_hHiddenWindow|g_hMutex|g_nid|g_is_shutdown_pending)\b",
                          "".join(sources.values()))
    ok &= check(not leftover, "all mutable globals folded into g_app")
    ok &= check("AppContext g_app" in globals_c, "single AppContext instance defined in globals.c")

    # --- 本地化：界面文案全部来自字符串表 ---
    cjk = []
    for rel, text in sources.items():
        for num, line in enumerate(text.splitlines(), 1):
            for m in re.finditer(r'L"([^"]*)"', line):
                if any(ord(ch) > 127 for ch in m.group(1)):
                    cjk.append(f"{rel}:{num}")
    ok &= check(not cjk, f"no hard-coded CJK UI literals in src ({', '.join(cjk[:5])})")

    ids_defined = set(re.findall(r"#define\s+(IDS_\w+)", resource_h))
    ids_in_rc = set(re.findall(r'^\s*(IDS_\w+)\s+"', resource_rc, re.M))
    ids_used = set()
    for text in sources.values():
        ids_used |= set(re.findall(r"\b(IDS_\w+)\b", text))
    ok &= check(not (ids_used - ids_defined), "every used IDS_* is declared in resource.h")
    ok &= check(not (ids_defined - ids_in_rc), "every declared IDS_* has a STRINGTABLE entry")
    ok &= check(not (ids_defined - ids_used), "no unused string IDs (dead resources)")

    # IDC_ARROW 等是 Windows 自带的光标 ID，不属于本项目的控件命名空间
    WIN32_SYSTEM_IDS = {
        "IDC_ARROW", "IDC_IBEAM", "IDC_WAIT", "IDC_CROSS", "IDC_UPARROW",
        "IDC_SIZEALL", "IDC_SIZENWSE", "IDC_SIZENESW", "IDC_SIZEWE", "IDC_SIZENS",
        "IDC_HAND", "IDC_APPSTARTING", "IDC_NO", "IDC_HELP",
    }
    ctrl_ids = set(re.findall(r"#define\s+(\w+)\s+\d+", resource_h))
    ctrl_used = set()
    for text in list(sources.values()) + list(headers.values()):
        ctrl_used |= set(re.findall(r"\b(ID[CMT]_\w+)\b", text))
    ctrl_used -= WIN32_SYSTEM_IDS
    ok &= check(not (ctrl_used - ctrl_ids), "every control/timer ID is declared in resource.h")

    # --- 回归守卫 ---
    ok &= check("cmdLine[MAX_PATH + 64]" in ops, "shutdown cmdLine buffer enlarged")
    ok &= check("GetSystemDirectoryW" in ops, "shutdown.exe resolved from system directory")
    ok &= check("Local\\\\ShutdownAssistantMutex" in globals_c, "mutex uses Local\\ namespace")
    ok &= check("current_total_seconds >= scheduled_total_seconds" in gui,
                "timed trigger uses >= (no 60s window)")
    ok &= check("MOVEFILE_REPLACE_EXISTING" in sources["src/config.c"], "config saved atomically")
    ok &= check("!g_app.hAppFontIsStock" in gui, "stock font is not deleted")
    ok &= check("ShowResMessage" in main_c, "fatal errors routed through resource strings")

    # --- 1.1.0 新功能守卫 ---
    guard_c = sources["src/guard.c"]
    log_c = sources["src/logfile.c"]
    ok &= check("CheckGuards" in guard_c and "IsForegroundFullscreen" in guard_c,
                "guard module checks fullscreen/process/battery")
    ok &= check("CreateToolhelp32Snapshot" in guard_c, "process guard enumerates processes")
    ok &= check("AutoTriggerAllowed" in gui, "auto triggers are gated by guards")
    ok &= check(gui.count("AutoTriggerAllowed(IDS_") >= 3, "all three auto triggers are guarded")
    ok &= check("RunActionManually" in gui and "CheckGuards" not in gui.split("RunActionManually")[1][:400],
                "manual action bypasses guards")
    ok &= check("LogInfo" in log_c and "LogWarn" in log_c and "LogError" in log_c, "log levels implemented")
    ok &= check("LOG_MAX_BYTES" in log_c, "log rotates by size")
    ok &= check("EnterCriticalSection" in log_c, "log writes are serialized")
    ok &= check("OnShutdownCountdownElapsed" in ops, "countdown end handled locally for logoff/sleep")
    ok &= check("SetSuspendState" in ops and "ExitWindowsEx" in ops, "logoff/sleep actions implemented")

    # --- 可自定义唤出热键（v1.4.0）---
    hk = sources["src/hotkey.c"]
    ok &= check("RegisterHotKey" in hk and "UnregisterHotKey" in hk, "hotkey register/unregister implemented")
    ok &= check("MOD_NOREPEAT" in hk, "hotkey uses MOD_NOREPEAT (no auto-repeat spam)")
    ok &= check("mods == 0" in hk or "mods == 0 ||" in hk,
                "hotkey refuses combinations without modifier (would swallow plain keys)")
    ok &= check("GetKeyState(VK_CONTROL)" in gui, "hotkey capture reads live modifier state")
    ok &= check("VirtualKeyFromKeyMessage" in hk, "captured key validated for usability")
    ok &= check("g_app.config.hotkey_modifiers = oldMods" in gui,
                "failed registration rolls back to previous hotkey")
    ok &= check("enable_hotkey" in sources["src/config.c"] and "HotkeyVk" in sources["src/config.c"],
                "hotkey persisted in config")
    ok &= check("RegisterHotKey(hWnd, ID_HOTKEY_SHOW_MAIN" not in gui
                and "MOD_CONTROL | MOD_ALT, 'Q'" not in gui,
                "no hard-coded hotkey registration left in gui.c")
    ok &= check("ApplyHotkeyFromConfig(hWnd)" in gui, "hotkey applied from config at window creation")
    # 热键语义：切换显隐，且提示文案必须按当前组合动态生成
    ok &= check("IsWindowVisible(hWnd) && !IsIconic(hWnd)" in gui,
                "hotkey toggles visibility (show when hidden, hide when shown)")
    ok &= check("IDS_FMT_MSG_MINIMIZED_HOTKEY" in gui and "FormatHotkey" in gui,
                "minimize hint renders the actual configured hotkey, not a hard-coded one")

    # --- 内置自检（v1.5.0）---
    st = sources["src/selftest.c"]
    ok &= check("RunSelfTest" in st and "TestConfigRoundTrip" in st, "selftest covers config round-trip")
    ok &= check("TestMinimizeHint" in st, "selftest covers hotkey-dependent minimize hint")
    ok &= check("TestHotkeyFormatting" in st and "FormatHotkey" in st, "selftest covers hotkey formatting")
    ok &= check("AttachConsole" in st, "selftest attaches to parent console (otherwise CI sees no output)")
    ok &= check("--selftest" in main_c, "selftest reachable from command line")
    ok &= check(main_c.index("--selftest") < main_c.index("TryDispatchCommandLine"),
                "selftest runs before single-instance forwarding")
    # --- 双击目录里的 exe 唤出主界面（v1.5.2）---
    ok &= check("AllowSetForegroundWindow" in sources["src/ipc.c"],
                "new instance grants foreground rights to the running instance "
                "(otherwise the window opens behind everything)")
    ok &= check("ShowMainWindowFromTray" in gui and "ShowMainWindowFromTray" in headers["include/gui.h"],
                "single show path used by tray / hotkey / IPC")
    ok &= check(gui.count("ShowMainWindowFromTray()") >= 2,
                "tray click and tray menu both use the shared show path")
    ok &= check("HWND_TOPMOST" in gui and "HWND_NOTOPMOST" in gui,
                "show path re-asserts foreground without leaving the window always-on-top")
    ok &= check("g_app.nid.hWnd = g_app.hHiddenWindow" in gui,
                "tray callback is hosted by the always-alive hidden window")
    ok &= check("SendIpcCommand(IPC_CMD_SHOW)" in sources["src/ipc.c"],
                "double-click with no switch forwards a show command")

    # --- 托盘/隐藏界面联动（v1.5.3）---
    ok &= check("wmId == IDC_CHK_SHOW_TRAY_ICON" in gui,
                "tray-hide conflict is directional (only blocks losing the last entry)")
    ok &= check("HasAlternativeEntryAfterHiding" in gui,
                "hide-at-startup decision counts the hotkey as a valid entry")
    ok &= check("g_app.hotkey_registered" in gui.split("HasAlternativeEntryAfterHiding")[1][:300],
                "hotkey registration state is part of the entry check")
    ok &= check(gui.count("HasAlternativeEntryAfterHiding()") >= 2,
                "entry check used both on save and on the post-save fallback")
    ok &= check("IDS_MSG_HIDE_NEEDS_TRAY" in gui and "IDS_MSG_HIDE_NEEDS_TRAY" in resource_rc,
                "user is told why the hide box cannot be checked")

    # --- 日志开关（v1.5.1）---
    cfg = sources["src/config.c"]
    ok &= check("enable_log" in cfg and "EnableLog" in cfg, "log switch persisted in config")
    ok &= check("LOG_ENABLED_DEFAULT" in cfg and "g_app.config.enable_log = LOG_ENABLED_DEFAULT" in cfg,
                "log switch defaults to off on first run")
    ok &= check("SetLogEnabled(g_app.config.enable_log)" in main_c,
                "log switch applied at startup")
    ok &= check(main_c.index("SetLogEnabled(") > main_c.index("InitLog("),
                "log switch set after InitLog positioned the path")
    ok &= check("SetLogEnabled(g_app.config.enable_log)" in gui,
                "log switch applied immediately on save")
    ok &= check("!s_logEnabled" in log_c, "log writes are gated by the switch")
    ok &= check("IsLogEnabled" in gui, "log viewer distinguishes disabled from empty")
    ok &= check("IDC_CHK_ENABLE_LOG" in gui and "IDC_CHK_ENABLE_LOG" in headers["include/resource.h"],
                "log checkbox exists in UI")
    ok &= check("TestLogSwitch" in st, "selftest covers the log switch")

    for wf in [".github/workflows/build.yml", ".github/workflows/release.yml"]:
        wtxt = read(wf)
        ok &= check("--selftest" in wtxt, f"{wf} runs selftest")

    # --- 托盘 / 隐藏界面 联动（v1.3.1 回归）---
    # 旧实现：取消托盘时直接把勾选改回 CHECKED，用户感觉“点不动”
    ok &= check("g_app.config.show_tray_icon = TRUE;\n                        SyncTray"
                not in gui, "cancelling tray icon is not overridden back to checked")
    ok &= check("g_app.config.hide_main_window = FALSE;" in gui,
                "tray/hide conflict resolves by clearing hide-on-startup instead")
    ok &= check("case IDC_CHK_SHOW_TRAY_ICON:" in gui and "case IDC_CHK_HIDE_MAIN_WINDOW:" in gui,
                "checkbox clicks trigger immediate mutual-exclusion in the UI")
    ok &= check("SyncTrayAndHideCheckboxes" in gui,
                "checkbox state synced from config via a single helper")

    # --- 配置位置（便携式：与主程序同目录，单一来源）---
    ok &= check("LOCALAPPDATA" not in main_c, "config path does not depend on %LOCALAPPDATA%")
    ok &= check("exeDir, CONFIG_FILE_BASE_NAME" in main_c,
                "config lives next to the executable")
    ok &= check("CopyFileW" not in main_c.split("DetermineConfigPath")[1][:400],
                "no silent migration between two locations")
    ok &= check("CONFIG_FILE_BASE_NAME = L\"config.ini\"" in globals_c,
                "config file name is config.ini")

    # --- SaveConfig 正确性（v1.2.2 回归）---
    cfg = sources["src/config.c"]
    ok &= check("WritePrivateProfileStringW(NULL, NULL, NULL" not in cfg,
                "SaveConfig does not treat the cache-flush overload as failure")
    ok &= check("fwprintf" in cfg and "ccs=UTF-16LE" in cfg, "config written as UTF-16LE text directly")
    ok &= check("fflush" in cfg and "fclose" in cfg, "SaveConfig checks fflush/fclose errors")
    ok &= check("MOVEFILE_REPLACE_EXISTING" in cfg, "config replaced atomically")
    ok &= check("SetLastError(ERROR_SUCCESS)" in cfg and "SetLastError(ERROR_" in cfg,
                "SaveConfig reports a real error code")
    ok &= check("RememberConfigTimestamp" in cfg, "timestamp refreshed after save (no reload loop)")

    # --- 资源编码（防止中文资源表变成乱码）---
    rc_raw = open(os.path.join(ROOT, "resources", "resource.rc"), "rb").read()
    ok &= check(rc_raw.startswith(b"\xef\xbb\xbf"),
                "resource.rc starts with UTF-8 BOM (rc.exe needs it for CJK literals)")
    ok &= check(b"#pragma code_page(65001)" in rc_raw,
                "resource.rc declares code_page(65001) before any string literal")
    bom_idx = rc_raw.find(b"\xef\xbb\xbf")
    pragma_idx = rc_raw.find(b"#pragma code_page(65001)")
    first_str_idx = rc_raw.find(b'STRINGTABLE')
    ok &= check(0 <= pragma_idx < first_str_idx,
                "code_page pragma appears before STRINGTABLE")
    # 所有 .rc/.c/.h 都应是合法 UTF-8（混合编码是乱码的常见来源）
    for rel in ["resources/resource.rc", "CMakeLists.txt"] + SRC_FILES + HEADER_FILES:
        raw = open(os.path.join(ROOT, rel), "rb").read()
        try:
            raw.decode("utf-8")
            decode_ok = True
        except UnicodeDecodeError:
            decode_ok = False
        ok &= check(decode_ok, f"{rel} is valid UTF-8")
    cmake_txt = read("CMakeLists.txt")
    ok &= check('"/utf-8"' in cmake_txt, "MSVC compiles sources as UTF-8")

    # --- 1.2.0 热重载与单实例 IPC ---
    ipc_c = sources["src/ipc.c"]
    ok &= check("WM_COPYDATA" in ipc_c and "SendMessageTimeoutW" in ipc_c, "IPC uses WM_COPYDATA with timeout")
    ok &= check("IPC_MAGIC" in ipc_c, "IPC payload is validated by magic")
    ok &= check("WM_COPYDATA" in gui, "hidden window handles WM_COPYDATA")
    ok &= check("TryDispatchCommandLine" in main_c, "command line dispatched to running instance")
    ok &= check("--cancel" in ipc_c and "--quit" in ipc_c and "--reload" in ipc_c, "IPC command switches mapped")
    ok &= check("IsConfigChangedOnDisk" in sources["src/config.c"], "config timestamp tracking implemented")
    ok &= check("RememberConfigTimestamp" in sources["src/config.c"], "config timestamp refreshed after save")
    ok &= check("IDT_TIMER_WATCH_CONFIG" in gui, "config watcher timer wired")
    ok &= check("ReloadConfigFromDisk" in gui and "ReloadConfigFromDisk" in ipc_c, "hot reload reachable via IPC")

    # --- 工程化守卫 ---
    for rel in ["scripts/sign.ps1", "scripts/sign.sh", "scripts/bump-version.py",
                "tests/verify_resources.py",
                ".github/workflows/build.yml", ".github/workflows/release.yml", ".gitignore"]:
        ok &= check(os.path.isfile(os.path.join(ROOT, rel)), f"exists {rel}")
    sign_ps1 = read("scripts/sign.ps1")
    ok &= check("signtool" in sign_ps1 and "SHA256" in sign_ps1, "sign script uses SHA256 signtool")
    # 版本号随发布变更，这里只校验 VERSIONINFO 结构完整，具体数字由 bump-version.py 维护
    ok &= check("VS_VERSION_INFO VERSIONINFO" in resource_rc and "FILEVERSION" in resource_rc
                and "PRODUCTVERSION" in resource_rc, "version resource embedded")
    cmake = read("CMakeLists.txt")
    m_cmake = re.search(r"project\(ShutdownAssistant VERSION ([\d.]+)", cmake)
    m_rc = re.search(r"FILEVERSION\s+(\d+),(\d+),(\d+),(\d+)", resource_rc)
    if m_cmake and m_rc:
        expected = m_cmake.group(1).split(".")
        actual = [m_rc.group(1), m_rc.group(2), m_rc.group(3)]
        ok &= check(expected == actual, f"version in sync (CMake {m_cmake.group(1)} vs rc {'.'.join(actual)})")
        ok &= check(m_cmake.group(1) in resource_rc, "version string appears in STRINGTABLE")

    print("RESULT:", "OK" if ok else "FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
