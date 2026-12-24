# 武器系统接口（F05-01 / F05-02 / F05-03 / F05-04 / F05-05）

## 1. 模块职责与状态

本模块负责步枪数据与出生装备、客户端开火输入与本地动画、权威开火校验、服务器射线命中、换弹与中断。

- 实现状态：
  - **F05-01 已实现**：数据资产定义、角色 `bReplicates`、服务器出生装备、权威弹药初始化。
  - **F05-03 已实现**：`Server_Fire` 不可靠 RPC、14 项校验链、权威扣弹、表现通知占位。
  - **F05-04 已实现（部分）**：服务器权威射线与命中解析、`FBattleShotResult` 构造及命中目标扣血已接入。开枪方的实际扣血确认待接入。
  - **F05-05 已实现**：`Server_Reload` 可靠 RPC、10 项校验链、服务端计时、弹药转移、中断接口。
- **F05-02 部分接入**：拥有者客户端单发、按住连发与第一人称开火和换弹动画，双客户端画面待验证。
- **未实现**：友军过滤（F06-02）、LifeId 校验（F06-04）、死亡触发的换弹中断（F06-03）。
- 调用方：服务器 `ABattleCharacter` 自身在出生时装备；开火与换弹请求由拥有者客户端经 RPC 提交。
- 执行端：武器生成、弹药初始化、开火校验、射线判定与换弹计时**仅服务器**；弹药状态与表现按拥有者／广播复制。
- 设计依据：[玩法设计第 4 节战斗数值与判定](../Design/01-gameplay.md#4-战斗数值与判定)、[服务端设计第 4 节操作请求与同步](../Design/03-server.md#4-操作请求与同步)、[总览 F05](../Design/00-overview.md#63-可认领的功能与模块清单)。

相关源码：

- `Source/Project_FPS/Battle/Data/BattleWeaponDefinition.h/.cpp`
- `Source/Project_FPS/Battle/Components/BattleWeaponComponent.h/.cpp`
- `Source/Project_FPS/Battle/BattleCharacter.h/.cpp`
- [`Content/Script/Client/Characters/BP_BattleCharacter.lua`](../../Content/Script/Client/Characters/BP_BattleCharacter.lua)
- 复用的模板武器：`Source/Project_FPS/Variant_Shooter/Weapons/ShooterWeapon.h/.cpp`

配套模块：[比赛状态](MatchState.md)、[玩家公共状态](PlayerState.md)、[基础战斗 HUD](BattleHUD.md)。

## 2. 设计约束（实现取舍）

| 事实 | 影响 |
| --- | --- |
| `AShooterWeapon::CurrentBullets` 非 `UPROPERTY`、不复制，且 `BeginPlay` 中直接填满 `MagazineSize` | 武器 Actor 自带的弹药**不具权威性**；本模块不向其写入弹药 |
| `AShooterWeapon` 没有任何 setter，`MagazineSize` 只能通过蓝图默认值配置 | 数据资产的 `MagazineSize`/`InitialReserveAmmo` 只写入 `UBattleWeaponComponent`，不改模板武器类 |
| 工作区决策 | 弹药唯一权威数据位于 `UBattleWeaponComponent` |

## 3. 数据资产 `UBattleWeaponDefinition`

`UPrimaryDataAsset`，服务端与客户端共享同一资产。资产实例需在编辑器中创建（C++ 类无默认资产）。

### 3.1 战斗数值（服务端权威）

| 字段 | 类型 | 默认值 | 范围／单位 | 说明 |
| --- | --- | --- | --- | --- |
| `DisplayName` | `FText` | 空 | — | 界面显示名 |
| `DamagePerShot` | `float` | `25.0` | `0..1000` | 单发伤害；首版不区分头部倍率 |
| `FireInterval` | `float` | `0.1` | `0.01..5` 秒 | 本地发出请求和服务器接受开火时采用的最小射击间隔 |
| `MagazineSize` | `int32` | `30` | `1..300` | 弹匣容量 |
| `InitialReserveAmmo` | `int32` | `90` | `0..600` | 出生备用弹药 |
| `ReloadDuration` | `float` | `2.0` | `0.1..10` 秒 | 换弹耗时（F05-05 使用） |
| `MaxRange` | `float` | `10000.0` | `100..100000` cm | 最大射击距离（F05-04 使用） |
| `bFullAuto` | `bool` | `true` | — | `true` 时按住续发，`false` 时每次按下最多一发 |

数值基线取自[玩法设计](../Design/01-gameplay.md#4-战斗数值与判定)：生命 100、单发 25、间隔 0.1 秒、弹匣 30、备用 90、换弹 2 秒。

### 3.2 表现引用（客户端）

| 字段 | 类型 | 默认值 | 说明 |
| --- | --- | --- | --- |
| `WeaponClass` | `TSoftClassPtr<AShooterWeapon>` | 空 | 要生成的武器 Actor 类；为空时不可装备 |
| `FirstPersonAnimInstanceClass` | `TSoftClassPtr<UAnimInstance>` | 空 | 第一人称动画蓝图 |
| `ThirdPersonAnimInstanceClass` | `TSoftClassPtr<UAnimInstance>` | 空 | 第三人称动画蓝图 |
| `FiringMontage` | `TSoftObjectPtr<UAnimMontage>` | 空 | 预留的开火蒙太奇配置。当前第一人称开火直接引用 `FP_Rifle_Shoot_Montage` |
| `FirstPersonWeaponSocket` | `FName` | `HandGrip_R` | 第一人称挂接插槽 |
| `ThirdPersonWeaponSocket` | `FName` | `HandGrip_R` | 第三人称挂接插槽 |
| `ReloadStartSound` | `TObjectPtr<USoundBase>` | 空（静默） | 换弹开始音效，F05-05 经 `Multicast_ReloadEffect` 播放 |
| `ReloadEndSound` | `TObjectPtr<USoundBase>` | 空（静默） | 换弹结束／中断音效，F05-05 经 `Multicast_ReloadEffect` 播放 |
| `DryFireSound` | `TObjectPtr<USoundBase>` | 空（静默） | 空枪干火音效，仅拥有者本地 2D 播放（F05-03） |

### 3.3 方法

| 接口 | 执行端 | 说明 |
| --- | --- | --- |
| `IsEquippable() : bool` | 两端 | `WeaponClass` 非空即返回 true |

## 4. 武器组件 `UBattleWeaponComponent`

`USceneComponent`，作为出生装备的挂接点与权威弹药持有者。随角色复制。

### 4.1 复制属性

| 属性 | 类型 | 复制条件 | 写入方 | 实现状态 |
| --- | --- | --- | --- | --- |
| `MagazineAmmo` | `int32` | `COND_OwnerOnly` | 服务器 | F05-01 写入初始值 |
| `ReserveAmmo` | `int32` | `COND_OwnerOnly` | 服务器 | F05-01 写入初始值 |
| `bIsReloading` | `bool` | `COND_OwnerOnly` | 服务器 | F05-05 在开始／完成／中断时写入 |
| `ReloadStartServerTime` | `double` | `COND_OwnerOnly` | 服务器 | 开始时写服务器时间，完成／中断时清零 |

`CurrentWeapon` 为 `Transient` 非复制字段。

### 4.2 接口

| 接口 | 执行端 | 说明 |
| --- | --- | --- |
| `SetCurrentWeapon(AShooterWeapon*)` | 两端 | 记录当前武器引用 |
| `GetCurrentWeapon() : AShooterWeapon*` | 两端 | 纯读，无武器时为 nullptr |
| `InitializeAmmo(int32, int32)` | **仅服务器** | 写入弹匣与备用弹药；同时复位换弹状态；非权威调用直接返回 |
| `GetMagazineAmmo() : int32` | 两端 | 纯读权威弹匣弹药 |
| `GetReserveAmmo() : int32` | 两端 | 纯读权威备用弹药 |
| `IsReloading() : bool` | 两端 | 纯读权威换弹状态 |
| `GetReloadStartServerTime() : double` | 两端 | 纯读权威换弹开始服务器时间 |
| `OnWeaponStateChanged` | 服务器提交端、拥有者客户端 | 任一上述复制状态变化时广播；订阅者随后通过只读接口取得完整快照 |

四个拥有者可见字段使用同一个 `OnRep_WeaponState`。一次网络更新可能触发多次通知，因此订阅方必须按“状态已变化”处理，不得按通知次数累计弹药或进度。

## 5. 初始化装配时序

`Lvl_FirstPerson` 使用 `/Game/Characters/BP_BattleCharacter`，本次双客户端 PIE 中步枪的基础伤害为 25。原生 GameMode 的回退角色配置为 `/Game/Battle/BP_BattleCharacter`。两处角色都继承 `ABattleCharacter` 的服务器胶囊射线配置。激活方式见[比赛状态](MatchState.md#7-激活方式)。

| 步骤 | 位置 | 执行端 | 条件 | 行为 |
| --- | --- | --- | --- | --- |
| 1 | `ABattleCharacter` 构造函数 | 两端 | — | `bReplicates = true`；创建并挂接 `UBattleWeaponComponent` 到根组件 |
| 2 | `ABattleCharacter::BeginPlay` | 仅服务器 | `HasAuthority()` | 调用 `EquipFromDefinition()` |
| 3 | `EquipFromDefinition` | 仅服务器 | `WeaponDefinition` 非空且 `IsEquippable()`；当前无武器 | 同步加载 `WeaponClass`，调用 `AddWeaponClass` |
| 4 | `AddWeaponClass` | 仅服务器 | 非权威调用直接返回并记录警告 | 停用旧武器，`SpawnActor`（Owner/Instigator = 角色，`AlwaysSpawn`），记录到组件并 `ActivateWeapon` |
| 5 | `AShooterWeapon::BeginPlay`／`OnRep_Owner`（引擎内） | 服务器、收到武器的客户端 | `Owner` 有效且实现 `IShooterWeaponHolder` | 解析持有者、绑定销毁事件并回调 `AttachWeaponMeshes(this)`。同一持有者只初始化一次 |
| 6 | `AttachWeaponMeshes` | 服务器、收到武器的客户端 | 武器和持有者有效 | 武器 Actor 挂到组件，第一／第三人称网格挂到角色网格插槽 |
| 7 | `OnWeaponActivated` | 生成端 | 武器与组件有效 | 服务器按 `MagazineSize`／`InitialReserveAmmo` 调用 `InitializeAmmo` 并复位换弹状态 |
| 8 | 属性复制 | 引擎 | 角色复制到客户端 | 拥有者客户端获得弹药与换弹状态，RepNotify 广播 `OnWeaponStateChanged` |
| 9 | HUD 绑定 | 拥有者客户端 | `ABattlePlayerController` 已取得 Battle Pawn | 绑定组件通知并立即读取一次完整快照；Pawn 切换或销毁时解绑 |

**关键时序说明**：`SpawnActor` 会同步执行武器 `BeginPlay`，因此在 `AddWeaponClass` 内部，`AttachWeaponMeshes` 已先于 `SetCurrentWeapon` 执行；武器引用统一由 `AddWeaponClass` 与 `OnWeaponActivated` 提交，`AttachWeaponMeshes` 不做记录。

客户端的武器可能先进入 `BeginPlay`，随后才取得引擎复制的 `Owner`。持有者缺失时推迟绑定和挂接，等 `OnRep_Owner` 收到有效持有者后补做。模板弹匣只在 `BeginPlay` 初始化。持有者变化或武器离开关卡时，解除旧持有者的销毁绑定并清理连发计时器。持有者销毁时，武器随之销毁。

**重生配合**：`BeginPlay` 触发意味着 F06-04 销毁并重建角色后会自动重新装备并重置弹药，无需额外调用。

### 5.1 第三人称步枪左手握持

- `BP_ShooterWeapon_Rifle` 开启 `Replicates`，相关客户端接收服务器生成的步枪 Actor，并通过其第三人称网格读取 `GripPoint_002`。
- `ABP_TP_Rifle_Battle` 从当前角色的附着 Actor 获取 `AShooterWeapon::GetThirdPersonMesh()`。它将枪上握点转换到角色的 `hand_r` 空间，再用 `FABRIK` 驱动第三人称 `hand_l`。步枪仍由角色右手的武器插槽带动。
- 动画蓝图的 `LeftHandGripOffset` 是相对于枪上握点的 `Transform`，由动画蓝图自己读取。当前默认位移为 `(4.323, -6.374, -3.831)` cm，旋转按 Roll、Pitch、Yaw 为 `(95.202, 9.546, 149.522)` 度，缩放为 `(1, 1, 1)`。本地动画解算消费该值。

### 5.2 第一人称握姿采样与编辑器预览

`BP_BattleCharacter` 在角色蓝图中读取第一人称手臂的 `hand_l` 和所附步枪第一人称网格的 `GripPoint_002`，用相对变换记录采样值 `SampledLeftHandGripOffset`，供调试时查看。第三人称 IK 仍读取 `ABP_TP_Rifle_Battle` 自身的偏移配置。`SK_Mannequin` 保存了步枪的编辑器预览附件，游戏内的装备继续走服务器生成与挂接流程。

## 6. F05 子任务接入状态

| 任务 | 主要接入点 | 当前状态 |
| --- | --- | --- |
| F05-02 | `BP_BattleCharacter.lua` 的 `FirePressed`、`FireReleased`、`ReloadPressed` | 本地开火输入和第一人称动画已接入，双客户端画面待验证。第三人称步枪左手握持 IK 已接入 |
| F05-03 | `Server_Fire`、权威弹药校验与扣减、ShotId 去重 | 已实现；LifeId 校验待 F06 |
| F05-04 | 服务器射线、`FBattleShotResult`、拥有者弹药 HUD 刷新 | 射线、命中目标扣血、弹药 HUD 与开枪方命中确认已实现；双端 PIE 待验证 |
| F05-04 命中确认 | 服务器 `PerformAuthoritativeShot` → 可靠 `Client_NotifyHitConfirmed`（仅射手） | 敌方实际扣血后调用；客户端仅本地 2D 播放 `HitConfirmSound` 与 HUD 标记，不改权威状态 |
| F05-05 | `Server_Reload`、权威计时与弹药转移、拥有者换弹 HUD | 已实现，离开 `InProgress` 时主动中断；死亡触发待 F06-03 |

约束：

- F05-03／F05-05 的 RPC 必须声明在 C++ 类上并由服务器校验；客户端 Lua 不会在服务器执行。
- F05-04 的射线起点应基于服务器角色／武器组件变换，不得直接信任客户端坐标（[服务端设计第 5 节](../Design/03-server.md#5-战斗校验)）。
- 向 `MagazineAmmo`／`ReserveAmmo` 写入必须经服务器提交；`InitializeAmmo` 已做权威检查，后续修改弹药应复用同一检查口径。

### 6.1 拥有者开火输入

`BP_BattleCharacter` 通过 UnLua 加载 `Client.Characters.BP_BattleCharacter`，由该脚本在拥有者角色上绑定鼠标左键。开火要求本地已取得有效 `RoundId`，且比赛阶段为 `InProgress`。每次尝试读取当前弹匣、冲刺和换弹状态。

| 入口 | 触发 | 行为 |
| --- | --- | --- |
| `FirePressed()` | 左键按下 | 尝试开火。全自动武器继续定时检查并发射，半自动武器只尝试一次 |
| `FireReleased()` | 左键松开 | 清除该角色的续发计时器与持有的 `RoundId`。本地射击间隔继续生效 |

- 续发以 `FireInterval` 为节奏。弹匣为空、冲刺中或换弹中时跳过本次开火。限制解除时，继续按住可在后续检查中恢复发射。
- 如果按键状态已释放、角色失去本地控制、比赛阶段离开 `InProgress` 或 `RoundId` 变化，下次计时回调会结束续发。`ReceiveEndPlay` 会清除计时器，覆盖角色销毁和切图。
- 每发重新读取当前视点和瞄准方向，递增该角色的本地 `ShotId`，播放第一人称开火 Montage 并提交一次不可靠 `Server_Fire`。丢包或被拒绝的请求不会重试。扣弹由服务器决定。
- 例如 `DA_Rifle` 的间隔为 `0.1` 秒，按住左键时先尝试开火一发，再按间隔尝试续发。松开后停止发出新的请求。

## 7. F05-03 权威开火

### 7.1 实现状态

- 已实现：`Server_Fire` 请求入口、14 项校验链、权威扣弹、服务器射线查询与判伤后的 `Multicast_FireEffect` 枪声通知。
- 权威存活校验已接入。LifeId 校验待 F06-04。
- 执行端：`Server_Fire` 只在服务器执行；`Multicast_FireEffect` 在服务器与所有客户端执行。

### 7.2 RPC 契约

#### `Server_Fire`（不可靠 Server RPC，定义于 `ABattleCharacter`）

| 参数 | 类型 | 含义与约束 |
| --- | --- | --- |
| `ClientRoundId` | `int32` | 客户端认为的当前 RoundId，须与 GameState 比对；`< 0` 在校验函数中拒绝 |
| `ClientLifeId` | `int32` | 客户端认为的当前 LifeId。**待 F06 接入后启用校验**，当前客户端传 `0`，服务器不校验该值；保留参数以固定签名 |
| `ShotId` | `int32` | 本生命期内单调递增的射击序号，用于去重；`< 0` 拒绝 |
| `AimViewOrigin` | `FVector_NetQuantize` | 客户端视点起点，仅作合理性参考；不作为射线起点 |
| `AimViewDir` | `FVector_NetQuantizeNormal` | 客户端瞄准方向，须接近单位长度 |

**RoundId 来源约束（客户端）**：`ClientRoundId` 必须取自复制的 `ABattleGameState::GetRoundIdentity().RoundId`。

- **不得从 GameMode 读取**：`AGameModeBase` 只存在于服务器，客户端 `GetWorld()->GetAuthGameMode()` 恒为 `nullptr`，读到的会是默认值 0，导致服务端按 `StaleRound` 拒绝。
- 获取方式：`GetWorld()->GetGameState<ABattleGameState>()`，判空后再读 `RoundIdentity.RoundId`。
- 若 GameState 尚未同步（值为 0），客户端应**中止本次请求并提示等待**，不得发送 0 占位值。
- 该约束同样适用于 F05-02 客户端本地射击与后续任何携带 RoundId 的请求。

- 可靠性：**不可靠**（可丢包），依据[服务端设计](../Design/03-server.md#4-操作请求与同步)"单次步枪开火使用拥有者角色的 Server RPC，不可靠"。
- 权限：仅拥有者角色可提交；调用方必须是该 Pawn 的拥有者客户端。
- 校验函数 `Server_Fire_Validate` 只拦截会导致服务器异常的值（负数、NaN、超大坐标）；返回 `false` 会断开连接，因此行为级拒绝不使用它。

#### `Multicast_FireEffect`（可靠 NetMulticast）

| 参数 | 类型 | 含义 |
| --- | --- | --- |
| `RoundId`、`LifeIndex` | `int32` | 开火时的轮次与开枪 Pawn 的生命序号 |
| `ShotId` | `int32` | 已接受的单发序号，相关接收端按轮次和生命期去重 |
| `MuzzleLocation` | `FVector_NetQuantize` | 服务器记录的第三人称武器枪口世界位置，单位 cm |
| `bDamagedEnemy` | `bool` | 本发使敌方角色实际损失生命时为真 |

已连线的相关客户端消费本次枪声事件；Dedicated Server 不播放。不存在持久快照或迟加入补发。

#### `Client_NotifyHitConfirmed`（可靠 Client RPC，定义于 `ABattleCharacter`）

- 无参数；由服务器在 `PerformAuthoritativeShot` 确认命中敌方且实际扣血（`HealthRemoved > 0`）后调用，仅发送给射手拥有者客户端。
- 客户端实现必须检查 `IsLocallyControlled()` 与 `NM_DedicatedServer`；无 Pawn、非本地控制器或当前 Pawn 不是射手时不播放。
- 只触发本地 2D 音效 `HitConfirmSound` 与 HUD 命中标记，不修改生命、弹药、比分等权威状态；不向受害者或其他客户端广播。
- 去重与时效：每个成功击中敌方并实际扣血的一次权威射击调用一次；不缓存快照，迟加入、断线或切图不补发。

#### 调试命令（仅非 Shipping 构建）

`BattleTestFire [Count] [RoundIdOffset]`：`UFUNCTION(Exec)`，位于 **`ABattlePlayerController`**。

- 位置说明：`Exec` 必须放在 `PlayerController` 上，窗口控制台才会接收；`APawn`／`ACharacter` 不是控制台命令接收者（放在角色上只会回显命令名，不会执行）。
- 行为：先检查 `IsLocalController()`，再经 `GetPawn<ABattleCharacter>()` 取角色并调用 `ABattleCharacter::DebugTriggerFire(RoundIdOffset)`；`Count` 限制在 `1..32`。
- `ABattleCharacter::DebugTriggerFire(RoundIdOffset)` 生成递增 `ShotId`、取当前 `RoundId` 并叠加 `RoundIdOffset`（默认 `0`）、`ClientLifeId` 传 `0`，调用 `Server_Fire` 入口。传 `-1` 用于验证 `StaleRound`。
- 日志：全程使用 `LogTemp` 的 **`Warning`** 级别，确保控制台可见。关键日志点：
  - `TestFire: PC Called.`（PC 入口）
  - `DebugTriggerFire: Character called.`（角色入口）
  - `Server_Fire: Received on Server.`（服务器收到）
  - `Server_Fire: Fired! Ammo: N`（扣弹成功）
  - `fire rejected ... reason=...`（任一校验拒绝）
- 声明在头文件中无条件存在；实现由 `#if !UE_BUILD_SHIPPING` 包裹，Shipping 构建不提供函数体。
- 测试时须把焦点放在**客户端窗口**再按 `` ` ``／`~` 输入，命令只对本地客户端有意义。

### 7.3 服务端校验链

按顺序执行，任一失败即拒绝并返回，不扣弹、不广播：

| # | 校验 | 条件 | 拒绝原因码 |
| --- | --- | --- | --- |
| 1 | 权威归属 | `HasAuthority()` 且 `ABattlePlayerState`、`ABattleGameMode` 有效 | `NoAuthority` |
| 2 | RPC 级限流 | 距 `LastRpcServerTime` 小于 `MinRpcInterval`（默认 `0.05` 秒） | `RateLimited` |
| 3 | RoundId | `ClientRoundId == GameState.RoundId` | `StaleRound` |
| 4 | LifeId | **待 F06 接入后启用**；当前跳过 | — |
| 5 | 阶段 | `ABattleGameMode::CanAttack(PlayerState)` | `PhaseDenied` |
| 6 | 存活 | 读取 F06-01 的权威 `bIsAlive` | `Dead` |
| 7 | 武器可用 | `WeaponComponent` 与 `GetCurrentWeapon()` 有效 | `NoWeapon` |
| 8 | 换弹中 | `IsReloading()` 为真则拒绝 | `Reloading` |
| 9 | 弹药 | `GetMagazineAmmo() > 0` | `NoAmmo` |
| 10 | 射速 | `服务器世界时间 - LastFireServerTime >= FireInterval`（数据资产） | `RefireRate` |
| 11 | **冲刺互斥** | `bIsSprinting == true` 则拒绝（F04-04） | `Sprinting` |
| 12 | ShotId 去重 | `ShotId > LastAcceptedShotId`（同时拦截重复与乱序旧包） | `DuplicateShot` |
| 13 | 瞄准合理性 | `AimViewDir` 接近单位长度 | `BadAim` |
| 14 | 权威扣弹 | `ConsumeAmmo(1)`；失败按 `NoAmmo` 处理 | `NoAmmo` |

第 11 步放在射速之后、去重之前，**不消耗 ShotId 编号**；冲刺规则见[角色移动与行为限制](CharacterMovement.md)。

全部通过后依次执行 `RecordAcceptedShot(ShotId, ServerTime)` → `PerformAuthoritativeShot` → `Multicast_FireEffect`。

- 射速校验使用 `World->GetTimeSeconds()`（服务器世界时间），与比赛计时基准分离；依据[服务端设计](../Design/03-server.md#7-频率与运行预算)"输入限流与武器射速规则分别负责请求预算和玩法条件，不互相替代"。
- 拒绝日志使用 `Verbose` 级别，避免高频请求影响性能；不计入玩法统计。

### 7.3.1 验证拒绝上一局请求（StaleRound）

在 M2 地图重载（F08-05）完成前，使用调试命令强制推进回合，再发送携带旧 `RoundId` 的请求。

| 步骤 | 命令 / 操作 | 预期 |
| --- | --- | --- |
| 1 | `BattleTestFire 1` | 正常开火，日志 `Client RoundId: N (actual N, offset 0)` 与 `Server expected RoundId: N, got: N` |
| 2 | `BattleForceNewRound` | 服务器日志 `ForceAdvanceRound: RoundId N -> N+1, phase forced to InProgress.` |
| 3 | `BattleTestFire 1 -1` | 客户端提交 `RoundId = N`（实际 `N+1` 偏移 -1），服务器拒绝 `reason=StaleRound` |
| 4 | `BattleTestFire 1` | 恢复正常，日志 `Server expected RoundId: N+1, got: N+1` |

- `BattleTestFire` 的第二个参数 `RoundIdOffset` 默认 `0`；传 `-1` 即稳定复现"客户端仍持有上一局 RoundId"的请求，不依赖复制竞态。
- 该偏移仅用于调试验证，真实客户端始终从复制的 `ABattleGameState` 读取当前 RoundId。
- 同一 `StaleRound` 规则同样适用于换弹（`Server_Reload` 第 3 步）。
- 命令契约见[比赛状态](MatchState.md)第 5.1 节。

### 7.4 权威扣弹

`UBattleWeaponComponent::ConsumeAmmo(int32 Amount)`：

- 仅服务器可调用，非权威直接返回 `false`。
- `Amount <= 0` 或 `MagazineAmmo < Amount` 返回 `false` 且不做修改。
- 成功时仅减少 `MagazineAmmo`；不修改 `ReserveAmmo`，不触发换弹（属 F05-05）。
- 结果通过既有 `COND_OwnerOnly` 复制给拥有者。

### 7.5 新增的服务器状态（不复制）

| 成员 | 类型 | 位置 | 说明 |
| --- | --- | --- | --- |
| `LastRpcServerTime` | `double` | `ABattleCharacter` | RPC 限流时间戳 |
| `MinRpcInterval` | `float` | `ABattleCharacter` | 限流最小间隔，默认 `0.05` 秒 |
| `LastFireServerTime` | `double` | `UBattleWeaponComponent` | 最近一次被接受的开火时间 |
| `LastAcceptedShotId` | `int32` | `UBattleWeaponComponent` | 已接受的最大 ShotId，`-1` 表示本生命期未开火 |

`InitializeAmmo` 会同时调用 `ResetFireState()`，保证新生命期重新开始射速与去重记录。

### 7.6 `PerformAuthoritativeShot` 调用点

`ABattleCharacter::PerformAuthoritativeShot(int32 ShotId, const FVector& ViewOrigin, const FVector& ViewDir) -> bool`：

- `protected virtual`，完成扣弹后、广播表现前调用一次。敌方实际扣血时返回 `true`。
- F05-04 在此实现射线检测；**不修改 RPC 签名、不修改校验链**。详见第 8 节。

## 8. F05-04 射线命中与反馈

### 8.1 实现状态

- 已实现：服务器权威射线、命中解析、`FBattleShotResult` 参数准备、诊断日志；命中有效战斗角色时调用该角色的 F06 伤害入口，由 F06 做友军与保护过滤；命中确认经 `Client_NotifyHitConfirmed` 仅通知射手本地。
- 距离衰减、部位倍率待接入；命中确认已接入，待 PIE 验证。

### 8.2 射线参数

| 项 | 取值 | 说明 |
| --- | --- | --- |
| 起点 | 服务器第一人称相机位置；无相机时退化为角色位置 | **不采用客户端 `AimViewOrigin`**，依据[服务端设计](../Design/03-server.md#5-战斗校验)"射击起点由服务器构造，不能直接信任客户端任意坐标" |
| 方向 | 控制器 `GetControlRotation()`；无控制器时用角色朝向 | **不采用客户端 `AimViewDir`** |
| 终点 | `起点 + 方向 * MaxRange` | `MaxRange` 取自 `UBattleWeaponDefinition`，缺失时回退 `10000` cm |
| 通道 | `ECC_Visibility` | 服务器在 `ABattleCharacter::BeginPlay` 将角色胶囊的该通道响应设为 Block。场景仍按原 Visibility 响应遮挡，角色的 Camera 通道、对象类型和移动碰撞沿用原配置 |
| 忽略 | `AddIgnoredActor(this)` | 忽略射击者自身 |
| 查询参数 | `SCENE_QUERY_STAT(BattleAuthoritativeShot)` | 便于性能分析定位 |

客户端传入的 `AimViewOrigin`／`AimViewDir` 只在校验链第 12 步做合理性检查，**不参与命中判定**。

### 8.3 命中解析

| 命中对象 | 判定 | 处理 |
| --- | --- | --- |
| `ABattleCharacter`（其他玩家） | `Cast<ABattleCharacter>` 成功且非自身 | 填充 `FBattleShotResult`，记录日志并调用命中角色的 F06 伤害入口 |
| 非战斗 Actor（环境、道具） | 转换失败 | 只记日志，不产生伤害 |
| 无命中 | `!bBlockingHit` | 记日志"no hit" |

命中其他玩家时日志包含：`ShotId`、`RoundId`、受害者名、双方 `TeamId`、伤害值、命中点、骨骼名。

### 8.4 `FBattleShotResult`（定义于 `BattleTypes.h`）

跨 F05／F06 的通信契约，不复制、不持久化，只在服务器侧构造并传递。字段见[比赛状态](MatchState.md)类型章节或源码 `BattleTypes.h`：

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `ShotId` | `int32` | 射击序号，关联表现与日志 |
| `RoundId` | `int32` | 射击发生时的对局序号 |
| `Shooter` | `AActor*` | 射击者 |
| `Victim` | `TObjectPtr<ABattleCharacter>` | 被击中的战斗角色，未命中为 `nullptr` |
| `VictimLifeId` | `int32` | **待 F06 填充**，当前恒 `0` |
| `BaseDamage` | `float` | 数据资产基础伤害 |
| `FinalDamage` | `float` | 最终伤害，当前 = `BaseDamage` |
| `bBlockingHit` | `bool` | 是否命中可阻挡表面 |
| `HitLocation` | `FVector` | 命中点；未命中时为射线终点 |
| `HitBoneName` | `FName` | 命中骨骼名，[预留] 首版不区分倍率 |

### 8.5 F06 伤害入口调用

`PerformAuthoritativeShot` 确认 `Result.Victim` 有效后，通过 `Result.Victim->ApplyDamageEntry(Result)` 提交伤害。单次射线查询只处理首个阻挡命中，场景遮挡与落空均不提交玩家伤害。伤害入口契约见[生命与伤害](HealthAndDamage.md)。

友军过滤与重生保护判定已由 F06-02 提供。正式死亡事件以及伤害入口的 RoundId／LifeId 校验待后续实现。

### 8.6 反馈

`Multicast_FireEffect` 在权威伤害结算后选择[枪声](BattleAudio.md#开火)。命中敌方且实际扣血时，服务器经可靠 `Client_NotifyHitConfirmed` 只通知射手本地播放 `HitConfirmSound` 并显示 HUD 命中标记；受害者和其他客户端不接收。拥有者第一人称开火动画沿用本地输入流程。远端开火动画和枪口特效待接入，命中指示细节见[战斗 HUD](BattleHUD.md#11-f09-03-正式-battle-反馈)。

## 9. F05-05 换弹与中断

### 9.1 实现状态

- 已实现：`Server_Reload` 可靠 RPC、10 步校验链、服务端计时、弹药转移、中断接口 `InterruptReload`、`Multicast_ReloadEffect` 日志占位。
- **拥有者本地表现**：`Content/Script/Client/Characters/BP_BattleCharacter.lua` 的 `ReloadPressed` 由本地 `R` 键触发。通过本地弹药和换弹状态检查后，在 `ABP_FP_Weapon_Battle` 的 `Arms` 槽播放 `MM_Rifle_Reload` 动态 Montage，按动画长度与 `GetWeaponReloadDuration()` 的比值设置播放速率，随后提交 `Server_Reload`。弹药和换弹进度以服务器复制的状态为准。联机画面待验证。[客户端换弹设计](../Design/02-client.md#换弹与手雷)
- **未实现**：换弹音效、远端换弹动画。死亡触发的换弹中断已由 F05 侧补位实现（`HandleDeath` 调用 `InterruptReload("Death")`）；拥有者 HUD 进度已由 F09 接入，比赛阶段中断见第 9.5 节。

### 9.2 RPC 契约

#### `Server_Reload`（**可靠** Server RPC，定义于 `ABattleCharacter`）

| 参数 | 类型 | 含义与约束 |
| --- | --- | --- |
| `ClientRoundId` | `int32` | 客户端认为的当前 RoundId，须与 GameState 比对；来源约束同 7.2 节 |
| `ClientLifeId` | `int32` | **待 F06 接入后启用校验**，当前传 `0`、不校验 |
| `ReloadRequestId` | `int32` | 本生命期内递增的换弹请求编号，用于幂等去重；`< 0` 在校验函数中拒绝 |

- 可靠性：**可靠**（`Reliable`）。与开火不同，依据[服务端设计](../Design/03-server.md#4-操作请求与同步)"换弹、投掷请求：低频可靠 Server RPC"。
- 幂等：`ReloadRequestId <= LastAcceptedReloadId` 时**静默丢弃**，不记录拒绝日志；可靠 RPC 的重复投递属正常现象。
- 校验函数 `Server_Reload_Validate` 只拦截负数；返回 `false` 会断连。

#### `Multicast_ReloadEffect`（不可靠 NetMulticast）

| 参数 | 类型 | 含义 |
| --- | --- | --- |
| `ReloadRequestId` | `int32` | 客户端去重 |
| `bStarted` | `bool` | `true` = 开始，`false` = 完成或中断 |
| `ServerStartTime` | `double` | 开始时的服务器时间；完成／中断时为 `0` |

当前只输出日志。拥有者的第一人称动画由本地 `ReloadPressed` 触发，HUD 进度由拥有者复制状态驱动。

#### 调试命令（非 Shipping 构建）

`BattleTestReload`：位于 `ABattlePlayerController`，经 `GetPawn<ABattleCharacter>()->DebugTriggerReload()` 发送一次换弹请求，`ReloadRequestId` 按内存递增。

#### 客户端换弹输入（R 键）

`ABattleCharacter` 中实现，无需蓝图连线：

| 项 | 内容 |
| --- | --- |
| 输入动作字段 | `ReloadAction`（`UInputAction*`，`EditAnywhere`） |
| 资产路径 | `/Game/Input/Actions/IA_Reload`（需在编辑器创建） |
| 绑定 | `SetupPlayerInputComponent` 中 `Started` → `ABattleCharacter::Input_Reload()` |
| 映射 | 需在输入映射上下文中把 `IA_Reload` 绑定到 `R` 键 |

`Input_Reload` 行为：

1. 局部递增 `LocalReloadRequestIdCounter` 生成 `ReloadRequestId`，保证服务端幂等去重可通过。
2. 从复制的 `ABattleGameState` 读取 `RoundId`；未同步（`<= 0`）时记录日志并放弃，不发送无效请求。
3. 客户端调用 `Server_Reload(RoundId, 0, ReloadRequestId)`；服务器主机直接调用 `_Implementation`。

资产缺失时：`SetupPlayerInputComponent` 打印 `Warning` 并跳过绑定，不影响其他输入。

### 9.3 服务端校验链

| # | 校验 | 条件 | 拒绝原因码 |
| --- | --- | --- | --- |
| 1 | 权威归属 | `HasAuthority()` 且 `PlayerState`／`GameMode` 有效 | `NoAuthority` |
| 2 | 幂等去重 | `ReloadRequestId <= LastAcceptedReloadId` → **静默丢弃** | — |
| 3 | RoundId | `ClientRoundId == GameState.RoundId` | `StaleRound` |
| 4 | LifeId | **待 F06 启用**，当前跳过 | — |
| 5 | 阶段 | `ABattleGameMode::CanReload(PlayerState)` | `PhaseDenied` |
| 6 | 存活 | 读取 F06-01 的权威 `bIsAlive` | `Dead` |
| 7 | 武器可用 | `WeaponComponent` 与当前武器有效 | `NoWeapon` |
| 8 | 已在换弹 | `IsReloading()` 为真 | `AlreadyReloading` |
| 9 | 弹匣已满 | `MagazineAmmo >= MagazineSize` | `MagazineFull` |
| 10 | 备用弹药 | `ReserveAmmo <= 0` | `NoReserveAmmo` |

拒绝原因码在 7.3 节枚举基础上**追加** `AlreadyReloading`／`MagazineFull`／`NoReserveAmmo`，既有值未改动。

**不实现主动取消**：换弹中再次请求被 `AlreadyReloading` 拒绝；换弹只能自然完成或被外部中断。

### 9.4 计时与弹药转移

```text
校验通过
  → WeaponComponent->BeginReload(ServerTime)     // bIsReloading=true, ReloadStartServerTime
  → WeaponComponent->RecordAcceptedReload(id)
  → ReloadGeneration++，SetTimer(ReloadDuration)  // 时长取数据资产，最小 0.1 秒

计时到期 OnReloadCompleted(Generation)
  → Generation != ReloadGeneration 时丢弃（旧计时器）
  → NeededAmount = MagazineSize - MagazineAmmo
  → LoadAmount   = Min(NeededAmount, ReserveAmmo)
  → WeaponComponent->CompleteReload(LoadAmount)  // 转移并清零换弹状态
```

- 采用 `TimerManager` 而非 Tick，依据[服务端设计](../Design/03-server.md#7-频率与运行预算)"比赛计时采用服务器时间，不能依赖固定 Tick 次数累加"。
- 转移规则：**换满为止**；备弹不足时抽干备弹。首次换弹后基线为 `30 / 60`。

### 9.5 中断

`ABattleCharacter::InterruptReload(const FString& Reason)`，执行端：仅服务器。

- 递增 `ReloadGeneration` 使排队中的完成回调失效，并 `ClearTimer`。
- 调用 `WeaponComponent->CancelReload()`：清除换弹状态，**不转移任何弹药**（原子性）。
- 广播 `Multicast_ReloadEffect(..., bStarted=false, ...)`。

| 触发源 | 状态 |
| --- | --- |
| 角色 `EndPlay`（销毁、重生、切图） | **已实现** |
| 死亡 | **已实现（F05 侧补位）**：`HandleDeath()` 调用 `InterruptReload("Death")`；`Server_Reload` 与 `Input_Reload` 均校验 `bIsAlive`。F06-03 完整实现时可沿用该入口 |
| 比赛结束／阶段权限丢失 | **已实现**：`ABattleCharacter::HandlePhasePermissionLost` 调用 `InterruptReload("PhaseExit")`，见[角色移动与行为限制](CharacterMovement.md) |

#### 死亡中断的验证命令

`BattleTestKillSelf`（`ABattlePlayerController` 的 `Exec`，任意窗口可执行）：

1. Server 窗口直接调用 `Server_BattleTestKillSelf`。
2. Client 窗口经 Reliable Server RPC 转发。
3. 服务器侧 `ABattleCharacter::DebugKillSelf()` 将 `CurrentHealth` 置 0、`bIsAlive` 置 false，广播生命变化后调用 `HandleDeath()`。

推荐测试流程（单进程 PIE 即可）：按 R 开始换弹 → 控制台输入 `BattleTestKillSelf` → 观察 `reload interrupted RequestId=N reason=Death`，且 2 秒后弹药不恢复。

`DebugKillSelf` 在角色已死亡或非服务器时直接返回 false 并记录日志，不会重复触发死亡。

`BattleTestRevive`（`ABattlePlayerController` 的 `Exec`，任意窗口可执行）：把角色恢复为满血存活，**仅重置 `CurrentHealth` 与 `bIsAlive` 并广播**，不重置弹药与位置。用于死亡测试后继续其他测试，省去重开 PIE。

| 命令 | 目标状态 | 重置范围 |
| --- | --- | --- |
| `BattleTestKillSelf` | `CurrentHealth=0`、`bIsAlive=false`，触发 `HandleDeath` | 生命、存活位 |
| `BattleTestRevive` | `CurrentHealth=MaxHealth`、`bIsAlive=true` | 仅生命、存活位（不含弹药、位置） |

两者在目标状态已满足时直接返回并记录日志，不重复执行。

### 9.6 与开火的关系

- 开火校验链第 8 步已拦截 `IsReloading()`，**未修改开火链**。
- `UBattleWeaponComponent::ConsumeAmmo` 新增防御：换弹期间返回 `false`，保证绕过校验链的调用也不会扣弹。

### 9.7 M2 阶段的拒绝行为

开火（`Server_Fire` 第 5 步）调用 `ABattleGameMode::CanAttack`，换弹（`Server_Reload` 第 5 步）调用 `ABattleGameMode::CanReload`。两者当前都仅在 `InProgress` 阶段返回 `true`，因此 `Waiting`／`Countdown`／`Ended`／`Aborted`／`Resetting` 阶段的请求一律被拒绝，拒绝原因码为 `PhaseDenied`。

- 拒绝发生在弹药、射速、换弹状态等检查**之前**，不消耗弹药、不改变状态。
- 阶段权限矩阵收紧时（如 `InProgress → Ended`、`Waiting → Countdown`），`ABattleCharacter::HandlePhasePermissionLost` 会**主动中断进行中的换弹**，避免残留计时器在结算期间完成。
- 该行为已实现，不依赖 M2 阶段流转的细节；阶段流转本身由他人负责。

### 9.8 新增的服务器状态（不复制）

| 成员 | 类型 | 位置 | 说明 |
| --- | --- | --- | --- |
| `LastAcceptedReloadId` | `int32` | `UBattleWeaponComponent` | 已接受的最大换弹请求编号，`-1` 表示本生命期未换弹 |
| `ReloadGeneration` | `int32` | `ABattleCharacter` | 计时器代次，防旧计时器误触发 |
| `ReloadTimer` | `FTimerHandle` | `ABattleCharacter` | 换弹计时器 |
| `ActiveReloadRequestId` | `int32` | `ABattleCharacter` | 当前换弹请求编号，用于日志与 Multicast |

## 10. Lua 接入

M1／S3 阶段规则由 C++ 实现。Lua 规则接入点（开火、换弹、伤害决策）**未实现**，且需要先完成 Dedicated Server 上的 UnLua 运行验证，标注为**待验证**。

## 11. 未实现与待验证

| 项 | 状态 |
| --- | --- |
| 开火请求与本地预测（F05-02） | 已接入单发、按住连发、本地开火 Montage 与 `ShotId` 生成（见第 6.1 节）。UE 独立进程模拟输入确认逐发扣弹和松开停火，双客户端实际输入与画面待验证 |
| 权威开火校验与编号去重（F05-03） | **已实现**（见第 7 节）；LifeId 校验待 F06 |
| 服务器射线与命中解析（F05-04） | **已实现**（见第 8 节）；起点与方向均取服务器数据 |
| 伤害提交（F05-04 → F06） | 已调用伤害入口；当前调用对象为射击者，命中目标扣血待修正 |
| 友军过滤、距离衰减、部位倍率 | 未实现；属 F06-02 与玩法数值，F05 不重复实现 |
| 命中反馈 Multicast | 未实现；属 F09-03，依赖 F06 权威伤害结果 |
| `VictimLifeId` 填充 | 未实现；待 F06 提供 LifeId |
| 换弹开始／结束、弹药转移、中断（F05-05） | **已实现**（见第 9 节）；主动取消刻意不实现 |
| 换弹动画与音效 | 本地第一人称动画已接入，双客户端画面待验证。远端动画与音效待实现 |
| 拥有者 HUD 弹药与换弹进度 | **已实现代码接入**；2026-11-25 用户确认弹匣与备用弹药的双客户端 `COND_OwnerOnly` 隔离有效；换弹状态与进度、开火扣弹及换弹转移显示仍待分别验证 |
| 死亡触发的换弹中断 | 未实现；`InterruptReload` 已提供，待 F06 调用 |
| 阶段离开 `InProgress` 时的换弹中断 | **已实现**（见第 9.5 节）；联机行为待验证，正式结算流转待 M2 接入 |
| 存活校验（F06） | 开火已校验权威 `bIsAlive`；换弹仍使用存活占位 |
| `Multicast_FireEffect` 的实际表现 | 已接入轻／重枪声；远端动画与枪口特效待接入 |
| `Multicast_ReloadEffect` 的实际表现 | 当前仅日志，无换弹动作 |
| 武器 Actor 自身是否复制 | 默认 `BP_ShooterWeapon_Rifle` 已开启复制，客户端使用其第三人称网格读取左手握点。权威弹药由角色武器组件复制 |
| 数据资产实例 | 需在编辑器创建（C++ 类无默认资产） |
| 双端装备与弹药复制 | 部分验证：弹匣与备用弹药的双客户端拥有者隔离有效；装备表现及完整状态变化仍待验证 |
| Dedicated Server 上的装备与开火流程 | 待验证 |
| `BattleTestFire` 验证限流／去重／扣弹 | **已验证**（Development 构建，双端 PIE） |
| 射线命中日志与实际命中结果 | 待验证 |
| `BattleTestReload` 验证换弹、计时与弹药转移 | 待验证 |

## 12. 变更记录

| 日期 | 变更 | 接口影响 | 验证状态 |
| --- | --- | --- | --- |
| 2026-12-18 | 修复远端客户端入局时，复制武器先于持有者就绪导致的空指针访问。持有者到达后补做模型挂接和销毁事件绑定 | 对外契约不变，沿用引擎 `Owner` 复制及原有权威弹药、RPC 和武器蓝图接口 | Editor Development 构建及仓库检查通过。本机双进程 NullRHI 模式下，`open` 加入 `Lvl_FirstPerson`，服务端记录 `Join succeeded`，客户端在入局后 12 秒内未崩溃。双机热点、武器画面及重生待验证 |
| 2026-11-15 | 新建 F05-01：数据资产、武器组件、角色复制开启、出生装备与权威弹药初始化 | 新增 `UBattleWeaponDefinition`、`UBattleWeaponComponent`；`ABattleCharacter` 新增 `WeaponDefinition`／`WeaponComponent`／`EquipFromDefinition`；无 RPC | C++ 编译与仓库文本检查待执行；双端装备与弹药复制待验证 |
| 2026-11-15 | 新增 F05-03 权威开火：`Server_Fire` 不可靠 RPC、13 项校验链、权威扣弹、`Multicast_FireEffect` 占位、`PerformAuthoritativeShot` 空实现、`BattleTestFire` 调试命令 | 新增 `Server_Fire`／`Multicast_FireEffect`／`Server_Fire_Validate`；`ConsumeAmmo`／`RecordAcceptedShot`／`ResetFireState`；`ClientLifeId` 参数已固定但暂不校验 | C++ 编译与仓库文本检查待执行；限流、去重、扣弹待 `BattleTestFire` 验证 |
| 2026-12-03 | 将伤害提交给命中角色，服务器 Battle 胶囊阻挡 Visibility | `Victim` 的类型收窄为 `TObjectPtr<ABattleCharacter>`，RPC 签名及校验链沿用原约定 | UE 5.8.4 Editor 构建及双客户端 PIE 通过，运行结果见[生命与伤害](HealthAndDamage.md#6-变更记录) |
| 2026-12-03 | 换弹校验链第 6 步存活检查由占位改为读取 F06-01 的 `bIsAlive`，与开火链保持一致 | 无签名变化；换弹请求在角色死亡后同样以 `Dead` 拒绝 | UE 5.8.4 Editor 构建通过；双客户端 PIE 验证开火扣血、死亡后拒绝开火与换弹 |
| 2026-12-03 | F05-04 与 F06-01 联调完成并验收：服务器射线命中后经 `ApplyDamageEntry` 真实扣血，生命归零后死亡判定生效 | 无接口变化；`FBattleShotResult` 契约与 `ApplyDamageEntry` 签名沿用既有约定 | UE 5.8.4 Editor 构建及双客户端 PIE 通过；开火、扣血、死亡与拒绝路径均已观察 |
| 2026-12-03 | M2 F05-03 完善"拒绝上一局请求"验证：新增 `BattleForceNewRound` 强制推进回合，`BattleTestFire` 增加 `RoundIdOffset` 参数以稳定复现 `StaleRound` | `BattleTestFire(int32 Count = 1, int32 RoundIdOffset = 0)`；`DebugTriggerFire(int32 RoundIdOffset = 0)`；新增 `BattleForceNewRound`／`Server_BattleForceNewRound`。默认行为不变 | 待编译与 PIE 验证 |
| 2026-12-03 | 换弹校验链第 5 步改用独立的 `CanReload`（原复用 `CanAttack`） | 新增 `ABattleGameMode::CanReload`；当前取值与 `CanAttack` 相同，行为不变，但两套许可从此解耦 | 待编译验证 |
| 2026-12-06 | 新增 `BattleTestRevive` 调试命令，把角色恢复为满血存活，便于反复测试死亡逻辑 | 新增 `ABattlePlayerController::BattleTestRevive`（Exec）与 `Server_BattleTestRevive`（Reliable Server RPC）、`ABattleCharacter::DebugReviveSelf()`（仅服务器）。仅重置生命与存活位，不改弹药与位置。玩法契约不变 | 待编译与 PIE 验证 |
| 2026-12-06 | 新增 `BattleTestKillSelf` 调试命令，用于在单进程 PIE 下验证死亡触发的换弹中断 | 新增 `ABattlePlayerController::BattleTestKillSelf`（Exec）与 `Server_BattleTestKillSelf`（Reliable Server RPC）、`ABattleCharacter::DebugKillSelf()`（仅服务器）。玩法契约不变 | 待编译与 PIE 验证 |
| 2026-12-06 | 死亡断换弹：`HandleDeath` 中断换弹；`Server_Reload` 第 2 步与 `Input_Reload` 增加 `bIsAlive` 校验 | 换弹校验链新增存活前置检查；死亡后 RPC 与输入均以 `Dead` 拒绝或忽略 | 待编译与 PIE 验证 |
| 2026-12-06 | 新增客户端换弹输入：`ReloadAction` 字段、`SetupPlayerInputComponent` 绑定、`Input_Reload` 生成递增 `ReloadRequestId` | 新增 `ABattleCharacter::ReloadAction`、`Input_Reload`、`LocalReloadRequestIdCounter`；需在编辑器创建 `/Game/Input/Actions/IA_Reload` 并在 IMC 映射到 `R` | 待编译与 PIE 验证（需先创建资产与映射） |
| 2026-11-15 | 新增 F05-04 服务器权威射线与命中解析：`GetServerShotOrigin`／`GetServerShotDirection`、`ECC_Visibility` 单线检测、`FBattleShotResult` 参数准备、F06 伤害提交占位；`FBattleShotResult` 定义于 `BattleTypes.h` | 新增 `FBattleShotResult`（跨 F05／F06 契约，未复制）；`ABattleCharacter` 新增两个 protected 查询函数；`PerformAuthoritativeShot` 由空实现变为射线实现；RPC 签名与校验链不变 | C++ 编译与仓库文本检查待执行；命中日志待验证 |
| 2026-12-24 | 接入命中确认 `Client_NotifyHitConfirmed` 与服务端实际扣血判定；命中反馈文档补充 RPC 契约 | 新增 `ABattleCharacter::Client_NotifyHitConfirmed`（Reliable Client RPC，仅射手）；`PerformAuthoritativeShot` 在敌方实际扣血后调用；`ABattleCharacter` 本地 2D 播放音效，`ABattlePlayerController::UpdateBattleHUDHitConfirmed()` 仅刷新 HUD | 待编译与双端 PIE 验证 |
| 2026-11-15 | 新增 F05-05 换弹与中断：`Server_Reload` 可靠 RPC、10 项校验链、TimerManager 计时、换满为止的弹药转移、`InterruptReload`、`Multicast_ReloadEffect`、`BattleTestReload` 调试命令；`ConsumeAmmo` 增加换弹期防御 | 新增 `Server_Reload`／`Multicast_ReloadEffect`／`Server_Reload_Validate`／`InterruptReload`；组件新增 `BeginReload`／`CompleteReload`／`CancelReload`／`RecordAcceptedReload`／`GetLastAcceptedReloadId`；拒绝原因码追加三项；开火链未改动 | C++ 编译与仓库文本检查待执行；换弹与中断待 `BattleTestReload` 验证 |
| 2026-11-24 | F04-04 在开火校验链第 11 步新增冲刺互斥（射速后、去重前），拒绝码 `Sprinting`；校验链由 13 项扩为 14 项 | 新增拒绝原因 `Sprinting`；开火链新增一步，其余顺序不变；冲刺契约见 [CharacterMovement.md](CharacterMovement.md) | C++ 编译与仓库文本检查待执行；冲刺中开火拒绝待验证 |
| 2026-11-28 | M2 阶段清理：阶段离开 `InProgress` 时主动中断换弹；补文档说明开火与换弹在非 `InProgress` 阶段均以 `PhaseDenied` 拒绝 | 换弹中断新增触发源 `PhaseExit`；既有 RPC 签名与校验顺序不变 | C++ 编译与仓库文本检查待执行；阶段拒绝与中断待 `BattleTestPhase` 验证 |
| 2026-11-15 | 补充 `ClientRoundId` 来源约束：必须取自复制的 `ABattleGameState`，不得从 GameMode 读取 | 契约说明补充，无代码变更 | F05-03 双端验证通过（RoundId=1 双方一致、扣弹正常、Multicast 双端接收） |
| 2026-11-15 | `BattleTestFire` 从 `ABattleCharacter` 移到 `ABattlePlayerController`（Exec 需挂在 PC 上才能被控制台接收）；新增 `ABattleCharacter::DebugTriggerFire()`；拒绝日志由 `Verbose` 提升为 `Warning` | 新增 `ABattlePlayerController::BattleTestFire`、`ABattleCharacter::DebugTriggerFire`；移除 `ABattleCharacter::BattleTestFire` | 待编译与 PIE 验证 |
| 2026-11-17 | 将拥有者可见弹药与换弹复制状态接入正式 Battle HUD | 四个状态字段改为统一 RepNotify；新增 `OnWeaponStateChanged`、`ABattleCharacter::GetWeaponReloadDuration()`；不改变服务器写入权威和现有 RPC | UE 5.8 `Project_FPSEditor Win64 Development` 编译通过；双端 PIE 待验证 |
| 2026-11-25 | 补充拥有者可见弹药的双客户端隔离验证记录 | 对外契约不变 | 用户确认弹匣与备用弹药在双客户端之间保持 `COND_OwnerOnly` 隔离；换弹状态与进度、开火扣弹、换弹转移、装备表现和 Dedicated Server 路径不在本次验证范围内 |
| 2026-11-29 | 原生联调入口生成默认角色蓝图，使用其 `DA_Rifle` 出生装备配置，并修正第一人称骨骼网格 | 武器接口对外契约不变，出生装备由服务器角色的 `BeginPlay` 执行；`GetServerShotOrigin` 读取的摄像机恢复 `head` 挂接 | UE 5.8.3 Editor 编译通过；独立进程确认 `DA_Rifle` 配置与摄像机挂接；射击命中和联机复制待验证 |
| 2026-12-01 | 将拥有者第一人称换弹 Montage 的目标槽对齐到 `ABP_FP_Weapon_Battle` 的 `Arms` | 对外契约不变，`Server_Reload` 和权威弹药状态沿用现有流程 | 已核对蓝图资产中的 `SlotName`。UE 5.8.3 独立进程模拟 `R` 键，确认第一人称 Montage 已启动，权威弹匣补回一发且备用弹药减少一发。双客户端画面待验证 |
| 2026-12-02 | Battle 角色按住左键续发、松开停火，应用 `bFullAuto` 和 `FireInterval` | 本地开火增加松开入口和续发计时，对局内逐发提交原有 `Server_Fire`，服务端 RPC 与权威校验不变 | 仓库检查与 Lua 模拟通过。UE 5.8.3 独立进程模拟按住时权威弹匣从 30 发扣至 24 发，松开后保持 24 发。双客户端实际输入与画面待验证 |
| 2026-12-02 | 第三人称步枪左手通过 FABRIK 对齐 `GripPoint_002` | 默认步枪开启 Actor 复制。新增动画蓝图握点偏移配置，复用现有出生装备与 RPC | UE 5.8.3 隔离项目重新编译角色、步枪及第三人称动画蓝图通过，并确认默认偏移、步枪复制和握点。仓库检查通过，隔离版双客户端画面待验证 |
| 2026-12-02 | 保留第一人称握姿采样和步枪预览附件 | 对外契约不变。采样值用于角色蓝图调试，第三人称动画继续使用自身偏移配置 | 已核对资产中的采样字段、握点引用及预览附件，采样值与预览画面待验证 |

### 2026-12-02 对局菜单接入

F09-04 打开菜单时，拥有者的角色 Lua 清除连发定时器，并在菜单期间拒绝本地开火和换弹输入。关闭后须重新按下左键。已被服务端接受的换弹仍按原规则完成。对外契约不变，双客户端已验收（用户确认）。见[对局菜单与客户端退出](BattleMenu.md)。

### F06-03 本地攻击输入与表现清理

正常单发、连发回调、Lua 的 R 键换弹与 C++ `IA_Reload` 均通过 `ABattleCharacter::GetLocalCombatRoundId() -> int32` 查询本地权限。只有当前本地接管的存活 Pawn、菜单未阻塞、阶段为 `InProgress` 且已有正数 RoundId 时返回 RoundId，其余返回 `0`。死亡时清除连发计时器与当前连发轮次，停止第一人称开火与动态换弹 Montage。调试复活后下一次按键仍须通过原有武器条件。

2026-12-09 接入本地输入共用门控与死亡清理。服务端 RPC、校验、换弹中断和权威弹药转移规则不变。[触发与验证](HealthAndRespawn.md#f06-03-拥有者死亡处理)
