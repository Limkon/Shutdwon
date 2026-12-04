#ifndef LOGFILE_H
#define LOGFILE_H

#include "common.h"

// 初始化日志：日志文件与 config.ini 同目录（%LOCALAPPDATA%\ShutdownTray\log.txt）。
// 传入 config.ini 的完整路径，内部换成同目录的 log.txt。
void InitLog(const WCHAR* configPath);

// 分级写日志（线程安全，带本地时间戳，按行追加）。
// 超过 LOG_MAX_BYTES 时自动轮转：当前文件改名 .old，新建空文件。
void LogInfo(const WCHAR* fmt, ...);
void LogWarn(const WCHAR* fmt, ...);
void LogError(const WCHAR* fmt, ...);

// 读取最后 n 行到 buf（用于界面展示）。返回实际写入的字符数。
int ReadRecentLog(WCHAR* buf, int cch, int maxLines);

#endif // LOGFILE_H
