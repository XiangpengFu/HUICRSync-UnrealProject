#include "Assembly/AssemblyDisplay.h"
#include "Assembly/AssemblyRound.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Components/WidgetComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HUICRSyncHMDManagerBase.h"
#include "HUICRSyncScreen.h"
#include "HUICRSyncSpaceSetupSubsystem.h"
#include "HUICRSyncSubsystem.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#if PLATFORM_ANDROID
#include "Engine/Engine.h"
#include "IXRTrackingSystem.h"
#endif
#if WITH_ASSEMBLY_ISDK
#include "Interaction/IsdkPokeInteractable.h"
#include "Interaction/IsdkRayInteractable.h"
#include "IsdkInteractableWidget.h"
#endif

#define LOCTEXT_NAMESPACE "AssemblyDemo"

namespace
{
	const FVector2D AssemblyPanelDrawSize(384, 104);
	constexpr float AssemblyPanelWidgetScale = 0.068f;
	constexpr float AssemblyPanelEdgeGapCm = 2.f;
	constexpr float AssemblyPanelButtonGapCm = 1.5f;
	constexpr float AssemblyPanelFaceOffsetCm = 2.f;
	constexpr float AssemblyPanelSideDeadbandCm = 2.f;

	UAssemblyActionWidget* ShowPanel(AActor* Actor, UWidgetComponent* Widget, bool bVisible)
	{
		if (!IsValid(Actor) || !Widget) { return nullptr; }
		Widget->SetVisibility(bVisible);
#if WITH_ASSEMBLY_ISDK
		auto* Controls = CastChecked<AIsdkInteractableWidget>(Actor)->InteractableWidgetComponent;
		if (auto* Ray = Controls->GetRayInteractable()) { Ray->SetVisibility(bVisible); }
		if (auto* Poke = Controls->GetPokeInteractable()) { Poke->SetVisibility(bVisible); }
#endif
		return Cast<UAssemblyActionWidget>(Widget->GetUserWidgetObject());
	}

	TOptional<FVector> AssemblyViewerPosition(const UWorld* World)
	{
		const APlayerController* Player = World->GetFirstPlayerController();
		const APlayerCameraManager* Camera = Player ? Player->PlayerCameraManager.Get() : nullptr;
		if (!Camera || Camera->GetCameraCacheTime() <= 0.f) { return {}; }
#if PLATFORM_ANDROID
		if (!GEngine || !GEngine->XRSystem.IsValid() || !GEngine->XRSystem->HasValidTrackingPosition()) { return {}; }
#endif
		return Camera->GetCameraLocation();
	}
}

TSharedRef<SWidget> UAssemblyActionWidget::RebuildWidget()
{
	return SAssignNew(Action, SButton)
		.HAlign(HAlign_Center).VAlign(VAlign_Center)
		.ButtonColorAndOpacity(FLinearColor(0.065f, 0.14f, 0.19f))
		.ClickMethod(EButtonClickMethod::MouseDown)
		.OnClicked_UObject(this, &ThisClass::Activate)
		[
			SAssignNew(Label, STextBlock)
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 32))
			.ColorAndOpacity(FLinearColor(1.f, 0.92f, 0.80f))
		];
}

void UAssemblyActionWidget::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	Action.Reset();
	Label.Reset();
}

void UAssemblyActionWidget::ShowRound(AAssemblyRound* Round, bool bCanAct)
{
	SceneSession.Reset();
	DisplayedRound = Round;
	DisplayedId = Round ? Round->GetRoundId() : 0;
	bShowingResult = Round && Round->GetPhase() == EAssemblyRoundPhase::Scored;
	const bool bPlaying = Round && Round->GetPhase() == EAssemblyRoundPhase::Playing;
	if (Action && Label)
	{
		Action->SetEnabled(bCanAct && (bShowingResult || (bPlaying && Round->IsRoundInteractive(DisplayedId))));
		Label->SetText(bShowingResult ? LOCTEXT("Again", "Play again") :
			bPlaying ? LOCTEXT("ConfirmPuzzle", "Confirm puzzle") : LOCTEXT("Settling", "Checking pieces…"));
	}
}

void UAssemblyActionWidget::ShowSceneChange(UHUICRSyncSubsystem* Session, EHUICRDemoScene Destination, bool bCanAct)
{
	DisplayedRound.Reset();
	SceneSession = Session;
	SceneDestination = Destination;
	if (Action && Label)
	{
		Action->SetEnabled(bCanAct && Session && Session->CanRequestDemoSceneChange());
		Label->SetText(Destination == EHUICRDemoScene::Assembly ?
			LOCTEXT("OpenPuzzles", "Open puzzles") : LOCTEXT("BackToShowcase", "Back to showcase"));
	}
}

FReply UAssemblyActionWidget::Activate()
{
	if (UHUICRSyncSubsystem* Session = SceneSession.Get())
	{
		if (Session->RequestDemoSceneChange(SceneDestination) && Action)
		{
			Action->SetEnabled(false);
		}
	}
	else if (AAssemblyRound* Round = DisplayedRound.Get())
	{
		if (bShowingResult) { Round->RequestReplay(DisplayedId); }
		else { Round->RequestSubmit(DisplayedId); }
	}
	return FReply::Handled();
}

AAssemblyDisplay::AAssemblyDisplay()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.15f;
	PublicText = CreateDefaultSubobject<UTextRenderComponent>(TEXT("TeamScore"));
	SetRootComponent(PublicText);
	PublicText->SetHorizontalAlignment(EHTA_Center);
	PublicText->SetVerticalAlignment(EVRTA_TextCenter);
	PublicText->SetTextRenderColor(FColor(255, 228, 194));
	PublicText->SetWorldSize(10.f);
	PublicText->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void AAssemblyDisplay::BeginPlay()
{
	Super::BeginPlay();
	PublicText->SetVisibility(!bHeadsetControls);
	if (bHeadsetControls)
	{
		if (auto* Sync = UGameInstance::GetSubsystem<UHUICRSyncSubsystem>(GetGameInstance()))
		{
			Sync->OnCalibrationStateChanged.AddDynamic(this, &ThisClass::HandlePanelCalibrationChanged);
		}
	}
	RefreshDisplay();
}

void AAssemblyDisplay::CreateLocalPanel(TObjectPtr<AActor>& PanelActor, TObjectPtr<UWidgetComponent>& Widget)
{
#if WITH_ASSEMBLY_ISDK
	auto* Panel = GetWorld()->SpawnActorDeferred<AIsdkInteractableWidget>(
		AIsdkInteractableWidget::StaticClass(), FTransform::Identity, this, nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!Panel) { return; }
	auto* Controls = Panel->InteractableWidgetComponent;
	Controls->WidgetClass = UAssemblyActionWidget::StaticClass();
	Controls->DrawSize = AssemblyPanelDrawSize;
	Controls->WidgetScale = AssemblyPanelWidgetScale;
	Controls->bCreatePokeInteractable = true;
	Controls->bCreateRayInteractable = true;
	Panel->FinishSpawning(FTransform::Identity);
	PanelActor = Panel;
	Panel->GetRootComponent()->SetUsingAbsoluteScale(true);
	Widget = Controls->GetWidget();
	ShowPanel(Panel, Widget, false);
#endif
}

void AAssemblyDisplay::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	RefreshDisplay();
}

void AAssemblyDisplay::HandlePanelCalibrationChanged(bool)
{
	SideChosenForScreen.Reset();
}

bool AAssemblyDisplay::UpdatePanelAnchor(TFunctionRef<TOptional<FVector>()> ReadEyePosition)
{
	if (!HMDManager.IsValid())
	{
		TActorIterator<AHUICRSyncHMDManagerBase> It(GetWorld());
		if (!It) { return false; }
		HMDManager = *It;
	}
	const auto* SpaceSetup = UGameInstance::GetSubsystem<UHUICRSyncSpaceSetupSubsystem>(GetGameInstance());
	AHUICRSyncScreen* Main = nullptr;
	for (AHUICRSyncScreen* Screen : HMDManager->RegisteredScreens)
	{
		if (IsValid(Screen) && Screen->ScreenID == 0 && !(SpaceSetup && SpaceSetup->IsScreenFromOtherRoom(Screen)))
		{
			if (Main) { SideChosenForScreen.Reset(); return false; }
			Main = Screen;
		}
	}
	if (!Main || !IsValid(Main->ScreenMesh) || !Main->ScreenMesh->GetStaticMesh())
	{
		SideChosenForScreen.Reset();
		return false;
	}

	// SM_HMDScreen lies in local Y/Z. Use its real component frame, including calibration and offsets.
	const FTransform ScreenFrame(Main->ScreenMesh->GetComponentQuat(), Main->ScreenMesh->GetComponentLocation());
	const FTransform MeshInFrame = Main->ScreenMesh->GetComponentTransform().GetRelativeTransform(ScreenFrame);
	const FBoxSphereBounds Bounds = Main->ScreenMesh->CalcBounds(MeshInFrame);
	if (Bounds.BoxExtent.Y <= UE_SMALL_NUMBER || Bounds.BoxExtent.Z <= UE_SMALL_NUMBER) { return false; }
	const FVector Normal = ScreenFrame.GetUnitAxis(EAxis::X);
	if (SideChosenForScreen.Get() != Main || PreviousScreenNormal.Dot(Normal) < 0.)
	{
		SideChosenForScreen.Reset();
		const TOptional<FVector> Eye = ReadEyePosition();
		if (!Eye.IsSet() || Eye->ContainsNaN()) { return false; }
		const FVector Center = ScreenFrame.TransformPosition(Bounds.Origin);
		const double EyeDistance = (Eye.GetValue() - Center).Dot(Normal);
		if (FMath::Abs(EyeDistance) <= Bounds.BoxExtent.X + AssemblyPanelSideDeadbandCm) { return false; }
		PanelSide = EyeDistance < 0. ? -1. : 1.;
		SideChosenForScreen = Main;
	}
	PreviousScreenNormal = Normal;
	const double HalfButtonHeight = AssemblyPanelDrawSize.Y * AssemblyPanelWidgetScale * 0.5;
	const FVector Offset(PanelSide * (Bounds.BoxExtent.X + AssemblyPanelFaceOffsetCm), 0.,
		Bounds.BoxExtent.Z + AssemblyPanelEdgeGapCm + HalfButtonHeight);
	// Turn the whole ISDK panel about screen-up so text, poke and the one-sided ray share a front face.
	const FQuat Facing = PanelSide > 0. ? ScreenFrame.GetRotation() :
		ScreenFrame.GetRotation() * FQuat(FVector::UpVector, UE_PI);
	const FVector Center = ScreenFrame.TransformPosition(Bounds.Origin + Offset);
	auto Place = [&](AActor* Panel, const FVector& Location)
	{
		if (!IsValid(Panel)) { return; }
		if (Panel->GetRootComponent()->GetAttachParent() != Main->ScreenMesh)
		{
			Panel->AttachToComponent(Main->ScreenMesh, FAttachmentTransformRules::KeepWorldTransform);
		}
		Panel->SetActorLocationAndRotation(Location, Facing);
	};
	Place(LocalPanel, Center);
	// Quest's widget front faces +X; increasing screen-space X runs along local -Y.
	// Keep Confirm/Play again in its usual spot and put Back to its right on either side of the screen.
	const double Spacing = IsValid(LocalPanel) ? AssemblyPanelDrawSize.X * AssemblyPanelWidgetScale + AssemblyPanelButtonGapCm : 0.;
	Place(ScenePanel, Center - Facing.GetAxisY() * Spacing);
	return true;
}

void AAssemblyDisplay::RefreshDisplay()
{
	if (bHeadsetControls)
	{
		auto* Session = UGameInstance::GetSubsystem<UHUICRSyncSubsystem>(GetGameInstance());
		RefreshHeadsetControls(Session, Session ? Session->GetCurrentDemoScene() : EHUICRDemoScene::None);
	}
	else
	{
		if (!ObservedRound.IsValid()) { ObservedRound = AAssemblyRound::FindForWorld(this); }
		AAssemblyRound* Round = ObservedRound.Get();
		FText Message = LOCTEXT("Waiting", "Calibrate a headset to begin");
		if (Round && Round->GetPhase() == EAssemblyRoundPhase::Scored)
		{
			Message = FText::Format(LOCTEXT("Score", "Team score   {0} / 100"), Round->GetScore());
		}
		else if (Round && Round->GetPhase() == EAssemblyRoundPhase::Settling)
		{
			Message = LOCTEXT("Release", "Release the pieces to score");
		}
		else if (Round && Round->GetPhase() == EAssemblyRoundPhase::Playing)
		{
			Message = LOCTEXT("Playing", "Fit the pieces to the outline");
		}
		if (!PublicText->Text.EqualTo(Message)) { PublicText->SetText(Message); }
	}
}

void AAssemblyDisplay::RefreshHeadsetControls(UHUICRSyncSubsystem* Session, EHUICRDemoScene Scene)
{
	const bool bAssembly = Scene == EHUICRDemoScene::Assembly;
	if (bAssembly)
	{
		if (!IsValid(LocalPanel)) { CreateLocalPanel(LocalPanel, PanelWidget); }
		if (!ObservedRound.IsValid()) { ObservedRound = AAssemblyRound::FindForWorld(this); }
	}
	else if (Scene == EHUICRDemoScene::Showcase && IsValid(LocalPanel))
	{
		LocalPanel->Destroy();
		LocalPanel = nullptr;
		PanelWidget = nullptr;
		ObservedRound.Reset();
	}
	const bool bHost = Session && Session->Role == EHUICRSyncRole::HMD && Session->bIsLocalHMDHost &&
		(bAssembly || Scene == EHUICRDemoScene::Showcase);
	if (bHost && !IsValid(ScenePanel))
	{
		CreateLocalPanel(ScenePanel, ScenePanelWidget);
	}
	else if (!bHost && IsValid(ScenePanel))
	{
		ScenePanel->Destroy();
		ScenePanel = nullptr;
		ScenePanelWidget = nullptr;
	}
	const bool bReady = Session && Session->bLocalSceneReady && !Session->bGameStopped && !Session->bCalibrationState;
	if (!bReady) { SideChosenForScreen.Reset(); }
	AAssemblyRound* Round = ObservedRound.Get();
	const bool bHasRound = bAssembly && Round && Round->GetRoundId() > 0;
	const bool bAnchored = bReady && (bHasRound || bHost) && UpdatePanelAnchor([this] { return AssemblyViewerPosition(GetWorld()); });
	if (auto* Widget = ShowPanel(LocalPanel, PanelWidget, bAnchored && bHasRound))
	{
		Widget->ShowRound(Round, bAnchored && bHasRound);
	}
	if (auto* Widget = ShowPanel(ScenePanel, ScenePanelWidget, bAnchored && bHost))
	{
		Widget->ShowSceneChange(Session, bAssembly ? EHUICRDemoScene::Showcase : EHUICRDemoScene::Assembly, bAnchored && bHost);
	}
}

void AAssemblyDisplay::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (auto* Sync = UGameInstance::GetSubsystem<UHUICRSyncSubsystem>(GetGameInstance()))
	{
		Sync->OnCalibrationStateChanged.RemoveDynamic(this, &ThisClass::HandlePanelCalibrationChanged);
	}
	if (IsValid(LocalPanel)) { LocalPanel->Destroy(); }
	if (IsValid(ScenePanel)) { ScenePanel->Destroy(); }
	Super::EndPlay(EndPlayReason);
}

#undef LOCTEXT_NAMESPACE
