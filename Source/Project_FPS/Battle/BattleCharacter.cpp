// Copyright Epic Games, Inc. All Rights Reserved.

#include "Battle/BattleCharacter.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Battle/BattleGameMode.h"
#include "Battle/BattleGameState.h"
#include "Battle/BattlePlayerController.h"
#include "Battle/BattlePlayerState.h"
#include "Battle/BattleTypes.h"
#include "Battle/Components/BattleWeaponComponent.h"
#include "Battle/Data/BattleWeaponDefinition.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "EnhancedInputComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "InputAction.h"
#include "Kismet/GameplayStatics.h"
#include "Net/UnrealNetwork.h"
#include "Project_FPS.h"
#include "ShooterWeapon.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"
#include "TimerManager.h"
#include "UObject/SoftObjectPtr.h"

namespace
{
	void UpdateBattleDeathPose(ABattleCharacter& Character, bool bIsDead)
	{
		if (Character.IsNetMode(NM_DedicatedServer))
		{
			return;
		}

		USkeletalMeshComponent* BodyMesh = Character.GetMesh();
		static const TSoftObjectPtr<UAnimSequence> DeathPose(
			FSoftObjectPath(TEXT("/Game/Characters/Mannequins/Anims/Death/MM_Death_Front_01.MM_Death_Front_01")));

		if (bIsDead && BodyMesh->GetAnimationMode() == EAnimationMode::AnimationBlueprint)
		{
			const USkeletalMesh* SkeletalMesh = BodyMesh->GetSkeletalMeshAsset();
			if (UAnimSequence* Sequence = DeathPose.LoadSynchronous();
				SkeletalMesh && Sequence && SkeletalMesh->GetSkeleton() == Sequence->GetSkeleton())
			{
				BodyMesh->PlayAnimation(Sequence, false);
			}
		}
		else if (!bIsDead)
		{
			const UAnimSingleNodeInstance* Instance = BodyMesh->GetSingleNodeInstance();
			const UAnimSequence* Sequence = DeathPose.Get();
			if (Instance && Sequence && Instance->GetAnimationAsset() == Sequence)
			{
				BodyMesh->SetAnimationMode(EAnimationMode::AnimationBlueprint);
			}
		}
	}
}

ABattleCharacter::ABattleCharacter()
{
	// 角色需要复制到客户端，武器与弹药状态随角色下发。
	bReplicates = true;

	// 武器组件：挂接到根组件，作为枪口与射线起点的稳定父节点。
	WeaponComponent = CreateDefaultSubobject<UBattleWeaponComponent>(TEXT("Battle Weapon"));
	WeaponComponent->SetupAttachment(RootComponent);

	BattleAudioAttenuation = CreateDefaultSubobject<USoundAttenuation>(TEXT("BattleAudioAttenuation"));
	BattleAudioAttenuation->Attenuation.AttenuationShapeExtents = FVector(250.0);
	BattleAudioAttenuation->Attenuation.FalloffDistance = 1600.0f;

	// 初始为正常行走速度。
	if (UCharacterMovementComponent* Movement = GetCharacterMovement())
	{
		Movement->MaxWalkSpeed = WalkSpeed;
	}

	// 网络更新频率显式化，便于调参和排查（此前全部使用引擎默认值）。
	// 使用 setter 以消除 C4996（直接赋值已标记废弃）。
	PrimaryActorTick.bCanEverTick = true;
	SetNetUpdateFrequency(100.0f);
	SetMinNetUpdateFrequency(30.0f);
	NetPriority = 3.0f;
}

void ABattleCharacter::BeginPlay()
{
	Super::BeginPlay();

	if (!IsNetMode(NM_DedicatedServer) && (FootstepSound || JumpSound || LandSound))
	{
		USkeletalMeshComponent* BodyMesh = GetMesh();
		// OwnerNoSee hides the mesh from the first-person camera, so visibility must not gate foot poses.
		BodyMesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
		FootstepPoseHandle = BodyMesh->RegisterOnBoneTransformsFinalizedDelegate(
			FOnBoneTransformsFinalizedMultiCast::FDelegate::CreateUObject(this, &ABattleCharacter::UpdateFootstepAudio));
	}

	// 订阅比赛阶段变化，阶段切换时重新评估移动能力（不依赖 Tick 轮询）。
	if (UWorld* World = GetWorld())
	{
		if (ABattleGameState* BattleGameState = World->GetGameState<ABattleGameState>())
		{
			BoundGameState = BattleGameState;
			BattleGameState->OnMatchPhaseChanged.AddDynamic(this, &ABattleCharacter::HandleMatchPhaseChanged);
		}
	}

	// 出生装备、初始移动许可与初始血量只在服务器执行；角色重建（重生）时会再次触发。
	if (HasAuthority())
	{
		// 权威射线使用角色胶囊命中，保留蓝图已有的相机和移动碰撞响应。
		GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);

		EquipFromDefinition();
		ApplySprintSpeed();
		UpdateMovementPermission();

		// 建立防作弊位移基准，避免出生首帧被误判为瞬移。
		RecordMovementBaseline();

		// F06-01: 权威生命期状态初始化
		CurrentHealth = MaxHealth;
		bIsAlive = true;

		// F06-04：初始化本生命期标识（首次出生 LifeIndex=1；重生后由 GameMode 覆盖）
		LifeId = FBattleLifeId();
		if (const ABattleGameState* BattleGameState = GetWorld() ? GetWorld()->GetGameState<ABattleGameState>() : nullptr)
		{
			LifeId.RoundId = BattleGameState->GetRoundIdentity().RoundId;
		}
		LifeId.LifeIndex = 1;

		// F06-02: 记录重生保护起点（玩法设计第 5 节：出生后 1.5 秒保护）
		BeginSpawnProtection();

		// F06-03：确保首次出生/重建时死亡守卫与致死来源为初始态
		bDeathEventBroadcasted = false;
		LastKiller = nullptr;
		LastDamageSource = NAME_None;

		// 合并队友新增：通知 UI 初始血量
		OnCurrentHealthChanged.Broadcast();
	}
}

void ABattleCharacter::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	// F06 生命
	DOREPLIFETIME(ABattleCharacter, CurrentHealth);
	DOREPLIFETIME(ABattleCharacter, bIsAlive);

	// F06-04 生命期
	DOREPLIFETIME(ABattleCharacter, LifeId);

	// F04 冲刺
	DOREPLIFETIME(ABattleCharacter, bIsSprinting);
}

void ABattleCharacter::OnRep_CurrentHealth()
{
	HandleClientHealthChanged(CurrentHealth);
	RefreshLocalDeathState();
	OnCurrentHealthChanged.Broadcast();
}

void ABattleCharacter::OnRep_IsAlive()
{
	RefreshLocalDeathState();
}

void ABattleCharacter::RefreshLocalDeathState()
{
	const bool bIsDead = IsBattleDead();
	UpdateBattleDeathPose(*this, bIsDead);

	const AController* OwningController = GetController();
	if (!IsLocallyControlled() || !OwningController || OwningController->GetPawn() != this)
	{
		return;
	}

	if (bHandledLocalDeath == bIsDead)
	{
		return;
	}

	bHandledLocalDeath = bIsDead;
	if (bIsDead)
	{
		ReleaseLocalBattleInput();
		GetCharacterMovement()->StopMovementImmediately();
	}
	OnLocalDeathStateChanged.Broadcast();
}

float ABattleCharacter::ApplyDamageEntry(const FBattleShotResult& ShotResult)
{
	// 1. 仅服务器执行
	if (!HasAuthority()) return 0.0f;

	// 2. 存活状态前置校验
	if (!bIsAlive || CurrentHealth <= 0.0f) return 0.0f;

	// 3. 规则决策：敌我过滤与重生保护。C++ 默认实现，Lua 可覆写。
	const FDamageDecision Decision = DecideDamage(ShotResult);
	if (!Decision.bAllowDamage)
	{
		UE_LOG(LogTemp, Warning, TEXT("[F06] %s damage rejected: %s"),
			*GetName(), *Decision.RejectReason);
		return 0.0f;
	}

	// F06-04：拒绝旧生命期的伤害结果（0 兼容旧调用）
	if (ShotResult.VictimLifeId != 0 && ShotResult.VictimLifeId != LifeId.LifeIndex)
	{
		UE_LOG(LogTemp, Warning, TEXT("[F06] %s rejected stale-life damage (shot life %d, current %d)."),
			*GetName(), ShotResult.VictimLifeId, LifeId.LifeIndex);
		return 0.0f;
	}

	// F06-03：记录致死来源（仅记录通过规则的有效伤害，不污染被拦截的伤害）
	LastKiller = Cast<ABattleCharacter>(ShotResult.Shooter);
	LastDamageSource = ShotResult.DamageSource;

	// 4. 权威扣血
	const float PreviousHealth = CurrentHealth;
	CurrentHealth = FMath::Clamp(CurrentHealth - ShotResult.FinalDamage, 0.0f, MaxHealth);
	const float HealthRemoved = FMath::Max(0.0f, PreviousHealth - CurrentHealth);

	UE_LOG(LogTemp, Warning, TEXT("[F06] %s took %.1f damage, HP: %.1f"), *GetName(), ShotResult.FinalDamage, CurrentHealth);

	// 5. 死亡触发
	if (CurrentHealth <= 0.0f)
	{
		bIsAlive = false;
		HandleDeath();
	}

	// Listen Server 本地角色不会收到自己的 RepNotify。
	if (CurrentHealth != PreviousHealth)
	{
		if (IsLocallyControlled() && (GetController() && GetController()->GetPawn() == this))
		{
			PlayDamagedSoundIfNeeded(PreviousHealth, CurrentHealth);
		}
		OnCurrentHealthChanged.Broadcast();
	}
	return HealthRemoved;
}

void ABattleCharacter::PlayDamagedSoundIfNeeded(float PreviousHealth, float NewHealth)
{
	// 仅在拥有者本地、非 Dedicated Server 时播放受击音，且必须是生命值实际下降。
	if (IsNetMode(NM_DedicatedServer) || !IsLocallyControlled() || !DamagedSound
		|| !(GetController() && GetController()->GetPawn() == this))
	{
		return;
	}
	if (PreviousHealth <= NewHealth || NewHealth < 0.0f)
	{
		return;
	}
	UGameplayStatics::PlaySound2D(this, DamagedSound, 1.0f);
}

void ABattleCharacter::HandleClientHealthChanged(float NewHealth)
{
	// 非权威端只在拥有者本地播放；首帧快照只记录不播放。
	if (!HasAuthority() && IsLocallyControlled() && LastLocalHealthValue >= 0.0f)
	{
		PlayDamagedSoundIfNeeded(LastLocalHealthValue, NewHealth);
	}
	LastLocalHealthValue = NewHealth;
}

FDamageDecision ABattleCharacter::DecideDamage_Implementation(const FBattleShotResult& ShotResult) {
	FDamageDecision Decision;

	// 1. 敌我过滤（玩法设计第 4 节：友军伤害关闭）
	//    Shooter 为空视为环境伤害，不做敌我过滤，由 F06 环境死亡规则处理。
	const ABattleCharacter* ShooterCharacter = Cast<ABattleCharacter>(ShotResult.Shooter);
	const ABattleCharacter* VictimCharacter = Cast<ABattleCharacter>(ShotResult.Victim);
	if (!VictimCharacter)
	{
		Decision.bAllowDamage = false;
		Decision.RejectReason = TEXT("NoVictim");
		return Decision;
	}

	if (ShooterCharacter && ShooterCharacter != VictimCharacter)
	{
		const ABattlePlayerState* ShooterPS = ShooterCharacter->GetPlayerState<ABattlePlayerState>();
		const ABattlePlayerState* VictimPS = VictimCharacter->GetPlayerState<ABattlePlayerState>();
		if (ShooterPS && VictimPS && ShooterPS->GetTeam() == VictimPS->GetTeam())
		{
			Decision.bAllowDamage = false;
			Decision.RejectReason = TEXT("FriendlyFire");
			return Decision;
		}
	}

	// 2. 重生保护（玩法设计第 5 节：保护期内不能受伤）
	if (IsSpawnProtected())
	{
		Decision.bAllowDamage = false;
		Decision.RejectReason = TEXT("SpawnProtected");
		return Decision;
	}

	return Decision;
}

bool ABattleCharacter::IsSpawnProtected() const
{
	if (SpawnProtectionEndTime <= 0.0)
	{
		return false;
	}

	const UWorld* World = GetWorld();
	const double Now = World ? static_cast<double>(World->GetTimeSeconds()) : 0.0;
	return Now < SpawnProtectionEndTime;
}

void ABattleCharacter::BeginSpawnProtection()
{
	if (!HasAuthority())
	{
		return;
	}

	const UWorld* World = GetWorld();
	const double Now = World ? static_cast<double>(World->GetTimeSeconds()) : 0.0;
	SpawnProtectionEndTime = Now + static_cast<double>(SpawnProtectionDuration);

	UE_LOG(LogTemp, Warning, TEXT("[F06] %s spawn protection begins (%.2fs)."),
		*GetName(), SpawnProtectionDuration);

	// F06-05：把保护截止同步到拥有者 Controller 快照，驱动 HUD 提示
	if (ABattlePlayerController* BattleController = Cast<ABattlePlayerController>(GetController()))
	{
		const ABattleGameState* BattleGameState = GetWorld() ? GetWorld()->GetGameState<ABattleGameState>() : nullptr;
		const int32 RoundId = BattleGameState ? BattleGameState->GetRoundIdentity().RoundId : 0;
		BattleController->SetProtectionSnapshot(RoundId, this, LifeId.LifeIndex, SpawnProtectionEndTime);
	}
}

void ABattleCharacter::EndSpawnProtection(const FString& Reason)
{
	if (!HasAuthority())
	{
		return;
	}

	if (SpawnProtectionEndTime <= 0.0)
	{
		return;
	}

	SpawnProtectionEndTime = 0.0;

	UE_LOG(LogTemp, Warning, TEXT("[F06] %s spawn protection ended: %s."),
		*GetName(), *Reason);

	if (ABattlePlayerController* BattleController = Cast<ABattlePlayerController>(GetController()))
	{
		BattleController->ClearProtectionSnapshot(Reason);
	}
}

void ABattleCharacter::HandleDeath()
{
	// 1. 防重入：按生命期只产生一次有效死亡事件
	if (bDeathEventBroadcasted)
	{
		return;
	}
	bDeathEventBroadcasted = true;
	const FVector DeathLocation = GetActorLocation();
	const ABattleGameState* BattleGameState = GetWorld() ? GetWorld()->GetGameState<ABattleGameState>() : nullptr;
	const int32 DeathRoundId = BattleGameState ? BattleGameState->GetRoundIdentity().RoundId : 0;
	if (HasAuthority() && DeathRoundId > 0)
	{
		Multicast_DeathMoan(DeathRoundId, LifeId.LifeIndex, ++DeathAudioSequence, DeathLocation);
	}

	// 2. 日志
	UE_LOG(LogTemp, Warning, TEXT("[F06] %s has died. Killer=%s Source=%s"),
		*GetName(),
		LastKiller ? *LastKiller->GetName() : TEXT("None"),
		*LastDamageSource.ToString());

	// 3. 停止角色能力
	DisableCharacterOnDeath();

	// F06-05：阵亡清除重生保护
	EndSpawnProtection(TEXT("Death"));

	// 4. 中断换弹（保留 F05-05 的原子性约束）
	InterruptReload(TEXT("Death"));

	// 5. 构造并广播死亡事件（F08 计分 / F09 表现）
	FBattleDeathEvent DeathEvent;
	DeathEvent.Victim = this;
	DeathEvent.Killer = LastKiller;
	DeathEvent.DamageSource = LastDamageSource;
	DeathEvent.RoundId = DeathRoundId;

	OnBattleCharacterDied.Broadcast(DeathEvent);

	// 6. 同步本地死亡表现（保留 F06-01 的本地状态刷新链）
	RefreshLocalDeathState();

	// F06-04：通知 GameMode 启动权威重生调度（3 秒 + 快照）
	if (HasAuthority())
	{
		if (ABattleGameMode* BattleGameMode = GetWorld() ? GetWorld()->GetAuthGameMode<ABattleGameMode>() : nullptr)
		{
			BattleGameMode->NotifyCharacterDied(this);
		}
	}
}

void ABattleCharacter::SetLifeId(const FBattleLifeId& InLifeId)
{
	if (HasAuthority())
	{
		LifeId = InLifeId;
		ForceNetUpdate();
	}
}

void ABattleCharacter::DisableCharacterOnDeath()
{
	// 1. 移动：服务器权威禁用；客户端由 RefreshLocalDeathState 停止移动
	if (UCharacterMovementComponent* Movement = GetCharacterMovement())
	{
		Movement->StopMovementImmediately();
		if (HasAuthority())
		{
			Movement->DisableMovement();
		}
	}

	// 2. 输入：仅本地拥有者有效，作为表现层配合
	if (APlayerController* OwningPlayerController = Cast<APlayerController>(GetController()))
	{
		DisableInput(OwningPlayerController);
	}

	// 3. 取消冲刺并复位速度
	bIsSprinting = false;
	bLocalSprintPredicted = false;
	LastSentSprintIntent = -1;
	ApplySprintSpeed();
}

void ABattleCharacter::PawnClientRestart()
{
	Super::PawnClientRestart();
	UpdateInputPermission();
	RefreshLocalDeathState();
}

void ABattleCharacter::DestroyPlayerInputComponent()
{
	if (InputComponent)
	{
		BP_ReleaseLocalBattleInput();
	}
	bHandledLocalDeath = false;
	Super::DestroyPlayerInputComponent();
}

void ABattleCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	// 输入动作未在角色蓝图配置时，在基类绑定前补齐默认资产。
	if (!MoveAction)
	{
		MoveAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/Actions/IA_Move.IA_Move"));
	}
	if (!LookAction)
	{
		LookAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/Actions/IA_Look.IA_Look"));
	}
	if (!MouseLookAction)
	{
		MouseLookAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/Actions/IA_MouseLook.IA_MouseLook"));
	}
	if (!JumpAction)
	{
		JumpAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/Actions/IA_Jump.IA_Jump"));
	}

	if (!MoveAction || !LookAction || !MouseLookAction || !JumpAction)
	{
		UE_LOG(LogProject_FPS, Error, TEXT("%s: failed to load default input actions from /Game/Input/Actions."), *GetName());
	}

	// 冲刺动作复用 Horror 模板资产，避免新增资产或蓝图配置。
	if (!SprintAction)
	{
		SprintAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Variant_Horror/Input/IA_Sprint.IA_Sprint"));
	}
	if (!SprintAction)
	{
		UE_LOG(LogProject_FPS, Warning, TEXT("%s: failed to load IA_Sprint; sprint input will not bind."), *GetName());
	}

	// 换弹动作需要在编辑器中新建 /Game/Input/Actions/IA_Reload 并在 IMC 中映射到 R 键。
	if (!ReloadAction)
	{
		ReloadAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/Actions/IA_Reload.IA_Reload"));
	}
	if (!ReloadAction)
	{
		UE_LOG(LogProject_FPS, Warning,
			TEXT("%s: failed to load IA_Reload; reload input will not bind. Create /Game/Input/Actions/IA_Reload and map it in the input context."),
			*GetName());
	}

	// 基类负责移动、观察与跳跃的绑定。
	Super::SetupPlayerInputComponent(PlayerInputComponent);

	// 冲刺绑定：按下/松开分别提交服务器请求。
	if (UEnhancedInputComponent* EnhancedInputComponent = Cast<UEnhancedInputComponent>(PlayerInputComponent))
	{
		if (IsValid(SprintAction))
		{
			EnhancedInputComponent->BindAction(SprintAction, ETriggerEvent::Started, this, &ABattleCharacter::Input_StartSprint);
			EnhancedInputComponent->BindAction(SprintAction, ETriggerEvent::Completed, this, &ABattleCharacter::Input_StopSprint);
		}

		// 换弹绑定：按下即提交一次换弹请求。
		if (IsValid(ReloadAction))
		{
			EnhancedInputComponent->BindAction(ReloadAction, ETriggerEvent::Started, this, &ABattleCharacter::Input_Reload);
		}
	}

	// 开火由 BP_BattleCharacter.lua 绑定，C++ 侧未绑定 FireAction。
}

void ABattleCharacter::EquipFromDefinition()
{
	if (!WeaponComponent)
	{
		UE_LOG(LogProject_FPS, Error, TEXT("%s: WeaponComponent is missing."), *GetName());
		return;
	}

	if (!WeaponDefinition)
	{
		UE_LOG(LogProject_FPS, Warning, TEXT("%s: no WeaponDefinition configured; no weapon equipped."), *GetName());
		return;
	}

	if (!WeaponDefinition->IsEquippable())
	{
		UE_LOG(LogProject_FPS, Error, TEXT("%s: WeaponDefinition %s has no WeaponClass."),
			*GetName(), *GetNameSafe(WeaponDefinition));
		return;
	}

	// 已有武器时不重复装备（重入保护）。
	if (IsValid(WeaponComponent->GetCurrentWeapon()))
	{
		return;
	}

	// 仅在服务器加载武器类；客户端表现引用按需加载。
	UClass* LoadedWeaponClass = WeaponDefinition->WeaponClass.LoadSynchronous();
	if (!LoadedWeaponClass)
	{
		UE_LOG(LogProject_FPS, Error, TEXT("%s: failed to load WeaponClass from %s."),
			*GetName(), *GetNameSafe(WeaponDefinition));
		return;
	}

	AddWeaponClass(LoadedWeaponClass);
}

void ABattleCharacter::AttachWeaponMeshes(AShooterWeapon* Weapon)
{
	if (!IsValid(Weapon))
	{
		return;
	}

	const UBattleWeaponDefinition* Definition = GetWeaponDefinition();

	const FName FirstPersonSocket = Definition ? Definition->FirstPersonWeaponSocket : FName("HandGrip_R");
	const FName ThirdPersonSocket = Definition ? Definition->ThirdPersonWeaponSocket : FName("HandGrip_R");

	const FAttachmentTransformRules AttachmentRule(EAttachmentRule::SnapToTarget, false);

	// 武器 Actor 挂到武器组件，保持相对武器组件的稳定变换；
	// 组件缺失时退化挂到角色本身，避免空指针。
	if (WeaponComponent)
	{
		Weapon->AttachToComponent(WeaponComponent, AttachmentRule);
	}
	else
	{
		Weapon->AttachToActor(this, AttachmentRule);
	}

	// 第一人称武器网格只对拥有者可见；第三人称网格对他人可见。
	Weapon->GetFirstPersonMesh()->AttachToComponent(GetFirstPersonMesh(), AttachmentRule, FirstPersonSocket);
	Weapon->GetThirdPersonMesh()->AttachToComponent(GetMesh(), AttachmentRule, ThirdPersonSocket);

	// 此处不记录 CurrentWeapon：武器 BeginPlay 早于角色 AddWeaponClass 的激活步骤，
	// 引用统一由 AddWeaponClass 与 OnWeaponActivated 提交。
}

void ABattleCharacter::PlayFiringMontage(UAnimMontage* Montage)
{
	// TODO(S3-F05-02): 播放武器的开火蒙太奇。
}

void ABattleCharacter::AddWeaponRecoil(float Recoil)
{
	// TODO(S3-F05-02): 将后坐力作为俯仰输入作用于控制器。
}

void ABattleCharacter::UpdateWeaponHUD(int32 CurrentAmmo, int32 MagazineSize)
{
	// 正式 HUD 从 UBattleWeaponComponent 的拥有者复制状态刷新；模板武器回调
	// 不含备用弹药，不能作为正式战斗弹药真值。
	(void)CurrentAmmo;
	(void)MagazineSize;
}

float ABattleCharacter::GetWeaponReloadDuration() const
{
	return WeaponDefinition ? FMath::Max(0.1f, WeaponDefinition->ReloadDuration) : 0.0f;
}

FVector ABattleCharacter::GetWeaponTargetLocation()
{
	// TODO(S3-F05-04): 由服务器用角色／视点数据构造有界射线终点。
	return FVector::ZeroVector;
}

void ABattleCharacter::AddWeaponClass(const TSubclassOf<AShooterWeapon>& WeaponClass)
{
	// 武器生成属于服务器权威行为，客户端不得自行授予武器。
	if (!HasAuthority())
	{
		UE_LOG(LogProject_FPS, Warning, TEXT("%s: AddWeaponClass ignored on non-authority."), *GetName());
		return;
	}

	if (!WeaponClass || !WeaponComponent)
	{
		return;
	}

	// 单武器：已有武器时先停用并清理引用，再按新类装备（M1 不维护多武器列表）。
	if (AShooterWeapon* ExistingWeapon = WeaponComponent->GetCurrentWeapon())
	{
		ExistingWeapon->DeactivateWeapon();
		WeaponComponent->SetCurrentWeapon(nullptr);
	}

	FActorSpawnParameters SpawnParams;
	SpawnParams.Owner = this;
	SpawnParams.Instigator = this;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	SpawnParams.TransformScaleMethod = ESpawnActorScaleMethod::MultiplyWithRoot;

	AShooterWeapon* SpawnedWeapon = GetWorld()->SpawnActor<AShooterWeapon>(WeaponClass, GetActorTransform(), SpawnParams);
	if (!SpawnedWeapon)
	{
		UE_LOG(LogProject_FPS, Error, TEXT("%s: failed to spawn weapon %s."), *GetName(), *GetNameSafe(WeaponClass));
		return;
	}

	// 注意：SpawnActor 已同步执行武器 BeginPlay，AttachWeaponMeshes 与
	// WeaponOwner 解析均发生在该阶段；此处再激活并记录到组件。
	WeaponComponent->SetCurrentWeapon(SpawnedWeapon);
	SpawnedWeapon->ActivateWeapon(WeaponNoiseOwnerTag);
}

void ABattleCharacter::OnWeaponActivated(AShooterWeapon* Weapon)
{
	if (!Weapon || !WeaponComponent)
	{
		return;
	}

	WeaponComponent->SetCurrentWeapon(Weapon);

	// 服务器按数据资产写入权威弹药；客户端只等待复制。
	if (HasAuthority())
	{
		if (const UBattleWeaponDefinition* Definition = GetWeaponDefinition())
		{
			WeaponComponent->InitializeAmmo(Definition->MagazineSize, Definition->InitialReserveAmmo);
		}
	}
}

void ABattleCharacter::OnWeaponDeactivated(AShooterWeapon* Weapon)
{
	(void)Weapon;

	// 停用时不重置弹药：弹药属于生命期状态，由重生时重新初始化。
}

void ABattleCharacter::OnSemiWeaponRefire()
{
	// TODO(S3-F05-03): 通知武器冷却结束，可再次接受开火请求。
}

//~End IShooterWeaponHolder interface

//~Begin F05-03 权威开火

const TCHAR* ABattleCharacter::GetFireRejectReasonText(EFireRejectReason Reason)
{
	switch (Reason)
	{
	case EFireRejectReason::None:          return TEXT("None");
	case EFireRejectReason::NoAuthority:   return TEXT("NoAuthority");
	case EFireRejectReason::RateLimited:   return TEXT("RateLimited");
	case EFireRejectReason::StaleRound:    return TEXT("StaleRound");
	case EFireRejectReason::PhaseDenied:   return TEXT("PhaseDenied");
	case EFireRejectReason::Dead:          return TEXT("Dead");
	case EFireRejectReason::NoWeapon:      return TEXT("NoWeapon");
	case EFireRejectReason::Reloading:     return TEXT("Reloading");
	case EFireRejectReason::NoAmmo:        return TEXT("NoAmmo");
	case EFireRejectReason::RefireRate:    return TEXT("RefireRate");
	case EFireRejectReason::DuplicateShot: return TEXT("DuplicateShot");
	case EFireRejectReason::BadAim:        return TEXT("BadAim");
	case EFireRejectReason::AlreadyReloading: return TEXT("AlreadyReloading");
	case EFireRejectReason::MagazineFull:     return TEXT("MagazineFull");
	case EFireRejectReason::NoReserveAmmo:    return TEXT("NoReserveAmmo");
	case EFireRejectReason::Sprinting:        return TEXT("Sprinting");
	case EFireRejectReason::StaleLife:     return TEXT("StaleLife");
	default:                               return TEXT("Unknown");
	}
}

double ABattleCharacter::GetServerTimeSeconds() const
{
	const UWorld* World = GetWorld();
	return World ? static_cast<double>(World->GetTimeSeconds()) : 0.0;
}

bool ABattleCharacter::Server_Fire_Validate(
	int32 ClientRoundId, int32 ClientLifeId, int32 ShotId,
	FVector_NetQuantize AimViewOrigin, FVector_NetQuantizeNormal AimViewDir)
{
	// 只拦截将导致服务器异常或明显非法的值；返回 false 会断开连接。
	if (ClientRoundId < 0 || ClientLifeId < 0 || ShotId < 0)
	{
		return false;
	}

	if (AimViewOrigin.ContainsNaN() || AimViewDir.ContainsNaN())
	{
		return false;
	}

	// 世界坐标过大视为非法输入（1e7 cm 量级）。
	constexpr float MaxCoordinateSquared = 1.0e14f;
	return AimViewOrigin.SizeSquared() < MaxCoordinateSquared;
}

void ABattleCharacter::Server_Fire_Implementation(
	int32 ClientRoundId, int32 ClientLifeId, int32 ShotId,
	FVector_NetQuantize AimViewOrigin, FVector_NetQuantizeNormal AimViewDir)
{
	UE_LOG(LogTemp, Warning, TEXT("Server_Fire: Received on Server. ShotId=%d RoundId=%d LifeId=%d Authority=%s"),
		ShotId, ClientRoundId, ClientLifeId, HasAuthority() ? TEXT("yes") : TEXT("no"));

	const auto Reject = [this, ShotId](EFireRejectReason Reason)
	{
		UE_LOG(LogTemp, Warning, TEXT("%s: fire rejected ShotId=%d reason=%s"),
			*GetName(), ShotId, GetFireRejectReasonText(Reason));
	};

	// 1. 权威归属：只处理服务器侧。
	if (!HasAuthority())
	{
		Reject(EFireRejectReason::NoAuthority);
		return;
	}

	ABattlePlayerState* BattlePlayerState = GetPlayerState<ABattlePlayerState>();
	ABattleGameMode* BattleGameMode = GetWorld() ? GetWorld()->GetAuthGameMode<ABattleGameMode>() : nullptr;
	if (!BattlePlayerState || !BattleGameMode)
	{
		Reject(EFireRejectReason::NoAuthority);
		return;
	}

	// 2. RPC 级限流：与玩法射速校验相互独立，先削减请求预算。
	const double ServerTime = GetServerTimeSeconds();
	if (LastRpcServerTime >= 0.0 && (ServerTime - LastRpcServerTime) < MinRpcInterval)
	{
		Reject(EFireRejectReason::RateLimited);
		return;
	}
	LastRpcServerTime = ServerTime;

	// 3. RoundId 校验：拒绝属于旧局的请求。
	const FBattleRoundIdentity RoundIdentity = BattleGameMode->GetRoundIdentity();
	UE_LOG(LogTemp, Warning, TEXT("Server expected RoundId: %d, got: %d"), RoundIdentity.RoundId, ClientRoundId);
	if (ClientRoundId != RoundIdentity.RoundId)
	{
		Reject(EFireRejectReason::StaleRound);
		return;
	}

	// 4. LifeId 校验：拒绝旧生命期请求（F06-04）。
	if (ClientLifeId != LifeId.LifeIndex)
	{
		Reject(EFireRejectReason::StaleLife);
		return;
	}

	// 5. 阶段校验：复用 GameMode 的阶段许可。
	if (!BattleGameMode->CanAttack(BattlePlayerState))
	{
		Reject(EFireRejectReason::PhaseDenied);
		return;
	}

	// 6. 存活校验：读取 F06 提供的权威状态。
	if (!bIsAlive)
	{
		Reject(EFireRejectReason::Dead);
		return;
	}

	// 7. 武器可用校验。
	if (!WeaponComponent || !IsValid(WeaponComponent->GetCurrentWeapon()))
	{
		Reject(EFireRejectReason::NoWeapon);
		return;
	}

	// 8. 换弹中禁止开火。字段由 F05-05 写入，当前恒为 false。
	if (WeaponComponent->IsReloading())
	{
		Reject(EFireRejectReason::Reloading);
		return;
	}

	// 9. 弹药校验。
	if (WeaponComponent->GetMagazineAmmo() <= 0)
	{
		Reject(EFireRejectReason::NoAmmo);
		return;
	}

	// 10. 射速校验：使用数据资产的射击间隔与服务器世界时间。
	const UBattleWeaponDefinition* Definition = GetWeaponDefinition();
	const double FireInterval = Definition ? static_cast<double>(Definition->FireInterval) : 0.0;
	const double LastFireTime = WeaponComponent->GetLastFireServerTime();
	if (FireInterval > 0.0 && LastFireTime >= 0.0 && (ServerTime - LastFireTime) < FireInterval)
	{
		Reject(EFireRejectReason::RefireRate);
		return;
	}

	// 11. 冲刺互斥：冲刺中拒绝开火（M1 取舍：玩家须先松开冲刺键）。
	//     放在射速之后、ShotId 去重之前，避免无效请求占用去重编号。
	if (bIsSprinting)
	{
		Reject(EFireRejectReason::Sprinting);
		return;
	}

	// 12. ShotId 去重：只接受严格递增的编号，拦截重复与乱序旧包。
	if (ShotId <= WeaponComponent->GetLastAcceptedShotId())
	{
		Reject(EFireRejectReason::DuplicateShot);
		return;
	}

	// 13. 瞄准参数合理性：方向必须接近单位长度（容差 0.01）。
	if (!FMath::IsNearlyEqual(AimViewDir.SizeSquared(), 1.0, 0.01))
	{
		Reject(EFireRejectReason::BadAim);
		return;
	}

	// 14. 权威扣弹。失败说明状态在期间被改变，按无弹药处理。
	if (!WeaponComponent->ConsumeAmmo(1))
	{
		Reject(EFireRejectReason::NoAmmo);
		return;
	}

	// 15. 记录开火状态。
	WeaponComponent->RecordAcceptedShot(ShotId, ServerTime);

	UE_LOG(LogTemp, Warning, TEXT("Server_Fire: Fired! Ammo: %d"), WeaponComponent->GetMagazineAmmo());

	// F06-05：主动开火立即取消重生保护
	EndSpawnProtection(TEXT("Attack"));

	const AShooterWeapon* Weapon = WeaponComponent->GetCurrentWeapon();
	USkeletalMeshComponent* WorldWeaponMesh = Weapon->GetThirdPersonMesh();
	const FVector MuzzleLocation = WorldWeaponMesh->GetSocketLocation(Weapon->GetMuzzleSocketName());
	const bool bDamagedEnemy = PerformAuthoritativeShot(ShotId, AimViewOrigin, AimViewDir);
	Multicast_FireEffect(ClientRoundId, ClientLifeId, ShotId, MuzzleLocation, bDamagedEnemy);
}

bool ABattleCharacter::IsCurrentAudioEvent(int32 RoundId, int32 LifeIndex) const
{
	const ABattleGameState* BattleGameState = GetWorld() ? GetWorld()->GetGameState<ABattleGameState>() : nullptr;
	return !IsNetMode(NM_DedicatedServer) && !IsActorBeingDestroyed()
		&& BattleGameState && RoundId > 0 && BattleGameState->GetRoundIdentity().RoundId == RoundId
		&& LifeIndex > 0 && LifeId.LifeIndex == LifeIndex
		&& (!IsLocallyControlled() || (GetController() && GetController()->GetPawn() == this));
}

void ABattleCharacter::PlayBattleSound(const USoundBase* Sound, const FVector& Location, float OwnerVolume, float RemoteVolume) const
{
	if (!Sound)
	{
		return;
	}

	if (IsLocallyControlled() && OwnerVolume > 0.0f)
	{
		UGameplayStatics::PlaySound2D(this, const_cast<USoundBase*>(Sound), OwnerVolume);
		return;
	}

	// World sounds keep their captured position and are independent of this Pawn's lifetime.
	UGameplayStatics::PlaySoundAtLocation(this, const_cast<USoundBase*>(Sound), Location, RemoteVolume, 1.0f, 0.0f, BattleAudioAttenuation);
}

void ABattleCharacter::Multicast_FireEffect_Implementation(int32 RoundId, int32 LifeIndex, int32 ShotId,
	FVector_NetQuantize MuzzleLocation, bool bDamagedEnemy)
{
	if (!IsCurrentAudioEvent(RoundId, LifeIndex))
	{
		return;
	}
	if (LastAudibleShotRound == RoundId && LastAudibleShotLife == LifeIndex && ShotId <= LastAudibleShotId)
	{
		return;
	}
	LastAudibleShotRound = RoundId;
	LastAudibleShotLife = LifeIndex;
	LastAudibleShotId = ShotId;

	if (const UBattleWeaponDefinition* Definition = GetWeaponDefinition())
	{
		PlayBattleSound(bDamagedEnemy ? Definition->HeavyShotSound.Get() : Definition->LightShotSound.Get(),
			MuzzleLocation, 0.75f, 0.9f);
	}
	UE_LOG(LogProject_FPS, Verbose, TEXT("%s: fire audio Round=%d Life=%d Shot=%d Heavy=%d"),
		*GetName(), RoundId, LifeIndex, ShotId, bDamagedEnemy);
}

void ABattleCharacter::Multicast_DeathMoan_Implementation(int32 RoundId, int32 LifeIndex, int32 DeathSequence,
	FVector_NetQuantize DeathLocation)
{
	if (IsCurrentAudioEvent(RoundId, LifeIndex) && DeathSequence > LastAudibleDeathSequence)
	{
		LastAudibleDeathSequence = DeathSequence;
		PlayBattleSound(DeathMoanSound, DeathLocation, 0.8f, 1.0f);
		UE_LOG(LogProject_FPS, Verbose, TEXT("%s: death audio Round=%d Life=%d Sequence=%d"),
			*GetName(), RoundId, LifeIndex, DeathSequence);
	}
}

void ABattleCharacter::UpdateFootstepAudio()
{
	const UCharacterMovementComponent* Movement = GetCharacterMovement();
	const ABattleGameState* BattleGameState = GetWorld() ? GetWorld()->GetGameState<ABattleGameState>() : nullptr;
	const bool bCanPlayMovementAudio = !IsBattleDead() && Movement
		&& BattleGameState && PhaseAllowsMoveOrAttack(BattleGameState->GetMatchPhase());

	// Jump and land edges follow the replicated falling state, so owner and proxies
	// share one path without an RPC. Suppressed while dead, in a blocked phase, or
	// before the GameState is available.
	const bool bIsFalling = Movement && Movement->IsFalling();
	if (bCanPlayMovementAudio)
	{
		if (bIsFalling && !bWasFalling)
		{
			const FVector Location = GetActorLocation();
			if (JumpSound)
			{
				PlayBattleSound(JumpSound, Location, 0.55f, 0.7f);
				UE_LOG(LogProject_FPS, VeryVerbose, TEXT("%s: jump at %s"), *GetName(), *Location.ToString());
			}
		}
		else if (!bIsFalling && bWasFalling)
		{
			const FVector Location = GetActorLocation();
			if (LandSound)
			{
				PlayBattleSound(LandSound, Location, 0.6f, 0.75f);
				UE_LOG(LogProject_FPS, VeryVerbose, TEXT("%s: land at %s"), *GetName(), *Location.ToString());
			}
		}
	}
	bWasFalling = bIsFalling;

	if (!FootstepSound || !bCanPlayMovementAudio || !Movement->IsMovingOnGround()
		|| Movement->Velocity.SizeSquared2D() < FMath::Square(25.0))
	{
		bLeftFootLifted = false;
		bRightFootLifted = false;
		return;
	}

	static const FName LeftFoot(TEXT("foot_l"));
	static const FName RightFoot(TEXT("foot_r"));
	const USkeletalMeshComponent* BodyMesh = GetMesh();
	if (BodyMesh->GetBoneIndex(LeftFoot) == INDEX_NONE || BodyMesh->GetBoneIndex(RightFoot) == INDEX_NONE)
	{
		return;
	}

	// Use the blended locomotion pose, including off-screen proxies, with one trigger per lift/plant cycle.
	const FVector LeftPosition = BodyMesh->GetSocketTransform(LeftFoot, RTS_Component).GetLocation();
	const FVector RightPosition = BodyMesh->GetSocketTransform(RightFoot, RTS_Component).GetLocation();
	const double LeftHeight = LeftPosition.Z - RightPosition.Z;
	const bool bSprinting = bIsSprinting || (IsLocallyControlled() && bLocalSprintPredicted);
	const USoundBase* StepSound = FootstepSound;
	float Volume = IsLocallyControlled() ? 0.55f : 0.7f;
	if (bSprinting)
	{
		if (SprintFootstepSound)
		{
			StepSound = SprintFootstepSound;
		}
		else
		{
			Volume += IsLocallyControlled() ? 0.1f : 0.15f;
		}
	}
	const auto CheckPlant = [this, BodyMesh, StepSound, Volume](const FVector& FootPosition, double RelativeHeight, bool& bLifted)
	{
		if (RelativeHeight >= 6.0)
		{
			bLifted = true;
		}
		else if (bLifted && RelativeHeight <= 2.0)
		{
			bLifted = false;
			const FVector Location = BodyMesh->GetComponentTransform().TransformPosition(FootPosition);
			PlayBattleSound(StepSound, Location, Volume, Volume);
			UE_LOG(LogProject_FPS, VeryVerbose, TEXT("%s: footstep at %s"), *GetName(), *Location.ToString());
		}
	};
	CheckPlant(LeftPosition, LeftHeight, bLeftFootLifted);
	CheckPlant(RightPosition, -LeftHeight, bRightFootLifted);
}

FVector ABattleCharacter::GetServerShotOrigin() const
{
	// 设计约束（03-server.md:102）：射击起点由服务器构造，不采用客户端坐标。
	// 优先使用服务器上的第一人称相机；Dedicated Server 无渲染时退化为角色位置。
	if (const UCameraComponent* Camera = GetFirstPersonCameraComponent())
	{
		return Camera->GetComponentLocation();
	}

	return GetActorLocation();
}

FVector ABattleCharacter::GetServerShotDirection() const
{
	// 方向同样取服务器侧：优先控制旋转，其次角色朝向。
	if (GetController())
	{
		return GetController()->GetControlRotation().Vector();
	}

	return GetActorForwardVector();
}

bool ABattleCharacter::PerformAuthoritativeShot(int32 ShotId, const FVector& ViewOrigin, const FVector& ViewDir)
{
	// 执行端保护：本函数只在服务器侧有效。
	if (!HasAuthority())
	{
		return false;
	}

	// 客户端瞄准参数仅作参考，不参与命中判定；此处只记录偏差供诊断。
	(void)ViewOrigin;
	(void)ViewDir;

	const UBattleWeaponDefinition* Definition = GetWeaponDefinition();
	const float BaseDamage = Definition ? Definition->DamagePerShot : 25.0f;
	const float MaxRange = Definition ? Definition->MaxRange : 10000.0f;

	FBattleShotResult Result;
	Result.ShotId = ShotId;
	Result.Shooter = this;
	Result.DamageSource = FName("Rifle");   // F06-03：当前仅步枪；手雷/近战接入时按武器类型替换
	Result.BaseDamage = BaseDamage;
	Result.FinalDamage = BaseDamage;

	const ABattleGameMode* BattleGameMode = GetWorld() ? GetWorld()->GetAuthGameMode<ABattleGameMode>() : nullptr;
	Result.RoundId = BattleGameMode ? BattleGameMode->GetRoundIdentity().RoundId : 0;

	// 起点与方向均取自服务器，忽略客户端传入值。
	const FVector Start = GetServerShotOrigin();
	const FVector Direction = GetServerShotDirection().GetSafeNormal();
	const FVector End = Start + Direction * MaxRange;

	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(BattleAuthoritativeShot), false, this);
	QueryParams.AddIgnoredActor(this);

	FHitResult Hit;
	const bool bHit = GetWorld()->LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, QueryParams);

	Result.bBlockingHit = bHit;
	Result.HitLocation = bHit ? Hit.ImpactPoint : End;
	Result.HitBoneName = bHit ? Hit.BoneName : NAME_None;

	if (!bHit)
	{
		UE_LOG(LogTemp, Warning, TEXT("PerformShot ShotId=%d: no hit (range %.0f)"), ShotId, MaxRange);
		return false;
	}

	ABattleCharacter* HitCharacter = Cast<ABattleCharacter>(Hit.GetActor());
	if (!HitCharacter || HitCharacter == this)
	{
		// 命中环境或非战斗对象：本阶段不产生伤害。
		UE_LOG(LogTemp, Warning, TEXT("PerformShot ShotId=%d: hit non-battle actor %s at %s"),
			ShotId, *GetNameSafe(Hit.GetActor()), *Hit.ImpactPoint.ToString());
		return false;
	}

	Result.Victim = HitCharacter;

	const ABattlePlayerState* ShooterPlayerState = GetPlayerState<ABattlePlayerState>();
	const ABattlePlayerState* VictimPlayerState = HitCharacter->GetPlayerState<ABattlePlayerState>();

	// F06 still decides whether damage is allowed. Teams here only classify the sound.
	const int32 ShooterTeam = ShooterPlayerState ? static_cast<int32>(ShooterPlayerState->GetTeam()) : 0;
	const int32 VictimTeam = VictimPlayerState ? static_cast<int32>(VictimPlayerState->GetTeam()) : 0;

	Result.VictimLifeId = HitCharacter->GetLifeId().LifeIndex;

	UE_LOG(LogTemp, Warning,
		TEXT("PerformShot ShotId=%d RoundId=%d: hit %s (ShooterTeam=%d VictimTeam=%d) damage=%.1f at %s bone=%s"),
		ShotId, Result.RoundId, *GetNameSafe(HitCharacter), ShooterTeam, VictimTeam,
		Result.FinalDamage, *Hit.ImpactPoint.ToString(), *Result.HitBoneName.ToString());

	const bool bEnemy = ShooterTeam != 0 && VictimTeam != 0 && ShooterTeam != VictimTeam;
	const float HealthRemoved = HitCharacter->ApplyDamageEntry(Result);
	const bool bDamagedEnemy = bEnemy && HealthRemoved > 0.0f;
	if (bDamagedEnemy)
	{
		// 命中确认只在射手本地客户端播放，受害者与其他客户端不接收。
		Client_NotifyHitConfirmed();
	}
	return bDamagedEnemy;
}

void ABattleCharacter::Client_NotifyHitConfirmed_Implementation()
{
	if (!IsLocallyControlled() || IsNetMode(NM_DedicatedServer))
	{
		return;
	}
	if (HitConfirmSound)
	{
		UGameplayStatics::PlaySound2D(this, HitConfirmSound, 1.0f);
	}
	if (ABattlePlayerController* BattlePC = Cast<ABattlePlayerController>(GetController()))
	{
		BattlePC->UpdateBattleHUDHitConfirmed();
	}
}

//~End F05-03

//~Begin F05-05 换弹

void ABattleCharacter::EndPlay(EEndPlayReason::Type EndPlayReason)
{
	if (FootstepPoseHandle.IsValid())
	{
		GetMesh()->UnregisterOnBoneTransformsFinalizedDelegate(FootstepPoseHandle);
		FootstepPoseHandle.Reset();
	}

	// 解绑阶段变化，避免角色销毁后旧回调。
	if (BoundGameState)
	{
		BoundGameState->OnMatchPhaseChanged.RemoveDynamic(this, &ABattleCharacter::HandleMatchPhaseChanged);
		BoundGameState = nullptr;
	}

	// 清理防作弊位移基准，避免角色重建后沿用过期的合法位置。
	bHasMovementBaseline = false;

	// 角色销毁（死亡、重生、切图）时清理换弹计时器与状态，避免旧计时器继续执行。
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(ReloadTimer);
	}

	// 递增代次，任何仍在排队的回调都会因代次不匹配而失效。
	++ReloadGeneration;

	if (HasAuthority() && WeaponComponent && WeaponComponent->IsReloading())
	{
		WeaponComponent->CancelReload();
	}

	Super::EndPlay(EndPlayReason);
}

int32 ABattleCharacter::GetLocalCombatRoundId() const
{
	const ABattlePlayerController* BattleController = Cast<ABattlePlayerController>(GetController());
	if (!IsLocallyControlled() || !BattleController || BattleController->GetPawn() != this
		|| BattleController->IsBattleMenuBlockingInput() || IsBattleDead())
	{
		return 0;
	}

	const ABattleGameState* BattleGameState = GetWorld() ? GetWorld()->GetGameState<ABattleGameState>() : nullptr;
	if (!BattleGameState || BattleGameState->GetMatchPhase() != EBattleMatchPhase::InProgress)
	{
		return 0;
	}
	return FMath::Max(0, BattleGameState->GetRoundIdentity().RoundId);
}

void ABattleCharacter::Input_Reload()
{
	if (const int32 RoundId = GetLocalCombatRoundId(); RoundId > 0)
	{
		Server_Reload(RoundId, LifeId.LifeIndex, ++LocalReloadRequestIdCounter);
	}
}

bool ABattleCharacter::Server_Reload_Validate(int32 ClientRoundId, int32 ClientLifeId, int32 ReloadRequestId)
{
	// 只拦截会导致服务器异常的值；返回 false 会断开连接。
	return ClientRoundId >= 0 && ClientLifeId >= 0 && ReloadRequestId >= 0;
}

void ABattleCharacter::Server_Reload_Implementation(int32 ClientRoundId, int32 ClientLifeId, int32 ReloadRequestId)
{
	const auto Reject = [this, ReloadRequestId](EFireRejectReason Reason)
	{
		UE_LOG(LogTemp, Warning, TEXT("%s: reload rejected RequestId=%d reason=%s"),
			*GetName(), ReloadRequestId, GetFireRejectReasonText(Reason));
	};

	// 1. 权威归属。
	if (!HasAuthority())
	{
		Reject(EFireRejectReason::NoAuthority);
		return;
	}

	// 2. 存活强校验：死亡后一律拒绝换弹，防止换弹计时器在死亡期间继续运行。
	if (!bIsAlive)
	{
		Reject(EFireRejectReason::Dead);
		return;
	}

	ABattlePlayerState* BattlePlayerState = GetPlayerState<ABattlePlayerState>();
	ABattleGameMode* BattleGameMode = GetWorld() ? GetWorld()->GetAuthGameMode<ABattleGameMode>() : nullptr;
	if (!BattlePlayerState || !BattleGameMode)
	{
		Reject(EFireRejectReason::NoAuthority);
		return;
	}

	// 3. 幂等去重：同一或更旧的请求编号直接忽略，避免重复开始换弹。
	//    可靠 RPC 可能重复投递，这里静默丢弃，不视为错误。
	if (WeaponComponent && ReloadRequestId <= WeaponComponent->GetLastAcceptedReloadId())
	{
		return;
	}

	// 3. RoundId 校验。
	const FBattleRoundIdentity RoundIdentity = BattleGameMode->GetRoundIdentity();
	if (ClientRoundId != RoundIdentity.RoundId)
	{
		Reject(EFireRejectReason::StaleRound);
		return;
	}

	// 4. LifeId 校验：拒绝旧生命期请求（F06-04）。
	if (ClientLifeId != LifeId.LifeIndex)
	{
		Reject(EFireRejectReason::StaleLife);
		return;
	}

	// 5. 阶段校验：使用换弹专用许可（与开火许可分离，见阶段权限矩阵）。
	if (!BattleGameMode->CanReload(BattlePlayerState))
	{
		Reject(EFireRejectReason::PhaseDenied);
		return;
	}

	// 6. 武器可用校验。
	if (!WeaponComponent || !IsValid(WeaponComponent->GetCurrentWeapon()))
	{
		Reject(EFireRejectReason::NoWeapon);
		return;
	}

	// 7. 已在换弹：不实现主动取消，重复请求一律拒绝。
	if (WeaponComponent->IsReloading())
	{
		Reject(EFireRejectReason::AlreadyReloading);
		return;
	}

	// 8. 弹匣已满。
	const UBattleWeaponDefinition* Definition = GetWeaponDefinition();
	const int32 MagazineSize = Definition ? Definition->MagazineSize : 30;
	if (WeaponComponent->GetMagazineAmmo() >= MagazineSize)
	{
		Reject(EFireRejectReason::MagazineFull);
		return;
	}

	// 9. 备用弹药不足。
	if (WeaponComponent->GetReserveAmmo() <= 0)
	{
		Reject(EFireRejectReason::NoReserveAmmo);
		return;
	}

	// 全部通过：提交换弹开始、记录请求编号并启动计时。
	const double ServerTime = GetServerTimeSeconds();
	const float ReloadDuration = Definition ? FMath::Max(0.1f, Definition->ReloadDuration) : 2.0f;

	WeaponComponent->BeginReload(ServerTime);
	WeaponComponent->RecordAcceptedReload(ReloadRequestId);

	ActiveReloadRequestId = ReloadRequestId;
	const int32 CurrentGeneration = ++ReloadGeneration;

	if (UWorld* World = GetWorld())
	{
		FTimerDelegate Delegate;
		Delegate.BindUObject(this, &ABattleCharacter::OnReloadCompleted, CurrentGeneration);
		World->GetTimerManager().SetTimer(ReloadTimer, Delegate, ReloadDuration, false);
	}

	UE_LOG(LogTemp, Warning, TEXT("Server_Reload: started RequestId=%d duration=%.2f Ammo=%d/%d"),
		ReloadRequestId, ReloadDuration, WeaponComponent->GetMagazineAmmo(), WeaponComponent->GetReserveAmmo());

	Multicast_ReloadEffect(ReloadRequestId, true, ServerTime);
}

void ABattleCharacter::OnReloadCompleted(int32 Generation)
{
	// 过期计时器：期间发生过中断或新一轮换弹，直接丢弃。
	if (Generation != ReloadGeneration)
	{
		return;
	}

	if (!HasAuthority() || !WeaponComponent)
	{
		return;
	}

	// 防御：状态可能已被其他路径清理。
	if (!WeaponComponent->IsReloading())
	{
		return;
	}

	const UBattleWeaponDefinition* Definition = GetWeaponDefinition();
	const int32 MagazineSize = Definition ? Definition->MagazineSize : 30;

	// 换满为止；备弹不足时抽干备弹。
	const int32 NeededAmount = FMath::Max(0, MagazineSize - WeaponComponent->GetMagazineAmmo());
	const int32 LoadAmount = FMath::Min(NeededAmount, WeaponComponent->GetReserveAmmo());

	WeaponComponent->CompleteReload(LoadAmount);

	UE_LOG(LogTemp, Warning, TEXT("Reload Completed: Mag=%d, Reserve=%d"),
		WeaponComponent->GetMagazineAmmo(), WeaponComponent->GetReserveAmmo());

	UE_LOG(LogTemp, Warning, TEXT("Server_Reload: completed RequestId=%d loaded=%d Ammo=%d/%d"),
		ActiveReloadRequestId, LoadAmount, WeaponComponent->GetMagazineAmmo(), WeaponComponent->GetReserveAmmo());

	Multicast_ReloadEffect(ActiveReloadRequestId, false, 0.0);
	ActiveReloadRequestId = -1;
}

void ABattleCharacter::InterruptReload(const FString& Reason)
{
	if (!HasAuthority() || !WeaponComponent || !WeaponComponent->IsReloading())
	{
		return;
	}

	// 递增代次使任何排队的完成回调失效。
	++ReloadGeneration;

	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(ReloadTimer);
	}

	// 中断不转移任何弹药，保持原子性。
	WeaponComponent->CancelReload();

	UE_LOG(LogTemp, Warning, TEXT("%s: reload interrupted RequestId=%d reason=%s"),
		*GetName(), ActiveReloadRequestId, *Reason);

	Multicast_ReloadEffect(ActiveReloadRequestId, false, 0.0);
	ActiveReloadRequestId = -1;
}

void ABattleCharacter::Multicast_ReloadEffect_Implementation(int32 ReloadRequestId, bool bStarted, double ServerStartTime)
{
	// F05-05：按事件类型分别用独立的请求编号去重，同一 ReloadRequestId 的开始与结束音互不抑制。
	if (!IsNetMode(NM_DedicatedServer))
	{
		USoundBase* Sound = nullptr;
		if (bStarted)
		{
			Sound = GetWeaponDefinition() ? GetWeaponDefinition()->ReloadStartSound.Get() : nullptr;
			if (ReloadRequestId != LastReloadStartSoundRequestId)
			{
				LastReloadStartSoundRequestId = ReloadRequestId;
				if (Sound)
				{
					PlayBattleSound(Sound, GetActorLocation(), 0.8f, 1.0f);
				}
			}
		}
		else
		{
			Sound = GetWeaponDefinition() ? GetWeaponDefinition()->ReloadEndSound.Get() : nullptr;
			if (ReloadRequestId != LastReloadEndSoundRequestId)
			{
				LastReloadEndSoundRequestId = ReloadRequestId;
				if (Sound)
				{
					PlayBattleSound(Sound, GetActorLocation(), 0.8f, 1.0f);
				}
			}
		}
	}
	// F05-02 待接入换弹动画；进度用 ServerStartTime 与数据资产时长插值。
	UE_LOG(LogTemp, Warning, TEXT("%s: reload effect RequestId=%d started=%s startTime=%.2f"),
		*GetName(), ReloadRequestId, bStarted ? TEXT("true") : TEXT("false"), ServerStartTime);
}

void ABattleCharacter::PlayDryFireSound()
{
	// 纯本地表现：不广播，服务器不播放。仅拥有者本地且未处于播放冷却时触发。
	UWorld* World = GetWorld();
	if (IsNetMode(NM_DedicatedServer) || !IsLocallyControlled() || !World)
	{
		return;
	}

	const double Now = World->GetTimeSeconds();
	if (LastDryFireSoundTime >= 0.0 && Now - LastDryFireSoundTime < 0.15)
	{
		return;
	}

	const UBattleWeaponDefinition* Definition = GetWeaponDefinition();
	USoundBase* Sound = Definition ? Definition->DryFireSound.Get() : nullptr;
	if (!Sound)
	{
		return;
	}

	LastDryFireSoundTime = Now;
	UGameplayStatics::PlaySound2D(this, Sound, 1.0f);
}

//~End F05-05

//~Begin F04-04 冲刺与移动门控

bool ABattleCharacter::IsMoveInputIgnored() const
{
	const ABattleGameState* BattleGameState = GetWorld() ? GetWorld()->GetGameState<ABattleGameState>() : nullptr;
	return Super::IsMoveInputIgnored()
		|| (IsLocallyControlled() && (IsBattleDead()
			|| (BattleGameState && !PhaseAllowsMoveOrAttack(BattleGameState->GetMatchPhase()))));
}

void ABattleCharacter::DoJumpStart()
{
	if (GetController() && !IsMoveInputIgnored())
	{
		Super::DoJumpStart();
	}
}


void ABattleCharacter::Input_StartSprint()
{
	if (!IsLocallyControlled() || IsMoveInputIgnored())
	{
		return;
	}

	// 客户端只提交意图；是否接受由服务器校验链决定。
	if (!HasAuthority())
	{
		// 本地预测：立即生效，服务器确认或拒绝后再纠正。
		bLocalSprintPredicted = true;
		ApplySprintSpeed();

		// 去抖：意图未变化时不重复发送 RPC，避免连按造成状态抖动。
		if (LastSentSprintIntent != 1)
		{
			LastSentSprintIntent = 1;
			Server_SetSprint(true);
		}
		return;
	}

	Server_SetSprint_Implementation(true);
}

void ABattleCharacter::Input_StopSprint()
{
	if (!HasAuthority())
	{
		bLocalSprintPredicted = false;
		ApplySprintSpeed();

		if (LastSentSprintIntent != 0)
		{
			LastSentSprintIntent = 0;
			Server_SetSprint(false);
		}
		return;
	}

	Server_SetSprint_Implementation(false);
}

void ABattleCharacter::ReleaseLocalBattleInput()
{
	if (!IsLocallyControlled())
	{
		return;
	}

	BP_ReleaseLocalBattleInput();
	StopJumping();
	ConsumeMovementInputVector();
	if (bLocalSprintPredicted || bIsSprinting || LastSentSprintIntent == 1)
	{
		Input_StopSprint();
	}
}

void ABattleCharacter::Server_SetSprint_Implementation(bool bWantsSprint)
{
	// 1. 权威归属。
	if (!HasAuthority())
	{
		return;
	}

	if (!bWantsSprint)
	{
		// 关闭冲刺无条件接受：保证任何校验失败后玩家仍能恢复状态。
		if (bIsSprinting)
		{
			bIsSprinting = false;
			ApplySprintSpeed();
		}
		return;
	}

	// 2. 阶段许可：不允许移动的阶段也不允许冲刺。
	const ABattleGameMode* BattleGameMode = GetWorld() ? GetWorld()->GetAuthGameMode<ABattleGameMode>() : nullptr;
	const ABattlePlayerState* BattlePlayerState = GetPlayerState<ABattlePlayerState>();
	if (!BattleGameMode || !BattlePlayerState || !BattleGameMode->CanMove(BattlePlayerState))
	{
		// 拒绝时主动通知拥有者回滚本地预测（不依赖 RepNotify，因为状态未变化不会触发）。
		Client_SetSprintRejected();
		return;
	}

	// 3. 换弹中不允许冲刺（与武器动作互斥）。
	if (WeaponComponent && WeaponComponent->IsReloading())
	{
		Client_SetSprintRejected();
		return;
	}

	if (!bIsSprinting)
	{
		bIsSprinting = true;
		ApplySprintSpeed();
	}
}

void ABattleCharacter::Client_SetSprintRejected_Implementation()
{
	// 只影响本地预测，权威状态以服务器为准。
	bLocalSprintPredicted = false;

	// 允许玩家松手后再次尝试。
	LastSentSprintIntent = -1;

	ApplySprintSpeed();

	UE_LOG(LogTemp, Warning, TEXT("%s: sprint request rejected by server; local prediction rolled back."), *GetName());
}

void ABattleCharacter::OnRep_IsSprinting()
{
	// 客户端：冲刺状态变化后同步本地速度表现。
	// 本地预测与权威不一致时，以权威为准纠正。
	if (IsLocallyControlled())
	{
		bLocalSprintPredicted = bIsSprinting && !IsBattleDead();
	}

	ApplySprintSpeed();
}

void ABattleCharacter::ApplySprintSpeed()
{
	// 速度写入的唯一入口，保证服务器与客户端一致。
	if (UCharacterMovementComponent* Movement = GetCharacterMovement())
	{
		// 拥有者客户端使用本地预测值以获得即时反馈；服务器与远端使用权威复制值。
		const bool bEffectiveSprint = (!HasAuthority() && IsLocallyControlled())
			? bLocalSprintPredicted
			: bIsSprinting;

		Movement->MaxWalkSpeed = bEffectiveSprint ? SprintSpeed : WalkSpeed;
	}
}

void ABattleCharacter::HandleMatchPhaseChanged(EBattleMatchPhase NewPhase)
{
	// 基于阶段权限矩阵做差分判断：
	// 只要“之前允许移动/攻击、现在不允许”，就执行一次完整清理。
	// 这样 Waiting -> Countdown 这类不经过 InProgress 的转换也能被覆盖。
	const bool bHadMoveOrAttack = PhaseAllowsMoveOrAttack(LastKnownPhase);
	const bool bHasMoveOrAttack = PhaseAllowsMoveOrAttack(NewPhase);
	const bool bLostPermission = bHadMoveOrAttack && !bHasMoveOrAttack;

	if (bLostPermission)
	{
		HandlePhasePermissionLost(LastKnownPhase, NewPhase);
	}

	// 两端都更新本地表现；权威的移动禁用只在服务器执行。
	ApplySprintSpeed();

	if (HasAuthority())
	{
		UpdateMovementPermission();
	}
	UpdateInputPermission();

	LastKnownPhase = NewPhase;
}

bool ABattleCharacter::PhaseAllowsMoveOrAttack(EBattleMatchPhase Phase)
{
	// 与 ABattleGameMode::CanMove / CanAttack 的矩阵保持一致。
	// 用于本地移动输入和识别阶段权限丢失。
	switch (Phase)
	{
	case EBattleMatchPhase::Waiting:
	case EBattleMatchPhase::InProgress:
		return true;

	case EBattleMatchPhase::None:
	case EBattleMatchPhase::Countdown:
	case EBattleMatchPhase::Ended:
	case EBattleMatchPhase::Aborted:
	case EBattleMatchPhase::Resetting:
	default:
		return false;
	}
}

void ABattleCharacter::HandlePhasePermissionLost(EBattleMatchPhase PreviousPhase, EBattleMatchPhase NewPhase)
{
	const UEnum* PhaseEnum = StaticEnum<EBattleMatchPhase>();
	UE_LOG(LogTemp, Warning, TEXT("%s: match phase %s -> %s; cleaning up."),
		*GetName(),
		PhaseEnum ? *PhaseEnum->GetNameStringByValue(static_cast<int64>(PreviousPhase)) : TEXT("?"),
		PhaseEnum ? *PhaseEnum->GetNameStringByValue(static_cast<int64>(NewPhase)) : TEXT("?"));

	// 1. 中断换弹：清计时器、清换弹状态，不落弹药（沿用 F05-05 原子性）。
	if (HasAuthority())
	{
		InterruptReload(TEXT("PhaseExit"));
	}

	// 2. 释放本地输入：停止跳跃、清空移动输入向量并取消冲刺预测，
	//    防止阶段收回瞬间角色因残留输入继续跳跃或空中漂浮。
	ReleaseLocalBattleInput();

	// 3. 取消冲刺并复位速度。
	bLocalSprintPredicted = false;
	bIsSprinting = false;
	ApplySprintSpeed();

	// 4. 停止并禁用移动。服务器侧是真正的限制。
	if (UCharacterMovementComponent* Movement = GetCharacterMovement())
	{
		Movement->StopMovementImmediately();

		if (HasAuthority())
		{
			Movement->DisableMovement();
		}
	}

	// 5. 禁用输入：仅拥有者客户端有效，作为表现层配合；
	//    服务端权威仍由移动禁用与 CanAttack 拒绝保证。
	//    DisableInput 只接受 APlayerController，GetController 返回 AController，需安全转型。
	if (APlayerController* OwningPlayerController = Cast<APlayerController>(GetController()))
	{
		DisableInput(OwningPlayerController);
	}

	UE_LOG(LogTemp, Warning, TEXT("%s: phase exit cleanup done (reload interrupted, local input released, sprint off, movement+input disabled)."),
		*GetName());
}

void ABattleCharacter::UpdateInputPermission()
{
	const UWorld* World = GetWorld();
	const ABattleGameMode* BattleGameMode = World ? World->GetAuthGameMode<ABattleGameMode>() : nullptr;
	const ABattlePlayerState* BattlePlayerState = GetPlayerState<ABattlePlayerState>();

	// EnableInput／DisableInput 只接受 APlayerController，需从 AController 安全转型。
	APlayerController* OwningPlayerController = Cast<APlayerController>(GetController());
	if (!OwningPlayerController)
	{
		return;
	}

	// APawn 的 InputEnabled 标志不复制。客户端按同一阶段矩阵独立恢复输入。
	const ABattleGameState* BattleGameState = World ? World->GetGameState<ABattleGameState>() : nullptr;
	bool bPhaseAllowsInput;
	if (BattleGameMode && BattlePlayerState)
	{
		bPhaseAllowsInput = BattleGameMode->CanMove(BattlePlayerState);
	}
	else if (IsLocallyControlled() && BattleGameState)
	{
		bPhaseAllowsInput = PhaseAllowsMoveOrAttack(BattleGameState->GetMatchPhase());
	}
	else
	{
		return;
	}

	if (bPhaseAllowsInput)
	{
		EnableInput(OwningPlayerController);
	}
	else
	{
		DisableInput(OwningPlayerController);
	}
}

void ABattleCharacter::UpdateMovementPermission()
{
	if (!HasAuthority())
	{
		return;
	}

	const UWorld* World = GetWorld();
	const ABattleGameMode* BattleGameMode = World ? World->GetAuthGameMode<ABattleGameMode>() : nullptr;
	const ABattlePlayerState* BattlePlayerState = GetPlayerState<ABattlePlayerState>();

	// 无法取得比赛状态时不做限制，避免因初始化顺序误禁用移动。
	if (!BattleGameMode || !BattlePlayerState)
	{
		return;
	}

	UCharacterMovementComponent* Movement = GetCharacterMovement();
	if (!Movement)
	{
		return;
	}

	if (BattleGameMode->CanMove(BattlePlayerState))
	{
		// 恢复移动能力。仅当当前处于被禁用状态时才重置，避免打断空中状态。
		if (Movement->MovementMode == MOVE_None)
		{
			Movement->SetMovementMode(MOVE_Walking);
		}
		ApplySprintSpeed();
	}
	else
	{
		// 阶段不允许移动：立即停止并禁用，不依赖客户端自觉。
		if (bIsSprinting)
		{
			bIsSprinting = false;
			ApplySprintSpeed();
		}
		Movement->StopMovementImmediately();
		Movement->DisableMovement();
	}
}

//~End F04-04

//~Begin F04-02 服务端移动同步与防作弊

void ABattleCharacter::RecordMovementBaseline()
{
	if (!HasAuthority())
	{
		return;
	}

	LastKnownGoodLocation = GetActorLocation();
	bHasMovementBaseline = true;
}

void ABattleCharacter::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	// 仅供服务器做位移校验；客户端不做该判定。
	if (!HasAuthority() || !bHasMovementBaseline)
	{
		return;
	}

	const UCharacterMovementComponent* Movement = GetCharacterMovement();
	if (!Movement)
	{
		return;
	}

	// 移动被禁用或角色未落地时跳过：此时位置本不应变化，垂直掉落不计入水平校验。
	if (Movement->MovementMode == MOVE_None)
	{
		RecordMovementBaseline();
		return;
	}

	// 卡顿帧跳过校验，避免单帧 DeltaTime 过大造成误判。
	if (DeltaSeconds <= 0.0f || DeltaSeconds > MaxMovementCheckDeltaTime)
	{
		RecordMovementBaseline();
		return;
	}

	const FVector CurrentLocation = GetActorLocation();

	// 只比较水平 2D 距离，排除跳跃、掉落与台阶带来的垂直位移。
	const FVector HorizontalDelta(CurrentLocation.X - LastKnownGoodLocation.X, CurrentLocation.Y - LastKnownGoodLocation.Y, 0.0);
	const float MovedDistance = HorizontalDelta.Size();

	// 理论上限：以角色当前最大行走速度为准，叠加倍率与固定容差。
	const float MaxAllowedSpeed = FMath::Max(Movement->MaxWalkSpeed, SprintSpeed);
	const float AllowedDistance = MaxAllowedSpeed * MovementSpeedToleranceRatio * DeltaSeconds + MovementToleranceCms;

	// 未超过上限：正常。
	if (MovedDistance <= AllowedDistance)
	{
		RecordMovementBaseline();
		return;
	}

	// 超过上限但未达到拉回阈值：视为网络抖动，只记录基准，不拉回，避免画面抖动。
	const float ExcessDistance = MovedDistance - AllowedDistance;
	if (ExcessDistance < MovementRevertExcessThresholdCms)
	{
		RecordMovementBaseline();
		return;
	}

	// 超出阈值达到拉回条件：执行服务端校正。
	UE_LOG(LogTemp, Warning,
		TEXT("AntiCheat: %s moved %.1f cm in %.3f s (allowed %.1f cm, excess %.1f cm, speed %.0f). Reverting to %s."),
		*GetName(), MovedDistance, DeltaSeconds, AllowedDistance, ExcessDistance, MaxAllowedSpeed, *LastKnownGoodLocation.ToString());

	SetActorLocation(LastKnownGoodLocation, false, nullptr, ETeleportType::TeleportPhysics);

	if (UCharacterMovementComponent* MutableMovement = GetCharacterMovement())
	{
		MutableMovement->StopMovementImmediately();
	}

	// 修正后立即刷新基准，避免下一帧继续判违规。
	RecordMovementBaseline();
}

//~End F04-02

void ABattleCharacter::DebugTeleport(float Distance)
{
#if UE_BUILD_SHIPPING
	// Shipping 构建不提供调试能力。
	(void)Distance;
#else
	UE_LOG(LogTemp, Warning, TEXT("DebugTeleport: Character called. LocalControlled=%s Authority=%s Distance=%.0f"),
		IsLocallyControlled() ? TEXT("yes") : TEXT("no"),
		HasAuthority() ? TEXT("yes") : TEXT("no"),
		Distance);

	// 只要求满足“控制该角色的本端”，服务器主机（Listen Server 的 Server 窗口）同样允许，
	// 因为服务器位置也需要被位移校验覆盖。
	if (!IsLocallyControlled())
	{
		UE_LOG(LogTemp, Warning, TEXT("DebugTeleport: this command targets the locally controlled character only."));
		return;
	}

	// 在本地移动角色：客户端上会由服务器 Tick 拉回；服务器上则被自身 Tick 拉回。
	const FVector NewLocation = GetActorLocation() + GetActorForwardVector() * Distance;
	SetActorLocation(NewLocation, false, nullptr, ETeleportType::TeleportPhysics);

	UE_LOG(LogTemp, Warning, TEXT("DebugTeleport: moved %.0f cm to %s; expecting server revert."),
		Distance, *NewLocation.ToString());
#endif
}

#if !UE_BUILD_SHIPPING

void ABattleCharacter::DebugTriggerFire(int32 RoundIdOffset)
{
	UE_LOG(LogTemp, Warning, TEXT("DebugTriggerFire: Character called. LocalControlled=%s Authority=%s RoundIdOffset=%d"),
		IsLocallyControlled() ? TEXT("yes") : TEXT("no"),
		HasAuthority() ? TEXT("yes") : TEXT("no"),
		RoundIdOffset);

	if (!IsLocallyControlled())
	{
		UE_LOG(LogTemp, Warning, TEXT("DebugTriggerFire: not locally controlled, aborting."));
		return;
	}

	const int32 ShotId = DebugShotIdCounter++;

	// RoundId 必须读取复制的 GameState，而非 GameMode：
	// GameMode 只存在于服务器，客户端 GetAuthGameMode() 恒为 nullptr。
	// 与真实客户端一致：LifeId 待 F06 接入前传 0。
	const UWorld* World = GetWorld();
	const ABattleGameState* BattleGameState = World ? World->GetGameState<ABattleGameState>() : nullptr;
	if (!BattleGameState)
	{
		UE_LOG(LogTemp, Warning,
			TEXT("DebugTriggerFire: ABattleGameState not available yet (game state not replicated). Aborting."));
		return;
	}

	const int32 ActualRoundId = BattleGameState->GetRoundIdentity().RoundId;
	// 调试偏移：仅用于验证服务端拒绝旧局请求（StaleRound），默认 0 表示不使用。
	const int32 ClientRoundId = ActualRoundId + RoundIdOffset;
	UE_LOG(LogTemp, Warning, TEXT("Client RoundId: %d (actual %d, offset %d)"),
		ClientRoundId, ActualRoundId, RoundIdOffset);

	// 未同步到有效 RoundId 时不发送请求，避免服务端按 StaleRound 拒绝或产生无意义流量。
	if (ClientRoundId <= 0)
	{
		UE_LOG(LogTemp, Warning,
			TEXT("DebugTriggerFire: RoundId not replicated yet (got %d). Wait for game state sync and retry."),
			ClientRoundId);
		return;
	}

	const FVector ViewOrigin = GetActorLocation();
	const FVector ViewDir = GetActorForwardVector();

	UE_LOG(LogTemp, Warning, TEXT("DebugTriggerFire: sending Server_Fire ShotId=%d RoundId=%d"), ShotId, ClientRoundId);

	// 客户端调用，由引擎路由到服务器。
	Server_Fire(ClientRoundId, LifeId.LifeIndex, ShotId,
		FVector_NetQuantize(ViewOrigin), FVector_NetQuantizeNormal(ViewDir));
}

void ABattleCharacter::DebugTriggerReload()
{
	UE_LOG(LogTemp, Warning, TEXT("DebugTriggerReload: Character called. LocalControlled=%s Authority=%s"),
		IsLocallyControlled() ? TEXT("yes") : TEXT("no"),
		HasAuthority() ? TEXT("yes") : TEXT("no"));

	if (!IsLocallyControlled())
	{
		UE_LOG(LogTemp, Warning, TEXT("DebugTriggerReload: not locally controlled, aborting."));
		return;
	}

	const int32 ReloadRequestId = ++DebugReloadRequestIdCounter;

	// 与开火一致：RoundId 取自复制的 GameState，LifeId 待 F06 接入前传 0。
	const UWorld* World = GetWorld();
	const ABattleGameState* BattleGameState = World ? World->GetGameState<ABattleGameState>() : nullptr;
	if (!BattleGameState)
	{
		UE_LOG(LogTemp, Warning, TEXT("DebugTriggerReload: ABattleGameState not available yet. Aborting."));
		return;
	}

	const int32 ClientRoundId = BattleGameState->GetRoundIdentity().RoundId;
	UE_LOG(LogTemp, Warning, TEXT("DebugTriggerReload: Client RoundId: %d RequestId=%d"), ClientRoundId, ReloadRequestId);

	if (ClientRoundId <= 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("DebugTriggerReload: RoundId not replicated yet (got %d)."), ClientRoundId);
		return;
	}

	Server_Reload(ClientRoundId, LifeId.LifeIndex, ReloadRequestId);
}

bool ABattleCharacter::DebugKillSelf()
{
	// 只有服务器可以改动权威生命状态。
	if (!HasAuthority())
	{
		UE_LOG(LogTemp, Warning, TEXT("DebugKillSelf: ignored on non-authority."));
		return false;
	}

	if (!bIsAlive || CurrentHealth <= 0.0f)
	{
		UE_LOG(LogTemp, Warning, TEXT("DebugKillSelf: %s is already dead."), *GetName());
		return false;
	}

	UE_LOG(LogTemp, Warning, TEXT("DebugKillSelf: %s forced to 0 HP (was %.1f)."), *GetName(), CurrentHealth);

	// 与 ApplyDamageEntry 的死亡路径保持一致：先归零生命与存活位，再进入死亡处理。
	const float PreviousHealth = CurrentHealth;
	CurrentHealth = 0.0f;
	bIsAlive = false;
	if (IsLocallyControlled() && (GetController() && GetController()->GetPawn() == this))
	{
		PlayDamagedSoundIfNeeded(PreviousHealth, CurrentHealth);
	}
	OnCurrentHealthChanged.Broadcast();

	HandleDeath();

	return true;
}

bool ABattleCharacter::DebugReviveSelf()
{
	// 只有服务器可以改动权威生命状态。
	if (!HasAuthority())
	{
		UE_LOG(LogTemp, Warning, TEXT("DebugReviveSelf: ignored on non-authority."));
		return false;
	}

	if (bIsAlive && CurrentHealth > 0.0f)
	{
		UE_LOG(LogTemp, Warning, TEXT("DebugReviveSelf: %s is already alive."), *GetName());
		return false;
	}

	UE_LOG(LogTemp, Warning, TEXT("DebugReviveSelf: %s restored to full HP (was %.1f)."), *GetName(), CurrentHealth);

	// 仅恢复生命与存活位；不重置弹药、不重置位置（属 F06-04 重生调度）。
	CurrentHealth = MaxHealth;
	bIsAlive = true;

	// F06-03：复活后重置死亡守卫与致死来源，否则二次死亡不再广播
	bDeathEventBroadcasted = false;
	LastKiller = nullptr;
	LastDamageSource = NAME_None;

	RefreshLocalDeathState();
	OnCurrentHealthChanged.Broadcast();

	return true;
}

#endif
