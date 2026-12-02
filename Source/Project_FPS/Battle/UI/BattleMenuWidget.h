// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "UnLuaInterface.h"
#include "BattleMenuWidget.generated.h"

class UButton;
class UVerticalBox;

UCLASS()
class PROJECT_FPS_API UBattleMenuWidget : public UUserWidget, public IUnLuaInterface
{
	GENERATED_BODY()

public:
	virtual FString GetModuleName_Implementation() const override;
	bool IsExitConfirmationVisible() const;

	UFUNCTION(BlueprintCallable, Category = "Battle Menu")
	void SetExitConfirmationVisible(bool bVisible);

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual FReply NativeOnPreviewKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent) override;

	UFUNCTION(BlueprintImplementableEvent, Category = "Battle Menu")
	void BP_Continue();

	UFUNCTION(BlueprintImplementableEvent, Category = "Battle Menu")
	void BP_RequestExit();

	UFUNCTION(BlueprintImplementableEvent, Category = "Battle Menu")
	void BP_CancelExit();

	UFUNCTION(BlueprintImplementableEvent, Category = "Battle Menu")
	void BP_ConfirmExit();

private:
	UPROPERTY(Transient)
	TObjectPtr<UVerticalBox> MenuPanel;

	UPROPERTY(Transient)
	TObjectPtr<UVerticalBox> ExitConfirmationPanel;

	UPROPERTY(Transient)
	TObjectPtr<UButton> ContinueButton;

	UPROPERTY(Transient)
	TObjectPtr<UButton> ExitButton;

	UPROPERTY(Transient)
	TObjectPtr<UButton> CancelButton;

	UPROPERTY(Transient)
	TObjectPtr<UButton> ConfirmButton;
};
