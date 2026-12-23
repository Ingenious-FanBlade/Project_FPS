# 正式 Battle 角色音效

适用角色为 `/Game/Characters/BP_BattleCharacter`，步枪配置为 `/Game/Battle/DA_Rifle`。原角色路径 `/Game/Battle/BP_BattleCharacter` 重定向到该蓝图。C++ 入口见 [BattleCharacter.cpp](../../Source/Project_FPS/Battle/BattleCharacter.cpp)，表现范围见[任务清单](../Tasks/05-m1-m2-checklist.md)中的 F04、F05、F06 与 F09。

| 配置字段 | 编辑器位置 | 默认 Sound Wave |
| --- | --- | --- |
| `FootstepSound` | 角色类默认值 → Battle → Audio | `/Game/Battle/Audio/footstep_normal` |
| `DeathMoanSound` | 角色类默认值 → Battle → Audio | `/Game/Battle/Audio/dyingmoan_male` |
| `LightShotSound` | DA_Rifle → Battle Weapon → Audio | `/Game/Battle/Audio/shoot_light` |
| `HeavyShotSound` | DA_Rifle → Battle Weapon → Audio | `/Game/Battle/Audio/shoot_heavy` |

字段接受可空的 `USoundBase` 引用。每条素材只保留一份 Sound Wave，由拥有者和远端共同使用。拥有者从自己脚下听脚步，枪声与呻吟使用近身音量。远端使用世界位置和 3D 衰减，内半径默认 250 cm，衰减距离 1600 cm。专用服务器只结算和发送事件。

## 脚步

- 每个客户端在正式身体网格完成骨骼姿势后取样。移动混合动画的足部抬起、落回形成一次播放边沿，发声位置取对应的 `foot_l` 或 `foot_r`。第一人称的 `OwnerNoSee` 保留，通过 `AlwaysTickPoseAndRefreshBones` 让隐藏及离屏身体继续更新。
- 只在允许移动的比赛阶段、存活、地面移动且水平速度至少 25 cm/s 时取样。停下、腾空、死亡后清除抬脚标记。拥有者和模拟代理共用同一入口，无脚步 RPC。Pawn 销毁时解除骨骼回调。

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
- 实机待验证：用正式 `Lvl_FirstPerson` 双客户端 PIE 检查行走、冲刺、停走、起跳、双端听感和方向。枪声覆盖打墙、保护期、友军、实际扣血、致死、连发和拒绝开火。死亡覆盖销毁、重生再次死亡、迟加入和换轮。
- 联调日志可用 `Log LogProject_FPS VeryVerbose` 查看脚步位置，以及枪声的 `Round/Life/Shot/Heavy` 和呻吟的 `Round/Life/Sequence`。
