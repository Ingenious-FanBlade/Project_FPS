# 生命与伤害系统（F06-01）

## 1. 模块职责与状态
<<<<<<< HEAD
- **实现状态**：
  - F06-01 已实现权威生命、存活状态与统一伤害入口。
  - F06-02 已实现伤害规则决策（敌我过滤与重生保护判定），采用 C++ 兜底及 `BlueprintNativeEvent` 暴露给 Lua 的钩子设计。
- **未实现**：正式死亡事件（F06-03）、重生（F06-04）、主动攻击取消保护（F06-05）。
- **验证状态**：已通过双端 PIE Listen Server 验证基础扣血逻辑；未进行独立 Dedicated Server 联调及规则拦截（F06-02）验证。
=======
- **实现状态**：F06-01 已实现权威生命、存活状态、统一伤害入口及本地战斗 HUD 血量接线。
- **未实现**：Lua 规则过滤（F06-02）、正式死亡事件（F06-03）、重生（F06-04）、保护（F06-05）。
- **验证状态**：UE 5.8.4 `Lvl_FirstPerson` 双客户端 PIE 已通过权威射线、伤害与状态复制验证。独立 Dedicated Server 联调待验证。
>>>>>>> 12849b340221cdb6a0f77c2bddb20c3f79de1a25

## 2. 接口定义
### `ApplyDamageEntry`
- **函数签名**：`void ApplyDamageEntry(const FBattleShotResult& ShotResult)`
- **执行端**：仅服务器。
- **职责**：从命中角色的生命扣减 `FinalDamage`，将结果限制在 `[0, MaxHealth]`。首次归零时将 `bIsAlive` 设为 `false`，调用 `HandleDeath` 记录一次死亡。
- **前置条件**：调用方在服务器确认 `Result.Victim` 有效后，将结果提交给该角色。入口在非权威端或角色已死亡时直接返回。

### `DecideDamage`
- **函数签名**：`FDamageDecision DecideDamage(const FBattleShotResult& ShotResult)`（`BlueprintNativeEvent`）
- **执行端**：仅服务器。
- **职责**：伤害规则决策。C++ 默认实现执行敌我过滤与重生保护判定；Lua 侧可覆写以接入自定义规则。`ApplyDamageEntry` 只消费返回的 `bAllowDamage`，不重复实现规则。
- **默认规则**：
  - 友军伤害关闭：`Shooter` 与 `Victim` 的 `ABattlePlayerState::GetTeam()` 相同则拒绝（`Shooter` 为空视为环境伤害，不过滤；`Shooter == Victim` 不过滤，保留自身手雷伤害）。
  - 重生保护：`IsSpawnProtected()` 为真则拒绝。

### `IsSpawnProtected` / `BeginSpawnProtection` / `EndSpawnProtection`
- **执行端**：`IsSpawnProtected` 两端可读；`Begin/End` 仅服务器。
- **职责**：重生保护计时。`BeginSpawnProtection` 在角色出生（`BeginPlay` 权威分支）调用，时长取 `SpawnProtectionDuration`（默认 1.5 秒，玩法设计第 5 节）。`EndSpawnProtection` 供 F06-05 主动攻击取消时调用。
- **状态**：`SpawnProtectionEndTime`（`double`，服务器时间戳）本期**不复制**；客户端 HUD 保护提示由 F06-05 决定复制方案。

## 3. 复制属性
- `CurrentHealth` (float)：当前生命值，通过 RepNotify 同步相关客户端。初始 `-1` 表示尚无快照，`0` 是有效零血。最大生命值沿用角色类默认配置，默认 100。
- `bIsAlive` (bool)：存活状态。

## 4. 对接说明
- 已在 F05 的 `Server_Fire_Implementation` 中，用 `bIsAlive` 替换了原存活校验占位符。
- `PerformAuthoritativeShot` 调用 `Result.Victim->ApplyDamageEntry(Result)`。命中场景或射线落空时，在调用前返回。射线和胶囊配置见[武器系统](WeaponSystem.md#8-f05-04-射线命中与反馈)。

- 本地控制器订阅角色的 C++ 委托 `OnCurrentHealthChanged`。服务器初始化及实际扣血时广播，客户端由 `OnRep_CurrentHealth` 广播。HUD 只读取当前接管角色，见[生命与重生](HealthAndRespawn.md)。

## 5. 未实现与待验证
- Lua 侧 `DecideDamage` 覆写未实现；需先完成 Dedicated Server 上的 UnLua 运行验证（见 WeaponSystem.md 第 10 节）。
- `SpawnProtectionEndTime` 的客户端复制与 HUD 提示属 F06-05。
- 主动攻击取消保护属 F06-05，`EndSpawnProtection` 接口已提供。
- `HandleDeath` 具体实现待 F06-03。
- `VictimLifeId` 填充待 F06-04。
<<<<<<< HEAD
- 独立 Dedicated Server 环境下的伤害同步与规则拦截待验证。

## 6. 变更记录

| 日期 | 变更 | 接口影响 | 验证状态 |
| --- | --- | --- | --- |
| 2026-12-07 | F06-02 伤害规则：`ApplyDamageEntry` 接入 `DecideDamage` 决策钩子（`BlueprintNativeEvent`，C++ 默认实现敌我过滤与重生保护，Lua 可覆写）；新增 `BeginSpawnProtection`／`EndSpawnProtection`／`IsSpawnProtected` 与 `SpawnProtectionDuration`（1.5 秒） | 新增 `FDamageDecision` 结构、`DecideDamage` 决策钩子、三个保护接口；`ApplyDamageEntry` 行为变更（拦截友军与保护期伤害）；不改变 F05 RPC 签名 | C++ 编译待执行；双端 PIE 验证友军过滤与保护期待验证 |
=======
- 独立 Dedicated Server 环境下的伤害同步待验证。

## 6. 变更记录

- 2026-12-03 将权威射线伤害提交给命中角色，并在服务器初始化 Battle 胶囊的射线响应。伤害入口签名、服务器校验链和属性复制范围沿用原约定。UE 5.8.4 Editor 构建、仓库检查与双客户端 PIE 通过。由 `C_0` 客户端触发开火，打墙和打空时双方均为 100。随后四次有效命中与 `[F06]` 扣血日志均指向 `C_1`，其服务端与拥有者客户端血量依次为 75、50、25、0，`C_0` 始终为 100。再次命中已死亡目标时，扣血记录仍为四条，死亡记录仍为一条。
- 2026-12-03 合并 `ABattleCharacter` 重复的属性复制注册函数以修复 C2084，保留生命值、存活和冲刺状态的复制注册，对外契约不变。UE 5.8.4 Editor 构建通过，双客户端验证待执行。
- 2026-12-03 接入角色血量通知与本地 HUD，新增最大血量只读入口和未初始化值。伤害入口签名及属性复制范围保持原有约定，UE 5.8.4 Editor 构建与仓库检查通过，HUD 双客户端运行待验证。
>>>>>>> 12849b340221cdb6a0f77c2bddb20c3f79de1a25
