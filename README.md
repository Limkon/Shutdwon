# ShutdownTray — 定时闲置关机助手

Windows 托盘应用：支持定时关机、闲置关机、开机自启、托盘常驻与关机倒计时。

## 功能

- 定时关机：每天到指定时刻自动关机（休眠错过后唤醒自动补触发）
- 闲置关机：键盘/鼠标闲置超过阈值后自动关机
- 开机自启：写入 `HKCU\...\Run`（路径自动加引号）
- 托盘常驻：双击/右键菜单/快捷键 `Ctrl+Alt+Q` 唤出主窗口
- 关机倒计时：原生 API 优先，失败回退到 `shutdown.exe`（完整路径防劫持）
- 配置：`%LOCALAPPDATA%\ShutdownTray\config.ini`（自动迁移旧 exe 目录配置）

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

> 注意：关闭“显示托盘图标”时请勿同时开启“启动时隐藏界面”，否则程序无入口（已做校验拦截）。

## 配置文件

`%LOCALAPPDATA%\ShutdownTray\config.ini`（UTF-16LE INI，`[Settings]` 节）。
布尔值支持 `true/false/1/0/yes/no/on/off`（不区分大小写）。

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
```

冒烟测试检查：文件布局、括号/大括号平衡、全局状态是否收敛到 `g_app`、
源码中是否残留硬编码中文界面文案、`IDS_*` 与 STRINGTABLE 是否一一对应、
控件 ID 是否都已声明，以及若干已知缺陷的回归断言。

## 系统要求

Windows 7 及以上（64/32 位）。

## 许可证

MIT，见 `LICENSE`。
