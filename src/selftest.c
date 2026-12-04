#include "../include/selftest.h"
#include "../include/config.h"
#include "../include/gui.h"
#include "../include/hotkey.h"
#include "../include/logfile.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

static int s_pass = 0;
static int s_fail = 0;

static void Report(const char* fmt, ...);
static void ConsoleWrite(const char* text);

static void Check(BOOL cond, const char* name) {
    if (cond) {
        s_pass++;
        Report("PASS: %s\n", name);
    } else {
        s_fail++;
        Report("FAIL: %s\n", name);
        // GitHub Actions 注解，便于在 PR 页面直接看到失败项
        char note[256];
        _snprintf_s(note, sizeof(note), _TRUNCATE, "::error::selftest failed: %s\n", name);
        ConsoleWrite(note);
    }
}

// 子串包含判断（宽字符）
static BOOL Contains(const WCHAR* haystack, const WCHAR* needle) {
    return haystack && needle && wcsstr(haystack, needle) != NULL;
}

// --- 各测试组 ---

static void TestHotkeyFormatting(void) {
    WCHAR buf[64];

    FormatHotkey(MOD_CONTROL | MOD_ALT, 'Q', buf, ARRAYSIZE(buf));
    Check(wcscmp(buf, L"Ctrl+Alt+Q") == 0, "FormatHotkey Ctrl+Alt+Q");

    FormatHotkey(MOD_CONTROL | MOD_ALT, 'C', buf, ARRAYSIZE(buf));
    Check(wcscmp(buf, L"Ctrl+Alt+C") == 0, "FormatHotkey Ctrl+Alt+C");

    FormatHotkey(MOD_WIN | MOD_SHIFT, VK_F5, buf, ARRAYSIZE(buf));
    Check(wcscmp(buf, L"Win+Shift+F5") == 0, "FormatHotkey Win+Shift+F5");

    FormatHotkey(MOD_CONTROL | MOD_ALT | MOD_SHIFT, VK_F12, buf, ARRAYSIZE(buf));
    Check(wcscmp(buf, L"Ctrl+Alt+Shift+F12") == 0, "FormatHotkey three modifiers");

    // 修饰键顺序必须稳定（Ctrl/Alt/Shift/Win），否则提示文案会随位序抖动
    FormatHotkey(MOD_SHIFT | MOD_ALT | MOD_CONTROL, 'X', buf, ARRAYSIZE(buf));
    Check(wcscmp(buf, L"Ctrl+Alt+Shift+X") == 0, "FormatHotkey modifier order is stable");
}

static void TestKeyFiltering(void) {
    Check(IsModifierKey(VK_CONTROL) && IsModifierKey(VK_LWIN) && IsModifierKey(VK_RSHIFT),
          "IsModifierKey recognizes Ctrl/Win/Shift");
    Check(!IsModifierKey('A') && !IsModifierKey(VK_F5), "IsModifierKey rejects normal keys");

    // 纯修饰键、Esc 不能作为热键主键
    Check(VirtualKeyFromKeyMessage(VK_CONTROL) == 0, "VirtualKey rejects bare Ctrl");
    Check(VirtualKeyFromKeyMessage(VK_LWIN) == 0, "VirtualKey rejects bare Win");
    Check(VirtualKeyFromKeyMessage(VK_ESCAPE) == 0, "VirtualKey rejects Esc (used to cancel capture)");
    Check(VirtualKeyFromKeyMessage('Q') == 'Q', "VirtualKey accepts Q");
    Check(VirtualKeyFromKeyMessage(VK_F9) == VK_F9, "VirtualKey accepts F9");
}

static void TestMinimizeHint(void) {
    WCHAR buf[512];

    // 场景 1：热键启用且注册成功 -> 提示里必须出现当前组合
    g_app.config.enable_hotkey = TRUE;
    g_app.config.hotkey_modifiers = MOD_CONTROL | MOD_ALT;
    g_app.config.hotkey_vk = 'C';
    g_app.hotkey_registered = TRUE;
    BuildMinimizeHint(buf, ARRAYSIZE(buf));
    Check(Contains(buf, L"Ctrl+Alt+C"), "minimize hint shows the configured hotkey");
    Check(!Contains(buf, L"Ctrl+Alt+Q"), "minimize hint does not leak the old default");

    // 场景 2：热键被用户关闭 -> 不得提及任何快捷键
    g_app.config.enable_hotkey = FALSE;
    g_app.hotkey_registered = FALSE;
    BuildMinimizeHint(buf, ARRAYSIZE(buf));
    Check(buf[0] != L'\0', "minimize hint is non-empty when hotkey disabled");
    Check(!Contains(buf, L"Ctrl+"), "minimize hint omits hotkey when disabled");

    // 场景 3：配置说启用但实际注册失败（组合被占用）-> 同样不得误导用户
    g_app.config.enable_hotkey = TRUE;
    g_app.hotkey_registered = FALSE;
    BuildMinimizeHint(buf, ARRAYSIZE(buf));
    Check(!Contains(buf, L"Ctrl+"), "minimize hint omits hotkey when registration failed");
}

static void TestConfigRoundTrip(void) {
    WCHAR tmpDir[MAX_PATH];
    WCHAR cfgPath[MAX_PATH];
    DWORD len = GetTempPathW(ARRAYSIZE(tmpDir), tmpDir);
    Check(len > 0 && len < ARRAYSIZE(tmpDir), "temp path available");
    if (len == 0 || len >= ARRAYSIZE(tmpDir)) return;

    if (swprintf_s(cfgPath, ARRAYSIZE(cfgPath), L"%lsShutdownTraySelftest\\config.ini", tmpDir) < 0) {
        Check(FALSE, "temp config path build");
        return;
    }
    // 建目录
    WCHAR dir[MAX_PATH];
    wcscpy_s(dir, ARRAYSIZE(dir), cfgPath);
    WCHAR* slash = wcsrchr(dir, L'\\');
    if (slash) { *slash = L'\0'; CreateDirectoryW(dir, NULL); }

    // 写入一组非默认值
    g_app.config.enable_autorun = FALSE;
    g_app.config.enable_timed_shutdown = TRUE;
    g_app.config.shutdown_hour = 7;
    g_app.config.shutdown_minute = 45;
    g_app.config.enable_idle_shutdown = TRUE;
    g_app.config.idle_minutes = 17;
    g_app.config.countdown_seconds = 42;
    g_app.config.hide_main_window = FALSE;
    g_app.config.show_tray_icon = FALSE;
    g_app.config.action = ACT_SLEEP;
    g_app.config.guard_skip_fullscreen = FALSE;
    g_app.config.guard_skip_on_battery = TRUE;
    g_app.config.guard_skip_process = TRUE;
    wcscpy_s(g_app.config.guard_process_list, ARRAYSIZE(g_app.config.guard_process_list), L"render.exe,obs64.exe");
    g_app.config.enable_hotkey = TRUE;
    g_app.config.hotkey_modifiers = MOD_CONTROL | MOD_ALT | MOD_SHIFT;
    g_app.config.hotkey_vk = VK_F9;
    g_app.config.enable_log = TRUE;

    Check(SaveConfig(cfgPath), "SaveConfig succeeds (no false failure)");

    // 故意污染内存中的值，强制从磁盘重读
    g_app.config.action = ACT_SHUTDOWN;
    g_app.config.countdown_seconds = 1;
    g_app.config.hotkey_vk = 'A';
    g_app.config.enable_log = FALSE;
    g_app.config.show_tray_icon = TRUE;
    wcscpy_s(g_app.config.guard_process_list, ARRAYSIZE(g_app.config.guard_process_list), L"");

    Check(LoadConfig(cfgPath), "LoadConfig succeeds");
    Check(g_app.config.enable_timed_shutdown == TRUE, "round-trip: EnableTimedShutdown");
    Check(g_app.config.shutdown_hour == 7 && g_app.config.shutdown_minute == 45,
          "round-trip: scheduled time");
    Check(g_app.config.idle_minutes == 17, "round-trip: IdleMinutes");
    Check(g_app.config.countdown_seconds == 42, "round-trip: CountdownSeconds");
    Check(g_app.config.action == ACT_SLEEP, "round-trip: Action");
    Check(g_app.config.show_tray_icon == FALSE, "round-trip: ShowTrayIcon=false is preserved");
    Check(g_app.config.guard_skip_on_battery == TRUE, "round-trip: guard flags");
    Check(wcscmp(g_app.config.guard_process_list, L"render.exe,obs64.exe") == 0,
          "round-trip: guard process list");
    Check(g_app.config.hotkey_vk == VK_F9, "round-trip: HotkeyVk");
    Check(g_app.config.hotkey_modifiers == (MOD_CONTROL | MOD_ALT | MOD_SHIFT),
          "round-trip: HotkeyModifiers");
    Check(g_app.config.enable_log == TRUE, "round-trip: EnableLog (opt-in survives save)");

    // 二次保存不应失败（历史 bug：把缓存刷新返回值当失败）
    Check(SaveConfig(cfgPath), "SaveConfig is idempotent");

    // 非法值必须被钳制，而不是原样写入
    g_app.config.shutdown_hour = 99;
    g_app.config.idle_minutes = -5;
    g_app.config.countdown_seconds = 999999;
    g_app.config.hotkey_modifiers = 0;
    g_app.config.hotkey_vk = 0;
    g_app.config.action = 99;
    Check(SaveConfig(cfgPath), "SaveConfig accepts out-of-range values after clamping");
    Check(LoadConfig(cfgPath), "LoadConfig after clamping");
    Check(g_app.config.shutdown_hour == SHUTDOWN_HOUR_MAX, "clamp: hour");
    Check(g_app.config.idle_minutes >= 0, "clamp: idle minutes");
    Check(g_app.config.countdown_seconds == COUNTDOWN_MAX_SECONDS, "clamp: countdown");
    Check(g_app.config.action <= ACT_MAX, "clamp: action");
    Check(g_app.config.hotkey_modifiers != 0, "clamp: hotkey modifiers fall back to default");
    Check(g_app.config.hotkey_vk != 0, "clamp: hotkey key falls back to default");

    DeleteFileW(cfgPath);
    RemoveDirectoryW(dir);
}

static void TestStringResources(void) {
    WCHAR buf[512];
    int n = LoadAppString(IDS_APP_TITLE, buf, ARRAYSIZE(buf));
    Check(n > 0 && wcslen(buf) > 0, "IDS_APP_TITLE loads");
    // 中文必须正确（rc.exe 编码错误的直接症状是拉丁乱码）。
    // 这里用码点构造期望值，而不是写中文字面量：自检本身不参与本地化，
    // 也不应成为“界面文案硬编码”规则的例外。
    const WCHAR kExpected[] = { 0x5173, 0x673A, 0 }; // 关机
    Check(Contains(buf, kExpected), "IDS_APP_TITLE contains expected Chinese (encoding sanity)");

    n = LoadAppString(IDS_BTN_SAVE, buf, ARRAYSIZE(buf));
    Check(n > 0, "IDS_BTN_SAVE loads");

    // 缺失 ID 应安全返回 0 而不是崩溃
    n = LoadAppString(60000, buf, ARRAYSIZE(buf));
    Check(n == 0, "missing string ID returns 0 safely");
}

// 日志默认关闭：不勾选就不应该产生 log.txt
static void TestLogSwitch(void) {
    Check(LOG_ENABLED_DEFAULT == FALSE, "log switch defaults to off");

    // LoadConfig 对缺失键的默认值必须是关闭
    WCHAR tmpDir[MAX_PATH];
    WCHAR cfgPath[MAX_PATH];
    DWORD len = GetTempPathW(ARRAYSIZE(tmpDir), tmpDir);
    if (len == 0 || len >= ARRAYSIZE(tmpDir)) {
        Check(FALSE, "temp path available for log defaults");
        return;
    }
    if (swprintf_s(cfgPath, ARRAYSIZE(cfgPath), L"%lsShutdownTraySelftest2\\config.ini", tmpDir) < 0) {
        Check(FALSE, "temp config path for log defaults");
        return;
    }
    WCHAR dir[MAX_PATH];
    wcscpy_s(dir, ARRAYSIZE(dir), cfgPath);
    WCHAR* slash = wcsrchr(dir, L'\\');
    if (slash) { *slash = L'\0'; CreateDirectoryW(dir, NULL); }
    DeleteFileW(cfgPath); // 确保走“配置文件不存在”的分支

    Check(LoadConfig(cfgPath), "LoadConfig creates default config for log check");
    Check(g_app.config.enable_log == FALSE, "missing EnableLog key defaults to off");

    // 运行时开关：关闭后写入应被丢弃
    SetLogEnabled(FALSE);
    Check(IsLogEnabled() == FALSE, "SetLogEnabled(FALSE) disables writing");
    SetLogEnabled(TRUE);
    Check(IsLogEnabled() == TRUE, "SetLogEnabled(TRUE) enables writing");
    SetLogEnabled(g_app.config.enable_log);

    DeleteFileW(cfgPath);
    RemoveDirectoryW(dir);
}

// GUI 子系统程序默认没有控制台。从 cmd/PowerShell 启动时附着到父进程控制台，
// 否则 CI 里会看不到任何输出（只拿到一个退出码）。
//
// 注意：这里必须用 Win32 句柄直接写，不能用 reopen("CONOUT$", stdout)。
// freopen_s 失败时 MSVC 会把该流「关闭」，之后任何 printf 都会触发 CRT
// 无效参数处理器把整个进程 abort —— 症状正是报告文件只有 BOM、后面的
// 断言一行都没写出来（CI 上就是这么挂的）。
static HANDLE s_console = INVALID_HANDLE_VALUE;

static void ConsoleWrite(const char* text) {
    if (s_console == INVALID_HANDLE_VALUE || !text) return;
    DWORD written = 0;
    WriteFile(s_console, text, (DWORD)strlen(text), &written, NULL);
}

static void AttachParentConsole(void) {
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) {
        return; // 无父控制台（例如从资源管理器启动），静默跳过输出
    }
    HANDLE h = CreateFileW(L"CONOUT$", GENERIC_WRITE,
                          FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                          OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        s_console = h;
    }
}

// 逐行同时输出到控制台与报告文件：没有控制台（如 Start-Process 启动）时，
// 结果会落盘，可被 CI 收集为产物，避免"步骤绿了但自检其实没跑"。
//
// 报告同样用裸 Win32 写，不走 CRT 的 stdio：`_wfopen_s(..., L"w, ccs=UTF-8")`
// 打开的流在这里写第一行就会把进程 fast-fail（0xC0000409），报告只剩一个 BOM。
// 直接用 WriteFile 写 UTF-8 字节，既没有这个问题，也没有代码页依赖。
static HANDLE s_reportFile = INVALID_HANDLE_VALUE;

static void ReportWrite(const char* text) {
    if (s_reportFile == INVALID_HANDLE_VALUE || !text) return;
    DWORD written = 0;
    WriteFile(s_reportFile, text, (DWORD)strlen(text), &written, NULL);
}

static void Report(const char* fmt, ...) {
    char line[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);

    // 先落盘：即使后面控制台出问题，报告也一定是完整的
    ReportWrite(line);
    FlushFileBuffers(s_reportFile);
    ConsoleWrite(line);
}

int RunSelfTest(void) {
    // 报告写到 exe 同目录，便于 CI 作为产物收集
    WCHAR exePath[MAX_PATH];
    if (GetModuleFileNameW(NULL, exePath, MAX_PATH) > 0) {
        WCHAR reportPath[MAX_PATH];
        WCHAR* slash = wcsrchr(exePath, L'\\');
        if (slash) {
            *(slash + 1) = L'\0';
            if (swprintf_s(reportPath, ARRAYSIZE(reportPath), L"%lsselftest-report.txt", exePath) > 0) {
                s_reportFile = CreateFileW(reportPath, GENERIC_WRITE, FILE_SHARE_READ,
                                           NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
                // UTF-8 BOM：记事本/Get-Content 以及 GitHub 都能正确识别编码
                ReportWrite("\xEF\xBB\xBF");
            }
        }
    }

    // 报告头先落盘再碰控制台：任何后续异常都能从报告里看出停在哪
    Report("=== ShutdownTray self test ===\n");
    AttachParentConsole();

    TestHotkeyFormatting();
    TestKeyFiltering();
    TestMinimizeHint();
    TestStringResources();
    TestConfigRoundTrip();
    TestLogSwitch();

    Report("--- %d passed, %d failed ---\n", s_pass, s_fail);
    Report("RESULT: %s\n", s_fail == 0 ? "OK" : "FAILED");

    if (s_reportFile != INVALID_HANDLE_VALUE) {
        FlushFileBuffers(s_reportFile);
        CloseHandle(s_reportFile);
        s_reportFile = INVALID_HANDLE_VALUE;
    }
    return s_fail == 0 ? 0 : 1;
}