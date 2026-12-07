# Shutdwon 代码全面审计报告

> 审计对象：`Limkon/Shutdwon`（分支 `arena/0a4dd2e4-shutdwon`，基线 `b35bbe2`）
> 审计日期：2026-12-04
> 审计范围：全部源码（`src/*.c`、`include/*.h`、`CMakeLists.txt`、`resources/resource.rc`、`.github/workflows/build.yml`）
> 审计方式：逐文件人工代码审查 + 静态 grep 交叉验证（未在 Windows 上实际编译运行，结论基于代码逻辑与 Win32 API 语义）

---

## 1. 项目快照

| 项 | 内容 |
|---|---|
| 类型 | Windows 托盘应用（Win32 API，C 语言） |
| 功能 | 定时关机、闲置关机、开机自启、托盘常驻、关机倒计时 |
| 代码规模 | 1179 行（`src` 1041 行 + `include` 138 行） |
| 构建 | CMake 3.10+，MSVC，`WIN32` 子系统，C99 |
| 目标系统 | `_WIN32_WINNT 0x0501`（Windows XP） |
| 依赖库 | User32 / Kernel32 / Advapi32 / Shell32 / Gdi32 |
| CI | 仅 `workflow_dispatch` 手动触发的 MSVC 构建，无测试 |
| 仓库状态 | `Shutdown.exe`（45 KB）已提交进 Git；无 `.gitignore`、无 `LICENSE`、README 仅 1 行 |

**文件清单**

```
CMakeLists.txt
README.md
Shutdown.exe          ← 二进制不应入库
include/common.h      59 行  全局类型/变量/常量
include/config.h      15 行  配置 API
include/gui.h         15 行  GUI API
include/resource.h    36 行  控件/定时器 ID
include/system_ops.h  18 行  系统操作 API
src/main.c           195 行  入口、DPI、单实例、消息循环
src/globals.c         27 行  全局变量定义
src/config.c          83 行  INI 配置读写
src/gui.c            481 行  主窗口/隐藏窗口/托盘/状态栏
src/system_ops.c     260 行  关机 API/自启/闲置检测/定时器
resources/resource.rc 41 行  图标 +（注释掉的）版本信息
resources/app.ico
.github/workflows/build.yml
```

**总体评价**：功能闭环完整，关机双方案（原生 API + `shutdown.exe` 回退）、托盘 v4、DPI 感知、单实例等关键点都有考虑，中文注释较详细。但存在 **2 个严重 Bug、若干高危逻辑缺陷**，且工程化（警告、测试、文档、签名）几乎空白。当前状态适合个人工具，不适合分发给他人。

---

## 2. 严重问题（必须修）

### S1. `MessageBoxW` 误用 `%lu` 格式化 — 错误提示显示字面量 `%lu`

- **位置**：`src/main.c:66-70`、`src/config.c:37`
- **现象**：`MessageBoxW` 不做 `printf` 格式化，文本中的 `%lu` 会原样显示，用户看不到错误码，排障信息丢失。
- **修复**：先用 `swprintf_s` / `FormatMessageW` 拼好字符串再传给 `MessageBoxW`，或直接去掉错误码占位。

```c
// 错误示范
MessageBoxW(NULL, L"...错误码: %lu", L"权限不足", ...);
// 正确做法
WCHAR msg[512];
swprintf_s(msg, ARRAYSIZE(msg), L"...错误码: %lu", GetLastError());
MessageBoxW(NULL, msg, L"权限不足", ...);
```

### S2. `RunShutdownCommand` 命令行缓冲区过小（128 字符）

- **位置**：`src/system_ops.c:62-70`
- **问题**：`cmdLine[128]` 需容纳 `GetSystemDirectoryW`（最长 260）+ `\shutdown.exe ` + 参数，实际需要 ~306 字符。`swprintf_s` 会截断/报错，关机命令可能被截断导致执行失败，且返回值未检查。
- **修复**：改为 `WCHAR cmdLine[MAX_PATH + 64];` 并检查 `swprintf_s` 返回值；失败时直接返回 `FALSE`，不要回退到无路径的 `shutdown.exe`（有劫持风险，见 M1）。

### S3. 保存设置时的“立即关机”逻辑是死代码

- **位置**：`src/gui.c:304-332` 与 `src/system_ops.c:223-258`（`SetShutdownTimers`）
- **问题**：保存流程先调 `SetShutdownTimers()`，该函数已按“计划时间 ≤ 当前时间”把 `g_shutdown_executed_today` 置为 `TRUE`；随后保存处理又要求 `!g_shutdown_executed_today` 才触发立即关机——条件永远不满足，保存时落在计划时间窗口内也不会关机。
- **修复**：二选一：(a) 在 `SetShutdownTimers` 之前先做窗口判断；(b) 删除这段重复逻辑，统一由隐藏窗口的 60 秒定时器负责。

### S4. `hide_main_window=TRUE` + `show_tray_icon=FALSE` 时无任何退出/取消入口

- **位置**：`src/gui.c` 托盘与主窗口逻辑、`src/main.c:155-176`
- **问题**：主窗口隐藏、托盘又关闭时，程序完全不可见；关机倒计时一旦启动，用户只能去任务管理器杀进程。更糟的是 `CancelShutdownProcess` 只能从托盘菜单触发。
- **修复**：保存时校验该组合并警告/拒绝；或提供快捷键（如 `Ctrl+Alt+Q`）唤出主窗口；倒计时期间强制显示托盘图标。

---

## 3. 高危问题（建议尽快修）

### H1. `countdown_seconds` 全程无校验，存在整数溢出

- **位置**：`src/config.c:60`（从 INI 直接读入）、`src/gui.c:217`（`_wtoi`）、`src/system_ops.c:169`（`countdown * 1000`）
- **问题**：用户手改 `config.ini` 或在编辑框输入超大值（如 `999999999`）时，`countdown * 1000` 会溢出 `DWORD`，`SetTimer` 间隔变成小值，本地“已关机”状态被过早清除，允许重复触发关机；负数转 `UINT` 后变成极大值，`shutdown -t` 行为异常。
- **修复**：在 `LoadConfig`、`GetConfigFromGUI`、`StartShutdownProcess` 三处统一钳制，例如 `0 ≤ countdown ≤ 86400`（或更严的 `≤ 3600`），超范围时钳制并提示。

### H2. 定时关机用“0–60 秒窗口”判断，休眠/关机盖合盖后会漏触发

- **位置**：`src/gui.c:440-452`（隐藏窗口定时器）、`src/gui.c:318-329`（保存时）
- **问题**：定时器每 60 秒检查一次，仅当 `当前 - 计划 ∈ [0,60]` 才触发。若机器在计划时刻处于睡眠/休眠，唤醒后差值已 >60 秒，当天永远不再触发，只能等到明天。
- **修复**：改为“今天已过计划时刻且今天未执行过”即触发（`diff >= 0 && !executed_today`），并在触发后置位；同时处理跨天重置（见 M4）。

### H3. 开机自启路径未加引号，路径含空格时自启失效

- **位置**：`src/system_ops.c:126-138`（`SetAutorun`）
- **问题**：`RegSetValueExW(REG_SZ, path)` 写入裸路径，如 `C:\My Apps\ShutdownTray.exe`，`Run` 键解析时会在空格处截断。
- **修复**：写入时加引号：`L"\"%s\""`。`IsAutorunEnabled` 的比对也要兼容带引号的旧值。

### H4. `Global\` 互斥量在普通用户下可能创建失败，单实例静默失效

- **位置**：`src/globals.c:5`（`MUTEX_NAME = L"Global\\ShutdownAssistantMutex"`）、`src/main.c:76-89`
- **问题**：`Global\` 命名空间需要 `SeCreateGlobalPrivilege`，普通用户常无此权限，`CreateMutexW` 返回 `NULL` + `ERROR_ACCESS_DENIED`。代码只判断 `ERROR_ALREADY_EXISTS`，失败时继续运行，单实例保护无声失效。
- **修复**：改用 `Local\`（或无前缀）命名空间；并在 `CreateMutexW` 返回 `NULL` 时报错退出。

### H5. 保存配置的返回值被忽略，失败也提示“已保存”

- **位置**：`src/gui.c:304`（`SaveConfig(...)` 返回值未检查）
- **问题**：磁盘满、权限变化、INI 损坏等情况下保存失败，用户仍看到成功提示，设置实际未落盘。
- **修复**：检查返回值，失败时弹错误框并给出 `GetLastError`；成功才提示已保存。

### H6. `SetShutdownTimers` 每次保存都会取消正在进行的倒计时

- **位置**：`src/system_ops.c:223-227`
- **问题**：函数无条件调用 `CancelShutdownProcess()`（内部还会拉起 `shutdown.exe -a` 进程）。用户在倒计时中点“保存设置”，倒计时被静默取消，且每次保存都多 spawn 一个进程。
- **修复**：仅在 `g_is_shutdown_pending` 时才取消，或拆分“重设检查定时器”与“取消倒计时”两个职责。

---

## 4. 中危问题

### M1. 找不到系统目录时回退到裸 `shutdown.exe`（劫持风险）

`src/system_ops.c:69-70`。`GetSystemDirectoryW` 失败概率极低，回退到当前目录搜索会引入 DLL/EXE 劫持面。应直接失败返回。

### M2. 启动时 `SetCurrentDirectoryW(exeDir)` 改变进程工作目录

`src/main.c:47-59`。改变 CWD 会影响相对路径解析并扩大 DLL 劫持面（应用目录本就在搜索顺序中，CWD 更是如此）。建议删除该调用，全部使用绝对路径（配置路径已是绝对路径）。

### M3. `GetModuleFileNameW` 返回值未检查，超长路径被静默截断

`src/main.c:47`、`src/system_ops.c:110,126`。若路径 ≥ `MAX_PATH`，返回值等于 `MAX_PATH` 表示被截断，后续目录切割、配置路径拼接、注册表写入都会错。应检查返回值并在截断时报错；长期可迁移到动态分配（`GetModuleFileNameW(NULL, NULL, 0)` 两段式）。

### M4. 跨天判断只用“月内日” `wDay`

`src/gui.c:433-438`、`src/system_ops.c:252`。仅比较 `wDay`（1–31）在定时器正常运行时能工作，但若进程长时间挂起/休眠，可能错过跨月判断。建议保存完整的 `SYSTEMTIME` 日期或用 `GetLocalTime` 的年月日三元组比较。

### M5. 主窗口可调整大小，但布局是固定坐标

`src/main.c:157` 使用 `WS_OVERLAPPEDWINDOW`（含 `WS_MAXIMIZEBOX`/`WS_THICKFRAME`），而 `src/gui.c:230-291` 的控件是硬编码像素坐标、无 `WM_SIZE` 处理。用户拉大窗口后控件挤在左上角，状态栏宽度也不会跟随。建议改为固定尺寸（`WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX`）或实现 `WM_SIZE` 重排。

### M6. 启用了 Per-Monitor DPI 感知，但布局未做 DPI 缩放

`src/main.c:15-38` 启用了 `PER_MONITOR_AWARE_V2`，但 `430×430` 窗口与控件坐标都是物理像素，在 150%/200% 缩放下界面会显得很小。建议用 `GetDpiForWindow` 按比例缩放尺寸/字体，或改用对话框模板（自动处理 DPI）。

### M7. 控件缺少 `WS_TABSTOP`，键盘导航不可用

`src/gui.c:236-290` 所有按钮/编辑框均未加 `WS_TABSTOP`，Tab 键无法在控件间移动；也无助记符（`&`）、无访问键。建议补齐。

### M8. `FindClose(INVALID_HANDLE_VALUE)` 与空文件问题

`src/config.c:33-52`。`hFind == INVALID_HANDLE_VALUE` 时仍调用 `FindClose`（无害但不规范）；另外 `main.c` 的写权限测试（`_wfopen(..., L"a")`）会先创建一个空 `config.ini`，导致 `LoadConfig` 的“文件不存在则写默认文件”分支永远走不到，空文件与默认配置不一致。建议去掉写权限测试中的建文件副作用，或在 `LoadConfig` 中处理空文件。

### M9. `GetPrivateProfileBoolW` 大小写敏感且缓冲区过小

`src/config.c:4-8`。仅识别小写 `true`，`True`/`TRUE`/`1` 均判为假；`szRet[8]` 对超长值会截断。建议用 `_wcsicmp` 并兼容 `1/yes/on`，或直接用 `GetPrivateProfileIntW` 读 0/1。

### M10. `GetIdleTime` 用 32 位 `GetTickCount`，49.7 天回绕

`src/system_ops.c:209-216`。`GetTickCount` 每 49.7 天回绕一次，差值计算虽能抵消一次回绕，但闲置超过 49 天的场景仍不准确。建议改用 `GetTickCount64`（需 `_WIN32_WINNT ≥ 0x0600`，见 L1）。

### M11. 闲置毫秒数可能溢出

`src/gui.c:422`：`(DWORD)idle_minutes * 60 * 1000`，`idle_minutes` 来自 `_wtoi` 无上限，超大值会溢出成小值导致立即触发。建议钳制 `idle_minutes`（如 1–10080）。

### M12. 字体句柄可能是 Stock Object，`DeleteObject` 误用

`src/gui.c:36-40` 回退到 `GetStockObject(DEFAULT_GUI_FONT)` 时，该句柄不应删除；但 `WM_DESTROY`（`src/gui.c:404`）无条件 `DeleteObject`。实际 `DeleteObject` 对 Stock Object 会失败返回 0，无崩溃，但语义错误。建议用标志位区分。

### M13. “立即关机”使用的是上次保存的配置，而非当前编辑框内容

`src/gui.c:338,354`。用户改了倒计时秒数但没点保存就点“立即关机”，实际用的是旧值，容易误解。建议点击时先 `GetConfigFromGUI()`，或在按钮旁注明“需先保存”。

### M14. 配置文件放在 exe 目录，装到 `Program Files` 必失败

`src/main.c:61-72` + `src/config.c`。标准 Windows 应用应把配置放在 `%LOCALAPPDATA%`。当前设计强制要求 exe 目录可写，装到受保护目录直接拒绝启动。建议迁移到 `%LOCALAPPDATA%\ShutdownTray\config.ini`，并保留对旧路径的兼容读取。

### M15. 退出路径不完整：主窗口从不销毁

`src/gui.c:344-347,365-368` 退出时只销毁隐藏窗口、发 `PostQuitMessage`，主窗口的 `WM_DESTROY`（含字体释放、定时器清理）不会执行，靠进程退出由 OS 回收。建议退出时同时 `DestroyWindow(g_hMainWindow)`，并在 `wWinMain` 清理阶段显式销毁窗口。

---

## 5. 低危 / 代码质量问题

| # | 位置 | 问题 | 建议 |
|---|---|---|---|
| L1 | `include/common.h:3` | `_WIN32_WINNT 0x0501` 锁定 XP（2014 年已停止支持），无法使用 `GetTickCount64`、现代 DPI/任务栏 API | 提升到 `0x0601`（Win7）或 `0x0A00`（Win10），与 CI 的 `windows-latest` 对齐 |
| L2 | `CMakeLists.txt` | 无警告等级（`/W4`）、无 `/WX`、无加固选项（`/GS`、`/DYNAMICBASE`、`/NXCOMPAT`、CFG），C99 与 `swprintf_s`/`_wfopen` 等 MSVC 扩展不匹配 | 设 `C_STANDARD 11`，加 `/W4 /permissive-`，显式开启 ASLR/DEP/CFG |
| L3 | `src/gui.c:18` | `SetSystemFont` 非 `static` 却未在 `gui.h` 声明，符号可见性不一致 | 改为 `static` 或补声明 |
| L4 | `include/config.h` | 内部辅助函数（`GetPrivateProfileBoolW` 等）暴露在头文件，破坏封装 | 改为 `config.c` 内 `static` |
| L5 | `src/system_ops.c` + `include/system_ops.h` | `StopShutdownCountdown` 只是 `CancelShutdownProcess` 的别名，冗余 API | 删除其一，保留一个 |
| L6 | `src/globals.c` + `src/gui.c` | `g_show_tray_icon_active` 只写不读（死变量） | 删除或实际使用 |
| L7 | `include/resource.h` | 图标 ID `101` 与控件 ID `101` 同值（不同命名空间但易混淆）；控件 ID 有空洞（107、111） | 分段编号，图标用 1xx、控件用 1000+ |
| L8 | `src/gui.c` | 魔法数字遍布（`430`、`35`、`30*1000`、`60*1000`、`128` 等） | 抽为命名常量 |
| L9 | `src/main.c:15-38` | DPI 回退分支 `LoadLibraryW(L"user32.dll")` + `FreeLibrary` 冗余（user32 本就已加载） | 用 `GetModuleHandleW` 即可 |
| L10 | `src/system_ops.c:75-77` | `STARTUPINFOW si = { sizeof(si) }` 依赖首成员初始化，虽正确但不直观 | 显式 `si.cb = sizeof(si);` |
| L11 | `src/system_ops.c:88` | `WaitForSingleObject(..., 5000)` 超时后未处理（`STILL_ACTIVE` 被当失败，进程句柄直接关闭） | 检查等待结果，超时则 `TerminateProcess` 或至少注释说明 |
| L12 | `src/gui.c:49-72` | 每次 `CreateTrayIcon` 都 `LoadIconW`，未配对释放（资源图标句柄不应 `DestroyIcon`，但重复加载无缓存） | 缓存图标句柄，退出时不释放（或按文档处理） |
| L13 | `src/config.c:67-83` | `SaveConfig` 逐项写入失败不检查，仅最后 flush 检查；非原子写入，崩溃可能留半截文件 | 先写临时文件再 `MoveFileEx(REPLACE_EXISTING)` 原子替换 |
| L14 | `src/system_ops.c:126-138` | `SetAutorun` 的 `RegSetValueEx`/`RegDeleteValue` 返回值忽略；禁用时仍 `RegCreateKeyEx` 建键 | 检查返回值并记录日志；禁用时用 `RegOpenKeyEx` |
| L15 | `resources/resource.rc` | 版本信息整段注释，无文件版本/公司信息，文件属性页空白 | 启用并填写版本信息 |
| L16 | `src/main.c` | 忽略 `lpCmdLine`，无命令行帮助；无未处理异常过滤 | 至少支持 `--help`/`--version`，加 `SetUnhandledExceptionFilter` |
| L17 | 全局 | 10+ 全局可变状态，无封装、难测试；字符串全硬编码中文，无本地化 | 逐步收敛为 AppContext 结构；字符串进资源文件 |
| L18 | `src/gui.c:394-397` | `WM_CLOSE` 直接隐藏到托盘，无提示，用户可能以为程序已退出 | 首次关闭时提示“已最小化到托盘”，或提供设置项 |
| L19 | `src/gui.c:377-385` | 托盘仅响应双击/左键按下，缺少键盘可达性（`NIN_KEYSELECT`） | 补键盘激活支持 |

---

## 6. 工程化与仓库问题

| # | 问题 | 影响 |
|---|---|---|
| E1 | **无 `.gitignore`**，`Shutdown.exe`、`build/`、`config.ini` 都可能被误提交（`Shutdown.exe` 已在库中） | 仓库膨胀、二进制与源码脱节、无法确认 exe 与源码是否一致 |
| E2 | **无 `LICENSE`** | 默认保留所有权利，他人不能合法使用/分发 |
| E3 | **README 仅 `# Shutdwon`**（标题还拼错：Shutdwon vs Shutdown），无构建/使用说明 | 新人无法上手 |
| E4 | **CI 仅 `workflow_dispatch`**，无 push/PR 触发、无测试、无警告门禁、无 CodeQL | 改动无自动验证，回归靠人肉 |
| E5 | **无测试**（单元/集成/冒烟均无） | 定时/闲置/配置等逻辑无法回归 |
| E6 | **无代码签名**（Authenticode） | 用户运行会触发 SmartScreen 警告，杀软误报率上升 |
| E7 | **无安装/打包**（无 `install()`、无 CPack/Inno Setup） | 分发只能靠手动拷贝 exe |
| E8 | **无 `.editorconfig`/格式化配置** | 风格靠自觉 |
| E9 | `CMakeLists.txt` 未链接 `ComCtl32`（`gui.c` 包含 `<commctrl.h>`） | 目前未直接调用 ComCtl API 所以能编过，但属于隐患；应补链接或去掉包含 |
| E10 | `Shutdown.exe` 与源码版本关系不明（无 tag/release） | 无法追溯二进制来源 |

---

## 7. 做得好的地方（值得保留）

1. **关机双方案**：原生 `InitiateSystemShutdownExW` 优先 + `shutdown.exe` 回退，并处理了 `ERROR_NOT_ALL_ASSIGNED`，比只用命令行更健壮。
2. **防劫持意识**：`RunShutdownCommand` 用 `GetSystemDirectoryW` 拼完整路径，避免当前目录同名 exe 劫持（只差 S2 的缓冲区和 M1 的回退分支）。
3. **托盘细节到位**：`NIM_DELETE` 清幽灵图标、`NIM_SETVERSION` v4、`TrackPopupMenu` 后 `PostMessage(WM_NULL)` 防卡死，都是 Win7 兼容的正确做法。
4. **安全字符串**：全程用 `swprintf_s`/`wcscpy_s`/`ARRAYSIZE`，未发现 `strcpy`/`sprintf` 类危险调用。
5. **句柄管理基本完整**：Token、进程、注册表键、查找句柄、菜单、字体在正常路径下都关闭（问题在异常路径，见 M8/L11）。
6. **DPI 感知**：主动启用 `PER_MONITOR_AWARE_V2` 并回退到 `SetProcessDPIAware`，方向正确（只差布局缩放）。
7. **单实例**：互斥量 + `FindWindow` 唤起已运行实例，体验好（只差 H4 的命名空间）。
8. **中文注释详尽**，关键取舍（双方案、托盘 v4、字体回退）都有说明。

---

## 8. 修复优先级建议

**P0（本次必须修）**
- S1 `%lu` 误用、S2 缓冲区过小、S3 死代码、S4 无入口组合校验
- H1 倒计时钳制、H5 保存返回值检查

**P1（下个版本）**
- H2 定时触发改为 `>=` 语义、H3 自启引号、H4 互斥量命名空间、H6 取消逻辑收敛
- M2 去掉 `SetCurrentDirectory`、M5 固定窗口尺寸、M14 配置迁移到 `%LOCALAPPDATA%`
- E1 `.gitignore` + 移除 `Shutdown.exe`、E2 `LICENSE`、E3 README、E4 CI 改为 push/PR 触发

**P2（持续改进）**
- L1 提升 `_WIN32_WINNT`、L2 警告与加固选项、L15 版本信息、E5 补冒烟测试、E6 代码签名
- M6 DPI 布局缩放、M7 键盘导航、L17 本地化

---

## 9. 附：审计方法与局限

- 本报告基于静态代码审查，未在 Windows 环境实际编译运行；涉及 Win32 API 语义（如 `TrackPopupMenu` 的 `WM_COMMAND`、`GetSysColorBrush` 共享画刷、`LoadIcon` 句柄所有权）均按官方文档理解。
- 未做动态分析（无 ProcMon/WinDbg/杀软沙箱），未验证 `Shutdown.exe` 与源码的一致性。
- 行号基于当前分支 `arena/0a4dd2e4-shutdwon` 的文件内容，修复后行号会漂移，建议以符号名为准定位。

---

*审计人：Arena Agent · 2026-12-04*

---

## 10. 修复与验证附录（2026-12-04 更新）

本节记录针对上文各项的处理结果。代码已提交到 `arena/0a4dd2e4-shutdwon`，
并通过 GitHub Actions 在 `windows-latest` 上完成真实 MSVC 编译验证。

### 10.1 缺陷项处理

| 编号 | 状态 | 处理方式 |
|---|---|---|
| S1 `%lu` 误用 | 已修复 | 全部改为先 `swprintf_s` 拼串再 `MessageBoxW`；格式化模板集中在 STRINGTABLE |
| S2 命令行缓冲 | 已修复 | `cmdLine[MAX_PATH + 64]`，检查 `swprintf_s` 返回值，失败即返回 |
| S3 立即关机死代码 | 已修复 | 窗口判断前移到 `SetShutdownTimers()` 之前 |
| S4 无入口组合 | 已修复 | 保存时自动开启托盘并告警 + `Ctrl+Alt+Q` 热键兜底 |
| H1 倒计时溢出 | 已修复 | `LoadConfig` / `GetConfigFromGUI` / `StartShutdownProcess` 三处钳制 |
| H2 60 秒窗口漏触发 | 已修复 | 改为 `now >= scheduled && !executed_today` 语义 |
| H3 自启未加引号 | 已修复 | 写带引号路径，读取兼容旧值 |
| H4 `Global\` 互斥 | 已修复 | 改 `Local\`，创建失败报错退出 |
| H5 保存返回值忽略 | 已修复 | 检查返回值 + 错误码提示；写入改为临时文件原子替换 |
| H6 保存取消倒计时 | 已修复 | 仅 `is_shutdown_pending` 时取消 |
| M1 裸命令回退 | 已修复 | 系统目录不可用直接失败 |
| M2 `SetCurrentDirectory` | 已修复 | 已移除，改用显式全路径 |
| M3 `GetModuleFileNameW` | 已修复 | 检查 0 / `>= MAX_PATH` |
| M4 跨天判断 | 已修复 | 改用 `yyyymmdd` 时间戳比较 |
| M5 可调整大小 | 已修复 | 固定尺寸窗口 |
| M6 DPI 布局 | 已修复 | `GetDpiForWindow` + `MulDiv` 全量缩放 |
| M7 键盘导航 | 已修复 | 控件补 `WS_TABSTOP` |
| M8 `FindClose` / 空文件 | 已修复 | 校验句柄，空文件重写默认值 |
| M9 布尔解析 | 已修复 | 多格式不区分大小写，缓冲扩至 32 |
| M10 `GetTickCount` | 已修复 | 改用 `GetTickCount64` |
| M11 闲置毫秒溢出 | 已修复 | `ULONGLONG` 运算 |
| M12 字体句柄 | 已修复 | stock font 标记，避免误删 |
| M13 立即关机用旧配置 | 已修复 | 触发前 `GetConfigFromGUI()` |
| M14 配置在 exe 目录 | 已修复 | `%LOCALAPPDATA%\ShutdownTray`，兼容旧路径迁移 |
| M15 退出路径不完整 | 已修复 | 主窗口与隐藏窗口都销毁，托盘先清理 |
| L1 `_WIN32_WINNT` | 已修复 | 提升到 `0x0601` |
| L2 编译加固 | 已修复 | C11 + `/W4 /permissive- /GS /sdl` + ASLR/DEP |
| L3–L7 封装/冗余/死变量 | 已修复 | `SetSystemFont` 转 `static`、helper 内聚、删别名与死变量、ID 分段 |
| L8 魔法数字 | 已修复 | 关键间隔与限制抽为 `common.h` 常量 |
| L9 DPI 回退冗余 | 已修复 | 用 `GetModuleHandleW` |
| L10 `STARTUPINFOW` | 已修复 | 显式 `ZeroMemory` + `si.cb = sizeof(si)` |
| L11 等待超时 | 已修复 | 超时 `TerminateProcess` 并报错 |
| L12 图标缓存 | 已修复 | 图标句柄缓存于 `g_app.hAppIcon` |
| L13 非原子保存 | 已修复 | 临时文件 + `MoveFileEx(REPLACE_EXISTING\|WRITE_THROUGH)` |
| L14 注册表返回值 | 已修复 | 检查返回值，`ENABLE` 失败上报界面 |
| L15 版本信息 | 已修复 | `VS_VERSION_INFO` 启用 |
| L16 命令行/异常过滤 | 已修复 | `--help` / `--version` + `SetUnhandledExceptionFilter` |
| L17 全局状态/本地化 | 已修复 | 全部可变全局收敛为 `AppContext g_app`；界面文案进 STRINGTABLE |
| L18 关闭无提示 | 已修复 | 首次关闭提示可再次唤出方式 |
| L19 托盘键盘可达 | 已修复 | 支持 `NIN_KEYSELECT` |

### 10.2 工程化项处理

| 编号 | 状态 | 处理方式 |
|---|---|---|
| E1 `.gitignore` / 二进制入库 | 已修复 | 新增 `.gitignore`，`Shutdown.exe` 移出版本库 |
| E2 `LICENSE` | 已修复 | 新增 MIT |
| E3 README | 已修复 | 重写：功能/构建/使用/配置/签名/本地化/测试 |
| E4 CI | 已修复 | push + PR 自动构建；新增 tag 触发的 release 工作流 |
| E5 测试 | 已修复 | `tests/smoke_test.py`：布局/括号平衡/全局收敛/本地化一致性/回归断言 |
| E6 代码签名 | 已交付脚本 | `scripts/sign.ps1`（signtool, SHA-256 + RFC3161 时间戳 + verify）、`scripts/sign.sh`（osslsigncode）；无证书，故未实际签名 |
| E7 打包 | 已修复 | CMake `install()` + CPack ZIP；release 工作流产出 `ShutdownTray-vX.Y.Z.zip` |
| E8 格式化 | 已修复 | 新增 `.editorconfig` |
| E9 `ComCtl32` | 已修复 | 已链接 |
| E10 版本可追溯 | 已修复 | 打标签 `v1.0.0`，release 页发布构建产物 |

### 10.3 实际验证结果

- GitHub Actions `Build Windows MSVC`（PR #1，提交 `bb5b488`）：**success** —— 配置、编译、冒烟测试、上传产物全部通过。
- `Release` 工作流（标签 `v1.0.0`）：**success** —— 发布 `ShutdownTray-v1.0.0.zip`（26,465 字节）。
- 冒烟测试：`RESULT: OK`。

编译期发现并修正的真实问题（静态审查未发现）：`static LONG CALLBACK UnhandledExceptionFilter`
与 Win32 导出的 `UnhandledExceptionFilter` 同名，MSVC 报 `C2491: definition of dllimport function not allowed`，
已改名 `AppUnhandledExceptionFilter`。

### 10.4 仍存局限

- 未在真实 Windows 桌面做交互式运行测试（托盘交互、关机触发、DPI 多屏切换），仅完成编译与静态回归。
- 无 Authenticode 证书，签名脚本未在真实证书上验证；`.github/workflows/release.yml` 中配置
  `WINDOWS_CERT_PFX_BASE64` / `WINDOWS_CERT_PFX_PASSWORD` 两个 Secrets 后即可自动签名。
- STRINGTABLE 目前只有中文简体一份，新增语言需复制资源块并切换线程 UI 语言。

---

## 11. 1.1.0 功能拓展记录（2026-12-04）

在 1.0.0 全量修复基础上，按"先防误伤、再堆功能"的思路落地三项。

### 11.1 动作可选

- `AppConfig.action`（`ACT_SHUTDOWN` / `ACT_RESTART` / `ACT_LOGOFF` / `ACT_SLEEP`），界面下拉选择。
- 关机/重启走系统倒计时（`InitiateSystemShutdownExW` 的 reboot 参数 / `shutdown.exe -r`）；
- 注销/睡眠无系统倒计时接口，改由本地定时器到点执行 `OnShutdownCountdownElapsed()`
  （`ExitWindowsEx` / `SetSuspendState`，需链接 `PowrProf`）。
- 状态栏倒计时文本改为"倒计时：进行中（动作名，N 秒后执行）"。

### 11.2 守卫条件（防误关机）

新增 `src/guard.c`：

| 守卫 | 实现 |
|---|---|
| 前台全屏 | `GetForegroundWindow` + `GetMonitorInfoW` 比较窗口矩形与显示器矩形（容差 2px），排除桌面/任务栏/本程序 |
| 指定进程 | `CreateToolhelp32Snapshot` 枚举进程名，逗号分隔列表，大小写不敏感 |
| 电池供电 | `GetSystemPowerStatus` 的 `ACLineStatus == 0` |

设计取舍：**自动触发过守卫，手动执行不过守卫**。守卫的目的是防误伤，不是防用户本人。
被拦截时写 `warn` 日志 + 托盘气泡（`NIF_INFO`），不弹模态框打断用户。

### 11.3 环形日志

新增 `src/logfile.c`：

- 路径 `%LOCALAPPDATA%\ShutdownTray\log.txt`，UTF-16LE + BOM（记事本友好）；
- 超过 256 KB 轮转为 `log.txt.old`；
- `CRITICAL_SECTION` 串行化写入，避免多线程交错；
- 界面「查看日志」按钮打开只读窗口，从文件尾部倒读最多 64 KB / 200 行。

### 11.4 编译期发现并修复的问题

| 问题 | 原因 | 修复 |
|---|---|---|
| `PROCESSENTRY32W` 未定义 | 漏包含 `<tlhelp32.h>` | 补包含 |
| `'&&': not valid as right operand has type 'void'` | `WritePrivateProfileStrW` 误声明 `void` | 改为返回 `BOOL` |
| `UpdateStatusText` 重定义 | 新增代码调用点早于定义 | 补前置声明并统一 `(void)` 形参 |
| `LNK2019: SetSuspendState` | 未链接电源管理库 | CMake 增加 `PowrProf` |

### 11.5 冒烟测试增补

新增 11 项断言：守卫模块存在性与三个判定来源、三处自动触发均经过 `AutoTriggerAllowed`、
手动执行绕过守卫、日志分级/轮转/串行化、注销睡眠动作实现、版本号 CMake 与 rc 一致性。
当前 `RESULT: OK`（共 60+ 项检查）。

---

## 12. 1.2.0 集成能力记录（2026-12-04）

### 12.1 单实例 IPC

新增 `src/ipc.c`，用 `WM_COPYDATA` 把命令转发给已运行实例：

| 命令 | 行为 |
|---|---|
| （无参数）/ `--show` | 唤出并置前主窗口 |
| `--cancel` | 取消已安排的动作（关机/重启/注销/睡眠） |
| `--shutdown` / `--now` | 立即按当前配置执行 |
| `--reload` | 重新加载 `config.ini` |
| `--quit` | 退出运行中的实例 |

设计要点：

- 载荷结构体含固定魔数 `IPC_MAGIC`，`HandleIpcCopyData` 先校验 `dwData` 与 `cbData` 再处理，
  避免误收其他程序的 `WM_COPYDATA`；
- 接收端是**隐藏窗口**（程序锚点，启动后始终存在），而非主窗口（可能被销毁重建）；
- 发送端用 `SendMessageTimeoutW(..., SMTO_ABORTIFHUNG, 3000ms)`，目标进程无响应时不会卡住 shell 脚本；
- 转发发生在创建任何窗口之前，因此第二个进程不会闪一下窗口再退出；
- 互斥量已存在但窗口尚未创建（另一个实例正在启动）时走兜底分支直接退出。

### 12.2 配置热重载

- `config.c` 记录 `config.ini` 的 `ftLastWriteTime`（`RememberConfigTimestamp`），
  `IsConfigChangedOnDisk` 用 `CompareFileTime` 比对；
- 隐藏窗口 `IDT_TIMER_WATCH_CONFIG`（5 秒）触发检测，变化则 `ReloadConfigFromDisk()`；
- `SaveConfig` 写完后刷新时间戳，避免自身写入被下一轮判定为“外部修改”导致重复重载；
- 重载时重算 `shutdown_executed_today`（`now >= sched`），防止刷新配置造成当天重复执行或漏执行；
- 重载路径统一走 `LoadConfig → SetAutorun → 托盘显隐 → ApplyConfigToGUI → SetShutdownTimers → UpdateStatusText`，
  与保存路径保持一致，避免两条路径行为漂移。

### 12.3 接口调整

`UpdateStatusText()` 由 `static` 提升为公开 API（`include/gui.h`），使 IPC 取消后能立即刷新状态栏文本。

### 12.4 验证

- PR #1 CI（MSVC 编译 + 冒烟测试）：**success**，一次编译通过，无告警；
- 冒烟测试新增 9 项断言（IPC 机制、魔数校验、命令行映射、时间戳跟踪、监视定时器、重载可达性），
  当前 `RESULT: OK`。

---

## 13. 1.2.1 界面乱码修复（2026-12-04）

### 13.1 现象

1.1.0 之后所有界面中文显示为 `å®šæ—¶é—²ç½®å…³æœºåŠ©æ‰‹` 一类字符（标题栏、标签、按钮、状态栏全部受影响）。

### 13.2 根因

`resources/resource.rc` 保存为**无 BOM 的 UTF-8**，而 `rc.exe` 默认按**系统 ANSI 代码页**
（中文 Windows 为 GBK/936）解释字符串字面量。于是「定」的 UTF-8 三字节 `E5 AE 9A`
被拆成三个独立 GBK 字符，输出到资源段就变成 `å®š`。

这是 1.1.0 引入的回归：1.0.0 时界面文案硬编码在 `.c` 中，受 CMake 的 `/utf-8` 保护；
搬迁到 `.rc` 后，那一层保护不复存在（`/utf-8` 只作用于 C/C++ 编译单元，不作用于 `rc.exe`）。

### 13.3 修复

| 措施 | 说明 |
|---|---|
| 写入 UTF-8 BOM | `rc.exe` 依 BOM 判定源文件编码，这是最可靠的方式 |
| `#pragma code_page(65001)` | 双保险，必须位于所有字符串字面量之前 |
| 冒烟测试 23 项编码断言 | BOM 存在、pragma 在 STRINGTABLE 之前、所有源文件均为合法 UTF-8 |
| `tests/verify_resources.py` | **在编译产物中**断言 8 条界面字符串以正确 UTF-16LE 存在，且不含 `å®š` 等乱码标记 |

关键教训：**编译通过 ≠ 字符串正确**。`rc.exe` 遇到编码问题不会报错，只会静默产出乱码。
因此验证必须在产物层面做，而不能只检查源码。

### 13.4 过程中踩的第二个坑

`verify_resources.py` 首次接入 CI 后仍然失败，但**没有任何可读输出**。
原因不在资源文件，而在验证器自身：Windows runner 的控制台/管道默认使用 ANSI 代码页，
Python 打印中文断言时抛 `UnicodeEncodeError` 直接崩溃，CI 只能看到 `exit code 1`。

修复：脚本内 `sys.stdout.reconfigure(encoding="utf-8", errors="replace")`，
并在工作流全局设置 `PYTHONUTF8=1` / `PYTHONIOENCODING=utf-8`。

这条值得单独记录 —— 排查中一度误以为是 BOM 没有进 git（实测 `git show HEAD:resources/resource.rc`
首字节确为 `EF BB BF`），差点走错方向。

### 13.5 验证

- PR #1 CI：**success**，`Smoke test` 步骤（含 `verify_resources.py`）全部通过；
- 冒烟测试：`RESULT: OK`；
- 产物层面确认：exe 内含 `定时闲置关机助手`（`9a5b f665 f295 6e7f …`）、`保存设置`、
  `立即执行`、`开机启动:`、`闲置关机:`、`显示托盘图标:`、`退出程序`、`程序启动失败` 的正确 UTF-16LE 字节。

---

## 14. 1.2.2 保存设置永远失败（2026-12-04）

### 14.1 现象

点“保存设置”必弹错误框：

```
保存失败
保存配置失败，错误码：2
请检查磁盘空间与文件权限。
```

不论磁盘是否充足、权限是否正常，**每次**都失败。

### 14.2 根因：把“刷新缓存”的返回值当成失败

`SaveConfig` 用下面这行判断写入是否成功：

```c
if (!ok || WritePrivateProfileStringW(NULL, NULL, NULL, tmpPath) == 0) {
    return FALSE;   // 永远命中
}
```

MSDN 对 `WritePrivateProfileString` 的返回值写得很明确：

> If the function fails, **or if it flushes the cached version** of the most recently
> accessed initialization file, **the return value is zero**.

而 `NULL, NULL, NULL` 这一组参数正是“刷新该 INI 的缓存”的重载 ——
**它成功时同样返回 0**。因此这个 `== 0` 永远为真，保存流程 100% 走进失败分支。

### 14.3 错误码 2 是误导

弹窗显示的 `ERROR_FILE_NOT_FOUND` 并非本次失败的真实原因，而是 `CopyFileW`
（把现有配置复制成临时文件做基底）失败后**残留在 last-error 里的旧值**。
`SaveConfig` 自身没有任何一处调用 `SetLastError`，界面直接读 `GetLastError()`
自然读到别处留下的脏值。

这条比 bug 本身更值得记：**错误码必须由出错的那一层显式设置**，
否则日志和用户反馈都会指向错误方向。本次排查中它一度把人引向“文件被删了”的猜测。

### 14.4 修复

| 措施 | 理由 |
|---|---|
| 弃用 profile API 写回，直接生成完整 ini 文本（UTF-16LE） | 消除缓存语义陷阱；也避免 profile API 依赖进程工作目录/跨卷 rename 的问题 |
| 检查 `fflush` / `fclose` 返回值 | 磁盘满、配额不足不再被静默吞掉 |
| `MoveFileEx` 对 `ACCESS_DENIED`/`SHARING_VIOLATION` 重试 5 次 × 20ms | 杀软扫描或编辑器占用时不再一次失败就放弃 |
| 入口 `SetLastError(ERROR_SUCCESS)`，每条失败路径显式 `SetLastError(真实码)` | 错误码不再残留，界面提示可信 |
| 成功写 `info` 日志、失败写 `error` 日志（含错误码） | 用户下次报“保存失败”时，`log.txt` 里直接有依据 |

### 14.5 验证

- PR #1 CI（MSVC 编译 + 产物级资源验证 + 冒烟测试）：**success**；
- 冒烟测试新增 6 项断言：禁止出现 `WritePrivateProfileStringW(NULL, NULL, NULL`、
  必须使用 `fwprintf` + `ccs=UTF-16LE`、必须检查 `fflush`/`fclose`、
  必须原子替换、必须具备 `SetLastError` 语义、必须刷新时间戳。

### 14.6 附带修复：仓库历史对齐

本轮排查时发现沙箱内本地 `.git` 被重置回初始提交 `b35bbe2`，
此前 1.0.0–1.2.1 的全部提交只存在于远端。为避免覆盖远端历史，
采用 `git reset --soft origin/<branch>` 将本地分支对齐远端后再重新提交，
未使用任何强制推送。

---

## 15. 1.3.0 配置位置改回便携式（2026-12-04）

### 15.1 变更

按用户要求，取消 `%LOCALAPPDATA%\ShutdownTray` 方案，配置与日志**统一放在主程序同目录**：

| 项目 | 位置 |
|---|---|
| 配置 | `<exe目录>\config.ini` |
| 日志 | `<exe目录>\log.txt`（及轮转文件 `log.txt.old`） |
| 开机自启 | 仍在 `HKCU\...\Run`（系统机制，无法用文件替代） |

`DetermineConfigPath` 由「环境变量探测 + 旧位置迁移」简化为一次路径拼接：

```c
swprintf_s(g_app.config_file_path, ARRAYSIZE(g_app.config_file_path),
           L"%ls\\%ls", exeDir, CONFIG_FILE_BASE_NAME);
```

### 15.2 取舍说明

- **优点**：便携。整个文件夹可整体拷贝、备份、放入 U 盘；用户能直观看到配置文件；不会出现"设置存在两处、改错地方不生效"的困惑。
- **代价**：若放在 `Program Files` 等需要管理员权限的目录，保存会失败（返回真实错误码并写 `log.txt`）。这是便携布局的固有约束，已写入 README。
- 日志随配置同目录，是因为 `InitLog` 由配置路径推导同目录；两者始终一致，不会分叉。

### 15.3 验证

- 冒烟测试新增 4 项断言：`main.c` 不含 `LOCALAPPDATA`、路径由 `exeDir + CONFIG_FILE_BASE_NAME` 组成、
  `DetermineConfigPath` 内无 `CopyFileW`（不存在跨位置迁移）、配置文件名仍为 `config.ini`
- 全仓 `grep LOCALAPPDATA` 已清零（源码、资源、文档）
- PR #1 CI：**success**

---

## 16. 1.3.1「显示托盘图标」无法取消（2026-12-04）

### 16.1 现象

把「显示托盘图标」取消勾选后按保存，勾选又被重新勾上，表现为**该选项无法取消**。

### 16.2 根因：入口保护写成了强制回写

1.0.0 审计（S4）为修复"隐藏界面 + 无托盘导致程序完全无入口"，在保存流程里加了：

```c
if (g_app.config.hide_main_window && !g_app.config.show_tray_icon) {
    ShowResMessage(...);
    g_app.config.show_tray_icon = TRUE;                                        // 强制回写
    SendMessage(GetDlgItem(hWnd, IDC_CHK_SHOW_TRAY_ICON), BM_SETCHECK, BST_CHECKED, 0);
}
```

问题的本质是**方向错了**：用户想取消的是托盘，程序却把托盘重新打开。
感觉上就是"点了没用/点不动"。

### 16.3 修复

| 层次 | 处理 |
|---|---|
| 交互层 | 点击任一复选框即刻联动：取消托盘时同时清掉「启动时隐藏界面」，让结果当场可见 |
| 保存层 | 冲突时保留用户的托盘选择，改为关闭 `hide_main_window`，主窗口保持可见，程序仍有入口 |
| 代码组织 | 新增 `SyncTrayAndHideCheckboxes()` 统一回写勾选状态，避免 `BM_SETCHECK` 散落各处 |
| 文案 | 提示改为说明实际处理方式（"已自动取消『启动时隐藏界面』"）而非"已自动开启托盘图标" |

核心判断：**保护入口的正确手段是不让它隐藏**，而不是否决用户的显式选择。

### 16.4 验证

- 冒烟测试新增 4 项断言：禁止把托盘选项回写为勾选、冲突须以清除 `hide_main_window` 解决、
  两个复选框点击需触发即时联动、勾选状态须经单一 helper 同步
- PR #1 CI：**success**

---

## 17. 1.4.0 唤出热键可配置（2026-12-04）

### 17.1 变更

热键此前硬编码为 `Ctrl+Alt+Q`（`RegisterHotKey(hWnd, ID, MOD_CONTROL|MOD_ALT, 'Q')`），
不可修改、不可关闭。1.4.0 抽出 `src/hotkey.c` 并加入界面配置。

### 17.2 设计要点

| 问题 | 处理 |
|---|---|
| 组合冲突 | `RegisterHotKey` 失败时**回滚到上一组可用组合**，绝不把不可用的组合写进配置 |
| 长按连发 | 注册时附加 `MOD_NOREPEAT` |
| 吞掉普通按键 | 拒绝无修饰键的组合（`mods == 0`），并在界面提示原因 |
| 启动即失败 | 不弹模态框打断开机，改为 `PostMessage` 延后提示，且**不擅自修改用户配置** |
| 按键可读性 | 字母/数字直出；`F1`–`F24`、小键盘特判；其余走 `GetKeyNameTextW`（含扩展键位标记） |
| 资源泄漏 | 每次重注册前先注销旧热键，避免改组合后两个都生效 |
| 录制态干扰 | 录制中拦截 `WM_KEYDOWN`/`WM_SYSKEYDOWN` 并 `return 0`，`Esc` 退出录制 |

### 17.3 配置项

```ini
EnableHotkey=true
HotkeyModifiers=3     ; MOD_ALT=1, MOD_CONTROL=2, MOD_SHIFT=4, MOD_WIN=8
HotkeyVk=81           ; 'Q'
```

`ClampConfig` 对两者做范围校验：修饰键掩码只保留合法位，为 0 时回落默认；
`vk` 为 0 或 > 0xFF 时回落 `'Q'`。

### 17.4 验证

- PR #1 CI（MSVC 编译 + 产物资源验证 + 冒烟测试）：**success**，一次编译通过
- 冒烟测试新增 9 项断言：注册/注销、`MOD_NOREPEAT`、拒绝无修饰键、
  读取实时修饰键状态、失败回滚、配置持久化、gui.c 中无硬编码注册、窗口创建时按配置注册

---

## 18. 1.4.1 热键提示不跟随配置 / 热键改切换（2026-12-04）

### 18.1 问题一：提示文案写死旧组合

`IDS_MSG_MINIMIZED` 在字符串表里把 `Ctrl+Alt+Q` 当成普通文本写死：

```
程序已最小化到托盘后台运行。... 或按 Ctrl+Alt+Q 唤出主窗口。
```

用户把热键改成 `Ctrl+Alt+C` 后，提示仍显示 `Ctrl+Alt+Q`。本质是**把可变数据写进了静态资源**。

修复：拆成两条资源 ——

| 资源 | 用途 |
|---|---|
| `IDS_FMT_MSG_MINIMIZED_HOTKEY` | 含 `%ls`，运行时由 `FormatHotkey` 按当前配置填充 |
| `IDS_MSG_MINIMIZED_NO_HOTKEY` | 热键被关闭时使用，完全不提快捷键 |

判断条件 `enable_hotkey && hotkey_registered` 兼顾“用户关了热键”和“热键注册失败被占用”两种情况，
避免提示一个实际按了没反应的组合。

### 18.2 问题二：热键只呼出不隐藏

原实现：

```c
ShowWindow(hWnd, SW_SHOW);
ShowWindow(hWnd, SW_RESTORE);
SetForegroundWindow(hWnd);
```

窗口已可见时按下热键没有任何变化。改为切换语义：

```c
if (IsWindowVisible(hWnd) && !IsIconic(hWnd)) {
    ShowWindow(hWnd, SW_HIDE);
} else {
    ShowWindow(hWnd, SW_SHOW);
    ShowWindow(hWnd, SW_RESTORE);
    SetForegroundWindow(hWnd);
}
```

用 `IsIconic` 区分“最小化”与“正常显示”：最小化时按下应恢复并置前，而不是隐藏。
界面标签与帮助文本同步改为「显示/隐藏热键」。

### 18.3 验证

- 冒烟测试新增 2 项断言：切换分支存在、最小化提示必须引用 `FormatHotkey` 动态渲染
- PR #1 CI：**success**

---

## 19. 1.5.0 内置自检 `--selftest`（2026-12-04）

### 19.1 为什么不用 GUI 自动化

UIAutomation 能覆盖「点按钮」这类交互，但需求里真正容易回归的是**非界面的行为**：
热键文案是否跟随配置、配置读写是否往返、非法值是否被钳制、字符串资源编码是否正确。
这些直接用 UIA 测代价高（要处理模态框、时序、焦点），且误报会让人开始忽略红灯。

所以做的是 `ShutdownTray.exe --selftest`：直接调用生产代码，不弹窗、不关机，1 秒内跑完。
覆盖 5 组共 42 项断言：

| 组 | 覆盖 |
| --- | --- |
| `FormatHotkey` | 组合渲染、修饰键顺序稳定（Win/Ctrl/Alt/Shift） |
| 按键过滤 | 纯修饰键、Esc 不作为主键（Esc 用于取消捕获） |
| `BuildMinimizeHint` | 三种场景：已注册 / 用户关闭 / 注册失败 |
| 字符串资源 | 加载成功、中文编码正确、缺失 ID 安全返回 0 |
| 配置往返 | 14 项读写、二次保存、越界钳制与回退 |

报告写 `<exe目录>\selftest-report.txt`，并同时附着父控制台输出。CI 里断言
`RESULT: OK` 与断言数 ≥ 30，防止「步骤绿了但自检其实没跑」。

### 19.2 自检抓到的真实 bug：Win 修饰键位置

`FormatHotkey` 原先把 `Win+` 拼在最后，`Win+Shift+F5` 会显示成 `Shift+Win+F5`，
与 Windows 自身写法不一致。自检首次跑通就报了 `FAIL: FormatHotkey Win+Shift+F5`。
已改为固定顺序 `Win/Ctrl/Alt/Shift`——这不只是测试对齐，顺序必须与传入位序无关，
否则同一组合在不同入口可能显示成两种样子。

### 19.3 CI 上的排障记录（值得留档的坑）

自检连续多轮在 CI 失败，且**拿不到任何日志**（job log 与注解 API 都只回一句
`Process completed with exit code 1`）。最终靠「失败时把文件提交到 `ci-diagnostics` 分支」
把真相取回来。过程中踩到四个独立的坑，任何一个都足以让排查卡死：

1. **workflow 缺 `permissions: contents: write`**，默认只读 token 让 `git push` 静默失败，
   诊断分支一直 404。这是「所有回传通道都拿不到东西」的真正原因。
2. **PowerShell 的 `&` 不等待 `SUBSYSTEM:WINDOWS` 程序**：命令立即返回，报告还没写、
   `$LASTEXITCODE` 是上一条命令的。必须 `Start-Process -Wait -NoNewWindow -PassThru`
   再读 `$p.ExitCode`。
3. **`freopen_s(&f, "CONOUT$", "w", stdout)` 失败会关闭该流**：之后任何 `printf` 都触发
   CRT 无效参数处理器把进程 fast-fail。改为 `AttachConsole` + `CreateFileW(L"CONOUT$")`
   + `WriteFile`，完全不碰 CRT 的流。
4. **`_wfopen_s(..., L"w, ccs=UTF-8")` 打开的流，写第一行就以 `0xC0000409` 终止进程**，
   报告文件永远只剩 3 字节 BOM（看起来像「文件没写」其实是「写第一行就死」）。
   报告同样改为 `CreateFileW` + `WriteFile` 写 BOM 与 UTF-8 字节，同时顺带解决了代码页依赖。

另外记一笔：C 源文件里写 `::WriteFile(...)` 是 C++ 语法，MSVC 会以 `error C2143` 报语法错误
（位置指向 `:`），不要为了「看起来像 Win32 调用」加这个前缀。

### 19.4 验证

- 本地无 MSVC，全部编译与运行验证在 Actions 上完成
- 自检报告：`42 passed, 0 failed`，`RESULT: OK`
- PR #1 CI：**success**（34–36s，多轮复跑稳定）
- 已发布 `v1.5.0`，`ShutdownTray-v1.5.0.zip` 40,738 B
- 排障用的 `ci-diagnostics` 分支已删除；`Publish diagnostics on failure` 步骤保留，
  以后 CI 再出现「拿不到日志」的失败可直接从该分支取报告

---

## 20. 1.5.1 日志开关（2026-12-04）

### 20.1 需求

日志此前是**无条件写盘**的：只要程序运行，同目录就会多出 `log.txt`，哪怕用户从不看。
对便携式小工具来说这是多余的痕迹——拷到 U 盘里跑一次就留下一个文件，也让人怀疑它在偷偷记录。
现在改成显式开关，**默认不勾选**。

### 20.2 实现要点

分成「路径」与「开关」两件事，避免开关生效时机错位：

| 时机 | 动作 |
| --- | --- |
| 启动 | `InitLog()` 只解出 `log.txt` 的路径，**不写任何行** |
| 读完配置 | `SetLogEnabled(config.enable_log)` 决定是否真的写 |
| 点「保存设置」 | 再次 `SetLogEnabled(...)`，立即生效，无需重启 |

`LogWrite` 的第一行就是 `if (!s_logEnabled || ...) return;`——关闭时完全丢弃，
不建文件、不做轮转检查、不产生空文件。启动日志行也从 `InitLog` 里挪到了
`SetLogEnabled` 之后，否则那条日志会被开关判断成"关闭"而丢掉（反过来如果写在
`InitLog` 里、开关默认又没同步，就会出现"配置说关闭、文件却已建好"）。

`ReadRecentLog` 在关闭时直接返回 0，界面据此显示
「日志记录已关闭」而不是「暂无日志记录」——后者会让人以为日志在写但内容丢了。

### 20.3 配置

```ini
EnableLog=false
```

缺失该键按关闭处理（`LOG_ENABLED_DEFAULT FALSE`），所以老配置文件升级上来也是关闭状态，
不会突然开始写日志。

### 20.4 自检新增

`TestLogSwitch` 新增 6 项断言：

- `LOG_ENABLED_DEFAULT == FALSE`（编译期常量兜底）
- 配置文件不存在时生成的默认配置里 `enable_log == FALSE`
- `EnableLog` 写入后能往返读回 `TRUE`
- `SetLogEnabled(FALSE)` / `(TRUE)` 后 `IsLogEnabled()` 同步

冒烟测试另加 9 项源码守卫：配置持久化、默认值、启动与保存两处生效点、
开关在 `InitLog` 之后设置、写入被门控、查看窗口区分关闭与空、控件 ID 已声明。

### 20.5 验证

- 自检：`53 passed, 0 failed`，`RESULT: OK`
- PR #1 CI：**success**（31s，39s 复跑）
- 已发布 `v1.5.1`，`ShutdownTray-v1.5.1.zip` 41,530 B

---

## 21. 1.5.2 双击目录里的程序图标唤不出主界面（2026-12-04）

### 21.1 现象

主界面隐藏后（关窗或点“隐藏后台”），去程序目录双击 `ShutdownTray.exe`，主界面不出来。

注意这里说的是**目录里的 exe**，不是托盘图标。两者走的是不同代码路径，
之前只测过托盘和热键，目录图标这条路径从未验证过。

### 21.2 根因（两层）

**第一层：第二个进程把前台权限带走了。**

双击 exe 时，互斥量已存在 → 新进程立刻命中 `ERROR_ALREADY_EXISTS` 分支。
系统把“用户刚刚双击”产生的前台权限给了**这个新进程**，而它只做两件事：
找到旧窗口、调 `SetForegroundWindow`、退出。跨进程调用 `SetForegroundWindow`
在目标进程不属于前台线程时**会被系统直接拒绝**，返回 FALSE 而不报错。

结果：窗口确实 `ShowWindow(SW_SHOW)` 了，但压在别的窗口后面，用户看到的是“双击了没反应”。
更糟的是这条路绕开了 IPC——「双击 exe」和「`--show`」本是同一诉求，却有两份实现。

**第二层：托盘回调挂错了窗口。**

`nid.hWnd` 指向主窗口。主窗口恰恰是“隐藏界面”的执行对象——把它当作托盘事件的宿主，
等于让“隐藏”这个动作随时可能影响托盘事件的分发。虽然本次现象是目录图标，
但同一个错误配置会在托盘侧留下隐患，一并修掉。

### 21.3 修法

1. **第二个进程交出前台权限**：转发前调 `AllowSetForegroundWindow(pid)`，
   把“允许置前”的许可授给已运行实例，然后通过已有的 IPC 通道发 `IPC_CMD_SHOW`，
   让目标**在自己的线程里**唤出窗口。目录图标与 `--show` 从此是同一条路。
   顺手删掉了 `main.c` 里那份跨进程置前的重复实现（`HWND_TOPMOST` 闪烁那套）。
2. **唤出逻辑收敛成一个函数** `ShowMainWindowFromTray()`：托盘点击、托盘菜单、
   IPC、第二实例全部调用它。内部顺序为“还原/显示 → 短暂置顶 → 取消置顶 → 置前”，
   短暂置顶用来对付“后台进程置前被拒”的情况，且不留下永久置顶。
3. **托盘宿主改为隐藏窗口**：`nid.hWnd` 指向那个始终存在、不参与界面模态的隐藏窗口；
   `WM_TRAYICON` 的处理也随之搬到 `HiddenWindowProc`。右键菜单的宿主同样改过去，
   否则主窗口隐藏时菜单会失去置前状态（点别处不消失）。

### 21.4 守卫

冒烟测试新增 6 项断言：

- `AllowSetForegroundWindow` 存在（新实例必须交让前台权限）
- `ShowMainWindowFromTray` 已导出，且托盘点击与托盘菜单都调用它
- 置前只用 `HWND_TOP`/`TOPMOST`→`NOTOPMOST` 的短促切换，不留永久置顶
- `nid.hWnd` 指向 `g_app.hHiddenWindow`
- 无参数时转发 `IPC_CMD_SHOW`

### 21.5 验证

- 冒烟测试：`RESULT: OK`
- PR #1 CI：**success**（38s）
- 已发布 `v1.5.2`，`ShutdownTray-v1.5.2.zip` 41,678 B

### 21.6 与需求确认

用户指的是**程序目录里的 exe 图标**，不是托盘图标。两者入口不同：
目录图标走单实例 IPC，托盘走 `Shell_NotifyIcon` 回调。本次修复把二者统一到
同一个唤出函数，但根因分别在“新进程带走前台权限”和“托盘宿主选错”，互不相干，
所以两层都改了。

---

## 22. 1.5.3 取消托盘后「启动时隐藏界面」勾不上（2026-12-04）

### 22.1 现象

在「显示托盘图标」已取消勾选的状态下，去点「启动时隐藏界面」——勾选框闪一下就回到未勾选，
看起来像控件坏了。用户报的就是这个。

### 22.2 根因：联动规则不分方向

`BN_CLICKED` 里原本只有一条规则：

```c
if (!trayOn && hideOn) {
    // 取消托盘 -> 同时取消“启动时隐藏界面”
    BST_SETCHECK(IDC_CHK_HIDE_MAIN_WINDOW, BST_UNCHECKED);
}
```

它没有区分「是用户刚取消了托盘」还是「用户刚勾上了隐藏」。而 `BS_AUTOCHECKBOX` 的语义是
**先由控件自己翻转状态，再发 `BN_CLICKED`**。所以在“托盘未勾选”的前提下勾隐藏时，
处理函数读到的 `hideOn` 已经是 `TRUE`，条件成立，随即把它改回未勾选——
用户的操作被自己触发的规则立刻撤销了。

这类 bug 的特点是**只在特定前置状态下出现**：托盘勾着的时候怎么点都正常，
只有取消托盘之后才能复现，所以很容易漏测。

### 22.3 修法：按方向分开处理

1. **只拦“会失去全部入口”的情况**，并区分两个方向：
   - 取消托盘（`wmId == IDC_CHK_SHOW_TRAY_ICON`）→ 若因此失去全部入口，连带取消隐藏
   - 勾隐藏（`wmId == IDC_CHK_HIDE_MAIN_WINDOW`）→ 若没有其它入口，弹出提示说明**为什么不行**
     （以前是静默改回去，用户完全不知道发生了什么）
2. **入口判断不再只认托盘**。新增 `HasAlternativeEntryAfterHiding()`：
   托盘图标 **或** 已注册成功的显示/隐藏热键，任一存在即可隐藏启动。
   之前只认托盘，等于把“用热键唤出、不需要托盘”的用户挡在门外，纯属误伤。
3. **保存后兜底**：若保存时热键注册失败（组合被占用等）导致已无入口，
   自动取消「启动时隐藏界面」并立即落盘。否则下次启动既看不到窗口、又点不到托盘，
   程序会直接“消失”，只能去改 config.ini 才能救回来。

### 22.4 文案

两条提示都改成“需要一个能唤回程序的入口”，不再只提托盘：

- `IDS_MSG_HIDE_NEEDS_TRAY`（新）：勾隐藏但无入口时解释原因，并给出两条出路
  （勾托盘 / 启用热键）
- `IDS_MSG_HIDE_TRAY_CONFLICT`：保存时被自动取消的说明，措辞同步为“热键未启用”

### 22.5 守卫

冒烟测试新增 5 项断言：冲突处理按方向区分、入口判断包含热键注册状态、
该判断在保存与兜底两处都被使用、提示资源存在。

### 22.6 验证

- 冒烟测试：`RESULT: OK`
- master CI：**success**
