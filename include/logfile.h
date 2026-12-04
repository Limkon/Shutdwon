#ifndef LOGFILE_H
#define LOGFILE_H

#include "common.h"

// 日志总开关（默认关闭）。必须在 InitLog 之前设置：关闭时不会创建 log.txt，
// 所有 LogInfo/LogWarn/LogError 调用都会直接丢弃。
void SetLogEnabled(BOOL enabled);
BOOL IsLogEnabled(void);

// 初始化日志：日志文件与 config.ini 同目录（即主程序所在目录的 log.txt）。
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
