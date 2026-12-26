# 实现接口索引

本目录记录当前代码已经提供的客户端、战斗服务端与共享实现接口。设计目标仍以 `Docs/Design/` 为准；本文档不把规划中的能力描述为已实现能力。

| 模块 | 文档 | 当前状态 |
| --- | --- | --- |
| 正式 Battle 角色音效 | [BattleAudio.md](BattleAudio.md) | 地面脚步（含冲刺区分）、跳跃与落地、权威枪声分类、死亡呻吟已接入；换弹开始/结束、受击、命中确认、干火音已接入，双客户端听感与资产赋值待验收 |
| 基础战斗 HUD（F09-01） | [BattleHUD.md](BattleHUD.md) | 已实现原生布局、Lua 显示流程、本地预览，并在正式 Battle 路径接入 F05 权威弹匣、备用弹药和换弹进度及 F06-01 权威血量。模板 `MaxHP=500` 与设计生命值 100 冲突，待 F06 负责人处理 |
| 比赛提示与本队（F09-02） | [BattleHUD.md](BattleHUD.md#9-f09-02-等待与开局提示) | 正式 Battle HUD 已接入等待与开局倒计时，用户已确认功能测试通过。本队标签已接入；比分、正式比赛剩余时间和个人战绩待实现 |
| 对局菜单与退出（F09-04） | [BattleMenu.md](BattleMenu.md) | 正式 Battle 已接入本地 Esc 菜单、输入清理与退出确认，双客户端已验收（用户确认）。结算与正式大厅入口待后续接入 |
| 跨局 HUD 清理（F09-05） | [BattleHUD.md](BattleHUD.md#12-f09-02-本队显示与-f09-05-同地图跨局清理) | 已接入同地图 RoundId 变化后的临时表现清理、计时停止与当前快照刷新；正式地图重载待对应任务 |
| 比赛状态（F08-01） | [MatchState.md](MatchState.md) | M1 已实现阶段、RoundId、阶段许可与 Battle 启动配置。PIE 直连联调支持红蓝分队；正式分队、比分、胜负、结算、重置和匹配待 M2／M3 |
| 玩家公共状态（F08-01） | [PlayerState.md](PlayerState.md) | 已复制队伍、击杀和死亡字段。`SetTeam` 由 PIE 直连分队调用，`OnTeamChanged` 供本地 HUD 订阅；正式分队与击杀／死亡写入待 M2 |
| 武器与弹药（F05-01 / F05-02 / F05-03 / F05-04 / F05-05） | [WeaponSystem.md](WeaponSystem.md) | F05-01：数据资产、角色复制、出生装备与权威弹药组件。F05-02：拥有者单发、按住连发与本地开火和换弹动画，双客户端画面待验证。F05-03：`Server_Fire` 校验链与权威扣弹。F05-04：服务器射线、命中解析与目标扣血已接入，开枪方的实际扣血确认待接入。F05-05：`Server_Reload` 校验链、计时、弹药转移与中断。第三人称步枪左手握持 IK 已接入 |
| 角色移动与行为限制（F04-02 / F04-04） | [CharacterMovement.md](CharacterMovement.md) | 已实现冲刺复制与本地预测、服务器权威速度与位移校验、阶段移动门控、冲刺／开火互斥及离开 `InProgress` 时的清理。Battle 角色蓝图配置输入、网格和第一人称摄像机。自定义移动预测回滚、远端平滑调优与服务端正式死亡移动限制待实现，拥有者死亡输入限制已接入 |
| 生命与重生（F06） | [HealthAndRespawn.md](HealthAndRespawn.md) | F06-01 客户端权威血量接线已完成，支持无快照、零血及 Pawn 解绑清理。F06-03 已接入正式死亡事件（`FBattleDeathEvent` + `OnBattleCharacterDied`，按生命期只广播一次）与拥有者死亡处理；F06-04 已接入重生快照、服务端正式重生调度（3 秒、销毁旧 Pawn、`RestartPlayer` 新 Pawn）与 `LifeId` 分配/校验。双客户端/Dedicated Server 联调待验证 |
| 生命与伤害（F06-01 / F06-02 / F06-03 / F06-04） | [HealthAndDamage.md](HealthAndDamage.md) | F06-01 已实现权威生命与伤害入口；F06-02 已实现敌我过滤与重生保护规则（C++ 兜底并预留 Lua 覆写钩子）；F06-03 已实现致死来源记录、死亡事件结构与按生命期去重广播；F06-04 已实现旧生命期伤害拒绝。独立服务器联调待验证；F06-05 已接入保护快照、主动攻击取消、停止待执行重生接口；双客户端/Dedicated Server 待验证 |

## 说明

- 上表的"当前状态"只描述已提交代码的行为；接口文档各节的"未实现／待验证"项以模块文档为准。
- 正式 Battle 的血量接线使用 `ABattleCharacter` 当前复制属性和本地通知，验收状态记录在[生命与重生](HealthAndRespawn.md)。
