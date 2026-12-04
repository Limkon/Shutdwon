#include "../include/common.h"

// --- Constants Definition ---
const WCHAR *MAIN_WINDOW_CLASS = L"ShutdownAssistantMainWindowClass";
const WCHAR *HIDDEN_WINDOW_CLASS = L"ShutdownAssistantHiddenWindowClass";
const WCHAR *LOG_WINDOW_CLASS = L"ShutdownAssistantLogWindowClass";
const WCHAR *MUTEX_NAME = L"Local\\ShutdownAssistantMutex";
const WCHAR *CONFIG_FILE_BASE_NAME = L"config.ini";
const WCHAR *CONFIG_SECTION_NAME = L"Settings";

// --- Application Context (single global instance) ---
AppContext g_app = {0};

// --- String helper ---
int LoadAppString(int id, WCHAR* buf, int cch) {
    if (!buf || cch <= 0) return 0;
    buf[0] = L'\0';
    return LoadStringW(GetModuleHandleW(NULL), id, buf, cch);
}
