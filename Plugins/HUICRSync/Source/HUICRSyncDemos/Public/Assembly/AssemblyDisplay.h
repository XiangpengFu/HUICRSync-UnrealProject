#pragma once

#include "Blueprint/UserWidget.h"
#include "GameFramework/Actor.h"
#include "AssemblyDisplay.generated.h"

class AAssemblyRound;
class AHUICRSyncHMDManagerBase;
class AHUICRSyncScreen;
class UHUICRSyncSubsystem;
enum class EHUICRDemoScene : uint8;
class UTextRenderComponent;
class UWidgetComponent;
class SButton;
class STextBlock;

/** A local hand/ray button for a puzzle action or a Host scene request. */
UCLASS()
class HUICRSYNCDEMOS_API UAssemblyActionWidget : public UUserWidget
{
	GENERATED_BODY()
public:
	void ShowRound(AAssemblyRound* Round, bool bCanAct);
	void ShowSceneChange(UHUICRSyncSubsystem* Session, EHUICRDemoScene Destination, bool bCanAct);
protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
private:
	friend class FAssemblyRoundNetworkTest;
	friend class FAssemblySceneButtonTest;
	TSharedPtr<SButton> Action;
	TSharedPtr<STextBlock> Label;
	TWeakObjectPtr<AAssemblyRound> DisplayedRound;
	TWeakObjectPtr<UHUICRSyncSubsystem> SceneSession;
	EHUICRDemoScene SceneDestination{};
	int32 DisplayedId = 0;
	bool bShowingResult = false;
	FReply Activate();
};

/** Displays the puzzle score on PC and the local participant's controls above the calibrated main screen on Quest. */
UCLASS()
class HUICRSYNCDEMOS_API AAssemblyDisplay : public AActor
{
	GENERATED_BODY()
public:
	AAssemblyDisplay();
	UPROPERTY(EditAnywhere, Category="Assembly")
	bool bHeadsetControls = false;
protected:
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
private:
	friend class FAssemblyPanelAnchorTest;
	friend class FAssemblySceneButtonTest;
	UPROPERTY() TObjectPtr<UTextRenderComponent> PublicText;
	UPROPERTY() TObjectPtr<AActor> LocalPanel;
	UPROPERTY() TObjectPtr<UWidgetComponent> PanelWidget;
	UPROPERTY() TObjectPtr<AActor> ScenePanel;
	UPROPERTY() TObjectPtr<UWidgetComponent> ScenePanelWidget;
	TWeakObjectPtr<AAssemblyRound> ObservedRound;
	TWeakObjectPtr<AHUICRSyncHMDManagerBase> HMDManager;
	TWeakObjectPtr<AHUICRSyncScreen> SideChosenForScreen;
	FVector PreviousScreenNormal = FVector::ZeroVector;
	double PanelSide = 1.;
	UFUNCTION() void HandlePanelCalibrationChanged(bool bCalibrating);
	bool UpdatePanelAnchor(TFunctionRef<TOptional<FVector>()> ReadEyePosition);
	void RefreshDisplay();
	void RefreshHeadsetControls(UHUICRSyncSubsystem* Session, EHUICRDemoScene Scene);
	void CreateLocalPanel(TObjectPtr<AActor>& PanelActor, TObjectPtr<UWidgetComponent>& Widget);
};
