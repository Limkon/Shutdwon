#include "../include/hotkey.h"
#include "../include/logfile.h"

#define HOTKEY_ID 4001

static const UINT kValidModifiers = (MOD_ALT | MOD_CONTROL | MOD_SHIFT | MOD_WIN);

BOOL IsModifierKey(WPARAM vk) {
    switch (vk) {
        case VK_SHIFT:
        case VK_LSHIFT:
        case VK_RSHIFT:
        case VK_CONTROL:
        case VK_LCONTROL:
        case VK_RCONTROL:
        case VK_MENU:
        case VK_LMENU:
        case VK_RMENU:
        case VK_LWIN:
        case VK_RWIN:
            return TRUE;
        default:
            return FALSE;
    }
}

UINT VirtualKeyFromKeyMessage(WPARAM vk) {
    // 纯修饰键不能作为热键主键
    if (IsModifierKey(vk)) return 0;
    // F1-F24、字母、数字、部分功能键可用；其余（如纯 Shift 组合下的符号）也允许
    if (vk == VK_ESCAPE) return 0;      // Esc 保留给“取消录制”
    if (vk > 0xFF) return 0;
    return (UINT)vk;
}

void FormatHotkey(UINT modifiers, UINT vk, WCHAR* buf, int cch) {
    if (!buf || cch <= 0) return;
    buf[0] = L'\0';

    // 顺序固定为 Win/Ctrl/Alt/Shift：与 Windows 自身的写法一致（如 Win+Shift+F5），
    // 且不能随传入的位序变化，否则同一组合在不同入口可能显示成两种样子。
    if (modifiers & MOD_WIN)     wcscat_s(buf, (size_t)cch, L"Win+");
    if (modifiers & MOD_CONTROL) wcscat_s(buf, (size_t)cch, L"Ctrl+");
    if (modifiers & MOD_ALT)     wcscat_s(buf, (size_t)cch, L"Alt+");
    if (modifiers & MOD_SHIFT)   wcscat_s(buf, (size_t)cch, L"Shift+");

    WCHAR keyName[64];
    keyName[0] = L'\0';

    // 字母/数字直接用字符表示，功能键与特殊键走 GetKeyNameTextW 之外的映射表
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) {
        keyName[0] = (WCHAR)vk;
        keyName[1] = L'\0';
    } else if (vk >= VK_F1 && vk <= VK_F24) {
        swprintf_s(keyName, ARRAYSIZE(keyName), L"F%u", vk - VK_F1 + 1);
    } else if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) {
        swprintf_s(keyName, ARRAYSIZE(keyName), L"Num%u", vk - VK_NUMPAD0);
    } else {
        // 其余按键用扫描码换本地化名称（方向键、Home/End、Pause 等）
        UINT scan = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
        LONG lParam = (LONG)(scan << 16);
        // 扩展键需要设置扩展位，否则 GetKeyNameTextW 会取到小键盘的键名
        switch (vk) {
            case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END:
            case VK_PRIOR: case VK_NEXT: case VK_LEFT: case VK_RIGHT:
            case VK_UP: case VK_DOWN: case VK_DIVIDE: case VK_NUMLOCK:
                lParam |= (1L << 24);
                break;
            default:
                break;
        }
        if (GetKeyNameTextW(lParam, keyName, ARRAYSIZE(keyName)) == 0) {
            swprintf_s(keyName, ARRAYSIZE(keyName), L"0x%02X", vk);
        }
    }

    wcscat_s(buf, (size_t)cch, keyName);
}

void UnregisterAppHotkey(HWND hWnd) {
    if (!hWnd) return;
    if (g_app.hotkey_registered) {
        UnregisterHotKey(hWnd, HOTKEY_ID);
        g_app.hotkey_registered = FALSE;
    }
}

BOOL ApplyHotkeyFromConfig(HWND hWnd) {
    if (!hWnd) return FALSE;

    // 先注销旧的，避免“改组合后两个都生效”
    UnregisterAppHotkey(hWnd);

    if (!g_app.config.enable_hotkey) {
        return TRUE; // 用户已关闭热键，处于期望状态
    }

    UINT mods = g_app.config.hotkey_modifiers & kValidModifiers;
    UINT vk = g_app.config.hotkey_vk;

    // 没有修饰键的热键会吞掉普通按键，拒绝注册
    if (mods == 0 || vk == 0) {
        LogWarn(L"hotkey rejected: modifiers=%u vk=%u (need at least one modifier)", mods, vk);
        return FALSE;
    }

    if (!RegisterHotKey(hWnd, HOTKEY_ID, mods | MOD_NOREPEAT, vk)) {
        DWORD err = GetLastError();
        LogWarn(L"RegisterHotKey failed: mods=%u vk=%u err=%lu", mods, vk, err);
        return FALSE;
    }

    g_app.hotkey_registered = TRUE;
    LogInfo(L"hotkey registered: mods=%u vk=%u", mods, vk);
    return TRUE;
}
