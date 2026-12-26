// Copyright Epic Games, Inc. All Rights Reserved.

#include "Battle/BattlePlayerController.h"

#include "Battle/BattleCharacter.h"
#include "Battle/BattleGameMode.h"
#include "Battle/BattleGameState.h"
#include "Battle/BattlePlayerState.h"
#include "Battle/BattleTypes.h"
#include "Battle/Components/BattleWeaponComponent.h"
#include "BattleHUDWidget.h"
#include "Battle/UI/BattleMenuWidget.h"
#include "Components/InputComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerInput.h"
#include "GameFramework/GameStateBase.h"
#include "InputMappingContext.h"
#include "Net/UnrealNetwork.h"
#include "Project_FPS.h"
#include "ShooterBulletCounterUI.h"
#include "TimerManager.h"
#include "Widgets/Input/SVirtualJoystick.h"

ABattlePlayerController::ABattlePlayerController()
{
	BattleHUDClass = UBattleHUDWidget::StaticClass();
}

void ABattlePlayerController::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION(ABattlePlayerController, RespawnSnapshot, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(ABattlePlayerController, ProtectionSnapshot, COND_OwnerOnly);
}

bool ABattlePlayerController::SetRespawnSnapshot(int32 RoundId, ABattleCharacter* DeadPawn, double RespawnEndServerTime)
{
	if (!HasAuthority() || !IsValid(DeadPawn) || DeadPawn != GetPawn() || !DeadPawn->IsBattleDead()
		|| RoundId <= 0 || !FMath::IsFinite(RespawnEndServerTime))
	{
		return false;
	}

	const UWorld* World = GetWorld();
	const ABattleGameMode* GameMode = World ? World->GetAuthGameMode<ABattleGameMode>() : nullptr;
	const ABattleGameState* GameState = World ? World->GetGameState<ABattleGameState>() : nullptr;
	if (!GameMode || !GameState || !GameMode->CanRespawn(GetPlayerState<ABattlePlayerState>())
		|| RoundId != GameState->GetRoundIdentity().RoundId
		|| RespawnEndServerTime <= GameState->GetServerWorldTimeSeconds())
	{
		return false;
	}

	RespawnSnapshot.RoundId = RoundId;
	RespawnSnapshot.DeadPawn = DeadPawn;
	RespawnSnapshot.RespawnEndServerTime = RespawnEndServerTime;
	ForceNetUpdate();
	RefreshRespawnHUD();
	return true;
}

void ABattlePlayerController::ClearRespawnSnapshot(int32 RoundId, ABattleCharacter* DeadPawn)
{
	if (!HasAuthority() || RoundId <= 0 || RespawnSnapshot.RoundId != RoundId || RespawnSnapshot.DeadPawn != DeadPawn)
	{
		return;
	}

	RespawnSnapshot = {};
	ForceNetUpdate();
	RefreshRespawnHUD();
}

void ABattlePlayerController::OnRep_RespawnSnapshot()
{
	RefreshRespawnHUD();
}
void ABattlePlayerController::SetProtectionSnapshot(int32 RoundId, ABattleCharacter* ProtectedPawn, int32 LifeIndex, double EndServerTime)
{
	if (!HasAuthority() || !IsValid(ProtectedPawn) || ProtectedPawn != GetPawn()
		|| RoundId <= 0 || LifeIndex <= 0 || !FMath::IsFinite(EndServerTime))
	{
		return;
	}

	const UWorld* World = GetWorld();
	const ABattleGameState* GameState = World ? World->GetGameState<ABattleGameState>() : nullptr;
	if (!GameState || RoundId != GameState->GetRoundIdentity().RoundId
		|| EndServerTime <= GameState->GetServerWorldTimeSeconds())
	{
		return;
	}

	ProtectionSnapshot.RoundId = RoundId;
	ProtectionSnapshot.ProtectedPawn = ProtectedPawn;
	ProtectionSnapshot.LifeIndex = LifeIndex;
	ProtectionSnapshot.EndServerTime = EndServerTime;
	ForceNetUpdate();
	RefreshProtectionHUD();
}

void ABattlePlayerController::ClearProtectionSnapshot(const FString& Reason)
{
	if (!HasAuthority())
	{
		return;
	}

	if (ProtectionSnapshot.RoundId == 0 && !ProtectionSnapshot.ProtectedPawn)
	{
		return;
	}

	ProtectionSnapshot = {};
	ForceNetUpdate();
	RefreshProtectionHUD();

	UE_LOG(LogProject_FPS, Log, TEXT("%s: protection snapshot cleared (%s)."), *GetName(), *Reason);
}

void ABattlePlayerController::OnRep_ProtectionSnapshot()
{
	RefreshProtectionHUD();
}

void ABattlePlayerController::RefreshProtectionHUD()
{
	if (!IsValid(BattleHUD))
	{
		return;
	}

	UWorld* World = MatchPhaseWorld.Get();
	ABattleCharacter* BattlePawn = BoundBattlePawn.Get();
	const ABattleGameState* GameState = MatchPhaseGameState.Get();
	const bool bIsCurrentPawn = BattlePawn && BattlePawn == GetPawn() && !BattlePawn->IsBattleDead();
	const bool bMatches = bIsCurrentPawn && GameState
		&& GameState->GetMatchPhase() == EBattleMatchPhase::InProgress
		&& ProtectionSnapshot.ProtectedPawn == BattlePawn
		&& ProtectionSnapshot.RoundId == GameState->GetRoundIdentity().RoundId
		&& ProtectionSnapshot.LifeIndex == BattlePawn->GetLifeId().LifeIndex;

	double RemainingSeconds = 0.0;
	if (bMatches)
	{
		RemainingSeconds = FMath::Max(0.0, ProtectionSnapshot.EndServerTime - GameState->GetServerWorldTimeSeconds());
	}

	if (World)
	{
		FTimerManager& TimerManager = World->GetTimerManager();
		if (RemainingSeconds <= 0.0)
		{
			TimerManager.ClearTimer(ProtectionHUDTimer);
		}
		else if (!TimerManager.TimerExists(ProtectionHUDTimer))
		{
			TimerManager.SetTimer(ProtectionHUDTimer, this, &ABattlePlayerController::RefreshProtectionHUD, 0.1f, true);
		}
	}

	const bool bShow = bMatches && RemainingSeconds > 0.0;
	UpdateBattleHUDProtection(bShow, static_cast<float>(RemainingSeconds));
}

bool ABattlePlayerController::IsMoveInputIgnored() const
{
	const ABattleCharacter* BattlePawn = IsLocalPlayerController() ? GetPawn<ABattleCharacter>() : nullptr;
	return IsBattleMenuBlockingInput() || (BattlePawn && BattlePawn->IsBattleDead()) || Super::IsMoveInputIgnored();
}

bool ABattlePlayerController::IsLookInputIgnored() const
{
	const ABattleCharacter* BattlePawn = IsLocalPlayerController() ? GetPawn<ABattleCharacter>() : nullptr;
	return IsBattleMenuBlockingInput() || (BattlePawn && BattlePawn->IsBattleDead()) || Super::IsLookInputIgnored();
}

void ABattlePlayerController::BeginPlay()
{
	Super::BeginPlay();

	EnsureBattleHUD();
	if (IsValid(BattleHUD))
	{
		BattleHUD->SetDevelopmentPreviewEnabled(bEnableBattleHUDPreview);
	}
	RefreshPawnBinding();
	BindMatchPhaseHUD();
}

void ABattlePlayerController::EndPlay(EEndPlayReason::Type EndPlayReason)
{
	CloseBattleMenu();
	UnbindMatchPhaseHUD();
	UnbindFromBattlePawn();
	if (IsValid(BattleHUD))
	{
		BattleHUD->RemoveFromParent();
		BattleHUD = nullptr;
	}

	if (IsValid(MobileControlsWidget))
	{
		MobileControlsWidget->RemoveFromParent();
		MobileControlsWidget = nullptr;
	}

	Super::EndPlay(EndPlayReason);
}

void ABattlePlayerController::PreClientTravel(const FString& PendingURL, ETravelType TravelType, bool bIsSeamlessTravel)
{
	CloseBattleMenu();
	UnbindMatchPhaseHUD();
	UnbindFromBattlePawn();
	Super::PreClientTravel(PendingURL, TravelType, bIsSeamlessTravel);
}

void ABattlePlayerController::PostSeamlessTravel()
{
	ClearRespawnSnapshot(RespawnSnapshot.RoundId, RespawnSnapshot.DeadPawn.Get());
	Super::PostSeamlessTravel();
}

void ABattlePlayerController::NotifyLoadedWorld(FName WorldPackageName, bool bFinalDest)
{
	Super::NotifyLoadedWorld(WorldPackageName, bFinalDest);
	if (bFinalDest)
	{
		BindMatchPhaseHUD();
		RefreshPawnBinding();
	}
}

void ABattlePlayerController::OnPossess(APawn* InPawn)
{
	Super::OnPossess(InPawn);
	RefreshPawnBinding();
}

void ABattlePlayerController::OnUnPossess()
{
	UnbindFromBattlePawn();
	Super::OnUnPossess();
}

void ABattlePlayerController::OnRep_Pawn()
{
	Super::OnRep_Pawn();
	RefreshPawnBinding();
}

void ABattlePlayerController::OnRep_PlayerState()
{
	Super::OnRep_PlayerState();
	if (MatchPhaseWorld.IsValid())
	{
		BindTeamPlayerState(GetPlayerState<ABattlePlayerState>());
	}
}

void ABattlePlayerController::InitPlayerState()
{
	Super::InitPlayerState();
	if (MatchPhaseWorld.IsValid())
	{
		BindTeamPlayerState(GetPlayerState<ABattlePlayerState>());
	}
}

void ABattlePlayerController::CleanupPlayerState()
{
	BindTeamPlayerState(nullptr);
	Super::CleanupPlayerState();
}

void ABattlePlayerController::AcknowledgePossession(APawn* P)
{
	Super::AcknowledgePossession(P);
	RefreshPawnBinding();
}

void ABattlePlayerController::SetupInputComponent()
{
	// 方案②以 C++ 类直接启动，没有蓝图实例配置映射上下文；
	// 若 DefaultMappingContexts 为空，Subsystem 不会添加任何 IMC，输入动作无法触发。
	if (DefaultMappingContexts.Num() == 0)
	{
		if (UInputMappingContext* DefaultContext = LoadObject<UInputMappingContext>(
				nullptr, TEXT("/Game/Input/IMC_Default.IMC_Default")))
		{
			DefaultMappingContexts.Add(DefaultContext);
		}
		else
		{
			UE_LOG(LogProject_FPS, Error, TEXT("%s: failed to load IMC_Default."), *GetName());
		}
	}

	if (MobileExcludedMappingContexts.Num() == 0)
	{
		if (UInputMappingContext* MouseLookContext = LoadObject<UInputMappingContext>(
				nullptr, TEXT("/Game/Input/IMC_MouseLook.IMC_MouseLook")))
		{
			MobileExcludedMappingContexts.Add(MouseLookContext);
		}
		else
		{
			UE_LOG(LogProject_FPS, Error, TEXT("%s: failed to load IMC_MouseLook."), *GetName());
		}
	}

	Super::SetupInputComponent();

	if (!IsLocalPlayerController())
	{
		return;
	}

	InputComponent->BindKey(EKeys::Escape, IE_Pressed, this, &ABattlePlayerController::OpenBattleMenu);

	// 映射上下文的 AddMappingContext 已由基类 SetupInputComponent 完成；
	// 子类只负责在此前填好数组，不重复添加同一 IMC。

	if (ShouldUseTouchControls() && !IsValid(MobileControlsWidget))
	{
		MobileControlsWidget = CreateWidget<UUserWidget>(this, MobileControlsWidgetClass);
		if (MobileControlsWidget)
		{
			MobileControlsWidget->AddToPlayerScreen(0);
		}
		else
		{
			UE_LOG(LogProject_FPS, Error, TEXT("Could not spawn mobile controls widget."));
		}
	}

	EnsureBattleHUD();
}

void ABattlePlayerController::OpenBattleMenu()
{
	if (!GetLocalPlayer() || IsBattleMenuBlockingInput())
	{
		return;
	}

	BattleMenu = CreateWidget<UBattleMenuWidget>(this, UBattleMenuWidget::StaticClass());
	if (!BattleMenu || !BattleMenu->AddToPlayerScreen(100))
	{
		BattleMenu = nullptr;
		return;
	}

	if (ABattleCharacter* BattlePawn = GetPawn<ABattleCharacter>())
	{
		BattlePawn->ReleaseLocalBattleInput();
	}

	if (PlayerInput)
	{
		PlayerInput->FlushPressedKeys();
	}
	FInputModeUIOnly MenuInput;
	MenuInput.SetWidgetToFocus(BattleMenu->TakeWidget());
	MenuInput.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	SetInputMode(MenuInput);
	bShowMouseCursor = true;
}

void ABattlePlayerController::CloseBattleMenu()
{
	if (!BattleMenu)
	{
		return;
	}

	BattleMenu->RemoveFromParent();
	BattleMenu = nullptr;
	bShowMouseCursor = false;
	if (PlayerInput)
	{
		PlayerInput->FlushPressedKeys();
	}
	FInputModeGameOnly GameInput;
	GameInput.SetConsumeCaptureMouseDown(false);
	SetInputMode(GameInput);
}

void ABattlePlayerController::ConfirmLeaveBattle()
{
	UWorld* World = GetWorld();
	if (bLeavingBattle || !BattleMenu || !BattleMenu->IsExitConfirmationVisible() || !GetLocalPlayer()
		|| !World || World->GetNetMode() != NM_Client || !World->GetNetDriver() || !GEngine)
	{
		return;
	}

	bLeavingBattle = true;
	CloseBattleMenu();
	UnbindMatchPhaseHUD();
	UnbindFromBattlePawn();
	GEngine->HandleDisconnect(World, World->GetNetDriver());
}

void ABattlePlayerController::UpdateBattleHUDHealth(float CurrentHealth, float MaxHealth)
{
	EnsureBattleHUD();
	if (IsValid(BattleHUD))
	{
		BattleHUD->ReceiveHealthState(CurrentHealth, MaxHealth);
	}
}

void ABattlePlayerController::UpdateBattleHUDAmmo(int32 MagazineAmmo, int32 ReserveAmmo)
{
	EnsureBattleHUD();
	if (IsValid(BattleHUD))
	{
		BattleHUD->ReceiveAmmoState(MagazineAmmo, ReserveAmmo);
	}
}

void ABattlePlayerController::UpdateBattleHUDReload(bool bIsReloading, float NormalizedProgress)
{
	EnsureBattleHUD();
	if (IsValid(BattleHUD))
	{
		BattleHUD->ReceiveReloadState(bIsReloading, NormalizedProgress);
	}
}

void ABattlePlayerController::UpdateBattleHUDHitConfirmed()
{
	// 命中确认音由射手角色的本地回调播放，PC 只负责刷新本地 HUD。
	EnsureBattleHUD();
	if (IsValid(BattleHUD))
	{
		BattleHUD->ReceiveHitConfirmed();
	}
}

void ABattlePlayerController::UpdateBattleHUDDamageFeedback()
{
	EnsureBattleHUD();
	if (IsValid(BattleHUD))
	{
		BattleHUD->ReceiveDamageFeedback();
	}
}

void ABattlePlayerController::UpdateBattleHUDDeath(bool bIsDead, float RemainingSeconds)
{
	EnsureBattleHUD();
	if (IsValid(BattleHUD))
	{
		BattleHUD->ReceiveDeathState(bIsDead, RemainingSeconds);
	}
}

void ABattlePlayerController::UpdateBattleHUDProtection(bool bProtected, float RemainingSeconds)
{
	EnsureBattleHUD();
	if (IsValid(BattleHUD))
	{
		BattleHUD->ReceiveProtectionState(bProtected, RemainingSeconds);
	}
}

void ABattlePlayerController::HUDPreview(bool bEnabled)
{
	if (!IsLocalPlayerController())
	{
		return;
	}

	bEnableBattleHUDPreview = bEnabled;
	EnsureBattleHUD();
	if (IsValid(BattleHUD))
	{
		BattleHUD->SetDevelopmentPreviewEnabled(bEnabled);
	}
}

void ABattlePlayerController::HUDPreviewState(int32 StateIndex)
{
	if (IsLocalPlayerController() && IsValid(BattleHUD))
	{
		BattleHUD->SetDevelopmentPreviewState(StateIndex);
	}
}

void ABattlePlayerController::BattleTestFire(int32 Count, int32 RoundIdOffset)
{
	UE_LOG(LogTemp, Warning, TEXT("TestFire: PC Called. Count=%d RoundIdOffset=%d LocalController=%s"),
		Count, RoundIdOffset, IsLocalController() ? TEXT("yes") : TEXT("no"));

	// 只有本地客户端窗口的命令才有意义；服务器窗口不发送开火请求。
	if (!IsLocalController())
	{
		UE_LOG(LogTemp, Warning, TEXT("TestFire: not a local controller, aborting."));
		return;
	}

	ABattleCharacter* BattleCharacter = GetPawn<ABattleCharacter>();
	if (!BattleCharacter)
	{
		UE_LOG(LogTemp, Warning, TEXT("TestFire: no ABattleCharacter possessed, aborting."));
		return;
	}

	const int32 SafeCount = FMath::Clamp(Count, 1, 32);
	for (int32 Index = 0; Index < SafeCount; ++Index)
	{
		BattleCharacter->DebugTriggerFire(RoundIdOffset);
	}
}

void ABattlePlayerController::BattleTestReload()
{
	UE_LOG(LogTemp, Warning, TEXT("TestReload: PC Called. LocalController=%s"),
		IsLocalController() ? TEXT("yes") : TEXT("no"));

	if (!IsLocalController())
	{
		UE_LOG(LogTemp, Warning, TEXT("TestReload: not a local controller, aborting."));
		return;
	}

	ABattleCharacter* BattleCharacter = GetPawn<ABattleCharacter>();
	if (!BattleCharacter)
	{
		UE_LOG(LogTemp, Warning, TEXT("TestReload: no ABattleCharacter possessed, aborting."));
		return;
	}

	BattleCharacter->DebugTriggerReload();
}

void ABattlePlayerController::BattleTestTeleport(float Distance)
{
	UE_LOG(LogTemp, Warning, TEXT("TestTeleport: PC Called. LocalController=%s Distance=%.0f"),
		IsLocalController() ? TEXT("yes") : TEXT("no"), Distance);

	if (!IsLocalController())
	{
		UE_LOG(LogTemp, Warning, TEXT("TestTeleport: not a local controller, aborting."));
		return;
	}

	ABattleCharacter* BattleCharacter = GetPawn<ABattleCharacter>();
	if (!BattleCharacter)
	{
		UE_LOG(LogTemp, Warning, TEXT("TestTeleport: no ABattleCharacter possessed, aborting."));
		return;
	}

	BattleCharacter->DebugTeleport(Distance);
}

void ABattlePlayerController::BattleTestKillSelf()
{
	UE_LOG(LogTemp, Warning, TEXT("TestKillSelf: PC Called. Authority=%s LocalController=%s"),
		HasAuthority() ? TEXT("yes") : TEXT("no"),
		IsLocalController() ? TEXT("yes") : TEXT("no"));

	if (HasAuthority())
	{
		Server_BattleTestKillSelf_Implementation();
	}
	else if (IsLocalController())
	{
		Server_BattleTestKillSelf();
		UE_LOG(LogTemp, Warning, TEXT("TestKillSelf: forwarded to server via RPC."));
	}
	else
	{
		UE_LOG(LogTemp, Warning, TEXT("TestKillSelf: not a local controller, aborting."));
	}
}

void ABattlePlayerController::Server_BattleTestKillSelf_Implementation()
{
	if (!HasAuthority())
	{
		return;
	}

	ABattleCharacter* BattleCharacter = GetPawn<ABattleCharacter>();
	if (!BattleCharacter)
	{
		UE_LOG(LogTemp, Warning, TEXT("TestKillSelf: no ABattleCharacter possessed, aborting."));
		return;
	}

	BattleCharacter->DebugKillSelf();
}

void ABattlePlayerController::BattleTestRevive()
{
	UE_LOG(LogTemp, Warning, TEXT("TestRevive: PC Called. Authority=%s LocalController=%s"),
		HasAuthority() ? TEXT("yes") : TEXT("no"),
		IsLocalController() ? TEXT("yes") : TEXT("no"));

	if (HasAuthority())
	{
		Server_BattleTestRevive_Implementation();
	}
	else if (IsLocalController())
	{
		Server_BattleTestRevive();
		UE_LOG(LogTemp, Warning, TEXT("TestRevive: forwarded to server via RPC."));
	}
	else
	{
		UE_LOG(LogTemp, Warning, TEXT("TestRevive: not a local controller, aborting."));
	}
}

void ABattlePlayerController::Server_BattleTestRevive_Implementation()
{
	if (!HasAuthority())
	{
		return;
	}

	ABattleCharacter* BattleCharacter = GetPawn<ABattleCharacter>();
	if (!BattleCharacter)
	{
		UE_LOG(LogTemp, Warning, TEXT("TestRevive: no ABattleCharacter possessed, aborting."));
		return;
	}

	BattleCharacter->DebugReviveSelf();
}

void ABattlePlayerController::BattleTestPhase(int32 PhaseValue)
{
	UE_LOG(LogTemp, Warning, TEXT("TestPhase: PC Called. PhaseValue=%d Authority=%s LocalController=%s"),
		PhaseValue, HasAuthority() ? TEXT("yes") : TEXT("no"),
		IsLocalController() ? TEXT("yes") : TEXT("no"));

	const UEnum* PhaseEnum = StaticEnum<EBattleMatchPhase>();
	if (!PhaseEnum || !PhaseEnum->IsValidEnumValue(PhaseValue))
	{
		UE_LOG(LogTemp, Warning, TEXT("TestPhase: invalid phase value %d (expected 0-6)."), PhaseValue);
		return;
	}

	// 服务器窗口直接执行；客户端窗口经 Server RPC 转发到服务器执行。
	if (HasAuthority())
	{
		Server_BattleTestPhase_Implementation(PhaseValue);
	}
	else if (IsLocalController())
	{
		Server_BattleTestPhase(PhaseValue);
		UE_LOG(LogTemp, Warning, TEXT("TestPhase: forwarded to server via RPC."));
	}
	else
	{
		UE_LOG(LogTemp, Warning, TEXT("TestPhase: not a local controller, aborting."));
	}
}

void ABattlePlayerController::Server_BattleTestPhase_Implementation(int32 PhaseValue)
{
	// 只有服务器可以提交阶段。
	if (!HasAuthority())
	{
		return;
	}

	const UEnum* PhaseEnum = StaticEnum<EBattleMatchPhase>();
	if (!PhaseEnum || !PhaseEnum->IsValidEnumValue(PhaseValue))
	{
		return;
	}

	ABattleGameState* BattleGameState = GetWorld() ? GetWorld()->GetGameState<ABattleGameState>() : nullptr;
	if (!BattleGameState)
	{
		UE_LOG(LogTemp, Warning, TEXT("TestPhase: ABattleGameState not available."));
		return;
	}

	const EBattleMatchPhase NewPhase = static_cast<EBattleMatchPhase>(PhaseValue);
	BattleGameState->SetMatchPhase(NewPhase, 0.0);

	UE_LOG(LogTemp, Warning, TEXT("TestPhase: server set phase -> %s."),
		*PhaseEnum->GetNameStringByValue(PhaseValue));
}

void ABattlePlayerController::BattleForceNewRound()
{
	UE_LOG(LogTemp, Warning, TEXT("ForceNewRound: PC Called. Authority=%s LocalController=%s"),
		HasAuthority() ? TEXT("yes") : TEXT("no"),
		IsLocalController() ? TEXT("yes") : TEXT("no"));

	if (HasAuthority())
	{
		Server_BattleForceNewRound_Implementation();
	}
	else if (IsLocalController())
	{
		Server_BattleForceNewRound();
		UE_LOG(LogTemp, Warning, TEXT("ForceNewRound: forwarded to server via RPC."));
	}
	else
	{
		UE_LOG(LogTemp, Warning, TEXT("ForceNewRound: not a local controller, aborting."));
	}
}

void ABattlePlayerController::Server_BattleForceNewRound_Implementation()
{
	if (!HasAuthority())
	{
		return;
	}

	ABattleGameMode* BattleGameMode = GetWorld() ? GetWorld()->GetAuthGameMode<ABattleGameMode>() : nullptr;
	if (!BattleGameMode)
	{
		UE_LOG(LogTemp, Warning, TEXT("ForceNewRound: ABattleGameMode not available."));
		return;
	}

	BattleGameMode->ForceAdvanceRound();
}

void ABattlePlayerController::EnsureBattleHUD()
{
	const UWorld* World = GetWorld();
	if (!World || World->bIsTearingDown || !IsLocalPlayerController() || GetNetMode() == NM_DedicatedServer
		|| IsValid(BattleHUD) || !BattleHUDClass)
	{
		return;
	}

	BattleHUD = CreateWidget<UBattleHUDWidget>(this, BattleHUDClass);
	if (BattleHUD)
	{
		BattleHUD->AddToPlayerScreen(10);
		RefreshHealthHUD();
	}
	else
	{
		UE_LOG(LogProject_FPS, Error, TEXT("Could not spawn the native battle HUD widget."));
	}
}

void ABattlePlayerController::BindMatchPhaseHUD()
{
	UWorld* World = GetWorld();
	if (!IsValid(BattleHUD) || !World || MatchPhaseWorld.Get() == World)
	{
		return;
	}

	UnbindMatchPhaseHUD();
	MatchPhaseWorld = World;
	BindTeamPlayerState(GetPlayerState<ABattlePlayerState>());
	GameStateSetHandle = World->GameStateSetEvent.AddUObject(this, &ABattlePlayerController::BindMatchPhaseGameState);
	BindMatchPhaseGameState(World->GetGameState());
}

void ABattlePlayerController::UnbindMatchPhaseHUD()
{
	if (UWorld* World = MatchPhaseWorld.Get())
	{
		World->GameStateSetEvent.Remove(GameStateSetHandle);
	}
	GameStateSetHandle.Reset();
	BindMatchPhaseGameState(nullptr);
	BindTeamPlayerState(nullptr);
	MatchPhaseWorld.Reset();
}

void ABattlePlayerController::BindTeamPlayerState(ABattlePlayerState* NewPlayerState)
{
	if (BoundTeamPlayerState.Get() != NewPlayerState)
	{
		if (ABattlePlayerState* PreviousPlayerState = BoundTeamPlayerState.Get())
		{
			PreviousPlayerState->OnTeamChanged.RemoveAll(this);
		}
		BoundTeamPlayerState = NewPlayerState;
		if (NewPlayerState)
		{
			NewPlayerState->OnTeamChanged.AddUObject(this, &ABattlePlayerController::RefreshTeamHUD);
		}
	}
	RefreshTeamHUD();
}

void ABattlePlayerController::RefreshTeamHUD()
{
	if (IsValid(BattleHUD))
	{
		const ABattlePlayerState* TeamPlayerState = BoundTeamPlayerState.Get();
		const EBattleTeamId Team = TeamPlayerState && TeamPlayerState == GetPlayerState<ABattlePlayerState>()
			? TeamPlayerState->GetTeam() : EBattleTeamId::None;
		BattleHUD->ReceiveTeamState(Team);
	}
}

void ABattlePlayerController::BindMatchPhaseGameState(AGameStateBase* GameState)
{
	ABattleGameState* BattleGameState = Cast<ABattleGameState>(GameState);
	if (BattleGameState && MatchPhaseGameState.Get() == BattleGameState)
	{
		return;
	}

	if (ABattleGameState* PreviousGameState = MatchPhaseGameState.Get())
	{
		PreviousGameState->OnMatchPhaseChanged.RemoveDynamic(this, &ABattlePlayerController::HandleMatchPhaseChanged);
		PreviousGameState->OnRoundIdentityChanged.RemoveDynamic(this, &ABattlePlayerController::HandleRoundIdentityChanged);
	}

	MatchPhaseGameState = BattleGameState;
	LastHUDRoundId = 0;
	PreviousRoundDeadPawn.Reset();
	if (BattleGameState)
	{
		BattleGameState->OnMatchPhaseChanged.AddUniqueDynamic(this, &ABattlePlayerController::HandleMatchPhaseChanged);
		BattleGameState->OnRoundIdentityChanged.AddUniqueDynamic(this, &ABattlePlayerController::HandleRoundIdentityChanged);
		HandleRoundIdentityChanged();
	}
	HandleMatchPhaseChanged(BattleGameState ? BattleGameState->GetMatchPhase() : EBattleMatchPhase::None);
}

void ABattlePlayerController::HandleMatchPhaseChanged(EBattleMatchPhase NewPhase)
{
	if (UWorld* World = MatchPhaseWorld.Get())
	{
		FTimerManager& TimerManager = World->GetTimerManager();
		TimerManager.ClearTimer(MatchCountdownHUDTimer);
		if (NewPhase == EBattleMatchPhase::Countdown)
		{
			TimerManager.SetTimer(MatchCountdownHUDTimer, this, &ABattlePlayerController::RefreshMatchPhaseHUD, 0.1f, true);
		}
	}
	RefreshMatchPhaseHUD();
	RefreshRespawnHUD();
	RefreshProtectionHUD();
}

void ABattlePlayerController::HandleRoundIdentityChanged()
{
	const ABattleGameState* GameState = MatchPhaseGameState.Get();
	const int32 RoundId = GameState ? GameState->GetRoundIdentity().RoundId : 0;
	if (RoundId <= 0 || RoundId == LastHUDRoundId)
	{
		return;
	}

	const bool bNewRound = LastHUDRoundId > 0;
	LastHUDRoundId = RoundId;
	if (bNewRound)
	{
		ABattleCharacter* BattlePawn = GetPawn<ABattleCharacter>();
		PreviousRoundDeadPawn = BattlePawn && BattlePawn->IsBattleDead() ? BattlePawn : nullptr;
		if (UWorld* World = MatchPhaseWorld.Get())
		{
			FTimerManager& TimerManager = World->GetTimerManager();
			TimerManager.ClearTimer(ReloadHUDTimer);
			TimerManager.ClearTimer(RespawnHUDTimer);
		}
		ResetBattleHUDCombatFeedback();
		RefreshMatchPhaseHUD();
		BindTeamPlayerState(GetPlayerState<ABattlePlayerState>());
		RefreshPawnBinding();
		RefreshProtectionHUD();
		return;
	}

	// The identity can arrive after the current Pawn and its weapon state.
	RefreshRespawnHUD();
	RefreshReloadHUD();
	RefreshProtectionHUD();
}

void ABattlePlayerController::RefreshRespawnHUD()
{
	if (!IsValid(BattleHUD))
	{
		return;
	}

	UWorld* World = MatchPhaseWorld.Get();
	ABattleCharacter* BattlePawn = BoundBattlePawn.Get();
	const bool bIsDead = BattlePawn && BattlePawn == GetPawn() && BattlePawn->IsBattleDead();
	const ABattleGameState* GameState = MatchPhaseGameState.Get();
	if (!bIsDead && BattlePawn && PreviousRoundDeadPawn.Get() == BattlePawn)
	{
		PreviousRoundDeadPawn.Reset();
	}

	double RemainingSeconds = 0.0;
	const bool bHasCurrentSchedule = bIsDead && GameState && GameState->GetMatchPhase() == EBattleMatchPhase::InProgress
		&& RespawnSnapshot.DeadPawn == BattlePawn && GameState->GetRoundIdentity().IsValid()
		&& RespawnSnapshot.RoundId == GameState->GetRoundIdentity().RoundId;
	if (bHasCurrentSchedule)
	{
		RemainingSeconds = FMath::Max(0.0, RespawnSnapshot.RespawnEndServerTime - GameState->GetServerWorldTimeSeconds());
	}

	if (World)
	{
		FTimerManager& TimerManager = World->GetTimerManager();
		if (RemainingSeconds <= 0.0)
		{
			TimerManager.ClearTimer(RespawnHUDTimer);
		}
		else if (!TimerManager.TimerExists(RespawnHUDTimer))
		{
			TimerManager.SetTimer(RespawnHUDTimer, this, &ABattlePlayerController::RefreshRespawnHUD, 0.1f, true);
		}
	}
	const bool bShowDeath = bIsDead && (PreviousRoundDeadPawn.Get() != BattlePawn || bHasCurrentSchedule);
	UpdateBattleHUDDeath(bShowDeath, static_cast<float>(RemainingSeconds));
}

void ABattlePlayerController::RefreshMatchPhaseHUD()
{
	if (!IsValid(BattleHUD))
	{
		return;
	}

	const ABattleGameState* GameState = MatchPhaseGameState.Get();
	const EBattleMatchPhase Phase = GameState ? GameState->GetMatchPhase() : EBattleMatchPhase::None;
	int32 RemainingSeconds = -1;
	if (Phase == EBattleMatchPhase::Countdown)
	{
		const double Deadline = GameState->GetPhaseEndServerTime();
		if (Deadline > 0.0 && FMath::IsFinite(Deadline))
		{
			const double Seconds = Deadline - GameState->GetServerWorldTimeSeconds();
			RemainingSeconds = FMath::CeilToInt32(FMath::Clamp(Seconds, 0.0, static_cast<double>(MAX_int32)));
		}
	}
	BattleHUD->ReceiveMatchPhase(Phase, RemainingSeconds);
}

void ABattlePlayerController::RefreshPawnBinding()
{
	if (!IsLocalPlayerController())
	{
		UnbindFromBattlePawn();
		return;
	}

	ABattleCharacter* BattleCharacter = GetPawn<ABattleCharacter>();
	UBattleWeaponComponent* WeaponComponent = IsValid(BattleCharacter) ? BattleCharacter->GetWeaponComponent() : nullptr;
	if (BoundBattlePawn.Get() != BattleCharacter || BoundWeaponComponent.Get() != WeaponComponent)
	{
		UnbindFromBattlePawn();
		RotationInput = FRotator::ZeroRotator;

		if (IsValid(BattleCharacter))
		{
			BoundBattlePawn = BattleCharacter;
			BattleCharacter->OnDestroyed.AddUniqueDynamic(this, &ABattlePlayerController::HandleBoundPawnDestroyed);
			BattleCharacter->OnCurrentHealthChanged.AddUObject(this, &ABattlePlayerController::HandleCurrentHealthChanged);
			BattleCharacter->OnLocalDeathStateChanged.AddWeakLambda(this, [this]()
			{
				const ABattleCharacter* CurrentPawn = BoundBattlePawn.Get();
				if (CurrentPawn && CurrentPawn == GetPawn())
				{
					const bool bIsDead = CurrentPawn->IsBattleDead();
					if (bIsDead)
					{
						RotationInput = FRotator::ZeroRotator;
					}
					else
					{
						ResetBattleHUDCombatFeedback();
					}
					RefreshRespawnHUD();
					HandleWeaponStateChanged();
				}
			});
		}
		if (IsValid(WeaponComponent))
		{
			BoundWeaponComponent = WeaponComponent;
			WeaponComponent->OnWeaponStateChanged.AddUObject(this, &ABattlePlayerController::HandleWeaponStateChanged);
		}
	}

	// RepNotify 可能早于 Controller 完成绑定，因此绑定后必须主动读取一次完整快照。
	RefreshHealthHUD();
	HandleWeaponStateChanged();
	RefreshRespawnHUD();
	RefreshProtectionHUD();
}

void ABattlePlayerController::UnbindFromBattlePawn()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(ReloadHUDTimer);
	}

	if (UBattleWeaponComponent* WeaponComponent = BoundWeaponComponent.Get())
	{
		WeaponComponent->OnWeaponStateChanged.RemoveAll(this);
	}
	if (ABattleCharacter* CurrentBoundPawn = BoundBattlePawn.Get())
	{
		CurrentBoundPawn->OnCurrentHealthChanged.RemoveAll(this);
		CurrentBoundPawn->OnLocalDeathStateChanged.RemoveAll(this);
		CurrentBoundPawn->OnDestroyed.RemoveDynamic(this, &ABattlePlayerController::HandleBoundPawnDestroyed);
	}

	BoundWeaponComponent.Reset();
	BoundBattlePawn.Reset();
	LastObservedBattleHealth = -1.0f;
	if (UWorld* World = MatchPhaseWorld.Get())
	{
		World->GetTimerManager().ClearTimer(RespawnHUDTimer);
		World->GetTimerManager().ClearTimer(ProtectionHUDTimer);
	}
	if (IsValid(BattleHUD))
	{
		RefreshHealthHUD();
		UpdateBattleHUDAmmo(0, 0);
		ResetBattleHUDCombatFeedback();
		UpdateBattleHUDProtection(false, 0.0f);
	}
}

void ABattlePlayerController::HandleCurrentHealthChanged()
{
	RefreshHealthHUD(true);
}

void ABattlePlayerController::RefreshHealthHUD(bool bFromHealthNotification)
{
	const ABattleCharacter* BattleCharacter = BoundBattlePawn.Get();
	const bool bIsCurrentPawn = BattleCharacter && BattleCharacter == GetPawn();
	const float CurrentHealth = bIsCurrentPawn ? BattleCharacter->GetCurrentHealth() : -1.0f;
	const float MaxHealth = bIsCurrentPawn ? BattleCharacter->GetMaxHealth() : 0.0f;
	const bool bHasHealthSnapshot = FMath::IsFinite(CurrentHealth) && CurrentHealth >= 0.0f
		&& FMath::IsFinite(MaxHealth) && MaxHealth > 0.0f;
	const bool bHealthDecreased = bFromHealthNotification && bHasHealthSnapshot
		&& LastObservedBattleHealth > CurrentHealth;
	LastObservedBattleHealth = bHasHealthSnapshot ? CurrentHealth : -1.0f;

	if (!IsValid(BattleHUD))
	{
		return;
	}

	UpdateBattleHUDHealth(bHasHealthSnapshot ? CurrentHealth : 0.0f, bHasHealthSnapshot ? MaxHealth : 0.0f);
	if (bHealthDecreased)
	{
		UpdateBattleHUDDamageFeedback();
	}
}

void ABattlePlayerController::HandleWeaponStateChanged()
{
	UBattleWeaponComponent* WeaponComponent = BoundWeaponComponent.Get();
	const ABattleCharacter* BattleCharacter = BoundBattlePawn.Get();
	if (!IsValid(WeaponComponent) || !IsValid(BattleCharacter) || BattleCharacter != GetPawn())
	{
		UpdateBattleHUDAmmo(0, 0);
		RefreshReloadHUD();
		return;
	}

	UpdateBattleHUDAmmo(WeaponComponent->GetMagazineAmmo(), WeaponComponent->GetReserveAmmo());

	RefreshReloadHUD();
}

void ABattlePlayerController::RefreshReloadHUD()
{
	UBattleWeaponComponent* WeaponComponent = BoundWeaponComponent.Get();
	ABattleCharacter* BattleCharacter = BoundBattlePawn.Get();
	UWorld* World = GetWorld();
	const ABattleGameState* RoundGameState = MatchPhaseGameState.Get();
	const double ReloadStart = WeaponComponent ? WeaponComponent->GetReloadStartServerTime() : 0.0;
	const bool bFromPreviousRound = RoundGameState && RoundGameState->GetRoundIdentity().IsValid()
		&& ReloadStart < RoundGameState->GetRoundIdentity().ServerStartTime;
	if (!IsValid(WeaponComponent) || !IsValid(BattleCharacter) || BattleCharacter != GetPawn()
		|| BattleCharacter->IsBattleDead() || !World || !WeaponComponent->IsReloading() || bFromPreviousRound)
	{
		if (World)
		{
			World->GetTimerManager().ClearTimer(ReloadHUDTimer);
		}
		UpdateBattleHUDReload(false, 0.0f);
		return;
	}

	FTimerManager& TimerManager = World->GetTimerManager();
	if (!TimerManager.TimerExists(ReloadHUDTimer))
	{
		TimerManager.SetTimer(ReloadHUDTimer, this, &ABattlePlayerController::RefreshReloadHUD, 0.05f, true);
	}

	const float ReloadDuration = BattleCharacter->GetWeaponReloadDuration();
	const AGameStateBase* GameState = World->GetGameState();
	if (ReloadDuration <= 0.0f || !GameState)
	{
		UpdateBattleHUDReload(true, 0.0f);
		return;
	}

	const double ServerNow = static_cast<double>(GameState->GetServerWorldTimeSeconds());
	const double Elapsed = FMath::Max(0.0, ServerNow - ReloadStart);
	const float Progress = FMath::Clamp(static_cast<float>(Elapsed / ReloadDuration), 0.0f, 1.0f);
	UpdateBattleHUDReload(true, Progress);
}

void ABattlePlayerController::ResetBattleHUDCombatFeedback()
{
	if (IsValid(BattleHUD))
	{
		BattleHUD->ResetCombatFeedback();
	}
}

void ABattlePlayerController::HandleBoundPawnDestroyed(AActor* DestroyedActor)
{
	if (DestroyedActor != BoundBattlePawn.Get())
	{
		return;
	}

	UnbindFromBattlePawn();
}
