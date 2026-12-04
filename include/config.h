#ifndef CONFIG_H
#define CONFIG_H

#include "common.h"

BOOL LoadConfig(const WCHAR* configPath);
BOOL SaveConfig(const WCHAR* configPath);

// 记录配置文件时间戳，供热重载检测（SaveConfig 之后也需要调用）
void RememberConfigTimestamp(void);
// 比较磁盘时间戳与记录值，返回 TRUE 表示文件已被外部修改
BOOL IsConfigChangedOnDisk(void);

#endif // CONFIG_H
