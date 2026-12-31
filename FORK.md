# ProxyBridge Fork — Windows 客户端开机自启与服务自启

本仓库是 [InterceptSuite/ProxyBridge](https://github.com/InterceptSuite/ProxyBridge) 的
fork，基于上游 `af9f415`（v4.3.0），本 fork 版本为 **4.5.0**。改动集中在 Windows GUI、
服务（`ProxyBridgeSvc`）、CLI、安装器、测试和文档；引擎核心、macOS / Linux / Android /
iOS 代码未改动。

## 本 fork 增加了什么

1. **客户端开机自启：Windows 任务计划程序登录任务**
   - 任务名：`ProxyBridge`（任务计划程序库根目录，当前用户），运行 `ProxyBridge.exe --startup`
   - 触发方式：**当前用户登录时**（不是 `HKCU\...\Run`）
   - 使用当前用户的 SID 触发，任务勾选**“使用最高权限运行”**
     （`RunLevel = HighestAvailable`）；`ProxyBridge.exe` 清单声明
     `requireAdministrator`，手动启动会弹 UAC，登录任务由任务计划直接以提升权限启动
   - 抓包引擎仍由 `ProxyBridgeSvc` 服务以 SYSTEM 权限运行
   - 菜单：**设置 → 客户端开机自启**（英文：`Start Client at Logon`）；开启时创建/启用上述
     登录任务，关闭时删除任务。它只控制客户端（GUI）是否在登录后启动，与服务自启相互独立
     （见第 4 条）
   - 旧版本写在 `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` 的 `ProxyBridge`
     值会在应用启动时自动迁移为任务并删除，避免重复启动；旧命令带 `--minimized` 时
     会一并勾选“客户端开机时最小化”，保持原来的启动行为

2. **新增选项：客户端开机时最小化**
   - 菜单位置：**设置 → 客户端开机时最小化**（英文：`Start Client Minimized at Logon`）
   - 勾选后，登录任务启动时主窗口隐藏，只显示托盘图标；不勾选则正常显示主窗口
   - 与“客户端开机自启”一起保存在
     `%APPDATA%\ProxyBridge\settings.json`（`StartWithWindows` / `StartMinimized`）

3. **任务计划配置满足“一直运行”的要求**
   - `ExecutionTimeLimit = PT0S`：关闭“如果任务运行时间超过以下时间，停止任务”，
     不会运行超过 X 天后被计划程序终止
   - `DisallowStartIfOnBatteries = false`、`StopIfGoingOnBatteries = false`：
     无论交流电还是电池供电都启动，并且切换到电池供电时也不停止
   - `StartWhenAvailable = true`：错过计划启动后尽快补启动
   - `MultipleInstancesPolicy = IgnoreNew`：不会重复启动第二个实例
   - `RestartOnFailure`：异常退出后每 1 分钟重试，最多 3 次
   - `RunLevel = HighestAvailable`：任务计划里勾选“使用最高权限运行”
   - 登录触发器延迟 5 秒，避开登录瞬间桌面/托盘尚未就绪的问题

4. **新增 Windows 服务自启：开机即代理，无需登录 GUI**
   - 菜单位置：**设置 → 服务自启（开机即代理）**（英文：`Service Auto-start (proxy at boot)`）；
     旧版本叫**服务模式（开机启动）**（`Service Mode (start at boot)`）；此次调整了菜单文案，
     并将服务自启与客户端自启解耦，`settings.json` 中的内部字段 `ServiceMode` 不变
   - 启用时把当前活动配置快照到
     `%ProgramData%\ProxyBridge\service.pbprofile`；`ProxyBridgeSvc` 在开机时（用户登录
     之前，以 `LocalSystem` 身份）读取快照、加载 WinDivert 引擎并持续代理。关闭 GUI 后引擎
     继续运行，不需要登录、不需要托盘图标
   - 打开 GUI 时会连接服务，重置服务引擎并应用当前配置，同时更新快照；关闭 GUI 后服务会
     从快照重建引擎，避免 GUI 中途崩溃留下半套配置
   - **服务自启是服务，客户端自启是客户端**：这个开关只控制服务是否在开机时接管引擎、是否
     保留快照，不会创建或删除 `ProxyBridge` 登录任务，也不会修改 `StartWithWindows` /
     `StartMinimized`。开启服务自启后，**客户端开机自启**和**客户端开机时最小化**仍然可用、
     可切换（不再置灰）；关闭服务自启后引擎所有权交回 GUI，GUI 关闭时引擎停止，客户端自启
     设置保持不变。设置菜单中客户端自启与服务自启分属两组（有分隔线）
   - 两者可以同时开启：服务从开机起即代理；用户登录后客户端按设置自动启动（可最小化到
     托盘），连接正在运行的服务、应用当前配置并更新快照；客户端窗口关闭后，服务按快照重建
     引擎继续代理。只用其中一个也可以
   - 安全性：`%ProgramData%\ProxyBridge` 由安装器创建，ACL 仅允许 `SYSTEM` 和
     `Administrators`（快照中包含代理密码），普通用户不可读。服务运行日志写入
     `%ProgramData%\ProxyBridge\service.log`（没有 GUI 客户端连接时）
   - CLI 增加 `--service-install <profile>`、`--service-start`、`--service-stop`、
     `--service-status`、`--service-uninstall`；`--service-install` 只把 profile 复制到快照并
     重启服务使其立即生效，不再删除客户端登录任务；这些 `--service-*` 命令都不会创建或删除
     登录任务，也不会创建或删除 Windows 服务（服务本身由安装器注册）
   - 服务自启需要已安装的 `ProxyBridgeSvc`；便携版（未安装服务）不能启用

## 仓库与更新源（避免被官方覆盖）

- GitHub fork：<https://github.com/schovest/ProxyBridge>
- 远程地址：
  - `origin` → `https://github.com/schovest/ProxyBridge.git`（fork，默认拉取/推送）
  - `upstream` → `https://github.com/InterceptSuite/ProxyBridge.git`（官方，仅手动同步）
- Windows GUI 的检查更新地址已改为本 fork 的
  [`proxybridge.json`](proxybridge.json)：
  `https://raw.githubusercontent.com/schovest/ProxyBridge/master/proxybridge.json`
- Windows CLI 的 `--update` 也改为查询本 fork 的 GitHub Releases API
  （`/repos/schovest/ProxyBridge/releases/latest`），不会下载官方安装包。
- 当前 feed 的 `version` 是 `4.5.0`，`download` 指向本 fork `v4.5.0` Release 的
  `ProxyBridge-Setup-4.5.0.exe`；没有官方下载地址，官方更新器不会再覆盖本 fork。
- 更新器已允许 HTTP 重定向，因此 `download` 可以直接填 GitHub Releases 的安装包地址
  （GitHub 会 302 到 `objects.githubusercontent.com`）。
- Linux / macOS 代码未改动，它们的更新检查仍指向上游 feed；本 fork 的 Windows 构建不受
  官方更新器影响。如果以后也要分发 fork 的 Linux/macOS 版本，需要给 `proxybridge.json`
  增加对应平台的 section 并同步修改这两个平台的 feed 地址。

发布 fork 新版本时：

1. 修改版本号（`Windows\gui\res\resource.h`、`app.manifest`、`app.test.manifest`、
   `ProxyBridge.nsi`、CLI/引擎的 `VERSION`、`CONTRIBUTING.md`；`Windows\tests\run_tests.ps1`
   有一致性检查）。
2. 编辑 [`proxybridge.json`](proxybridge.json)，填入 `X.Y.Z` 和对应 Release 地址。
3. 提交并推送 `master`，然后推送 tag（如 `git tag vX.Y.Z && git push origin vX.Y.Z`）；
   **Release** 工作流会自动构建 Windows 和 Linux（x64/arm64），并创建/更新 GitHub Release，
   附带每个文件的 `.sha256` 和 `SHA256SUMS.txt`。也可以在 Actions 里手动运行 **Release**
   并填入已有 tag（用于重跑）。
   macOS 需要 Apple 签名/公证 secrets；本 fork 没有配置，因此不发布未签名的 macOS 包
   （`Build macOS` 工作流在缺 secrets 时会跳过签名构建）。
4. 确认 `proxybridge.json` 已提交并推送（Windows 更新 feed）：
   ```json
   {
     "windows": {
       "version": "X.Y.Z",
       "download": "https://github.com/schovest/ProxyBridge/releases/download/vX.Y.Z/ProxyBridge-Setup-X.Y.Z.exe",
       "release_notes": "https://github.com/schovest/ProxyBridge/releases/tag/vX.Y.Z",
       "release_date": "2026-12-04"
     }
   }
   ```
   `download` 留空可临时关闭更新提示。

> 如果 fork 的默认分支不叫 `master`，记得同步修改
> `Windows/gui/ui/update.h` 里的 `UPD_FEED_URL`。

## 使用

1. 构建并在 Windows 上安装（见下文）。`ProxyBridge.exe` 清单要求管理员权限，手动启动时
   在 UAC 提示中确认。
2. **设置 → 客户端开机自启**：创建任务计划任务（勾选“使用最高权限运行”）。菜单会显示勾选
   状态；关闭后删除任务。它只控制登录后是否启动客户端，不影响服务自启。
3. 如果需要登录后直接收进托盘，再勾选 **设置 → 客户端开机时最小化**。
4. 需要**开机即代理、无需登录 GUI** 时，勾选 **设置 → 服务自启（开机即代理）**。这会写入
   服务快照、让服务在开机时接管引擎；关闭 GUI 后服务继续代理。它不会删除 `ProxyBridge`
   登录任务，两项客户端自启设置仍可自由勾选；两者可以同时开启（服务开机即代理，客户端
   登录后启动并连接服务、更新快照）。关闭服务自启后引擎所有权交回 GUI。
5. 关闭“客户端开机自启”会删除任务、迁移标记和旧 Run 值；服务快照不受影响。
6. 升级安装会先删除旧任务；如果 `StartWithWindows` 仍为 `true`，客户端下次启动会自动重建。
   服务快照在升级时保留，服务启动后继续使用。卸载会删除服务、快照和 `ProxyBridge` 登录任务。

## 任务计划 XML 的关键片段

完整模板见 [`Windows/gui/ui/startup.h`](Windows/gui/ui/startup.h) 中的
`StartupBuildTaskXml()`。任务通过 `schtasks.exe /Create /XML` 注册。

```xml
<Triggers>
  <LogonTrigger>
    <Enabled>true</Enabled>
    <UserId>&lt;当前用户 SID&gt;</UserId>
    <Delay>PT5S</Delay>
  </LogonTrigger>
</Triggers>
<Principals>
  <Principal id="Author">
    <UserId>&lt;当前用户 SID&gt;</UserId>
    <LogonType>InteractiveToken</LogonType>
    <RunLevel>HighestAvailable</RunLevel>
  </Principal>
</Principals>
<Settings>
  <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>
  <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>
  <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>
  <StartWhenAvailable>true</StartWhenAvailable>
  <ExecutionTimeLimit>PT0S</ExecutionTimeLimit>
  <RestartOnFailure><Interval>PT1M</Interval><Count>3</Count></RestartOnFailure>
</Settings>
<Actions Context="Author">
  <Exec>
    <Command>...\ProxyBridge.exe</Command>
    <Arguments>--startup</Arguments>
    <WorkingDirectory>...\ProxyBridge</WorkingDirectory>
  </Exec>
</Actions>
```

## 构建

需要 Windows + Visual Studio C++ 工具链、[WinDivert 2.2.2-A](https://reqrypt.org/windivert.html)
解压到 `C:\WinDivert-2.2.2-A`（或修改 `Windows\compile.ps1` 里的 `$WinDivertPath`）。

```powershell
cd Windows
.\compile.ps1 -NoSign
```

输出在 `Windows\output`。测试（需要桌面会话）：

```powershell
cd Windows
.\tests\run_tests.ps1 -WinDivertPath C:\WinDivert-2.2.2-A -SkipUi
```

本次改动新增/更新的测试：

- `tests/test_gui_misc.c`：直接检查任务 XML 中的 `PT0S`、电池供电设置、转义、
  `--startup` 参数等（不会真的创建任务）
- `tests/test_main_ui.c`：检查“客户端开机时最小化”菜单项及 `settings.json` 持久化；验证服务
  自启开启时“客户端开机自启”和“客户端开机时最小化”两项均保持可用（未置灰），“客户端开机时
  最小化”仍可切换并写入 `settings.json`，“客户端开机自启”的勾选状态跟随任务计划程序的实际
  状态（`g_startup`）。测试不会创建/删除真实任务，也不会触发“客户端开机自启”的切换处理
- `tests/run_tests.ps1`：静态检查任务 XML 的关键配置，防止以后误改；并静态检查服务自启
  不会删除或置灰客户端自启任务（GUI 与 CLI），包括两种模式下都会同步客户端登录任务
- `tests/e2e/run_e2e_service.ps1`：在服务自启模式下设置 `StartWithWindows=true` 后启动
  GUI，验证 GUI 会创建 `ProxyBridge` 客户端登录任务、该任务在 GUI 退出后仍然保留，并且
  `--service-install` 不会删除它

## 手动验证任务计划

启用“客户端开机自启”后，在 PowerShell 中查看：

```powershell
schtasks /Query /TN "ProxyBridge" /V /FO LIST
schtasks /Query /TN "ProxyBridge" /XML | more
```

应确认：

- 触发器：`登录时` / `At log on`
- 常规 → **“使用最高权限运行”**：已勾选，XML 中为
  `<RunLevel>HighestAvailable</RunLevel>`
- “如果任务运行时间超过以下时间，停止任务”：未勾选，XML 中为
  `<ExecutionTimeLimit>PT0S</ExecutionTimeLimit>`
- “只有在计算机使用交流电源时才启动此任务”：未勾选
- “如果计算机改用电池电源，则停止”：未勾选
- 操作：`ProxyBridge.exe --startup`

验证服务自启与客户端自启互不影响：

1. 先勾选**设置 → 客户端开机自启**（需要最小化则同时勾选**客户端开机时最小化**），确认
   `schtasks /Query /TN "ProxyBridge"` 能看到任务。
2. 再勾选**设置 → 服务自启（开机即代理）**。确认 `ProxyBridge` 任务仍然存在，
   `%APPDATA%\ProxyBridge\settings.json` 中的 `StartWithWindows` / `StartMinimized` 未被改动，
   设置菜单中的“客户端开机自启”和“客户端开机时最小化”仍可勾选/取消。
3. 注销并重新登录：客户端按设置自动启动（最小化时只显示托盘图标），并能连接已运行的服务；
   关闭客户端窗口后，服务继续按快照代理。
4. 关闭服务自启：`ProxyBridge` 任务和两项客户端自启设置保持不变；关闭客户端窗口后引擎停止。

## 注意事项

- **服务自启 vs. 客户端自启**：两者是独立机制。**服务自启（开机即代理）**只控制服务是否
  在开机时加载快照并接管引擎；**客户端开机自启**是当前用户的登录任务，只控制登录后是否
  启动客户端。可以只开其中一个，也可以同时开启；同时开启时服务从开机起代理，客户端登录后
  连接服务并更新快照。服务自启开关不会移除登录任务，也不会改动客户端自启设置。
- **登录触发 vs. 开机触发**：这个程序有 GUI 和托盘图标，必须运行在已登录的用户会话中。
  真正的“开机（boot）”触发会在 session 0 启动，没有桌面和托盘，所以这里使用当前用户
  “登录时”触发。效果是登录 Windows 后自动启动。服务自启（开机即代理）由
  `ProxyBridgeSvc` 以 `LocalSystem` 在开机时运行，不依赖登录会话。
- **管理员权限**：`ProxyBridge.exe` 的清单为 `requireAdministrator`，手动启动会弹 UAC；
  登录任务以 `HighestAvailable` 启动，不再弹 UAC。因此启用“客户端开机自启”需要使用管理员
  账户（应用本身已提升）。
- **多用户**：任务名固定为 `ProxyBridge`，同一台电脑上最后一个启用该选项的用户会拥有该
  任务；每个用户的 `settings.json` 和配置是独立的。
- **菜单命名变更（旧 → 新）**：
  - `Run at Startup` / “开机时运行” → **设置 → 客户端开机自启**（`Start Client at Logon`）
  - `Start Minimized at Boot` / “开机时最小化” → **设置 → 客户端开机时最小化**
    （`Start Client Minimized at Logon`）
  - `Service Mode (start at boot)` / “服务模式（开机启动）” → **设置 → 服务自启（开机即代理）**
    （`Service Auto-start (proxy at boot)`）
  `settings.json` 字段 `StartWithWindows`、`StartMinimized`、`ServiceMode` 不变，升级后原有
  设置继续生效。
- **更新器**：`帮助 → 检查更新` 已改为读取本 fork 的 `proxybridge.json`，CLI 的
  `--update` 也查询本 fork 的 Releases，不再提供官方安装包。已经安装的旧版（仍是官方
  feed）需要手动安装一次本 fork 的 4.5.0 安装包，之后才会走 fork 更新。
- **版本号**：本 fork 版本为 4.5.0。后续发布请同步修改 `resource.h`、`app.manifest`、
  `app.test.manifest`、`ProxyBridge.nsi`、CLI/引擎的 `VERSION`、`CONTRIBUTING.md`；
  `Windows/tests/run_tests.ps1` 有版本一致性检查。
