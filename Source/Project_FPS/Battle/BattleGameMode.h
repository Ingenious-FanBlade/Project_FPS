// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Project_FPSGameMode.h"
#include "BattleTypes.h"
#include "UObject/SoftObjectPtr.h"
#include "BattleGameMode.generated.h"

class ABattleCharacter;
class ABattleGameState;
class ABattlePlayerController;
class ABattlePlayerState;

/**
 * 正式对战 GameMode（F08-01 的服务器规则持有方）。
 *
 * 基类为 AProject_FPSGameMode，不继承 AShooterGameMode：后者携带模板队伍比分、
 * 本地 UI 创建和 PvE NPC 开关，与本模块的复制比赛状态冲突。
 *
 * S1 范围：M1 所需的阶段许可查询（CanAttack／CanRespawn／CanMove）、RoundId
 * 生成入口与阶段推进骨架 Waiting -> Countdown -> InProgress。
 * 比分、胜负、计分、结算、分队、匹配均属 M2。
 *
 * 可由蓝图子类设置 Default Pawn Class，也兼容直接指定本原生类的旧联调入口。
 */
UCLASS(config = Game)
class PROJECT_FPS_API ABattleGameMode : public AProject_FPSGameMode
{
	GENERATED_BODY()

public:

	/** Constructor; binds the Battle GameState, PlayerState and PlayerController classes. */
	ABattleGameMode();

public:

	/**
	 * 当前阶段是否允许该玩家攻击。
	 * 执行端：仅服务器。客户端不得据此改动本地权威状态。
	 * 本函数只判断阶段；存活、生命期与弹药由 F05-03／F06 叠加检查。
	 */
	UFUNCTION(BlueprintCallable, Category = "Battle|Match")
	bool CanAttack(const ABattlePlayerState* InPlayerState) const;

	/** F06-05：停止所有待执行重生并清快照；M2 比赛结束事件接入。执行端：仅服务器。 */
	UFUNCTION(BlueprintCallable, Category = "Battle|Respawn")
	void StopPendingRespawns(const FString& Reason);

	/**
	 * 当前阶段是否允许该玩家换弹。
	 * 执行端：仅服务器。
	 * 与 CanAttack 当前取值相同，但作为独立契约存在：设计若调整换弹时机只改此函数。
	 */
	UFUNCTION(BlueprintCallable, Category = "Battle|Match")
	bool CanReload(const ABattlePlayerState* InPlayerState) const;

	/**
	 * 当前阶段是否允许该玩家重生。执行端：仅服务器。
	 * 本函数只判断阶段；重生计时、安全出生点与生命期由 F06-04 负责。
	 */
	UFUNCTION(BlueprintCallable, Category = "Battle|Match")
	bool CanRespawn(const ABattlePlayerState* InPlayerState) const;

	/** 当前阶段是否允许该玩家移动（冲刺跟随此许可）。执行端：仅服务器。 */
	UFUNCTION(BlueprintCallable, Category = "Battle|Match")
	bool CanMove(const ABattlePlayerState* InPlayerState) const;

	/** 返回当前复制的对局标识。两端可读。 */
	UFUNCTION(BlueprintPure, Category = "Battle|Match")
	FBattleRoundIdentity GetRoundIdentity() const;

	/** 返回当前阶段。两端可读。 */
	UFUNCTION(BlueprintPure, Category = "Battle|Match")
	EBattleMatchPhase GetMatchPhase() const;

	//~Begin M2 调试入口（不进入 Shipping）
	/**
	 * 调试用：强制推进到下一局。
	 * 生成新 RoundId 并把阶段重置为 InProgress，用于在没有完成地图重载前
	 * 验证"拒绝上一局请求"（StaleRound）逻辑。
	 * 执行端：仅服务器。返回是否成功。
	 */
	UFUNCTION(BlueprintCallable, Category = "Battle|Match|Debug")
	bool ForceAdvanceRound();
	//~End M2 调试入口

	/** 角色死亡后由 Character 调用：启动权威重生调度（服务器）。 */
	void NotifyCharacterDied(ABattleCharacter* DeadCharacter);

protected:

	/** 在首次生成玩家前解析未由 GameMode 蓝图指定的默认 Pawn 类。 */
	virtual void InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage) override;

	/** GameState 就绪后建立第一局标识与初始阶段。 */
	virtual void PostInitializeComponents() override;

	/** 玩家进入：M1 直连模式下推进阶段骨架。 */
	virtual void PostLogin(APlayerController* NewPlayer) override;

	/** 玩家离开：记录退出并清理该玩家角色相关状态（最小实现）。AGameModeBase 的退出钩子是 Logout。 */
	virtual void Logout(AController* Exiting) override;

	/** 返回 Battle GameState，未就绪时为 nullptr。 */
	ABattleGameState* GetBattleGameState() const;

	/** 生成新的 RoundId 并写入 GameState。M2 的 F08-05 在重置完成后调用。 */
	void AdvanceRoundId();

	/** 请求进入指定阶段并写入截止时间。执行端：仅服务器。 */
	void SetMatchPhase(EBattleMatchPhase NewPhase, double PhaseDurationSeconds);

	/** 倒计时完成回调：Countdown -> InProgress。 */
	void OnCountdownFinished();

	/** 返回当前服务器世界时间的秒数。 */
	double GetServerTimeSeconds() const;



protected:

	/** DefaultPawnClass 未设置时使用的角色蓝图类，配置在 DefaultGame.ini。 */
	UPROPERTY(Config)
	TSoftClassPtr<ABattleCharacter> FallbackPawnClass;

	/** M1 直连联调：Waiting -> Countdown -> InProgress。M3 由匹配名单替代。 */
	UPROPERTY(EditDefaultsOnly, Config, Category = "Battle|M1 Debug")
	bool bAllowDirectConnectAutoStart = true;

	/** M1 直连模式下视为已达成的名单人数。M3 由匹配名单替代。 */
	UPROPERTY(EditDefaultsOnly, Config, Category = "Battle|M1 Debug")
	int32 DirectConnectExpectedPlayers = 2;

	/** 开局倒计时长度（秒），与玩法文档 5 秒基线一致。 */
	UPROPERTY(EditDefaultsOnly, Config, Category = "Battle|M1 Debug")
	float StartCountdownSeconds = 5.0f;

	/** 实例内递增的对局序号。 */
	int32 NextRoundId = 1;

	/** 倒计时计时器。 */
	FTimerHandle CountdownTimer;

	/** 每玩家重生调度。 */
	struct FRespawnSchedule
	{
		TWeakObjectPtr<ABattlePlayerController> Controller;
		TWeakObjectPtr<ABattleCharacter> DeadPawn;
		int32 RoundId = 0;
		int32 NextLifeIndex = 1;
		FTimerHandle Timer;
	};
	TMap<TWeakObjectPtr<ABattlePlayerController>, FRespawnSchedule> RespawnSchedules;

	/** 重生延迟（玩法设计第 5 节：3 秒）。 */
	UPROPERTY(EditDefaultsOnly, Config, Category = "Battle|Respawn")
	float RespawnDelaySeconds = 3.0f;

	void OnRespawnTimer(TWeakObjectPtr<ABattlePlayerController> ControllerPtr, int32 RoundId);
	void CancelRespawnSchedule(ABattlePlayerController* Controller, const TCHAR* Reason);
	void CancelAllRespawnSchedules(const TCHAR* Reason);
};
