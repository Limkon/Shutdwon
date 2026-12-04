#ifndef GUARD_H
#define GUARD_H

#include "common.h"

// 守卫判定结果：位掩码，0 表示允许执行
#define GUARD_OK                    0x00000000u
#define GUARD_BLOCK_FULLSCREEN      0x00000001u // 前台全屏（视频/游戏/演示）
#define GUARD_BLOCK_PROCESS         0x00000002u // 指定进程正在运行
#define GUARD_BLOCK_BATTERY         0x00000004u // 使用电池供电

// 检查所有已启用的守卫。返回阻塞原因位掩码（0 = 放行）。
// 只用于「自动触发」场景，用户手动点“立即执行”不走守卫。
DWORD CheckGuards(void);

// 把阻塞原因格式化成人可读文本（用于日志/托盘提示）
void FormatGuardReason(DWORD reason, WCHAR* buf, int cch);

#endif // GUARD_H
