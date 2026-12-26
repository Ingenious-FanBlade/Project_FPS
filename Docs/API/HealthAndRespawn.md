# 生命与重生接口（F06）

## 1. 模块职责与当前状态

- 正式 Battle 路径已接入权威血量。服务器初始化并扣减生命，拥有当前角色的本地 `ABattlePlayerController` 读取权威血量并刷新 Battle HUD。服务器伤害入口和存活状态见[生命与伤害](HealthAndDamage.md)。
- F06-04 客户端读取服务器重生截止时间，并在接管新 Pawn 后重新绑定 HUD。F06-03 已接入服务器正式死亡事件（`FBattleDeathEvent` + `OnBattleCharacterDied`，按生命期只广播一次）与死亡时停止角色能力；F06-04 服务端正式重生调度已接入（3 秒、销毁旧 Pawn、`RestartPlayer` 生成新 Pawn、分配并校验 `LifeId`）；F06-05 已接入重生保护计时、主动开火取消保护、阵亡清除保护、Controller 保护快照与 HUD 提示链路，以及停止待执行重生的公开接口 `StopPendingRespawns`。
- 相关源码为 `Source/Project_FPS/Battle/BattleCharacter.h/.cpp`、`BattlePlayerController.h/.cpp`、`BattleGameMode.h/.cpp` 与 `Source/Project_FPS/Variant_Shooter/UI/BattleHUDWidget.h/.cpp`。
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
3. Pawn 切换、解绑、销毁或控制器结束时，移除旧角色委托，清除已显示血量、比较基线和战斗反馈。生命读取独立于武器组件是否可用。

2026-12-11 F09-03 复用 `OnCurrentHealthChanged` 及当前 Pawn 的血量快照。通知导致有效血量下降时，本地 HUD 触发红屏；主动读取和首次有效快照只建立比较基线，回升只刷新血量。F06 对外契约不变。限制和验证见[战斗 HUD](BattleHUD.md#11-f09-03-正式-battle-反馈)。

| 状态 | HUD |
| --- | --- |
| 未接管有效战斗角色、尚无快照、生命参数非有限或最大值小于等于 0 | `-- / --`，血条归零 |
| 有效快照，包括当前值为 0 | `当前生命值 / 最大生命值`，血条按比例显示 |

开发预览开启时，正式生命更新进入既有 Lua 正式状态缓存，关闭预览后恢复最新正式状态。

## 4. 后续模块边界

- F06-02：服务端处理友军、保护和已死亡目标等伤害规则。
- F06-03：服务端提交正式死亡事件（`FBattleDeathEvent` 经 `OnBattleCharacterDied` 广播，按生命期一次），客户端显示死亡并协调 F04／F05 停止本地动作。已接入。
- F06-04：客户端消费截止时间和新 Pawn。服务端已接入重生调度、默认 `PlayerStart` 出生、接管、`LifeId` 分配与装备初始化（`RestartPlayer`）。`LifeIndex` 校验已接入 `Server_Fire`/`Server_Reload`。
- F06-05：服务端决定保护的生效与取消，客户端接收并显示结果。已接入（保护快照 `FBattleProtectionSnapshot`、开火/阵亡取消、`StopPendingRespawns`、HUD 提示链路）。

## 5. 人工验收

用第 3 步验收命中目标的血量显示。服务器伤害入口、角色碰撞配置及运行验证见[生命与伤害](HealthAndDamage.md#4-对接说明)。

1. 用已编译的新版本打开 `Lvl_FirstPerson`。在「世界设置」确认 GameMode Override 使用 `BP_BattleGameMode`、默认 Pawn 为 `BP_BattleCharacter`。在播放下拉菜单选择「新编辑器窗口（PIE）」，玩家数设为 2，网络模式选 `Play As Client`。
2. 两个客户端都进场后观察左下角。默认角色应各自显示 `100 / 100`。等待开局倒计时结束，顶部提示消失后进入 `InProgress`。若调试时仍停留在等待阶段，可在其中一个窗口通过开发控制台执行 `BattleTestPhase 3`。
3. 两人相对站立，A 瞄准 B 点射。B 的 HUD 应按服务器实际扣血下降，A 维持原值。继续命中直到 B 显示 `0 / 100`，血条为空。将网络模式切为 `Play As Listen Server` 再测一轮，让远端玩家射中主机角色，确认主机 HUD 也会变化。
4. 验证 Pawn 切换时，可在 PIE 服务器端通过现有蓝图 `Un Possess`／`Possess` 节点，在两次操作之间保留可观察的间隔。原控制器解绑后应显示 `-- / --`，接管另一有效的 Battle Pawn 后应显示该 Pawn 的血量。若要确认委托没有重复注册，在 `HandleCurrentHealthChanged` 下断点，重复切换后让服务器造成一次实际扣血，检查该角色的单次血量通知只触发一次回调。此项使用临时 PIE 驱动即可。
5. 双客户端 PIE 已验证权威血量与存活属性复制。HUD 画面、Listen Server 画面、Pawn 切换和独立 Dedicated Server 联调待验证。

## 7. 变更记录

| 日期 | 变更 | 接口影响 | 验证状态 |
| --- | --- | --- | --- |
| 2026-12-26 | F06-05 保护与取消：`BeginSpawnProtection`/`EndSpawnProtection` 同步 Controller 保护快照；`Server_Fire` 通过校验后 `EndSpawnProtection("Attack")`；`HandleDeath` 调 `EndSpawnProtection("Death")`；Controller 新增 `FBattleProtectionSnapshot`、`SetProtectionSnapshot`、`ClearProtectionSnapshot`、`RefreshProtectionHUD`；GameMode 公开 `StopPendingRespawns`；HUD 保护提示链路接入 | `EndSpawnProtection` 改为 `public`/`BlueprintCallable`；新增保护快照复制（`COND_OwnerOnly`）与停止待执行重生接口；不改既有 RPC 签名 | Editor 编译通过；单进程 PIE 日志验证 `spawn protection begins (1.50s)`、`ended: Attack`、`ended: Death`、3 秒重生、`All respawn schedules cancelled (PhaseExit)`；HUD 文字直观显示与双客户端免伤待验证 |
| 2026-12-20 | F06-04 服务端重生调度与 LifeId 校验：3 秒后销毁旧 Pawn、`RestartPlayer` 生成并接管新 Pawn、分配 `LifeId`；阶段退出/登出/强制推进取消调度并清快照；`Server_Fire`/`Server_Reload` 校验 `ClientLifeId`，`PerformAuthoritativeShot` 填 `VictimLifeId`，`ApplyDamageEntry` 拒绝旧生命期伤害；Lua 开火/换弹传当前 `LifeIndex` | 新增 `LifeId`/`GetLifeId`/`SetLifeId`、`NotifyCharacterDied`、`StaleLife`；`Server_Fire`/`Server_Reload` 增加生命期校验；`VictimLifeId` 开始填充；新增 `LifeId` 复制；不改变既有 RPC 签名 | Editor 编译通过；单进程 PIE 验证死亡→3 秒倒计时→自动重生、二次重生递增、阶段取消；双客户端/Dedicated Server 待验证 |
| 2026-12-19 | F06-03 死亡事件：`HandleDeath` 幂等广播 `OnBattleCharacterDied`（`FBattleDeathEvent`）、停能力、记录来源；`ApplyDamageEntry` 记录 `LastKiller`/`LastDamageSource`；`DebugReviveSelf` 重置守卫；`FBattleShotResult` 追加 `DamageSource` | 新增 `FBattleDeathEvent`、`FOnBattleCharacterDied`、`OnBattleCharacterDied`、`GetLastKiller`、`GetLastDamageSource`；行为变更；`FBattleShotResult` 追加字段 | Editor 编译通过；单进程 PIE 验证死亡、重复不重复触发、复活恢复；双客户端/日志条数待验证 |
| 2026-11-25 | 建立 F06-01 客户端生命状态契约草案，并增加 HUD 无权威快照状态 | 既有 `UpdateBattleHUDHealth` 签名不变；约定 `(0, 0)` 表示清除旧生命 | UE 5.8.4 `Project_FPSEditor Win64 Development` 编译及 4 项 CI 单测通过；仓库检查仅因缺少 `luac5.4` 未通过；服务器接口、Controller 绑定和双客户端运行验证待完成 |
| 2026-12-03 | 正式 HUD 接入角色权威血量 | 新增只读最大血量和本地血量委托，沿用现有复制字段和 HUD 更新签名 | UE 5.8.4 Editor 构建、仓库检查及 4 项 CI 单测通过。双客户端、Listen Server 与 Pawn 切换待人工验收 |

## F06-03 拥有者死亡处理

- `IsBattleDead() -> bool` 供 C++、蓝图和 Lua 读取。收到 `bIsAlive=false` 或有效的 `CurrentHealth=0` 即判定死亡。初始 `-1` 表示尚无血量快照。两个属性沿用既有复制范围，无新增 RPC。
- 两个属性各自的 RepNotify 都重新评估本地死亡状态。Listen Server 本地角色由权威写入路径同步，拥有者接管时重新读取已有快照。清理按当前 Pawn 的本地状态边沿执行一次。恢复需同时满足存活位为真且血量已离开零。原有 `OnCurrentHealthChanged` 的广播语义不变。
- 进入死亡时清除连发计时器、停止第一人称开火和换弹动画、丢弃待消费的移动输入并结束跳跃和冲刺预测。C++ 本地无参委托 `OnLocalDeathStateChanged` 在状态边沿广播，Controller 据此刷新当前 Pawn 的死亡提示与换弹 HUD，并清除上一帧积累的视角输入。解绑旧 Pawn 时移除订阅，销毁 Pawn 输入组件时清除 Lua 连发计时器。
- 接收死亡快照的客户端用同一状态驱动第三人称表现。使用兼容骨骼和动画蓝图的 Battle 身体网格播放现有 `MM_Death_Front_01` 一次并保持末帧。同一 Pawn 调试复活时恢复原动画蓝图。倒地动画只改变身体表现，角色碰撞和比赛规则由既有实现处理。动画通过软路径载入，其资源目录登记在 `Config/DefaultGame.ini` 的 Cook 列表中。
- 服务器权威 `HandleDeath`：置 `bDeathEventBroadcasted` 幂等守卫 → `EndSpawnProtection("Death")`（F06-05 清除保护）→ 采集位置并发送[死亡呻吟](BattleAudio.md#死亡) → 记日志（含 Killer/Source）→ `DisableCharacterOnDeath`（服务器 `DisableMovement`、本地 `DisableInput`、取消冲刺与预测）→ `InterruptReload("Death")` → 构造并广播 `FBattleDeathEvent`（`Victim`/`Killer`/`DamageSource`/`RoundId`，`RoundId` 取自 `ABattleGameState::GetRoundIdentity().RoundId`）→ `RefreshLocalDeathState` → `NotifyCharacterDied`（F06-04 重生调度）。`HandleDeath` 仅服务器调用。
- 致死来源在 `ApplyDamageEntry` 通过 `DecideDamage` 后记录（`LastKiller`、`LastDamageSource`），被拦截的伤害不记录；字段不复制，仅服务器侧有效，客户端通过死亡事件载荷消费。
- `DebugReviveSelf` 原地复活时重置 `bDeathEventBroadcasted`、`LastKiller`、`LastDamageSource`，保证同一角色二次死亡可再次广播。`BeginPlay` 服务器段显式重置上述字段作为兜底。
- `BattleTestRevive` 恢复同一 Pawn 的存活与生命快照。重新按键时继续检查比赛阶段、菜单和武器。服务端正式死亡事件与生命期去重已由 F06-03 接入；计分（F08）待对应任务接入。

实现见 [BattleCharacter.cpp](../../Source/Project_FPS/Battle/BattleCharacter.cpp) 和 [BP_BattleCharacter.lua](../../Content/Script/Client/Characters/BP_BattleCharacter.lua)。关联契约见 [角色移动](CharacterMovement.md)、[武器系统](WeaponSystem.md) 和 [战斗 HUD](BattleHUD.md)。

2026-12-09 接入客户端死亡清理与输入防护。RPC 签名和权威弹药规则不变。仓库检查、Lua 5.4 语法检查和 Lua 行为模拟通过。UE 5.8.4 `Project_FPSEditor Win64 Development` 在隔离副本编译通过。

双客户端 PIE 脚本在 `Lvl_FirstPerson`／`BP_BattleGameMode` 正式开局后验证了死亡拦截 Lua 开火和换弹、换弹 Montage 与 HUD 状态结束、等待超过原换弹时长后弹药未转移、调试复活恢复开火和换弹，以及另一客户端继续开火。复测结束时未再触发 HUD 重建断言。UE 通用 PIE 测试将既有死亡日志的 `Error` 级别记录为失败，以上各项以场景断言为准。物理按键与连发中死亡、HUD 画面、移动和视角、新 Pawn 接管及真实致死一击仍待人工验收。

2026-12-09 补充拥有者死亡提示、移动和视角门控以及第三人称倒地表现。现有复制字段、事件和 RPC 签名不变。UE 5.8.4 单文件编译、隔离副本 Editor 完整编译及仓库检查通过。双客户端 PIE 脚本确认死亡 HUD 可见、移动／观察／战斗入口禁用、对端第三人称网格切换倒地动画且对端控制正常；调试复活后 HUD、输入和对端动画蓝图都恢复。键鼠手感和最终画面待在可交互窗口验收。

## F06-04 重生快照与新 Pawn 接管

| 接口或字段 | 契约 |
| --- | --- |
| `ABattlePlayerController::SetRespawnSnapshot(int32 RoundId, ABattleCharacter* DeadPawn, double RespawnEndServerTime) -> bool` | 服务器 C++／蓝图在确认当前接管的 Pawn 死亡、当前阶段允许重生后调用。要求正数且等于当前的回合号、匹配的死亡 Pawn、有限且晚于当前服务器时钟的截止时间。成功覆盖快照并返回 `true`，拒绝返回 `false` 并保留现状。 |
| `ABattlePlayerController::ClearRespawnSnapshot(int32 RoundId, ABattleCharacter* DeadPawn)` | 服务器 C++／蓝图在取消、阶段关闭、切局前或完成调度时清除。只清除同时匹配回合与 Pawn 的快照，重复清除无副作用。可在接管新 Pawn 后调用，建议在销毁旧 Pawn 前用原调度对象调用。 |
| `FBattleRespawnSnapshot::RoundId` | `int32`，对应当前 `ABattleGameState` 公共回合号，空快照为 0。 |
| `FBattleRespawnSnapshot::DeadPawn` | `ABattleCharacter` 的复制对象引用，空快照为 null。当前用回合号与 Pawn 对象区分生命期。 |
| `FBattleRespawnSnapshot::RespawnEndServerTime` | `double`，与 `GetServerWorldTimeSeconds()` 同时基的绝对服务器秒数，空快照为 0。 |

快照作为 Controller 属性以 `COND_OwnerOnly` 从服务器复制给拥有者，无新增 RPC。Listen Server 本地玩家直接刷新。服务端正式调度由 `ABattleGameMode` 持有计时器，到期重新校验回合、阶段和死亡生命期，选出生点、生成并接管新 Pawn、分配 `LifeId`、初始化装备。

客户端在快照、死亡状态、Pawn 绑定、阶段、回合或 GameState 更新后重新读当前状态。只有当前绑定的 Pawn 确认阵亡且与快照匹配，并处于 `InProgress` 时才显示正数剩余时间。显示约每 0.1 秒按服务器时钟刷新。截止时间缺失、到期、被清除或重生阶段关闭时停止倒计时，当前死亡 Pawn 保留「已阵亡」。

`OnRep_Pawn` 和 `AcknowledgePossession` 进入同一个绑定流程。切换时移除旧生命、死亡、武器及销毁回调，停止本地重生与换弹计时器，清理 HUD 与积累的视角输入，再主动读取新 Pawn 权威生命和弹药。重复通知复用已有绑定。旧快照即使晚于新 Pawn 清除，也只会匹配旧 Pawn。移动、视角、开火与换弹继续使用现有阶段与菜单限制。切图与 Controller 结束时解除本地绑定并停止刷新，服务端无缝切图时清除留存快照。

### 服务端正式重生调度（F06-04）

- 角色死亡后 `ABattleCharacter::HandleDeath`（服务器）调用 `ABattleGameMode::NotifyCharacterDied`，由 GameMode 用 `ABattleGameState::GetServerWorldTimeSeconds() + 3.0` 计算截止时间并调用 `ABattlePlayerController::SetRespawnSnapshot`。
- GameMode 持有每个玩家的重生计时器；到期 `OnRespawnTimer` 校验 `RoundId`、`CanRespawn`、旧 Pawn 仍死亡且仍由该 Controller 接管后：
  1. 销毁旧 Pawn 前调用 `ClearRespawnSnapshot(RoundId, DeadPawn)`；
  2. `UnPossess` 并销毁旧 Pawn；
  3. `RestartPlayer(Controller)` 按默认 `PlayerStart` 生成并接管新 Pawn；
  4. 将新 Pawn 的 `LifeId` 设置为 `(RoundId, 旧 LifeIndex + 1)`。
- 阶段离开 `InProgress`、玩家登出、强制推进回合时取消未完成的重生调度并清快照。
- 重生延迟 `RespawnDelaySeconds` 默认 3 秒（玩法设计第 5 节）。
- 新 Pawn 的 `BeginPlay` 会初始化 `LifeId = (当前 RoundId, 1)`；GameMode 在接管后覆盖为递增的 `LifeIndex`。
- `DebugReviveSelf` / `BattleTestRevive` 仍为原地调试复活，不经过重生调度；其 `LifeIndex` 不变。

### 生命期校验（F06-04）

- `ABattleCharacter::LifeId`（`FBattleLifeId`）为服务器权威、复制字段；`GetLifeId()` 读取，`SetLifeId()` 仅服务器写入。
- `Server_Fire` / `Server_Reload` 校验 `ClientLifeId == LifeId.LifeIndex`，不匹配以 `StaleLife` 拒绝。
- `PerformAuthoritativeShot` 填 `FBattleShotResult::VictimLifeId = HitCharacter->GetLifeId().LifeIndex`。
- `ApplyDamageEntry` 对 `VictimLifeId != 0` 且不等于当前 `LifeIndex` 的伤害拒绝（`0` 兼容旧调用）。
- 客户端开火/换弹（Lua `BP_BattleCharacter.lua` 与 C++ 调试入口）提交当前 `LifeIndex`。
- `EFireRejectReason` 末尾新增 `StaleLife`，不调整既有枚举值。

### 保护快照与取消（F06-05）

- `ABattlePlayerController` 新增 `FBattleProtectionSnapshot`（`RoundId`、`ProtectedPawn`、`LifeIndex`、`EndServerTime`），`COND_OwnerOnly` 复制给拥有者。
- `SetProtectionSnapshot` / `ClearProtectionSnapshot` 仅服务器；`RefreshProtectionHUD` 约 0.1 秒刷新并驱动 `UpdateBattleHUDProtection` → `BattleHUDWidget::ReceiveProtectionState` → Lua `BP_ReceiveProtectionState` → `SetProtectionDisplay`。
- `ABattleCharacter::BeginSpawnProtection` 发布保护快照；`EndSpawnProtection` 清除快照。`Server_Fire` 通过校验后调用 `EndSpawnProtection("Attack")`（主动开火取消）；`HandleDeath` 调用 `EndSpawnProtection("Death")`（阵亡清除）。
- 保护仅当前 Pawn 存活、`InProgress`、`RoundId`/`LifeIndex` 匹配时显示；到期/清除/换 Pawn/阶段退出后隐藏。
- `ABattleGameMode::StopPendingRespawns` 公开停止所有待执行重生并清快照，供 M2 比赛结束事件接入；阶段离开 `InProgress` 仍自动取消作为兜底。

### 验证记录

2026-12-10 接入拥有者重生快照、HUD 倒计时与新 Pawn 清理。UE 5.8 Editor Development 编译、仓库检查和 4 项仓库检查器单测通过。正式服务端调度、`LifeId` 与出生点联调待完成。

在隔离副本的 `Lvl_FirstPerson`／`BP_BattleGameMode` 中运行 2 名玩家、作为客户端运行的无渲染 PIE。场景断言通过。A 先阵亡再收到截止时间，B 继续开火。倒计时归零后 A 保持阵亡。两次接管不同 Pawn 后读取了各自的生命和弹药，重复接管通知与迟到的旧快照未覆盖新角色，换弹中死亡会终止旧进度。阶段关闭、回合变化、服务端清除和切图前回调均覆盖。移动与视角检查了本地输入门控，开火与换弹通过调试入口走服务端请求。物理键鼠、渲染画面、实际无缝切图以及正式服务端调度待联调。UE 通用地图自动化将既有角色阵亡的 Error 日志计为失败，以上结果来自独立的场景断言。

2026-12-20 接入服务端正式重生调度与 LifeId 校验。单进程 PIE 验证：`BattleTestPhase 3` 进入 InProgress，`BattleTestKillSelf` 后 HUD 显示 3 秒倒计时，到期自动生成新 Pawn 并恢复满血/弹药，可移动开火；再次击杀可再次重生（LifeIndex 递增）；3 秒内切到 `Ended` 时调度取消、不重生。Lua 开火/换弹已传当前 `LifeIndex`，未见 `StaleLife` 拒绝。双客户端、Dedicated Server、真实旧生命期请求拒绝与日志条数待验证。

2026-12-26 接入保护快照、主动取消与停止待执行重生。单进程 PIE 日志验证：`spawn protection begins (1.50s)`、`spawn protection ended: Attack`、`spawn protection ended: Death`、3 秒后新 Pawn 重生并重新保护、`All respawn schedules cancelled (PhaseExit)`。Editor 编译通过。HUD 保护文字提示在 1.5 秒内直观显示、双客户端保护期免伤、Dedicated Server 与 `StopPendingRespawns` 由 M2 结束事件调用待验证。
