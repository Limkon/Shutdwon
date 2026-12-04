#ifndef GUI_H
#define GUI_H

#include "common.h"

void ApplyConfigToGUI();
void GetConfigFromGUI();
LRESULT CALLBACK MainWindowProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK HiddenWindowProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

void InitTrayIconIfConfigured();
void CleanupTrayIcon();
void EnsureTrayIconVisible();
void UpdateStatusText(void);
// 从磁盘重新加载配置并应用到界面/定时器（热重载）
void ReloadConfigFromDisk(void);
// 拼装“已最小化到托盘”提示（热键文案按当前配置动态生成）
void BuildMinimizeHint(WCHAR* buf, int cch);

#endif // GUI_H
