#include "../include/system_ops.h"
#include "../include/logfile.h"
#include <stdio.h>
#include <powrprof.h>

// GetLastInputInfo 状态已收敛到 g_app（见 common.h AppContext）

// --- 权限提升与原生关机 API ---
// 尝试启用 SE_SHUTDOWN_NAME 特权
static BOOL EnableShutdownPrivilege() {
    HANDLE hToken;
    TOKEN_PRIVILEGES tkp;

    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hToken)) {
        return FALSE;
    }

    if (!LookupPrivilegeValueW(NULL, SE_SHUTDOWN_NAME, &tkp.Privileges[0].Luid)) {
        CloseHandle(hToken);
        return FALSE;
    }

    tkp.PrivilegeCount = 1;
    tkp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;

    BOOL result = AdjustTokenPrivileges(hToken, FALSE, &tkp, 0, (PTOKEN_PRIVILEGES)NULL, 0);
    // AdjustTokenPrivileges 即使返回 TRUE，也可能因为权限不足而未实际生效
    if (result && GetLastError() == ERROR_NOT_ALL_ASSIGNED) {
        result = FALSE;
    }

    CloseHandle(hToken);
    return result;
}

// 尝试使用原生 API 关机/重启
static BOOL TryShutdownAPI(UINT countdown, BOOL reboot) {
    if (!EnableShutdownPrivilege()) {
        return FALSE; // 权限不足（未提权），放弃 API 方案
    }

    // 参数: 机器名(NULL为本机), 提示消息, 倒计时秒数, 强制关闭应用, 关机后重启, 原因代码
    WCHAR reason[256];
    LoadAppString(IDS_MSG_SHUTDOWN_REASON, reason, ARRAYSIZE(reason));
    if (InitiateSystemShutdownExW(NULL, reason, countdown, TRUE, reboot,
                                  SHTDN_REASON_MAJOR_APPLICATION | SHTDN_REASON_MINOR_OTHER | SHTDN_REASON_FLAG_PLANNED)) {
        return TRUE;
    }

    return FALSE;
}

// 尝试使用原生 API 取消关机
static BOOL TryAbortShutdownAPI() {
    if (!EnableShutdownPrivilege()) {
        return FALSE;
    }
    return AbortSystemShutdownW(NULL);
}

// --- 备用方案：依赖 shutdown.exe 命令行 ---
static BOOL RunShutdownCommand(const WCHAR* args, BOOL showError) {
    WCHAR cmdLine[MAX_PATH + 64];
    WCHAR sysDir[MAX_PATH];
    UINT sysDirLen;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi = {0};
    DWORD waitRes;
    DWORD exitCode = 0;

    // 使用完整路径，避免当前目录同名 shutdown.exe 劫持
    sysDirLen = GetSystemDirectoryW(sysDir, MAX_PATH);
    if (sysDirLen == 0 || sysDirLen >= MAX_PATH) {
        // 找不到系统目录时直接失败，不回退到裸命令（防劫持）
        if (showError) {
            WCHAR msg[256], title[128];
            LoadAppString(IDS_MSG_NO_SYSDIR, msg, ARRAYSIZE(msg));
            LoadAppString(IDS_TITLE_SHUTDOWN_FAIL, title, ARRAYSIZE(title));
            MessageBoxW(g_app.hMainWindow, msg, title, MB_OK | MB_ICONERROR | MB_TOPMOST);
        }
        return FALSE;
    }
    if (swprintf_s(cmdLine, ARRAYSIZE(cmdLine), L"%ls\\shutdown.exe %ls", sysDir, args) < 0) {
        if (showError) {
            WCHAR msg[256], title[128];
            LoadAppString(IDS_MSG_CMD_TOO_LONG, msg, ARRAYSIZE(msg));
            LoadAppString(IDS_TITLE_SHUTDOWN_FAIL, title, ARRAYSIZE(title));
            MessageBoxW(g_app.hMainWindow, msg, title, MB_OK | MB_ICONERROR | MB_TOPMOST);
        }
        return FALSE;
    }

    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;

    if (!CreateProcessW(NULL, cmdLine, NULL, NULL, FALSE,
                        CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        if (showError) {
            DWORD err = GetLastError();
            WCHAR fmt[256], msg[512], title[128];
            LoadAppString(IDS_FMT_CREATEPROC_FAIL, fmt, ARRAYSIZE(fmt));
            LoadAppString(IDS_TITLE_SHUTDOWN_FAIL, title, ARRAYSIZE(title));
            swprintf_s(msg, ARRAYSIZE(msg), fmt, err, cmdLine);
            MessageBoxW(g_app.hMainWindow, msg, title, MB_OK | MB_ICONERROR | MB_TOPMOST);
        }
        return FALSE;
    }

    waitRes = WaitForSingleObject(pi.hProcess, 5000);
    if (waitRes == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 1000);
    }
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    if (waitRes == WAIT_TIMEOUT) {
        if (showError) {
            WCHAR msg[256], title[128];
            LoadAppString(IDS_MSG_SHUTDOWN_TIMEOUT, msg, ARRAYSIZE(msg));
            LoadAppString(IDS_TITLE_SHUTDOWN_FAIL, title, ARRAYSIZE(title));
            MessageBoxW(g_app.hMainWindow, msg, title, MB_OK | MB_ICONERROR | MB_TOPMOST);
        }
        return FALSE;
    }
    if (exitCode != 0) {
        if (showError) {
            WCHAR fmt[256], msg[512], title[128];
            LoadAppString(IDS_FMT_SHUTDOWN_EXIT, fmt, ARRAYSIZE(fmt));
            LoadAppString(IDS_TITLE_SHUTDOWN_FAIL, title, ARRAYSIZE(title));
            swprintf_s(msg, ARRAYSIZE(msg), fmt, exitCode, cmdLine);
            MessageBoxW(g_app.hMainWindow, msg, title, MB_OK | MB_ICONERROR | MB_TOPMOST);
        }
        return FALSE;
    }
    return TRUE;
}

// --- Autorun Functions ---
BOOL IsAutorunEnabled() {
    HKEY hKey;
    WCHAR path[MAX_PATH];
    DWORD pathLen = GetModuleFileNameW(NULL, path, MAX_PATH);
    if (pathLen == 0 || pathLen >= MAX_PATH) {
        return FALSE;
    }

    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                     0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        WCHAR value[MAX_PATH * 2];
        DWORD size = sizeof(value);
        LONG res = RegQueryValueExW(hKey, L"ShutdownTray", NULL, NULL, (LPBYTE)value, &size);
        RegCloseKey(hKey);
        if (res != ERROR_SUCCESS) {
            return FALSE;
        }
        // 兼容带引号与不带引号的旧值
        if (wcscmp(value, path) == 0) {
            return TRUE;
        }
        WCHAR quoted[MAX_PATH + 2];
        swprintf_s(quoted, ARRAYSIZE(quoted), L"\"%ls\"", path);
        return (wcscmp(value, quoted) == 0);
    }
    return FALSE;
}

BOOL SetAutorun(BOOL enable) {
    HKEY hKey;
    WCHAR path[MAX_PATH];
    DWORD pathLen = GetModuleFileNameW(NULL, path, MAX_PATH);
    if (pathLen == 0 || pathLen >= MAX_PATH) {
        return FALSE;
    }

    LONG createRes = RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                                     0, NULL, 0, KEY_WRITE, NULL, &hKey, NULL);
    if (createRes != ERROR_SUCCESS) {
        return FALSE;
    }
    LONG res;
    if (enable) {
        // 路径含空格时必须加引号，否则 Run 键解析截断
        WCHAR quoted[MAX_PATH + 2];
        swprintf_s(quoted, ARRAYSIZE(quoted), L"\"%ls\"", path);
        res = RegSetValueExW(hKey, L"ShutdownTray", 0, REG_SZ, (BYTE*)quoted,
                             (lstrlenW(quoted) + 1) * sizeof(WCHAR));
    } else {
        res = RegDeleteValueW(hKey, L"ShutdownTray");
        if (res == ERROR_FILE_NOT_FOUND) {
            res = ERROR_SUCCESS; // 已不存在视为成功
        }
    }
    RegCloseKey(hKey);
    return (res == ERROR_SUCCESS);
}

// --- Shutdown Functions ---
// 立即执行不可延迟的动作（注销 / 睡眠）：这两类没有系统级倒计时接口，
// 由本程序自己的定时器在倒计时结束时调用。
static void ExecuteImmediateAction(int action) {
    switch (action) {
        case ACT_LOGOFF: {
            WCHAR ok[64], failFmt[128];
            LoadAppString(IDS_ACTION_LOGOFF_DONE, ok, ARRAYSIZE(ok));
            LoadAppString(IDS_ACTION_LOGOFF_FAIL, failFmt, ARRAYSIZE(failFmt));
            LogInfo(L"%ls", ok);
            if (!ExitWindowsEx(EWX_LOGOFF | EWX_FORCEIFHUNG, 0)) {
                LogError(failFmt, GetLastError());
            }
            break;
        }
        case ACT_SLEEP: {
            WCHAR ok[64], failFmt[128];
            LoadAppString(IDS_ACTION_SLEEP_DONE, ok, ARRAYSIZE(ok));
            LoadAppString(IDS_ACTION_SLEEP_FAIL, failFmt, ARRAYSIZE(failFmt));
            LogInfo(L"%ls", ok);
            if (!SetSuspendState(FALSE, FALSE, FALSE)) {
                LogError(failFmt, GetLastError());
            }
            break;
        }
        default:
            break;
    }
}

void StartShutdownProcess(UINT countdown) {
    if (g_app.is_shutdown_pending) {
        return;
    }
    // 钳制倒计时，避免溢出与异常值
    if (countdown > (UINT)COUNTDOWN_MAX_SECONDS) {
        countdown = (UINT)COUNTDOWN_MAX_SECONDS;
    }
    if (countdown == 0) {
        countdown = 1;   // SetTimer 间隔不能为 0；系统侧 -t 0 仍立即执行
    }

    int action = g_app.config.action;
    if (action < ACT_SHUTDOWN || action > ACT_MAX) {
        action = ACT_SHUTDOWN;
    }

    if (action == ACT_LOGOFF || action == ACT_SLEEP) {
        // 本地倒计时 + 到点自行执行
        g_app.is_shutdown_pending = TRUE;
        g_app.self_execute_action = action;
        {
            WCHAR fmt[128], how[64];
            LoadAppString(IDS_FMT_LOG_SCHEDULE, fmt, ARRAYSIZE(fmt));
            LoadAppString(IDS_LOG_LOCAL_TIMER, how, ARRAYSIZE(how));
            LogInfo(fmt, action, countdown, how);
        }
        SetTimer(g_app.hHiddenWindow, IDT_TIMER_SHUTDOWN_COUNTDOWN, countdown * 1000, NULL);
        return;
    }

    g_app.is_shutdown_pending = TRUE;
    g_app.self_execute_action = -1;

    BOOL reboot = (action == ACT_RESTART);
    BOOL success = FALSE;

    // 方案 1：尝试原生 API 方案（自带系统倒计时与取消功能）
    success = TryShutdownAPI(countdown, reboot);

    // 方案 2：若原生 API 失败（如无特权），回退到命令行方案
    if (!success) {
        WCHAR args[32];
        swprintf_s(args, ARRAYSIZE(args), L"%ls -t %u", reboot ? L"-r" : L"-s", countdown);
        success = RunShutdownCommand(args, TRUE);
    }

    if (!success) {
        {
            WCHAR fmt[128];
            LoadAppString(IDS_FMT_LOG_SCHEDULE_FAIL, fmt, ARRAYSIZE(fmt));
            LogError(fmt, action);
        }
        g_app.is_shutdown_pending = FALSE;
        return;
    }

    {
        WCHAR fmt[128], how[64];
        LoadAppString(IDS_FMT_LOG_SCHEDULE, fmt, ARRAYSIZE(fmt));
        LoadAppString(IDS_LOG_SYSTEM_TIMER, how, ARRAYSIZE(how));
        LogInfo(fmt, action, countdown, how);
    }

    // 设置本地倒计时定时器，到点后清理状态（countdown 已钳制，乘 1000 不会溢出）
    SetTimer(g_app.hHiddenWindow, IDT_TIMER_SHUTDOWN_COUNTDOWN, countdown * 1000, NULL);
}

// 倒计时归零时由隐藏窗口调用：执行本地动作并清理状态
void OnShutdownCountdownElapsed(void) {
    int action = g_app.self_execute_action;
    g_app.self_execute_action = -1;

    if (action == ACT_LOGOFF || action == ACT_SLEEP) {
        ExecuteImmediateAction(action);
    }
    g_app.is_shutdown_pending = FALSE;
}

void CancelShutdownProcess() {
    if (g_app.is_shutdown_pending) {
        WCHAR fmt[96];
        LoadAppString(IDS_FMT_LOG_CANCEL, fmt, ARRAYSIZE(fmt));
        LogInfo(fmt, g_app.self_execute_action);
    }
    g_app.self_execute_action = -1;
    // 无论当前走的是哪个方案，都尝试取消（幂等，失败静默忽略）
    // 尝试原生取消
    if (!TryAbortShutdownAPI()) {
        // 如果原生取消失败，尝试命令行取消
        RunShutdownCommand(L"-a", FALSE);
    }

    KillTimer(g_app.hHiddenWindow, IDT_TIMER_SHUTDOWN_COUNTDOWN);
    g_app.is_shutdown_pending = FALSE;
}

void InitializeGetLastInputInfo() {
    if (g_app.hUser32Module != NULL) {
        return; // 幂等保护：防止重复 LoadLibrary 造成句柄泄漏
    }
    g_app.hUser32Module = LoadLibraryW(L"User32.dll");
    if (g_app.hUser32Module) {
        g_app.pfnGetLastInputInfo = (PFN_GetLastInputInfo)GetProcAddress(g_app.hUser32Module, "GetLastInputInfo");
        if (!g_app.pfnGetLastInputInfo) {
            FreeLibrary(g_app.hUser32Module);
            g_app.hUser32Module = NULL;
        }
    }
}

void CleanupGetLastInputInfo() {
    if (g_app.hUser32Module) {
        FreeLibrary(g_app.hUser32Module);
        g_app.hUser32Module = NULL;
        g_app.pfnGetLastInputInfo = NULL;
    }
}

ULONGLONG GetIdleTime() {
    if (g_app.pfnGetLastInputInfo) {
        LASTINPUTINFO lii = { sizeof(LASTINPUTINFO) };
        if (g_app.pfnGetLastInputInfo(&lii)) {
            return (GetTickCount64() - (ULONGLONG)lii.dwTime);
        }
    }
    return 0;
}

// --- Timer Management ---
void SetShutdownTimers() {
    // 停止所有现有的定时器
    KillTimer(g_app.hHiddenWindow, IDT_TIMER_CHECK_IDLE);
    KillTimer(g_app.hHiddenWindow, IDT_TIMER_CHECK_TIMED_SHUTDOWN);
    // 仅在有倒计时进行时才取消，避免每次保存都多 spawn 一个 shutdown.exe 进程
    if (g_app.is_shutdown_pending) {
        CancelShutdownProcess();
    }

    if (g_app.config.enable_idle_shutdown) {
        if (g_app.config.idle_minutes < IDLE_MINUTES_MIN || g_app.config.idle_minutes > IDLE_MINUTES_MAX) {
            g_app.config.enable_idle_shutdown = FALSE;
            WCHAR msg[256], title[128];
            LoadAppString(IDS_MSG_IDLE_INVALID, msg, ARRAYSIZE(msg));
            LoadAppString(IDS_TITLE_ERROR_SHORT, title, ARRAYSIZE(title));
            MessageBoxW(NULL, msg, title, MB_OK | MB_ICONERROR | MB_TOPMOST);
        } else {
            SetTimer(g_app.hHiddenWindow, IDT_TIMER_CHECK_IDLE, TIMER_CHECK_IDLE_MS, NULL);
        }
    }

    if (g_app.config.enable_timed_shutdown) {
        if (g_app.config.shutdown_hour < SHUTDOWN_HOUR_MIN || g_app.config.shutdown_hour > SHUTDOWN_HOUR_MAX ||
            g_app.config.shutdown_minute < SHUTDOWN_MINUTE_MIN || g_app.config.shutdown_minute > SHUTDOWN_MINUTE_MAX) {
            g_app.config.enable_timed_shutdown = FALSE;
            WCHAR msg[256], title[128];
            LoadAppString(IDS_MSG_TIMED_INVALID, msg, ARRAYSIZE(msg));
            LoadAppString(IDS_TITLE_ERROR_SHORT, title, ARRAYSIZE(title));
            MessageBoxW(NULL, msg, title, MB_OK | MB_ICONERROR | MB_TOPMOST);
        } else {
            SYSTEMTIME st_current_for_eval;
            GetLocalTime(&st_current_for_eval);
            long current_total_seconds_eval = st_current_for_eval.wHour * 3600 + st_current_for_eval.wMinute * 60 + st_current_for_eval.wSecond;
            long new_scheduled_total_seconds_eval = g_app.config.shutdown_hour * 3600 + g_app.config.shutdown_minute * 60;

            if (new_scheduled_total_seconds_eval > current_total_seconds_eval) {
                g_app.shutdown_executed_today = FALSE;
            } else {
                g_app.shutdown_executed_today = TRUE;
            }
            g_app.last_handled_date_stamp = (DWORD)st_current_for_eval.wYear * 10000 + (DWORD)st_current_for_eval.wMonth * 100 + (DWORD)st_current_for_eval.wDay;

            SetTimer(g_app.hHiddenWindow, IDT_TIMER_CHECK_TIMED_SHUTDOWN, TIMER_CHECK_TIMED_SHUTDOWN_MS, NULL);
        }
    }
}
