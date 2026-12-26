# 生命与伤害系统（F06-01）

## 1. 模块职责与状态
- **实现状态**：
  - F06-01 已实现权威生命、存活状态、统一伤害入口及本地战斗 HUD 血量接线。
  - F06-02 已实现伤害规则决策（敌我过滤与重生保护判定），采用 C++ 兜底及 `BlueprintNativeEvent` 暴露给 Lua 的钩子设计。
  - F06-03 已实现正式死亡事件：致死来源记录、按生命期只广播一次的 `OnBattleCharacterDied` 委托、死亡时停止角色能力。
  - F06-04 已实现生命期标识 `LifeId` 分配/校验与旧生命期伤害拒绝。
  - F06-05 已实现重生保护计时、主动攻击（开火）取消保护、阵亡清除保护、Controller 保护快照与 HUD 提示链路，以及停止待执行重生的公开接口 `StopPendingRespawns`。
- **未实现**：独立 Dedicated Server 联调与双客户端联机验收待执行。
- **验证状态**：已通过 UE 5.8.4 `Lvl_FirstPerson` 双客户端 PIE 验证权威射线、伤害与状态复制、基础扣血逻辑；F06-03/F06-04 已完成 Editor 编译（UHT 反射与 C++ 编译通过）及单进程 PIE 基础验证（死亡、重复不重复触发、复活/3 秒自动重生、阶段取消、开火换弹未出现 `StaleLife` 拒绝）；F06-05 已完成 Editor 编译及单进程 PIE 日志验证（`spawn protection begins (1.50s)`、`ended: Attack`、`ended: Death`、3 秒重生、`All respawn schedules cancelled (PhaseExit)`）；HUD 保护文字提示直观显示与双客户端保护期免伤待验证；未进行独立 Dedicated Server 联调及规则拦截（F06-02）验证。

## 2. 接口定义
### `ApplyDamageEntry`
- **函数签名**：`float ApplyDamageEntry(const FBattleShotResult& ShotResult)`
- **执行端**：仅服务器。
- **职责**：从命中角色的生命扣减 `FinalDamage`，将结果限制在 `[0, MaxHealth]`。通过 `DecideDamage` 后记录本次致伤来源（`LastKiller`／`LastDamageSource`，被拦截的伤害不记录）；拒绝 `ShotResult.VictimLifeId != 0` 且不等于当前 `LifeId.LifeIndex` 的旧生命期伤害。首次归零时将 `bIsAlive` 设为 `false`，调用 `HandleDeath` 停止角色能力、中断换弹并广播死亡事件。
- **前置条件**：调用方在服务器确认 `Result.Victim` 有效后，将结果提交给该角色。入口在非权威端或角色已死亡时直接返回。
- **返回值**：本次提交实际扣除的生命值，在死亡委托和血量通知前计算。拒绝、无扣减或非权威调用时返回 `0`。致死伤害返回归零前剩余的生命值。原有调用可忽略返回值。步枪的后置表现通知用此结果和敌我关系选择[枪声](BattleAudio.md#开火)。

### `DecideDamage`
- **函数签名**：`FDamageDecision DecideDamage(const FBattleShotResult& ShotResult)`（`BlueprintNativeEvent`）
- **执行端**：仅服务器。
- **职责**：伤害规则决策。C++ 默认实现执行敌我过滤与重生保护判定；Lua 侧可覆写以接入自定义规则。`ApplyDamageEntry` 只消费返回的 `bAllowDamage`，不重复实现规则。PIE 直连服务器为联调玩家提供红蓝队伍，使两名玩家可按既有规则互相造成伤害。[PIE 分队入口](MatchState.md#7-激活方式)
- **默认规则**：
  - 友军伤害关闭：`Shooter` 与 `Victim` 的 `ABattlePlayerState::GetTeam()` 相同则拒绝（`Shooter` 为空视为环境伤害，不过滤；`Shooter == Victim` 不过滤，保留自身手雷伤害）。
  - 重生保护：`IsSpawnProtected()` 为真则拒绝。

### `IsSpawnProtected` / `BeginSpawnProtection` / `EndSpawnProtection`（F06-02 / F06-05）
- **执行端**：`IsSpawnProtected`、`GetSpawnProtectionEndTime` 两端可调用，只有服务器持有有效的截止时间；`BeginSpawnProtection` 仅服务器；`EndSpawnProtection` 仅服务器，已公开为 `BlueprintCallable`。
- **职责**：重生保护计时。`BeginSpawnProtection` 在角色出生（`BeginPlay` 权威分支）及重生新 Pawn 出生时调用，时长取 `SpawnProtectionDuration`（默认 1.5 秒，玩法设计第 5 节），并把截止时间同步到拥有者 Controller 保护快照。
- **F06-05 取消**：`Server_Fire` 通过校验后调用 `EndSpawnProtection("Attack")`（主动开火立即取消）；`HandleDeath` 调用 `EndSpawnProtection("Death")`（阵亡清除）；阶段退出/换 Pawn 通过 Controller 快照清除。`EndSpawnProtection` 会清 `SpawnProtectionEndTime` 并调用 Controller `ClearProtectionSnapshot`。
- **状态**：`SpawnProtectionEndTime`（`double`，服务器时间戳）本身不复制；拥有者通过 `ABattlePlayerController::FBattleProtectionSnapshot` 获取保护截止时间与 HUD 提示。

### `FBattleProtectionSnapshot` / `SetProtectionSnapshot` / `ClearProtectionSnapshot`（F06-05）
- **`FBattleProtectionSnapshot`**（Controller 私有结构体，`COND_OwnerOnly` 复制）：`RoundId`、`ProtectedPawn`、`LifeIndex`、`EndServerTime`。
- **`SetProtectionSnapshot(int32 RoundId, ABattleCharacter* ProtectedPawn, int32 LifeIndex, double EndServerTime)`**：仅服务器；校验 `ProtectedPawn == GetPawn()`、`RoundId` 与 GameState 一致、`EndServerTime` 晚于当前服务器秒；写入快照并刷新 HUD。
- **`ClearProtectionSnapshot(const FString& Reason)`**：仅服务器；清除快照并刷新 HUD（主动取消、阵亡、阶段退出、切 Pawn）。
- **客户端刷新**：`OnRep_ProtectionSnapshot` 与 `RefreshProtectionHUD` 约 0.1 秒刷新剩余秒数；仅当前 Pawn 存活、`InProgress`、`RoundId`/`LifeIndex` 匹配时显示；到期/清除/换 Pawn 后隐藏。HUD 侧 `UpdateBattleHUDProtection` → `UBattleHUDWidget::ReceiveProtectionState` → Lua `BP_ReceiveProtectionState` → `SetProtectionDisplay`。

### `StopPendingRespawns`（F06-05）
- **签名**：`void ABattleGameMode::StopPendingRespawns(const FString& Reason)`（`BlueprintCallable`，仅服务器）。
- **职责**：停止所有待执行重生调度并清对应 Controller 快照；供 M2 比赛结束事件接入。阶段离开 `InProgress`、玩家登出、强制推进回合时内部仍自动取消作为兜底。

### `FBattleDeathEvent` / `OnBattleCharacterDied`（F06-03）

- **`FBattleDeathEvent`**（`USTRUCT(BlueprintType)`，共享载荷）：
  - `Victim`：`TObjectPtr<AActor>`，死者，只读。
  - `Killer`：`TObjectPtr<AActor>`，凶手，环境死亡／自杀时可为空，只读。
  - `DamageSource`：`FName`，致死来源名称（如 `"Rifle"`），只读。
  - `RoundId`：`int32`，死亡时所在回合，取自 `ABattleGameState::GetRoundIdentity().RoundId`。
- **委托**：`FOnBattleCharacterDied OnBattleCharacterDied`（`UPROPERTY(BlueprintAssignable)`），蓝图与 C++ 均可监听，供 F08 计分／F09 表现消费。
- **广播时机**：仅服务器 `HandleDeath` 内，顺序：置幂等守卫 → `EndSpawnProtection("Death")` → 记日志 → `DisableCharacterOnDeath` → `InterruptReload("Death")` → 构造并广播 `OnBattleCharacterDied` → `RefreshLocalDeathState` → `NotifyCharacterDied`（F06-04 重生调度）。
- **去重语义**：按生命期只广播一次（`bDeathEventBroadcasted` 守卫）；角色原地复活／重建时重置守卫。
- **执行端**：`HandleDeath` 仅服务器调用；委托为多播，订阅方收到时 `RoundId` 已由服务器填充。

### `GetLastKiller` / `GetLastDamageSource`

- **签名**：`ABattleCharacter* GetLastKiller() const`、`FName GetLastDamageSource() const`（均为 `BlueprintPure`）。
- **执行端**：两端可调用。来源字段不复制，仅服务器侧有最新值；客户端消费致死来源请读 `OnBattleCharacterDied` 载荷。
- **职责**：返回最近一次有效致伤来源。空表示无凶手或未被有效伤害。

### `LifeId` / `GetLifeId` / `SetLifeId`（F06-04）

- **字段**：`FBattleLifeId LifeId`（`UPROPERTY(Replicated, BlueprintReadOnly)`，服务器权威，复制给相关端）。`RoundId` 取当前对局，`LifeIndex` 首次出生为 1，每次重生 +1，不复用。
- **签名**：`FBattleLifeId GetLifeId() const`（`BlueprintPure`）；`void SetLifeId(const FBattleLifeId&)`（仅服务器写入，重生接管后调用）。
- **校验**：`Server_Fire`／`Server_Reload` 要求 `ClientLifeId == LifeId.LifeIndex`，不匹配以 `StaleLife` 拒绝；`PerformAuthoritativeShot` 填 `FBattleShotResult::VictimLifeId = HitCharacter->GetLifeId().LifeIndex`；`ApplyDamageEntry` 拒绝旧生命期伤害。

## 3. 复制属性
- `CurrentHealth` (float)：当前生命值，通过 RepNotify 同步相关客户端。初始 `-1` 表示尚无快照，`0` 是有效零血。最大生命值沿用角色类默认配置，默认 100。
- `bIsAlive` (bool)：权威存活状态，复制范围沿用既有设置。客户端由 `OnRep_IsAlive` 与血量通知共同驱动[拥有者死亡处理](HealthAndRespawn.md#f06-03-拥有者死亡处理)。
- `LifeId` (`FBattleLifeId`)：当前生命期标识，`Replicated`，服务器权威写入；首次出生 `LifeIndex=1`，重生后递增。
- 保护快照：不复制 Character 的 `SpawnProtectionEndTime`，改由 `ABattlePlayerController` 的 `FBattleProtectionSnapshot` 以 `COND_OwnerOnly` 复制给拥有者。

## 4. 对接说明
- 已在 F05 的 `Server_Fire_Implementation` 中，用 `bIsAlive` 替换了原存活校验占位符。
- `PerformAuthoritativeShot` 调用 `Result.Victim->ApplyDamageEntry(Result)`。命中场景或射线落空时，在调用前返回。射线和胶囊配置见[武器系统](WeaponSystem.md#8-f05-04-射线命中与反馈)。
- 本地控制器订阅角色的 C++ 委托 `OnCurrentHealthChanged`。服务器初始化及实际扣血时广播，客户端由 `OnRep_CurrentHealth` 广播。HUD 只读取当前接管角色，见[生命与重生](HealthAndRespawn.md)。
- F06-03：`FBattleShotResult` 追加 `FName DamageSource`（只追加字段，不改既有字段；`PerformAuthoritativeShot` 当前填 `"Rifle"`，手雷／近战接入时按武器类型替换）。`HandleDeath` 广播的 `FBattleDeathEvent::Killer` 取自 `FBattleShotResult::Shooter`（`Cast<ABattleCharacter>`），`DamageSource` 取自 `FBattleShotResult::DamageSource`。F08 计分在 M2 接入该委托；F09 表现可监听同委托。
- F06-04：`Server_Fire`/`Server_Reload` 校验 `ClientLifeId` 与角色当前 `LifeId.LifeIndex`，不匹配返回 `StaleLife`；`PerformAuthoritativeShot` 填充 `Result.VictimLifeId`。`EFireRejectReason` 末尾追加 `StaleLife`（不调整既有枚举值）。客户端开火/换弹（Lua `BP_BattleCharacter.lua` 与 C++ 调试入口）提交当前 `LifeIndex`。
- F06-05：`BeginSpawnProtection` 后通过 `ABattlePlayerController::SetProtectionSnapshot` 发布保护截止；`EndSpawnProtection` 后 `ClearProtectionSnapshot`。`Server_Fire` 通过校验后 `EndSpawnProtection("Attack")`；`HandleDeath` 调 `EndSpawnProtection("Death")`。Controller `RefreshProtectionHUD` 驱动 HUD `UpdateBattleHUDProtection`，Lua `BP_ReceiveProtectionState` 调 `SetProtectionDisplay`。`ABattleGameMode::StopPendingRespawns` 供 M2 结束事件停止待执行重生。

## 5. 未实现与待验证
- Lua 侧 `DecideDamage` 覆写未实现；需先完成 Dedicated Server 上的 UnLua 运行验证（见 WeaponSystem.md 第 10 节）。
- 独立 Dedicated Server 环境下的伤害同步与规则拦截待验证。
- 双客户端真实击杀的 `Killer`/`Source=Rifle`、旧生命期请求拒绝与日志条数核对待验证。
- 双客户端保护期免伤（保护期内被射不扣血、开火取消后可扣血）待验证。
- 保护 HUD 文字提示在 1.5 秒内直观显示待人工确认（C++/Lua 链路已接入）。
- 手雷投掷取消保护待手雷接入后调用 `EndSpawnProtection("Grenade")`。

## 6. 变更记录

| 日期 | 变更 | 接口影响 | 验证状态 |
| --- | --- | --- | --- |
| 2026-12-26 | F06-05 保护与取消：`BeginSpawnProtection`/`EndSpawnProtection` 同步 Controller 保护快照；`Server_Fire` 通过校验后 `EndSpawnProtection("Attack")`；`HandleDeath` 调 `EndSpawnProtection("Death")`；新增 `FBattleProtectionSnapshot`、`SetProtectionSnapshot`、`ClearProtectionSnapshot`、`GetSpawnProtectionEndTime`、`StopPendingRespawns`；Controller `RefreshProtectionHUD` 驱动 HUD `UpdateBattleHUDProtection` | `EndSpawnProtection` 改为 `public`/`BlueprintCallable`；新增保护快照复制（`COND_OwnerOnly`）与停止待执行重生接口；不改既有 RPC 签名 | Editor 编译通过；单进程 PIE 日志验证 `spawn protection begins (1.50s)`、`ended: Attack`、`ended: Death`、3 秒重生、`All respawn schedules cancelled (PhaseExit)`；HUD 文字直观显示与双客户端免伤待验证 |
| 2026-12-20 | F06-04 生命期校验：`ApplyDamageEntry` 拒绝旧生命期伤害；`Server_Fire`/`Server_Reload` 校验 `ClientLifeId`；`PerformAuthoritativeShot` 填 `VictimLifeId`；`EFireRejectReason` 追加 `StaleLife` | 新增 `StaleLife`；`Server_Fire`/`Server_Reload` 行为变更（旧生命期拒绝）；`VictimLifeId` 开始填充；不改变既有 RPC 签名 | Editor 编译通过；单进程 PIE 正常开火/换弹通过校验；旧生命期拒绝与双客户端待验证 |
| 2026-12-19 | F06-03 死亡事件：新增 `FBattleDeathEvent` 结构体与 `OnBattleCharacterDied` 委托（按生命期只广播一次）；`ApplyDamageEntry` 在 `DecideDamage` 通过后记录 `LastKiller`／`LastDamageSource`；`HandleDeath` 停止角色能力、中断换弹并广播事件；新增 `GetLastKiller`／`GetLastDamageSource`；`DebugReviveSelf` 重置死亡守卫；`FBattleShotResult` 追加 `DamageSource` | 新增 `FBattleDeathEvent`、`FOnBattleCharacterDied`、`OnBattleCharacterDied`、`GetLastKiller`、`GetLastDamageSource`；`ApplyDamageEntry`/`HandleDeath` 行为变更；`FBattleShotResult` 追加 `DamageSource`（只追加字段） | Editor 编译（UHT + C++）通过；单进程 PIE 验证死亡、重复不重复触发、复活恢复；双客户端真实击杀与日志条数待验证 |
| 2026-12-07 | F06-02 伤害规则：`ApplyDamageEntry` 接入 `DecideDamage` 决策钩子（`BlueprintNativeEvent`，C++ 默认实现敌我过滤与重生保护，Lua 可覆写）；新增 `BeginSpawnProtection`／`EndSpawnProtection`／`IsSpawnProtected` 与 `SpawnProtectionDuration`（1.5 秒） | 新增 `FDamageDecision` 结构、`DecideDamage` 决策钩子、三个保护接口；`ApplyDamageEntry` 行为变更（拦截友军与保护期伤害）；不改变 F05 RPC 签名 | C++ 编译待执行；双端 PIE 验证友军过滤与保护期待验证 |
| 2026-12-03 | 将权威射线伤害提交给命中角色，并在服务器初始化 Battle 胶囊的射线响应。 | 伤害入口签名、服务器校验链和属性复制范围沿用原约定。 | UE 5.8.4 Editor 构建、仓库检查与双客户端 PIE 通过。四次有效命中 `C_1` 血量依次为 75、50、25、0。再次命中已死亡目标时无额外扣血。 |
| 2026-12-03 | 合并 `ABattleCharacter` 重复的属性复制注册函数以修复 C2084 | 保留生命值、存活和冲刺状态的复制注册，对外契约不变。 | UE 5.8.4 Editor 构建通过，双客户端验证待执行。 |
| 2026-12-03 | 接入角色血量通知与本地 HUD，新增最大血量只读入口和未初始化值。 | 伤害入口签名及属性复制范围保持原有约定。 | UE 5.8.4 Editor 构建与仓库检查通过，HUD 双客户端运行待验证。 |

## 7. F09-03 拥有者反馈依赖

2026-12-11 客户端复用现有权威血量通知显示红屏，伤害接口与复制范围不变。验证见[战斗 HUD](BattleHUD.md#11-f09-03-正式-battle-反馈)。

- **逐次受伤通知（待分工确认）**。若需区分调试扣血或逐次呈现伤害，在 `ApplyDamageEntry` 完成规则校验并实际扣血（`PreviousHealth - CurrentHealth > 0`）处，向受击方拥有者发出一次通知，携带实际扣血值与用于去重的伤害序号，关联回合和受击 Pawn／LifeId。致死扣血同样通知。HUD 改为由确认事件触发红屏，血量快照继续负责生命条。
- **保护快照（F06-05）**：已按建议接入 Controller 快照 `FBattleProtectionSnapshot`（含 `RoundId`、`ProtectedPawn`、`LifeIndex`、`EndServerTime`，`COND_OwnerOnly` 复制）；保护启用时发布截止时间，主动开火/阵亡/阶段退出/换 Pawn 时清除；`RefreshProtectionHUD` 约 0.1 秒刷新并按服务器时钟自然到期收起；HUD `UpdateBattleHUDProtection` → `ReceiveProtectionState` → Lua `BP_ReceiveProtectionState` → `SetProtectionDisplay` 已接入。仍待双客户端验证保护期免伤与文字提示直观可见性。