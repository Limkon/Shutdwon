#ifndef IPC_H
#define IPC_H

#include "common.h"

// 命令行请求类型
#define IPC_CMD_SHOW       1 // 唤出主窗口
#define IPC_CMD_CANCEL     2 // 取消已安排的关机/重启/注销/睡眠
#define IPC_CMD_QUIT       3 // 退出程序
#define IPC_CMD_SHUTDOWN   4 // 立即按当前配置执行
#define IPC_CMD_SAVE       5 // 从磁盘重新加载配置并应用（热重载）

// 由已运行实例处理 WM_COPYDATA 请求。
// 返回 TRUE 表示请求已被识别并处理。
BOOL HandleIpcCopyData(COPYDATASTRUCT* cds);

// 向已运行实例发送请求；成功返回 TRUE。
// 若没有实例在运行（窗口不存在），返回 FALSE，调用方可继续本地启动流程。
BOOL SendIpcCommand(int cmd);

// 解析命令行，若包含可由已运行实例处理的指令则发送并返回 TRUE（调用方应直接退出）。
// 支持：--show / --cancel / --quit / --shutdown / --reload
BOOL TryDispatchCommandLine(const WCHAR* lpCmdLine);

#endif // IPC_H
