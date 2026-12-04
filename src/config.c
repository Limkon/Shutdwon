#include "../include/config.h"

// --- Helper Functions (internal) ---
static BOOL GetPrivateProfileBoolW(LPCWSTR lpAppName, LPCWSTR lpKeyName, BOOL fDefault, LPCWSTR lpFileName) {
    WCHAR szRet[32];
    GetPrivateProfileStringW(lpAppName, lpKeyName, fDefault ? L"true" : L"false", szRet, ARRAYSIZE(szRet), lpFileName);
    if (_wcsicmp(szRet, L"true") == 0 || _wcsicmp(szRet, L"1") == 0 ||
        _wcsicmp(szRet, L"yes") == 0 || _wcsicmp(szRet, L"on") == 0) {
        return TRUE;
    }
    if (_wcsicmp(szRet, L"false") == 0 || _wcsicmp(szRet, L"0") == 0 ||
        _wcsicmp(szRet, L"no") == 0 || _wcsicmp(szRet, L"off") == 0) {
        return FALSE;
    }
    return fDefault;
}

static void ReadPrivateProfileStrW(LPCWSTR lpAppName, LPCWSTR lpKeyName, LPCWSTR lpDefault,
                                   LPWSTR lpOut, DWORD cchOut, LPCWSTR lpFileName) {
    GetPrivateProfileStringW(lpAppName, lpKeyName, lpDefault, lpOut, cchOut, lpFileName);
}

static void ClampConfig(void) {
    if (g_app.config.shutdown_hour < SHUTDOWN_HOUR_MIN) g_app.config.shutdown_hour = SHUTDOWN_HOUR_MIN;
    if (g_app.config.shutdown_hour > SHUTDOWN_HOUR_MAX) g_app.config.shutdown_hour = SHUTDOWN_HOUR_MAX;
    if (g_app.config.shutdown_minute < SHUTDOWN_MINUTE_MIN) g_app.config.shutdown_minute = SHUTDOWN_MINUTE_MIN;
    if (g_app.config.shutdown_minute > SHUTDOWN_MINUTE_MAX) g_app.config.shutdown_minute = SHUTDOWN_MINUTE_MAX;
    if (g_app.config.idle_minutes < 0) g_app.config.idle_minutes = 0;
    if (g_app.config.idle_minutes > IDLE_MINUTES_MAX) g_app.config.idle_minutes = IDLE_MINUTES_MAX;
    if (g_app.config.countdown_seconds < COUNTDOWN_MIN_SECONDS) g_app.config.countdown_seconds = COUNTDOWN_MIN_SECONDS;
    if (g_app.config.countdown_seconds > COUNTDOWN_MAX_SECONDS) g_app.config.countdown_seconds = COUNTDOWN_MAX_SECONDS;
    // 热键校验：必须有至少一个修饰键（否则会吞掉普通按键），且 vk 必须在可表示范围
    if (g_app.config.hotkey_modifiers & ~(MOD_ALT | MOD_CONTROL | MOD_SHIFT | MOD_WIN)) {
        g_app.config.hotkey_modifiers &= (MOD_ALT | MOD_CONTROL | MOD_SHIFT | MOD_WIN);
    }
    if (g_app.config.hotkey_modifiers == 0) {
        g_app.config.hotkey_modifiers = HOTKEY_DEFAULT_MODIFIERS;
        if (g_app.config.hotkey_vk == 0) g_app.config.hotkey_vk = HOTKEY_DEFAULT_VK;
    }
    if (g_app.config.hotkey_vk == 0 || g_app.config.hotkey_vk > 0xFF) {
        g_app.config.hotkey_vk = HOTKEY_DEFAULT_VK;
    }
    if (g_app.config.action < ACT_SHUTDOWN) g_app.config.action = ACT_SHUTDOWN;
    if (g_app.config.action > ACT_MAX) g_app.config.action = ACT_MAX;
    // 守卫进程列表：只保留可打印字符，防止 INI 注入异常内容
    g_app.config.guard_process_list[ARRAYSIZE(g_app.config.guard_process_list) - 1] = L'\0';
    for (WCHAR* c = g_app.config.guard_process_list; *c; ++c) {
        if (*c == L'\r' || *c == L'\n' || *c == L'\t' || *c == L'"' || *c == L'\'') *c = L' ';
    }
}

static BOOL WriteDefaultConfigFile(const WCHAR* configPath) {
    FILE* f_create = _wfopen(configPath, L"w,ccs=UTF-16LE");
    if (!f_create) {
        DWORD err = GetLastError();
        WCHAR fmt[256];
        WCHAR msg[512];
        WCHAR title[128];
        LoadAppString(IDS_FMT_CONFIG_CREATE_FAIL, fmt, ARRAYSIZE(fmt));
        LoadAppString(IDS_TITLE_CONFIG_FAIL, title, ARRAYSIZE(title));
        swprintf_s(msg, ARRAYSIZE(msg), fmt, err);
        MessageBoxW(NULL, msg, title, MB_OK | MB_ICONERROR | MB_TOPMOST);
        return FALSE;
    }
    fwprintf(f_create, L"[%ls]\n", CONFIG_SECTION_NAME);
    fwprintf(f_create, L"EnableAutorun=%ls\n", g_app.config.enable_autorun ? L"true" : L"false");
    fwprintf(f_create, L"EnableTimedShutdown=%ls\n", g_app.config.enable_timed_shutdown ? L"true" : L"false");
    fwprintf(f_create, L"ShutdownHour=%d\n", g_app.config.shutdown_hour);
    fwprintf(f_create, L"ShutdownMinute=%d\n", g_app.config.shutdown_minute);
    fwprintf(f_create, L"EnableIdleShutdown=%ls\n", g_app.config.enable_idle_shutdown ? L"true" : L"false");
    fwprintf(f_create, L"IdleMinutes=%d\n", g_app.config.idle_minutes);
    fwprintf(f_create, L"CountdownSeconds=%d\n", g_app.config.countdown_seconds);
    fwprintf(f_create, L"HideMainWindow=%ls\n", g_app.config.hide_main_window ? L"true" : L"false");
    fwprintf(f_create, L"ShowTrayIcon=%ls\n", g_app.config.show_tray_icon ? L"true" : L"false");
    fwprintf(f_create, L"Action=%d\n", g_app.config.action);
    fwprintf(f_create, L"GuardSkipFullscreen=%ls\n", g_app.config.guard_skip_fullscreen ? L"true" : L"false");
    fwprintf(f_create, L"GuardSkipOnBattery=%ls\n", g_app.config.guard_skip_on_battery ? L"true" : L"false");
    fwprintf(f_create, L"GuardSkipProcess=%ls\n", g_app.config.guard_skip_process ? L"true" : L"false");
    fwprintf(f_create, L"GuardProcessList=%ls\n", g_app.config.guard_process_list);
    fwprintf(f_create, L"EnableHotkey=%ls\n", g_app.config.enable_hotkey ? L"true" : L"false");
    fwprintf(f_create, L"HotkeyModifiers=%u\n", g_app.config.hotkey_modifiers);
    fwprintf(f_create, L"HotkeyVk=%u\n", g_app.config.hotkey_vk);
    fwprintf(f_create, L"EnableLog=%ls\n", g_app.config.enable_log ? L"true" : L"false");
    fclose(f_create);
    return TRUE;
}

// --- 配置热重载支持 ---
static FILETIME s_configWriteTime = {0, 0};

void RememberConfigTimestamp(void) {
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (GetFileAttributesExW(g_app.config_file_path, GetFileExInfoStandard, &fad)) {
        s_configWriteTime = fad.ftLastWriteTime;
    } else {
        s_configWriteTime.dwLowDateTime = 0;
        s_configWriteTime.dwHighDateTime = 0;
    }
}

BOOL IsConfigChangedOnDisk(void) {
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!GetFileAttributesExW(g_app.config_file_path, GetFileExInfoStandard, &fad)) {
        return FALSE; // 文件被删除或不可读时不做热重载
    }
    return CompareFileTime(&fad.ftLastWriteTime, &s_configWriteTime) != 0;
}

// --- Configuration Functions ---
BOOL LoadConfig(const WCHAR* configPath) {
    WIN32_FIND_DATAW findData;
    HANDLE hFind;
    BOOL needDefault = FALSE;

    g_app.config.enable_autorun = FALSE;
    g_app.config.enable_timed_shutdown = FALSE;
    g_app.config.shutdown_hour = 0;
    g_app.config.shutdown_minute = 0;
    g_app.config.enable_idle_shutdown = FALSE;
    g_app.config.idle_minutes = 0;
    g_app.config.countdown_seconds = 30;
    g_app.config.hide_main_window = FALSE;
    g_app.config.show_tray_icon = TRUE;
    g_app.config.action = ACT_SHUTDOWN;
    g_app.config.guard_skip_fullscreen = TRUE;
    g_app.config.guard_skip_on_battery = FALSE;
    g_app.config.guard_skip_process = FALSE;
    g_app.config.guard_process_list[0] = L'\0';
    g_app.config.enable_hotkey = TRUE;
    g_app.config.hotkey_modifiers = HOTKEY_DEFAULT_MODIFIERS;
    g_app.config.hotkey_vk = HOTKEY_DEFAULT_VK;
    g_app.config.enable_log = LOG_ENABLED_DEFAULT;

    hFind = FindFirstFileW(configPath, &findData);
    if (hFind == INVALID_HANDLE_VALUE) {
        needDefault = TRUE;
    } else {
        // 空文件（如启动写权限测试留下的空文件）也写入默认值
        if (findData.nFileSizeHigh == 0 && findData.nFileSizeLow == 0) {
            needDefault = TRUE;
        }
        FindClose(hFind);
    }
    if (needDefault) {
        if (!WriteDefaultConfigFile(configPath)) {
            return FALSE;
        }
    }

    g_app.config.enable_autorun = GetPrivateProfileBoolW(CONFIG_SECTION_NAME, L"EnableAutorun", g_app.config.enable_autorun, configPath);
    g_app.config.enable_timed_shutdown = GetPrivateProfileBoolW(CONFIG_SECTION_NAME, L"EnableTimedShutdown", g_app.config.enable_timed_shutdown, configPath);
    g_app.config.shutdown_hour = GetPrivateProfileIntW(CONFIG_SECTION_NAME, L"ShutdownHour", g_app.config.shutdown_hour, configPath);
    g_app.config.shutdown_minute = GetPrivateProfileIntW(CONFIG_SECTION_NAME, L"ShutdownMinute", g_app.config.shutdown_minute, configPath);
    g_app.config.enable_idle_shutdown = GetPrivateProfileBoolW(CONFIG_SECTION_NAME, L"EnableIdleShutdown", g_app.config.enable_idle_shutdown, configPath);
    g_app.config.idle_minutes = GetPrivateProfileIntW(CONFIG_SECTION_NAME, L"IdleMinutes", g_app.config.idle_minutes, configPath);
    g_app.config.countdown_seconds = GetPrivateProfileIntW(CONFIG_SECTION_NAME, L"CountdownSeconds", g_app.config.countdown_seconds, configPath);
    g_app.config.hide_main_window = GetPrivateProfileBoolW(CONFIG_SECTION_NAME, L"HideMainWindow", g_app.config.hide_main_window, configPath);
    g_app.config.show_tray_icon = GetPrivateProfileBoolW(CONFIG_SECTION_NAME, L"ShowTrayIcon", g_app.config.show_tray_icon, configPath);
    g_app.config.action = GetPrivateProfileIntW(CONFIG_SECTION_NAME, L"Action", g_app.config.action, configPath);
    g_app.config.guard_skip_fullscreen = GetPrivateProfileBoolW(CONFIG_SECTION_NAME, L"GuardSkipFullscreen", g_app.config.guard_skip_fullscreen, configPath);
    g_app.config.guard_skip_on_battery = GetPrivateProfileBoolW(CONFIG_SECTION_NAME, L"GuardSkipOnBattery", g_app.config.guard_skip_on_battery, configPath);
    g_app.config.guard_skip_process = GetPrivateProfileBoolW(CONFIG_SECTION_NAME, L"GuardSkipProcess", g_app.config.guard_skip_process, configPath);
    g_app.config.enable_hotkey = GetPrivateProfileBoolW(CONFIG_SECTION_NAME, L"EnableHotkey", g_app.config.enable_hotkey, configPath);
    g_app.config.hotkey_modifiers = (UINT)GetPrivateProfileIntW(CONFIG_SECTION_NAME, L"HotkeyModifiers",
                                                                (int)g_app.config.hotkey_modifiers, configPath);
    g_app.config.hotkey_vk = (UINT)GetPrivateProfileIntW(CONFIG_SECTION_NAME, L"HotkeyVk",
                                                         (int)g_app.config.hotkey_vk, configPath);
    g_app.config.enable_log = GetPrivateProfileBoolW(CONFIG_SECTION_NAME, L"EnableLog",
                                                     g_app.config.enable_log, configPath);
    ReadPrivateProfileStrW(CONFIG_SECTION_NAME, L"GuardProcessList", L"",
                           g_app.config.guard_process_list, ARRAYSIZE(g_app.config.guard_process_list), configPath);

    ClampConfig();
    return TRUE;
}

BOOL SaveConfig(const WCHAR* configPath) {
    WCHAR tmpPath[MAX_PATH];
    BOOL ok = FALSE;
    FILE* f = NULL;

    // 每次进入先清空错误码，避免把上一次调用的残留值当成本次失败原因
    SetLastError(ERROR_SUCCESS);
    ClampConfig();

    if (swprintf_s(tmpPath, ARRAYSIZE(tmpPath), L"%ls.tmp", configPath) < 0) {
        SetLastError(ERROR_BUFFER_OVERFLOW);
        return FALSE;
    }

    // 直接生成完整配置文件后原子替换。
    // 不使用 WritePrivateProfileStringW 写回：该 API 有内存缓存，
    // 且“刷新缓存”的重载（前三个参数为 NULL）在成功时同样返回 0，
    // 把它当作失败判断会导致保存永远“失败”。
    if (_wfopen_s(&f, tmpPath, L"w, ccs=UTF-16LE") != 0 || !f) {
        if (GetLastError() == ERROR_SUCCESS) SetLastError(ERROR_OPEN_FAILED);
        return FALSE;
    }

    ok = (fwprintf(f, L"[%ls]\r\n", CONFIG_SECTION_NAME) >= 0);
    ok = ok && (fwprintf(f, L"EnableAutorun=%ls\r\n", g_app.config.enable_autorun ? L"true" : L"false") >= 0);
    ok = ok && (fwprintf(f, L"EnableTimedShutdown=%ls\r\n", g_app.config.enable_timed_shutdown ? L"true" : L"false") >= 0);
    ok = ok && (fwprintf(f, L"ShutdownHour=%d\r\n", g_app.config.shutdown_hour) >= 0);
    ok = ok && (fwprintf(f, L"ShutdownMinute=%d\r\n", g_app.config.shutdown_minute) >= 0);
    ok = ok && (fwprintf(f, L"EnableIdleShutdown=%ls\r\n", g_app.config.enable_idle_shutdown ? L"true" : L"false") >= 0);
    ok = ok && (fwprintf(f, L"IdleMinutes=%d\r\n", g_app.config.idle_minutes) >= 0);
    ok = ok && (fwprintf(f, L"CountdownSeconds=%d\r\n", g_app.config.countdown_seconds) >= 0);
    ok = ok && (fwprintf(f, L"HideMainWindow=%ls\r\n", g_app.config.hide_main_window ? L"true" : L"false") >= 0);
    ok = ok && (fwprintf(f, L"ShowTrayIcon=%ls\r\n", g_app.config.show_tray_icon ? L"true" : L"false") >= 0);
    ok = ok && (fwprintf(f, L"Action=%d\r\n", g_app.config.action) >= 0);
    ok = ok && (fwprintf(f, L"GuardSkipFullscreen=%ls\r\n", g_app.config.guard_skip_fullscreen ? L"true" : L"false") >= 0);
    ok = ok && (fwprintf(f, L"GuardSkipOnBattery=%ls\r\n", g_app.config.guard_skip_on_battery ? L"true" : L"false") >= 0);
    ok = ok && (fwprintf(f, L"GuardSkipProcess=%ls\r\n", g_app.config.guard_skip_process ? L"true" : L"false") >= 0);
    ok = ok && (fwprintf(f, L"GuardProcessList=%ls\r\n", g_app.config.guard_process_list) >= 0);
    ok = ok && (fwprintf(f, L"EnableHotkey=%ls\r\n", g_app.config.enable_hotkey ? L"true" : L"false") >= 0);
    ok = ok && (fwprintf(f, L"HotkeyModifiers=%u\r\n", g_app.config.hotkey_modifiers) >= 0);
    ok = ok && (fwprintf(f, L"HotkeyVk=%u\r\n", g_app.config.hotkey_vk) >= 0);
    ok = ok && (fwprintf(f, L"EnableLog=%ls\r\n", g_app.config.enable_log ? L"true" : L"false") >= 0);

    // fflush + fclose 的错误必须检查，否则磁盘满/配额不足会被静默吞掉
    if (fflush(f) != 0) {
        ok = FALSE;
        SetLastError(ERROR_DISK_FULL);
    }
    if (fclose(f) != 0) {
        ok = FALSE;
        if (GetLastError() == ERROR_SUCCESS) SetLastError(ERROR_WRITE_FAULT);
    }
    f = NULL;

    if (!ok) {
        if (GetLastError() == ERROR_SUCCESS) SetLastError(ERROR_WRITE_FAULT);
        DeleteFileW(tmpPath);
        return FALSE;
    }

    // 原子替换。同一目录内 MoveFileEx 为 rename 语义，不会失败于跨卷；
    // 若被占用，短暂重试后再放弃。
    BOOL moved = FALSE;
    for (int attempt = 0; attempt < 5 && !moved; ++attempt) {
        if (MoveFileExW(tmpPath, configPath, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            moved = TRUE;
        } else if (GetLastError() != ERROR_ACCESS_DENIED && GetLastError() != ERROR_SHARING_VIOLATION) {
            break;
        } else {
            Sleep(20);
        }
    }
    if (!moved) {
        if (GetLastError() == ERROR_SUCCESS) SetLastError(ERROR_ACCESS_DENIED);
        DeleteFileW(tmpPath);
        return FALSE;
    }

    // 自己写完要刷新时间戳，否则会被热重载误判为“外部修改”
    RememberConfigTimestamp();
    SetLastError(ERROR_SUCCESS);
    return TRUE;
}
