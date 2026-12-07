#include "../include/gui.h"
#include "../include/config.h"
#include "../include/system_ops.h"
#include "../include/guard.h"
#include "../include/logfile.h"
#include "../include/ipc.h"
#include "../include/hotkey.h"
#include <commctrl.h>

// 兼容极老 SDK：NOTIFYICON_VERSION_4 未定义时兜底
#ifndef NOTIFYICON_VERSION_4
#define NOTIFYICON_VERSION_4 4
#endif

// GUI 状态已收敛到 g_app（见 common.h AppContext）

// 从资源表加载文本并弹出消息框（界面文案统一走 STRINGTABLE，便于本地化）
static void ShowResMessage(HWND owner, int msgId, int titleId, UINT flags) {
    WCHAR msg[1024];
    WCHAR title[256];
    LoadAppString(msgId, msg, ARRAYSIZE(msg));
    LoadAppString(titleId, title, ARRAYSIZE(title));
    MessageBoxW(owner, msg, title, flags);
}

// --- 辅助函数：遍历并设置子控件字体 ---
static BOOL CALLBACK EnumChildProc(HWND hwndChild, LPARAM lParam) {
    SendMessage(hwndChild, WM_SETFONT, (WPARAM)lParam, MAKELPARAM(TRUE, 0));
    return TRUE;
}

// --- DPI 缩放辅助 ---
static int GetWindowDpi(HWND hWnd) {
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32) {
        typedef UINT (WINAPI *PFN_GetDpiForWindow)(HWND);
        PFN_GetDpiForWindow pfn = (PFN_GetDpiForWindow)GetProcAddress(hUser32, "GetDpiForWindow");
        if (pfn) {
            UINT dpi = pfn(hWnd);
            if (dpi > 0) return (int)dpi;
        }
    }
    return 96;
}

static int ScaleForDpi(int value, int dpi) {
    return MulDiv(value, dpi, 96);
}

// --- 核心优化：使用微软雅黑 UI + ClearType 抗锯齿字体 ---
static void SetSystemFont(HWND hwndParent) {
    if (g_app.hAppFont == NULL) {
        int dpi = GetWindowDpi(hwndParent);
        int fontHeight = -ScaleForDpi(14, dpi);
        LOGFONTW lf = {0};
        lf.lfHeight = fontHeight;               // 约 10.5pt（按 DPI 缩放）
        lf.lfWeight = FW_NORMAL;                // 普通字重，避免过粗发黑
        lf.lfCharSet = DEFAULT_CHARSET;
        lf.lfQuality = CLEARTYPE_QUALITY;       // 启用 ClearType 抗锯齿，消除毛刺
        lf.lfPitchAndFamily = DEFAULT_PITCH | FF_DONTCARE;
        wcscpy_s(lf.lfFaceName, LF_FACESIZE, L"Microsoft YaHei UI");

        g_app.hAppFont = CreateFontIndirectW(&lf);

        // 如果系统没有微软雅黑，回退到系统消息字体（但保持 ClearType）
        if (!g_app.hAppFont) {
            NONCLIENTMETRICSW ncm = { sizeof(NONCLIENTMETRICSW) };
            if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(NONCLIENTMETRICS), &ncm, 0)) {
                ncm.lfMessageFont.lfQuality = CLEARTYPE_QUALITY;
                g_app.hAppFont = CreateFontIndirectW(&ncm.lfMessageFont);
            } else {
                g_app.hAppFont = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
                g_app.hAppFontIsStock = TRUE;
            }
        }
    }
    SendMessage(hwndParent, WM_SETFONT, (WPARAM)g_app.hAppFont, MAKELPARAM(TRUE, 0));
    EnumChildWindows(hwndParent, EnumChildProc, (LPARAM)g_app.hAppFont);
}

// --- Tray Icon Helpers ---
static HICON GetAppIcon(void) {
    if (!g_app.hAppIcon) {
        g_app.hAppIcon = LoadIconW(GetModuleHandleW(NULL), MAKEINTRESOURCE(IDI_APPICON));
    }
    return g_app.hAppIcon;
}

static void CreateTrayIcon() {
    if (g_app.tray_icon_added) return;

    memset(&g_app.nid, 0, sizeof(g_app.nid));
    g_app.nid.cbSize = sizeof(NOTIFYICONDATAW);
    // 回调必须在“永远存在且不参与界面模态”的窗口上：
    // 主窗口会因“隐藏界面/关窗”而消失，用它做宿主会让托盘事件时有时无。
    g_app.nid.hWnd = g_app.hHiddenWindow ? g_app.hHiddenWindow : g_app.hMainWindow;
    g_app.nid.uID = 1;
    g_app.nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_app.nid.uCallbackMessage = WM_TRAYICON;
    g_app.nid.hIcon = GetAppIcon();
    LoadAppString(IDS_APP_TITLE, g_app.nid.szTip, ARRAYSIZE(g_app.nid.szTip));

    // 清理可能残留的幽灵图标（异常退出时）
    Shell_NotifyIconW(NIM_DELETE, &g_app.nid);

    if (Shell_NotifyIconW(NIM_ADD, &g_app.nid)) {
        // 启用 v4 行为，确保 WM_LBUTTONDBLCLK / WM_RBUTTONUP 回调正常
        g_app.nid.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &g_app.nid);

        g_app.tray_icon_added = TRUE;
    } else {
        g_app.tray_icon_added = FALSE;
    }
}

static void RemoveTrayIcon() {
    if (g_app.tray_icon_added) {
        Shell_NotifyIconW(NIM_DELETE, &g_app.nid);
        g_app.tray_icon_added = FALSE;
    }
}

void InitTrayIconIfConfigured() {
    if (g_app.config.show_tray_icon) {
        CreateTrayIcon();
    }
}

void CleanupTrayIcon() {
    RemoveTrayIcon();
}

void EnsureTrayIconVisible() {
    if (!g_app.tray_icon_added) {
        CreateTrayIcon();
    }
}

// 唤出主窗口：显示 -> 还原 -> 置前。
//
// 置前这一步不能只靠 SetForegroundWindow：进程刚被用户双击 exe 拉起时，
// 前台权限属于“新起的那个实例”，本实例已经退到后台，系统会直接拒绝置前，
// 结果是窗口出现了却压在别的窗口后面。先短暂置顶再取消置顶可以绕过这个限制，
// 视觉上没有负作用（不改变窗口的 Z 序归属，只是夺一次焦点）。
void ShowMainWindowFromTray(void) {
    HWND h = g_app.hMainWindow ? g_app.hMainWindow
                               : FindWindowW(MAIN_WINDOW_CLASS, NULL);
    if (!h) return;
    if (IsIconic(h)) {
        ShowWindow(h, SW_RESTORE);   // 最小化 -> 还原（含显示）
    } else if (!IsWindowVisible(h)) {
        ShowWindow(h, SW_SHOW);      // 隐藏（SW_HIDE）-> 显示
        // SW_SHOW 不改变最大化状态，但会丢掉焦点，这里补一次还原语义
        ShowWindow(h, SW_RESTORE);
    }
    SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    SetForegroundWindow(h);
}

static void ShowTrayContextMenu() {
    HMENU hMenu = CreatePopupMenu();
    if (!hMenu) return;

    WCHAR item[128];
    LoadAppString(IDS_TRAY_SHOW_MAIN, item, ARRAYSIZE(item));
    AppendMenuW(hMenu, MF_STRING, IDM_TRAY_SHOW_MAIN, item);
    LoadAppString(IDS_TRAY_SHUTDOWN_NOW, item, ARRAYSIZE(item));
    AppendMenuW(hMenu, MF_STRING, IDM_TRAY_SHUTDOWN_NOW, item);
    LoadAppString(IDS_TRAY_CANCEL, item, ARRAYSIZE(item));
    AppendMenuW(hMenu, MF_STRING | (g_app.is_shutdown_pending ? MF_ENABLED : MF_GRAYED), IDM_TRAY_CANCEL_SHUTDOWN, item);
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    LoadAppString(IDS_TRAY_EXIT, item, ARRAYSIZE(item));
    AppendMenuW(hMenu, MF_STRING, IDM_TRAY_EXIT, item);

    POINT pt;
    GetCursorPos(&pt);
    // 用隐藏窗口做菜单宿主：主窗口隐藏时它是不可见窗口，
    // 但仍是有效的消息目标，且不会因“主窗口隐藏”而让菜单失去置前状态（点别处不消失）。
    HWND hOwner = g_app.hHiddenWindow ? g_app.hHiddenWindow : g_app.hMainWindow;
    SetForegroundWindow(hOwner);    // 菜单前必须置前
    TrackPopupMenu(hMenu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hOwner, NULL);
    PostMessage(hOwner, WM_NULL, 0, 0);   // 防菜单卡死（Win7 必需）
    DestroyMenu(hMenu);
}

// 热键注册失败时提示（通常是组合已被其他程序占用）
static void ShowHotkeyRegisterFailure(HWND hWnd) {
    WCHAR combo[64];
    WCHAR fmt[256];
    WCHAR msg[512];
    WCHAR title[64];
    FormatHotkey(g_app.config.hotkey_modifiers, g_app.config.hotkey_vk, combo, ARRAYSIZE(combo));
    LoadAppString(IDS_FMT_HOTKEY_REGISTER_FAIL, fmt, ARRAYSIZE(fmt));
    LoadAppString(IDS_TITLE_HOTKEY, title, ARRAYSIZE(title));
    swprintf_s(msg, ARRAYSIZE(msg), fmt, combo);
    MessageBoxW(hWnd, msg, title, MB_OK | MB_ICONWARNING | MB_TOPMOST);
}

// 拼装“已最小化到托盘”提示。
// 热键文案必须按当前配置动态生成 —— 写死旧组合会让用户按错键（v1.4.1 修复）。
void BuildMinimizeHint(WCHAR* buf, int cch) {
    if (!buf || cch <= 0) return;
    buf[0] = L'\0';

    if (g_app.config.enable_hotkey && g_app.hotkey_registered) {
        WCHAR combo[64];
        WCHAR fmt[512];
        FormatHotkey(g_app.config.hotkey_modifiers, g_app.config.hotkey_vk, combo, ARRAYSIZE(combo));
        LoadAppString(IDS_FMT_MSG_MINIMIZED_HOTKEY, fmt, ARRAYSIZE(fmt));
        swprintf_s(buf, (size_t)cch, fmt, combo);
    } else {
        LoadAppString(IDS_MSG_MINIMIZED_NO_HOTKEY, buf, cch);
    }
}

// 刷新热键相关控件：启用勾选 + 组合文本（未启用时显示“未启用”并禁用按钮）
static void RefreshHotkeyControls(void) {
    if (!g_app.hMainWindow) return;

    HWND hChk = GetDlgItem(g_app.hMainWindow, IDC_CHK_ENABLE_HOTKEY);
    HWND hBtn = GetDlgItem(g_app.hMainWindow, IDC_BTN_HOTKEY_CAPTURE);
    if (hChk) {
        SendMessage(hChk, BM_SETCHECK, g_app.config.enable_hotkey ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    if (hBtn) {
        if (g_app.hotkey_capturing) {
            WCHAR hint[128];
            LoadAppString(IDS_BTN_HOTKEY_CANCEL, hint, ARRAYSIZE(hint));
            SetWindowTextW(hBtn, hint);
            EnableWindow(hBtn, TRUE);
        } else if (g_app.config.enable_hotkey) {
            WCHAR text[64];
            FormatHotkey(g_app.config.hotkey_modifiers, g_app.config.hotkey_vk, text, ARRAYSIZE(text));
            SetWindowTextW(hBtn, text);
            EnableWindow(hBtn, TRUE);
        } else {
            WCHAR disabled[64];
            LoadAppString(IDS_HOTKEY_DISABLED, disabled, ARRAYSIZE(disabled));
            SetWindowTextW(hBtn, disabled);
            EnableWindow(hBtn, FALSE);
        }
    }
}

// 把“显示托盘图标 / 启动时隐藏界面”的当前配置值回写到勾选框。
// 只做显示同步，不读取控件、不触发保存，避免与用户操作互相覆盖。
// “启动时隐藏界面”是否还留有别的入口：托盘图标，或已注册成功的显示/隐藏热键。
// 判断必须包含热键——只认托盘会把“热键能唤出”的用户挡在门外。
static BOOL HasAlternativeEntryAfterHiding(void) {
    if (g_app.config.show_tray_icon) return TRUE;
    return g_app.config.enable_hotkey && g_app.hotkey_registered;
}

static void SyncTrayAndHideCheckboxes(void) {
    if (!g_app.hMainWindow) return;
    SendMessage(GetDlgItem(g_app.hMainWindow, IDC_CHK_SHOW_TRAY_ICON), BM_SETCHECK,
                g_app.config.show_tray_icon ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessage(GetDlgItem(g_app.hMainWindow, IDC_CHK_HIDE_MAIN_WINDOW), BM_SETCHECK,
                g_app.config.hide_main_window ? BST_CHECKED : BST_UNCHECKED, 0);
}

// 动作 -> 本地化名称（供状态栏与下拉框使用）
static void LoadAppActionName(int action, WCHAR* buf, int cch) {
    static const int kActionIds[ACT_MAX + 1] = {
        IDS_ACTION_SHUTDOWN, IDS_ACTION_RESTART, IDS_ACTION_LOGOFF, IDS_ACTION_SLEEP
    };
    if (action < ACT_SHUTDOWN || action > ACT_MAX) action = ACT_SHUTDOWN;
    LoadAppString(kActionIds[action], buf, cch);
}

// --- 自动触发前先过守卫 ---
// 返回 TRUE 表示已放行（可执行）；FALSE 表示被守卫拦下（已写日志/提示）。
static BOOL AutoTriggerAllowed(int triggerId) {
    DWORD blocked = CheckGuards();
    if (blocked == GUARD_OK) {
        return TRUE;
    }

    WCHAR triggerName[64];
    WCHAR reason[256];
    WCHAR fmt[128];
    LoadAppString(triggerId, triggerName, ARRAYSIZE(triggerName));
    FormatGuardReason(blocked, reason, ARRAYSIZE(reason));
    WCHAR logFmt[128];
    LoadAppString(IDS_FMT_LOG_GUARD, logFmt, ARRAYSIZE(logFmt));
    LogWarn(logFmt, triggerName, reason);

    // 托盘气泡提示，不打断用户当前操作
    if (g_app.tray_icon_added) {
        WCHAR tip[256];
        WCHAR title[64];
        LoadAppString(IDS_FMT_GUARD_SKIPPED, fmt, ARRAYSIZE(fmt));
        if (swprintf_s(tip, ARRAYSIZE(tip), fmt, triggerName, reason) < 0) {
            tip[0] = L'\0';
        }
        LoadAppString(IDS_TITLE_HINT, title, ARRAYSIZE(title));
        g_app.nid.uFlags = NIF_INFO;
        g_app.nid.dwInfoFlags = NIIF_WARNING;
        wcsncpy_s(g_app.nid.szInfoTitle, ARRAYSIZE(g_app.nid.szInfoTitle), title, _TRUNCATE);
        wcsncpy_s(g_app.nid.szInfo, ARRAYSIZE(g_app.nid.szInfo), tip, _TRUNCATE);
        Shell_NotifyIconW(NIM_MODIFY, &g_app.nid);
        g_app.nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    }
    return FALSE;
}

// 用户手动点击“立即执行”：不经过守卫
static void RunActionManually(void) {
    GetConfigFromGUI();
    EnsureTrayIconVisible();
    StartShutdownProcess((UINT)g_app.config.countdown_seconds);
    UpdateStatusText();
}

// --- Status Text Helpers ---
static void FormatMinutesToHMS(long total_minutes, WCHAR* buf, size_t cch) {
    if (total_minutes < 0) total_minutes = 0;
    long hours = total_minutes / 60;
    long mins = total_minutes % 60;
    WCHAR fmt[64];
    if (hours > 0) {
        LoadAppString(IDS_FMT_HOURS_MIN, fmt, ARRAYSIZE(fmt));
        swprintf_s(buf, cch, fmt, hours, mins);
    } else {
        LoadAppString(IDS_FMT_MINS, fmt, ARRAYSIZE(fmt));
        swprintf_s(buf, cch, fmt, mins);
    }
}

void UpdateStatusText(void) {
    if (!g_app.hMainWindow) return;

    WCHAR timed_part[128];
    WCHAR idle_part[128];
    WCHAR countdown_part[128];

    // 定时关机状态
    if (g_app.config.enable_timed_shutdown) {
        SYSTEMTIME st;
        GetLocalTime(&st);
        long now_sec = st.wHour * 3600L + st.wMinute * 60L + st.wSecond;
        long sched_sec = g_app.config.shutdown_hour * 3600L + g_app.config.shutdown_minute * 60L;
        long remain_sec = sched_sec - now_sec;
        if (remain_sec < 0) remain_sec += 24L * 3600L;

        WCHAR remain_str[64];
        FormatMinutesToHMS(remain_sec / 60, remain_str, ARRAYSIZE(remain_str));
        WCHAR fmt[128];
        LoadAppString(IDS_STATUS_TIMED_ON, fmt, ARRAYSIZE(fmt));
        swprintf_s(timed_part, ARRAYSIZE(timed_part), fmt,
                   g_app.config.shutdown_hour, g_app.config.shutdown_minute, remain_str);
    } else {
        LoadAppString(IDS_STATUS_TIMED_OFF, timed_part, ARRAYSIZE(timed_part));
    }

    // 闲置关机状态
    if (g_app.config.enable_idle_shutdown && g_app.config.idle_minutes > 0) {
        ULONGLONG idle_ms = GetIdleTime();
        ULONGLONG idle_min = idle_ms / 60000ULL;
        WCHAR fmt[128];
        LoadAppString(IDS_STATUS_IDLE_ON, fmt, ARRAYSIZE(fmt));
        swprintf_s(idle_part, ARRAYSIZE(idle_part), fmt,
                   g_app.config.idle_minutes, idle_min);
    } else {
        LoadAppString(IDS_STATUS_IDLE_OFF, idle_part, ARRAYSIZE(idle_part));
    }

    // 倒计时状态
    if (g_app.is_shutdown_pending) {
        WCHAR fmt[128];
        WCHAR actionName[32];
        LoadAppActionName(g_app.config.action, actionName, ARRAYSIZE(actionName));
        LoadAppString(IDS_STATUS_COUNTDOWN_ON, fmt, ARRAYSIZE(fmt));
        swprintf_s(countdown_part, ARRAYSIZE(countdown_part), fmt, actionName,
                   g_app.config.countdown_seconds);
    } else {
        LoadAppString(IDS_STATUS_COUNTDOWN_OFF, countdown_part, ARRAYSIZE(countdown_part));
    }

    WCHAR linesFmt[64];
    LoadAppString(IDS_FMT_STATUS_LINES, linesFmt, ARRAYSIZE(linesFmt));
    swprintf_s(g_app.status_text, ARRAYSIZE(g_app.status_text),
               linesFmt, timed_part, idle_part, countdown_part);

    SetDlgItemTextW(g_app.hMainWindow, IDC_STATIC_STATUS, g_app.status_text);
}

// --- GUI Functions ---
void ApplyConfigToGUI() {
    if (!g_app.hMainWindow) return;

    SendMessage(GetDlgItem(g_app.hMainWindow, IDC_CHK_AUTORUN), BM_SETCHECK, g_app.config.enable_autorun ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessage(GetDlgItem(g_app.hMainWindow, IDC_CHK_TIMED_SHUTDOWN), BM_SETCHECK, g_app.config.enable_timed_shutdown ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessage(GetDlgItem(g_app.hMainWindow, IDC_CHK_IDLE_SHUTDOWN), BM_SETCHECK, g_app.config.enable_idle_shutdown ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessage(GetDlgItem(g_app.hMainWindow, IDC_CHK_HIDE_MAIN_WINDOW), BM_SETCHECK, g_app.config.hide_main_window ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessage(GetDlgItem(g_app.hMainWindow, IDC_CHK_SHOW_TRAY_ICON), BM_SETCHECK, g_app.config.show_tray_icon ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessage(GetDlgItem(g_app.hMainWindow, IDC_CHK_GUARD_FULLSCREEN), BM_SETCHECK, g_app.config.guard_skip_fullscreen ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessage(GetDlgItem(g_app.hMainWindow, IDC_CHK_GUARD_BATTERY), BM_SETCHECK, g_app.config.guard_skip_on_battery ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessage(GetDlgItem(g_app.hMainWindow, IDC_CHK_GUARD_PROCESS), BM_SETCHECK, g_app.config.guard_skip_process ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessage(GetDlgItem(g_app.hMainWindow, IDC_CHK_ENABLE_LOG), BM_SETCHECK, g_app.config.enable_log ? BST_CHECKED : BST_UNCHECKED, 0);
    SetDlgItemTextW(g_app.hMainWindow, IDC_EDIT_GUARD_LIST, g_app.config.guard_process_list);
    SendMessage(GetDlgItem(g_app.hMainWindow, IDC_CMB_ACTION), CB_SETCURSEL, (WPARAM)g_app.config.action, 0);
    RefreshHotkeyControls();

    WCHAR szTime[16];
    swprintf_s(szTime, ARRAYSIZE(szTime), L"%02d", g_app.config.shutdown_hour);
    SetDlgItemTextW(g_app.hMainWindow, IDC_EDIT_SHUTDOWN_HOUR, szTime);
    swprintf_s(szTime, ARRAYSIZE(szTime), L"%02d", g_app.config.shutdown_minute);
    SetDlgItemTextW(g_app.hMainWindow, IDC_EDIT_SHUTDOWN_MINUTE, szTime);
    swprintf_s(szTime, ARRAYSIZE(szTime), L"%d", g_app.config.idle_minutes);
    SetDlgItemTextW(g_app.hMainWindow, IDC_EDIT_IDLE_MINUTES, szTime);
    swprintf_s(szTime, ARRAYSIZE(szTime), L"%d", g_app.config.countdown_seconds);
    SetDlgItemTextW(g_app.hMainWindow, IDC_EDIT_COUNTDOWN_SECONDS, szTime);

    InvalidateRect(g_app.hMainWindow, NULL, TRUE);
    UpdateWindow(g_app.hMainWindow);

    // 立即刷新状态栏初始文字（g_app.hMainWindow 已赋值，安全）
    UpdateStatusText();
}

void GetConfigFromGUI() {
    if (!g_app.hMainWindow) return;
    g_app.config.enable_autorun = (SendMessage(GetDlgItem(g_app.hMainWindow, IDC_CHK_AUTORUN), BM_GETCHECK, 0, 0) == BST_CHECKED);
    g_app.config.enable_timed_shutdown = (SendMessage(GetDlgItem(g_app.hMainWindow, IDC_CHK_TIMED_SHUTDOWN), BM_GETCHECK, 0, 0) == BST_CHECKED);
    g_app.config.enable_idle_shutdown = (SendMessage(GetDlgItem(g_app.hMainWindow, IDC_CHK_IDLE_SHUTDOWN), BM_GETCHECK, 0, 0) == BST_CHECKED);
    g_app.config.hide_main_window = (SendMessage(GetDlgItem(g_app.hMainWindow, IDC_CHK_HIDE_MAIN_WINDOW), BM_GETCHECK, 0, 0) == BST_CHECKED);
    g_app.config.show_tray_icon = (SendMessage(GetDlgItem(g_app.hMainWindow, IDC_CHK_SHOW_TRAY_ICON), BM_GETCHECK, 0, 0) == BST_CHECKED);
    g_app.config.guard_skip_fullscreen = (SendMessage(GetDlgItem(g_app.hMainWindow, IDC_CHK_GUARD_FULLSCREEN), BM_GETCHECK, 0, 0) == BST_CHECKED);
    g_app.config.guard_skip_on_battery = (SendMessage(GetDlgItem(g_app.hMainWindow, IDC_CHK_GUARD_BATTERY), BM_GETCHECK, 0, 0) == BST_CHECKED);
    g_app.config.guard_skip_process = (SendMessage(GetDlgItem(g_app.hMainWindow, IDC_CHK_GUARD_PROCESS), BM_GETCHECK, 0, 0) == BST_CHECKED);

    g_app.config.enable_hotkey = (SendMessage(GetDlgItem(g_app.hMainWindow, IDC_CHK_ENABLE_HOTKEY), BM_GETCHECK, 0, 0) == BST_CHECKED);
    g_app.config.enable_log = (SendMessage(GetDlgItem(g_app.hMainWindow, IDC_CHK_ENABLE_LOG), BM_GETCHECK, 0, 0) == BST_CHECKED);

    LRESULT actionSel = SendMessage(GetDlgItem(g_app.hMainWindow, IDC_CMB_ACTION), CB_GETCURSEL, 0, 0);
    if (actionSel >= ACT_SHUTDOWN && actionSel <= ACT_MAX) {
        g_app.config.action = (int)actionSel;
    }
    GetDlgItemTextW(g_app.hMainWindow, IDC_EDIT_GUARD_LIST, g_app.config.guard_process_list,
                    ARRAYSIZE(g_app.config.guard_process_list));

    WCHAR szTime[16];
    GetDlgItemTextW(g_app.hMainWindow, IDC_EDIT_SHUTDOWN_HOUR, szTime, ARRAYSIZE(szTime));
    g_app.config.shutdown_hour = _wtoi(szTime);
    GetDlgItemTextW(g_app.hMainWindow, IDC_EDIT_SHUTDOWN_MINUTE, szTime, ARRAYSIZE(szTime));
    g_app.config.shutdown_minute = _wtoi(szTime);
    GetDlgItemTextW(g_app.hMainWindow, IDC_EDIT_IDLE_MINUTES, szTime, ARRAYSIZE(szTime));
    g_app.config.idle_minutes = _wtoi(szTime);
    GetDlgItemTextW(g_app.hMainWindow, IDC_EDIT_COUNTDOWN_SECONDS, szTime, ARRAYSIZE(szTime));
    g_app.config.countdown_seconds = _wtoi(szTime);

    // 钳制非法输入，避免溢出与异常行为
    if (g_app.config.shutdown_hour < SHUTDOWN_HOUR_MIN) g_app.config.shutdown_hour = SHUTDOWN_HOUR_MIN;
    if (g_app.config.shutdown_hour > SHUTDOWN_HOUR_MAX) g_app.config.shutdown_hour = SHUTDOWN_HOUR_MAX;
    if (g_app.config.shutdown_minute < SHUTDOWN_MINUTE_MIN) g_app.config.shutdown_minute = SHUTDOWN_MINUTE_MIN;
    if (g_app.config.shutdown_minute > SHUTDOWN_MINUTE_MAX) g_app.config.shutdown_minute = SHUTDOWN_MINUTE_MAX;
    if (g_app.config.idle_minutes < 0) g_app.config.idle_minutes = 0;
    if (g_app.config.idle_minutes > IDLE_MINUTES_MAX) g_app.config.idle_minutes = IDLE_MINUTES_MAX;
    if (g_app.config.countdown_seconds < COUNTDOWN_MIN_SECONDS) g_app.config.countdown_seconds = COUNTDOWN_MIN_SECONDS;
    if (g_app.config.countdown_seconds > COUNTDOWN_MAX_SECONDS) g_app.config.countdown_seconds = COUNTDOWN_MAX_SECONDS;
}

// --- 配置热重载 ---
// 从磁盘重新读取配置，刷新界面与定时器。用于：
//   1) 外部编辑器修改 config.ini 后 5 秒内自动生效
//   2) IPC --reload 命令
void ReloadConfigFromDisk(void) {
    if (!LoadConfig(g_app.config_file_path)) {
        LogError(L"reload: LoadConfig failed");
        return;
    }
    // 重新加载后今天的执行状态需要重算，避免刷新配置导致当天重复执行或漏执行
    SYSTEMTIME st;
    GetLocalTime(&st);
    long nowSec = st.wHour * 3600 + st.wMinute * 60 + st.wSecond;
    long schedSec = g_app.config.shutdown_hour * 3600 + g_app.config.shutdown_minute * 60;
    g_app.shutdown_executed_today = (g_app.config.enable_timed_shutdown && nowSec >= schedSec);
    g_app.last_handled_date_stamp = (DWORD)st.wYear * 10000 + (DWORD)st.wMonth * 100 + (DWORD)st.wDay;

    SetAutorun(g_app.config.enable_autorun);

    // 托盘图标随配置显隐
    if (g_app.config.show_tray_icon && !g_app.tray_icon_added) {
        CreateTrayIcon();
    } else if (!g_app.config.show_tray_icon && g_app.tray_icon_added) {
        RemoveTrayIcon();
    }

    ApplyConfigToGUI();
    SetShutdownTimers();
    UpdateStatusText();
    LogInfo(L"config reloaded");
}

// --- 日志查看窗口 ---
// 简单只读多行编辑框窗口；用独立的窗口类，避免与主窗口过程互相干扰。
static LRESULT CALLBACK LogWindowProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE: {
            WCHAR* text = (WCHAR*)calloc((size_t)LOG_SHOW_LINES * 512 + 1, sizeof(WCHAR));
            if (text) {
                // 关闭状态下不能显示成“暂无日志记录”，否则用户会以为日志在写但内容丢了
                if (!IsLogEnabled()) {
                    LoadAppString(IDS_MSG_LOG_DISABLED, text, LOG_SHOW_LINES * 512);
                } else if (ReadRecentLog(text, LOG_SHOW_LINES * 512, LOG_SHOW_LINES) <= 0) {
                    LoadAppString(IDS_MSG_LOG_EMPTY, text, LOG_SHOW_LINES * 512);
                }
                RECT rc;
                GetClientRect(hWnd, &rc);
                HWND hEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", text,
                                             WS_VISIBLE | WS_CHILD | WS_VSCROLL | WS_HSCROLL |
                                             ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_TABSTOP,
                                             8, 8, rc.right - 16, rc.bottom - 16,
                                             hWnd, (HMENU)(INT_PTR)IDC_LOG_TEXT, NULL, NULL);
                if (hEdit) {
                    SendMessage(hEdit, WM_SETFONT, (WPARAM)g_app.hAppFont, MAKELPARAM(TRUE, 0));
                    // 定位到末尾，最新日志可见
                    SendMessage(hEdit, EM_SETSEL, (WPARAM)-1, (LPARAM)-1);
                    SendMessage(hEdit, EM_SCROLLCARET, 0, 0);
                }
                free(text);
            }
            break;
        }
        case WM_SIZE: {
            HWND hEdit = GetDlgItem(hWnd, IDC_LOG_TEXT);
            if (hEdit) {
                MoveWindow(hEdit, 8, 8, LOWORD(lParam) - 16, HIWORD(lParam) - 16, TRUE);
            }
            break;
        }
        case WM_CLOSE:
            DestroyWindow(hWnd);
            break;
        case WM_DESTROY:
            g_app.hLogWindow = NULL;
            break;
        default:
            return DefWindowProcW(hWnd, msg, wParam, lParam);
    }
    return 0;
}

static void EnsureLogWindowClass(void) {
    static BOOL registered = FALSE;
    if (registered) return;
    WNDCLASSW lwc = {0};
    lwc.lpfnWndProc = LogWindowProc;
    lwc.hInstance = GetModuleHandleW(NULL);
    lwc.lpszClassName = LOG_WINDOW_CLASS;
    lwc.hIcon = g_app.hAppIcon;
    lwc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    lwc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    if (RegisterClassW(&lwc)) {
        registered = TRUE;
    }
}

static void ShowLogWindow(void) {
    if (g_app.hLogWindow && IsWindow(g_app.hLogWindow)) {
        ShowWindow(g_app.hLogWindow, SW_SHOW);
        SetForegroundWindow(g_app.hLogWindow);
        return;
    }

    EnsureLogWindowClass();
    int dpi = GetWindowDpi(g_app.hMainWindow);
    WCHAR title[128];
    LoadAppString(IDS_TITLE_LOG, title, ARRAYSIZE(title));
    g_app.hLogWindow = CreateWindowExW(
        0, LOG_WINDOW_CLASS, title,
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, ScaleForDpi(700, dpi), ScaleForDpi(450, dpi),
        g_app.hMainWindow, NULL, GetModuleHandleW(NULL), NULL);
    if (g_app.hLogWindow) {
        ShowWindow(g_app.hLogWindow, SW_SHOW);
        UpdateWindow(g_app.hLogWindow);
    }
}

// --- Main Window Procedure ---
LRESULT CALLBACK MainWindowProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE: {
            g_app.hMainWindow = hWnd;
            int dpi = GetWindowDpi(hWnd);
            int yPos = ScaleForDpi(20, dpi);
            const int lineSpacing = ScaleForDpi(35, dpi);
            const int labelWidth = ScaleForDpi(120, dpi);
            const int checkboxColX = ScaleForDpi(145, dpi);
            const int editWidthSmall = ScaleForDpi(35, dpi);
            const int editWidthLarge = ScaleForDpi(60, dpi);
            const int buttonWidth = ScaleForDpi(80, dpi);
            const int buttonHeight = ScaleForDpi(28, dpi);
            const int buttonHorizontalSpacing = ScaleForDpi(8, dpi);
            const int labelHeight = ScaleForDpi(20, dpi);
            const int editHeight = ScaleForDpi(22, dpi);
            const int chkWidth = ScaleForDpi(60, dpi);
            const int chkWidthSmall = ScaleForDpi(50, dpi);
            RECT clientRect = {0};

            GetClientRect(hWnd, &clientRect);
            const int guardEditWidth = (clientRect.right - clientRect.left) - ScaleForDpi(40, dpi);

            // 控件文案统一从字符串表加载（本地化）
            WCHAR lblAutorun[64], lblTimed[64], lblIdle[64], lblCountdown[64];
            WCHAR lblHide[64], lblTray[64], lblEnabled[32], lblYes[32];
            WCHAR lblMinutes[32], lblSeconds[32], lblColon[8];
            WCHAR btnSave[64], btnShutdown[64], btnHide[64], btnExit[64];
            WCHAR statusReady[128];
            LoadAppString(IDS_LABEL_AUTORUN, lblAutorun, ARRAYSIZE(lblAutorun));
            LoadAppString(IDS_LABEL_TIMED, lblTimed, ARRAYSIZE(lblTimed));
            LoadAppString(IDS_LABEL_IDLE, lblIdle, ARRAYSIZE(lblIdle));
            LoadAppString(IDS_LABEL_COUNTDOWN, lblCountdown, ARRAYSIZE(lblCountdown));
            LoadAppString(IDS_LABEL_HIDE, lblHide, ARRAYSIZE(lblHide));
            LoadAppString(IDS_LABEL_TRAY, lblTray, ARRAYSIZE(lblTray));
            LoadAppString(IDS_LABEL_ENABLED, lblEnabled, ARRAYSIZE(lblEnabled));
            LoadAppString(IDS_LABEL_YES, lblYes, ARRAYSIZE(lblYes));
            LoadAppString(IDS_LABEL_MINUTES, lblMinutes, ARRAYSIZE(lblMinutes));
            LoadAppString(IDS_LABEL_SECONDS, lblSeconds, ARRAYSIZE(lblSeconds));
            LoadAppString(IDS_LABEL_COLON, lblColon, ARRAYSIZE(lblColon));
            LoadAppString(IDS_BTN_SAVE, btnSave, ARRAYSIZE(btnSave));
            LoadAppString(IDS_BTN_SHUTDOWN_NOW, btnShutdown, ARRAYSIZE(btnShutdown));
            LoadAppString(IDS_BTN_HIDE, btnHide, ARRAYSIZE(btnHide));
            LoadAppString(IDS_BTN_EXIT, btnExit, ARRAYSIZE(btnExit));
            LoadAppString(IDS_STATUS_READY, statusReady, ARRAYSIZE(statusReady));

            WCHAR lblAction[64], lblGuardFull[64], lblGuardBatt[64], lblGuardProc[64];
            WCHAR btnViewLog[64];
            LoadAppString(IDS_LABEL_ACTION, lblAction, ARRAYSIZE(lblAction));
            LoadAppString(IDS_LABEL_GUARD_FULLSCREEN, lblGuardFull, ARRAYSIZE(lblGuardFull));
            LoadAppString(IDS_LABEL_GUARD_BATTERY, lblGuardBatt, ARRAYSIZE(lblGuardBatt));
            LoadAppString(IDS_LABEL_GUARD_PROCESS, lblGuardProc, ARRAYSIZE(lblGuardProc));
            LoadAppString(IDS_BTN_VIEW_LOG, btnViewLog, ARRAYSIZE(btnViewLog));
            WCHAR lblLog[64];
            LoadAppString(IDS_LABEL_LOG, lblLog, ARRAYSIZE(lblLog));
            WCHAR lblHotkey[64], btnHotkeyCapture[64], hotkeyDisabled[64];
            LoadAppString(IDS_LABEL_HOTKEY, lblHotkey, ARRAYSIZE(lblHotkey));
            LoadAppString(IDS_BTN_HOTKEY_CAPTURE, btnHotkeyCapture, ARRAYSIZE(btnHotkeyCapture));
            LoadAppString(IDS_HOTKEY_DISABLED, hotkeyDisabled, ARRAYSIZE(hotkeyDisabled));
            const int lblGuardProcWidth = ScaleForDpi(175, dpi);
            (void)btnHotkeyCapture;
            (void)hotkeyDisabled;

            // 1. 开机启动
            CreateWindowW(L"STATIC", lblAutorun, WS_VISIBLE | WS_CHILD | SS_CENTERIMAGE, ScaleForDpi(20, dpi), yPos, labelWidth, labelHeight, hWnd, NULL, NULL, NULL);
            CreateWindowW(L"BUTTON", lblEnabled, WS_VISIBLE | WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX, checkboxColX, yPos, chkWidth, labelHeight, hWnd, (HMENU)(INT_PTR)IDC_CHK_AUTORUN, NULL, NULL);
            yPos += lineSpacing;

            // 2. 定时关机
            CreateWindowW(L"STATIC", lblTimed, WS_VISIBLE | WS_CHILD | SS_CENTERIMAGE, ScaleForDpi(20, dpi), yPos, labelWidth, labelHeight, hWnd, NULL, NULL, NULL);
            CreateWindowW(L"BUTTON", lblEnabled, WS_VISIBLE | WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX, checkboxColX, yPos, chkWidth, labelHeight, hWnd, (HMENU)(INT_PTR)IDC_CHK_TIMED_SHUTDOWN, NULL, NULL);
            CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_VISIBLE | WS_CHILD | WS_TABSTOP | ES_NUMBER | ES_CENTER, checkboxColX + ScaleForDpi(65, dpi), yPos, editWidthSmall, editHeight, hWnd, (HMENU)(INT_PTR)IDC_EDIT_SHUTDOWN_HOUR, NULL, NULL);
            CreateWindowW(L"STATIC", lblColon, WS_VISIBLE | WS_CHILD | SS_CENTERIMAGE | SS_CENTER, checkboxColX + ScaleForDpi(100, dpi), yPos, ScaleForDpi(10, dpi), labelHeight, hWnd, NULL, NULL, NULL);
            CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_VISIBLE | WS_CHILD | WS_TABSTOP | ES_NUMBER | ES_CENTER, checkboxColX + ScaleForDpi(115, dpi), yPos, editWidthSmall, editHeight, hWnd, (HMENU)(INT_PTR)IDC_EDIT_SHUTDOWN_MINUTE, NULL, NULL);
            yPos += lineSpacing;

            // 3. 闲置关机
            CreateWindowW(L"STATIC", lblIdle, WS_VISIBLE | WS_CHILD | SS_CENTERIMAGE, ScaleForDpi(20, dpi), yPos, labelWidth, labelHeight, hWnd, NULL, NULL, NULL);
            CreateWindowW(L"BUTTON", lblEnabled, WS_VISIBLE | WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX, checkboxColX, yPos, chkWidth, labelHeight, hWnd, (HMENU)(INT_PTR)IDC_CHK_IDLE_SHUTDOWN, NULL, NULL);
            CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_VISIBLE | WS_CHILD | WS_TABSTOP | ES_NUMBER | ES_CENTER, checkboxColX + ScaleForDpi(65, dpi), yPos, editWidthLarge, editHeight, hWnd, (HMENU)(INT_PTR)IDC_EDIT_IDLE_MINUTES, NULL, NULL);
            CreateWindowW(L"STATIC", lblMinutes, WS_VISIBLE | WS_CHILD | SS_CENTERIMAGE, checkboxColX + ScaleForDpi(130, dpi), yPos, ScaleForDpi(40, dpi), labelHeight, hWnd, NULL, NULL, NULL);
            yPos += lineSpacing;

            // 4. 倒计时
            CreateWindowW(L"STATIC", lblCountdown, WS_VISIBLE | WS_CHILD | SS_CENTERIMAGE, ScaleForDpi(20, dpi), yPos, labelWidth, labelHeight, hWnd, NULL, NULL, NULL);
            CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_VISIBLE | WS_CHILD | WS_TABSTOP | ES_NUMBER | ES_CENTER, checkboxColX, yPos, editWidthLarge, editHeight, hWnd, (HMENU)(INT_PTR)IDC_EDIT_COUNTDOWN_SECONDS, NULL, NULL);
            CreateWindowW(L"STATIC", lblSeconds, WS_VISIBLE | WS_CHILD | SS_CENTERIMAGE, checkboxColX + ScaleForDpi(65, dpi), yPos, ScaleForDpi(40, dpi), labelHeight, hWnd, NULL, NULL, NULL);
            yPos += lineSpacing;

            // 5. 隐藏界面
            CreateWindowW(L"STATIC", lblHide, WS_VISIBLE | WS_CHILD | SS_CENTERIMAGE, ScaleForDpi(20, dpi), yPos, labelWidth, labelHeight, hWnd, NULL, NULL, NULL);
            CreateWindowW(L"BUTTON", lblYes, WS_VISIBLE | WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX, checkboxColX, yPos, chkWidthSmall, labelHeight, hWnd, (HMENU)(INT_PTR)IDC_CHK_HIDE_MAIN_WINDOW, NULL, NULL);
            yPos += lineSpacing;

            // 6. 显示托盘图标
            CreateWindowW(L"STATIC", lblTray, WS_VISIBLE | WS_CHILD | SS_CENTERIMAGE, ScaleForDpi(20, dpi), yPos, labelWidth, labelHeight, hWnd, NULL, NULL, NULL);
            CreateWindowW(L"BUTTON", lblYes, WS_VISIBLE | WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX, checkboxColX, yPos, chkWidthSmall, labelHeight, hWnd, (HMENU)(INT_PTR)IDC_CHK_SHOW_TRAY_ICON, NULL, NULL);
            yPos += lineSpacing;

            // 7. 执行动作（关机/重启/注销/睡眠）
            CreateWindowW(L"STATIC", lblAction, WS_VISIBLE | WS_CHILD | SS_CENTERIMAGE, ScaleForDpi(20, dpi), yPos, labelWidth, labelHeight, hWnd, NULL, NULL, NULL);
            HWND hCombo = CreateWindowW(L"COMBOBOX", L"", WS_VISIBLE | WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                                        checkboxColX, yPos - ScaleForDpi(2, dpi), ScaleForDpi(120, dpi), ScaleForDpi(200, dpi),
                                        hWnd, (HMENU)(INT_PTR)IDC_CMB_ACTION, NULL, NULL);
            if (hCombo) {
                WCHAR actionName[32];
                for (int a = ACT_SHUTDOWN; a <= ACT_MAX; ++a) {
                    LoadAppActionName(a, actionName, ARRAYSIZE(actionName));
                    SendMessage(hCombo, CB_ADDSTRING, 0, (LPARAM)actionName);
                }
            }
            yPos += lineSpacing;

            // 8. 守卫条件（自动触发时生效，手动执行不受影响）
            CreateWindowW(L"STATIC", lblGuardFull, WS_VISIBLE | WS_CHILD | SS_CENTERIMAGE, ScaleForDpi(20, dpi), yPos, labelWidth + ScaleForDpi(40, dpi), labelHeight, hWnd, NULL, NULL, NULL);
            CreateWindowW(L"BUTTON", lblYes, WS_VISIBLE | WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX, checkboxColX + ScaleForDpi(60, dpi), yPos, chkWidthSmall, labelHeight, hWnd, (HMENU)(INT_PTR)IDC_CHK_GUARD_FULLSCREEN, NULL, NULL);
            yPos += lineSpacing;
            CreateWindowW(L"STATIC", lblGuardBatt, WS_VISIBLE | WS_CHILD | SS_CENTERIMAGE, ScaleForDpi(20, dpi), yPos, labelWidth + ScaleForDpi(40, dpi), labelHeight, hWnd, NULL, NULL, NULL);
            CreateWindowW(L"BUTTON", lblYes, WS_VISIBLE | WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX, checkboxColX + ScaleForDpi(60, dpi), yPos, chkWidthSmall, labelHeight, hWnd, (HMENU)(INT_PTR)IDC_CHK_GUARD_BATTERY, NULL, NULL);
            yPos += lineSpacing;
            CreateWindowW(L"STATIC", lblGuardProc, WS_VISIBLE | WS_CHILD | SS_CENTERIMAGE, ScaleForDpi(20, dpi), yPos, ScaleForDpi(175, dpi), labelHeight, hWnd, NULL, NULL, NULL);
            CreateWindowW(L"BUTTON", L"", WS_VISIBLE | WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX, ScaleForDpi(200, dpi), yPos, chkWidthSmall, labelHeight, hWnd, (HMENU)(INT_PTR)IDC_CHK_GUARD_PROCESS, NULL, NULL);
            yPos += lineSpacing - ScaleForDpi(10, dpi);
            CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_VISIBLE | WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL,
                            ScaleForDpi(20, dpi), yPos, guardEditWidth, editHeight,
                            hWnd, (HMENU)(INT_PTR)IDC_EDIT_GUARD_LIST, NULL, NULL);
            yPos += lineSpacing + ScaleForDpi(5, dpi);

            // 8.5 唤出热键（可启用/关闭 + 自定义组合）
            CreateWindowW(L"STATIC", lblHotkey, WS_VISIBLE | WS_CHILD | SS_CENTERIMAGE,
                          ScaleForDpi(20, dpi), yPos, lblGuardProcWidth, labelHeight, hWnd, NULL, NULL, NULL);
            CreateWindowW(L"BUTTON", L"", WS_VISIBLE | WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX,
                          ScaleForDpi(200, dpi), yPos, chkWidthSmall, labelHeight, hWnd,
                          (HMENU)(INT_PTR)IDC_CHK_ENABLE_HOTKEY, NULL, NULL);
            CreateWindowW(L"BUTTON", L"", WS_VISIBLE | WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON,
                          ScaleForDpi(255, dpi), yPos, ScaleForDpi(150, dpi), buttonHeight, hWnd,
                          (HMENU)(INT_PTR)IDC_BTN_HOTKEY_CAPTURE, NULL, NULL);
            yPos += lineSpacing + ScaleForDpi(5, dpi);

            // 8.6 运行日志开关（默认不勾选：不勾选就不生成 log.txt）
            CreateWindowW(L"STATIC", lblLog, WS_VISIBLE | WS_CHILD | SS_CENTERIMAGE,
                          ScaleForDpi(20, dpi), yPos, lblGuardProcWidth, labelHeight, hWnd, NULL, NULL, NULL);
            CreateWindowW(L"BUTTON", L"", WS_VISIBLE | WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX,
                          ScaleForDpi(200, dpi), yPos, chkWidthSmall, labelHeight, hWnd,
                          (HMENU)(INT_PTR)IDC_CHK_ENABLE_LOG, NULL, NULL);
            yPos += lineSpacing + ScaleForDpi(5, dpi);

            // 9. 按钮区域
            int windowWidth = clientRect.right - clientRect.left;
            int totalButtonsWidth = (buttonWidth * 4) + (buttonHorizontalSpacing * 3);
            int btnX = ScaleForDpi(20, dpi);
            (void)totalButtonsWidth;

            CreateWindowW(L"BUTTON", btnSave, WS_VISIBLE | WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, btnX, yPos, buttonWidth, buttonHeight, hWnd, (HMENU)(INT_PTR)IDC_BTN_SAVE_SETTINGS, NULL, NULL);
            btnX += buttonWidth + buttonHorizontalSpacing;
            CreateWindowW(L"BUTTON", btnShutdown, WS_VISIBLE | WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, btnX, yPos, buttonWidth, buttonHeight, hWnd, (HMENU)(INT_PTR)IDC_BTN_SHUTDOWN_NOW, NULL, NULL);
            btnX += buttonWidth + buttonHorizontalSpacing;
            CreateWindowW(L"BUTTON", btnHide, WS_VISIBLE | WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, btnX, yPos, buttonWidth, buttonHeight, hWnd, (HMENU)(INT_PTR)IDC_BTN_HIDE_PROGRAM, NULL, NULL);
            btnX += buttonWidth + buttonHorizontalSpacing;
            CreateWindowW(L"BUTTON", btnExit, WS_VISIBLE | WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, btnX, yPos, buttonWidth, buttonHeight, hWnd, (HMENU)(INT_PTR)IDC_BTN_EXIT_APP, NULL, NULL);
            // “查看日志”单独放在右侧，避免主按钮行过于拥挤
            CreateWindowW(L"BUTTON", btnViewLog, WS_VISIBLE | WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON,
                          windowWidth - ScaleForDpi(20, dpi) - ScaleForDpi(90, dpi), yPos,
                          ScaleForDpi(90, dpi), buttonHeight, hWnd, (HMENU)(INT_PTR)IDC_BTN_VIEW_LOG, NULL, NULL);
            yPos += buttonHeight + ScaleForDpi(15, dpi);

            // 10. 状态栏（三行，SS_LEFT 支持 \r\n 换行）
            CreateWindowExW(WS_EX_CLIENTEDGE, L"STATIC", statusReady,
                WS_VISIBLE | WS_CHILD | SS_LEFT | SS_NOPREFIX,
                ScaleForDpi(20, dpi), yPos, windowWidth - ScaleForDpi(40, dpi), ScaleForDpi(60, dpi), hWnd, (HMENU)(INT_PTR)IDC_STATIC_STATUS, NULL, NULL);

            SetSystemFont(hWnd);

            // 状态栏每秒刷新（定时器归主窗口，WM_DESTROY 中 Kill）
            SetTimer(hWnd, IDT_TIMER_UPDATE_STATUS, TIMER_UPDATE_STATUS_MS, NULL);

            // 按配置注册唤出热键（默认 Ctrl+Alt+Q；可在界面自定义或关闭）
            if (!ApplyHotkeyFromConfig(hWnd) && g_app.config.enable_hotkey) {
                // 启动阶段不弹模态框打断用户，只记录并延后提示（见下方 WM_CREATE 末尾）
                LogWarn(L"startup hotkey unavailable, will notify via tray");
                PostMessage(hWnd, WM_HOTKEY_FAILED_NOTIFY, 0, 0);
            }
            EnsureLogWindowClass();
            break;
        }

        case WM_COMMAND: {
            int wmId = LOWORD(wParam);
            switch (wmId) {
                case IDC_BTN_SAVE_SETTINGS: {
                    GetConfigFromGUI();

                    // 防止“隐藏界面 + 无托盘”导致程序失去所有入口。
                    // 处理方式：尊重用户取消托盘的意图，改为自动关闭“启动时隐藏界面”，
                    // 让主窗口保持可见；而不是把托盘勾选强行改回勾选状态。
                    // 判断“隐藏后是否还有入口”要连热键一起看：只认托盘是不对的。
                    if (g_app.config.hide_main_window && !HasAlternativeEntryAfterHiding()) {
                        ShowResMessage(hWnd, IDS_MSG_HIDE_TRAY_CONFLICT, IDS_TITLE_HINT, MB_OK | MB_ICONWARNING | MB_TOPMOST);
                        g_app.config.hide_main_window = FALSE;
                        SyncTrayAndHideCheckboxes();
                    }

                    // 先判断是否需要立即触发（必须在 SetShutdownTimers 之前，
                    // 否则 SetShutdownTimers 会把 executed_today 置为 TRUE 导致死代码）
                    BOOL needImmediate = FALSE;
                    if (g_app.config.enable_timed_shutdown && !g_app.is_shutdown_pending && !g_app.shutdown_executed_today) {
                        SYSTEMTIME st;
                        GetLocalTime(&st);
                        long nowSec = st.wHour * 3600 + st.wMinute * 60 + st.wSecond;
                        long schedSec = g_app.config.shutdown_hour * 3600 + g_app.config.shutdown_minute * 60;
                        if (nowSec >= schedSec) {
                            needImmediate = TRUE;
                        }
                    }

                    if (!SaveConfig(g_app.config_file_path)) {
                        DWORD err = GetLastError();
                        LogError(L"save config failed, err=%lu", err);
                        WCHAR fmt[256], msg[512], title[128];
                        LoadAppString(IDS_FMT_SAVE_FAIL, fmt, ARRAYSIZE(fmt));
                        LoadAppString(IDS_TITLE_SAVE_FAIL, title, ARRAYSIZE(title));
                        swprintf_s(msg, ARRAYSIZE(msg), fmt, err);
                        MessageBoxW(hWnd, msg, title, MB_OK | MB_ICONERROR | MB_TOPMOST);
                        break;
                    }
                    // 日志开关立即生效：关闭后不再追加、也不会新建 log.txt
                    SetLogEnabled(g_app.config.enable_log);
                    LogInfo(L"config saved");
                    if (!SetAutorun(g_app.config.enable_autorun)) {
                        LogWarn(L"SetAutorun failed, err=%lu", GetLastError());
                        ShowResMessage(hWnd, IDS_MSG_AUTORUN_FAIL, IDS_TITLE_WARNING, MB_OK | MB_ICONWARNING | MB_TOPMOST);
                    }

                    // 托盘图标显隐切换
                    if (g_app.config.show_tray_icon && !g_app.tray_icon_added) {
                        CreateTrayIcon();
                    } else if (!g_app.config.show_tray_icon && g_app.tray_icon_added) {
                        RemoveTrayIcon();
                    }

                    SetShutdownTimers();

                    // 热键可能被修改/关闭，按新配置重注册；失败要明确告知
                    if (!ApplyHotkeyFromConfig(hWnd)) {
                        ShowHotkeyRegisterFailure(hWnd);
                    }
                    // 兜底：保存时（或注册失败后）若已无任何入口，“启动时隐藏界面”必须让位。
                    // 否则下次启动会既看不到窗口、又点不到托盘，程序直接“消失”。
                    if (g_app.config.hide_main_window && !HasAlternativeEntryAfterHiding()) {
                        g_app.config.hide_main_window = FALSE;
                        SyncTrayAndHideCheckboxes();
                        SaveConfig(g_app.config_file_path);
                    }
                    RefreshHotkeyControls();
                    UpdateStatusText();

                    if (needImmediate) {
                        if (AutoTriggerAllowed(IDS_TRIGGER_TIMED)) {
                            EnsureTrayIconVisible();
                            StartShutdownProcess((UINT)g_app.config.countdown_seconds);
                            g_app.shutdown_executed_today = TRUE;
                            UpdateStatusText();
                        }
                    } else {
                        ShowResMessage(hWnd, IDS_MSG_SAVED, IDS_TITLE_HINT, MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
                    }
                    break;
                }
                case IDC_BTN_SHUTDOWN_NOW:
                    RunActionManually();
                    break;
                case IDC_CHK_SHOW_TRAY_ICON:
                case IDC_CHK_HIDE_MAIN_WINDOW: {
                    // 至少要保留一个入口，但**只拦“会让入口全部消失”的情况**。
                    //
                    // 以前这里不分方向：只要“托盘未勾选 且 隐藏已勾选”就把隐藏改回未勾选。
                    // 而 BS_AUTOCHECKBOX 在 BN_CLICKED 之前就已经把用户刚勾上的状态写好了，
                    // 于是“托盘不勾选”时用户点“启动时隐藏界面”——刚勾上就被这条规则改回去，
                    // 看起来就是“这个框点了没反应、根本勾不上”。
                    //
                    // 正确语义：取消托盘时联动取消隐藏（保证仍有托盘入口）；
                    // 反过来在无托盘的情况下想勾隐藏，则明确告诉用户为什么不行。
                    BOOL trayOn = (SendMessage(GetDlgItem(hWnd, IDC_CHK_SHOW_TRAY_ICON), BM_GETCHECK, 0, 0) == BST_CHECKED);
                    BOOL hideOn = (SendMessage(GetDlgItem(hWnd, IDC_CHK_HIDE_MAIN_WINDOW), BM_GETCHECK, 0, 0) == BST_CHECKED);
                    if (trayOn || !hideOn) {
                        break;   // 合法组合（含“无托盘但想隐藏”的反向操作），无需干预
                    }

                    if (wmId == IDC_CHK_SHOW_TRAY_ICON) {
                        // 用户刚取消了托盘。若热键仍然可用，隐藏启动依然能被唤出，放行；
                        // 否则连带取消“启动时隐藏界面”，保证主窗口可见。
                        if (!(g_app.config.enable_hotkey && g_app.hotkey_registered)) {
                            SendMessage(GetDlgItem(hWnd, IDC_CHK_HIDE_MAIN_WINDOW), BM_SETCHECK, BST_UNCHECKED, 0);
                        }
                    } else {
                        // 用户在没有托盘的情况下想勾“启动时隐藏界面”。
                        // 只要热键已注册成功，这就是安全组合，直接放行——
                        // 以前这里无条件改回未勾选，导致“托盘不勾选时这个框根本勾不上”。
                        if (!(g_app.config.enable_hotkey && g_app.hotkey_registered)) {
                            SendMessage(GetDlgItem(hWnd, IDC_CHK_HIDE_MAIN_WINDOW), BM_SETCHECK, BST_UNCHECKED, 0);
                            ShowResMessage(hWnd, IDS_MSG_HIDE_NEEDS_TRAY, IDS_TITLE_HINT,
                                           MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
                        }
                    }
                    break;
                }
                case IDC_CHK_ENABLE_HOTKEY: {
                    BOOL on = (SendMessage(GetDlgItem(hWnd, IDC_CHK_ENABLE_HOTKEY), BM_GETCHECK, 0, 0) == BST_CHECKED);
                    g_app.config.enable_hotkey = on;
                    if (on) {
                        if (!ApplyHotkeyFromConfig(hWnd)) {
                            ShowHotkeyRegisterFailure(hWnd);
                        }
                    } else {
                        UnregisterAppHotkey(hWnd);
                    }
                    RefreshHotkeyControls();
                    break;
                }
                case IDC_BTN_HOTKEY_CAPTURE:
                    // 进入录制状态：此后主窗口的 WM_KEYDOWN 被用于捕获组合
                    g_app.hotkey_capturing = TRUE;
                    SetFocus(hWnd);
                    RefreshHotkeyControls();
                    break;
                case IDC_BTN_VIEW_LOG:
                    ShowLogWindow();
                    break;
                case IDC_BTN_HIDE_PROGRAM:
                    ShowWindow(hWnd, SW_HIDE);   // 总是隐藏后台
                    break;
                case IDC_BTN_EXIT_APP:
                    RemoveTrayIcon();
                    if (g_app.hMainWindow && g_app.hMainWindow != hWnd) {
                        DestroyWindow(g_app.hMainWindow);
                    }
                    if (g_app.hHiddenWindow) {
                        DestroyWindow(g_app.hHiddenWindow);
                    } else {
                        DestroyWindow(hWnd);
                    }
                    break;
                case IDM_TRAY_SHOW_MAIN:
                    ShowMainWindowFromTray();
                    break;
                case IDM_TRAY_SHUTDOWN_NOW:
                    RunActionManually();
                    break;
                case IDM_TRAY_CANCEL_SHUTDOWN:
                    CancelShutdownProcess();
                    UpdateStatusText();
                    break;
                case IDM_TRAY_EXIT:
                    RemoveTrayIcon();
                    if (g_app.hMainWindow) {
                        DestroyWindow(g_app.hMainWindow);
                    }
                    if (g_app.hHiddenWindow) {
                        DestroyWindow(g_app.hHiddenWindow);
                    }
                    break;
            }
            break;
        }

        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            if (!g_app.hotkey_capturing) {
                break; // 未处于录制状态，交回默认处理
            }

            // Esc 取消录制
            if (wParam == VK_ESCAPE) {
                g_app.hotkey_capturing = FALSE;
                RefreshHotkeyControls();
                return 0;
            }

            // 纯修饰键按下先不结束录制，等用户按完主键
            if (IsModifierKey(wParam)) {
                return 0;
            }

            UINT vk = VirtualKeyFromKeyMessage(wParam);
            if (vk == 0) {
                return 0;
            }

            // 读取当前实际按下的修饰键状态
            UINT mods = 0;
            if (GetKeyState(VK_CONTROL) & 0x8000) mods |= MOD_CONTROL;
            if (GetKeyState(VK_MENU) & 0x8000)    mods |= MOD_ALT;
            if (GetKeyState(VK_SHIFT) & 0x8000)   mods |= MOD_SHIFT;
            if ((GetKeyState(VK_LWIN) & 0x8000) || (GetKeyState(VK_RWIN) & 0x8000)) mods |= MOD_WIN;

            if (mods == 0) {
                // 没有修饰键会吞掉普通按键，拒绝并继续等待
                ShowResMessage(hWnd, IDS_MSG_HOTKEY_NEED_MODIFIER, IDS_TITLE_HOTKEY,
                               MB_OK | MB_ICONWARNING | MB_TOPMOST);
                return 0;
            }

            // 记录新组合并立即尝试注册
            UINT oldMods = g_app.config.hotkey_modifiers;
            UINT oldVk = g_app.config.hotkey_vk;
            g_app.config.hotkey_modifiers = mods;
            g_app.config.hotkey_vk = vk;
            g_app.config.enable_hotkey = TRUE;
            g_app.hotkey_capturing = FALSE;

            if (!ApplyHotkeyFromConfig(hWnd)) {
                // 注册失败：回滚到旧组合，避免配置里存下不可用的热键
                g_app.config.hotkey_modifiers = oldMods;
                g_app.config.hotkey_vk = oldVk;
                ApplyHotkeyFromConfig(hWnd);
                ShowHotkeyRegisterFailure(hWnd);
            }
            RefreshHotkeyControls();
            return 0;
        }

        case WM_HOTKEY_FAILED_NOTIFY:
            // 启动时热键注册失败（多半是与其它程序抢同一组合）。
            // 只提示一次并保留配置：不擅自改用户的设置，用户可在界面换组合或关闭。
            if (g_app.config.enable_hotkey && !g_app.hotkey_registered) {
                ShowHotkeyRegisterFailure(hWnd);
            }
            break;

        case WM_HOTKEY:
            // 本程序只占用一个热键（具体 ID 由 hotkey.c 管理）。
            // 语义为“切换”：主窗口可见时按下隐藏，隐藏/最小化时按下呼出。
            if (IsWindowVisible(hWnd) && !IsIconic(hWnd)) {
                ShowWindow(hWnd, SW_HIDE);
            } else {
                ShowWindow(hWnd, SW_SHOW);
                ShowWindow(hWnd, SW_RESTORE);
                SetForegroundWindow(hWnd);
            }
            break;

        case WM_TIMER: {
            if (wParam == IDT_TIMER_UPDATE_STATUS) {
                UpdateStatusText();
            }
            break;
        }

        case WM_CTLCOLORSTATIC: {
            HDC hdc = (HDC)wParam;
            SetTextColor(hdc, RGB(60, 60, 60));       // 深灰，比纯黑柔和
            SetBkMode(hdc, TRANSPARENT);
            return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
        }

        case WM_CLOSE:
            if (!g_app.closeHintShown) {
                g_app.closeHintShown = TRUE;
                WCHAR msg[512];
                WCHAR title[64];
                LoadAppString(IDS_TITLE_HINT, title, ARRAYSIZE(title));
                BuildMinimizeHint(msg, ARRAYSIZE(msg));
                MessageBoxW(hWnd, msg, title, MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
            }
            ShowWindow(hWnd, SW_HIDE);   // 总是隐藏后台
            return 0;   // 阻止 DefWindowProcW 默认 DestroyWindow，程序继续后台运行

        case WM_DESTROY:
            // 主窗口销毁时只清理主窗口资源；托盘生命周期归隐藏窗口（程序锚点）
            KillTimer(hWnd, IDT_TIMER_UPDATE_STATUS);
            UnregisterAppHotkey(hWnd);
            if (g_app.hAppFont && !g_app.hAppFontIsStock) {
                DeleteObject(g_app.hAppFont);
            }
            g_app.hAppFont = NULL;
            g_app.hAppFontIsStock = FALSE;
            break;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

// --- Hidden Window Procedure ---
LRESULT CALLBACK HiddenWindowProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE:
            g_app.hHiddenWindow = hWnd;
            // 监听外部对 config.ini 的修改（手工编辑后无需重启）
            SetTimer(hWnd, IDT_TIMER_WATCH_CONFIG, TIMER_WATCH_CONFIG_MS, NULL);
            break;

        case WM_TIMER:
            if (LOWORD(wParam) == IDT_TIMER_CHECK_IDLE) {
                if (g_app.config.enable_idle_shutdown && !g_app.is_shutdown_pending) {
                    ULONGLONG idle_time_ms = GetIdleTime();
                    ULONGLONG configured_idle_time_ms = (ULONGLONG)g_app.config.idle_minutes * 60ULL * 1000ULL;
                    if (configured_idle_time_ms > 0 && idle_time_ms >= configured_idle_time_ms) {
                        if (AutoTriggerAllowed(IDS_TRIGGER_IDLE)) {
                            EnsureTrayIconVisible();
                            StartShutdownProcess((UINT)g_app.config.countdown_seconds);
                            UpdateStatusText();
                        }
                    }
                }
            } else if (LOWORD(wParam) == IDT_TIMER_CHECK_TIMED_SHUTDOWN) {
                SYSTEMTIME st;
                GetLocalTime(&st);
                DWORD stamp = (DWORD)st.wYear * 10000 + (DWORD)st.wMonth * 100 + (DWORD)st.wDay;

                // Check date change
                if (g_app.last_handled_date_stamp == 0) {
                    g_app.last_handled_date_stamp = stamp;
                }
                if (stamp != g_app.last_handled_date_stamp) {
                    g_app.shutdown_executed_today = FALSE;
                    g_app.last_handled_date_stamp = stamp;
                }

                // Check timed shutdown：计划时刻已过且今天未执行即触发（休眠错过也能补触发）
                if (g_app.config.enable_timed_shutdown && !g_app.shutdown_executed_today && !g_app.is_shutdown_pending) {
                    long current_total_seconds = st.wHour * 3600 + st.wMinute * 60 + st.wSecond;
                    long scheduled_total_seconds = g_app.config.shutdown_hour * 3600 + g_app.config.shutdown_minute * 60;
                    if (current_total_seconds >= scheduled_total_seconds) {
                        if (AutoTriggerAllowed(IDS_TRIGGER_TIMED)) {
                            EnsureTrayIconVisible();
                            StartShutdownProcess((UINT)g_app.config.countdown_seconds);
                            g_app.shutdown_executed_today = TRUE;
                            UpdateStatusText();
                        }
                    }
                }
            } else if (LOWORD(wParam) == IDT_TIMER_WATCH_CONFIG) {
                if (IsConfigChangedOnDisk()) {
                    ReloadConfigFromDisk();
                }
            } else if (LOWORD(wParam) == IDT_TIMER_SHUTDOWN_COUNTDOWN) {
                KillTimer(hWnd, IDT_TIMER_SHUTDOWN_COUNTDOWN);
                // 注销/睡眠由本地执行；关机/重启时系统已在动作中，这里只清理状态
                int action = g_app.self_execute_action;
                OnShutdownCountdownElapsed();
                UpdateStatusText();
                if (action == ACT_SHUTDOWN || action == ACT_RESTART) {
                    PostQuitMessage(0);
                }
            }
            break;

        case WM_ENDSESSION:
            if (wParam == TRUE) {
                KillTimer(hWnd, IDT_TIMER_CHECK_IDLE);
                KillTimer(hWnd, IDT_TIMER_CHECK_TIMED_SHUTDOWN);
                KillTimer(hWnd, IDT_TIMER_SHUTDOWN_COUNTDOWN);
                KillTimer(hWnd, IDT_TIMER_WATCH_CONFIG);
                g_app.is_shutdown_pending = FALSE;
            }
            return 0;
        case WM_COPYDATA:
            // 单实例 IPC：由另一个进程实例转发命令行指令
            return HandleIpcCopyData((COPYDATASTRUCT*)lParam) ? TRUE : FALSE;

        case WM_TRAYICON: {
            // 托盘回调注册在这个隐藏窗口上（见 CreateTrayIcon），
            // 否则主窗口一隐藏就收不到通知——正是“双击图标没反应”的根因。
            UINT uMsg = LOWORD(lParam);
            if (uMsg == WM_LBUTTONDBLCLK || uMsg == WM_LBUTTONDOWN || uMsg == NIN_KEYSELECT) {
                // 双击/单击/键盘选择都唤出：入口只有一条路径，避免“要双击还是单击”的记忆负担
                ShowMainWindowFromTray();
            } else if (uMsg == WM_RBUTTONUP || uMsg == WM_CONTEXTMENU) {
                ShowTrayContextMenu();
            }
            return 0;
        }

        case WM_QUERYENDSESSION:
            return TRUE;
        case WM_DESTROY:
            // 程序锚点销毁：真正退出，删除托盘 + 结束消息循环
            RemoveTrayIcon();
            PostQuitMessage(0);
            break;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}
