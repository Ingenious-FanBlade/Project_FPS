# 生命与伤害系统（F06-01）

## 1. 模块职责与状态
- **实现状态**：F06-01 已实现权威生命、存活状态、统一伤害入口及本地战斗 HUD 血量接线。
- **未实现**：Lua 规则过滤（F06-02）、正式死亡事件（F06-03）、重生（F06-04）、保护（F06-05）。
- **验证状态**：已通过双端 PIE Listen Server 验证基础扣血逻辑，未进行独立 Dedicated Server 联调验证。

## 2. 接口定义
### `ApplyDamageEntry`
- **函数签名**：`void ApplyDamageEntry(const FBattleShotResult& ShotResult)`
- **执行端**：仅服务器。
- **职责**：读取 F05 射线命中数据的伤害值，校验并扣减调用对象的生命；血量归零时触发死亡占位处理。
- **前置条件**：仅处理存活角色。

## 3. 复制属性
- `CurrentHealth` (float)：当前生命值，通过 RepNotify 同步相关客户端。初始 `-1` 表示尚无快照，`0` 是有效零血。最大生命值沿用角色类默认配置，默认 100。
- `bIsAlive` (bool)：存活状态。

## 4. 对接说明
- 已在 F05 的 `Server_Fire_Implementation` 中，用 `bIsAlive` 替换了原存活校验占位符。
- `PerformAuthoritativeShot` 已接入伤害入口，但当前由射击者实例调用 `ApplyDamageEntry(Result)`，导致射击者掉血。命中目标扣血待修正。

- 本地控制器订阅角色的 C++ 委托 `OnCurrentHealthChanged`。服务器初始化及实际扣血时广播，客户端由 `OnRep_CurrentHealth` 广播。HUD 只读取当前接管角色，见[生命与重生](HealthAndRespawn.md)。

## 5. 未实现与待验证
- 友军过滤与保护规则待 F06-02。
- `HandleDeath` 具体实现待 F06-03。
- `VictimLifeId` 填充待 F06-04。
- 独立 Dedicated Server 环境下的伤害同步待验证。

## 6. 变更记录

- 2026-12-03 合并 `ABattleCharacter` 重复的属性复制注册函数以修复 C2084，保留生命值、存活和冲刺状态的复制注册，对外契约不变。UE 5.8.4 Editor 构建通过，双客户端验证待执行。
- 2026-12-03 接入角色血量通知与本地 HUD，新增最大血量只读入口和未初始化值。伤害入口签名及属性复制范围保持原有约定，UE 5.8.4 Editor 构建与仓库检查通过，HUD 双客户端运行待验证。
