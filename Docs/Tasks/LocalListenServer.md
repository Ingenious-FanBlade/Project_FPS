# 局域网 Listen Server 联调说明

适用范围：助教验收前的局域网联调，使用现有 UE 工程和 Listen Server，不引入大厅／匹配服务。正式交付仍按 [服务端设计](../Design/03-server.md) 使用 Dedicated Server。

## 1. 启动前检查

1. 地图 `/Game/FirstPerson/Lvl_FirstPerson` 的 World Settings → GameMode Override 选择 `/Game/Battle/BP_BattleGameMode`。
2. `BP_BattleGameMode` 的 Class Defaults：
   - `DefaultPawnClass` = `/Game/Battle/BP_BattleCharacter`（如为空，`ABattleGameMode::InitGame` 会使用 `FallbackPawnClass`）。
   - `PlayerControllerClass` = `ABattlePlayerController` 或其蓝图子类。
   - `GameStateClass` = `ABattleGameState`、`PlayerStateClass` = `ABattlePlayerState`（构造函数默认）。
3. `Config/DefaultGame.ini` 的 `[/Script/Project_FPS.BattleGameMode]`：
   - `bAllowDirectConnectAutoStart=True`
   - `DirectConnectExpectedPlayers=2`（**最小开局人数**，不是人数上限；达到该值即进入 5 秒倒计时，第 3 个及更多客户端仍可加入）
   - `StartCountdownSeconds=5.000000`
4. 地图中应放置与预期玩家数量相同的 `PlayerStart`。`Lvl_FirstPerson` 需在编辑器中确认；不足时复制并分散到互不重叠的位置（**引擎默认出生逻辑不保证不重叠**）。
5. 自动分队：`ABattleGameMode::PostLogin` 在 `bAllowDirectConnectAutoStart=True` 时对 PIE 与独立进程（`-listen`／打包运行包）都执行红蓝交替分队，无需额外配置；如蓝图手动设置了 `TeamId` 则以蓝图为准。
6. `ABattleGameMode::Logout` 会记录 `Battle player logout` 日志并中断离开玩家的换弹状态，用于排查退出清理。

## 2. 启动方式

在项目根目录使用 PowerShell 7，`<URoot>` 为 UE 5.8 根目录，`<ProjectDir>` 为工程目录。先启动主机，再逐台启动客户端。

### 主机（Listen Server）

```powershell
& '<URoot>\Engine\Binaries\Win64\UnrealEditor.exe' '<ProjectDir>\Project_FPS.uproject' '/Game/FirstPerson/Lvl_FirstPerson?game=/Game/Battle/BP_BattleGameMode' -listen -log -windowed -resx=1280 -resy=720 -port=7777
```

若 `BP_BattleGameMode` 未设置 DefaultPawn，请确认 `FallbackPawnClass` 或蓝图设置；也可以在 `?game=` 后使用蓝图完整路径。

### 客户端（同机或局域网其他电脑）

```powershell
& '<URoot>\Engine\Binaries\Win64\UnrealEditor.exe' '<ProjectDir>\Project_FPS.uproject' '/Game/FirstPerson/Lvl_FirstPerson' -game -log -windowed -resx=1280 -resy=720 -windowed
```

连接到主机：

```text
open <主机局域网IP>:7777
```

或启动参数：

```powershell
& '<URoot>\Engine\Binaries\Win64\UnrealEditor.exe' '<ProjectDir>\Project_FPS.uproject' '/Game/FirstPerson/Lvl_FirstPerson' -game -log -windowed -resx=1280 -resy=720 -windowed -ExecCmds="open <主机局域网IP>:7777"
```

> 默认端口为 `7777`（UDP）。若主机命令中的 `-port` 不同，客户端使用相同端口。

## 3. 端口与防火墙

- 自由战斗由主机监听 TCP/UDP；UE 联机惯用端口为 **7777 UDP/TCP**，以实际日志中的 `LogNet: ... port 7777` 为准。
- Windows 防火墙需允许 `UnrealEditor.exe` 或打包后的游戏可执行文件通过**专用网络**：
  - 设置 → 网络和 Internet → Windows 防火墙 → 允许应用通过防火墙；
  - 或管理员 PowerShell：

```powershell
New-NetFirewallRule -DisplayName "ProjectFPS Listen 7777" -Direction Inbound -Protocol UDP -LocalPort 7777 -Action Allow -Profile Private
New-NetFirewallRule -DisplayName "ProjectFPS Listen 7777 TCP" -Direction Inbound -Protocol TCP -LocalPort 7777 -Action Allow -Profile Private
```

- 确认主机和客户端在**同一局域网**，且不在“公用网络”配置文件；可用 `ipconfig` 查主机 IPv4 地址。
- 若连接不上：先在主机本机执行 `open 127.0.0.1:7777` 排除工程配置问题，再检查防火墙和网络配置文件。

## 4. 打包注意事项

使用项目脚本 `Build/CI/Build-Local.ps1` 生成运行包时：

```powershell
pwsh -NoProfile -File Build/CI/Build-Local.ps1 `
  -EngineRoot '<URoot>' -BuildKind Game `
  -Maps @('/Game/FirstPerson/Lvl_FirstPerson')
```

- 地图必须包含在 `-Maps` 中，且游戏内容（Lua、蓝图、数据资产）随包 Cook。
- 运行包中启动主机：

```text
Project_FPS.exe /Game/FirstPerson/Lvl_FirstPerson?game=/Game/Battle/BP_BattleGameMode -listen -log -port=7777
```

- 客户端：

```text
Project_FPS.exe /Game/FirstPerson/Lvl_FirstPerson -game -log -ExecCmds="open <主机IP>:7777"
```

- 独立 Server Target 的完整构建与运行仍属于后续验证项；本说明只针对 Listen Server 联调。

## 5. 最小测试流程

1. 主机进入地图，确认日志出现 `ABattleGameMode` 初始化与 `Waiting` 阶段。
2. 主机连接 1 人时，确认 `Countdown` 不启动（默认需要 2 人）；主机日志应出现 `Direct-connect team: PlayerId=... Team=Red WorldType=...`。
3. 第 2 个客户端连接，主机日志出现该玩家的 `Direct-connect team: ... Team=Blue`，随后迁移到 `Countdown`，5 秒后进入 `InProgress`。
4. 第 3 个客户端加入，确认能获得角色、HUD 与输入；默认配置允许第 3 人加入（`DirectConnectExpectedPlayers` 是**最小开局人数**，不是上限），按红蓝交替分配。
5. 观察主机和客户端各自的 WASD、左键、R 键行为，确认主机端与客户端行为一致；确认主机与客户端互相命中可扣血（红蓝不同队时 `DecideDamage` 放行）。
6. 客户端退出后，在主机日志确认 `Battle player logout: Player=... RemainingPlayers=... Phase=...`，并确认离开玩家的换弹状态被中断、角色与 HUD 清理。

## 6. 当前已知限制

- `DirectConnectExpectedPlayers` 是**最小开局人数**，不是“最多人数”上限；3 客户端测试时第 3 人可在比赛开始后加入。
- `PlayerStart` 数量与防重叠需在编辑器中人工确认。
- Listen Server 主机同时承担服务器与客户端，主机输入路径与客户端输入路径需分别验证。
- 自动分队为红蓝交替（按人数较少队分配），不涉及真实匹配分组；正式流程由 M3 匹配服务负责。
