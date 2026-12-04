#ifndef CONFIG_H
#define CONFIG_H

#include "common.h"

BOOL LoadConfig(const WCHAR* configPath);
BOOL SaveConfig(const WCHAR* configPath);

#endif // CONFIG_H
