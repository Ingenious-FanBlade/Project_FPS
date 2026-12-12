# 玩家公共状态接口（F08-01）

## 1. 模块职责与状态

本模块实现 `ABattlePlayerState`：正式对战中的玩家公共状态，保存并复制队伍、击杀与死亡计数，供记分板、敌我过滤与队伍识别读取。

- 实现状态：**M1 复制字段已实现**；`TeamId` 由 `SetTeam` 提交，`Kills`／`Deaths` 仅为复制字段。
- 未实现：击杀与死亡的写入逻辑（M2 F08-03 计分）、正式分队流程（M2 F08-02）、比分与战绩展示（F09-02）。
- 调用方：PIE 直连服务器分队、F06-02 敌我过滤；F09-02 本队显示已接入。
- 执行端：写入仅服务器；客户端只读取复制值。
- 设计依据：[服务端设计第 2 节状态归属](../Design/03-server.md#2-状态归属)（PlayerState：队伍、击杀、死亡、玩家显示信息）。

相关源码：

- `Source/Project_FPS/Battle/BattlePlayerState.h/.cpp`
- `Source/Project_FPS/Battle/BattleGameMode.cpp`（`PlayerStateClass` 绑定）

配套模块：[比赛状态](MatchState.md)、[基础战斗 HUD](BattleHUD.md)。

## 2. 队伍枚举

`EBattleTeamId`（`BattleTypes.h`）：

| 取值 | 数值 | 含义 |
| --- | --- | --- |
| `None` | 0 | 未分队；S1 默认值 |
| `Red` | 1 | 红队 |
| `Blue` | 2 | 蓝队 |

首版为两队对抗（[玩法设计对局规则](../Design/01-gameplay.md#2-对局规则)）。数值与 `ABattleGameState::TeamScores` 的下标对应，不得调整。

## 3. 复制属性

| 属性 | 类型 | 默认值 | 复制条件 | RepNotify | 实现状态 |
| --- | --- | --- | --- | --- | --- |
| `TeamId` | `EBattleTeamId` | `None` | `COND_None` | `OnRep_TeamId` | PIE 直连联调由服务器在玩家登录时写入；正式分队待 M2 |
| `Kills` | `int32` | `0` | `COND_None` | 无 | 仅复制字段；写入属 M2 F08-03 |
| `Deaths` | `int32` | `0` | `COND_None` | 无 | 仅复制字段；写入属 M2 F08-03 |

复制范围：所有客户端可见。S1 中 `Kills`／`Deaths` 恒为 0，客户端不得据此展示为"本局战绩已统计"。

## 4. 接口

| 接口 | 执行端 | 输入与输出 | 说明 |
| --- | --- | --- | --- |
| `GetTeam() : EBattleTeamId` | 两端 | 无入参 | 纯读，无副作用 |
| `SetTeam(EBattleTeamId)` | **仅服务器** | 目标队伍 | 非权威调用直接返回；队伍变化时在权威端触发 `OnTeamChanged` |

权威与约束：

- 队伍由服务器决定，客户端不能自定身份（[服务端设计第 3 节](../Design/03-server.md#3-比赛生命周期)）。
- `SetTeam` 不校验队伍人数均衡；均衡规则属 M2 F08-02。
- 击杀与死亡没有对外提交接口；M2 在 GameMode 内消费 F06 的唯一死亡事件后写入。

## 5. 生命周期

- PlayerState 由 `ABattleGameMode::PlayerStateClass` 在玩家进入时创建，玩家断开时销毁。
- 跨地图重载后重建，S1 不持久化任何字段。
- `OnTeamChanged` 是无入参、无返回值的本地 C++ 多播委托。权威端仅在 `SetTeam` 实际改变值时广播，客户端由 `OnRep_TeamId` 广播。控制器绑定后主动读取 `GetTeam()`，因此队伍值可先于或晚于控制器收到 PlayerState 引用。收到新对象时解除旧订阅；缺少对象或队伍为 `None` 时隐藏标签。
- S1 不涉及 MatchId／RoundId 与 LifeId 关联，这些标识在 [比赛状态](MatchState.md) 与 F06 中维护。

## 6. 未实现与待验证

| 项 | 状态 |
| --- | --- |
| 分队与 `SetTeam` 的实际调用 | PIE 直连登录已接入；正式分队待 M2 F08-02 |
| 击杀／死亡计数写入 | **未实现**（M2 F08-03） |
| 本队与记分板 | 正式 Battle HUD 已接入本队显示；比分和战绩待实现 |
| 敌我过滤读取 `GetTeam` | F06-02 已实现 |
| 队伍复制与 RepNotify 联机表现 | 双客户端 PIE 已验证两端显示各自队伍，且队伍值变化后隐藏和恢复；独立进程联机待验证 |

## 7. 变更记录

| 日期 | 变更 | 接口影响 | 验证状态 |
| --- | --- | --- | --- |
| 2026-11-12 | 新建 F08-01 M1 玩家公共状态：队伍、击杀、死亡复制字段与 `OnRep_TeamId`、`SetTeam` 提交入口 | 新增 `ABattlePlayerState`；无客户端请求型 RPC | C++ 编译与仓库文本检查待执行；联机复制待验证 |
| 2026-12-09 | PIE 直连登录调用 `SetTeam` | 服务器权限、`TeamId` 类型与复制范围沿用原契约 | 双客户端 PIE 验证分队、扣血与阵亡。[分队与验证](MatchState.md#7-激活方式) |
| 2026-12-12 | 接入本地队伍变化通知 | 新增 C++ 委托 `OnTeamChanged`；权威分队规则和复制范围沿用原契约 | 验证见 [BattleHUD.md](BattleHUD.md#12-f09-02-本队显示与-f09-05-同地图跨局清理) |
