#ifndef SYSTEM_OPS_H
#define SYSTEM_OPS_H

#include "common.h"

BOOL IsAutorunEnabled();
BOOL SetAutorun(BOOL enable);
// 重命名以避免与 Windows API InitiateShutdown 冲突
void StartShutdownProcess(UINT countdown);
void CancelShutdownProcess();
// 倒计时结束时调用（注销/睡眠等本地动作在此执行）
void OnShutdownCountdownElapsed(void);
void SetShutdownTimers();
ULONGLONG GetIdleTime();
void InitializeGetLastInputInfo();
void CleanupGetLastInputInfo();

#endif // SYSTEM_OPS_H
