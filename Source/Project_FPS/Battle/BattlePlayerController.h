// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Battle/BattleTypes.h"
#include "Project_FPSPlayerController.h"
#include "BattlePlayerController.generated.h"

class ABattleCharacter;
class ABattleGameState;
class ABattlePlayerState;
class AGameStateBase;
class UBattleHUDWidget;
class UBattleMenuWidget;
class UBattleWeaponComponent;
class UShooterBulletCounterUI;
class UWorld;

/** 拥有者可见的服务端重生调度快照。空快照的字段均为默认值。 */
USTRUCT()
struct FBattleRespawnSnapshot
{
	GENERATED_BODY()

	UPROPERTY()
	int32 RoundId = 0;

	UPROPERTY()
	TObjectPtr<ABattleCharacter> DeadPawn = nullptr;

	UPROPERTY()
	double RespawnEndServerTime = 0.0;
};

/** 拥有者可见的服务器重生保护快照。空快照字段均为默认值。 */
USTRUCT()
struct FBattleProtectionSnapshot
{
	GENERATED_BODY()

	UPROPERTY()
	int32 RoundId = 0;

	UPROPERTY()
	TObjectPtr<ABattleCharacter> ProtectedPawn = nullptr;

	UPROPERTY()
	int32 LifeIndex = 0;

	UPROPERTY()
	double EndServerTime = 0.0;
};

/**
 * 正式对战玩家控制器（F08-01 的连接宿主）。
 *
 * 基类为 AProject_FPSPlayerController，避免继承模板控制器里的随机重生、
 * 队伍标记与模板 HUD 伪数据适配。
 *
 * S1 迁移 Battle HUD 生命周期（与 F09-01 原生控件共用同一控件类与 Lua 流程）：
 * 创建、更新与本地预览。不迁移 AShooterPlayerController::OnPawnDestroyed 的
 * 模板重生逻辑；重生由 F06-04 统一调度。
 */
UCLASS(config = Game)
class PROJECT_FPS_API ABattlePlayerController : public AProject_FPSPlayerController
{
	GENERATED_BODY()

public:

	/** Constructor */
	ABattlePlayerController();

	virtual bool IsMoveInputIgnored() const override;
	virtual bool IsLookInputIgnored() const override;

	/** Local input gate shared by the menu and the owning pawn's input handlers. */
	UFUNCTION(BlueprintPure, Category = "Battle Menu")
	bool IsBattleMenuBlockingInput() const { return BattleMenu != nullptr || bLeavingBattle; }

	UFUNCTION(BlueprintCallable, Category = "Battle Menu")
	void CloseBattleMenu();

	UFUNCTION(BlueprintCallable, Category = "Battle Menu")
	void ConfirmLeaveBattle();

	/** 服务器在当前 Pawn 确认死亡后发布重生截止时间，使用 GameState 的服务器秒。 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Battle|Respawn")
	bool SetRespawnSnapshot(int32 RoundId, ABattleCharacter* DeadPawn, double RespawnEndServerTime);

	/** 服务器取消或完成指定回合和 Pawn 的调度，允许在接管新 Pawn 后调用。 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Battle|Respawn")
	void ClearRespawnSnapshot(int32 RoundId, ABattleCharacter* DeadPawn);
	/** 服务器发布/更新保护截止时间。执行端：仅服务器。 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Battle|Protection")
	void SetProtectionSnapshot(int32 RoundId, ABattleCharacter* ProtectedPawn, int32 LifeIndex, double EndServerTime);

	/** 服务器清除保护快照（主动取消、阵亡、阶段退出、切 Pawn）。执行端：仅服务器。 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Battle|Protection")
	void ClearProtectionSnapshot(const FString& Reason);

public:

	/** 更新本地 HUD 的生命显示。不改变玩法状态；权威生命由 F06 提供。 */
	UFUNCTION(BlueprintCallable, Category = "Battle HUD")
	void UpdateBattleHUDHealth(float CurrentHealth, float MaxHealth);

	/** 更新本地 HUD 的弹药显示。不消耗弹药；权威弹药由 F05 提供。 */
	UFUNCTION(BlueprintCallable, Category = "Battle HUD")
	void UpdateBattleHUDAmmo(int32 MagazineAmmo, int32 ReserveAmmo);

	/** 更新本地 HUD 的换弹显示，进度归一化到 0-1。 */
	UFUNCTION(BlueprintCallable, Category = "Battle HUD")
	void UpdateBattleHUDReload(bool bIsReloading, float NormalizedProgress);

	/** 仅在外部权威流程确认有效命中后显示短暂命中标记。 */
	UFUNCTION(BlueprintCallable, Category = "Battle HUD")
	void UpdateBattleHUDHitConfirmed();

	/** 仅在外部权威流程确认受伤后显示短暂受伤反馈。 */
	UFUNCTION(BlueprintCallable, Category = "Battle HUD")
	void UpdateBattleHUDDamageFeedback();

	/** 显示外部根据服务器截止时间计算的非负重生剩余秒数。 */
	UFUNCTION(BlueprintCallable, Category = "Battle HUD")
	void UpdateBattleHUDDeath(bool bIsDead, float RemainingSeconds);

	/** 显示外部根据服务器截止时间计算的非负保护剩余秒数。 */
	UFUNCTION(BlueprintCallable, Category = "Battle HUD")
	void UpdateBattleHUDProtection(bool bProtected, float RemainingSeconds);

	/** 本地控制台命令：HUDPreview 1 启用隔离预览，HUDPreview 0 恢复正式数据。 */
	UFUNCTION(Exec)
	void HUDPreview(bool bEnabled);

	/** 本地控制台命令：0 自动循环，1-9 选择固定预览状态。 */
	UFUNCTION(Exec)
	void HUDPreviewState(int32 StateIndex);

	/**
	 * 本地调试命令：模拟一次开火请求，走完整 Server_Fire 校验链。
	 *
	 * @param Count         发送次数，限制在 1..32。
	 * @param RoundIdOffset 提交时对当前 RoundId 施加的偏移（默认 0）。
	 *                      传 -1 可稳定复现 `StaleRound`，用于验证拒绝上一局请求。
	 *
	 * Exec 放在 PlayerController 上才能在窗口控制台被直接接收（Pawn 不是命令接收者）。
	 * 实现仅在非 Shipping 构建中提供（见 BattlePlayerController.cpp）。
	 */
	UFUNCTION(Exec)
	void BattleTestFire(int32 Count = 1, int32 RoundIdOffset = 0);

	/** 本地调试命令：模拟一次换弹请求，走完整 Server_Reload 校验链。 */
	UFUNCTION(Exec)
	void BattleTestReload();

	/** 本地调试命令：向前瞬移指定距离，用于验证服务端位移校验与拉回。 */
	UFUNCTION(Exec)
	void BattleTestTeleport(float Distance = 1000.0f);

	/**
	 * 本地调试命令：强制切换比赛阶段。
	 * 参数为 EBattleMatchPhase 的数值（0=None,1=Waiting,2=Countdown,3=InProgress,4=Ended,5=Aborted,6=Resetting）。
	 * 任意窗口可执行：客户端调用会经 Server RPC 转发到服务器执行。
	 */
	UFUNCTION(Exec)
	void BattleTestPhase(int32 PhaseValue);

	/**
	 * 本地调试命令：强制当前角色死亡，用于验证死亡清理（如换弹中断）。
	 * 任意窗口可执行：客户端调用会经 Server RPC 转发到服务器执行。
	 */
	UFUNCTION(Exec)
	void BattleTestKillSelf();

	/** 调试用：客户端请求服务器强制击杀自身角色。 */
	UFUNCTION(Server, Reliable)
	void Server_BattleTestKillSelf();

	/**
	 * 本地调试命令：把当前角色恢复为满血存活，便于反复测试死亡相关逻辑。
	 * 任意窗口可执行：客户端调用会经 Server RPC 转发到服务器执行。
	 */
	UFUNCTION(Exec)
	void BattleTestRevive();

	/** 调试用：客户端请求服务器复活自身角色。 */
	UFUNCTION(Server, Reliable)
	void Server_BattleTestRevive();

	/** 调试用：客户端请求服务器切换比赛阶段。 */
	UFUNCTION(Server, Reliable)
	void Server_BattleTestPhase(int32 PhaseValue);

	/**
	 * 本地调试命令：强制服务器推进到下一局（RoundId +1），用于验证拒绝上一局请求。
	 * 任意窗口可执行：客户端调用会经 Server RPC 转发到服务器执行。
	 */
	UFUNCTION(Exec)
	void BattleForceNewRound();

	/** 调试用：客户端请求服务器推进回合。 */
	UFUNCTION(Server, Reliable)
	void Server_BattleForceNewRound();

protected:

	virtual void BeginPlay() override;
	virtual void EndPlay(EEndPlayReason::Type EndPlayReason) override;
	virtual void PreClientTravel(const FString& PendingURL, ETravelType TravelType, bool bIsSeamlessTravel) override;
	virtual void PostSeamlessTravel() override;
	virtual void NotifyLoadedWorld(FName WorldPackageName, bool bFinalDest) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual void SetupInputComponent() override;
	virtual void OnPossess(APawn* InPawn) override;
	virtual void OnUnPossess() override;
	virtual void OnRep_Pawn() override;
	virtual void OnRep_PlayerState() override;
	virtual void InitPlayerState() override;
	virtual void CleanupPlayerState() override;
	virtual void AcknowledgePossession(APawn* P) override;

	/**
	 * 输入映射上下文与触控控件由父类 AProject_FPSPlayerController 提供
	 * （DefaultMappingContexts、MobileExcludedMappingContexts、
	 * MobileControlsWidgetClass、MobileControlsWidget），本类直接复用，不重复声明。
	 */

	/** 弃用兼容字段：保留以兼容既有蓝图默认值，本类不创建旧控件。 */
	UPROPERTY(EditAnywhere, Category = "Battle HUD|UI")
	TSubclassOf<UShooterBulletCounterUI> BulletCounterUIClass;

	/** Battle HUD 控件类。 */
	UPROPERTY(EditAnywhere, Category = "Battle HUD|UI")
	TSubclassOf<UBattleHUDWidget> BattleHUDClass;

	/** 本地开发预览开关，默认关闭，不发送任何玩法请求或 RPC。 */
	UPROPERTY(EditAnywhere, Config, Category = "Battle HUD|Development")
	bool bEnableBattleHUDPreview = false;

	/** Battle HUD 实例。 */
	UPROPERTY()
	TObjectPtr<UBattleHUDWidget> BattleHUD;

	/** 确保本地玩家创建且仅创建一个 Battle HUD。 */
	void EnsureBattleHUD();

	/** 将当前正式 Battle Pawn 的生命和武器状态接入本地 HUD。 */
	void RefreshPawnBinding();

	/** 解除旧 Pawn 的绑定并清除生命、弹药、换弹与战斗反馈。 */
	void UnbindFromBattlePawn();

	/** 消费当前角色的权威血量变化通知。 */
	void HandleCurrentHealthChanged();

	/** 刷新血量和比较基线。主动读取快照时只更新显示。 */
	void RefreshHealthHUD(bool bFromHealthNotification = false);

	/** 从武器组件读取同一帧完整快照并刷新弹药与换弹显示。 */
	void HandleWeaponStateChanged();

	/** 根据同步服务器时间刷新换弹进度。 */
	void RefreshReloadHUD();

	/** 清理 F09-03 的本地短暂表现、死亡和保护状态。 */
	void ResetBattleHUDCombatFeedback();

	/** 旧 Pawn 销毁时立即清理绑定，避免等待复制状态更新。 */
	UFUNCTION()
	void HandleBoundPawnDestroyed(AActor* DestroyedActor);

	TWeakObjectPtr<ABattleCharacter> BoundBattlePawn;
	TWeakObjectPtr<UBattleWeaponComponent> BoundWeaponComponent;
	float LastObservedBattleHealth = -1.0f;
	FTimerHandle ReloadHUDTimer;

private:
	void OpenBattleMenu();

	void BindTeamPlayerState(ABattlePlayerState* NewPlayerState);
	void RefreshTeamHUD();
	TWeakObjectPtr<ABattlePlayerState> BoundTeamPlayerState;

	UPROPERTY(ReplicatedUsing = OnRep_RespawnSnapshot)
	FBattleRespawnSnapshot RespawnSnapshot;

	UFUNCTION()
	void OnRep_RespawnSnapshot();
	
	UPROPERTY(ReplicatedUsing = OnRep_ProtectionSnapshot)
	FBattleProtectionSnapshot ProtectionSnapshot;

	UFUNCTION()
	void OnRep_ProtectionSnapshot();

	void RefreshProtectionHUD();

	FTimerHandle ProtectionHUDTimer;

	UFUNCTION()
	void RefreshRespawnHUD();

	FTimerHandle RespawnHUDTimer;
	TWeakObjectPtr<ABattleCharacter> PreviousRoundDeadPawn;

	UPROPERTY(Transient)
	TObjectPtr<UBattleMenuWidget> BattleMenu;

	bool bLeavingBattle = false;

	void BindMatchPhaseHUD();
	void UnbindMatchPhaseHUD();
	void BindMatchPhaseGameState(AGameStateBase* GameState);
	void RefreshMatchPhaseHUD();

	UFUNCTION()
	void HandleMatchPhaseChanged(EBattleMatchPhase NewPhase);

	UFUNCTION()
	void HandleRoundIdentityChanged();

	TWeakObjectPtr<UWorld> MatchPhaseWorld;
	TWeakObjectPtr<ABattleGameState> MatchPhaseGameState;
	int32 LastHUDRoundId = 0;
	FDelegateHandle GameStateSetHandle;
	FTimerHandle MatchCountdownHUDTimer;
};
