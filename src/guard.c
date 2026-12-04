#include "../include/guard.h"
#include <tlhelp32.h>   // PROCESSENTRY32W / CreateToolhelp32Snapshot

// --- 电池状态 ---
// 返回值: TRUE 表示正在使用电池（非交流供电）
static BOOL IsOnBattery(void) {
    SYSTEM_POWER_STATUS sps;
    if (GetSystemPowerStatus(&sps) && sps.BatteryFlag != 128) {
        return (sps.ACLineStatus == 0);
    }
    return FALSE; // 台式机/无电池信息时视为交流供电
}

// --- 前台全屏检测 ---
// 判断前台窗口是否铺满其所在显示器，且不属于桌面/任务栏/本进程。
static BOOL IsForegroundFullscreen(void) {
    HWND hFg = GetForegroundWindow();
    if (!hFg) return FALSE;

    // 桌面、任务栏、本程序自身都不算全屏占用
    if (hFg == GetDesktopWindow() || hFg == GetShellWindow()) return FALSE;
    if (hFg == g_app.hMainWindow || hFg == g_app.hHiddenWindow) return FALSE;

    WCHAR cls[64] = {0};
    GetClassNameW(hFg, cls, ARRAYSIZE(cls));
    if (_wcsicmp(cls, L"Shell_TrayWnd") == 0 || _wcsicmp(cls, L"Progman") == 0 ||
        _wcsicmp(cls, L"WorkerW") == 0) {
        return FALSE;
    }

    RECT wr;
    if (!GetWindowRect(hFg, &wr)) return FALSE;

    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    HMONITOR hMon = MonitorFromWindow(hFg, MONITOR_DEFAULTTONEAREST);
    if (!hMon || !GetMonitorInfoW(hMon, &mi)) return FALSE;

    // 允许几个像素误差（部分程序窗口边框画在屏幕外）
    const int tolerance = 2;
    int okLeft = (wr.left <= mi.rcMonitor.left + tolerance);
    int okTop = (wr.top <= mi.rcMonitor.top + tolerance);
    int okRight = (wr.right >= mi.rcMonitor.right - tolerance);
    int okBottom = (wr.bottom >= mi.rcMonitor.bottom - tolerance);

    // 必须完全覆盖显示器，同时排除最小化（坐标为负或未显示）
    if (!(okLeft && okTop && okRight && okBottom)) return FALSE;
    if (wr.right - wr.left < 320 || wr.bottom - wr.top < 240) return FALSE;
    return IsWindowVisible(hFg);
}

// --- 进程检测 ---
// 使用 CreateToolhelp32Snapshot 枚举进程映像名，大小写不敏感。
// 配置值为逗号分隔的列表，如 "render.exe,obs64.exe"。
static BOOL IsWatchedProcessRunning(void) {
    if (g_app.config.guard_process_list[0] == L'\0') return FALSE;

    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap == INVALID_HANDLE_VALUE) return FALSE;

    BOOL found = FALSE;
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);

    if (Process32FirstW(hSnap, &pe)) {
        do {
            // 逐项比对配置列表
            const WCHAR* cursor = g_app.config.guard_process_list;
            while (*cursor != L'\0' && !found) {
                WCHAR item[64];
                int n = 0;
                // 跳过前导空白与逗号
                while (*cursor == L' ' || *cursor == L',' || *cursor == L';') cursor++;
                while (*cursor != L'\0' && *cursor != L',' && *cursor != L';' &&
                       n < (int)ARRAYSIZE(item) - 1) {
                    WCHAR c = *cursor++;
                    // 允许用户带通配前缀 "*"（如 *.exe）
                    if (c == L'*' && n == 0) continue;
                    item[n++] = c;
                }
                item[n] = L'\0';
                // 去掉尾部空白
                while (n > 0 && item[n - 1] == L' ') item[--n] = L'\0';
                if (n > 0 && _wcsicmp(pe.szExeFile, item) == 0) {
                    found = TRUE;
                }
            }
        } while (!found && Process32NextW(hSnap, &pe));
    }
    CloseHandle(hSnap);
    return found;
}

DWORD CheckGuards(void) {
    DWORD reason = GUARD_OK;

    if (g_app.config.guard_skip_fullscreen && IsForegroundFullscreen()) {
        reason |= GUARD_BLOCK_FULLSCREEN;
    }
    if (IsWatchedProcessRunning()) {
        reason |= GUARD_BLOCK_PROCESS;
    }
    if (g_app.config.guard_skip_on_battery && IsOnBattery()) {
        reason |= GUARD_BLOCK_BATTERY;
    }
    return reason;
}

void FormatGuardReason(DWORD reason, WCHAR* buf, int cch) {
    if (!buf || cch <= 0) return;
    buf[0] = L'\0';

    WCHAR part[128];
    WCHAR sep[8];
    LoadAppString(IDS_GUARD_SEPARATOR, sep, ARRAYSIZE(sep));

    if (reason & GUARD_BLOCK_FULLSCREEN) {
        LoadAppString(IDS_GUARD_FULLSCREEN, part, ARRAYSIZE(part));
        wcsncat_s(buf, (size_t)cch, part, _TRUNCATE);
    }
    if (reason & GUARD_BLOCK_PROCESS) {
        LoadAppString(IDS_GUARD_PROCESS, part, ARRAYSIZE(part));
        if (buf[0] != L'\0') wcsncat_s(buf, (size_t)cch, sep, _TRUNCATE);
        wcsncat_s(buf, (size_t)cch, part, _TRUNCATE);
    }
    if (reason & GUARD_BLOCK_BATTERY) {
        LoadAppString(IDS_GUARD_BATTERY, part, ARRAYSIZE(part));
        if (buf[0] != L'\0') wcsncat_s(buf, (size_t)cch, sep, _TRUNCATE);
        wcsncat_s(buf, (size_t)cch, part, _TRUNCATE);
    }
}
