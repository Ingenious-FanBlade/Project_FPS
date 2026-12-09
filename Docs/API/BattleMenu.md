# F09-04 对局菜单与客户端退出

## 实现范围

正式 Battle 的本地玩家可按 Esc 打开菜单，再按 Esc 或选择「继续游戏」关闭。选择「退出对局」切换到同一控件内的确认面板。取消回到菜单，确认后 UE 断开当前客户端的直连连接并按引擎默认流程加载本地默认地图。当前默认地图也是 `Lvl_FirstPerson`，因此客户端可能重新加载同一张图。仅直连客户端可确认退出，单机调试可打开和关闭菜单。

设计依据见[玩法设计](../Design/01-gameplay.md)、[客户端设计](../Design/02-client.md)与[项目总览](../Design/00-overview.md)。比赛结果、结算倒计时、空队中止和跨局重置待后续联调。正式大厅入口由 M3 的 F01 接入。

## 接口与执行端

| 接口 | 调用方和时序 | 效果 |
| --- | --- | --- |
| `ABattlePlayerController::IsBattleMenuBlockingInput() -> bool` | 本地 Controller、Pawn 和 Lua 输入入口查询 | 菜单存在或退出已确认时为 `true`。移动、观察、跳跃、冲刺以及 Lua 和 C++ 的正常战斗输入受此状态约束 |
| `ABattlePlayerController::CloseBattleMenu()` | 控件 Lua 处理 Esc 或「继续游戏」，Controller 在切图与结束时也调用 | 无菜单时直接返回。有菜单时移除控件，隐藏光标，清除本地按键缓存并恢复游戏输入模式 |
| `ABattlePlayerController::ConfirmLeaveBattle()` | 确认面板上的「确认退出」调用 | 只接受本地已连接 Battle 客户端且确认面板可见时的首次调用。先标记退出并清理菜单和 HUD 绑定，再交给 UE `UEngine::HandleDisconnect` |
| `UBattleMenuWidget::SetExitConfirmationVisible(bool bVisible)` | 控件 Lua 处理「退出对局」与「取消」 | `true` 显示确认面板并聚焦「取消」。`false` 回到菜单并聚焦「退出对局」 |
| `ABattleCharacter::ReleaseLocalBattleInput()` | 打开菜单、阶段收回权限或本地 Pawn 死亡时调用 | 通过 `BP_ReleaseLocalBattleInput` 通知角色 Lua 清除连发定时器，结束跳跃按住状态，丢弃待消费的移动输入，并沿用已有的冲刺停止路径 |

菜单由 [BattlePlayerController.cpp](../../Source/Project_FPS/Battle/BattlePlayerController.cpp) 按需为本地玩家创建，最多同时存在一个实例。[BattleMenuWidget.cpp](../../Source/Project_FPS/Battle/UI/BattleMenuWidget.cpp) 构建原生 UMG 并处理焦点内的 Esc，[BattleMenu.lua](../../Content/Script/Client/UI/BattleMenu.lua) 消费 `BP_Continue`、`BP_RequestExit`、`BP_CancelExit` 和 `BP_ConfirmExit`。控件销毁时解绑按钮回调。Pawn 在菜单打开期间更换时，新 Pawn 仍服从 Controller 的输入门控。关闭菜单后，重新按下左键才能触发原有单发或连发流程。菜单打开前已经接受的权威换弹继续按原规则执行。

菜单状态与确认面板只存在于本地。退出走正常网络断开，服务器按现有连接生命周期处理该玩家。游戏时间与比赛规则继续由服务器推进。关闭菜单恢复输入路由后，原有阶段、角色与装备条件继续决定可用操作。既有网络契约保持不变。

## 双客户端人工验收

### 播放前

1. 构建成功后打开或重启 UE 编辑器。在「内容浏览器」打开 `Content/FirstPerson/Lvl_FirstPerson`。在「窗口 → 世界设置」确认「游戏模式重载」为 `BP_BattleGameMode`，沿用现有默认 Pawn。
2. 在工具栏「运行」旁的「运行位置」下拉菜单中选「新建编辑器窗口（PIE）」，将「玩家数量」设为 **2**，在「网络模式」中选择「作为客户端运行（Play As Client）」。此模式自动启动一个后台专用服务器。需要核对隔离时，可在「编辑 → 编辑器偏好设置 → 关卡编辑器 → 运行 → 多玩家选项」取消勾选「单进程下运行」，使服务器和客户端分进程运行。参见 [Epic 在编辑器中运行多玩家选项](https://dev.epicgames.com/documentation/zh-cn/unreal-engine/play-in-editor-multiplayer-options-in-unreal-engine)。
3. 若 Esc 直接停止 PIE，先退出本轮测试。在「编辑 → 编辑器偏好设置 → 键盘快捷键」搜索「停止」或 `Stop`，找到「运行世界场景（PIE/SIE）」分类下绑定 Esc 的「停止」，清除该键或临时绑定到空闲组合键如 Ctrl+Shift+F12。重新运行后先点击客户端窗口，让游戏取得焦点。验收后可恢复 Esc。参见 [Epic 自定义快捷键](https://dev.epicgames.com/documentation/unreal-engine/customizing-keyboard-shortcuts-in-unreal-engine?lang=zh-CN)。

### 播放后

| 操作 | 观察位置和预期 |
| --- | --- |
| 启动后观察两个客户端的屏幕上方 | 等待阶段显示等待文字。双客户端连接较快时可另开一轮，只将「玩家数量」改为 1，观察等待文字后停止，再恢复为 2。人数到齐后显示开局倒计时，正式开战后提示消失 |
| 开战后点击客户端一窗口，按 Esc，尝试 WASD、鼠标转向、左键或 R，再切到客户端二操作 | 一号显示光标和单个菜单，上述输入被菜单拦截。二号保持战斗画面，仍能移动、转向并射击 |
| 一号关菜单后按住左键，弹匣数字连续减少时按 Esc，继续按住左键 | 一号的连发停止。已发请求可能产生最后一次权威弹药刷新，随后数字稳定 |
| 左键仍按住时再按 Esc，确认光标消失、弹匣继续保持原值，再松开左键并重新按下 | 新按下的左键可射击。再打开菜单，点「继续游戏」，验证光标隐藏并恢复移动和观察。重复开关数次，确认画面始终只有一个菜单 |
| 一号开菜单，点「退出对局」再点「取消」 | 确认面板消失并返回菜单，连接仍在。关菜单后可继续比赛 |
| 退出前任一客户端开几枪再按 R，观察弹药和换弹 HUD | 弹匣随开火减少，换弹时显示进度，完成后进度隐藏，弹匣与备用弹药按权威状态更新 |
| 一号重新打开确认并点「确认退出」，然后操作二号 | 一号离开网络对局，二号留在当前对局且仍可移动和开火。可在服务器日志中核对只有一号断开 |

## 变更与验证

2026-12-02 接入菜单、确认、持续输入清理及客户端断开。

- `git diff --check` 与 `python Build/CI/check_repository.py` 通过。仓库检查使用 Lua 5.4.3，覆盖 101 个文本文件与 3 个 Lua 脚本。
- Lua 模拟验证通过，覆盖清除连发定时器、按键重新触发、换弹拦截、开火阶段限制和菜单回调。
- UE 5.8.4 的 `Project_FPSEditor Win64 Development` 在项目原目录完成编译与链接。
- 用户确认已完成双客户端验收。

2026-12-09 F06-03 将 C++ 和 Lua 的正常换弹路径纳入相同的菜单与阶段门控。关闭菜单后，当前 Pawn 仍按死亡状态限制行为。菜单接口不变。[死亡触发与验证](HealthAndRespawn.md#f06-03-拥有者死亡处理)
