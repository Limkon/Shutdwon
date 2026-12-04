#include "../include/ipc.h"
#include "../include/config.h"
#include "../include/system_ops.h"
#include "../include/gui.h"
#include "../include/logfile.h"

// 双击目录里的程序图标时，系统会拉起**第二个进程**；这个进程才拥有前台权限。
// 它必须在转发命令之前把前台权限让给已运行实例，否则对方 SetForegroundWindow 会被
// 系统拒绝，窗口虽然显示出来却压在后台——用户看到的就是“双击了但没反应”。
static void GrantForegroundTo(HWND target) {
    DWORD pid = 0;
    GetWindowThreadProcessId(target, &pid);
    if (pid != 0) {
        AllowSetForegroundWindow(pid);
    }
}

// WM_COPYDATA 携带的载荷：固定魔数 + 命令字，避免误收其他程序的 COPYDATA。
#define IPC_MAGIC 0x53544431u // 'STD1'

typedef struct {
    DWORD magic;
    int   cmd;
} IpcPayload;

// 已运行实例的窗口：优先隐藏窗口（它始终存在），回退主窗口
static HWND FindRunningInstance(void) {
    HWND h = FindWindowW(HIDDEN_WINDOW_CLASS, NULL);
    if (h) return h;
    return FindWindowW(MAIN_WINDOW_CLASS, NULL);
}

// 唤出主窗口并置前：与托盘双击走同一个函数，保证两条入口行为一致
static void BringMainWindowToFront(void) {
    ShowMainWindowFromTray();
}

BOOL HandleIpcCopyData(COPYDATASTRUCT* cds) {
    if (!cds || cds->dwData != IPC_MAGIC || !cds->lpData ||
        cds->cbData < sizeof(IpcPayload)) {
        return FALSE;
    }

    const IpcPayload* payload = (const IpcPayload*)cds->lpData;
    switch (payload->cmd) {
        case IPC_CMD_SHOW:
            LogInfo(L"IPC: show");
            BringMainWindowToFront();
            break;

        case IPC_CMD_CANCEL:
            LogInfo(L"IPC: cancel");
            CancelShutdownProcess();
            UpdateStatusText();
            break;

        case IPC_CMD_SHUTDOWN:
            LogInfo(L"IPC: shutdown");
            EnsureTrayIconVisible();
            StartShutdownProcess((UINT)g_app.config.countdown_seconds);
            UpdateStatusText();
            break;

        case IPC_CMD_SAVE:
            LogInfo(L"IPC: reload");
            ReloadConfigFromDisk();
            break;

        case IPC_CMD_QUIT:
            LogInfo(L"IPC: quit");
            if (g_app.hHiddenWindow) {
                DestroyWindow(g_app.hHiddenWindow); // 隐藏窗口是程序锚点，销毁即退出
            }
            break;

        default:
            return FALSE;
    }
    return TRUE;
}

BOOL SendIpcCommand(int cmd) {
    HWND target = FindRunningInstance();
    if (!target) {
        return FALSE;
    }

    IpcPayload payload;
    payload.magic = IPC_MAGIC;
    payload.cmd = cmd;

    COPYDATASTRUCT cds;
    cds.dwData = IPC_MAGIC;
    cds.cbData = (DWORD)sizeof(payload);
    cds.lpData = (void*)&payload;

    // 先把前台权限让给目标进程，再让它自己唤出窗口
    GrantForegroundTo(target);

    // SendMessageTimeout: 目标进程忙时也不无限阻塞
    DWORD_PTR result = 0;
    LRESULT ok = SendMessageTimeoutW(target, WM_COPYDATA, (WPARAM)g_app.hMainWindow,
                                     (LPARAM)&cds, SMTO_ABORTIFHUNG | SMTO_NORMAL, 3000, &result);
    return (ok != 0);
}

// 命令行开关 -> IPC 命令
static int MapSwitchToCmd(const WCHAR* cmdLine) {
    if (wcsstr(cmdLine, L"--cancel") || wcsstr(cmdLine, L"-c")) return IPC_CMD_CANCEL;
    if (wcsstr(cmdLine, L"--quit") || wcsstr(cmdLine, L"-q")) return IPC_CMD_QUIT;
    if (wcsstr(cmdLine, L"--shutdown") || wcsstr(cmdLine, L"--now")) return IPC_CMD_SHUTDOWN;
    if (wcsstr(cmdLine, L"--reload")) return IPC_CMD_SAVE;
    if (wcsstr(cmdLine, L"--show")) return IPC_CMD_SHOW;
    return 0;
}

BOOL TryDispatchCommandLine(const WCHAR* lpCmdLine) {
    if (!lpCmdLine || lpCmdLine[0] == L'\0') {
        // 无参数：若已有实例在跑，常规行为是唤出该实例
        return SendIpcCommand(IPC_CMD_SHOW);
    }

    int cmd = MapSwitchToCmd(lpCmdLine);
    if (cmd == 0) {
        // 无已知开关，按“唤出新实例主窗口”处理
        return SendIpcCommand(IPC_CMD_SHOW);
    }
    return SendIpcCommand(cmd);
}
