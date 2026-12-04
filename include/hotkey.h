#ifndef HOTKEY_H
#define HOTKEY_H

#include "common.h"

// 全局热键管理。注册目标是主窗口（WM_HOTKEY 由主窗口过程处理）。
// 主窗口销毁前必须 Unregister。

// 按当前配置注册/重注册热键。
// 返回 TRUE 表示“当前处于期望状态”（已启用且注册成功，或已禁用且确实未注册）。
// 注册失败通常是组合已被其他程序占用，调用方应提示用户。
BOOL ApplyHotkeyFromConfig(HWND hWnd);

// 注销热键（幂等）
void UnregisterAppHotkey(HWND hWnd);

// 把组合格式化为可读文本，如 "Ctrl+Alt+Q"、"Win+Shift+F5"
void FormatHotkey(UINT modifiers, UINT vk, WCHAR* buf, int cch);

// 从键盘消息中解析出虚拟键码（已排除纯修饰键）。返回 0 表示该键不可用作热键。
UINT VirtualKeyFromKeyMessage(WPARAM vk);

// 判断按键是否为修饰键（Ctrl/Alt/Shift/Win）
BOOL IsModifierKey(WPARAM vk);

#endif // HOTKEY_H
