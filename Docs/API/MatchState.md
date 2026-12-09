# 比赛状态接口（F08-01）

## 1. 模块职责与状态

本模块实现 F08-01 在 M1 阶段的范围：公共比赛状态（GameState）、玩家公共状态（PlayerState）与 GameMode 阶段的持有者。服务器保存并复制状态，客户端只读取。

- 实现状态：**M1 最小实现**。RoundId、比赛阶段、阶段截止时间、队伍、击杀与死亡已声明并复制；阶段推进仅有 `Waiting → Countdown → InProgress` 骨架。
- 未实现：比分与胜负（F08-03）、结算与中止（F08-04）、清场与重置（F08-05）、正式名单分队（F08-02）、匹配名单（M3）。
- 调用方：F04-04（行为限制）读取阶段；F05-03（权威开火）校验阶段；F06-04／F06-05（重生与保护，**待与 F06 负责人对齐**）查询阶段许可；F09 读取阶段与时间用于展示。
- 执行端：`ABattleGameMode`、`ABattleGameState`、`ABattlePlayerState` 的状态写入仅在服务器；客户端消费复制属性与 RepNotify。
- 设计依据：[服务端设计第 2 节状态归属](../Design/03-server.md#2-状态归属)、[服务端设计第 3 节比赛生命周期](../Design/03-server.md#3-比赛生命周期)、[总览 F08](../Design/00-overview.md#63-可认领的功能与模块清单)。

相关源码：

- `Source/Project_FPS/Battle/BattleTypes.h`
- `Source/Project_FPS/Battle/BattleGameMode.h/.cpp`
- `Source/Project_FPS/Battle/BattleGameState.h/.cpp`

配套模块：[玩家公共状态](PlayerState.md)、[基础战斗 HUD](BattleHUD.md)、[M1 与 M2 工作清单](../Tasks/05-m1-m2-checklist.md)。

## 2. 比赛阶段枚举

`EBattleMatchPhase`（`BattleTypes.h`），声明于 `UENUM(BlueprintType)`。

| 取值 | 数值 | 含义 | 可移动 | 可冲刺 | 可攻击 | 可换弹 | 可重生 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `None` | 0 | 未初始化或没有有效对局 | 否 | 否 | 否 | 否 | 否 |
| `Waiting` | 1 | 等待名单就绪 | **是** | **是** | 否 | 否 | 否 |
| `Countdown` | 2 | 开局倒计时 | 否 | 否 | 否 | 否 | 否 |
| `InProgress` | 3 | 对局中 | 是 | 是 | 是 | 是 | 是 |
| `Ended` | 4 | 结算中 | 否 | 否 | 否 | 否 | 否 |
| `Aborted` | 5 | 对局中止 | 否 | 否 | 否 | 否 | 否 |
| `Resetting` | 6 | 清场与重置 | 否 | 否 | 否 | 否 | 否 |

### 2.1 权限矩阵的接口归属

| 列 | 判定函数 | 说明 |
| --- | --- | --- |
| 可移动 | `ABattleGameMode::CanMove` | `Waiting`、`InProgress` 为真 |
| 可冲刺 | 同 `CanMove` | 冲刺跟随移动许可，不单独判定 |
| 可攻击 | `ABattleGameMode::CanAttack` | 仅 `InProgress` 为真 |
| 可换弹 | `ABattleGameMode::CanReload` | 仅 `InProgress` 为真；与 `CanAttack` 取值相同但为独立契约 |
| 可重生 | `ABattleGameMode::CanRespawn` | 仅 `InProgress` 为真；实际重生时机由 F06-04 决定 |

所有判定函数**仅服务器使用**，且**只判断阶段**；存活、生命期、弹药与换弹状态由 F05／F06 各自叠加检查。

约束：

- 枚举值一经发布不得插入、删除或调整顺序，否则复制序列化与旧客户端不一致。
- `Waiting` 允许移动、冲刺与观察，禁止攻击与重生，依据[玩法设计第 3 节](../Design/01-gameplay.md#3-角色与操作)「死亡或比赛未开始时禁止攻击」。
- 阶段只由 `ABattleGameMode` 在服务器推进，客户端不得自行推进。
- 角色侧以**权限差分**响应阶段变化：只要"之前允许移动或攻击、现在不允许"，就执行一次清理（中断换弹、取消冲刺、禁用移动与输入）。这覆盖了 `Waiting → Countdown` 这类不经过 `InProgress` 的转换。详见[角色移动与行为限制](CharacterMovement.md)。

## 3. 对局标识

### `FBattleRoundIdentity`

| 字段 | 类型 | 含义 |
| --- | --- | --- |
| `RoundId` | `int32` | 实例内对局序号，从 1 开始单调递增，不跨实例比较 |
| `MatchId` | `FGuid` | 对局标识；M1 为本地生成的占位值，M3 起由大厅／匹配服务注入 |
| `ServerStartTime` | `double` | 服务器建立本局的世界时间（秒） |

生成规则：`ABattleGameMode::PostInitializeComponents` 建立第一局；`AdvanceRoundId()` 每次调用递增 `NextRoundId` 并写入 GameState。M1 不重置，M2 的 F08-05 在 `Resetting` 完成后调用 `AdvanceRoundId()`。

### `FBattleLifeId`（定义在 `BattleTypes.h`，分配逻辑属 F06，**待与 F06 负责人对齐**）

| 字段 | 类型 | 含义 |
| --- | --- | --- |
| `RoundId` | `int32` | 所属对局序号，必须等于 GameState 当前 `RoundId` |
| `LifeIndex` | `int32` | 本局内出生序号，首次为 1，每次重生加 1，不复用 |

唯一键：M1／M2 为 `(RoundId, LifeIndex)`；M3 起扩展为 `(MatchId, RoundId, LifeIndex)`。跨局时两者都变化，旧请求自然失效。

## 4. 复制属性

### `ABattleGameState`

| 属性 | 类型 | 复制条件 | RepNotify | 用途 |
| --- | --- | --- | --- | --- |
| `RoundIdentity` | `FBattleRoundIdentity` | `COND_None` | `OnRep_RoundIdentity` | 新局开始，订阅方丢弃旧局回调 |
| `MatchPhase` | `EBattleMatchPhase` | `COND_None` | `OnRep_MatchPhase` | 输入门控与界面显示 |
| `PhaseEndServerTime` | `double` | `COND_None` | `OnRep_PhaseEndTime` | 客户端按本地 Clock 计算剩余时间 |
| `TeamScores[3]` | `int32` | `COND_None` | 无 | **M2 预留**，S1 恒为 0 |
| `TeamPlayerCounts[3]` | `uint8` | `COND_None` | 无 | **M2 预留**，S1 不维护 |

下标对应 `EBattleTeamId` 的数值（0 = None，1 = Red，2 = Blue），因此数组长度为 3。

### `ABattlePlayerState`

| 属性 | 类型 | 复制条件 | RepNotify | 用途 |
| --- | --- | --- | --- | --- |
| `TeamId` | `EBattleTeamId` | `COND_None` | `OnRep_TeamId` | 敌我过滤与队伍识别 |
| `Kills` | `int32` | `COND_None` | 无 | **M2 预留**，S1 恒为 0 |
| `Deaths` | `int32` | `COND_None` | 无 | **M2 预留**，S1 恒为 0 |

## 5. 接口

### `ABattleGameState`

| 接口 | 执行端 | 说明 |
| --- | --- | --- |
| `GetMatchPhase() : EBattleMatchPhase` | 两端 | 纯读 |
| `GetRoundIdentity() : const FBattleRoundIdentity&` | 两端 | 纯读 |
| `GetPhaseEndServerTime() : double` | 两端 | 纯读 |
| `GetTeamScore(EBattleTeamId) : int32` | 两端 | 纯读；M2 起有意义 |
| `OnMatchPhaseChanged`（动态多播，`EBattleMatchPhase`） | 两端 | 阶段变化；服务器提交时显式广播，客户端由 RepNotify 广播 |
| `OnRoundIdentityChanged`（动态多播，无参） | 两端 | 对局标识变化 |
| `SetMatchPhase(EBattleMatchPhase, double)` | **仅服务器** | 非权威调用直接返回，不广播 |
| `SetRoundIdentity(const FBattleRoundIdentity&)` | **仅服务器** | 非权威调用直接返回 |

### `ABattlePlayerState`

| 接口 | 执行端 | 说明 |
| --- | --- | --- |
| `GetTeam() : EBattleTeamId` | 两端 | 纯读 |
| `SetTeam(EBattleTeamId)` | **仅服务器** | PIE 直连联调在 `PostLogin` 调用；正式 M2 分队流程待接入 |

### `ABattleGameMode`

| 接口 | 执行端 | 语义 |
| --- | --- | --- |
| `CanAttack(const ABattlePlayerState*) const` | **仅服务器** | 阶段为 `InProgress` 时返回 true；**只判断阶段**，存活、生命期与弹药由 F05-03／F06 叠加 |
| `CanReload(const ABattlePlayerState*) const` | **仅服务器** | 阶段为 `InProgress` 时返回 true；独立契约，换弹时机的设计调整只改此处 |
| `CanRespawn(const ABattlePlayerState*) const` | **仅服务器** | 阶段为 `InProgress` 时返回 true；**只判断阶段**，重生计时与出生点由 F06-04 负责 |
| `CanMove(const ABattlePlayerState*) const` | **仅服务器** | `Waiting` 与 `InProgress` 返回 true，其余为 false；冲刺跟随此许可 |
| `GetRoundIdentity() : FBattleRoundIdentity` | 两端 | 转发 GameState 的值 |
| `GetMatchPhase() : EBattleMatchPhase` | 两端 | 转发 GameState 的值 |

当前实现中四个 `Can*` 查询不读取 `InPlayerState`（尚无队伍与存活信息相关的阶段规则），参数保留供后续加入队伍与空队判断后使用；签名不得改动。四个函数均以显式 `switch` 覆盖全部阶段枚举值，新增阶段时必须同步更新。

### 阶段推进（服务器内部）

| 入口 | 触发 | 结果 |
| --- | --- | --- |
| `PostInitializeComponents` | 地图初始化 | `AdvanceRoundId()` 后进入 `Waiting` |
| `PostLogin` | PIE 世界且 `bAllowDirectConnectAutoStart` 为真，登录者未分队且非纯观战者 | 服务端先将玩家分到人数较少的一队，同人数时优先红队 |
| `PostLogin` | 玩家进入且 `bAllowDirectConnectAutoStart` 为真、`GetNumPlayers() >= DirectConnectExpectedPlayers` | 进入 `Countdown`，写入截止时间并启动计时器 |
| `OnCountdownFinished` | 倒计时到期 | 进入 `InProgress` |

M1 不实现 `Ended`／`Aborted`／`Resetting` 的任何转换。

### 5.1 调试入口：强制推进回合

在 M2 地图重载（F08-05）完成前，用于验证"拒绝上一局请求"（`StaleRound`）。

| 接口 | 执行端 | 说明 |
| --- | --- | --- |
| `ABattleGameMode::ForceAdvanceRound() : bool` | **仅服务器** | 调用 `AdvanceRoundId()` 生成新 `RoundId`，并把阶段重置为 `InProgress`；返回是否成功 |
| `ABattlePlayerController::Server_BattleForceNewRound()` | Server RPC（Reliable） | 客户端请求转发 |
| `ABattlePlayerController::BattleForceNewRound()` | 任意窗口的 `Exec` | Server 窗口直接执行；Client 窗口经 RPC 转发 |

行为约束：

- 复用正式流程的 `AdvanceRoundId()`，`RoundId` 递增、`MatchId` 重新生成、`ServerStartTime` 更新，与后续正式重置保持一致。
- 阶段强制回到 `InProgress`，便于在命令后直接发送开火 / 换弹请求验证拒绝。
- 仅用于自测，**不替代**地图重载与 `Resetting` 阶段（属 F08-05）。

## 6. 配置

位于 `Config/DefaultGame.ini`：

```ini
[/Script/Project_FPS.BattleGameMode]
FallbackPawnClass=/Game/Battle/BP_BattleCharacter.BP_BattleCharacter_C
bAllowDirectConnectAutoStart=True
DirectConnectExpectedPlayers=2
StartCountdownSeconds=5.000000
```

| 配置 | 类型 | 默认值 | 含义 |
| --- | --- | --- | --- |
| `FallbackPawnClass` | `TSoftClassPtr<ABattleCharacter>` | `BP_BattleCharacter_C`（项目配置） | GameMode 的 `DefaultPawnClass` 为空时，服务器在 `InitGame` 同步加载此类。配置为空或加载失败时记录错误，默认 Pawn 无法生成 |
| `bAllowDirectConnectAutoStart` | `bool` | `True` | M1 直连联调时自动推进到倒计时；M3 由匹配名单替代 |
| `DirectConnectExpectedPlayers` | `int32` | `2` | 直连模式下视为已达成的名单人数；联调基线为 2 人 |
| `StartCountdownSeconds` | `float` | `5.0` | 开局倒计时，与[玩法设计对局规则](../Design/01-gameplay.md#2-对局规则)的 5 秒基线一致 |

## 7. 激活方式

`/Game/FirstPerson/Lvl_FirstPerson` 的 World Settings 已将 GameMode Override 设为 `BP_BattleGameMode`。该蓝图继承 `ABattleGameMode`，并将 Default Pawn Class 设为 `BP_BattleCharacter`。打开地图直接运行 PIE 即可使用这组配置。

PIE 直连启用时，服务器在 `PostLogin` 先分队，再判断是否进入开局倒计时。首两名未分队的参战者分别进入红队和蓝队。已分队玩家保留当前队伍，纯观战者跳过分配。队伍随原有 `TeamId` 复制。这个入口受编辑器构建和 PIE WorldType 限制。

2026-12-09 接入 PIE 直连分队，沿用 `SetTeam`、`TeamId` 复制及开局阶段接口。UE 5.8.4 Editor 模块编译通过。双客户端 PIE 验证两名玩家分属红蓝，四次服务端有效命中使蓝队角色血量从 100 降至 0，蓝队客户端收到零血和阵亡 HUD。UE 通用 PIE 自动化将既有的死亡 `Error` 日志计为失败，分队、扣血及阵亡场景断言通过。

其他地图可在 World Settings 指定 `BP_BattleGameMode`。需要用 URL 显式选择时，给地图名附加以下参数。

```text
?game=/Game/Battle/BP_BattleGameMode.BP_BattleGameMode_C
```

- 旧 URL `?game=/Script/Project_FPS.BattleGameMode` 仍可使用，此时 Pawn 类由 `FallbackPawnClass` 提供。已有 GameMode 蓝图配置的 `DefaultPawnClass` 优先。更换角色时可在 `BP_BattleGameMode` 的 Class Defaults 修改 Default Pawn Class，并同步更新旧入口使用的配置。
- 服务器通过 UE 的玩家出生流程生成 Pawn 并交给 `ABattlePlayerController` 控制。`BP_BattleCharacter` 继承 `ABattleCharacter`，为第一人称网格、镜头和出生装备提供资产配置；客户端按常规角色复制获得 Pawn。GameState、PlayerState 和 PlayerController 仍由原生 Battle 类提供。参见[角色移动](CharacterMovement.md)及[武器系统](WeaponSystem.md)。

## 8. 生命周期与清理

- 对局标识在 `PostInitializeComponents` 生成；地图重载后服务器建立新 RoundId，客户端通过 `OnRep_RoundIdentity` 丢弃旧局回调。
- 玩家断开时其 `ABattlePlayerState` 由引擎销毁；S1 不维护队列、票据或跨局战绩。
- `OnMatchPhaseChanged` 在 Controller 与 GameState 销毁前须由订阅方解绑，避免旧回调。
- S1 不涉及 MatchId 有效期、入场资格与实例释放，这些属 M3。

## 9. 未实现与待验证

| 项 | 状态 |
| --- | --- |
| 阶段 `Ended`／`Aborted`／`Resetting` 的转换 | **未实现**（M2 F08-04／F08-05） |
| 比分、胜负、平局 | **未实现**（M2 F08-03） |
| 分队写入 `TeamId` | 已用于 PIE 直连联调；正式名单分队待 M2 F08-02 |
| 空队中止 | **未实现**（M2） |
| 地图重置与 RoundId 再生成 | **未实现**（M2 F08-05 调用 `AdvanceRoundId()`）；当前仅提供 `ForceAdvanceRound` 调试入口 |
| 匹配名单与入场就绪 | **未实现**（M3 F03） |
| `MatchId` 由匹配服务注入 | **未实现**（M3），M1 为本地 Guid |
| LifeId 分配 | **未实现**，结构已定义；**待与 F06 负责人对齐** |
| Lua 规则接入点 | **未实现**；M1 规则由 C++ 实现，Lua 接入待 DS 验证 |
| 复制与 RepNotify 的实际联机表现 | **待验证**（需两个独立客户端） |
| 阶段时间按客户端 Clock 换算的显示 | **待验证** |

## 10. 变更记录

| 日期 | 变更 | 接口影响 | 验证状态 |
| --- | --- | --- | --- |
| 2026-11-12 | 新建 F08-01 M1 比赛状态：阶段枚举、RoundId、复制属性与 RepNotify、阶段许可查询、M1 直连联调配置 | 新增 4 个 Battle 类与上述接口；无客户端请求型 RPC | C++ 编译与仓库文本检查待执行；联机复制待验证 |
| 2026-11-15 | S3 F05-01 完成前置项 1：`ABattleCharacter` 已开启 `bReplicates`，并新增武器组件与出生装备 | 本模块契约不变；`ABattleCharacter` 复制能力变化见 [武器系统](WeaponSystem.md) | C++ 编译与仓库文本检查待执行 |
| 2026-11-29 | Battle 原生联调入口改为加载角色蓝图 | 新增 `FallbackPawnClass` 配置。已有蓝图 Pawn 默认值优先，旧 URL 仍有效；比赛状态 API 与复制字段保持原有契约 | UE 5.8.3 Editor 编译通过；默认地图、显式蓝图和原生 URL 均在独立进程验证了 Pawn 生成与控制器持有 |
| 2026-12-03 | M2 阶段清理联动：阶段离开 `InProgress` 时角色主动中断换弹、取消冲刺、禁用移动与输入；开火与换弹在非 `InProgress` 阶段以 `PhaseDenied` 拒绝 | 本模块 API 与复制字段不变；新增 `BattleTestPhase` 调试命令用于阶段切换自测（任意窗口，客户端经 `Server_BattleTestPhase` 转发）。清理契约见[角色移动与行为限制](CharacterMovement.md) | UE 5.8.4 Editor 构建通过；`BattleTestPhase` 切换后在客户端观察到 `PhaseDenied` 与换弹中断日志 |
| 2026-12-03 | F05-04 与 F06-01 联调验收：服务器射线命中后真实扣血、生命归零触发死亡 | 本模块无改动；死亡后的开火与换弹拒绝依赖本模块 `CanAttack` 与角色的 `bIsAlive` | 双客户端 PIE 通过 |
| 2026-12-03 | 新增调试入口 `ForceAdvanceRound` / `BattleForceNewRound`，用于在 F08-05 完成前验证拒绝上一局请求 | 新增 `ABattleGameMode::ForceAdvanceRound`、`ABattlePlayerController::BattleForceNewRound`（Exec）与 `Server_BattleForceNewRound`（Reliable Server RPC）；既有契约不变 | 待编译与 PIE 验证 `StaleRound` 拦截 |
| 2026-12-03 | F04-04 细化阶段权限矩阵：新增 `CanReload`；四个 `Can*` 改为显式 `switch` 覆盖全部阶段；补充"可冲刺"列与接口归属表 | 新增 `ABattleGameMode::CanReload`（`BlueprintCallable`，仅服务器使用）；`CanMove`／`CanAttack` 取值不变，实现改为穷尽枚举；换弹链改用 `CanReload` | 待编译与 PIE 验证各阶段权限 |
