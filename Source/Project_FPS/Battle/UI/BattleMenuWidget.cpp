// Copyright Epic Games, Inc. All Rights Reserved.

#include "Battle/UI/BattleMenuWidget.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/World.h"
#include "Input/Events.h"

#define LOCTEXT_NAMESPACE "BattleMenuWidget"

namespace
{
	UTextBlock* MakeMenuText(UWidgetTree* Tree, const FText& Text, int32 FontSize)
	{
		UTextBlock* Label = Tree->ConstructWidget<UTextBlock>();
		Label->SetText(Text);
		Label->SetJustification(ETextJustify::Center);
		FSlateFontInfo Font = Label->GetFont();
		Font.Size = FontSize;
		Label->SetFont(Font);
		return Label;
	}

	UButton* AddMenuButton(UWidgetTree* Tree, UVerticalBox* Panel, const FText& Text)
	{
		UButton* Button = Tree->ConstructWidget<UButton>();
		Button->AddChild(MakeMenuText(Tree, Text, 18));
		Panel->AddChildToVerticalBox(Button)->SetPadding(FMargin(0.0f, 8.0f, 0.0f, 0.0f));
		return Button;
	}
}

FString UBattleMenuWidget::GetModuleName_Implementation() const
{
	return TEXT("Client.UI.BattleMenu");
}

void UBattleMenuWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	SetIsFocusable(true);

	UBorder* Overlay = WidgetTree->ConstructWidget<UBorder>();
	WidgetTree->RootWidget = Overlay;
	Overlay->SetBrushColor(FLinearColor(0.008f, 0.012f, 0.02f, 0.72f));
	Overlay->SetHorizontalAlignment(HAlign_Center);
	Overlay->SetVerticalAlignment(VAlign_Center);

	USizeBox* CardSize = WidgetTree->ConstructWidget<USizeBox>();
	CardSize->SetWidthOverride(320.0f);
	Overlay->SetContent(CardSize);

	UBorder* Card = WidgetTree->ConstructWidget<UBorder>();
	Card->SetBrushColor(FLinearColor(0.025f, 0.04f, 0.06f, 1.0f));
	Card->SetPadding(FMargin(24.0f));
	CardSize->SetContent(Card);

	UVerticalBox* Content = WidgetTree->ConstructWidget<UVerticalBox>();
	Card->SetContent(Content);

	MenuPanel = WidgetTree->ConstructWidget<UVerticalBox>();
	Content->AddChildToVerticalBox(MenuPanel);
	MenuPanel->AddChildToVerticalBox(MakeMenuText(WidgetTree, LOCTEXT("Title", "对局菜单"), 24));
	ContinueButton = AddMenuButton(WidgetTree, MenuPanel, LOCTEXT("Continue", "继续游戏"));
	ExitButton = AddMenuButton(WidgetTree, MenuPanel, LOCTEXT("Exit", "退出对局"));
	ExitButton->SetIsEnabled(GetWorld()->GetNetMode() == NM_Client);

	ExitConfirmationPanel = WidgetTree->ConstructWidget<UVerticalBox>();
	Content->AddChildToVerticalBox(ExitConfirmationPanel);
	ExitConfirmationPanel->AddChildToVerticalBox(MakeMenuText(WidgetTree, LOCTEXT("ConfirmPrompt", "确认退出当前对局？"), 20));
	CancelButton = AddMenuButton(WidgetTree, ExitConfirmationPanel, LOCTEXT("Cancel", "取消"));
	ConfirmButton = AddMenuButton(WidgetTree, ExitConfirmationPanel, LOCTEXT("Confirm", "确认退出"));
	ExitConfirmationPanel->SetVisibility(ESlateVisibility::Collapsed);
}

void UBattleMenuWidget::NativeConstruct()
{
	Super::NativeConstruct();
	ContinueButton->OnClicked.AddUniqueDynamic(this, &UBattleMenuWidget::BP_Continue);
	ExitButton->OnClicked.AddUniqueDynamic(this, &UBattleMenuWidget::BP_RequestExit);
	CancelButton->OnClicked.AddUniqueDynamic(this, &UBattleMenuWidget::BP_CancelExit);
	ConfirmButton->OnClicked.AddUniqueDynamic(this, &UBattleMenuWidget::BP_ConfirmExit);
}

void UBattleMenuWidget::NativeDestruct()
{
	ContinueButton->OnClicked.RemoveAll(this);
	ExitButton->OnClicked.RemoveAll(this);
	CancelButton->OnClicked.RemoveAll(this);
	ConfirmButton->OnClicked.RemoveAll(this);
	Super::NativeDestruct();
}

FReply UBattleMenuWidget::NativeOnPreviewKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey() == EKeys::Escape)
	{
		if (!InKeyEvent.IsRepeat())
		{
			BP_Continue();
		}
		return FReply::Handled();
	}

	return Super::NativeOnPreviewKeyDown(InGeometry, InKeyEvent);
}

bool UBattleMenuWidget::IsExitConfirmationVisible() const
{
	return ExitConfirmationPanel && ExitConfirmationPanel->GetVisibility() == ESlateVisibility::Visible;
}

void UBattleMenuWidget::SetExitConfirmationVisible(bool bVisible)
{
	MenuPanel->SetVisibility(bVisible ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
	ExitConfirmationPanel->SetVisibility(bVisible ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	UButton* FocusButton = bVisible ? CancelButton.Get() : ExitButton.Get();
	FocusButton->SetUserFocus(GetOwningPlayer());
}

#undef LOCTEXT_NAMESPACE
