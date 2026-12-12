# 基础战斗 HUD 接口

## 1. 模块职责与状态

本模块实现 F09-01 当前阶段范围内的准星、生命值与血条、弹匣／备用弹药、换弹状态与进度显示，并提供 F09-03 的命中、受伤、死亡倒计时及重生保护显示层。C++ 创建原生 UMG 布局并提供只显示数据的更新接口，Lua 负责正式数据与开发预览之间的显示流程。

- 调用方：模板路径使用本地 `AShooterPlayerController`；正式 Battle 路径使用 `ABattlePlayerController`（见第 8 节），由武器与角色权威血量接线调用公开更新函数。
- 执行端：拥有本地玩家的客户端；Dedicated Server 不创建控件。
- 权威归属：本模块没有玩法权威，不扣血、不消耗弹药、不决定换弹开始或完成，也不发送 RPC。
- 当前实现：F09-03 原生控件、Lua 显示流程和本地预览已加入。正式 Battle 路径已接入 F05 弹药与换弹状态、F06-01 权威血量与红屏、F06-03 阵亡状态及 F06-04 拥有者重生截止时间。命中确认和重生保护数据仍待接入。
- F09-02 的等待与开局提示已接入正式 Battle 路径，用户已确认功能测试通过。
- 设计依据：[客户端设计](../Design/02-client.md)、[玩法设计](../Design/01-gameplay.md)。

相关源码：

- `Source/Project_FPS/Variant_Shooter/UI/BattleHUDWidget.h/.cpp`
- `Source/Project_FPS/Variant_Shooter/ShooterPlayerController.h/.cpp`
- `Source/Project_FPS/Battle/BattlePlayerController.h/.cpp`
- `Source/Project_FPS/Battle/Components/BattleWeaponComponent.h/.cpp`
- `Content/Script/Client/UI/BattleHUD.lua`

## 2. 正式显示接口

以下函数均由 `AShooterPlayerController` 和 `ABattlePlayerController` 提供为本地 `BlueprintCallable` 接口。输入会转交给 Lua，再由 Lua 调用原生控件的渲染函数。接口无返回值，不改变角色、武器或比赛状态。

### `UpdateBattleHUDHealth(CurrentHealth, MaxHealth)`

| 参数 | 类型 | 约束与含义 |
| --- | --- | --- |
| `CurrentHealth` | `float` | 当前生命值；显示层限制到 `0..MaxHealth` |
| `MaxHealth` | `float` | 最大生命值；非有限值或小于等于 0 时表示当前没有有效权威生命快照，显示 `-- / --` |

当前 Shooter 模板只提供 `OnDamaged(float LifePercent)`。临时适配按设计基线 100 将比例换算为当前生命值；正式 Battle 则由当前 Pawn 的血量快照驱动本接口。

> **已知冲突（待与 F06 负责人对齐）**：当前模板角色 `AShooterCharacter::MaxHP` 为 `500`（`Source/Project_FPS/Variant_Shooter/ShooterCharacter.h`），与[玩法设计](../Design/01-gameplay.md)的生命值 `100` 冲突。本模块的 `OnPawnDamaged` 适配按 100 显示，不代表模板角色的真实血量比例。生命基线由 F06（生命、伤害、死亡与重生）统一处理；在 F06 接入前，该显示**不得**视为权威生命值。S1（F08-01）未改动任何生命字段。

### `UpdateBattleHUDAmmo(MagazineAmmo, ReserveAmmo)`

| 参数 | 类型 | 约束与含义 |
| --- | --- | --- |
| `MagazineAmmo` | `int32` | 当前弹匣内子弹数；显示层最小为 0 |
| `ReserveAmmo` | `int32` | 当前备用弹药数；显示层最小为 0 |

Shooter 模板的 `OnBulletCountUpdated` 只提供弹匣容量和当前弹数，没有备用弹药，因此模板适配仍把备用弹药显示为 0。正式 Battle 路径订阅 `UBattleWeaponComponent::OnWeaponStateChanged`，同时读取拥有者可见的 `MagazineAmmo` 与 `ReserveAmmo`，绑定后也会主动读取一次完整快照，避免错过早于 Controller 绑定发生的 RepNotify。

### `UpdateBattleHUDReload(bIsReloading, NormalizedProgress)`

| 参数 | 类型 | 约束与含义 |
| --- | --- | --- |
| `bIsReloading` | `bool` | 是否显示换弹提示；`false` 时隐藏提示与进度条 |
| `NormalizedProgress` | `float` | `0..1` 的换弹进度，越界值由显示层限制 |

正式 Battle 路径读取复制的 `bIsReloading` 与 `ReloadStartServerTime`，使用 `AGameStateBase::GetServerWorldTimeSeconds()` 和武器配置的 `ReloadDuration` 计算归一化进度。仅换弹期间以 0.05 秒本地计时器刷新显示；拥有者确认死亡、换弹完成或中断、Pawn 切换或 Controller 结束时清除计时器并传入 `false, 0`。死亡期间到达的换弹状态快照不会重新打开进度，弹匣和备弹仍显示服务器复制值。该计时器只计算表现进度，不决定换弹完成或弹药转移。

最小调用示例：

```cpp
PlayerController->UpdateBattleHUDHealth(CurrentHealth, MaxHealth);
PlayerController->UpdateBattleHUDAmmo(CurrentMagazineAmmo, ReserveAmmo);
PlayerController->UpdateBattleHUDReload(bReloading, ReloadProgress);
```

## 3. Lua 与原生控件契约

### F09-03 显示入口

以下同样是本地 `AShooterPlayerController` 和 `ABattlePlayerController` 的 `BlueprintCallable`、无返回值入口，不发送 RPC、不改变生命或重生状态。仅拥有者客户端创建 HUD；Dedicated Server 调用不会创建控件。

| 入口 | 输入及含义 | 调用约束 |
| --- | --- | --- |
| `UpdateBattleHUDHitConfirmed()` | 无 | 仅在 F05 的服务器确认命中事件经过调用方去重后触发；重复调用会重启本地 0.35 秒标记 |
| `UpdateBattleHUDDamageFeedback()` | 无 | 正式 Battle 在当前 Pawn 的有效权威血量下降时触发；重复调用会重启本地 0.6 秒红色提示 |
| `UpdateBattleHUDDeath(bIsDead, RemainingSeconds)` | `bool` 死亡状态；`float` 剩余秒数，`0` 可用于只提示阵亡 | `true` 显示屏幕遮罩和中央「已阵亡」，隐藏准星；只有正数剩余时间才显示倒计时；`false` 隐藏提示并恢复准星 |
| `UpdateBattleHUDProtection(bProtected, RemainingSeconds)` | `bool` 保护状态；`float` 距服务器确认保护结束时刻的剩余秒数，非负、有限 | 调用方从服务器时间和截止时刻计算并持续刷新；`false` 隐藏提示；显示层不自行决定保护取消 |

正式 Battle 控制器按当前回合、当前 Pawn、阵亡状态和服务器截止时间驱动死亡入口。无有效时间或时间归零时传入 `true, 0` 保留阵亡提示，接管存活 Pawn 后隐藏遮罩并恢复准星。受伤红屏已消费当前 Pawn 的权威血量下降。正式命中与保护数据仍缺拥有者接口，见第 11 节。当前模板 `OnDamaged(float LifePercent)` 仍只驱动生命条。

显示调用示例（命中与保护的权威数据仍待接入）：

```cpp
// 在权威事件已确认且标识检查通过后，由拥有者客户端调用。
PlayerController->UpdateBattleHUDHitConfirmed();
PlayerController->UpdateBattleHUDDeath(true, ServerRespawnRemainingSeconds);
PlayerController->UpdateBattleHUDProtection(false, 0.0f);
```

`UBattleHUDWidget` 实现 `IUnLuaInterface`，模块名固定为 `Client.UI.BattleHUD`，对应 `Content/Script/Client/UI/BattleHUD.lua`。

Lua 接收 `BP_ReceiveHealthState`、`BP_ReceiveAmmoState` 和 `BP_ReceiveReloadState`，缓存正式数据，并调用以下 C++ 渲染端点：

- `SetHealthDisplay(float CurrentHealth, float MaxHealth)`
- `SetAmmoDisplay(int32 MagazineAmmo, int32 ReserveAmmo)`
- `SetReloadDisplay(bool bIsReloading, float NormalizedProgress)`
- `SetHitDisplay(bool bVisible)`、`SetDamageDisplay(float Opacity)`
- `SetDeathDisplay(bool bIsDead, float RemainingSeconds)`、`SetProtectionDisplay(bool bProtected, float RemainingSeconds)`

F09-03 的 Lua 接收事件为 `BP_ReceiveHitConfirmed`、`BP_ReceiveDamageFeedback`、`BP_ReceiveDeathState`、`BP_ReceiveProtectionState` 和 `BP_ResetCombatFeedback`。命中与受伤是本地短暂表现；死亡与保护状态只由外部刷新，Lua 不推断权威状态变化。受伤透明度在显示端限制到 `0..0.35`，倒计时显示不小于 0 秒。

上述渲染端点只更新文本、颜色、可见性和进度条。准星由 C++ 原生布局固定在视口中心；生命面板锚定左下角，弹药面板锚定右下角。
重生保护面板锚定顶部中央，距视口顶部 104 个 UMG 布局单位，避开 Shooter 模板顶部的比分显示。

## 4. 开发预览

预览默认关闭，配置项为：

```ini
[/Script/Project_FPS.ShooterPlayerController]
bEnableBattleHUDPreview=False
```

PIE 或本地游戏运行时可在控制台使用。每次重新启动 PIE 后预览默认关闭，必须先输入 `HUDPreview 1`，再输入 `HUDPreviewState <编号>`；单独输入状态命令不会开启预览，也不会在控制台打印结果。

| 命令 | 效果 |
| --- | --- |
| `HUDPreview 1` | 启用本地预览 |
| `HUDPreview 0` | 关闭预览并恢复最近一次正式数据 |
| `HUDPreviewState 0` | 自动循环下列 1～9 状态 |
| `HUDPreviewState 1` | 固定显示满血与 `30 / 90` 弹药 |
| `HUDPreviewState 2` | 固定显示受伤与弹药变化 |
| `HUDPreviewState 3` | 固定显示低弹匣状态 |
| `HUDPreviewState 4` | 固定显示循环换弹进度 |
| `HUDPreviewState 5` | 固定显示受伤红色提示 |
| `HUDPreviewState 6` | 固定显示命中标记 |
| `HUDPreviewState 7` | 模拟 3 秒死亡倒计时 |
| `HUDPreviewState 8` | 模拟 1.5 秒重生保护提示 |
| `HUDPreviewState 9` | 模拟重生后的正常 HUD |

预览数据只存在于本地控件的 Lua 实例中，不调用正式更新源、不修改 Pawn／Weapon，不发送网络请求或 RPC。多个 PIE 本地玩家各自持有独立控件与 Lua 实例。

`HUDPreview 1` 只覆盖画面；期间受到的真实伤害仍由模板角色计算和缓存。输入 `HUDPreview 0` 后显示实际生命值，例如此前受伤至 70 时会显示 `70 / 100`，不是预览扣血。预览中的 3 秒死亡倒计时也不会触发角色重生。

## 5. 生命周期、时序与错误处理

- `EnsureBattleHUD` 仅允许本地 PlayerController 且非 Dedicated Server 创建一个 HUD，重复调用不会重复创建。
- `OnPossess` 使用唯一动态绑定订阅模板角色事件；`OnUnPossess`、Pawn 销毁与 Controller `EndPlay` 都移除绑定。
- 正式 `ABattlePlayerController` 在 `BeginPlay`、`OnPossess` 和拥有者客户端 `OnRep_Pawn` 统一刷新 Pawn 绑定；绑定武器组件后立即读取权威快照，组件 RepNotify 再驱动后续刷新。
- 正式 Battle Pawn 解除占有、销毁或 Controller `EndPlay` 时移除武器状态委托并清除换弹 HUD 计时器；重复刷新同一 Pawn 不重复绑定。
- Shooter 模板的死亡计时器到期后，角色先保存 Controller 和角色类，再销毁旧 Pawn 并显式调用 Controller 的 `RespawnTemplateCharacter`。UE 5.8 在 Pawn 的 `OnDestroyed` 广播前已解除占有，因此不能依赖该广播触发重生。Controller 优先使用本队标记的 PlayerStart，若没有则使用地图中的任意 PlayerStart；角色类未配置时回退到旧 Pawn 的类。此兼容路径仍是模板本地重生，不是 F06 的权威重生调度。
- `EndPlay` 从视口移除 HUD 和触控控件；Widget 销毁时停止 Lua 显示流程。
- 角色销毁时清空弹药显示并隐藏换弹提示；新 Pawn 重新绑定模板事件。
- Pawn 切换、销毁和 Controller 结束时重置 F09-03 的短暂表现、死亡和保护状态。绑定新 Battle Pawn 时读取它的死亡快照。预览开启期间重置正式状态，不改变当前预览帧；关闭预览后恢复最新正式状态。
- 正式 Controller 订阅当前 Battle Pawn 的血量变化，绑定及 HUD 创建时主动读取一次。没有有效 Pawn 或快照、旧 Pawn 已解绑时调用 `UpdateBattleHUDHealth(0, 0)`，显示 `-- / --`。有效零血仍显示 `0 / 最大生命值`。详见[生命与重生](HealthAndRespawn.md)。
- 命中与受伤在预览开启时不进入正式表现缓存；预览关闭时清除预览的短暂效果。死亡与保护的正式数据在预览期间仍缓存，关闭预览时恢复。
- 无效的控件类或创建失败只记录本地错误日志，不影响服务器权威状态。
- 当前接口不包含 `MatchId`、`RoundId` 或 `LifeId`。调用方在后续接入异步／复制状态时必须先过滤旧生命期、旧回合和旧 Pawn 的迟到数据，本显示接口不会自行判断数据新旧。

## 6. 兼容性与验证

- 旧 `BulletCounterUIClass` 属性保留为弃用兼容字段，Controller 不再创建旧 `UI_ShooterBulletCounter`，避免与新 HUD 重叠。
- 项目显式启用仓库内现有 UnLua 2.3.6，并在 Runtime 模块中增加 UnLua、SlateCore 依赖；未升级引擎或插件。
- 仓库文本、JSON、Lua 语法和 C++ 编译结果以本次变更的交付记录为准。
- 2026-11-25 用户确认完成双客户端运行验证：弹匣与备用弹药只更新各自拥有者的正式 Battle HUD，`COND_OwnerOnly` 隔离有效。该结果不覆盖换弹状态与进度、开火后扣弹、换弹转移、F09-03 战斗反馈或 F06 权威生命流程。
- 本次新增的 F09-03 控件实际渲染、不同窗口尺寸、多 PIE 与独立服务器行为在完成相应运行验证前均标记为待验证。

## 7. 变更记录

| 日期 | 变更 | 接口影响 | 验证状态 |
| --- | --- | --- | --- |
| 2026-11-08 | 新增 F09-01 基础 HUD、Lua 显示流程、本地预览与模板事件适配 | 新增三个正式显示入口和两个本地预览命令；无网络协议 | 仓库检查与可用编译环境结果见交付说明；UE 运行渲染待人工验证 |
| 2026-11-09 | 修正 Controller 内部解绑辅助函数的参数命名，适配 UE 严格编译检查 | 对外契约不变 | UE 5.8.4 `Project_FPSEditor Win64 Development` 编译通过；PIE 已观察到准星、生命和当前弹匣显示，模拟换弹待验证 |
| 2026-11-12 | S1 在 `ABattlePlayerController` 迁移同一组 HUD 接口与本地预览；补充模板 `MaxHP=500` 与设计 100 的冲突说明 | 新增 `ABattlePlayerController` 上的同名接口；模板控制器接口不变 | C++ 编译与仓库文本检查待执行；Battle 控制器上的 HUD 渲染待验证 |
| 2026-12-02 | 接入 F09-02 等待与开局提示 | 新增 HUD 本地阶段显示入口，复用 F08-01 阶段、截止时间与同步服务器时钟 | 验证结果见第 9 节 |

## 8. `ABattlePlayerController` 上的迁移接口

S1（F08-01）为正式对战新建 `ABattlePlayerController`（继承 `AProject_FPSPlayerController`）。当前已迁移 `EnsureBattleHUD`、全部 F09-01／F09-03 显示入口、`HUDPreview`、`HUDPreviewState` 与输入映射上下文处理。契约与第 2、4 节一致：

- 执行端：拥有本地玩家的客户端；Dedicated Server 不创建控件。
- 权威归属：与模板控制器相同，不改变角色、武器或比赛状态，不发送 RPC。
- 复用同一控件类 `UBattleHUDWidget` 与 `Content/Script/Client/UI/BattleHUD.lua`。
- **未迁移** `AShooterPlayerController::OnPawnDestroyed` 的模板重生逻辑；重生由 F06-04 统一调度。`BeginPlay` 也不再写入模板的比例式生命伪数据。
- F05 武器状态已经接入：`ABattlePlayerController` 订阅当前 `ABattleCharacter` 的 `UBattleWeaponComponent`，驱动弹药和换弹 HUD。
- F06-01 权威血量已接入生命条与红屏。F09-03 死亡入口已消费 F06-03 阵亡状态与 F06-04 截止时间。正式命中与保护提示等待拥有者数据。

| 2026-11-14 | 增加 F09-03 显示入口、Lua 短暂反馈、本地预览和 Pawn 生命周期清理 | 新增四个本地显示入口，无网络协议；正式事件调用方待 F05/F06 | UE 5.8.4 Editor Development 编译及 Lua 5.4.3 语法／流程检查通过；仓库检查仅因缺少 `luac5.4` 未通过；新增画面与双客户端权威联调待验证 |
| 2026-11-15 | 修复模板角色死亡后未重生；说明关闭预览后恢复实际生命值 | F09-03 显示入口不变；模板重生改为死亡计时器显式调用 Controller，补充无队伍出生点的回退 | UE 5.8.4 Editor Development 编译通过；用户确认实际死亡后重新生成并恢复控制，日志出现 `Template respawn possessed`；新增反馈的完整预览仍待验证 |
| 2026-11-15 | 下移重生保护面板，避开顶部比分 | 对外契约不变；仅布局纵向位置由 32 调整为 104 | UE 5.8.4 Editor Development 编译通过；用户确认 PIE 中布局调整可用 |
| 2026-11-17 | 正式 Battle 控制器补齐 F09-03 入口并接入 F05 权威弹药、备用弹药与换弹进度 | 武器组件增加统一状态变化通知；Battle Controller 增加 Pawn／组件绑定、解绑和本地进度计时器；无新 RPC | UE 5.8 `Project_FPSEditor Win64 Development` 编译通过；双端 PIE 待验证；仓库检查仅因缺少 `luac5.4` 未通过 |
| 2026-11-25 | 补充正式 Battle HUD 的双客户端拥有者隔离验证记录 | 对外契约不变 | 用户确认双客户端下弹匣与备用弹药不会串到另一客户端，`COND_OwnerOnly` 隔离有效；换弹状态与进度、开火扣弹、换弹转移及 F06／F09-03 联调不在本次验证范围内 |
| 2026-11-25 | 增加权威生命不可用状态 | `MaxHealth <= 0` 或生命参数非有限时显示 `-- / --`；既有有效生命更新接口不变 | UE 5.8.4 `Project_FPSEditor Win64 Development` 编译及 4 项 CI 单测通过；仓库检查仅因缺少 `luac5.4` 未通过；正式生命组件、Controller 绑定及双客户端生命同步待服务器 F06-01 接口接入后验证 |

## 9. F09-02 等待与开局提示

正式 Battle 的本地 `ABattlePlayerController` 订阅当前世界的 `GameStateSetEvent`，取得 `ABattleGameState` 后订阅 `OnMatchPhaseChanged`，并立即用 `GetMatchPhase()` 读取当前阶段。这样初次加入、GameState 晚于 HUD 到达以及切图后进入新世界都能按当前状态刷新。阶段与截止时间由服务器写入并复制给所有客户端。客户端 HUD 只读。数据契约见[比赛状态](MatchState.md)。

| 阶段 | 屏幕上方居中显示 |
| --- | --- |
| `Waiting` | 等待玩家加入 |
| `Countdown`，截止时间为零、负值或非有限值 | 即将开始 |
| `Countdown`，截止时间有效 | 比赛将在 N 秒后开始 |
| `InProgress`、其他阶段或 GameState 尚未就绪 | 隐藏 |

倒计时期间，本地计时器每 0.1 秒重读 `GetPhaseEndServerTime()` 和 `GetServerWorldTimeSeconds()`。截止时间晚于阶段到达时，下一次刷新即可读取。剩余秒数由服务器截止时间减去同步后的服务器世界时间，最低为 0，向上取整。晚加入的客户端使用当前截止时间与时钟计算。显示到 0 后继续等待权威阶段变化。

- C++ 调用 `UBattleHUDWidget::ReceiveMatchPhase(EBattleMatchPhase Phase, int32 RemainingSeconds)`，经无返回值的 `BP_ReceiveMatchPhase` 交给 Lua。仅倒计时阶段使用秒数，`-1` 表示截止时间无效，其余有效值为非负整数。
- Lua 按阶段选择提示，并调用 `SetMatchPhaseDisplay(const FString& Prompt)` 更新原生控件。传入空字符串会折叠面板。面板距顶部 32 个 UMG 布局单位，不接收输入。现有开发预览控制生命、弹药与战斗反馈，比赛阶段提示继续取正式状态。
- 退出 `Countdown` 时清除计时器，阶段委托继续接收后续阶段。当前世界的 GameState 更换时先移除旧阶段绑定，再读取新状态。切图开始或 Controller `EndPlay` 时清除计时器及世界、阶段委托，并隐藏提示。无缝切图保留 Controller 时，在目标世界重新绑定。同一世界内更换 Pawn 不影响比赛阶段提示。
- 验证：仓库检查通过，覆盖 97 个文本文件及 2 个 Lua 脚本。使用 Lua 5.4.3 验证了等待、无有效截止时间、正常秒数、0 秒、开局隐藏及清理后刷新。UE 5.8.4 `Project_FPSEditor Win64 Development` 在项目原目录构建通过。用户确认 `Lvl_FirstPerson` 中的等待提示与开局倒计时通过人工测试。

### 2026-12-02 对局菜单接入

F09-04 的本地菜单独立于 Battle HUD。打开或关闭时仍按原有规则显示比赛阶段、弹药和进度。确认退出时由 Controller 清理本客户端的阶段及武器绑定。对外契约不变，双客户端已验收（用户确认）。见[对局菜单与客户端退出](BattleMenu.md)。

## 10. 正式战斗权威血量接线（F06-01）

- 2026-12-03 接入本地 Controller 对当前 Battle Pawn 的权威血量读取、变化通知和解绑清理。对外 HUD 契约不变。
- UE 5.8.4 Editor 构建与仓库检查通过。两客户端、Listen Server 与 Pawn 切换的验收步骤见[生命与重生](HealthAndRespawn.md#5-人工验收)，运行结果待验证。

2026-12-09 F06-03 接入当前 Pawn 的本地死亡通知，用于立即隐藏换弹进度，Pawn 解绑时移除订阅。世界正在卸载时跳过 HUD 创建，避免结束 PIE 时解除占有触发控件重建。HUD 对外更新入口和武器复制范围不变。[触发与验证](HealthAndRespawn.md#f06-03-拥有者死亡处理)

2026-12-09 F06-03 复用同一死亡通知展示全屏遮罩、阵亡提示及准星切换。原显示入口签名不变，`RemainingSeconds=0` 为无倒计时的死亡提示。双客户端 PIE 脚本验证死亡面板可见且调试复活后收起，实际画面待人工验收。[触发与验证](HealthAndRespawn.md#f06-03-拥有者死亡处理)

2026-12-10 F06-04 继续使用 `UpdateBattleHUDDeath(bool, float)` 和既有 Lua／UMG 渲染端点，显示接口签名不变。Pawn 解绑统一清除旧阵亡、弹药及换弹显示，新 Pawn 绑定后主动读取权威数据。复制、时序和验证见[生命与重生](HealthAndRespawn.md#f06-04-重生快照与新-pawn-接管)。

## 11. F09-03 正式 Battle 反馈

2026-12-11 在 `ABattlePlayerController` 接入受伤红屏，对外契约不变。沿用本地 HUD、原有 F06 复制及 `UpdateBattleHUDDamageFeedback()`。

- 本地控制器订阅当前 `ABattleCharacter::OnCurrentHealthChanged`。仅当当前 Pawn 收到通知且有效血量比上一份有效快照低时触发红屏，含归零的一次下降。默认 0.6 秒，重复下降会刷新时长。首次有效快照、主动读取、血量不变及回升均只更新显示和比较基线。
- `UBattleHUDWidget` 在正式命中或红屏显示期间通过本地世界计时器推进既有 Lua 显示流程，因此短暂反馈在界面没有绘制时也会按时结束。两项效果收起、重置反馈、切换预览或销毁控件时停止计时器。开发预览仍由控件的 `NativeTick` 驱动。
- 换 Pawn、解绑、销毁时清理基线、原有委托及短暂反馈。接管新 Pawn 时先读新血量与武器状态。原地调试复活清理旧反馈。死亡倒计时仍以 F06-04 的有效快照和同步服务器时间为准。
- 血量复制是状态同步，合并到同一快照的多次扣血只产生一次红屏。PIE 调试强制归零也会沿同一血量通知触发红屏。逐次伤害事件的扩展方案见[生命与伤害](HealthAndDamage.md#7-f09-03-拥有者反馈依赖)。

| 依赖 | 当前缺口与接入点 |
| --- | --- |
| F05-04 权威命中 | `FBattleShotResult` 只在服务器传给 F06，`Multicast_FireEffect` 在判伤前广播开火。徐乐瑶提供实际扣血后的确认，欧阳兆鸿在开枪方拥有者端接收，按回合、开枪 Pawn／LifeId、`ShotId` 验证与去重后调用 `UpdateBattleHUDHitConfirmed()`。致死扣血同样确认。详见[武器系统](WeaponSystem.md#86-反馈) |
| F06-05 重生保护 | 服务器已有保护判定和内部截止时间，拥有者尚收不到。接口建议见[生命与伤害](HealthAndDamage.md#7-f09-03-拥有者反馈依赖)。接入后读取当前 Pawn 的权威快照，用 `AGameStateBase::GetServerWorldTimeSeconds()` 计算正剩余秒数。提示显示期间以 0.1 秒本地计时器刷新 `UpdateBattleHUDProtection(true, RemainingSeconds)`。到期、提前取消、死亡、结算、换 Pawn 或解绑时停止刷新并传入 `false, 0` |

### 本次验证

- UE 5.8 `Project_FPSEditor Win64 Development` 的 UHT、编译与链接完成。因环境限制无法使用 UBT 的 UBA 执行器，导出构建动作后逐项执行成功。仓库检查通过，覆盖 102 个文本文件及 3 个 Lua 脚本，另通过 4 项仓库检查器单测。
- `Lvl_FirstPerson` 隔离双客户端 PIE 使用服务器测试驱动调用现有 F06 伤害入口。4 项 F09-03 断言通过，覆盖首次同步、双向受击方隔离及红屏到期。17 项 F06-04 回归断言通过，覆盖致死后的倒计时、到零后等待接管、两次换 Pawn、旧快照隔离及清理。
- UE 自动化总结果为 `Fail`，自动化将现有死亡路径的 3 条 `LogTemp Error` 日志计为失败。上述断言日志全部通过。正式射击画面、友军与保护拒绝、开枪方命中确认、保护同步及正式服务端重生调度仍待相应验收。

### 双客户端验收

1. 在 UE 打开 `Lvl_FirstPerson`，确认世界设置使用 `BP_BattleGameMode`。PIE 设为两名玩家、作为客户端运行。关闭 HUD 预览，等待进入 `InProgress`，确认 A、B 分属红蓝队。等待出生保护结束。
2. A 单发命中 B，确认 B 血量下降、短暂红屏，A 无红屏。换 B 打 A，检查对称行为。命中确认接口接入后，每次有效扣血只在开枪方显示命中标记。
3. 让 A 射向空处和墙面，观察两端反馈。友军拒绝使用同队配置另测，保护拒绝在新 Pawn 的保护窗口内测。结合服务器日志确认原因是 `FriendlyFire` 或 `SpawnProtected`，并检查受击方血量与两端反馈均无变化。
4. 造成致死伤害，确认受击方显示零血、阵亡提示。服务器设置 F06-04 截止时间后显示倒计时，到零仍保持阵亡，直到接管新的 Pawn。确认新 Pawn 首次血量、弹药和准星恢复，旧红屏及倒计时不残留。正式服务端调度缺失时可按[重生快照验收](HealthAndRespawn.md#f06-04-重生快照与新-pawn-接管)临时驱动重生。命中确认接入后补验致死一发。
5. 保护复制接入后，检查只有新 Pawn 拥有者看到保护提示，分别验证自然到期、主动攻击提前解除和换 Pawn 清理。

## 12. F09-02 本队显示与 F09-05 同地图跨局清理

2026-12-12 起，正式 Battle HUD 使用现有队伍与回合复制数据，公开反馈入口签名沿用原契约。

正式 Battle 的本地控制器绑定自身 `ABattlePlayerState`，立即读取 `GetTeam()`，并订阅 `OnTeamChanged`。`PlayerState` 首次复制或替换时解除旧订阅，再读取当前对象。权威来源和通知时序见[玩家公共状态](PlayerState.md)。

| HUD 接口 | 输入与行为 |
| --- | --- |
| `ReceiveTeamState(EBattleTeamId Team)` | 本地控制器调用；经 `BP_ReceiveTeamState` 交给 Lua |
| `SetTeamDisplay(EBattleTeamId Team)` | Lua 调用。左上角以深色底板和大号红蓝文字显示「红队」或「蓝队」。`None`、未知枚举值和缺少 PlayerState 时隐藏整个标签 |

接口均在本地执行，无返回值、RPC 或新增复制字段。队伍标签跟随本地 PlayerState，随切图、退出或控制器销毁解除订阅。换 Pawn 时，同一个 PlayerState 的队伍仍有效。

- 正式控制器在现有 GameState 绑定中消费 `OnRoundIdentityChanged`。同一 GameState 的第一个有效 `RoundId`（大于 0）初始化基线，只有收到不同的有效值才清理，即使阶段持续为 `InProgress`。切图解除 GameState 订阅和回合基线。
- 清理停止命中和红屏的控件计时器，以及控制器的换弹和重生计时器。Lua 复用 `BP_ResetCombatFeedback`，清除命中、红屏、阵亡、保护及换弹的正式显示状态。现有这些 HUD 入口无音效调用，重复回合通知不会重复绑定。
- 清理后重新读取比赛阶段、本队、当前 Pawn 的生命与武器弹药。主动读取血量只建立比较基线。换弹在当前 Pawn 存活、武器仍在换弹且开始时间不早于本局 `ServerStartTime` 时才恢复。死亡倒计时要求当前 Pawn 阵亡、阶段为 `InProgress`、拥有者快照的 Pawn 和回合匹配，并且服务器截止时间未过。跨局时已阵亡且仍被保留的 Pawn 需要本局重生快照才可恢复阵亡提示，或在观察到复活后进入新的死亡周期。
- 现有命中确认和保护提示的正式拥有者数据仍待相应接口接入。同地图测试只推进回合标识，不触发正式地图重载与对局结算。

验证场景为 `Lvl_FirstPerson` 双客户端 PIE。先核对本队和等待／开局提示，进入 `InProgress` 后在短暂反馈期间执行 `BattleForceNewRound`，连续推进两次，核对旧提示清理、后续扣血红屏、生命、弹药与 Pawn 重绑。正式地图重载单独验证。

### 2026-12-12 验证结果

- UE 5.8 Editor Development 编译与链接通过。仓库检查、Lua 显示流程冒烟测试和 Git 差异检查通过。
- 隔离的 `Lvl_FirstPerson` 双客户端无渲染 PIE 通过 11 项场景断言。两端分别显示红蓝标签，`None` 时隐藏，队伍值复制后恢复。补测通过服务器阶段变更验证两端等待提示，另验证了开局倒计时，并模拟收到缺失和替换的 PlayerState 引用。在 `InProgress` 连续调试推进两次 `RoundId`，两端清理了旧提示与计时并继续显示当前生命、弹药和队伍。新局扣血触发红屏，替换 Pawn 后正常刷新 HUD。
- UE 通用 PIE 自动化将现有 F06 阵亡路径的 `LogTemp Error` 计入总结果 `Fail`。上述 HUD 场景断言通过。双客户端画面验收与正式地图重载验证待执行。
- 用户在有画面的双客户端 PIE 确认受伤提示可见。截图中小窗的本队文字辨识度偏低，已加深背景并放大字体，对外契约沿用原定义。新样式待画面复验。正式命中标记仍等待第 11 节所述的服务器确认链路。
