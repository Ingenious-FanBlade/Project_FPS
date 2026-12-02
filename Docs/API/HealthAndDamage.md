# 生命与伤害系统（F06-01）

## 1. 模块职责与状态
- **实现状态**：F06-01 已实现权威生命、存活状态与统一伤害入口。
- **未实现**：Lua 规则过滤（F06-02）、正式死亡事件（F06-03）、重生（F06-04）、保护（F06-05）。
- **验证状态**：已通过双端 PIE Listen Server 验证基础扣血逻辑，未进行独立 Dedicated Server 联调验证。

## 2. 接口定义
### `ApplyDamageEntry`
- **函数签名**：`void ApplyDamageEntry(const FBattleShotResult& ShotResult)`
- **执行端**：仅服务器。
- **职责**：接收 F05 射线命中数据，执行存活校验与基础扣血；血量归零时触发死亡占位处理。
- **前置条件**：仅处理存活角色。

## 3. 复制属性
- `CurrentHealth` (float)：当前生命值，通过 RepNotify 同步客户端。
- `bIsAlive` (bool)：存活状态。

## 4. 对接说明
- 已在 F05 的 `Server_Fire_Implementation` 中，用 `bIsAlive` 替换了原存活校验占位符。
- 已在 F05 的 `PerformAuthoritativeShot` 末尾调用 `ApplyDamageEntry(Result)`，完成伤害提交。

## 5. 未实现与待验证
- 友军过滤与保护规则待 F06-02。
- `HandleDeath` 具体实现待 F06-03。
- `VictimLifeId` 填充待 F06-04。
- 独立 Dedicated Server 环境下的伤害同步待验证。