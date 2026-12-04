#include "../include/logfile.h"
#include <stdarg.h>
#include <wchar.h>

// 日志文件路径由 InitLog 写入 g_app（与 config.ini 同目录）
static WCHAR s_logPath[MAX_PATH];
static CRITICAL_SECTION s_logLock;
static BOOL s_logLockReady = FALSE;
// 日志总开关：由 SetLogEnabled 跟随配置。关闭时所有写入直接丢弃，
// 不创建文件、不产生空目录，也不做轮转检查。
static BOOL s_logEnabled = FALSE;

// UTF-16LE 文件头，保证记事本直接打开不乱码
static const unsigned char k_bom[2] = {0xFF, 0xFE};

static void EnsureLock(void) {
    if (!s_logLockReady) {
        InitializeCriticalSection(&s_logLock);
        s_logLockReady = TRUE;
    }
}

// 超过上限就轮转（log.txt -> log.old，重建 log.txt）
static void RotateIfNeeded(void) {
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!GetFileAttributesExW(s_logPath, GetFileExInfoStandard, &fad)) {
        return; // 文件不存在，无需轮转
    }
    ULARGE_INTEGER size;
    size.HighPart = fad.nFileSizeHigh;
    size.LowPart = fad.nFileSizeLow;
    if (size.QuadPart < (ULONGLONG)LOG_MAX_BYTES) {
        return;
    }

    WCHAR oldPath[MAX_PATH];
    if (swprintf_s(oldPath, ARRAYSIZE(oldPath), L"%ls.old", s_logPath) < 0) return;
    DeleteFileW(oldPath); // 覆盖上一份
    MoveFileExW(s_logPath, oldPath, MOVEFILE_REPLACE_EXISTING);
}

static void LogWrite(const WCHAR* level, const WCHAR* fmt, va_list args) {
    if (!s_logEnabled || s_logPath[0] == L'\0') return;
    EnsureLock();

    WCHAR body[1024];
    if (vswprintf_s(body, ARRAYSIZE(body), fmt, args) < 0) {
        wcscpy_s(body, ARRAYSIZE(body), L"<format error>");
    }

    SYSTEMTIME st;
    GetLocalTime(&st);

    EnterCriticalSection(&s_logLock);

    RotateIfNeeded();

    BOOL needBom = (GetFileAttributesW(s_logPath) == INVALID_FILE_ATTRIBUTES);
    FILE* f = NULL;
    if (_wfopen_s(&f, s_logPath, L"ab") != 0 || !f) {
        LeaveCriticalSection(&s_logLock);
        return;
    }
    if (needBom) {
        fwrite(k_bom, 1, sizeof(k_bom), f);
    }

    WCHAR line[1200];
    if (swprintf_s(line, ARRAYSIZE(line), L"[%04d-%02d-%02d %02d:%02d:%02d] [%ls] %ls\r\n",
                   st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
                   level, body) < 0) {
                {
            WCHAR tooLong[96];
            LoadAppString(IDS_FMT_LOG_TOO_LONG, tooLong, ARRAYSIZE(tooLong));
            wcscpy_s(line, ARRAYSIZE(line), tooLong);
        }
    }
    fwrite(line, sizeof(WCHAR), wcslen(line), f);
    fflush(f);
    fclose(f);

    LeaveCriticalSection(&s_logLock);
}

void SetLogEnabled(BOOL enabled) {
    s_logEnabled = enabled;
}

BOOL IsLogEnabled(void) {
    return s_logEnabled;
}

void InitLog(const WCHAR* configPath) {
    EnsureLock();
    if (!configPath) return;

    // 与 config.ini 同目录的 log.txt
    if (swprintf_s(s_logPath, ARRAYSIZE(s_logPath), L"%ls", configPath) < 0) return;
    WCHAR* slash = wcsrchr(s_logPath, L'\\');
    if (!slash) {
        s_logPath[0] = L'\0';
        return;
    }
    *(slash + 1) = L'\0';
    if (wcscat_s(s_logPath, ARRAYSIZE(s_logPath), LOG_FILE_NAME) != 0) {
        s_logPath[0] = L'\0';
        return;
    }
    // 启动日志不在这里写：InitLog 只负责定位路径，此时开关还没跟随配置，
    // 由调用方在 SetLogEnabled 之后决定是否记录启动行。
}

static void LogAt(int levelId, const WCHAR* fmt, va_list args) {
    WCHAR level[16];
    LoadAppString(levelId, level, ARRAYSIZE(level));
    LogWrite(level[0] ? level : L"info", fmt, args);
}

void LogInfo(const WCHAR* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    LogAt(IDS_LOG_LEVEL_INFO, fmt, args);
    va_end(args);
}

void LogWarn(const WCHAR* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    LogAt(IDS_LOG_LEVEL_WARN, fmt, args);
    va_end(args);
}

void LogError(const WCHAR* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    LogAt(IDS_LOG_LEVEL_ERROR, fmt, args);
    va_end(args);
}

// 从文件尾部倒着读，凑够 maxLines 行后正序输出。
int ReadRecentLog(WCHAR* buf, int cch, int maxLines) {
    if (!buf || cch <= 0) return 0;
    buf[0] = L'\0';
    // 日志关闭时不读盘：界面据此显示“日志未启用”，而不是伪装成空日志
    if (!s_logEnabled) return 0;

    FILE* f = NULL;
    if (_wfopen_s(&f, s_logPath, L"rb") != 0 || !f) return 0;

    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return 0;
    }
    long fileSize = ftell(f);
    if (fileSize <= 0) {
        fclose(f);
        return 0;
    }

    // 最多回看 64 KB，避免大文件拖慢界面
    long maxBack = 64L * 1024L;
    long back = (fileSize < maxBack) ? fileSize : maxBack;
    long start = fileSize - back;
    if (start > 0 && (start % 2) != 0) start++; // 对齐 UTF-16 边界

    if (fseek(f, start, SEEK_SET) != 0) {
        fclose(f);
        return 0;
    }
    long wcharCount = (fileSize - start) / (long)sizeof(WCHAR);
    WCHAR* raw = (WCHAR*)calloc((size_t)wcharCount + 1, sizeof(WCHAR));
    if (!raw) {
        fclose(f);
        return 0;
    }
    size_t readCount = fread(raw, sizeof(WCHAR), (size_t)wcharCount, f);
    fclose(f);
    raw[readCount] = L'\0';

    // 跳过 BOM
    WCHAR* text = raw;
    if (readCount > 0 && text[0] == 0xFEFF) text++;

    // 从尾部回数换行
    int lines = 0;
    WCHAR* tail = text + wcslen(text);
    while (tail > text && lines <= maxLines) {
        tail--;
        if (*tail == L'\n') lines++;
    }
    if (lines > maxLines) {
        tail += 2; // 跳过 \r\n
    } else if (tail != text && lines <= maxLines) {
        tail = text; // 整个尾部缓冲区都放得下
    }

    wcsncpy_s(buf, (size_t)cch, tail, _TRUNCATE);
    free(raw);
    return (int)wcslen(buf);
}
