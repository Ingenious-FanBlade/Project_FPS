// Copyright Epic Games, Inc. All Rights Reserved.

#include "Battle/BattleGameMode.h"
#include "Battle/BattleCharacter.h"
#include "Battle/BattleGameState.h"
#include "Battle/BattlePlayerController.h"
#include "Battle/BattlePlayerState.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "Project_FPS.h"

ABattleGameMode::ABattleGameMode()
{
	GameStateClass = ABattleGameState::StaticClass();
	PlayerStateClass = ABattlePlayerState::StaticClass();
	PlayerControllerClass = ABattlePlayerController::StaticClass();
	DefaultPawnClass = nullptr;
}

void ABattleGameMode::InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)
{
	if (!DefaultPawnClass)
	{
		DefaultPawnClass = FallbackPawnClass.LoadSynchronous();
		if (!DefaultPawnClass)
		{
			UE_LOG(LogProject_FPS, Error, TEXT("%s: No default Pawn class. Check FallbackPawnClass in DefaultGame.ini (current value: %s)."),
				*GetName(), *FallbackPawnClass.ToString());
		}
	}

	Super::InitGame(MapName, Options, ErrorMessage);
}

void ABattleGameMode::PostInitializeComponents()
{
	Super::PostInitializeComponents();

	// 此时 GameState 已创建，建立第一局标识与初始阶段。
	AdvanceRoundId();
	SetMatchPhase(EBattleMatchPhase::Waiting, 0.0);

	if (!GetBattleGameState())
	{
		UE_LOG(LogProject_FPS, Error, TEXT("ABattleGameMode: BattleGameState is not available after initialization."));
	}
}

void ABattleGameMode::PostLogin(APlayerController* NewPlayer)
{
	Super::PostLogin(NewPlayer);

	// 直连／Listen Server 联调：PIE 与独立进程（-listen／打包）都按红蓝交替自动分队。
	// 仅在允许直连自动开局时生效；M3 由匹配名单与 F03 入场流程替代。
	const UWorld* MatchWorld = GetWorld();
	const ABattleGameState* BattleState = GetBattleGameState();
	ABattlePlayerState* JoiningPlayer = NewPlayer ? NewPlayer->GetPlayerState<ABattlePlayerState>() : nullptr;
	if (bAllowDirectConnectAutoStart && MatchWorld && BattleState && JoiningPlayer
		&& !JoiningPlayer->IsOnlyASpectator() && JoiningPlayer->GetTeam() == EBattleTeamId::None)
	{
		int32 RedCount = 0;
		int32 BlueCount = 0;
		for (const APlayerState* Player : BattleState->PlayerArray)
		{
			const ABattlePlayerState* BattlePlayer = Cast<ABattlePlayerState>(Player);
			if (BattlePlayer && !BattlePlayer->IsOnlyASpectator())
			{
				RedCount += BattlePlayer->GetTeam() == EBattleTeamId::Red;
				BlueCount += BattlePlayer->GetTeam() == EBattleTeamId::Blue;
			}
		}

		const EBattleTeamId Team = RedCount <= BlueCount ? EBattleTeamId::Red : EBattleTeamId::Blue;
		JoiningPlayer->SetTeam(Team);
		UE_LOG(LogProject_FPS, Display, TEXT("Direct-connect team: PlayerId=%d Team=%s WorldType=%d"),
			JoiningPlayer->GetPlayerId(), Team == EBattleTeamId::Red ? TEXT("Red") : TEXT("Blue"),
			static_cast<int32>(MatchWorld->WorldType));
	}

	// M1 直连联调：Waiting 阶段凑够配置人数后自动进入倒计时。
	// M3 起由 F03 的入场就绪与名单替代此路径。
	if (GetMatchPhase() == EBattleMatchPhase::Waiting
		&& bAllowDirectConnectAutoStart
		&& GetNumPlayers() >= DirectConnectExpectedPlayers)
	{
		SetMatchPhase(EBattleMatchPhase::Countdown, static_cast<double>(StartCountdownSeconds));

		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().SetTimer(
				CountdownTimer, this, &ABattleGameMode::OnCountdownFinished, StartCountdownSeconds, false);
		}
	}
}

void ABattleGameMode::Logout(AController* Exiting)
{
	// 最小退出清理：记录退出信息，并清理该玩家角色残留的换弹/移动状态。
	// 角色自身 EndPlay 会停止换弹计时器并取消换弹；这里补充日志与安全兜底。
	const ABattleGameState* BattleState = GetBattleGameState();

	FString PlayerName = TEXT("<unknown>");
	if (Exiting)
	{
		if (const APlayerState* PlayerState = Exiting->GetPlayerState<APlayerState>())
		{
			PlayerName = PlayerState->GetPlayerName();
		}
	}

	const int32 RemainingPlayers = BattleState ? BattleState->PlayerArray.Num() : 0;

	if (ABattlePlayerController* BattleController = Cast<ABattlePlayerController>(Exiting))
	{
		if (APawn* Pawn = BattleController->GetPawn())
		{
			if (ABattleCharacter* BattleCharacter = Cast<ABattleCharacter>(Pawn))
			{
				BattleCharacter->InterruptReload(TEXT("Logout"));
			}
		}
	}

	UE_LOG(LogProject_FPS, Log, TEXT("Battle player logout: Player=%s RemainingPlayers=%d Phase=%s"),
		*PlayerName, RemainingPlayers,
		BattleState ? *StaticEnum<EBattleMatchPhase>()->GetNameStringByValue(static_cast<int64>(BattleState->GetMatchPhase())) : TEXT("?"));

	Super::Logout(Exiting);
}

void ABattleGameMode::OnCountdownFinished()
{
	// 倒计时结束进入对局；M2 将在此处接入正式开局规则（分队与出生许可）。
	SetMatchPhase(EBattleMatchPhase::InProgress, 0.0);
}

bool ABattleGameMode::CanAttack(const ABattlePlayerState* InPlayerState) const
{
	// 只判断阶段；存活、生命期与弹药由调用方（F05-03／F06）叠加检查。
	(void)InPlayerState;

	switch (GetMatchPhase())
	{
	case EBattleMatchPhase::InProgress:
		return true;

	case EBattleMatchPhase::None:
	case EBattleMatchPhase::Waiting:
	case EBattleMatchPhase::Countdown:
	case EBattleMatchPhase::Ended:
	case EBattleMatchPhase::Aborted:
	case EBattleMatchPhase::Resetting:
	default:
		return false;
	}
}

bool ABattleGameMode::CanReload(const ABattlePlayerState* InPlayerState) const
{
	// 只判断阶段；可换弹判断、弹药与换弹状态由 F05-05 叠加检查。
	(void)InPlayerState;

	switch (GetMatchPhase())
	{
	case EBattleMatchPhase::InProgress:
		return true;

	case EBattleMatchPhase::None:
	case EBattleMatchPhase::Waiting:
	case EBattleMatchPhase::Countdown:
	case EBattleMatchPhase::Ended:
	case EBattleMatchPhase::Aborted:
	case EBattleMatchPhase::Resetting:
	default:
		return false;
	}
}

bool ABattleGameMode::CanRespawn(const ABattlePlayerState* InPlayerState) const
{
	// 只判断阶段；重生计时与出生点由 F06-04 负责。
	(void)InPlayerState;

	switch (GetMatchPhase())
	{
	case EBattleMatchPhase::InProgress:
		return true;

	case EBattleMatchPhase::None:
	case EBattleMatchPhase::Waiting:
	case EBattleMatchPhase::Countdown:
	case EBattleMatchPhase::Ended:
	case EBattleMatchPhase::Aborted:
	case EBattleMatchPhase::Resetting:
	default:
		return false;
	}
}

bool ABattleGameMode::CanMove(const ABattlePlayerState* InPlayerState) const
{
	// Waiting 允许移动与观察；Countdown 与阶段结束类状态禁止移动。
	// 冲刺跟随本许可，不单独判定。
	(void)InPlayerState;

	switch (GetMatchPhase())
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

FBattleRoundIdentity ABattleGameMode::GetRoundIdentity() const
{
	if (const ABattleGameState* BattleGameState = GetBattleGameState())
	{
		return BattleGameState->GetRoundIdentity();
	}

	return FBattleRoundIdentity();
}

EBattleMatchPhase ABattleGameMode::GetMatchPhase() const
{
	if (const ABattleGameState* BattleGameState = GetBattleGameState())
	{
		return BattleGameState->GetMatchPhase();
	}

	return EBattleMatchPhase::None;
}

ABattleGameState* ABattleGameMode::GetBattleGameState() const
{
	return GetGameState<ABattleGameState>();
}

void ABattleGameMode::AdvanceRoundId()
{
	ABattleGameState* BattleGameState = GetBattleGameState();
	if (!BattleGameState)
	{
		// InitGame 期间 GameState 可能尚未就绪；RoundId 在后续提交时补发。
		UE_LOG(LogProject_FPS, Warning, TEXT("ABattleGameMode::AdvanceRoundId: GameState not ready."));
		return;
	}

	FBattleRoundIdentity NewIdentity;
	NewIdentity.RoundId = NextRoundId++;
	// M1 使用本地占位 MatchId；M3 起由大厅／匹配服务注入。
	NewIdentity.MatchId = FGuid::NewGuid();
	NewIdentity.ServerStartTime = GetServerTimeSeconds();

	BattleGameState->SetRoundIdentity(NewIdentity);
}

bool ABattleGameMode::ForceAdvanceRound()
{
	// 调试入口：仅服务器可推进回合。
	if (!HasAuthority())
	{
		UE_LOG(LogProject_FPS, Warning, TEXT("ForceAdvanceRound: ignored on non-authority."));
		return false;
	}

	ABattleGameState* BattleGameState = GetBattleGameState();
	if (!BattleGameState)
	{
		UE_LOG(LogProject_FPS, Error, TEXT("ForceAdvanceRound: BattleGameState is not available."));
		return false;
	}

	const int32 PreviousRoundId = BattleGameState->GetRoundIdentity().RoundId;

	// 走与正式流程相同的入口，保证 RoundId、MatchId 与开局时间一致推进。
	AdvanceRoundId();

	// 阶段回到 InProgress，便于继续发送开火请求验证拒绝逻辑。
	SetMatchPhase(EBattleMatchPhase::InProgress, 0.0);

	UE_LOG(LogTemp, Warning, TEXT("ForceAdvanceRound: RoundId %d -> %d, phase forced to InProgress."),
		PreviousRoundId, BattleGameState->GetRoundIdentity().RoundId);

	return true;
}

void ABattleGameMode::SetMatchPhase(EBattleMatchPhase NewPhase, double PhaseDurationSeconds)
{
	ABattleGameState* BattleGameState = GetBattleGameState();
	if (!BattleGameState)
	{
		UE_LOG(LogProject_FPS, Warning, TEXT("ABattleGameMode::SetMatchPhase: GameState not ready."));
		return;
	}

	const double EndTime = (PhaseDurationSeconds > 0.0)
		? GetServerTimeSeconds() + PhaseDurationSeconds
		: 0.0;

	BattleGameState->SetMatchPhase(NewPhase, EndTime);
}

double ABattleGameMode::GetServerTimeSeconds() const
{
	const UWorld* World = GetWorld();
	return World ? static_cast<double>(World->GetTimeSeconds()) : 0.0;
}
