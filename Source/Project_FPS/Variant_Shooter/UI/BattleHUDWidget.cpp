// Copyright Epic Games, Inc. All Rights Reserved.

#include "BattleHUDWidget.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ProgressBar.h"
#include "Components/Spacer.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/World.h"
#include "TimerManager.h"

#define LOCTEXT_NAMESPACE "BattleHUDWidget"

namespace
{
	UTextBlock* MakeText(UWidgetTree* WidgetTree, const FName Name, const FText& Text, int32 FontSize)
	{
		UTextBlock* TextBlock = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), Name);
		TextBlock->SetText(Text);
		TextBlock->SetColorAndOpacity(FSlateColor(FLinearColor::White));
		TextBlock->SetShadowOffset(FVector2D(1.0f, 1.0f));
		TextBlock->SetShadowColorAndOpacity(FLinearColor(0.0f, 0.0f, 0.0f, 0.8f));
		FSlateFontInfo Font = TextBlock->GetFont();
		Font.Size = FontSize;
		TextBlock->SetFont(Font);
		return TextBlock;
	}

	UBorder* MakePanel(UWidgetTree* WidgetTree, const FName Name)
	{
		UBorder* Panel = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), Name);
		Panel->SetBrushColor(FLinearColor(0.015f, 0.025f, 0.04f, 0.82f));
		Panel->SetPadding(FMargin(16.0f, 12.0f));
		return Panel;
	}
}

FString UBattleHUDWidget::GetModuleName_Implementation() const
{
	return TEXT("Client.UI.BattleHUD");
}

void UBattleHUDWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	BuildNativeLayout();
	BP_StartHUDFlow(bDevelopmentPreviewEnabled);
}

void UBattleHUDWidget::NativeDestruct()
{
	StopCombatFeedbackTimer();
	BP_StopHUDFlow();
	Super::NativeDestruct();
}

void UBattleHUDWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	if (bDevelopmentPreviewEnabled)
	{
		BP_TickHUDFlow(InDeltaTime);
	}
}

void UBattleHUDWidget::ReceiveHealthState(float CurrentHealth, float MaxHealth)
{
	BP_ReceiveHealthState(CurrentHealth, MaxHealth);
}

void UBattleHUDWidget::ReceiveAmmoState(int32 MagazineAmmo, int32 ReserveAmmo)
{
	BP_ReceiveAmmoState(MagazineAmmo, ReserveAmmo);
}

void UBattleHUDWidget::ReceiveReloadState(bool bIsReloading, float NormalizedProgress)
{
	BP_ReceiveReloadState(bIsReloading, NormalizedProgress);
}

void UBattleHUDWidget::ReceiveMatchPhase(EBattleMatchPhase Phase, int32 RemainingSeconds)
{
	BP_ReceiveMatchPhase(Phase, RemainingSeconds);
}

void UBattleHUDWidget::ReceiveTeamState(EBattleTeamId Team)
{
	BP_ReceiveTeamState(Team);
}

void UBattleHUDWidget::SetTeamDisplay(EBattleTeamId Team)
{
	UPanelWidget* TeamPanel = TeamText ? TeamText->GetParent() : nullptr;
	if (!TeamPanel)
	{
		return;
	}

	switch (Team)
	{
	case EBattleTeamId::Red:
		TeamText->SetText(LOCTEXT("LocalTeamRed", "红队"));
		TeamText->SetColorAndOpacity(FSlateColor(FLinearColor(1.0f, 0.48f, 0.46f)));
		break;
	case EBattleTeamId::Blue:
		TeamText->SetText(LOCTEXT("LocalTeamBlue", "蓝队"));
		TeamText->SetColorAndOpacity(FSlateColor(FLinearColor(0.47f, 0.74f, 1.0f)));
		break;
	default:
		TeamText->SetText(FText::GetEmpty());
		TeamText->SetVisibility(ESlateVisibility::Collapsed);
		TeamPanel->SetVisibility(ESlateVisibility::Collapsed);
		return;
	}
	TeamText->SetVisibility(ESlateVisibility::HitTestInvisible);
	TeamPanel->SetVisibility(ESlateVisibility::HitTestInvisible);
}

void UBattleHUDWidget::SetMatchPhaseDisplay(const FString& Prompt)
{
	if (MatchPhasePanel && MatchPhaseText)
	{
		MatchPhaseText->SetText(FText::FromString(Prompt));
		MatchPhasePanel->SetVisibility(Prompt.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
	}
}

void UBattleHUDWidget::ReceiveHitConfirmed()
{
	BP_ReceiveHitConfirmed();
	StartCombatFeedbackTimer();
}

void UBattleHUDWidget::ReceiveDamageFeedback()
{
	BP_ReceiveDamageFeedback();
	StartCombatFeedbackTimer();
}

void UBattleHUDWidget::StartCombatFeedbackTimer()
{
	UWorld* World = GetWorld();
	if (!World || World->bIsTearingDown || bDevelopmentPreviewEnabled)
	{
		return;
	}

	FTimerManager& TimerManager = World->GetTimerManager();
	if (!TimerManager.IsTimerActive(CombatFeedbackTimer))
	{
		LastCombatFeedbackUpdateTime = World->GetTimeSeconds();
		TimerManager.SetTimer(CombatFeedbackTimer, this, &UBattleHUDWidget::TickCombatFeedback, 1.0f / 60.0f, true);
	}
}

void UBattleHUDWidget::TickCombatFeedback()
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	const double Now = World->GetTimeSeconds();
	BP_TickHUDFlow(static_cast<float>(Now - LastCombatFeedbackUpdateTime));
	LastCombatFeedbackUpdateTime = Now;
	if ((!HitText || !HitText->IsVisible()) && (!DamageOverlay || !DamageOverlay->IsVisible()))
	{
		StopCombatFeedbackTimer();
	}
}

void UBattleHUDWidget::StopCombatFeedbackTimer()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(CombatFeedbackTimer);
	}
}

void UBattleHUDWidget::ReceiveDeathState(bool bIsDead, float RemainingSeconds)
{
	BP_ReceiveDeathState(bIsDead, RemainingSeconds);
}

void UBattleHUDWidget::ReceiveProtectionState(bool bProtected, float RemainingSeconds)
{
	BP_ReceiveProtectionState(bProtected, RemainingSeconds);
}

void UBattleHUDWidget::ResetCombatFeedback()
{
	StopCombatFeedbackTimer();
	BP_ResetCombatFeedback();
}

void UBattleHUDWidget::SetDevelopmentPreviewEnabled(bool bEnabled)
{
	StopCombatFeedbackTimer();
	bDevelopmentPreviewEnabled = bEnabled;
	BP_SetDevelopmentPreviewEnabled(bEnabled);
}

void UBattleHUDWidget::SetDevelopmentPreviewState(int32 StateIndex)
{
	BP_SetDevelopmentPreviewState(FMath::Clamp(StateIndex, 0, 9));
}

void UBattleHUDWidget::SetHealthDisplay(float CurrentHealth, float MaxHealth)
{
	if (!HealthText || !HealthBar)
	{
		return;
	}

	// 0 或非法上限表示当前没有可用的权威生命快照。该状态用于 Pawn 尚未就绪、
	// 生命组件未复制或旧 Pawn 已解绑时，避免继续显示上一生命期的数值。
	if (!FMath::IsFinite(CurrentHealth) || !FMath::IsFinite(MaxHealth) || MaxHealth <= 0.0f)
	{
		HealthText->SetText(LOCTEXT("HealthUnavailable", "生命  -- / --"));
		HealthBar->SetPercent(0.0f);
		HealthBar->SetFillColorAndOpacity(FLinearColor(0.15f, 0.78f, 0.35f, 1.0f));
		return;
	}

	const float SafeMaxHealth = MaxHealth;
	const float SafeCurrentHealth = FMath::Clamp(CurrentHealth, 0.0f, SafeMaxHealth);
	const float HealthPercent = SafeMaxHealth > 0.0f ? SafeCurrentHealth / SafeMaxHealth : 0.0f;

	HealthText->SetText(FText::Format(
		LOCTEXT("HealthFormat", "生命  {0} / {1}"),
		FText::AsNumber(FMath::RoundToInt(SafeCurrentHealth)),
		FText::AsNumber(FMath::RoundToInt(SafeMaxHealth))));
	HealthBar->SetPercent(HealthPercent);
	HealthBar->SetFillColorAndOpacity(HealthPercent > 0.3f
		? FLinearColor(0.15f, 0.78f, 0.35f, 1.0f)
		: FLinearColor(0.92f, 0.18f, 0.12f, 1.0f));
}

void UBattleHUDWidget::SetAmmoDisplay(int32 MagazineAmmo, int32 ReserveAmmo)
{
	if (!AmmoText)
	{
		return;
	}

	AmmoText->SetText(FText::Format(
		LOCTEXT("AmmoFormat", "弹药  {0} / {1}"),
		FText::AsNumber(FMath::Max(0, MagazineAmmo)),
		FText::AsNumber(FMath::Max(0, ReserveAmmo))));
}

void UBattleHUDWidget::SetReloadDisplay(bool bIsReloading, float NormalizedProgress)
{
	if (!ReloadText || !ReloadBar)
	{
		return;
	}

	const ESlateVisibility ReloadVisibility = bIsReloading
		? ESlateVisibility::HitTestInvisible
		: ESlateVisibility::Collapsed;
	ReloadText->SetVisibility(ReloadVisibility);
	ReloadBar->SetVisibility(ReloadVisibility);

	const float SafeProgress = FMath::Clamp(NormalizedProgress, 0.0f, 1.0f);
	ReloadBar->SetPercent(SafeProgress);
	ReloadText->SetText(FText::Format(
		LOCTEXT("ReloadFormat", "换弹中  {0}%"),
		FText::AsNumber(FMath::RoundToInt(SafeProgress * 100.0f))));
}

void UBattleHUDWidget::SetHitDisplay(bool bVisible)
{
	if (HitText)
	{
		HitText->SetVisibility(bVisible ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	}
}

void UBattleHUDWidget::SetDamageDisplay(float Opacity)
{
	if (DamageOverlay)
	{
		const float SafeOpacity = FMath::Clamp(Opacity, 0.0f, 0.35f);
		DamageOverlay->SetBrushColor(FLinearColor(0.8f, 0.025f, 0.025f, SafeOpacity));
		DamageOverlay->SetVisibility(SafeOpacity > 0.0f ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	}
}

void UBattleHUDWidget::SetDeathDisplay(bool bIsDead, float RemainingSeconds)
{
	if (!DeathPanel || !DeathText)
	{
		return;
	}

	const ESlateVisibility DeathVisibility = bIsDead ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed;
	DeathPanel->SetVisibility(DeathVisibility);
	if (UWidget* DeathOverlay = WidgetTree->FindWidget(TEXT("DeathOverlay")))
	{
		DeathOverlay->SetVisibility(DeathVisibility);
	}
	for (const FName Name : {FName(TEXT("CrosshairVertical")), FName(TEXT("CrosshairHorizontal"))})
	{
		if (UWidget* Crosshair = WidgetTree->FindWidget(Name))
		{
			Crosshair->SetVisibility(bIsDead ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
		}
	}

	if (bIsDead)
	{
		const bool bHasCountdown = FMath::IsFinite(RemainingSeconds) && RemainingSeconds > 0.0f;
		DeathText->SetText(bHasCountdown
			? FText::Format(LOCTEXT("RespawnCountdown", "已阵亡  ·  {0} 秒后重生"),
				FText::AsNumber(FMath::CeilToInt(RemainingSeconds)))
			: LOCTEXT("DeathConfirmed", "已阵亡"));
	}
}

void UBattleHUDWidget::SetProtectionDisplay(bool bProtected, float RemainingSeconds)
{
	if (ProtectionPanel && ProtectionText)
	{
		ProtectionPanel->SetVisibility(bProtected ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
		ProtectionText->SetText(FText::Format(
			LOCTEXT("ProtectionCountdown", "重生保护  {0} 秒"),
			FText::AsNumber(FMath::Max(0.0f, RemainingSeconds))));
	}
}

void UBattleHUDWidget::BuildNativeLayout()
{
	if (!WidgetTree || WidgetTree->RootWidget)
	{
		return;
	}

	RootCanvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("BattleHUDRoot"));
	RootCanvas->SetVisibility(ESlateVisibility::HitTestInvisible);
	WidgetTree->RootWidget = RootCanvas;

	// Crosshair: two simple native bars, centered independently of viewport size.
	UBorder* CrosshairVertical = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("CrosshairVertical"));
	CrosshairVertical->SetBrushColor(FLinearColor::White);
	UCanvasPanelSlot* VerticalSlot = RootCanvas->AddChildToCanvas(CrosshairVertical);
	VerticalSlot->SetAnchors(FAnchors(0.5f, 0.5f));
	VerticalSlot->SetAlignment(FVector2D(0.5f, 0.5f));
	VerticalSlot->SetPosition(FVector2D::ZeroVector);
	VerticalSlot->SetSize(FVector2D(2.0f, 18.0f));

	UBorder* CrosshairHorizontal = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("CrosshairHorizontal"));
	CrosshairHorizontal->SetBrushColor(FLinearColor::White);
	UCanvasPanelSlot* HorizontalSlot = RootCanvas->AddChildToCanvas(CrosshairHorizontal);
	HorizontalSlot->SetAnchors(FAnchors(0.5f, 0.5f));
	HorizontalSlot->SetAlignment(FVector2D(0.5f, 0.5f));
	HorizontalSlot->SetPosition(FVector2D::ZeroVector);
	HorizontalSlot->SetSize(FVector2D(18.0f, 2.0f));

	// Bottom-left health panel.
	UBorder* HealthPanel = MakePanel(WidgetTree, TEXT("HealthPanel"));
	UCanvasPanelSlot* HealthPanelSlot = RootCanvas->AddChildToCanvas(HealthPanel);
	HealthPanelSlot->SetAnchors(FAnchors(0.0f, 1.0f));
	HealthPanelSlot->SetAlignment(FVector2D(0.0f, 1.0f));
	HealthPanelSlot->SetPosition(FVector2D(32.0f, -32.0f));
	HealthPanelSlot->SetSize(FVector2D(320.0f, 88.0f));

	UVerticalBox* HealthColumn = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("HealthColumn"));
	HealthPanel->SetContent(HealthColumn);
	HealthText = MakeText(WidgetTree, TEXT("HealthText"), LOCTEXT("HealthUnavailable", "生命  -- / --"), 20);
	HealthColumn->AddChildToVerticalBox(HealthText);
	HealthBar = WidgetTree->ConstructWidget<UProgressBar>(UProgressBar::StaticClass(), TEXT("HealthBar"));
	HealthBar->SetPercent(0.0f);
	HealthBar->SetFillColorAndOpacity(FLinearColor(0.15f, 0.78f, 0.35f, 1.0f));
	UVerticalBoxSlot* HealthBarSlot = HealthColumn->AddChildToVerticalBox(HealthBar);
	HealthBarSlot->SetPadding(FMargin(0.0f, 10.0f, 0.0f, 0.0f));

	// Bottom-right ammunition and reload panel.
	UBorder* AmmoPanel = MakePanel(WidgetTree, TEXT("AmmoPanel"));
	UCanvasPanelSlot* AmmoPanelSlot = RootCanvas->AddChildToCanvas(AmmoPanel);
	AmmoPanelSlot->SetAnchors(FAnchors(1.0f, 1.0f));
	AmmoPanelSlot->SetAlignment(FVector2D(1.0f, 1.0f));
	AmmoPanelSlot->SetPosition(FVector2D(-32.0f, -32.0f));
	AmmoPanelSlot->SetSize(FVector2D(320.0f, 116.0f));

	UVerticalBox* AmmoColumn = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("AmmoColumn"));
	AmmoPanel->SetContent(AmmoColumn);
	AmmoText = MakeText(WidgetTree, TEXT("AmmoText"), LOCTEXT("AmmoUnavailable", "弹药  -- / --"), 24);
	AmmoText->SetJustification(ETextJustify::Right);
	AmmoColumn->AddChildToVerticalBox(AmmoText);
	ReloadText = MakeText(WidgetTree, TEXT("ReloadText"), LOCTEXT("ReloadInitial", "换弹中  0%"), 16);
	ReloadText->SetJustification(ETextJustify::Right);
	UVerticalBoxSlot* ReloadTextSlot = AmmoColumn->AddChildToVerticalBox(ReloadText);
	ReloadTextSlot->SetPadding(FMargin(0.0f, 8.0f, 0.0f, 2.0f));
	ReloadBar = WidgetTree->ConstructWidget<UProgressBar>(UProgressBar::StaticClass(), TEXT("ReloadBar"));
	ReloadBar->SetPercent(0.0f);
	ReloadBar->SetFillColorAndOpacity(FLinearColor(0.95f, 0.72f, 0.18f, 1.0f));
	AmmoColumn->AddChildToVerticalBox(ReloadBar);
	SetReloadDisplay(false, 0.0f);

	// Full-screen tint and short-lived hit marker. These never intercept input.
	DamageOverlay = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("DamageOverlay"));
	UCanvasPanelSlot* DamageSlot = RootCanvas->AddChildToCanvas(DamageOverlay);
	DamageSlot->SetAnchors(FAnchors(0.0f, 0.0f, 1.0f, 1.0f));
	DamageSlot->SetOffsets(FMargin(0.0f));
	SetDamageDisplay(0.0f);

	HitText = MakeText(WidgetTree, TEXT("HitText"), LOCTEXT("HitConfirmed", "命中"), 20);
	HitText->SetJustification(ETextJustify::Center);
	UCanvasPanelSlot* HitSlot = RootCanvas->AddChildToCanvas(HitText);
	HitSlot->SetAnchors(FAnchors(0.5f, 0.5f));
	HitSlot->SetAlignment(FVector2D(0.5f, 0.0f));
	HitSlot->SetPosition(FVector2D(0.0f, 25.0f));
	HitSlot->SetSize(FVector2D(100.0f, 30.0f));
	SetHitDisplay(false);

	UBorder* DeathOverlay = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("DeathOverlay"));
	DeathOverlay->SetBrushColor(FLinearColor(0.045f, 0.008f, 0.015f, 0.58f));
	UCanvasPanelSlot* DeathOverlaySlot = RootCanvas->AddChildToCanvas(DeathOverlay);
	DeathOverlaySlot->SetAnchors(FAnchors(0.0f, 0.0f, 1.0f, 1.0f));
	DeathOverlaySlot->SetOffsets(FMargin(0.0f));
	DeathOverlaySlot->SetZOrder(8);

	DeathPanel = MakePanel(WidgetTree, TEXT("DeathPanel"));
	DeathPanel->SetBrushColor(FLinearColor(0.10f, 0.025f, 0.035f, 0.96f));
	DeathPanel->SetVerticalAlignment(VAlign_Center);
	UCanvasPanelSlot* DeathSlot = RootCanvas->AddChildToCanvas(DeathPanel);
	DeathSlot->SetAnchors(FAnchors(0.5f, 0.5f));
	DeathSlot->SetAlignment(FVector2D(0.5f, 0.5f));
	DeathSlot->SetSize(FVector2D(400.0f, 88.0f));
	DeathSlot->SetZOrder(9);
	DeathText = MakeText(WidgetTree, TEXT("DeathText"), FText::GetEmpty(), 30);
	DeathText->SetJustification(ETextJustify::Center);
	DeathPanel->SetContent(DeathText);
	SetDeathDisplay(false, 0.0f);

	MatchPhasePanel = MakePanel(WidgetTree, TEXT("MatchPhasePanel"));
	UCanvasPanelSlot* MatchPhaseSlot = RootCanvas->AddChildToCanvas(MatchPhasePanel);
	MatchPhaseSlot->SetAnchors(FAnchors(0.5f, 0.0f));
	MatchPhaseSlot->SetAlignment(FVector2D(0.5f, 0.0f));
	MatchPhaseSlot->SetPosition(FVector2D(0.0f, 32.0f));
	MatchPhaseSlot->SetAutoSize(true);
	MatchPhaseText = MakeText(WidgetTree, TEXT("MatchPhaseText"), FText::GetEmpty(), 22);
	MatchPhaseText->SetJustification(ETextJustify::Center);
	MatchPhasePanel->SetContent(MatchPhaseText);
	MatchPhasePanel->SetVisibility(ESlateVisibility::Collapsed);

	UBorder* TeamPanel = MakePanel(WidgetTree, TEXT("TeamPanel"));
	TeamPanel->SetBrushColor(FLinearColor(0.015f, 0.025f, 0.04f, 0.94f));
	TeamPanel->SetPadding(FMargin(18.0f, 8.0f));
	TeamText = MakeText(WidgetTree, TEXT("TeamText"), FText::GetEmpty(), 34);
	TeamPanel->SetContent(TeamText);
	UCanvasPanelSlot* TeamSlot = RootCanvas->AddChildToCanvas(TeamPanel);
	TeamSlot->SetPosition(FVector2D(32.0f, 32.0f));
	TeamSlot->SetAutoSize(true);
	SetTeamDisplay(EBattleTeamId::None);

	ProtectionPanel = MakePanel(WidgetTree, TEXT("ProtectionPanel"));
	UCanvasPanelSlot* ProtectionSlot = RootCanvas->AddChildToCanvas(ProtectionPanel);
	ProtectionSlot->SetAnchors(FAnchors(0.5f, 0.0f));
	ProtectionSlot->SetAlignment(FVector2D(0.5f, 0.0f));
	ProtectionSlot->SetPosition(FVector2D(0.0f, 104.0f));
	ProtectionSlot->SetSize(FVector2D(260.0f, 55.0f));
	ProtectionText = MakeText(WidgetTree, TEXT("ProtectionText"), FText::GetEmpty(), 18);
	ProtectionText->SetJustification(ETextJustify::Center);
	ProtectionPanel->SetContent(ProtectionText);
	SetProtectionDisplay(false, 0.0f);
}

#undef LOCTEXT_NAMESPACE
