# 生命与伤害系统（F06-01）

## 1. 模块职责与状态
- **实现状态**：F06-01 已实现权威生命、存活状态、统一伤害入口及本地战斗 HUD 血量接线。
- **未实现**：Lua 规则过滤（F06-02）、正式死亡事件（F06-03）、重生（F06-04）、保护（F06-05）。
- **验证状态**：UE 5.8.4 `Lvl_FirstPerson` 双客户端 PIE 已通过权威射线、伤害与状态复制验证。独立 Dedicated Server 联调待验证。

## 2. 接口定义
### `ApplyDamageEntry`
- **函数签名**：`void ApplyDamageEntry(const FBattleShotResult& ShotResult)`
- **执行端**：仅服务器。
- **职责**：从命中角色的生命扣减 `FinalDamage`，将结果限制在 `[0, MaxHealth]`。首次归零时将 `bIsAlive` 设为 `false`，调用 `HandleDeath` 记录一次死亡。
- **前置条件**：调用方在服务器确认 `Result.Victim` 有效后，将结果提交给该角色。入口在非权威端或角色已死亡时直接返回。

## 3. 复制属性
- `CurrentHealth` (float)：当前生命值，通过 RepNotify 同步相关客户端。初始 `-1` 表示尚无快照，`0` 是有效零血。最大生命值沿用角色类默认配置，默认 100。
- `bIsAlive` (bool)：存活状态。

## 4. 对接说明
- 已在 F05 的 `Server_Fire_Implementation` 中，用 `bIsAlive` 替换了原存活校验占位符。
- `PerformAuthoritativeShot` 调用 `Result.Victim->ApplyDamageEntry(Result)`。命中场景或射线落空时，在调用前返回。射线和胶囊配置见[武器系统](WeaponSystem.md#8-f05-04-射线命中与反馈)。

- 本地控制器订阅角色的 C++ 委托 `OnCurrentHealthChanged`。服务器初始化及实际扣血时广播，客户端由 `OnRep_CurrentHealth` 广播。HUD 只读取当前接管角色，见[生命与重生](HealthAndRespawn.md)。

## 5. 未实现与待验证
- 友军过滤与保护规则待 F06-02。
- `HandleDeath` 具体实现待 F06-03。
- `VictimLifeId` 填充待 F06-04。
- 独立 Dedicated Server 环境下的伤害同步待验证。

## 6. 变更记录

- 2026-12-03 将权威射线伤害提交给命中角色，并在服务器初始化 Battle 胶囊的射线响应。伤害入口签名、服务器校验链和属性复制范围沿用原约定。UE 5.8.4 Editor 构建、仓库检查与双客户端 PIE 通过。由 `C_0` 客户端触发开火，打墙和打空时双方均为 100。随后四次有效命中与 `[F06]` 扣血日志均指向 `C_1`，其服务端与拥有者客户端血量依次为 75、50、25、0，`C_0` 始终为 100。再次命中已死亡目标时，扣血记录仍为四条，死亡记录仍为一条。
- 2026-12-03 合并 `ABattleCharacter` 重复的属性复制注册函数以修复 C2084，保留生命值、存活和冲刺状态的复制注册，对外契约不变。UE 5.8.4 Editor 构建通过，双客户端验证待执行。
- 2026-12-03 接入角色血量通知与本地 HUD，新增最大血量只读入口和未初始化值。伤害入口签名及属性复制范围保持原有约定，UE 5.8.4 Editor 构建与仓库检查通过，HUD 双客户端运行待验证。
