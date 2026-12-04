#ifndef SELFTEST_H
#define SELFTEST_H

#include "common.h"

// 内置自检：直接调用生产代码路径验证关键逻辑，不需要 UI 交互。
// 用法：ShutdownTray.exe --selftest
// 返回：0 = 全部通过，1 = 有失败项，2 = 环境不允许（例如已有实例在运行）
//
// 设计目的：GUI 自动化脆弱且慢，而这里每个断言调用的都是发布版本本身的函数，
// 因此能覆盖“配置读写 / 热键文案 / 提示文本 / 宏校验”这类最容易回归的逻辑。
int RunSelfTest(void);

#endif // SELFTEST_H
