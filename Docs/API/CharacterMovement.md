# 角色移动与行为限制接口（F04-02 / F04-04）

## 1. 模块职责与状态

本模块实现 F04 在 S3 范围内的服务端移动能力：冲刺状态与速度、冲刺与开火的互斥、依据比赛阶段对移动能力的基础门控，以及服务端水平位移防作弊校验。

- 实现状态：
  - **F04-04 已实现**：冲刺状态复制、服务器权威速度、阶段移动门控、冲刺与开火互斥。
  - **F04-02 M1 已完成**：移动预测与远端平滑使用引擎原生 CharacterMovement，已接入服务端水平位移校验与拉回、冲刺本地预测与服务器拒绝回滚。
- **未实现**：自定义移动预测与回滚、远端平滑参数调优、服务端正式死亡移动限制（F06）、结算流程（M2 阶段流转）、体力／耐力系统。
- 调用方：客户端输入提交 `Server_SetSprint`；服务器 `ABattleGameMode::CanMove` 提供阶段许可。
- 执行端：冲刺状态、速度、移动禁用与位移校验由**服务器**决定；客户端只做预测与表现同步。
- 设计依据：[客户端设计第 2 节移动与第一人称表现](../Design/02-client.md#2-移动与第一人称表现)、[玩法设计第 3 节角色与操作](../Design/01-gameplay.md#3-角色与操作)、[服务端设计第 2 节状态归属](../Design/03-server.md#2-状态归属)、[服务端设计第 5 节战斗校验](../Design/03-server.md#5-战斗校验)。

相关源码：

- `Source/Project_FPS/Battle/BattleCharacter.h/.cpp`
- `Source/Project_FPS/Battle/BattleGameMode.h/.cpp`（`CanMove`，未改动）

配套模块：[比赛状态](MatchState.md)、[武器系统](WeaponSystem.md)。

## 2. 冲刺状态

### 2.1 复制属性

| 属性 | 类型 | 复制条件 | RepNotify | 用途 |
| --- | --- | --- | --- | --- |
| `bIsSprinting` | `bool` | `COND_None`（所有人可见） | `OnRep_IsSprinting` | 服务器权威冲刺状态；远端角色也需要该状态做表现 |

复制范围取 `COND_None` 而非 `COND_OwnerOnly`，因为其他客户端需要看到对手在冲刺。

### 2.2 速度

| 常量 | 默认值 | 类型 | 说明 |
| --- | --- | --- | --- |
| `WalkSpeed` | `300.0f` | `UPROPERTY(EditDefaultsOnly)` | 正常行走速度 |
| `SprintSpeed` | `600.0f` | `UPROPERTY(EditDefaultsOnly)` | 冲刺速度 |

**速度写入唯一入口**：`ApplySprintSpeed()` 根据 `bIsSprinting` 写 `CharacterMovement->MaxWalkSpeed`。

- 服务器：状态变化后主动调用。
- 客户端：`OnRep_IsSprinting` 与 `HandleMatchPhaseChanged` 中调用。
- 两端结果一致，避免"客户端自己改速度、服务器不认"的模板问题（Horror 模板即为此类反例）。

## 3. 接口

### `Server_SetSprint(bool bWantsSprint)`（**可靠** Server RPC）

| 参数 | 类型 | 含义 |
| --- | --- | --- |
| `bWantsSprint` | `bool` | 客户端请求的冲刺意图 |

- 可靠性：**可靠**。冲刺是低频开关事件，丢失会导致状态卡死（与开火"可丢"的语义不同）。
- 权限：仅拥有者客户端提交。

服务端校验（`_Implementation`）：

| # | 条件 | 结果 |
| --- | --- | --- |
| 1 | `HasAuthority()` | 否 → 直接返回 |
| 2 | `bWantsSprint == false` | **无条件接受**，保证任何校验失败后仍能恢复 |
| 3 | `ABattleGameMode::CanMove(PlayerState)` | 否 → 拒绝 |
| 4 | `WeaponComponent->IsReloading()` | 真 → 拒绝（与武器动作互斥） |
| 5 | 以上通过 | `bIsSprinting = true` 并 `ApplySprintSpeed()` |

### 查询与内部接口

| 接口 | 执行端 | 说明 |
| --- | --- | --- |
| `IsSprinting() : bool` | 两端 | 纯读 |
| `ApplySprintSpeed()` | 两端 | 速度写入唯一入口 |
| `UpdateMovementPermission()` | **仅服务器** | 依据 `CanMove` 设置或解除移动禁用 |
| `HandleMatchPhaseChanged(EBattleMatchPhase)` | 两端 | 阶段变化回调；服务器额外更新移动许可 |

## 4. 移动能力门控

依据 `ABattleGameMode::CanMove`。完整阶段权限矩阵（含攻击、换弹、重生）的权威定义见[比赛状态第 2 节](MatchState.md#2-比赛阶段枚举)。

| 阶段 | 可移动 | 冲刺 |
| --- | --- | --- |
| `None` | 否 | 拒绝 |
| `Waiting` | 是 | 允许 |
| `Countdown` | 否 | 拒绝 |
| `InProgress` | 是 | 允许 |
| `Ended` | 否 | 拒绝 |
| `Aborted` | 否 | 拒绝 |
| `Resetting` | 否 | 拒绝 |

冲刺跟随 `CanMove`，不单独判定。

服务器行为：

- **允许**：仅当 `MovementMode == MOVE_None` 时恢复 `MOVE_Walking`，避免打断空中状态；随后 `ApplySprintSpeed()`。
- **禁止**：强制取消冲刺、`StopMovementImmediately()` 并 `DisableMovement()`。不依赖客户端自觉。
- 无法取得 `ABattleGameMode` 或 `ABattlePlayerState` 时**不做限制**，避免初始化顺序导致误禁用。

触发时机（**不使用 Tick 轮询**，依据[服务端设计第 7 节](../Design/03-server.md#7-频率与运行预算)）：

1. `BeginPlay`（服务器）检查一次。
2. 订阅 `ABattleGameState::OnMatchPhaseChanged`，阶段变化时调用；`EndPlay` 解绑。

## 5. 冲刺与开火互斥

在 `Server_Fire_Implementation` 校验链中新增：

| 位置 | 校验 | 拒绝原因码 |
| --- | --- | --- |
| 第 11 步（射速之后、ShotId 去重之前） | `bIsSprinting == true` → 拒绝 | `Sprinting` |

- 放在去重之前，**不消耗 ShotId 编号**。
- 玩家须先结束冲刺才能开火。拥有者在冲刺期间持续按住全自动武器的开火键，冲刺结束后可在下次续发检查中恢复开火。参见[拥有者开火输入](WeaponSystem.md#61-拥有者开火输入)。
- 设计原文为「按下射击时结束冲刺」，本实现与其存在差异，见第 9 节。

## 6. 输入与第一人称组件

| 动作 | 资产 | 绑定 |
| --- | --- | --- |
| `SprintAction` | 复用 `Content/Variant_Horror/Input/IA_Sprint` | `Started` → `Input_StartSprint`；`Completed` → `Input_StopSprint` |

- `SetupPlayerInputComponent` 优先使用角色蓝图配置的输入动作。`SprintAction` 留空时按上表路径加载，加载失败记录 `Warning` 并跳过绑定。角色蓝图的选用见[比赛状态](MatchState.md#7-激活方式)。
- 绑定方式与既有移动／跳跃输入一致。
- `Content/Battle/BP_BattleCharacter.uasset` 的 `First Person Mesh` 使用运行时 `USkeletalMeshComponent`，设为 `SKM_Manny_Simple` 和 `ABP_FP_Copy`。继承的 `First Person Camera` 挂在该网格的 `head` 骨骼上，并使用控制器旋转。
- 第三人称 `CharacterMesh0` 使用 `ABP_Unarmed`，相对位置 `(-20, 0, -96)` cm、偏航 `-90°`，与现有第一人称模板的角色骨架对齐。第一人称网格依附第三人称网格并仅为拥有者显示。[客户端第一人称设计](../Design/02-client.md#2-移动与第一人称表现)

## 7. F04-02 网络同步与服务端防作弊

### 7.1 网络参数

| 参数 | 值 | 位置 | 说明 |
| --- | --- | --- | --- |
| `bReplicates` | `true` | `ABattleCharacter` 构造函数 | 角色与其组件、移动状态复制到客户端 |
| `PrimaryActorTick.bCanEverTick` | `true` | 构造函数 | 位移校验依赖 Tick |
| `NetUpdateFrequency` | `100` | 构造函数（`SetNetUpdateFrequency`） | 与引擎人形角色默认一致，显式化便于调参 |
| `MinNetUpdateFrequency` | `30` | 构造函数（`SetMinNetUpdateFrequency`） | 空闲时降低带宽 |
| `NetPriority` | `3.0` | 构造函数 | 玩家角色高于普通 Actor |

移动本身的预测、校正与远端平滑**未自定义**，沿用 `ACharacter`／`CharacterMovement` 原生路径（[客户端设计](../Design/02-client.md#2-移动与第一人称表现)）。

### 7.2 服务端水平位移校验

服务器 `Tick` 每帧执行一次，O(1) 开销：

| 步骤 | 内容 |
| --- | --- |
| 跳过条件 | 非服务器、无基准、`MovementMode == MOVE_None`、`DeltaSeconds <= 0` 或 `> MaxMovementCheckDeltaTime`（默认 `0.1` 秒） |
| 测量对象 | **水平 2D 距离**（忽略 Z），排除跳跃、掉落与台阶的垂直位移 |
| 理论上限 | `Max(MaxWalkSpeed, SprintSpeed) * MovementSpeedToleranceRatio(1.5) * DeltaTime + MovementToleranceCms(10.0)` |
| 抖动忽略 | 超出上限但**不足 `MovementRevertExcessThresholdCms`(50.0)** 时视为网络抖动，仅刷新基准不拉回 |
| 超限处理 | `SetActorLocation(LastKnownGoodLocation, TeleportPhysics)` → `StopMovementImmediately()` → `Warning` 日志 → 立即刷新基准 |
| 正常处理 | 刷新 `LastKnownGoodLocation` 为当前位置 |

- **一次超限即拉回**，不累积违规次数（课程项目要求最直接的反馈）。
- 跳过卡顿帧与禁用移动的状态，避免误判。
- 拉回后立即刷新基准，防止连续误判。
- 基准在 `BeginPlay`（服务器）、`EndPlay` 清理，角色重建时重新建立。

### 7.3 冲刺预测与去抖

| 机制 | 实现 |
| --- | --- |
| 本地预测 | 拥有者客户端按下 Shift **立即**按冲刺速度移动（`bLocalSprintPredicted`，不复制） |
| 意图去抖 | `LastSentSprintIntent` 记录上次提交的意图，相同则不重复发送 RPC，避免连按抖动 |
| 权威纠正 | `OnRep_IsSprinting` 到达时以权威值覆盖本地预测 |
| 拒绝回滚 | 服务器校验失败时调用 `Client_SetSprintRejected()`，客户端立即回滚预测 |

`Client_SetSprintRejected` 为 **Reliable Client RPC**：由于拒绝时 `bIsSprinting` 不变、RepNotify 不会触发，必须由该 RPC 主动通知（[服务端设计](../Design/03-server.md#4-操作请求与同步)）。

### 7.4 调试命令

| 命令 | 位置 | 行为 |
| --- | --- | --- |
| `BattleTestTeleport [Distance]` | `ABattlePlayerController` | 对**本端控制的角色**沿朝向前移指定距离（默认 `1000` cm），用于触发服务端拉回 |

- 执行条件仅为 `IsLocallyControlled()`，**不限制 `HasAuthority()`**：Listen Server 的 Server 窗口中该角色同样受控，其位置也需要被位移校验覆盖。
- 客户端上由服务器 `Tick` 拉回；服务器上由自身 `Tick` 拉回（服务器权威位置变化同样要被校验）。
- 仅非 Shipping 构建提供实现；预期打印 `AntiCheat: ... moved ... Reverting to ...` 的 `Warning`。

## 8. 比赛阶段切换时的清理（M2）

### 8.1 触发与流程

`ABattleCharacter` 订阅 `ABattleGameState::OnMatchPhaseChanged`（`BeginPlay` 订阅、`EndPlay` 解绑）。

采用**权限差分判断**：比较新旧阶段是否允许"移动或攻击"（`PhaseAllowsMoveOrAttack`，与 `CanMove`／`CanAttack` 矩阵一致）。只要**之前允许、现在不允许**，就执行一次清理。这覆盖了所有会收紧权限的转换，包括 `Waiting → Countdown` 这类不经过 `InProgress` 的路径。

| 步骤 | 动作 | 执行端 |
| --- | --- | --- |
| 1 | `InterruptReload("PhaseExit")`：清换弹计时器与状态，**不落弹药** | 仅服务器 |
| 2 | `ReleaseLocalBattleInput()`：`StopJumping()`、`ConsumeMovementInputVector()`、取消本地冲刺预测 | 拥有者客户端 |
| 3 | `bIsSprinting = false`、`bLocalSprintPredicted = false`、`ApplySprintSpeed()` 复位为 `WalkSpeed` | 两端 |
| 4 | `StopMovementImmediately()`，服务器额外 `DisableMovement()` | 两端（权威禁用仅服务器） |
| 5 | `DisableInput(APlayerController)` | 两端 |

之后统一调用 `UpdateMovementPermission()` 与 `UpdateInputPermission()` 处理恢复：阶段允许移动时 `SetMovementMode(MOVE_Walking)` + `EnableInput(GetController())`。

### 8.2 统一清理

`Ended`、`Aborted`、`Resetting` **不区分清理内容**，统一执行上述五步。M1／M2 不做按阶段细分，避免过度设计。

### 8.3 输入禁用的权威性限制

`APawn::DisableInput` 在**服务器上对拥有者客户端无效**：输入组件位于客户端，服务器无法远程关闭。因此分两层：

| 层 | 实现 | 权威性 |
| --- | --- | --- |
| 服务端权威 | `DisableMovement()` + 开火／换弹的 `CanAttack`／`CanReload` 拒绝 | 真正的限制 |
| 客户端表现 | 客户端在阶段回调中同样调用 `DisableInput` | 仅表现，可被改客户端绕过 |

依据[总览 F04-04](../Design/00-overview.md#63-可认领的功能与模块清单)「不能只依赖客户端禁用输入」。

### 8.4 调试命令

| 命令 | 位置 | 行为 |
| --- | --- | --- |
| `BattleTestPhase <PhaseValue>` | `ABattlePlayerController` | 强制切换比赛阶段，任意窗口可执行 |

`PhaseValue` 取值：`0=None`、`1=Waiting`、`2=Countdown`、`3=InProgress`、`4=Ended`、`5=Aborted`、`6=Resetting`。

执行路径：

| 执行窗口 | 路径 |
| --- | --- |
| Server 窗口（`HasAuthority()`） | 直接调用 `Server_BattleTestPhase_Implementation` |
| Client 窗口（`IsLocalController()`） | 通过 **Reliable Server RPC** `Server_BattleTestPhase` 转发到服务器执行 |

`Server_BattleTestPhase_Implementation` 内部再次校验 `HasAuthority()` 与枚举值合法，然后调用 `ABattleGameState::SetMatchPhase`。

> 该命令仅用于 M2 阶段流转实现前的自测；阶段流转正式实现后（由他人负责）应改用真实流程验证。

## 9. 与设计文档的差异

| 设计描述 | 当前实现 | 说明 |
| --- | --- | --- |
| `02-client.md:52`「冲刺作为移动状态接入移动预测数据」 | 复制 `bIsSprinting` + 本地轻量预测 + 同步 `MaxWalkSpeed` | 未接入 CharacterMovement 的预测状态机，无回滚 |
| `01-gameplay.md:48`「冲刺与射击互斥，按下射击时结束冲刺」 | 冲刺中开火被**拒绝**，不会自动结束冲刺 | M1 取舍，服务端逻辑更简单；后续可改为自动取消 |
| 设计未规定数值 | `300`／`600` cm/s；倍率 `1.5`、基础容差 `10.0` cm、拉回阈值 `50.0` cm | 按需求给定，可在默认值中调整 |
| 设计未规定反作弊强度 | 单次超限即拉回 | 课程项目取舍，未实现违规累积与封禁 |

## 10. 未实现与待验证

| 项 | 状态 |
| --- | --- |
| 自定义移动预测回滚（F04-02 深层部分） | 未实现；沿用引擎原生校正 |
| 远端平滑参数调优 | 未实现；使用引擎默认 `Exponential` |
| 垂直方向（飞行／穿墙）作弊校验 | 未实现；仅校验水平位移 |
| 违规累积与封禁 | 未实现；不按需求 |
| 死亡状态禁止移动／冲刺（F06） | 拥有者本地输入已接入；服务端正式死亡移动限制待接入 |
| 结算／中止阶段的真实流转（M2） | 未实现；阶段流转由他人负责，`CanMove` 已返回 false，可用 `BattleTestPhase` 强制模拟 |
| 体力／耐力限制 | 未实现；设计未要求首版 |
| 冲刺表现 | 正式 Battle 行走和冲刺共用[脚步音效](BattleAudio.md#脚步)，双客户端待验收。独立冲刺动画和视场变化待实现 |
| 双端速度同步与阶段门控 | 待验证 |
| 防作弊拉回与日志 | 待验证（`BattleTestTeleport`） |
| 冲刺预测与拒绝回滚 | 待验证 |
| 阶段权限丢失的清理（换弹中断、冲刺复位、移动与输入禁用） | 待验证（`BattleTestPhase`） |

## 11. 变更记录

- 2026-12-03 合并 `ABattleCharacter` 重复的属性复制注册函数以修复 C2084，保留 `bIsSprinting` 的复制注册，对外契约不变。UE 5.8.4 Editor 构建通过，双客户端验证待执行。

| 日期 | 变更 | 接口影响 | 验证状态 |
| --- | --- | --- | --- |
| 2026-11-24 | 新建 F04-04：冲刺复制状态、可靠冲刺 RPC、服务器权威速度、阶段移动门控、冲刺与开火互斥 | 新增 `bIsSprinting`（复制）、`Server_SetSprint`、`IsSprinting`、`ApplySprintSpeed`、`UpdateMovementPermission`；开火校验链新增第 11 步与拒绝码 `Sprinting` | C++ 编译与仓库文本检查待执行；双端同步与门控待验证 |
| 2026-11-24 | 新增 F04-02：网络参数显式化、服务端水平位移校验与拉回、冲刺本地预测与去抖、`Client_SetSprintRejected` 拒绝回滚、`BattleTestTeleport` 调试命令 | 新增 `Client_SetSprintRejected`（Reliable Client RPC）、`Tick` 防作弊校验、`RecordMovementBaseline`、`BattleTestTeleport`；`ApplySprintSpeed` 区分本地预测与权威值；冲刺 RPC 发送增加意图去抖 | C++ 编译与仓库文本检查待执行；防作弊拉回与预测回滚待验证 |
| 2026-11-24 | 修正：`BattleTestTeleport` 执行条件放宽为仅 `IsLocallyControlled()`（允许 Listen Server 主机自检）；网络更新频率改用 `SetNetUpdateFrequency`／`SetMinNetUpdateFrequency` 消除 C4996 | 调试命令的宿主范围扩大，服务端校验逻辑不变；网络参数取值不变 | 待编译与联机验证 |
| 2026-12-06 | 修复：阶段清理调用 `ReleaseLocalBattleInput()`，消除该函数此前从未被调用的死代码，避免阶段收回时跳跃与移动输入残留 | 无新增接口；清理流程由 4 步扩展为 5 步 | 待编译与 PIE 验证 |
| 2026-12-03 | F04-04 细化阶段权限矩阵：新增 `CanReload` 独立许可；阶段清理改为权限差分判断，修复 `Waiting → Countdown` 不触发清理的盲区 | `HandlePhaseExitActive` 更名为 `HandlePhasePermissionLost(PreviousPhase, NewPhase)`；新增 `PhaseAllowsMoveOrAttack`；切换换弹链到 `CanReload`；移动与冲刺取值不变 | 待编译与 PIE 验证各阶段权限 |
| 2026-11-28 | 新增 M2 阶段清理：离开 `InProgress` 时中断换弹、取消冲刺、禁用移动与输入；新增 `UpdateInputPermission`；新增 `BattleTestPhase` 调试命令 | 新增 `HandlePhaseExitActive`、`UpdateInputPermission`、`LastKnownPhase`、`BattleTestPhase`；既有 RPC 与校验链不变 | C++ 编译与仓库文本检查待执行；阶段清理待 `BattleTestPhase` 验证 |
| 2026-11-28 | 修正：`BattleTestPhase` 改为任意窗口可用（客户端经 `Server_BattleTestPhase` 可靠 RPC 转发）；防作弊容差放宽为倍率 `1.5`、基础 `10.0` cm，并新增 `MovementRevertExcessThresholdCms=50.0` 抖动忽略阈值 | 新增 `Server_BattleTestPhase`（Reliable Server RPC）与 `MovementRevertExcessThresholdCms` 配置项；校验公式语义不变，阈值调整；`MovementSpeedToleranceRatio` 1.05→1.5、`MovementToleranceCms` 2.0→10.0 | C++ 编译与仓库文本检查待执行；正常移动不再误杀、瞬移仍被拉回待验证 |
| 2026-11-29 | Battle 旧启动入口使用角色蓝图，修正第一人称组件类型并补齐网格和动画配置 | 移动与输入对外契约不变；第一人称摄像机能在独立游戏进程解析 `head` 挂接点 | UE 5.8.3 Editor 编译通过，独立进程确认角色蓝图、网格、动画类与摄像机挂接；双端 PIE 和渲染画面待验证 |

### 2026-12-02 对局菜单接入

F09-04 打开菜单时，拥有者的 Controller 本地阻止移动、观察、跳跃和冲刺输入，并沿用冲刺停止路径。关闭时恢复游戏输入模式，原有阶段与角色状态门控继续生效。对外契约不变，双客户端已验收（用户确认）。见[对局菜单与客户端退出](BattleMenu.md)。

### F06-03 死亡与恢复

本地角色确认死亡时，释放跳跃、停止当前移动、清空移动输入并取消冲刺预测。Controller 的移动和观察门控直接检查当前接管的 Pawn，死亡期间禁用移动、跳跃、冲刺及鼠标或手柄观察，并清除积累的转向输入。菜单仍可操作，复活后按当前阶段和菜单状态恢复控制。[玩法设计](../Design/01-gameplay.md#5-死亡与重生)

Pawn 的输入启用标志由各端独立维护。拥有者在阶段切换与接管时按现有移动许可矩阵更新，Waiting 与 InProgress 允许移动。同 Pawn 调试复活只解除死亡门控。2026-12-09 变更未改变冲刺 RPC 或复制范围。[死亡触发与验证](HealthAndRespawn.md#f06-03-拥有者死亡处理)
