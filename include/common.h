#ifndef COMMON_H
#define COMMON_H

#define _WIN32_WINNT 0x0601 // Windows 7+ (XP 已停止支持；需要 GetTickCount64 / 现代 DPI API)
// 移除 UNICODE 和 _UNICODE 定义，因为 CMake 已经在编译器参数中定义了它们
// 避免 warning C4005: macro redefinition

#include <windows.h>
#include <shellapi.h>   // NOTIFYICONDATAW / Shell_NotifyIconW
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <time.h>
#include <io.h>

#include "resource.h"

// --- Constants ---
extern const WCHAR *MAIN_WINDOW_CLASS;
extern const WCHAR *HIDDEN_WINDOW_CLASS;
extern const WCHAR *LOG_WINDOW_CLASS;
extern const WCHAR *MUTEX_NAME;
extern const WCHAR *CONFIG_FILE_BASE_NAME;
extern const WCHAR *CONFIG_SECTION_NAME;

// --- Types ---
// 触发后执行的动作
#define ACT_SHUTDOWN 0 // 关机
#define ACT_RESTART  1 // 重启
#define ACT_LOGOFF   2 // 注销
#define ACT_SLEEP    3 // 睡眠
#define ACT_MAX      3

typedef struct {
    BOOL enable_autorun;
    BOOL enable_timed_shutdown;
    int shutdown_hour;
    int shutdown_minute;
    BOOL enable_idle_shutdown;
    int idle_minutes;
    int countdown_seconds;
    BOOL hide_main_window;
    BOOL show_tray_icon;
    // 1.1.0 新增
    int action;                        // ACT_*：自动触发时执行的动作
    BOOL guard_skip_fullscreen;        // 前台全屏时跳过自动执行
    BOOL guard_skip_on_battery;        // 电池供电时跳过自动执行
    BOOL guard_skip_process;           // 指定进程运行中时跳过
    WCHAR guard_process_list[256];     // 逗号分隔的进程名列表
    // 1.3.2 新增：可自定义的唤出热键
    BOOL enable_hotkey;                // 是否启用全局热键
    UINT hotkey_modifiers;             // MOD_CONTROL / MOD_ALT / MOD_SHIFT / MOD_WIN 组合
    UINT hotkey_vk;                    // 虚拟键码（'Q' -> 0x51）
    // 1.5.1 新增：运行日志开关（默认关闭，用户显式勾选才写 log.txt）
    BOOL enable_log;                   // 是否记录运行日志
} AppConfig;

// --- Application Context ---
typedef BOOL (WINAPI *PFN_GetLastInputInfo)(LPLASTINPUTINFO);

// 所有可变全局状态收敛到单个上下文，便于初始化/清理/测试
typedef struct {
    WCHAR config_file_path[MAX_PATH];
    HWND hMainWindow;
    HWND hHiddenWindow;
    HANDLE hMutex;
    BOOL shutdown_executed_today;
    BOOL is_shutdown_pending;
    DWORD last_handled_date_stamp; // YYYYMMDD, 用于跨天/跨月判断
    AppConfig config;
    // Tray icon runtime state
    NOTIFYICONDATAW nid;
    BOOL tray_icon_added;
    WCHAR status_text[512];
    // GUI runtime state (原 gui.c 文件静态变量)
    HFONT hAppFont;
    BOOL hAppFontIsStock;
    HICON hAppIcon;
    BOOL closeHintShown;
    // System ops runtime state (原 system_ops.c 文件静态变量)
    HMODULE hUser32Module;
    PFN_GetLastInputInfo pfnGetLastInputInfo;
    // 本地化窗口标题缓冲（生命周期与进程一致）
    WCHAR windowTitle[128];
    // 由本地定时器自行执行的动作（注销/睡眠无法交给系统倒计时）
    int self_execute_action;
    HWND hLogWindow;
    // 热键当前是否已注册到主窗口（避免重复注册/注销失败）
    BOOL hotkey_registered;
    BOOL hotkey_capturing;             // 热键录制中：主窗口拦截按键而不是执行默认处理
} AppContext;

extern AppContext g_app;

// --- String helper (从资源表加载本地化字符串) ---
int LoadAppString(int id, WCHAR* buf, int cch);

// --- Tray Icon ---
#define WM_TRAYICON (WM_APP + 1)
#define WM_HOTKEY_FAILED_NOTIFY (WM_APP + 2)  // 启动时热键注册失败，延后提示

// --- Timer intervals (ms) ---
#define TIMER_CHECK_IDLE_MS            (30 * 1000)
#define TIMER_CHECK_TIMED_SHUTDOWN_MS  (60 * 1000)
#define TIMER_UPDATE_STATUS_MS         (1000)
#define TIMER_WATCH_CONFIG_MS          (5000)  // 外部修改 config.ini 的检测间隔

// --- Validation limits ---
#define COUNTDOWN_MIN_SECONDS 0
#define COUNTDOWN_MAX_SECONDS 86400
#define IDLE_MINUTES_MIN 1
#define IDLE_MINUTES_MAX 10080
#define SHUTDOWN_HOUR_MIN 0
#define SHUTDOWN_HOUR_MAX 23
#define SHUTDOWN_MINUTE_MIN 0
#define SHUTDOWN_MINUTE_MAX 59

// --- 热键默认值 ---
#define HOTKEY_DEFAULT_MODIFIERS (MOD_CONTROL | MOD_ALT)
#define HOTKEY_DEFAULT_VK        'Q'

// --- 日志 ---
#define LOG_FILE_NAME   L"log.txt"
#define LOG_MAX_BYTES   (256 * 1024)   // 超过后轮转为 log.txt.old
#define LOG_SHOW_LINES  200            // “查看日志”窗口展示的最大行数
#define LOG_ENABLED_DEFAULT FALSE      // 日志默认关闭：不勾选就不产生 log.txt

#endif // COMMON_H
