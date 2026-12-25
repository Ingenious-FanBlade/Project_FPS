# 正式 Battle 角色音效

适用角色为 `/Game/Characters/BP_BattleCharacter`，步枪配置为 `/Game/Battle/DA_Rifle`。原角色路径 `/Game/Battle/BP_BattleCharacter` 重定向到该蓝图。C++ 入口见 [BattleCharacter.cpp](../../Source/Project_FPS/Battle/BattleCharacter.cpp)，表现范围见[任务清单](../Tasks/05-m1-m2-checklist.md)中的 F04、F05、F06 与 F09。

| 配置字段 | 编辑器位置 | 默认 Sound Wave |
| --- | --- | --- |
| `FootstepSound` | 角色类默认值 → Battle → Audio | `/Game/Battle/Audio/footstep_normal` |
| `SprintFootstepSound` | 角色类默认值 → Battle → Audio | 未导入（待资产赋值；为空时回退 `FootstepSound` 并略提高音量） |
| `JumpSound` | 角色类默认值 → Battle → Audio | 未导入（待资产赋值；为空时静默） |
| `LandSound` | 角色类默认值 → Battle → Audio | 未导入（待资产赋值；为空时静默） |
| `DeathMoanSound` | 角色类默认值 → Battle → Audio | `/Game/Battle/Audio/dyingmoan_male` |
| `DamagedSound` | 角色类默认值 → Battle → Audio | 未导入（待资产赋值） |
| `HitConfirmSound` | 角色类默认值 → Battle → Audio | 未导入（待资产赋值） |
| `LightShotSound` | DA_Rifle → Battle Weapon → Audio | `/Game/Battle/Audio/shoot_light` |
| `HeavyShotSound` | DA_Rifle → Battle Weapon → Audio | `/Game/Battle/Audio/shoot_heavy` |
| `ReloadStartSound` | DA_Rifle → Battle Weapon → Audio | 未导入（待资产赋值） |
| `ReloadEndSound` | DA_Rifle → Battle Weapon → Audio | 未导入（待资产赋值） |
| `DryFireSound` | DA_Rifle → Battle Weapon → Audio | 未导入（待资产赋值） |

字段接受可空的 `USoundBase` 引用，为空时静默。每条素材只保留一份 Sound Wave，由拥有者和远端共同使用。拥有者本地 2D 播放，远端使用世界位置和 3D 衰减，内半径默认 250 cm，衰减距离 1600 cm。专用服务器只结算和发送事件。

## 换弹（F05-05）

- 复用既有不可靠 `Multicast_ReloadEffect(ReloadRequestId, bStarted, ServerStartTime)`，无新增 RPC。`bStarted == true` 播放 `ReloadStartSound`，`bStarted == false` 播放 `ReloadEndSound`（含完成与中断）。
- 每个 Pawn 分别记录 `LastReloadStartSoundRequestId`、`LastReloadEndSoundRequestId`（初始 `INDEX_NONE`），仅当 `ReloadRequestId` 与对应记录不同时播放；同一 `ReloadRequestId` 的开始音与结束音互不抑制。字段为空时静默不播放。
- 保护条件只排除 `NM_DedicatedServer`：拥有者（含 Listen Server 主机）本地 2D 播放，远端客户端 3D 衰减播放，Dedicated Server 不播放。

## 受击与命中确认（F05-04 / F06-01）

- `DamagedSound`：仅在 `IsLocallyControlled()` 且本地生命值较上一次记录下降时以本地 2D 播放。非权威端经 `OnRep_CurrentHealth` 比较缓存的前值；Listen Server 主机在权威伤害入口比较 `PreviousHealth` 与当前血量。非拥有者客户端即使收到血量变化通知也不播放；保护期、友军、零伤害和拒绝伤害不触发。Dedicated Server 不播放，Listen Server 主机作为本地玩家正常播放。
- `HitConfirmSound`：服务器在敌方角色实际扣血后经可靠 `Client_NotifyHitConfirmed` 只发给射手本地客户端；客户端 `Client_NotifyHitConfirmed_Implementation` 在本地控制器角色上直接以 2D 播放 `HitConfirmSound`，再调用 `ABattlePlayerController::UpdateBattleHUDHitConfirmed()` 刷新 HUD。受害者与其他客户端不接收，不广播。
- `Client_NotifyHitConfirmed` RPC（定义于 `ABattleCharacter`，**Reliable Client RPC**，无参数）：仅有服务器在 `PerformAuthoritativeShot` 确认敌方角色实际扣血（`HealthRemoved > 0`）后调用一次；不向受害者或其他客户端广播。客户端实现先检查 `IsLocallyControlled()` 与 `NM_DedicatedServer`，无 Pawn、非本地控制器或当前 Pawn 不是射手时不播放。仅触发本地 2D 音效与 HUD 命中标记，不修改生命、弹药、比分等权威状态。
- 共享衰减与空值静默策略同上。

## 干火（F05-03）

- 真实左键开火走 `Content/Script/Client/Characters/BP_BattleCharacter.lua` 的 `FirePressed` → `tryFire`。当 `GetMagazineAmmo() <= 0` 时，本地先调用 C++ 暴露的 `UFUNCTION(BlueprintCallable) PlayDryFireSound()`；`Server_Fire` 请求本身另设 0.15 秒本地冷却（`NextEmptyFireRequestTime`），仍由服务器按 `NoAmmo` 拒绝，避免按住左键时无效请求刷屏。弹匣非空时保持原射速冷却逻辑。
- 纯本地 2D 表现：不发送 RPC、不广播，服务器不播放。`PlayDryFireSound` 内置 0.15 秒本地冷却（`LastDryFireSoundTime`），且只排除 `NM_DedicatedServer`，Listen Server 主机作为本地玩家可听到自己的干火音。字段为空时静默。
- 需要 `UBattleWeaponComponent::GetMagazineAmmo()` 对 Lua 可访问（已为 `UFUNCTION(BlueprintPure)`）。

## 未实现项

- 换弹中途音效未实现。F07 可破坏、F10 环境音等仍需后续接入。
- 远端（第三人称）换弹动画与进度插值属 F05-02，尚未接入。

## 脚步

- 每个客户端在正式身体网格完成骨骼姿势后取样。移动混合动画的足部抬起、落回形成一次播放边沿，发声位置取对应的 `foot_l` 或 `foot_r`。第一人称的 `OwnerNoSee` 保留，通过 `AlwaysTickPoseAndRefreshBones` 让隐藏及离屏身体继续更新。
- 只在允许移动的比赛阶段、存活、地面移动且水平速度至少 25 cm/s 时取样。停下、腾空、死亡后清除抬脚标记。拥有者和模拟代理共用同一入口，无脚步 RPC。Pawn 销毁时解除骨骼回调。
- 脚步声经 `PlayBattleSound` 播放：拥有者本地 2D，远端 3D 衰减；只排除 `NM_DedicatedServer`，Listen Server 主机作为本地拥有者播放。`FootstepSound` 为空时不取样；`SprintFootstepSound` 为空但 `JumpSound` 或 `LandSound` 非空时仍注册骨骼回调。
- 冲刺时（`bIsSprinting`，本地拥有者另含本帧预测 `bLocalSprintPredicted`）优先播放 `SprintFootstepSound`；为空时回退 `FootstepSound` 并略提高音量（本地 `0.55→0.65`、远端 `0.70→0.85`）区分冲刺，不新增 RPC。

## 跳跃与落地

- 在 `UpdateFootstepAudio` 中用 `IsFalling` 边沿检测统一覆盖本地拥有者和远端模拟代理，不新增 RPC。由地面进入腾空播放 `JumpSound`，由腾空恢复落地播放 `LandSound`，位置取 `GetActorLocation()`。本地拥有者经 `PlayBattleSound` 本地 2D（起跳音量 0.55，落地 0.6），远端 3D 衰减（起跳 0.7，落地 0.75）。字段为空时静默。
- 死亡、比赛阶段不允许移动／攻击或 GameState 不可用时不播放且同步清空腾空边沿状态；不延迟补播。骨骼回调注册条件为 `!NM_DedicatedServer && (FootstepSound || JumpSound || LandSound)`，Dedicated Server 不注册不播放，Listen Server 主机作为本地拥有者播放本地 2D。

## 开火

- 权威通过既有校验、扣弹和记录后，记录第三人称武器枪口位置，再执行射线和伤害结算。仅敌方角色实际扣血时选择重枪声，含致死一击。落空、掩体、规则拦截和零扣血使用轻枪声。请求被拒绝时没有表现通知。
- 同一个可靠 `Multicast_FireEffect` 发送 `RoundId`、`LifeIndex`、`ShotId`、枪口世界坐标和扣血分类。客户端当前轮次与 Pawn 生命序号须匹配。每个 Pawn 在对应轮次和生命期记录最后消费的 `ShotId`，重复和更旧序号直接丢弃。详见[武器接口](WeaponSystem.md#86-反馈)。

## 死亡

- 权威 `HandleDeath` 首次通过死亡守卫后立即采集位置，发送可靠 `Multicast_DeathMoan`。参数为 `RoundId`、`LifeIndex`、从 1 开始在 Pawn 内递增的 `DeathSequence`（均为 `int32`），以及单位为 cm 的 `FVector_NetQuantize DeathLocation`。接收端核对轮次、Pawn 生命期和死亡序号。重生创建新 Pawn，下一次权威死亡可再次发声。
- 声音从已采集的世界位置独立播放，Pawn 删除时已开始的声音继续播放。事件不写入复制快照，HUD 重建、重复收到死亡状态和迟加入都不会触发旧呻吟。断线或切图随世界结束清理。

## 验证记录

- UE 5.8.4 的 `Project_FPSEditor Win64 Development` 构建通过。Editor 命令行保存配置后，新进程读回四份 Sound Wave 引用，并确认正式步枪第三人称网格上存在 `Muzzle` 插槽。
- `python Build/CI/check_repository.py` 通过，检查了 104 个文本文件与 3 份 Lua 脚本。
- `Lvl_FirstPerson` 监听服务器加一个客户端的无音频 PIE 日志显示，行走期间两端各触发三次脚步，停下及起跳后没有新增触发。主机落空触发一次轻枪声，同帧其余三发被限流且未触发。用游戏世界计时器驱动的两次死亡分别属于生命期 1 和 2，每次两端各触发一次。枪声的远端投递和重枪声仍待用正常输入验收。
  - 实机待验证：用正式 `Lvl_FirstPerson` 双客户端 PIE 检查行走、冲刺、停走、起跳、双端听感和方向。枪声覆盖打墙、保护期、友军、实际扣血、致死、连发和拒绝开火；空弹按住左键时请求限速 0.15 秒。死亡覆盖销毁、重生再次死亡、迟加入和换轮。
- 联调日志可用 `Log LogProject_FPS VeryVerbose` 查看脚步位置，以及枪声的 `Round/Life/Shot/Heavy` 和呻吟的 `Round/Life/Sequence`。
- 本次音频 P0 新增的换弹开始/结束、受击、命中确认、干火音效：代码已接入，**未执行编译与 PIE 验证**。待验证项：双客户端 PIE 检查换弹开始/结束音、同一 `ReloadRequestId` 开始音不抑制结束音、中断/死亡时结束音只播一次；非拥有者客户端不播受击音与干火音；干火 0.15 秒冷却且仍被服务器 `NoAmmo` 拒绝；Listen Server 主机能听到自己的换弹/受击/干火音；Dedicated Server 不播放；命中确认音只在射手本地触发；五份新 Sound Wave 在 `DA_Rifle` / `BP_BattleCharacter` 赋值后重新打开确认已保存并随资产复制。
- 本次音频 P1 新增 `SprintFootstepSound`、`JumpSound`、`LandSound` 与 `IsFalling` 边沿检测：代码已接入，**未执行编译与 PIE 验证**。待验证项：行走（本地 2D／远端 3D 分流）与冲刺（有素材用素材、无素材提高音量）听感；起跳与落地各只触发一次且不重复；本地拥有者起跳响应是否即时；非拥有者不播本地 2D；Listen Server 主机可听本地 2D；Dedicated Server 不注册不播放；空值静默且行为不回归；三份新 Sound Wave 赋值保存。
