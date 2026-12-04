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

#endif // GUI_H
