// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Project_FPSCharacter.h"
#include "ShooterWeaponHolder.h"
#include "BattleTypes.h"
#include "BattleCharacter.generated.h"

class ABattleGameState;
class AShooterWeapon;
class UAnimMontage;
class UBattleWeaponComponent;
class UBattleWeaponDefinition;
class UInputAction;
class UInputComponent;
class USoundAttenuation;
class USoundBase;
struct FBattleShotResult;

/**
 * 伤害决策结果。C++ 默认实现按玩法规则填充；
 * Lua 可覆写 DecideDamage 返回自定义结果。
 */
USTRUCT(BlueprintType)
struct FDamageDecision
{
	GENERATED_BODY()

	/** 是否允许本次伤害提交。false 时 ApplyDamageEntry 直接返回。 */
	UPROPERTY(BlueprintReadWrite, Category = "Battle|Health")
	bool bAllowDamage = true;

	/** 拒绝原因，仅用于日志诊断，不参与逻辑。 */
	UPROPERTY(BlueprintReadWrite, Category = "Battle|Health")
	FString RejectReason;
};

/** 死亡事件载荷，供 F08 计分 / F09 表现消费。 */
USTRUCT(BlueprintType)
struct FBattleDeathEvent
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Battle|Death")
	TObjectPtr<AActor> Victim = nullptr;

	/** 凶手，环境死亡/自杀时可为空。 */
	UPROPERTY(BlueprintReadOnly, Category = "Battle|Death")
	TObjectPtr<AActor> Killer = nullptr;

	/** 致死来源名称（如 "Rifle"）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Battle|Death")
	FName DamageSource = NAME_None;

	/** 死亡时所在回合。 */
	UPROPERTY(BlueprintReadOnly, Category = "Battle|Death")
	int32 RoundId = 0;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
	FOnBattleCharacterDied, const FBattleDeathEvent&, DeathEvent);

/**
 * 正式对战角色（F04／F05 的宿主）。
 *
 * 基类为 AProject_FPSCharacter，避免继承性模板角色的重生计时器、队伍字节与
 * 计分调用；武器持有能力通过 IShooterWeaponHolder 在本类实现。
 *
 * F05-01 实现：开启复制，出生时（仅服务器）按 UBattleWeaponDefinition 生成武器
 * 并提交权威初始弹药；弹药存于 UBattleWeaponComponent。开火（F05-03）、
 * 射线与伤害（F05-04）、换弹（F05-05）未实现。
 * F06-01 实现权威生命与存活状态；F06-03 客户端消费死亡状态。
 */
UCLASS(config = Game)
class PROJECT_FPS_API ABattleCharacter : public AProject_FPSCharacter, public IShooterWeaponHolder
{
	GENERATED_BODY()

public:

	/** Constructor */
	ABattleCharacter();

	/** End held local actions when the menu, phase or death removes input permission. */
	void ReleaseLocalBattleInput();

protected:

	/** 射击输入动作（复用 Content/Variant_Shooter/Input/Actions/IA_Shoot）。F05-03 绑定。 */
	UPROPERTY(EditAnywhere, Category = "Battle|Input")
	UInputAction* FireAction;

	/** 冲刺输入动作（复用 Content/Variant_Horror/Input/IA_Sprint）。F04-04 使用。 */
	UPROPERTY(EditAnywhere, Category = "Battle|Input")
	UInputAction* SprintAction;

	/** 换弹输入动作（/Game/Input/Actions/IA_Reload）。F05-05 使用，需在 IMC 中映射到 R 键。 */
	UPROPERTY(EditAnywhere, Category = "Battle|Input")
	UInputAction* ReloadAction;

	/** 出生装备的武器配置。为空时不发枪。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Battle|Weapon")
	TObjectPtr<UBattleWeaponDefinition> WeaponDefinition;

	UPROPERTY(EditDefaultsOnly, Category = "Battle|Audio")
	TObjectPtr<USoundBase> FootstepSound;

	/** 冲刺脚步声；为空时回退 FootstepSound 并略提高音量区分冲刺。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Battle|Audio")
	TObjectPtr<USoundBase> SprintFootstepSound;

	/** 起跳音效；为空时静默。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Battle|Audio")
	TObjectPtr<USoundBase> JumpSound;

	/** 落地音效；为空时静默。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Battle|Audio")
	TObjectPtr<USoundBase> LandSound;

	UPROPERTY(EditDefaultsOnly, Category = "Battle|Audio")
	TObjectPtr<USoundBase> DeathMoanSound;

	/** 受击音效（F06-01），仅拥有者本地 2D 播放。为空时静默。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Battle|Audio")
	TObjectPtr<USoundBase> DamagedSound;

	/** 命中确认音效（F05-04），仅在射手本地客户端播放。为空时静默。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Battle|Audio")
	TObjectPtr<USoundBase> HitConfirmSound;

	/** 武器组件：持有当前武器与权威弹药。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Battle|Weapon")
	TObjectPtr<UBattleWeaponComponent> WeaponComponent;

	/** 激活武器时写入的 AI 感知噪声标签，与模板 Player 标签语义一致。 */
	UPROPERTY(EditAnywhere, Category = "Battle|Weapon")
	FName WeaponNoiseOwnerTag = FName("Player");

public:

	//~Begin F04-04 冲刺与移动门控

	/**
	 * 冲刺状态。服务器权威写入，经属性复制同步到所有客户端（远端也需要表现）。
	 * 速度应用集中在 ApplySprintSpeed()，保证两端一致。
	 */
	UPROPERTY(ReplicatedUsing = OnRep_IsSprinting, BlueprintReadOnly, Category = "Battle|Movement")
	bool bIsSprinting = false;

	/**
	 * 客户端冲刺开关请求。低频开关事件，使用可靠 RPC，避免丢失导致状态卡死。
	 * 服务器会结合比赛阶段与角色状态决定是否接受。
	 */
	UFUNCTION(Server, Reliable)
	void Server_SetSprint(bool bWantsSprint);

	/** 返回是否处于冲刺状态。两端可读。 */
	UFUNCTION(BlueprintPure, Category = "Battle|Movement")
	bool IsSprinting() const { return bIsSprinting; }

protected:

	/** 正常行走速度。 */
	UPROPERTY(EditDefaultsOnly, Category = "Battle|Movement")
	float WalkSpeed = 300.0f;

	/** 冲刺速度。 */
	UPROPERTY(EditDefaultsOnly, Category = "Battle|Movement")
	float SprintSpeed = 600.0f;

	/** 按当前冲刺状态写入 MaxWalkSpeed。两端都在此唯一入口修改速度。 */
	void ApplySprintSpeed();

	/** 服务器依据比赛阶段更新移动能力。执行端：仅服务器。 */
	void UpdateMovementPermission();

	/** 比赛阶段变化回调，重新评估移动能力。 */
	UFUNCTION()
	void HandleMatchPhaseChanged(EBattleMatchPhase NewPhase);

	/** 冲刺状态客户端通知。 */
	UFUNCTION()
	void OnRep_IsSprinting();

	/** 已绑定的阶段变化 GameState，用于安全解绑。 */
	UPROPERTY(Transient)
	TObjectPtr<ABattleGameState> BoundGameState;

	/** 上一次已知的比赛阶段，用于识别“离开 InProgress”。 */
	EBattleMatchPhase LastKnownPhase = EBattleMatchPhase::None;

	/** 阶段权限丢失时执行清理：中断换弹、取消冲刺、禁用移动与输入。执行端：仅服务器权威部分。 */
	void HandlePhasePermissionLost(EBattleMatchPhase PreviousPhase, EBattleMatchPhase NewPhase);

	/** 返回该阶段是否允许移动或攻击，用于识别权限丢失。与 GameMode 权限矩阵保持一致。 */
	static bool PhaseAllowsMoveOrAttack(EBattleMatchPhase Phase);

	/** 依据当前阶段更新本端 Pawn 输入标志。执行端：服务器和本地拥有者。 */
	void UpdateInputPermission();

	/** 本地输入：按下冲刺键。 */
	void Input_StartSprint();

	/** 本地输入：松开冲刺键。 */
	void Input_StopSprint();

	UFUNCTION(BlueprintImplementableEvent, Category = "Battle|Input")
	void BP_ReleaseLocalBattleInput();

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	//~End F04-04

public:

	//~Begin F04-02 服务端移动同步与防作弊

	/** 冲刺请求被服务器拒绝时，通知拥有者客户端回滚本地预测。 */
	UFUNCTION(Client, Reliable)
	void Client_SetSprintRejected();

protected:

	/** 服务器每帧校验水平位移，超出理论上限时拉回上一次合法位置。 */
	virtual void Tick(float DeltaSeconds) override;

	/** 记录当前位置为合法基准。执行端：仅服务器。 */
	void RecordMovementBaseline();

	/** 是否已建立合法位置基准。 */
	bool bHasMovementBaseline = false;

public:

	/** 本地调试：由拥有者客户端向前瞬移，用于触发服务端拉回。实现仅在非 Shipping 构建提供。 */
	void DebugTeleport(float Distance);

protected:

	/** 上一次被认定合法的服务器位置。 */
	FVector LastKnownGoodLocation = FVector::ZeroVector;

	/** 水平位移容差（厘米），吸收浮点与碰撞推挤误差。 */
	UPROPERTY(EditDefaultsOnly, Category = "Battle|AntiCheat")
	float MovementToleranceCms = 10.0f;

	/** 允许速度相对角色最大速度的倍率容差（1.5 = 允许 50% 网络抖动余量）。 */
	UPROPERTY(EditDefaultsOnly, Category = "Battle|AntiCheat")
	float MovementSpeedToleranceRatio = 1.5f;

	/** 超出理论上限至少该距离才执行拉回校正，低于此值视为抖动并忽略。 */
	UPROPERTY(EditDefaultsOnly, Category = "Battle|AntiCheat")
	float MovementRevertExcessThresholdCms = 50.0f;

	/** 单帧 DeltaTime 上限，超过视为卡顿并跳过本帧校验。 */
	UPROPERTY(EditDefaultsOnly, Category = "Battle|AntiCheat")
	float MaxMovementCheckDeltaTime = 0.1f;

	/** 本地冲刺预测状态，仅客户端使用，不复制。 */
	bool bLocalSprintPredicted = false;

	/** 客户端上次提交的冲刺意图，用于避免重复发送 RPC。 */
	int32 LastSentSprintIntent = -1;

	//~End F04-02

protected:

	/** 出生装备：仅服务器按配置生成武器并初始化弹药。 */
	virtual void BeginPlay() override;

	/** 清理换弹计时器，避免角色销毁后旧计时器继续执行。 */
	virtual void EndPlay(EEndPlayReason::Type EndPlayReason) override;

	/** 绑定射击输入。F05-03 接入开火请求入口。 */
	virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;
	virtual void PawnClientRestart() override;
	virtual void DestroyPlayerInputComponent() override;
	virtual bool IsMoveInputIgnored() const override;
	virtual void DoJumpStart() override;

	/** 按当前配置生成并装备武器。执行端：仅服务器。 */
	void EquipFromDefinition();

	/** 返回出生装备使用的数据资产，可能为空。 */
	const UBattleWeaponDefinition* GetWeaponDefinition() const { return WeaponDefinition; }

public:

	//~Begin F06-01 生命与伤害F

	/**
	 * 统一伤害入口。
	 * 执行端：仅服务器。
	 * 负责存活校验、规则决策与权威扣血。
	 *
	 * @param ShotResult 由 F05-04 射线解析后构造的命中结果
	 * @return 本次提交实际扣除的生命值。
	 */
	UFUNCTION(BlueprintCallable, Category = "Battle|Health")
	float ApplyDamageEntry(const FBattleShotResult& ShotResult);

	/** 返回当前生命值（只读）。 */
	UFUNCTION(BlueprintPure, Category = "Battle|Health")
	float GetCurrentHealth() const { return CurrentHealth; }

	/** 最大生命值来自角色类默认配置。 */
	float GetMaxHealth() const { return MaxHealth; }

	/** 权威血量已写入或复制到本端。订阅方可重新读取当前生命值。 */
	FSimpleMulticastDelegate OnCurrentHealthChanged;

	/** 返回当前是否存活（只读）。 */
	UFUNCTION(BlueprintPure, Category = "Battle|Health")
	bool GetIsAlive() const { return bIsAlive; }

	/** Local input and UI gate. An initial health value of -1 is not death. */
	UFUNCTION(BlueprintPure, Category = "Battle|Health")
	bool IsBattleDead() const { return !bIsAlive || CurrentHealth == 0.0f; }

	/** Current round for normal local attack/reload input, or 0 when blocked. */
	UFUNCTION(BlueprintPure, Category = "Battle|Input")
	int32 GetLocalCombatRoundId() const;

	/** Local notification after the owning pawn enters or leaves the dead state. */
	FSimpleMulticastDelegate OnLocalDeathStateChanged;

	/** 死亡事件广播，F08 计分 / F09 表现监听。 */
	UPROPERTY(BlueprintAssignable, Category = "Battle|Death")
	FOnBattleCharacterDied OnBattleCharacterDied;

	UFUNCTION(BlueprintPure, Category = "Battle|Death")
	ABattleCharacter* GetLastKiller() const { return LastKiller; }

	UFUNCTION(BlueprintPure, Category = "Battle|Death")
	FName GetLastDamageSource() const { return LastDamageSource; }

	UFUNCTION(BlueprintPure, Category = "Battle|Life")
	FBattleLifeId GetLifeId() const { return LifeId; }

	/** 服务器在重生接管后设置生命期。 */
	void SetLifeId(const FBattleLifeId& InLifeId);
	//~End F06-01 生命与伤害

public:

	//~Begin F06-02 伤害规则

	/**
	 * 伤害规则决策钩子。执行端：仅服务器。
	 * 默认实现执行敌我过滤与重生保护判定（玩法设计 4/5 节）。
	 * Lua 侧可覆写以接入更复杂的规则；C++ 只消费返回结果并提交扣血。
	 *
	 * @param ShotResult 本次命中结果
	 * @return 是否允许提交伤害
	 */
	UFUNCTION(BlueprintNativeEvent, Category = "Battle|Health")
	FDamageDecision DecideDamage(const FBattleShotResult& ShotResult);
	virtual FDamageDecision DecideDamage_Implementation(const FBattleShotResult& ShotResult);

	/** 返回重生保护是否仍在生效。两端可读，供 F09 显示保护提示。 */
	UFUNCTION(BlueprintPure, Category = "Battle|Health")
	bool IsSpawnProtected() const;

	/** 结束重生保护。执行端：仅服务器。供 F06-05 主动攻击取消、阵亡、阶段退出调用。 */
	UFUNCTION(BlueprintCallable, Category = "Battle|Health")
	void EndSpawnProtection(const FString& Reason);

	/** 返回重生保护结束的服务器时间（秒）；<=0 表示未保护。 */
	UFUNCTION(BlueprintPure, Category = "Battle|Health")
	double GetSpawnProtectionEndTime() const { return SpawnProtectionEndTime; }

protected:

	/** 重生保护结束的服务器时间（秒）。<= 0 表示未设置或已失效。 */
	UPROPERTY(BlueprintReadOnly, Category = "Battle|Health")
	double SpawnProtectionEndTime = 0.0;

	/**
	 * 开始重生保护。执行端：仅服务器。
	 * F06-02 在角色出生时调用；F06-04 重生时复用；F06-05 负责主动攻击后取消。
	 */
	void BeginSpawnProtection();

	/** 重生保护时长（秒）。玩法设计第 5 节：1.5 秒。 */
	UPROPERTY(EditDefaultsOnly, Category = "Battle|Health")
	float SpawnProtectionDuration = 1.5f;

	//~End F06-02 伤害规则

public:

	//~Begin F05-03 权威开火

	/**
	 * 客户端开火请求。不可靠 Server RPC，仅由拥有者角色提交。
	 *
	 * @param ClientRoundId 客户端认为的当前 RoundId，服务器须与 GameState 比对。
	 * @param ClientLifeId  客户端认为的当前 LifeId。**待 F06 接入后启用校验**，
	 *                      当前客户端传 0 且服务器不校验，保留参数以固定签名。
	 * @param ShotId        本生命期内单调递增的射击序号，用于去重。
	 * @param AimViewOrigin 客户端视点起点，仅作合理性参考，不作为射线起点交由服务器查询。
	 * @param AimViewDir    客户端瞄准方向，用于限流与参数合理性校验。
	 */
	UFUNCTION(Server, Unreliable)
	void Server_Fire(int32 ClientRoundId, int32 ClientLifeId, int32 ShotId, FVector_NetQuantize AimViewOrigin, FVector_NetQuantizeNormal AimViewDir);

	/** Server_Fire 的参数合法性检查。返回 false 会断连接，因此只拦截明显非法值。 */
	bool Server_Fire_Validate(int32 ClientRoundId, int32 ClientLifeId, int32 ShotId, FVector_NetQuantize AimViewOrigin, FVector_NetQuantizeNormal AimViewDir);

	/** 权威射击与伤害结算完成后发送，相关客户端据此播放一次枪声。 */
	UFUNCTION(NetMulticast, Reliable)
	void Multicast_FireEffect(int32 RoundId, int32 LifeIndex, int32 ShotId,
		FVector_NetQuantize MuzzleLocation, bool bDamagedEnemy);

	/** 仅在射手本地客户端触发的命中确认，不向受害者或其他客户端广播。 */
	UFUNCTION(Client, Reliable)
	void Client_NotifyHitConfirmed();

	//~End F05-03

protected:

	/** 开火与换弹的拒绝原因，用于日志与后续诊断统计。既有值不得改动。 */
	enum class EFireRejectReason : uint8
	{
		None,
		NoAuthority,
		RateLimited,
		StaleRound,
		PhaseDenied,
		Dead,
		NoWeapon,
		Reloading,
		NoAmmo,
		RefireRate,
		DuplicateShot,
		BadAim,

		// F05-05 换弹新增
		AlreadyReloading,
		MagazineFull,
		NoReserveAmmo,

		// F04-04 冲刺互斥新增
		Sprinting,

		// F06-04 生命期校验新增
		StaleLife,
	};

	/** 返回拒绝原因的可读文本。 */
	static const TCHAR* GetFireRejectReasonText(EFireRejectReason Reason);

	/** 返回服务器世界时间（秒）。 */
	double GetServerTimeSeconds() const;

	/** 服务器执行射线检测和伤害提交，敌方实际扣血时返回 true。 */
	virtual bool PerformAuthoritativeShot(int32 ShotId, const FVector& ViewOrigin, const FVector& ViewDir);

private:

	UFUNCTION(NetMulticast, Reliable)
	void Multicast_DeathMoan(int32 RoundId, int32 LifeIndex, int32 DeathSequence,
		FVector_NetQuantize DeathLocation);

	bool IsCurrentAudioEvent(int32 RoundId, int32 LifeIndex) const;
	void PlayBattleSound(const USoundBase* Sound, const FVector& Location, float OwnerVolume, float RemoteVolume) const;
	void UpdateFootstepAudio();

	/** 受击音：仅在拥有者本地 2D 播放。PreviousHealth > NewHealth 时才触发。 */
	void PlayDamagedSoundIfNeeded(float PreviousHealth, float NewHealth);
	/** 非权威（客户端）路径：记录上次生命值并判断下降后播放受击音。 */
	void HandleClientHealthChanged(float NewHealth);

	/** 本地弹匣为空时播放干火音，带 0.15 秒本地冷却。 */
	UFUNCTION(BlueprintCallable, Category = "Battle|Audio")
	void PlayDryFireSound();

	UPROPERTY()
	TObjectPtr<USoundAttenuation> BattleAudioAttenuation;

	FDelegateHandle FootstepPoseHandle;
	int32 LastAudibleShotRound = 0;
	int32 LastAudibleShotLife = 0;
	int32 LastAudibleShotId = -1;
	int32 DeathAudioSequence = 0;
	int32 LastAudibleDeathSequence = 0;
	int32 LastReloadStartSoundRequestId = INDEX_NONE;
	int32 LastReloadEndSoundRequestId = INDEX_NONE;
	float LastLocalHealthValue = -1.0f;
	double LastDryFireSoundTime = -1.0;
	bool bLeftFootLifted = false;
	bool bRightFootLifted = false;
	bool bWasFalling = false;

protected:

	/** 返回服务器侧射线起点，不采用客户端坐标。 */
	FVector GetServerShotOrigin() const;

	/** 返回服务器侧射线方向，不采用客户端坐标。 */
	FVector GetServerShotDirection() const;

	/** RPC 级最小间隔（秒）。与玩法射速校验相互独立。 */
	UPROPERTY(EditDefaultsOnly, Category = "Battle|Fire")
	float MinRpcInterval = 0.05f;

	/** 最近一次处理开火 RPC 的服务器时间，用于请求限流。 */
	double LastRpcServerTime = -1.0;

protected:

	//~Begin F06-01 生命与伤害

	/** 当前生命值。-1 表示尚无权威快照，0 表示有效零血。 */
	UPROPERTY(ReplicatedUsing = OnRep_CurrentHealth, BlueprintReadOnly, Category = "Battle|Health")
	float CurrentHealth = -1.0f;

	/** 最大生命值。按设计 01-gameplay.md 设定为 100。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Battle|Health")
	float MaxHealth = 100.0f;

	/** 存活状态。服务器权威，供 F05 校验链（Server_Fire 第 6 步）及伤害入口使用。 */
	UPROPERTY(ReplicatedUsing = OnRep_IsAlive, BlueprintReadOnly, Category = "Battle|Health")
	bool bIsAlive = true;

	/** 当前生命期标识（服务器权威，复制给相关端）。 */
	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Battle|Life")
	FBattleLifeId LifeId;

	/** 权威死亡后中断换弹，并同步 Listen Server 本地角色。 */
	void HandleDeath();

	/** 客户端收到权威血量后通知本地订阅方。 */
	UFUNCTION()
	void OnRep_CurrentHealth();

	UFUNCTION()
	void OnRep_IsAlive();

	void RefreshLocalDeathState();
	bool bHandledLocalDeath = false;

	/** 最近一次有效致伤来源（挨打即更新，便于后续算助攻）。 */
	UPROPERTY(BlueprintReadOnly, Category = "Battle|Death")
	TObjectPtr<ABattleCharacter> LastKiller = nullptr;

	UPROPERTY(BlueprintReadOnly, Category = "Battle|Death")
	FName LastDamageSource = NAME_None;

	/** 死亡事件防重入守卫：按生命期只广播一次。 */
	bool bDeathEventBroadcasted = false;

	/** 停止角色能力（移动/输入/冲刺）。 */
	void DisableCharacterOnDeath();

	//~End F06-01 生命与伤害

public:

	//~Begin F05-05 换弹

	/**
	 * 客户端换弹请求。**可靠** Server RPC（低频请求），仅由拥有者角色提交。
	 *
	 * @param ClientRoundId     客户端认为的当前 RoundId，须与 GameState 比对。
	 * @param ClientLifeId      客户端认为的当前 LifeId。**待 F06 接入后启用校验**，当前传 0。
	 * @param ReloadRequestId   本生命期内递增的换弹请求编号，用于幂等去重。
	 */
	UFUNCTION(Server, Reliable)
	void Server_Reload(int32 ClientRoundId, int32 ClientLifeId, int32 ReloadRequestId);

	/** Server_Reload 的参数合法性检查。返回 false 会断连接，因此只拦截明显非法值。 */
	bool Server_Reload_Validate(int32 ClientRoundId, int32 ClientLifeId, int32 ReloadRequestId);

	/** 换弹状态变化的表现通知。本阶段仅记录日志，动画与进度属 F05-02／F09。 */
	UFUNCTION(NetMulticast, Unreliable)
	void Multicast_ReloadEffect(int32 ReloadRequestId, bool bStarted, double ServerStartTime);

	/**
	 * 中断换弹。执行端：仅服务器。
	 * 供 F06（死亡/重生）与比赛阶段结束等外部条件调用；中断不转移任何弹药。
	 */
	UFUNCTION(BlueprintCallable, Category = "Battle|Reload")
	void InterruptReload(const FString& Reason);

protected:

	/** 换弹完成回调。Generation 用于识别过期计时器。 */
	void OnReloadCompleted(int32 Generation);

	/** 换弹计时器。 */
	FTimerHandle ReloadTimer;

	/** 换弹计时器代次，每次开始或中断递增，防止旧计时器误触发。 */
	int32 ReloadGeneration = 0;

	/** 当前换弹请求编号，用于 Multicast 与日志关联。 */
	int32 ActiveReloadRequestId = -1;

	/** 本地换弹请求编号计数器，每次按下换弹键递增，保证服务端幂等去重可通过。 */
	int32 LocalReloadRequestIdCounter = 0;

protected:

	/** 本地输入：按下换弹键。生成递增请求编号并提交 Server_Reload。 */
	void Input_Reload();

public:

	/** 返回武器组件，始终有效。 */
	UFUNCTION(BlueprintPure, Category = "Battle|Weapon")
	UBattleWeaponComponent* GetWeaponComponent() const { return WeaponComponent; }

	/** 返回当前武器配置的换弹耗时；未配置武器时返回 0。 */
	UFUNCTION(BlueprintPure, Category = "Battle|Weapon")
	float GetWeaponReloadDuration() const;

public:

	/**
	 * 本地调试：由拥有者客户端触发一次开火请求，走完整 Server_Fire 校验链。
	 *
	 * 仅供 ABattlePlayerController::BattleTestFire 调用；实现仅在非 Shipping
	 * 构建中提供（见 BattleCharacter.cpp）。Shipping 构建中调用会链接失败。
	 */
	/** 本地调试：由拥有者客户端触发一次开火请求。RoundIdOffset 用于复现旧局请求。 */
	void DebugTriggerFire(int32 RoundIdOffset = 0);

	/** 本地调试：由拥有者客户端触发一次换弹请求，走完整 Server_Reload 校验链。 */
	void DebugTriggerReload();

	/**
	 * 调试用（仅服务器执行）：强制将本角色生命归零并进入死亡流程。
	 * 用于在单进程 PIE 下验证死亡相关清理（如换弹中断），无需真实对枪。
	 * @return 成功进入死亡流程返回 true；非服务器或角色已死亡返回 false。
	 */
	bool DebugKillSelf();

	/**
	 * 调试用（仅服务器执行）：将本角色恢复为满血存活。
	 * 仅重置生命值与存活位，不重置弹药与位置（重生调度属 F06-04）。
	 * @return 成功复活返回 true；非服务器或角色已存活返回 false。
	 */
	bool DebugReviveSelf();
private:

	/** 本地调试用的 ShotId 计数器。 */
	int32 DebugShotIdCounter = 1;

	/** 本地调试用的换弹请求编号计数器。 */
	int32 DebugReloadRequestIdCounter = 1;

public:

	//~Begin IShooterWeaponHolder interface
	// F05-01 实现 AttachWeaponMeshes／AddWeaponClass／OnWeaponActivated／OnWeaponDeactivated。
	// 其余接口按 TODO 标注由 F05-02/03/04 实现，签名与接口声明不得改动。

	/** 将武器的第一／第三人称网格挂接到本角色。 */
	virtual void AttachWeaponMeshes(AShooterWeapon* Weapon) override;

	/** TODO(S3-F05-02): 播放开火动画。 */
	virtual void PlayFiringMontage(UAnimMontage* Montage) override;

	/** TODO(S3-F05-02): 应用武器后坐力。 */
	virtual void AddWeaponRecoil(float Recoil) override;

	/** TODO(S3-F05-04): 用权威弹药刷新 Battle HUD。 */
	virtual void UpdateWeaponHUD(int32 CurrentAmmo, int32 MagazineSize) override;

	/** TODO(S3-F05-04): 返回服务器限定的瞄准位置，不信任客户端任意坐标。 */
	virtual FVector GetWeaponTargetLocation() override;

	/** 出生装备入口：由数据资产驱动生成并激活武器。执行端：仅服务器。 */
	virtual void AddWeaponClass(const TSubclassOf<AShooterWeapon>& WeaponClass) override;

	/** 记录当前武器并写入出生弹药。执行端：服务器写入弹药，两端记录引用。 */
	virtual void OnWeaponActivated(AShooterWeapon* Weapon) override;

	/** 停止当前武器的开火状态。 */
	virtual void OnWeaponDeactivated(AShooterWeapon* Weapon) override;

	/** TODO(S3-F05-03): 半自动冷却，允许再次开火。 */
	virtual void OnSemiWeaponRefire() override;

	//~End IShooterWeaponHolder interface
};
