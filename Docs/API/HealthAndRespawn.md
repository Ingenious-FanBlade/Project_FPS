# 生命与重生接口（F06）

## 1. 模块职责与当前状态

- 正式 Battle 路径已接入权威血量。服务器初始化并扣减生命，拥有当前角色的本地 `ABattlePlayerController` 读取权威血量并刷新 Battle HUD。服务器伤害入口和存活状态见[生命与伤害](HealthAndDamage.md)。
- 后续任务包括伤害规则、受伤事件、正式死亡、重生与保护。
- 相关源码为 `Source/Project_FPS/Battle/BattleCharacter.h/.cpp`、`BattlePlayerController.h/.cpp` 与 `Source/Project_FPS/Variant_Shooter/UI/BattleHUDWidget.h/.cpp`。
- 设计依据见[玩法设计第 5 节](../Design/01-gameplay.md#5-死亡与重生)、[客户端设计第 4 节](../Design/02-client.md#4-状态接收与界面)、[服务端设计第 2 节](../Design/03-server.md#2-状态归属)。

## 2. F06-01 客户端接口

| 接口 | 调用方及行为 |
| --- | --- |
| `ABattleCharacter::GetCurrentHealth() const` | C++／蓝图只读 `float`。初始 `-1` 表示本端尚无快照。服务器在角色开始时设为最大生命值，之后将有效值限制在 `0..MaxHealth`。`0` 是有效零血。 |
| `ABattleCharacter::GetMaxHealth() const` | C++ 只读 `float`。返回角色类默认配置，默认 100，沿用现有非复制字段。 |
| `ABattleCharacter::OnCurrentHealthChanged` | C++ 本地多播委托，无参数。服务器初始化或实际改变血量后广播，客户端在收到 `OnRep_CurrentHealth` 时广播。订阅方收到通知后读取角色当前数据。 |
| `ABattlePlayerController::UpdateBattleHUDHealth(CurrentHealth, MaxHealth)` | 本地 C++／蓝图显示入口，无返回。以 `(0, 0)` 清除血量。详见[战斗 HUD](BattleHUD.md)。 |

`CurrentHealth` 沿用服务器到相关客户端的属性复制。HUD 仅消费本地控制器当前拥有的角色数据。Listen Server 本地主机直接消费服务器侧通知。该接线沿用既有复制范围和 RPC 契约。

## 3. 绑定、读取与清理

1. `BeginPlay`、`OnPossess`、`OnRep_Pawn` 和客户端确认接管时，按当前 Pawn 刷新绑定。本地控制器以弱引用保存角色，绑定一次生命变化委托，随后主动读取快照。
2. HUD 创建时再读取已绑定角色，覆盖血量先于界面到达的情况。血量回调只读取仍由当前控制器接管的已绑定角色。
3. Pawn 切换、解绑、销毁或控制器结束时，移除旧角色委托并清除已显示血量。生命读取独立于武器组件是否可用。

| 状态 | HUD |
| --- | --- |
| 未接管有效战斗角色、尚无快照、生命参数非有限或最大值小于等于 0 | `-- / --`，血条归零 |
| 有效快照，包括当前值为 0 | `当前生命值 / 最大生命值`，血条按比例显示 |

开发预览开启时，正式生命更新进入既有 Lua 正式状态缓存，关闭预览后恢复最新正式状态。

## 4. 后续模块边界

- F06-02：服务端处理友军、保护和已死亡目标等伤害规则。
- F06-03：服务端提交正式死亡事件，客户端显示死亡并协调 F04／F05 停止本地动作。F06-01 仅显示权威零血。
- F06-04：服务端调度重生、Pawn 与 LifeId，客户端复用绑定流程接入新角色。
- F06-05：服务端决定保护的生效与取消，客户端接收并显示结果。

## 5. 人工验收

UE 5.8.4 Editor 构建、仓库检查及 4 项 CI 单测通过。当前射击调用对象问题见[生命与伤害](HealthAndDamage.md#4-对接说明)，修正后可用第 3 步验收命中目标血量。

1. 用已编译的新版本打开 `Lvl_FirstPerson`。在「世界设置」确认 GameMode Override 使用 `BP_BattleGameMode`、默认 Pawn 为 `BP_BattleCharacter`。在播放下拉菜单选择「新编辑器窗口（PIE）」，玩家数设为 2，网络模式选 `Play As Client`。
2. 两个客户端都进场后观察左下角。默认角色应各自显示 `100 / 100`。等待开局倒计时结束，顶部提示消失后进入 `InProgress`。若调试时仍停留在等待阶段，可在其中一个窗口通过开发控制台执行 `BattleTestPhase 3`。
3. 两人相对站立，A 瞄准 B 点射。B 的 HUD 应按服务器实际扣血下降，A 维持原值。继续命中直到 B 显示 `0 / 100`，血条为空。将网络模式切为 `Play As Listen Server` 再测一轮，让远端玩家射中主机角色，确认主机 HUD 也会变化。
4. 验证 Pawn 切换时，可在 PIE 服务器端通过现有蓝图 `Un Possess`／`Possess` 节点，在两次操作之间保留可观察的间隔。原控制器解绑后应显示 `-- / --`，接管另一有效的 Battle Pawn 后应显示该 Pawn 的血量。若要确认委托没有重复注册，在 `HandleCurrentHealthChanged` 下断点，重复切换后让服务器造成一次实际扣血，检查该角色的单次血量通知只触发一次回调。此项使用临时 PIE 驱动即可。
5. 双客户端 PIE、Listen Server 画面与 Pawn 切换待实测。独立 Dedicated Server 联调待验证。

## 7. 变更记录

| 日期 | 变更 | 接口影响 | 验证状态 |
| --- | --- | --- | --- |
| 2026-11-25 | 建立 F06-01 客户端生命状态契约草案，并增加 HUD 无权威快照状态 | 既有 `UpdateBattleHUDHealth` 签名不变；约定 `(0, 0)` 表示清除旧生命 | UE 5.8.4 `Project_FPSEditor Win64 Development` 编译及 4 项 CI 单测通过；仓库检查仅因缺少 `luac5.4` 未通过；服务器接口、Controller 绑定和双客户端运行验证待完成 |
| 2026-12-03 | 正式 HUD 接入角色权威血量 | 新增只读最大血量和本地血量委托，沿用现有复制字段和 HUD 更新签名 | UE 5.8.4 Editor 构建、仓库检查及 4 项 CI 单测通过。双客户端、Listen Server 与 Pawn 切换待人工验收 |
