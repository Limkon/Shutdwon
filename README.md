# ShutdownTray — 定时闲置关机助手

Windows 托盘应用：支持定时关机、闲置关机、开机自启、托盘常驻与关机倒计时。

## 功能

- **动作可选**：关机 / 重启 / 注销 / 睡眠
- 定时关机：每天到指定时刻自动执行（休眠错过后唤醒自动补触发）
- 闲置关机：键盘/鼠标闲置超过阈值后自动关机
- 开机自启：写入 `HKCU\...\Run`（路径自动加引号）
- 托盘常驻：双击/右键菜单/可自定义的全局热键唤出主窗口
- 关机倒计时：原生 API 优先，失败回退到 `shutdown.exe`（完整路径防劫持）
- **守卫条件**：前台全屏 / 指定进程运行中 / 电池供电时自动跳过（手动执行不受影响）
- **运行日志**：自动记录触发、跳过、取消、失败原因，界面内可直接查看
- 配置：与主程序同目录的 `config.ini`（便携式，整个文件夹可直接拷贝/备份）

## 构建

需要 Windows + Visual Studio 2019+（MSVC）与 CMake 3.10+。

```powershell
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

产物：`build/Release/ShutdownTray.exe`

安装/打包：

```powershell
cmake --install build --config Release --prefix ./dist
cd build && cpack -G ZIP
```

## 使用

1. 运行 `ShutdownTray.exe`，在主界面勾选功能并设置时间/阈值。
2. 点击“保存设置”应用；“立即关机”使用当前编辑框的倒计时秒数。
3. 关闭主窗口会最小化到托盘；右键托盘可取消倒计时或退出。
4. 命令行：`ShutdownTray.exe --help` / `--version`。
5. 手工改完 `config.ini` 保存后，**5 秒内自动生效**，不需要重启程序。

## 显示/隐藏热键

默认 `Ctrl+Alt+Q`。**按一下呼出主窗口，再按一下隐藏**，可在界面自定义或完全关闭：

- 勾选「唤出热键」启用；取消勾选则**释放该组合**给其他程序使用
- 点组合按钮进入录制态，直接按下想要的组合即可（`Esc` 取消）
- 必须包含至少一个修饰键（Ctrl / Alt / Shift / Win）——否则会吞掉普通按键
- 组合已被其他程序占用时会提示并**回滚到上一组可用组合**，不会存下无效配置
- 支持字母、数字、`F1`–`F24`、小键盘、方向键、`Home/End/PgUp/PgDn` 等

配置文件里对应三项：

```ini
EnableHotkey=true
HotkeyModifiers=3      ; MOD_ALT=1, MOD_CONTROL=2, MOD_SHIFT=4, MOD_WIN=8（可相加）
HotkeyVk=81            ; 虚拟键码，81 = 'Q'
```

## 配置文件

> 说明：「显示托盘图标」与「启动时隐藏界面」至少保留一个入口。
> 取消托盘图标时，程序会自动取消「启动时隐藏界面」（主窗口保持可见），
> 勾选状态在点击时即刻联动，无需等到保存。

## 命令行与单实例控制

程序已在运行时，任何命令都会通过 `WM_COPYDATA` 转发给**已运行实例**，随后自身立即退出：

```powershell
ShutdownTray.exe                     # 唤出已运行实例（等同于双击图标）
ShutdownTray.exe --show              # 同上
ShutdownTray.exe --cancel            # 取消已安排的关机/重启/注销/睡眠
ShutdownTray.exe --shutdown          # 立即按当前配置执行（--now 等价）
ShutdownTray.exe --reload            # 重新加载 config.ini
ShutdownTray.exe --quit              # 退出正在运行的实例
ShutdownTray.exe --help              # 帮助
ShutdownTray.exe --version           # 版本号
ShutdownTray.exe --selftest          # 内置自检（不弹窗、不改配置、不关机）
```

`--selftest` 直接调用生产代码，跑热键渲染、按键过滤、最小化提示、字符串资源与配置往返
共 42 项断言，1 秒内结束：退出码 `0` 表示全部通过，`1` 表示有失败，`2` 表示自检自身异常。
结果同时打印到控制台并写入 exe 同目录的 `selftest-report.txt`，报障时把它贴上来即可。

适合做快捷方式、计划任务或批处理：例如“下班前一键取消关机”就挂 `--cancel`。

实现要点：载荷带固定魔数校验（防止误收其他程序的 `WM_COPYDATA`），
发送端用 `SendMessageTimeout(..., 3000ms)` 避免目标忙时卡死。

## 配置热重载

程序每 5 秒比对同目录 `config.ini` 的最后写入时间，发现外部修改就自动重载并刷新界面与定时器。
自己保存配置时会先刷新记录的时间戳，因此不会出现“保存后误判为外部修改”的抖动。
重载时会按新的时间设置重算“今天是否已执行”，避免刷新配置导致当天重复关机或漏关机。

## 守卫条件（防误关机）

自动触发（定时 / 闲置）前会先检查守卫，任意一条命中则**跳过本次**并写日志 + 托盘气泡提示：

| 守卫 | 判定方式 | 默认 |
|---|---|---|
| 全屏时跳过 | 前台窗口覆盖整个显示器且非桌面/任务栏/本程序 | 开 |
| 指定进程运行时跳过 | `CreateToolhelp32Snapshot` 枚举进程名，逗号分隔列表，支持 `*.exe` 形式 | 关 |
| 电池供电时跳过 | `GetSystemPowerStatus` 的 `ACLineStatus == 0` | 关 |

手动点击“立即执行”**不受守卫限制**——守卫只防误伤，不该防用户本人。

## 日志

日志**默认关闭**，界面上「记录运行日志」的勾选框默认不勾选——不勾选就完全不会生成 `log.txt`，
也不会写盘。勾选并保存后立即生效，无需重启。

开启后：与主程序同目录的 `log.txt`（UTF-16LE + BOM，记事本可直接打开）。
超过 256 KB 自动轮转为 `log.txt.old`。级别为 `info` / `warn` / `error`，
记录动作调度、守卫拦截、取消、执行失败等信息，排查“为什么没关机”时先看这里。
配置项为 `EnableLog`（`true`/`false`），缺失时按关闭处理。

关闭状态下点「查看日志」会明确提示日志记录已关闭，而不是显示成“暂无日志记录”，
避免让人误以为日志在写但内容丢了。

## 配置文件

与主程序同目录的 `config.ini`（UTF-16LE INI，`[Settings]` 节）。
布尔值支持 `true/false/1/0/yes/no/on/off`（不区分大小写）。

```ini
[Settings]
EnableTimedShutdown=true
ShutdownHour=23
ShutdownMinute=0
IdleMinutes=30
CountdownSeconds=30
Action=0                      ; 0=关机 1=重启 2=注销 3=睡眠
GuardSkipFullscreen=true
GuardSkipOnBattery=false
GuardSkipProcess=false
GuardProcessList=render.exe,obs64.exe
```

## 代码签名

未签名的可执行文件会触发 SmartScreen 警告，也更容易被杀软误报。本仓库提供两套签名脚本：

```powershell
# Windows：signtool（支持 PFX 或证书存储中的指纹）
.\scripts\sign.ps1 -FilePath build\Release\ShutdownTray.exe -PfxPath .\cert.pfx -PfxPassword $env:PFX_PASSWORD

# 跨平台 CI 备用方案：osslsigncode
./scripts/sign.sh build/Release/ShutdownTray.exe cert.pfx "$PFX_PASSWORD"
```

`scripts/sign.ps1` 默认使用 SHA-256 摘要 + DigiCert RFC3161 时间戳，并在签名后执行 `signtool verify /pa`。

CI：推送 `v*` 标签会触发 `.github/workflows/release.yml`，自动构建、跑冒烟测试、按需签名并打包 ZIP 发布。
若配置了 `WINDOWS_CERT_PFX_BASE64` 与 `WINDOWS_CERT_PFX_PASSWORD` 两个 Secrets 则自动签名，否则发布未签名包。

> 证书私钥不要入库：`.gitignore` 已忽略 `*.pfx / *.p12 / *.cer / *.pvk`。

## 版本号

版本号在 `CMakeLists.txt`（`project(... VERSION)`）与 `resources/resource.rc`（`FILEVERSION`）中维护，可用脚本同步：

```powershell
python scripts/bump-version.py 1.0.1
git tag v1.0.1 && git push origin v1.0.1
```

## 本地化

所有界面文案集中在 `resources/resource.rc` 的 `STRINGTABLE`（ID 定义见 `include/resource.h` 的 `IDS_*`），
源码通过 `LoadAppString()` 从资源表加载，新增语言只需添加对应语言块的 STRINGTABLE。

## 测试

```powershell
python tests/smoke_test.py build/Release/ShutdownTray.exe
python tests/verify_resources.py build/Release/ShutdownTray.exe   # 资源编码
build\Release\ShutdownTray.exe --selftest                          # 内置自检
```

冒烟测试检查：文件布局、括号/大括号平衡、全局状态是否收敛到 `g_app`、
源码中是否残留硬编码中文界面文案、`IDS_*` 与 STRINGTABLE 是否一一对应、
控件 ID 是否都已声明，以及若干已知缺陷的回归断言。

## 系统要求

Windows 7 及以上（64/32 位）。

## 许可证

MIT，见 `LICENSE`。
