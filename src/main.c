#include "../include/common.h"
#include "../include/config.h"
#include "../include/system_ops.h"
#include "../include/gui.h"
#include "../include/logfile.h"
#include "../include/ipc.h"

// 启用 ComCtl v6 视觉样式（按钮/编辑框现代主题绘制，边缘更平滑）
#pragma comment(linker, "\"/manifestdependency:type='win32' \
name='Microsoft.Windows.Common-Controls' version='6.0.0.0' \
processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

// 兼容老 SDK：DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 未定义时兜底
#ifndef DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
#define DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 ((DPI_AWARENESS_CONTEXT)-4)
#endif

// 启用 Per-Monitor DPI 感知（动态加载，兼容 Win7）
static void EnableDpiAwareness(void) {
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32) {
        typedef BOOL (WINAPI *PFN_SetProcessDpiAwarenessContext)(DPI_AWARENESS_CONTEXT);
        PFN_SetProcessDpiAwarenessContext pfnSetCtx =
            (PFN_SetProcessDpiAwarenessContext)GetProcAddress(hUser32, "SetProcessDpiAwarenessContext");
        if (pfnSetCtx) {
            pfnSetCtx(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
            return;
        }
    }
    // 回退：Win7/8 系统级 DPI 感知（user32 本就已加载，无需 LoadLibrary）
    typedef BOOL (WINAPI *PFN_SetProcessDPIAware)(void);
    if (hUser32) {
        PFN_SetProcessDPIAware pfnSetDPIAware =
            (PFN_SetProcessDPIAware)GetProcAddress(hUser32, "SetProcessDPIAware");
        if (pfnSetDPIAware) {
            pfnSetDPIAware();
        }
    }
}

static int GetSystemDpi(void) {
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32) {
        typedef UINT (WINAPI *PFN_GetDpiForSystem)(void);
        PFN_GetDpiForSystem pfn = (PFN_GetDpiForSystem)GetProcAddress(hUser32, "GetDpiForSystem");
        if (pfn) {
            UINT dpi = pfn();
            if (dpi > 0) return (int)dpi;
        }
    }
    return 96;
}

// 从资源表加载文本并弹出消息框，避免源码内散落中文字面量
static void ShowResMessage(HWND owner, int msgId, int titleId, UINT flags) {
    WCHAR msg[1024];
    WCHAR title[256];
    LoadAppString(msgId, msg, ARRAYSIZE(msg));
    LoadAppString(titleId, title, ARRAYSIZE(title));
    MessageBoxW(owner, msg, title, flags);
}

// 注意：不能与 Win32 导出的 UnhandledExceptionFilter 同名（会触发 dllimport 重定义错误）
static LONG CALLBACK AppUnhandledExceptionFilter(EXCEPTION_POINTERS* p) {
    (void)p;
    ShowResMessage(NULL, IDS_MSG_UNHANDLED, IDS_TITLE_ERROR, MB_OK | MB_ICONERROR | MB_TOPMOST);
    return EXCEPTION_EXECUTE_HANDLER;
}

// 确定配置文件路径：优先 %LOCALAPPDATA%\ShutdownTray\config.ini，兼容旧 exe 目录
static BOOL DetermineConfigPath(const WCHAR* exeDir) {
    WCHAR localAppData[MAX_PATH];
    DWORD len = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, ARRAYSIZE(localAppData));
    if (len > 0 && len < ARRAYSIZE(localAppData)) {
        WCHAR dir[MAX_PATH];
        if (swprintf_s(dir, ARRAYSIZE(dir), L"%ls\\ShutdownTray", localAppData) >= 0) {
            CreateDirectoryW(dir, NULL); // 已存在则忽略
            if (swprintf_s(g_app.config_file_path, ARRAYSIZE(g_app.config_file_path), L"%ls\\%ls", dir, CONFIG_FILE_BASE_NAME) >= 0) {
                // 迁移：旧文件存在且新文件不存在则复制
                DWORD attr = GetFileAttributesW(g_app.config_file_path);
                if (attr == INVALID_FILE_ATTRIBUTES) {
                    WCHAR oldPath[MAX_PATH];
                    if (swprintf_s(oldPath, ARRAYSIZE(oldPath), L"%ls\\%ls", exeDir, CONFIG_FILE_BASE_NAME) >= 0) {
                        if (GetFileAttributesW(oldPath) != INVALID_FILE_ATTRIBUTES) {
                            CopyFileW(oldPath, g_app.config_file_path, FALSE);
                        }
                    }
                }
                return TRUE;
            }
        }
    }
    // 回退：exe 目录
    if (swprintf_s(g_app.config_file_path, ARRAYSIZE(g_app.config_file_path), L"%ls\\%ls", exeDir, CONFIG_FILE_BASE_NAME) >= 0) {
        return TRUE;
    }
    return FALSE;
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrev, LPWSTR lpCmdLine, int nCmdShow) {
    (void)hPrev;
    (void)nCmdShow;
    SetUnhandledExceptionFilter(AppUnhandledExceptionFilter);

    // 命令行：--help / -h / /? 显示帮助；--version 显示版本
    if (lpCmdLine && (wcsstr(lpCmdLine, L"--help") || wcsstr(lpCmdLine, L"-h") || wcsstr(lpCmdLine, L"/?"))) {
        ShowResMessage(NULL, IDS_HELP_TEXT, IDS_TITLE_HELP, MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
        return 0;
    }
    if (lpCmdLine && wcsstr(lpCmdLine, L"--version")) {
        ShowResMessage(NULL, IDS_APP_VERSION, IDS_TITLE_ABOUT, MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
        return 0;
    }

    // 已有实例在运行时，把命令行指令转发给它（--cancel / --quit / --shutdown / --show）
    if (TryDispatchCommandLine(lpCmdLine)) {
        return 0;
    }

    // 启用 DPI 感知（必须在创建任何窗口之前）
    EnableDpiAwareness();

    // 确定程序所在目录（不改变进程工作目录，避免 DLL 劫持面扩大）
    WCHAR exePath[MAX_PATH];
    DWORD exeLen = GetModuleFileNameW(NULL, exePath, MAX_PATH);
    if (exeLen == 0 || exeLen >= MAX_PATH) {
        ShowResMessage(NULL, IDS_ERR_NO_PATH, IDS_TITLE_START_FAIL, MB_OK | MB_ICONERROR | MB_TOPMOST);
        return 1;
    }
    WCHAR exeDir[MAX_PATH];
    if (swprintf_s(exeDir, ARRAYSIZE(exeDir), L"%ls", exePath) < 0) {
        ShowResMessage(NULL, IDS_ERR_NO_DIR, IDS_TITLE_START_FAIL, MB_OK | MB_ICONERROR | MB_TOPMOST);
        return 1;
    }
    WCHAR* p = wcsrchr(exeDir, L'\\');
    if (p != NULL) {
        *p = L'\0';
    } else {
        ShowResMessage(NULL, IDS_ERR_NO_DIR, IDS_TITLE_START_FAIL, MB_OK | MB_ICONERROR | MB_TOPMOST);
        return 1;
    }

    // 确定配置文件路径
    if (!DetermineConfigPath(exeDir)) {
        ShowResMessage(NULL, IDS_ERR_NO_CONFIG_PATH, IDS_TITLE_START_FAIL, MB_OK | MB_ICONERROR | MB_TOPMOST);
        return 1;
    }

    // 互斥量以确保单实例运行（Local\ 命名空间，普通用户可创建）
    g_app.hMutex = CreateMutexW(NULL, TRUE, MUTEX_NAME);
    if (!g_app.hMutex) {
        DWORD err = GetLastError();
        WCHAR fmt[256], msg[512], title[256];
        LoadAppString(IDS_FMT_MUTEX_FAIL, fmt, ARRAYSIZE(fmt));
        LoadAppString(IDS_TITLE_START_FAIL, title, ARRAYSIZE(title));
        swprintf_s(msg, ARRAYSIZE(msg), fmt, err);
        MessageBoxW(NULL, msg, title, MB_OK | MB_ICONERROR | MB_TOPMOST);
        return 1;
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing_hwnd = FindWindowW(MAIN_WINDOW_CLASS, NULL);
        if (existing_hwnd) {
            ShowWindow(existing_hwnd, SW_SHOW);
            ShowWindow(existing_hwnd, SW_RESTORE);
            SetWindowPos(existing_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
            SetWindowPos(existing_hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
            SetForegroundWindow(existing_hwnd);
        }
        // 走到这里说明窗口尚未创建完成（另一个实例正在启动），直接退出即可
        CloseHandle(g_app.hMutex);
        g_app.hMutex = NULL;
        return 0;
    }

    // 日志与配置同目录，越早初始化越好
    InitLog(g_app.config_file_path);

    // 加载配置
    if (!LoadConfig(g_app.config_file_path)) {
        CloseHandle(g_app.hMutex);
        g_app.hMutex = NULL;
        return 1;
    }

    // 记录配置时间戳，供热重载检测
    RememberConfigTimestamp();

    // 设置开机启动
    SetAutorun(g_app.config.enable_autorun);

    // 根据当前时间初始化 g_app.shutdown_executed_today
    SYSTEMTIME st_init;
    long current_total_seconds_init;
    long scheduled_total_seconds_init;

    GetLocalTime(&st_init);
    current_total_seconds_init = st_init.wHour * 3600 + st_init.wMinute * 60 + st_init.wSecond;
    scheduled_total_seconds_init = g_app.config.shutdown_hour * 3600 + g_app.config.shutdown_minute * 60;

    if (g_app.config.enable_timed_shutdown) {
        if (current_total_seconds_init >= scheduled_total_seconds_init) {
            g_app.shutdown_executed_today = TRUE;
        } else {
            g_app.shutdown_executed_today = FALSE;
        }
    } else {
        g_app.shutdown_executed_today = FALSE;
    }
    g_app.last_handled_date_stamp = (DWORD)st_init.wYear * 10000 + (DWORD)st_init.wMonth * 100 + (DWORD)st_init.wDay;

    // 初始化 GetLastInputInfo
    InitializeGetLastInputInfo();

    // 注册窗口类
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = MainWindowProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = MAIN_WINDOW_CLASS;
    wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCE(IDI_APPICON));
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    if (!RegisterClassW(&wc)) {
        ShowResMessage(NULL, IDS_ERR_REGISTER_MAIN, IDS_TITLE_START_FAIL, MB_OK | MB_ICONERROR | MB_TOPMOST);
        CleanupGetLastInputInfo();
        CloseHandle(g_app.hMutex);
        g_app.hMutex = NULL;
        return 1;
    }

    wc.lpfnWndProc = HiddenWindowProc;
    wc.lpszClassName = HIDDEN_WINDOW_CLASS;
    wc.hIcon = NULL;
    wc.hbrBackground = NULL;
    if (!RegisterClassW(&wc)) {
        ShowResMessage(NULL, IDS_ERR_REGISTER_HIDDEN, IDS_TITLE_START_FAIL, MB_OK | MB_ICONERROR | MB_TOPMOST);
        CleanupGetLastInputInfo();
        CloseHandle(g_app.hMutex);
        g_app.hMutex = NULL;
        return 1;
    }

    // 创建隐藏窗口
    g_app.hHiddenWindow = CreateWindowExW(0, HIDDEN_WINDOW_CLASS, L"ShutdownAssistantHiddenWindow", 0, 0, 0, 0, 0, NULL, NULL, hInstance, NULL);
    if (!g_app.hHiddenWindow) {
        ShowResMessage(NULL, IDS_ERR_CREATE_HIDDEN, IDS_TITLE_START_FAIL, MB_OK | MB_ICONERROR | MB_TOPMOST);
        CleanupGetLastInputInfo();
        CloseHandle(g_app.hMutex);
        g_app.hMutex = NULL;
        return 1;
    }

    // 创建主窗口（固定尺寸，避免布局错位；按 DPI 缩放）
    int dpi = GetSystemDpi();
    // 1.1.0 新增动作/守卫/日志控件后，客户区需要约 520x520，留出标题栏余量
    int winW = MulDiv(520, dpi, 96);
    int winH = MulDiv(620, dpi, 96);
    int initialCmdShow = g_app.config.hide_main_window ? SW_HIDE : SW_SHOW;
    g_app.hMainWindow = CreateWindowExW(
        0, MAIN_WINDOW_CLASS, LoadAppString(IDS_APP_TITLE, g_app.windowTitle, ARRAYSIZE(g_app.windowTitle)) ? g_app.windowTitle : L"",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, winW, winH,
        NULL, NULL, hInstance, NULL);

    if (!g_app.hMainWindow) {
        ShowResMessage(NULL, IDS_ERR_CREATE_MAIN, IDS_TITLE_START_FAIL, MB_OK | MB_ICONERROR | MB_TOPMOST);
        DestroyWindow(g_app.hHiddenWindow);
        CleanupGetLastInputInfo();
        CloseHandle(g_app.hMutex);
        g_app.hMutex = NULL;
        return 1;
    }

    // 按配置初始化托盘图标（主窗口已创建，g_app.hMainWindow 有效）
    InitTrayIconIfConfigured();

    ApplyConfigToGUI();
    ShowWindow(g_app.hMainWindow, initialCmdShow);
    UpdateWindow(g_app.hMainWindow);

    SetShutdownTimers();

    // 消息循环
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    // 清理资源
    LogInfo(L"==== stop ====");
    if (g_app.hLogWindow && IsWindow(g_app.hLogWindow)) {
        DestroyWindow(g_app.hLogWindow);
    }
    CleanupTrayIcon();
    if (g_app.hMainWindow && IsWindow(g_app.hMainWindow)) {
        DestroyWindow(g_app.hMainWindow);
    }
    if (g_app.hHiddenWindow && IsWindow(g_app.hHiddenWindow)) {
        DestroyWindow(g_app.hHiddenWindow);
    }
    CleanupGetLastInputInfo();
    if (g_app.hMutex) {
        CloseHandle(g_app.hMutex);
        g_app.hMutex = NULL;
    }
    UnregisterClassW(MAIN_WINDOW_CLASS, hInstance);
    UnregisterClassW(HIDDEN_WINDOW_CLASS, hInstance);
    return (int)msg.wParam;
}
