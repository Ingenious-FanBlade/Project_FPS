# 生命与伤害系统（F06-01）

## 1. 模块职责与状态
- **实现状态**：
  - F06-01 已实现权威生命、存活状态与统一伤害入口。
  - F06-02 已实现伤害规则决策（敌我过滤与重生保护判定），采用 C++ 兜底及 `BlueprintNativeEvent` 暴露给 Lua 的钩子设计。
- **未实现**：正式死亡事件（F06-03）、重生（F06-04）、主动攻击取消保护（F06-05）。
- **验证状态**：已通过双端 PIE Listen Server 验证基础扣血逻辑；未进行独立 Dedicated Server 联调及规则拦截（F06-02）验证。

## 2. 接口定义
### `ApplyDamageEntry`
- **函数签名**：`void ApplyDamageEntry(const FBattleShotResult& ShotResult)`
- **执行端**：仅服务器。
- **职责**：接收 F05 射线命中数据，执行存活校验与基础扣血；血量归零时触发死亡占位处理。
- **前置条件**：仅处理存活角色。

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
- `CurrentHealth` (float)：当前生命值，通过 RepNotify 同步客户端。
- `bIsAlive` (bool)：存活状态。

## 4. 对接说明
- 已在 F05 的 `Server_Fire_Implementation` 中，用 `bIsAlive` 替换了原存活校验占位符。
- 已在 F05 的 `PerformAuthoritativeShot` 末尾调用 `ApplyDamageEntry(Result)`，完成伤害提交。

## 5. 未实现与待验证
- Lua 侧 `DecideDamage` 覆写未实现；需先完成 Dedicated Server 上的 UnLua 运行验证（见 WeaponSystem.md 第 10 节）。
- `SpawnProtectionEndTime` 的客户端复制与 HUD 提示属 F06-05。
- 主动攻击取消保护属 F06-05，`EndSpawnProtection` 接口已提供。
- `HandleDeath` 具体实现待 F06-03。
- `VictimLifeId` 填充待 F06-04。
- 独立 Dedicated Server 环境下的伤害同步与规则拦截待验证。

## 6. 变更记录

| 日期 | 变更 | 接口影响 | 验证状态 |
| --- | --- | --- | --- |
| 2026-12-07 | F06-02 伤害规则：`ApplyDamageEntry` 接入 `DecideDamage` 决策钩子（`BlueprintNativeEvent`，C++ 默认实现敌我过滤与重生保护，Lua 可覆写）；新增 `BeginSpawnProtection`／`EndSpawnProtection`／`IsSpawnProtected` 与 `SpawnProtectionDuration`（1.5 秒） | 新增 `FDamageDecision` 结构、`DecideDamage` 决策钩子、三个保护接口；`ApplyDamageEntry` 行为变更（拦截友军与保护期伤害）；不改变 F05 RPC 签名 | C++ 编译待执行；双端 PIE 验证友军过滤与保护期待验证 |