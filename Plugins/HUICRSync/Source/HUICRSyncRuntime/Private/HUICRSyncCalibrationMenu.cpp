#include "HUICRSyncCalibrationMenu.h"

#include "Components/Button.h"
#include "Components/CheckBox.h"
#include "Components/ComboBoxString.h"
#include "Components/TextBlock.h"
#include "Engine/GameInstance.h"
#include "EngineUtils.h"
#include "HUICRSyncHMDManagerBase.h"
#include "HUICRSyncScreen.h"
#include "HUICRSyncSpaceSetupSubsystem.h"
#include "HUICRSyncSubsystem.h"

#define LOCTEXT_NAMESPACE "HUICRSyncCalibrationMenu"

void UHUICRSyncCalibrationMenu::NativeConstruct()
{
	Super::NativeConstruct();
	// The connection controls occupy the row below the title on this menu.
	if (GetWidgetFromName(TEXT("ApplyPCIP")))
	{
		if (UWidget* Hint = GetWidgetFromName(TEXT("CalibrationHint")))
		{
			Hint->RemoveFromParent();
		}
	}
	if (const UGameInstance* Game = GetGameInstance())
	{
		Session = Game->GetSubsystem<UHUICRSyncSubsystem>();
		if (UButton* SetupButton = Cast<UButton>(GetWidgetFromName(TEXT("SetUpSpace"))))
		{
			SpaceSetup = Game->GetSubsystem<UHUICRSyncSpaceSetupSubsystem>();
			SetupButton->OnClicked.AddUniqueDynamic(this, &ThisClass::OpenSpaceSetup);
			if (SpaceSetup.IsValid())
			{
				SpaceSetup->OnSpaceSetupChanged.AddUObject(this, &ThisClass::RefreshCalibrationControls);
				SpaceSetup->RefreshSpaceSetup();
			}
		}
	}
	if (Session.IsValid())
	{
		if (auto* Selector = Cast<UComboBoxString>(GetWidgetFromName(TEXT("PreferredHandSelector"))))
		{
			RefreshPreferredHand(Session->GetPreferredHand());
			Selector->OnSelectionChanged.AddUniqueDynamic(this, &ThisClass::SelectPreferredHand);
			Session->OnPreferredHandChanged.AddUniqueDynamic(this, &ThisClass::RefreshPreferredHand);
		}
		Session->OnCalibrationUIStateChanged.AddUniqueDynamic(this, &ThisClass::RefreshCalibrationControls);
	}
	if (UButton* Cancel = Cast<UButton>(GetWidgetFromName(TEXT("CancelCalibrationRound"))))
	{
		Cancel->OnClicked.AddUniqueDynamic(this, &ThisClass::CancelTurn);
	}
	if (UCheckBox* Motion = Cast<UCheckBox>(GetWidgetFromName(TEXT("GameMotionParallaxCheckBox"))))
	{
		Motion->OnCheckStateChanged.AddUniqueDynamic(this, &ThisClass::SetGameParallax);
	}
	RefreshCalibrationControls();
}

void UHUICRSyncCalibrationMenu::NativeDestruct()
{
	if (auto* Selector = Cast<UComboBoxString>(GetWidgetFromName(TEXT("PreferredHandSelector"))))
	{
		Selector->OnSelectionChanged.RemoveDynamic(this, &ThisClass::SelectPreferredHand);
	}
	if (Session.IsValid())
	{
		Session->OnPreferredHandChanged.RemoveDynamic(this, &ThisClass::RefreshPreferredHand);
		Session->OnCalibrationUIStateChanged.RemoveDynamic(this, &ThisClass::RefreshCalibrationControls);
	}
	if (UButton* SetupButton = Cast<UButton>(GetWidgetFromName(TEXT("SetUpSpace"))))
	{
		SetupButton->OnClicked.RemoveDynamic(this, &ThisClass::OpenSpaceSetup);
	}
	if (SpaceSetup.IsValid())
	{
		SpaceSetup->OnSpaceSetupChanged.RemoveAll(this);
	}
	SpaceSetup.Reset();
	Session.Reset();
	Super::NativeDestruct();
}

void UHUICRSyncCalibrationMenu::RefreshPreferredHand(EHUICRHand Hand)
{
	if (auto* Selector = Cast<UComboBoxString>(GetWidgetFromName(TEXT("PreferredHandSelector"))))
	{
		Selector->SetSelectedOption(Hand == EHUICRHand::Left ? TEXT("Left") : TEXT("Right"));
	}
}

void UHUICRSyncCalibrationMenu::SelectPreferredHand(FString Selection, ESelectInfo::Type SelectionType)
{
	if (Session.IsValid() && (Selection == TEXT("Left") || Selection == TEXT("Right")))
	{
		Session->SetPreferredHand(Selection == TEXT("Left") ? EHUICRHand::Left : EHUICRHand::Right);
	}
}

void UHUICRSyncCalibrationMenu::RefreshCalibrationControls()
{
	const bool bUsesSpaceSetup = SpaceSetup.IsValid() && SpaceSetup->IsSpaceSetupRequired();
	if (UButton* SetupButton = Cast<UButton>(GetWidgetFromName(TEXT("SetUpSpace"))))
	{
		SetupButton->SetVisibility(bUsesSpaceSetup ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
		SetupButton->SetIsEnabled(bUsesSpaceSetup && SpaceSetup->CanLaunchSpaceSetup());
	}
	if (!Session.IsValid())
	{
		return;
	}
	const bool bManaged = Session->UsesManagedCalibration();
	const bool bCanEditScreen = Session->CanEditCalibrationScreenSize();
	const bool bCanEditMotion = !bManaged || Session->bCanEditGameMotionParallax;
	const FText HostOnly = LOCTEXT("HostOnly", "Host only");
	const FLinearColor DisabledColor(0.65, 0.65, 0.65);
	auto SetPermission = [&](const TCHAR* Box, const TCHAR* Label, bool bCanEdit, const FText& OriginalText)
	{
		if (UCheckBox* CheckBox = Cast<UCheckBox>(GetWidgetFromName(Box)))
		{
			CheckBox->SetIsEnabled(bCanEdit);
			CheckBox->SetToolTipText(bCanEdit ? FText::GetEmpty() : HostOnly);
		}
		if (UTextBlock* Text = Cast<UTextBlock>(GetWidgetFromName(Label)))
		{
			Text->SetColorAndOpacity(FSlateColor(bCanEdit ? FLinearColor::White : DisabledColor));
			Text->SetText(OriginalText);
		}
	};
	SetPermission(TEXT("ShouldControlePCScreenCheckBox"), TEXT("ShouldControlPCScreen?"), bCanEditScreen,
		LOCTEXT("ControlScreen", "Should Control PC Screen?"));
	SetPermission(TEXT("MotionParallaxCheckBox"), TEXT("MotionParallax"), bCanEditMotion,
		LOCTEXT("MotionParallax", "Motion Parallax"));
	SetPermission(TEXT("GameMotionParallaxCheckBox"), TEXT("GameMotionParallaxLabel"), bCanEditMotion,
		LOCTEXT("MotionParallax", "Motion Parallax"));
	if (GetWidgetFromName(TEXT("ScreenYInput")))
	{
		const AHUICRSyncHMDManagerBase* Manager = Session->GetCalibrationHMDManager();
		const AHUICRSyncScreen* Selected = Manager ? Manager->ManipulatedTargetScreen : nullptr;
		const bool bCanEditPose = !bManaged || (IsValid(Selected) && Session->CanEditCalibrationScreenPose(Selected->ScreenID));
		auto SetEditEnabled = [this](const TCHAR* Name, bool bEnabled)
		{
			if (UWidget* Control = GetWidgetFromName(Name))
			{
				Control->SetIsEnabled(bEnabled);
			}
		};
		for (const TCHAR* Name : {TEXT("MoveLeft"), TEXT("MoveRight"), TEXT("MoveUp"), TEXT("MoveDown"),
			TEXT("MoveForward"), TEXT("MoveBackward"), TEXT("ResetScreenPosition"), TEXT("PitchUp"),
			TEXT("PitchDown"), TEXT("YawLeft"), TEXT("YawRight"), TEXT("RollLeft"), TEXT("RollRight"),
			TEXT("ResetScreenRotation")})
		{
			SetEditEnabled(Name, bCanEditPose);
		}
		for (const TCHAR* Name : {TEXT("ScaleScreenYDown"), TEXT("ScaleScreenYUP"), TEXT("ScaleScreenZDown"),
			TEXT("ScaleScreenZUp"), TEXT("ScreenYInput"), TEXT("ScreenZInput"), TEXT("ScaleCalibratorUp"),
			TEXT("ScaleCalibratorDown"), TEXT("ResetCalibratorScale")})
		{
			SetEditEnabled(Name, bCanEditScreen);
		}
		SetEditEnabled(TEXT("SliderHandle"), bCanEditPose || bCanEditScreen);
	}
	if (bManaged)
	{
		for (const TCHAR* Name : {TEXT("MotionParallaxCheckBox"), TEXT("GameMotionParallaxCheckBox")})
		{
			if (UCheckBox* Motion = Cast<UCheckBox>(GetWidgetFromName(Name)))
			{
				Motion->SetIsChecked(Session->bMotionParallaxState);
			}
		}
	}

	const bool bWaitingForHost = bManaged && !Session->bIsLocalHMDHost && Session->ScreenLayoutVersion == 0;
	if (UButton* Start = Cast<UButton>(GetWidgetFromName(TEXT("StartCalibration"))))
	{
		Start->SetIsEnabled(Session->CanStartLocalCalibration());
	}
	if (UButton* Stop = Cast<UButton>(GetWidgetFromName(TEXT("StopCalibration"))))
	{
		Stop->SetIsEnabled(!Session->bWaitingForCalibrationResult);
	}
	if (UWidget* Cancel = GetWidgetFromName(TEXT("CancelCalibrationRound")))
	{
		Cancel->SetVisibility(Session->bIsLocalHMDCalibrating ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	if (UWidget* Box = GetWidgetFromName(TEXT("GameMotionParallaxCheckBox")))
	{
		Box->SetVisibility(bManaged ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	if (UWidget* Label = GetWidgetFromName(TEXT("GameMotionParallaxLabel")))
	{
		Label->SetVisibility(bManaged ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	}
	if (UTextBlock* Hint = Cast<UTextBlock>(GetWidgetFromName(TEXT("CalibrationHint"))))
	{
		FText Message;
		if (!Session->CalibrationMessage.IsEmpty())
		{
			Message = FText::FromString(Session->CalibrationMessage);
		}
		else if (bWaitingForHost || (Session->bHostCalibrationActive && !Session->bIsLocalHMDCalibrating))
		{
			Message = LOCTEXT("WaitForLayout", "Waiting for the Host to confirm the screen layout.");
		}
		else if (Session->bIsLocalHMDCalibrating && !Session->bCanEditPCScreenLayout)
		{
			Message = LOCTEXT("GuestHelp", "Align screen 0. Other screens are placed automatically.");
		}
		else if (bManaged && Session->HasAppliedCalibration() && !Session->bLocalSceneReady)
		{
			Message = LOCTEXT("SyncingScene", "Synchronizing the shared scene...");
		}
		else if (bManaged && !Session->bIsLocalHMDHost)
		{
			Message = LOCTEXT("Guest", "Motion Parallax is Host only.");
		}
		if (Session->bLayoutUpdatedSinceMyCalibration && !Session->bIsLocalHMDCalibrating)
		{
			Message = LOCTEXT("LayoutChanged", "Screen layout updated. Calibrate again when ready.");
		}
		if (bUsesSpaceSetup)
		{
			const FText SetupHint = SpaceSetup->GetSpaceSetupHint();
			if (!SetupHint.IsEmpty())
			{
				Message = SetupHint;
			}
		}
		Hint->SetText(Message);
	}
}

void UHUICRSyncCalibrationMenu::OpenSpaceSetup()
{
	if (SpaceSetup.IsValid() && SpaceSetup->CanLaunchSpaceSetup())
	{
		SpaceSetup->LaunchSpaceSetup();
	}
}

void UHUICRSyncCalibrationMenu::CancelTurn()
{
	if (Session.IsValid())
	{
		Session->CancelCalibrationTurn();
	}
}

void UHUICRSyncCalibrationMenu::SetGameParallax(bool bEnabled)
{
	for (TActorIterator<AHUICRSyncHMDManagerBase> It(GetWorld()); It; ++It)
	{
		It->ChangeMotionParallaxState(bEnabled);
		break;
	}
}

#undef LOCTEXT_NAMESPACE
