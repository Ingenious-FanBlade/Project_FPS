// Copyright Epic Games, Inc. All Rights Reserved.

#include "Battle/BattlePlayerState.h"
#include "Net/UnrealNetwork.h"

ABattlePlayerState::ABattlePlayerState()
{
	// 玩家公共状态需要复制到所有客户端（记分板与队伍识别）。
	bReplicates = true;
}

void ABattlePlayerState::SetTeam(EBattleTeamId InTeamId)
{
	// 只有服务器可以提交队伍。
	if (!HasAuthority() || TeamId == InTeamId)
	{
		return;
	}

	TeamId = InTeamId;
	OnTeamChanged.Broadcast();
}

void ABattlePlayerState::OnRep_TeamId()
{
	OnTeamChanged.Broadcast();
}

void ABattlePlayerState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME(ABattlePlayerState, TeamId);
	DOREPLIFETIME(ABattlePlayerState, Kills);
	DOREPLIFETIME(ABattlePlayerState, Deaths);
}
