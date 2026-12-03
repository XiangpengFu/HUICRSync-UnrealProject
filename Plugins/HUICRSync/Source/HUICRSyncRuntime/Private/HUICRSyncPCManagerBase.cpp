#include "HUICRSyncPCManagerBase.h"

#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "HUICRSyncActor.h"
#include "HUICRSyncCalibrationSaveGame.h"
#include "HUICRSyncCalibrator_PC.h"
#include "HUICRSyncPCScreenVisual.h"
#include "HUICRSyncSubsystem.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/Crc.h"

#if HUICR_WITH_NDISPLAY
#include "Components/DisplayClusterCameraComponent.h"
#include "DisplayClusterRootActor.h"
#include "Game/IDisplayClusterGameManager.h"
#include "IDisplayCluster.h"
#include "IDisplayClusterCallbacks.h"
#endif

AHUICRSyncPCManagerBase::AHUICRSyncPCManagerBase()
{
	LocalRole = EHUICRSyncRole::PC;
	PCScreenVisualClass = AHUICRSyncPCScreenVisual::StaticClass();
	PCCalibratorClass = AHUICRSyncCalibrator_PC::StaticClass();
}

void AHUICRSyncPCManagerBase::BeginPlay()
{
	Super::BeginPlay();

	if (SyncSubsystem)
	{
		SyncSubsystem->OnCalibrationStateChanged.AddDynamic(this, &AHUICRSyncPCManagerBase::OnSubsystemCalibrationStateChanged);
		SyncSubsystem->OnMotionParallaxStateChanged.AddDynamic(this, &AHUICRSyncPCManagerBase::OnSubsystemMotionParallaxStateChanged);
		SyncSubsystem->OnSelectedScreenChanged.AddDynamic(this, &AHUICRSyncPCManagerBase::OnSubsystemSelectedScreenChanged);
		SyncSubsystem->OnCommandReceived.AddDynamic(this, &AHUICRSyncPCManagerBase::OnSubsystemCommandReceived);
		SyncSubsystem->OnParticipantsChanged.AddDynamic(this, &AHUICRSyncPCManagerBase::OnParticipantsChanged);
	}
#if HUICR_WITH_NDISPLAY
	if (bInitializeNDisplayOnBeginPlay && IDisplayCluster::IsAvailable() &&
		IDisplayCluster::Get().GetOperationMode() == EDisplayClusterOperationMode::Cluster)
	{
		// nDisplay can spawn the root selected by the launch configuration after the map's BeginPlay.
		IDisplayCluster::Get().GetCallbacks().OnDisplayClusterStartScene().AddUObject(this, &ThisClass::OnDisplaySceneStarted);
		OnDisplaySceneStarted();
		return;
	}
#endif
	if (bInitializeNDisplayOnBeginPlay) { InitializeNDisplayScreens(); }
	if (SyncSubsystem) { SyncSubsystem->RegisterCalibrationManager(this); }
}

#if HUICR_WITH_NDISPLAY
void AHUICRSyncPCManagerBase::OnDisplaySceneStarted()
{
	const IDisplayClusterGameManager* Game = IDisplayCluster::Get().GetGameMgr();
	ADisplayClusterRootActor* Root = Game ? Game->GetRootActor() : nullptr;
	if (IsValid(Root) && Root->GetWorld() == GetWorld())
	{
		IDisplayCluster::Get().GetCallbacks().OnDisplayClusterStartScene().RemoveAll(this);
		if (Root != NDisplayActor || PCScreenBindings.IsEmpty()) { InitializeNDisplayScreens(); }
		if (SyncSubsystem) { SyncSubsystem->RegisterCalibrationManager(this); }
	}
}
#endif

void AHUICRSyncPCManagerBase::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
#if HUICR_WITH_NDISPLAY
	if (IDisplayCluster::IsAvailable())
	{
		IDisplayCluster::Get().GetCallbacks().OnDisplayClusterStartScene().RemoveAll(this);
	}
#endif
	StopSendingPCCalibrationReference();

	if (SyncSubsystem)
	{
		SyncSubsystem->OnCalibrationStateChanged.RemoveDynamic(this, &AHUICRSyncPCManagerBase::OnSubsystemCalibrationStateChanged);
		SyncSubsystem->OnMotionParallaxStateChanged.RemoveDynamic(this, &AHUICRSyncPCManagerBase::OnSubsystemMotionParallaxStateChanged);
		SyncSubsystem->OnSelectedScreenChanged.RemoveDynamic(this, &AHUICRSyncPCManagerBase::OnSubsystemSelectedScreenChanged);
		SyncSubsystem->OnCommandReceived.RemoveDynamic(this, &AHUICRSyncPCManagerBase::OnSubsystemCommandReceived);
		SyncSubsystem->OnParticipantsChanged.RemoveDynamic(this, &AHUICRSyncPCManagerBase::OnParticipantsChanged);
	}

	Super::EndPlay(EndPlayReason);
}

void AHUICRSyncPCManagerBase::SetPCCalibratorTransform(const FTransform& InPCCalibratorTransform)
{
	PCCalibratorTransform = InPCCalibratorTransform;
}

bool AHUICRSyncPCManagerBase::RecalculateHMDPCTransforms()
{
	if (!SyncSubsystem)
	{
		return false;
	}

	if (!RefreshPCCalibratorTransform())
	{
		return false;
	}

	SyncSubsystem->HMDToPCTransform = LastHMDCalibratorPayload.Transform.Inverse() * PCCalibratorTransform;
	SyncSubsystem->PCToHMDTransform = PCCalibratorTransform.Inverse() * LastHMDCalibratorPayload.Transform;
	return true;
}

bool AHUICRSyncPCManagerBase::RefreshPCCalibratorTransform()
{
	const FHUICRSyncPCScreenBinding* MainBinding = FindPCScreenBinding(0);
	if (MainBinding && IsValid(MainBinding->SpawnedCalibrator))
	{
		MainBinding->SpawnedCalibrator->UpdateTransformFromBoundScreen();
		SetPCCalibratorTransform(MainBinding->SpawnedCalibrator->GetActorTransform());
		return true;
	}

	return false;
}

bool AHUICRSyncPCManagerBase::SpawnPCCalibrator(int32 ScreenID)
{
	FHUICRSyncPCScreenBinding* Binding = FindPCScreenBinding(ScreenID);
	if (!Binding || !IsValid(Binding->ScreenComponent) || !PCCalibratorClass || !GetWorld())
	{
		return false;
	}

	if (IsValid(Binding->SpawnedCalibrator))
	{
		Binding->SpawnedCalibrator->BindScreenComponent(ScreenID, Binding->ScreenComponent);
		Binding->SpawnedCalibrator->SetCalibratorScale(PCCalibratorScale);
		return true;
	}

	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	SpawnParams.bNoFail = true;
	SpawnParams.Owner = this;

	AHUICRSyncCalibrator_PC* NewCalibrator = GetWorld()->SpawnActor<AHUICRSyncCalibrator_PC>(
		PCCalibratorClass,
		Binding->ScreenComponent->GetComponentTransform(),
		SpawnParams);

	if (!IsValid(NewCalibrator))
	{
		return false;
	}

	NewCalibrator->BindScreenComponent(ScreenID, Binding->ScreenComponent);
	NewCalibrator->SetCalibratorScale(PCCalibratorScale);
	Binding->SpawnedCalibrator = NewCalibrator;
	return true;
}

int32 AHUICRSyncPCManagerBase::SpawnAllPCCalibrators()
{
	int32 SpawnedOrUpdatedCount = 0;
	for (const FHUICRSyncPCScreenBinding& Binding : PCScreenBindings)
	{
		SpawnedOrUpdatedCount += SpawnPCCalibrator(Binding.ScreenID) ? 1 : 0;
	}

	RefreshPCCalibratorTransform();
	return SpawnedOrUpdatedCount;
}

void AHUICRSyncPCManagerBase::SetPCCalibratorScale(const FVector& NewScale)
{
	PCCalibratorScale = NewScale;
	ApplyPCCalibratorScale();
}

void AHUICRSyncPCManagerBase::ApplyPCCalibratorScale()
{
	for (FHUICRSyncPCScreenBinding& Binding : PCScreenBindings)
	{
		if (IsValid(Binding.SpawnedCalibrator))
		{
			Binding.SpawnedCalibrator->SetCalibratorScale(PCCalibratorScale);
		}
	}

	RefreshPCCalibratorTransform();
}

bool AHUICRSyncPCManagerBase::SendPCCalibrationReference()
{
	if (!SyncSubsystem)
	{
		return false;
	}

	if (!RefreshPCCalibratorTransform())
	{
		UE_LOG(LogTemp, Warning, TEXT("HUICRSync PC cannot send calibration reference because PC calibrator transform is unavailable."));
		return false;
	}

	FHUICRSyncCalibratorPayload Payload;
	Payload.ActorID = 0;
	Payload.Transform = PCCalibratorTransform;
	const bool bQueuedPayload = QueueCalibratorPayload(Payload);
	if (bQueuedPayload)
	{
		SyncSubsystem->SendAllQueuedStates();
		++PCCalibrationReferenceSendCount;
	}
	return bQueuedPayload;
}

void AHUICRSyncPCManagerBase::SendPCCalibrationReferenceTick()
{
	if (bWaitingForHMDCalibrationReferenceAck)
	{
		SendPCCalibrationReference();
	}
}

void AHUICRSyncPCManagerBase::StartSendingPCCalibrationReferenceUntilAck()
{
	if (!SyncSubsystem || SyncSubsystem->HostParticipantId == 0)
	{
		return;
	}
	CalibrationReferenceRecipientId = SyncSubsystem->HostParticipantId;
	bWaitingForHMDCalibrationReferenceAck = true;
	PCCalibrationReferenceSendCount = 0;
	SendPCCalibrationReference();

	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(PCCalibrationReferenceTimerHandle);
		World->GetTimerManager().SetTimer(
			PCCalibrationReferenceTimerHandle,
			this,
			&AHUICRSyncPCManagerBase::SendPCCalibrationReferenceTick,
			FMath::Max(0.02f, PCCalibrationReferenceSendInterval),
			true);
	}
}

void AHUICRSyncPCManagerBase::StopSendingPCCalibrationReference()
{
	CalibrationReferenceRecipientId = 0;
	bWaitingForHMDCalibrationReferenceAck = false;
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(PCCalibrationReferenceTimerHandle);
	}
}

void AHUICRSyncPCManagerBase::OnParticipantsChanged()
{
	if (bWaitingForHMDCalibrationReferenceAck && CalibrationReferenceRecipientId != SyncSubsystem->HostParticipantId)
	{
		StopSendingPCCalibrationReference();
	}
}

void AHUICRSyncPCManagerBase::CompleteCalibrationAfterHMDReferenceAck()
{
	if (!SyncSubsystem)
	{
		return;
	}

	StopSendingPCCalibrationReference();
	RestoreDefaultViewport();
	SyncSubsystem->bCalibrationState = false;
	SyncSubsystem->OnCalibrationStateChanged.Broadcast(false);
	SyncSubsystem->OnCalibrationReady.Broadcast();
	SyncSubsystem->StartInitialSpawnSync();
}

bool AHUICRSyncPCManagerBase::SendLocalScreenPayload(int32 ScreenID, const FTransform& ScreenTransform, bool bRemoteControlsLocalScreen)
{
	FHUICRSyncScreenPayload Payload;
	Payload.ScreenID = ScreenID;
	Payload.Transform = ScreenTransform;
	Payload.InitialTransform = Payload.Transform;
	Payload.bRemoteControlsLocalScreen = bRemoteControlsLocalScreen;
	return QueueScreenPayload(Payload);
}

bool AHUICRSyncPCManagerBase::InitializeNDisplayScreens()
{
#if HUICR_WITH_NDISPLAY
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}

	const IDisplayClusterGameManager* Game = IDisplayCluster::IsAvailable() ? IDisplayCluster::Get().GetGameMgr() : nullptr;
	ADisplayClusterRootActor* DisplayClusterActor = Game ? Game->GetRootActor() : nullptr;
	if (!IsValid(DisplayClusterActor) || DisplayClusterActor->GetWorld() != World)
	{
		DisplayClusterActor = Cast<ADisplayClusterRootActor>(UGameplayStatics::GetActorOfClass(World, ADisplayClusterRootActor::StaticClass()));
	}
	NDisplayActor = DisplayClusterActor;
	if (!DisplayClusterActor)
	{
		return false;
	}

	DefaultViewportComponent = DisplayClusterActor->GetDefaultCamera();
	if (!DefaultViewportComponent && !DefaultViewportComponentName.IsNone())
	{
		DefaultViewportComponent = DisplayClusterActor->GetComponentByName<USceneComponent>(
			DefaultViewportComponentName.ToString());
	}
	if (!DefaultViewportComponent)
	{
		DefaultViewportComponent = Cast<USceneComponent>(
			DisplayClusterActor->GetComponentByClass(UDisplayClusterCameraComponent::StaticClass()));
	}
	if (DefaultViewportComponent)
	{
		DefaultViewportTransform = DefaultViewportComponent->GetComponentTransform();
	}

	PCMainScreen = DisplayClusterActor->GetComponentByName<UStaticMeshComponent>(MainScreenComponentName.ToString());
	if (PCMainScreen && DefaultViewportComponent)
	{
		DefaultViewportOffsetFromMainScreen =
			DefaultViewportTransform.GetLocation() - PCMainScreen->GetComponentTransform().GetLocation();
	}

	TMap<USceneComponent*, FTransform> PreviousScreenBaselines;
	for (FHUICRSyncPCScreenBinding& Binding : PCScreenBindings)
	{
		PreviousScreenBaselines.Add(Binding.ScreenComponent, Binding.InitialTransform);
		if (IsValid(Binding.SpawnedVisualActor))
		{
			Binding.SpawnedVisualActor->Destroy();
		}

		if (IsValid(Binding.SpawnedCalibrator))
		{
			Binding.SpawnedCalibrator->Destroy();
		}
	}
	PCScreenBindings.Reset();

	int32 NextScreenID = 0;
	if (PCMainScreen)
	{
		RegisterPCScreenComponent(0, PCMainScreen, bApplyMainScreenTransformAutomatically);
		NextScreenID = 1;
	}

	TArray<UActorComponent*> TaggedScreenComponents =
		DisplayClusterActor->GetComponentsByTag(UStaticMeshComponent::StaticClass(), ScreenComponentTag);
	for (UActorComponent* Component : TaggedScreenComponents)
	{
		UStaticMeshComponent* ScreenComponent = Cast<UStaticMeshComponent>(Component);
		if (!ScreenComponent || ScreenComponent == PCMainScreen)
		{
			continue;
		}

		RegisterPCScreenComponent(NextScreenID, ScreenComponent, true);
		++NextScreenID;
	}

	// Rebuilding the bindings for a live root must not replace its authored sizes with calibrated sizes.
	for (FHUICRSyncPCScreenBinding& Binding : PCScreenBindings)
	{
		if (const FTransform* Baseline = PreviousScreenBaselines.Find(Binding.ScreenComponent))
		{
			Binding.InitialTransform = *Baseline;
		}
	}

	if (bAutoSpawnPCCalibrators)
	{
		SpawnAllPCCalibrators();
	}

	return PCScreenBindings.Num() > 0;
#else
	return false;
#endif
}

bool AHUICRSyncPCManagerBase::RegisterPCScreenComponent(int32 ScreenID, USceneComponent* ScreenComponent, bool bApplyTransformAutomatically)
{
	if (!IsValid(ScreenComponent))
	{
		return false;
	}

	if (FHUICRSyncPCScreenBinding* ExistingBinding = FindPCScreenBinding(ScreenID))
	{
		if (ExistingBinding->ScreenComponent != ScreenComponent)
		{
			ExistingBinding->ScreenComponent = ScreenComponent;
			ExistingBinding->InitialTransform = ScreenComponent->GetComponentTransform();
		}
		ExistingBinding->bApplyTransformAutomatically = bApplyTransformAutomatically;
		if (IsValid(ExistingBinding->SpawnedVisualActor))
		{
			ExistingBinding->SpawnedVisualActor->BindScreenComponent(ScreenID, ScreenComponent);
		}
		else if (bAutoSpawnPCScreenDissolveBoxes)
		{
			SpawnPCScreenVisual(ScreenID);
		}

		if (bAutoSpawnPCCalibrators)
		{
			SpawnPCCalibrator(ScreenID);
		}
		return true;
	}

	FHUICRSyncPCScreenBinding NewBinding;
	NewBinding.ScreenID = ScreenID;
	NewBinding.ScreenComponent = ScreenComponent;
	NewBinding.InitialTransform = ScreenComponent->GetComponentTransform();
	NewBinding.bApplyTransformAutomatically = bApplyTransformAutomatically;
	PCScreenBindings.Add(NewBinding);
	if (bAutoSpawnPCScreenDissolveBoxes)
	{
		SpawnPCScreenVisual(ScreenID);
	}
	if (bAutoSpawnPCCalibrators)
	{
		SpawnPCCalibrator(ScreenID);
	}
	return true;
}

bool AHUICRSyncPCManagerBase::SpawnPCScreenVisual(int32 ScreenID)
{
	FHUICRSyncPCScreenBinding* Binding = FindPCScreenBinding(ScreenID);
	if (!Binding || !IsValid(Binding->ScreenComponent) || !PCScreenVisualClass || !GetWorld())
	{
		return false;
	}

	if (IsValid(Binding->SpawnedVisualActor))
	{
		Binding->SpawnedVisualActor->Destroy();
		Binding->SpawnedVisualActor = nullptr;
	}

	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	SpawnParams.Owner = this;

	AHUICRSyncPCScreenVisual* NewVisual = GetWorld()->SpawnActor<AHUICRSyncPCScreenVisual>(
		PCScreenVisualClass,
		Binding->ScreenComponent->GetComponentTransform(),
		SpawnParams);

	if (!NewVisual)
	{
		return false;
	}

	NewVisual->BindScreenComponent(ScreenID, Binding->ScreenComponent);
	NewVisual->SetCalibrationVisible(SyncSubsystem ? SyncSubsystem->bCalibrationState : false);
	Binding->SpawnedVisualActor = NewVisual;
	return true;
}

bool AHUICRSyncPCManagerBase::UpdatePCScreenVisual(int32 ScreenID)
{
	FHUICRSyncPCScreenBinding* Binding = FindPCScreenBinding(ScreenID);
	if (!Binding || !IsValid(Binding->SpawnedVisualActor))
	{
		return false;
	}

	Binding->SpawnedVisualActor->UpdateTransformFromReferencedScreen();
	return true;
}

bool AHUICRSyncPCManagerBase::RestorePCScreen(int32 ScreenID)
{
	FHUICRSyncPCScreenBinding* Binding = FindPCScreenBinding(ScreenID);
	if (!Binding || !IsValid(Binding->ScreenComponent))
	{
		return false;
	}

	Binding->ScreenComponent->SetWorldTransform(Binding->InitialTransform);
	UpdatePCScreenVisual(ScreenID);
	return true;
}

void AHUICRSyncPCManagerBase::ApplyNDisplayScreenPreset(const FHUICRSyncPCScreenBinding& Binding)
{
	FTransform Target = Binding.InitialTransform;
	const FHUICRSyncPCScreenBinding* Main = FindPCScreenBinding(0);
	if (Binding.ScreenID != 0 && Main && IsValid(Main->ScreenComponent))
	{
		// Move the authored arrangement rigidly with the main screen. Mesh scale describes panel dimensions.
		const FQuat RotationDelta = Main->ScreenComponent->GetComponentQuat() * Main->InitialTransform.GetRotation().Inverse();
		const FVector AuthoredOffset = Target.GetLocation() - Main->InitialTransform.GetLocation();
		Target.SetLocation(Main->ScreenComponent->GetComponentLocation() + RotationDelta.RotateVector(AuthoredOffset));
		Target.SetRotation((RotationDelta * Target.GetRotation()).GetNormalized());
	}
	FVector Scale = Target.GetScale3D();
	Scale.X = Binding.ScreenComponent->GetComponentScale().X;
	Target.SetScale3D(Scale);
	if (!Binding.ScreenComponent->GetComponentTransform().Equals(Target))
	{
		Binding.ScreenComponent->SetWorldTransform(Target);
		UpdatePCScreenVisual(Binding.ScreenID);
	}
}

bool AHUICRSyncPCManagerBase::ApplyHMDScreenPayload(const FHUICRSyncScreenPayload& Payload)
{
	FHUICRSyncPCScreenBinding* Binding = FindPCScreenBinding(Payload.ScreenID);
	if (!Binding || !IsValid(Binding->ScreenComponent))
	{
		return false;
	}

	if (!Payload.bRemoteControlsLocalScreen)
	{
		ApplyNDisplayScreenPreset(*Binding);

		// HMD sends screen payloads in PC space after applying the PC calibrator reference.
		// If PC owns this screen, send the restored PC-space screen back for HMD-side conversion.
		if (Payload.ScreenID != 0 && (!SyncSubsystem || !SyncSubsystem->UsesManagedCalibration()))
		{
			SendPCScreenPayload(Payload.ScreenID);
		}
		return true;
	}

	FTransform PCScreenTransform = Payload.Transform;
	if (Payload.ScreenID == 0)
	{
		FTransform MainScreenTransform = Binding->InitialTransform;

		const FQuat HMDRotationDelta =
			Payload.InitialTransform.GetRotation().Inverse() * Payload.Transform.GetRotation();
		const FQuat MainScreenRotation =
			Binding->InitialTransform.GetRotation() * HMDRotationDelta;
		MainScreenTransform.SetRotation(MainScreenRotation.GetNormalized());

		// Keep the PC main screen thickness from nDisplay while accepting the HMD-adjusted Y/Z scale in PC space.
		FVector MainScreenScale = PCScreenTransform.GetScale3D();
		MainScreenScale.X = Binding->InitialTransform.GetScale3D().X;
		MainScreenTransform.SetScale3D(MainScreenScale);

		Binding->ScreenComponent->SetWorldTransform(MainScreenTransform);
		UpdatePCScreenVisual(Payload.ScreenID);
		OnPCScreenTransformResolved.Broadcast(Payload.ScreenID, Payload, MainScreenTransform);
		return true;
	}

	if (Payload.ScreenID != 0 && PCMainScreen)
	{
		FVector PCScale = PCScreenTransform.GetScale3D();
		PCScale.X = PCMainScreen->GetComponentScale().X;
		PCScreenTransform.SetScale3D(PCScale);
	}

	if (Binding->bApplyTransformAutomatically)
	{
		Binding->ScreenComponent->SetWorldTransform(PCScreenTransform);
		UpdatePCScreenVisual(Payload.ScreenID);
	}

	OnPCScreenTransformResolved.Broadcast(Payload.ScreenID, Payload, PCScreenTransform);
	return true;
}

bool AHUICRSyncPCManagerBase::SendPCScreenPayload(int32 ScreenID)
{
	const FHUICRSyncPCScreenBinding* Binding = FindPCScreenBinding(ScreenID);
	if (!Binding || !IsValid(Binding->ScreenComponent))
	{
		return false;
	}

	const bool bQueuedPayload = SendLocalScreenPayload(ScreenID, Binding->ScreenComponent->GetComponentTransform(), false);
	if (bQueuedPayload && SyncSubsystem)
	{
		SyncSubsystem->SendAllQueuedStates();
	}

	return bQueuedPayload;
}

bool AHUICRSyncPCManagerBase::SelectPCScreen(int32 ScreenID)
{
	const FHUICRSyncPCScreenBinding* Binding = FindPCScreenBinding(ScreenID);
	if (!Binding || !IsValid(Binding->ScreenComponent) || !DefaultViewportComponent)
	{
		return false;
	}

	const float OffsetLength = DefaultViewportOffsetFromMainScreen.Length();
	const FVector NewLocation =
		Binding->ScreenComponent->GetComponentLocation() +
		(Binding->ScreenComponent->GetForwardVector() * -1.0f) * OffsetLength;

	DefaultViewportComponent->SetWorldLocation(NewLocation);
	DefaultViewportComponent->SetWorldRotation(Binding->ScreenComponent->GetComponentRotation());
	return true;
}

bool AHUICRSyncPCManagerBase::RestoreDefaultViewport()
{
	bool bRestored = false;

	if (DefaultViewportComponent)
	{
		DefaultViewportComponent->SetWorldTransform(DefaultViewportTransform);
		bRestored = true;
	}

	return bRestored;
}

bool AHUICRSyncPCManagerBase::ApplyHMDTransformToDefaultViewport(const FTransform& HMDTransform, const UObject* PoseSource)
{
	const AHUICRSyncActor* Pawn = Cast<AHUICRSyncActor>(PoseSource);
	if (Pawn && Pawn->TypeCode == EHUICRSyncActorType::HMDPawn &&
		(!SyncSubsystem || SyncSubsystem->HostParticipantId <= 0 || Pawn->ActorID != SyncSubsystem->HostParticipantId))
	{
		return false;
	}
	LastHMDTransform = HMDTransform;

	if (!SyncSubsystem || !DefaultViewportComponent || !SyncSubsystem->bMotionParallaxState || SyncSubsystem->bGameStopped)
	{
		return false;
	}

	//OnHMDTransformReceived.Broadcast(HMDTransform);
	LastResolvedDefaultViewportTransform = HMDTransform;
	LastResolvedDefaultViewportTransform.SetScale3D(FVector::OneVector);
	LastTrackedGameViewpoint = LastResolvedDefaultViewportTransform;
	bHasTrackedGameViewpoint = true;
	DefaultViewportComponent->SetWorldTransform(LastResolvedDefaultViewportTransform);
	OnDefaultViewportTransformResolved.Broadcast(LastResolvedDefaultViewportTransform);
	return true;
}

void AHUICRSyncPCManagerBase::OnSubsystemMotionParallaxStateChanged(bool bNewMotionParallaxState)
{
	if (!bNewMotionParallaxState && bRestoreDefaultViewportWhenMotionParallaxDisabled &&
		!SyncSubsystem->UsesManagedCalibration())
	{
		RestoreDefaultViewport();
	}
}

FTransform AHUICRSyncPCManagerBase::GetViewpointReference() const
{
	FTransform Origin = IsValid(NDisplayActor) ? NDisplayActor->GetActorTransform() : GetActorTransform();
	Origin.SetScale3D(FVector::OneVector);
	return Origin;
}

FString AHUICRSyncPCManagerBase::GetPCLayoutSaveSlot() const
{
	if (SyncSubsystem && SyncSubsystem->GetCurrentDemoScene() != EHUICRDemoScene::None)
	{
		return TEXT("HUICRSync_Demo_PCLayout");
	}
	const FString Map = GetWorld()->GetOutermost()->GetName();
	const FString DisplayConfig = IsValid(NDisplayActor) ? NDisplayActor->GetClass()->GetPathName() : GetClass()->GetPathName();
	return FString::Printf(TEXT("HUICRSync_PC_%08x"), FCrc::StrCrc32(*(Map + TEXT("|") + DisplayConfig)));
}

FTransform AHUICRSyncPCManagerBase::GetMainCalibrationReference(const FHUICRSyncPCScreenBinding& Main) const
{
	FTransform Reference = Main.ScreenComponent->GetComponentTransform();
	Reference.SetScale3D(IsValid(Main.SpawnedCalibrator) ? Main.SpawnedCalibrator->GetActorScale3D() : PCCalibratorScale);
	return Reference;
}

bool AHUICRSyncPCManagerBase::CaptureCalibrationLayout(FHUICRSyncCalibrationLayout& Layout)
{
	const FHUICRSyncPCScreenBinding* Main = FindPCScreenBinding(0);
	if (!Main || !IsValid(Main->ScreenComponent))
	{
		return false;
	}
	Layout.Screens.Reset();
	for (const FHUICRSyncPCScreenBinding& Binding : PCScreenBindings)
	{
		if (!IsValid(Binding.ScreenComponent))
		{
			return false;
		}
		FHUICRSyncScreenPayload& Screen = Layout.Screens.AddDefaulted_GetRef();
		Screen.ScreenID = Binding.ScreenID;
		Screen.Transform = Binding.ScreenComponent->GetComponentTransform();
		Screen.InitialTransform = Binding.InitialTransform;
	}
	Layout.MainReference = GetMainCalibrationReference(*Main);
	return Layout.MainReference.IsValid() && Layout.MainReference.GetScale3D().GetAbsMin() > UE_SMALL_NUMBER;
}

bool AHUICRSyncPCManagerBase::PreviewHostLayout(const FHUICRSyncCalibrationLayout& Measurements,
	const FHUICRSyncCalibrationLayout& CommittedLayout, FHUICRSyncCalibrationLayout& Result)
{
	FHUICRSyncCalibrationLayout Before;
	if (!CaptureCalibrationLayout(Before) || Before.Screens.Num() > 48 ||
		!Measurements.Screens.ContainsByPredicate([](const FHUICRSyncScreenPayload& Screen) { return Screen.ScreenID == 0; }))
	{
		return false;
	}
	if (Measurements.MainReference.GetScale3D().GetAbsMin() <= UE_SMALL_NUMBER)
	{
		return false;
	}
	FHUICRSyncGuestActorMapping ScreenMapping = FHUICRSyncGuestActorMapping::FromCalibrationReferences(
		Before.MainReference, Measurements.MainReference);
	const bool bFirstLayout = !CommittedLayout.Id.IsValid();
	TSet<int32> ControlledScreenIds;
	Before.Screens.Sort([](const FHUICRSyncScreenPayload& A, const FHUICRSyncScreenPayload& B) { return A.ScreenID < B.ScreenID; });
	for (const FHUICRSyncScreenPayload& PreviousScreen : Before.Screens)
	{
		const int32 ScreenID = PreviousScreen.ScreenID;
		const FHUICRSyncPCScreenBinding* Binding = FindPCScreenBinding(ScreenID);
		if (!Binding || !IsValid(Binding->ScreenComponent))
		{
			continue;
		}
		const auto HasSameID = [ScreenID](const FHUICRSyncScreenPayload& Screen) { return Screen.ScreenID == ScreenID; };
		const FHUICRSyncScreenPayload* Measurement = Measurements.Screens.FindByPredicate(HasSameID);
		const FHUICRSyncScreenPayload* Preference = Measurement ? Measurement : CommittedLayout.Screens.FindByPredicate(HasSameID);
		const bool bControlled = Preference && Preference->bRemoteControlsLocalScreen;
		if (bControlled)
		{
			ControlledScreenIds.Add(ScreenID);
		}
		else
		{
			ApplyNDisplayScreenPreset(*Binding);
		}
		if (Measurement && (bFirstLayout || (bControlled && Measurements.EditedScreenIds.Contains(ScreenID))))
		{
			FHUICRSyncScreenPayload Screen = *Measurement;
			Screen.Transform = ScreenMapping.ToPC(Screen.Transform);
			Screen.InitialTransform = ScreenMapping.ToPC(Screen.InitialTransform);
			if (bControlled && ApplyHMDScreenPayload(Screen))
			{
				Result.EditedScreenIds.Add(ScreenID);
			}
			OnScreenPayloadReceived.Broadcast(Screen);
		}
		if (ScreenID == 0)
		{
			// A measured secondary and the headset's final reply must use the same resolved main reference.
			const FHUICRSyncPCScreenBinding* Main = FindPCScreenBinding(0);
			if (!Main || !IsValid(Main->ScreenComponent))
			{
				RestoreCalibrationLayout(Before);
				return false;
			}
			ScreenMapping = FHUICRSyncGuestActorMapping::FromCalibrationReferences(
				GetMainCalibrationReference(*Main), Measurements.MainReference);
		}
	}
	if (!CaptureCalibrationLayout(Result))
	{
		RestoreCalibrationLayout(Before);
		return false;
	}
	Result.HostHMDCalibratorScale = Measurements.MainReference.GetScale3D();
	for (auto& Screen : Result.Screens)
	{
		Screen.bRemoteControlsLocalScreen = ControlledScreenIds.Contains(Screen.ScreenID);
	}
	return true;
}

void AHUICRSyncPCManagerBase::RestoreCalibrationLayout(const FHUICRSyncCalibrationLayout& Layout)
{
	for (const FHUICRSyncPCScreenBinding& Binding : PCScreenBindings)
	{
		if (!IsValid(Binding.ScreenComponent))
		{
			continue;
		}
		const FHUICRSyncScreenPayload* Saved = Layout.Screens.FindByPredicate(
			[&Binding](const FHUICRSyncScreenPayload& Screen) { return Screen.ScreenID == Binding.ScreenID; });
		Binding.ScreenComponent->SetWorldTransform(Saved ? Saved->Transform : Binding.InitialTransform);
		UpdatePCScreenVisual(Binding.ScreenID);
	}
	RefreshPCCalibratorTransform();
}

bool AHUICRSyncPCManagerBase::SaveCommittedCalibration(const FHUICRSyncCalibrationLayout& Layout, bool bGameMotionParallax)
{
	auto* Save = NewObject<UHUICRSyncCalibrationSaveGame>();
	Save->PCLayoutVersion = Layout.Version;
	Save->PCLayoutId = Layout.Id;
	Save->PCLayoutScreens = Layout.Screens;
	Save->HostHMDCalibratorScale = Layout.HostHMDCalibratorScale;
	const FTransform Origin = GetViewpointReference();
	for (FHUICRSyncScreenPayload& Screen : Save->PCLayoutScreens)
	{
		Screen.Transform = Screen.Transform.GetRelativeTransform(Origin);
		Screen.InitialTransform = Screen.InitialTransform.GetRelativeTransform(Origin);
	}
	Save->PCMainReference = Layout.MainReference.GetRelativeTransform(Origin);
	Save->bMotionParallaxState = bGameMotionParallax;
	Save->bHasFixedGameViewpoint = bHasFixedViewpoint;
	Save->FixedGameViewpointRelative = FixedViewpointRelative;
	const FString Slot = GetPCLayoutSaveSlot();
	if (SyncSubsystem && SyncSubsystem->GetCurrentDemoScene() != EHUICRDemoScene::None && UGameplayStatics::DoesSaveGameExist(Slot, 0))
	{
		if (const auto* Previous = Cast<UHUICRSyncCalibrationSaveGame>(UGameplayStatics::LoadGameFromSlot(Slot, 0)))
		{
			for (const FHUICRSyncScreenPayload& Screen : Previous->PCLayoutScreens)
			{
				if (!FindPCScreenBinding(Screen.ScreenID)) { Save->PCLayoutScreens.Add(Screen); }
			}
		}
	}
	return UGameplayStatics::SaveGameToSlot(Save, Slot, 0);
}

bool AHUICRSyncPCManagerBase::LoadCommittedCalibration(FHUICRSyncCalibrationLayout& Layout, bool& bGameMotionParallax)
{
	Layout = {};
	const FString Slot = GetPCLayoutSaveSlot();
	const bool bDemo = SyncSubsystem && SyncSubsystem->GetCurrentDemoScene() != EHUICRDemoScene::None;
	UHUICRSyncCalibrationSaveGame* Save = nullptr;
	if (UGameplayStatics::DoesSaveGameExist(Slot, 0))
	{
		Save = Cast<UHUICRSyncCalibrationSaveGame>(UGameplayStatics::LoadGameFromSlot(Slot, 0));
	}
	else if (bDemo)
	{
		// Older versions keyed saves by both level and nDisplay blueprint class.
		const FString ClassBase = TEXT("/HUICRSync/Blueprints/BP_PC/nDisplays/2k/");
		const FString Single = ClassBase + TEXT("NDC_Single2k_Viewport.NDC_Single2k_Viewport_C");
		const FString Dual = ClassBase + TEXT("NDC_Dual2k_Viewport_Horizontal.NDC_Dual2k_Viewport_Horizontal_C");
		const FString OldMain = TEXT("/HUICRSync/Maps/PC/Main_PC|");
		const FString OldAssembly = TEXT("/Game/Demos/Assembly/Assembly_PC|");
		for (const FString& OldKey : {OldMain + Dual, OldMain + Single, OldAssembly + Single})
		{
			const FString OldSlot = FString::Printf(TEXT("HUICRSync_PC_%08x"), FCrc::StrCrc32(*OldKey));
			if (!UGameplayStatics::DoesSaveGameExist(OldSlot, 0)) { continue; }
			Save = Cast<UHUICRSyncCalibrationSaveGame>(UGameplayStatics::LoadGameFromSlot(OldSlot, 0));
			if (Save && Save->PCLayoutId.IsValid())
			{
				UGameplayStatics::SaveGameToSlot(Save, Slot, 0);
				break;
			}
			Save = nullptr;
		}
	}
	if (!Save)
	{
		return false;
	}
	bGameMotionParallax = Save->bMotionParallaxState;
	FixedViewpointRelative = Save->FixedGameViewpointRelative;
	bHasFixedViewpoint = Save->bHasFixedGameViewpoint;
	const FTransform Origin = GetViewpointReference();
	const bool bMatchingScreens = (bDemo || Save->PCLayoutScreens.Num() == PCScreenBindings.Num()) &&
		Save->PCLayoutScreens.ContainsByPredicate([](const FHUICRSyncScreenPayload& Screen) { return Screen.ScreenID == 0; }) &&
		!Save->PCLayoutScreens.ContainsByPredicate([this, bDemo](const FHUICRSyncScreenPayload& Screen)
		{
			return (!bDemo && !FindPCScreenBinding(Screen.ScreenID)) || !Screen.Transform.IsValid();
		});
	if (Save->PCLayoutId.IsValid() && bMatchingScreens)
	{
		Layout.Version = Save->PCLayoutVersion;
		Layout.Id = Save->PCLayoutId;
		Layout.Screens = Save->PCLayoutScreens;
		if (bDemo)
		{
			Layout.Screens.RemoveAll([this](const auto& Screen) { return !FindPCScreenBinding(Screen.ScreenID); });
		}
		Layout.HostHMDCalibratorScale = Save->HostHMDCalibratorScale;
		Layout.MainReference = Save->PCMainReference * Origin;
		for (FHUICRSyncScreenPayload& Screen : Layout.Screens)
		{
			Screen.Transform = Screen.Transform * Origin;
			Screen.InitialTransform = Screen.InitialTransform * Origin;
		}
		RestoreCalibrationLayout(Layout);
		if (bDemo)
		{
			FHUICRSyncCalibrationLayout Current;
			if (CaptureCalibrationLayout(Current))
			{
				for (const auto& Binding : Current.Screens)
				{
					if (!Layout.Screens.ContainsByPredicate([&Binding](const auto& S) { return S.ScreenID == Binding.ScreenID; }))
					{
						Layout.Screens.Add(Binding);
					}
				}
			}
		}
		const FHUICRSyncPCScreenBinding* Main = FindPCScreenBinding(0);
		if (Main && IsValid(Main->ScreenComponent))
		{
			Layout.MainReference = GetMainCalibrationReference(*Main);
			if (!Save->PCMainReference.GetScale3D().Equals(Layout.MainReference.GetScale3D()))
			{
				// Screen poses are still valid. Headsets calibrated against the old PC
				// ruler must align again before their saved coordinate mapping can be used.
				Layout.Id = FGuid::NewGuid();
				++Layout.Version;
				Save->PCLayoutId = Layout.Id;
				Save->PCLayoutVersion = Layout.Version;
				Save->PCMainReference = Layout.MainReference.GetRelativeTransform(Origin);
				if (!UGameplayStatics::SaveGameToSlot(Save, Slot, 0))
				{
					UE_LOG(LogTemp, Warning, TEXT("HUICRSync could not persist the changed PC calibrator scale in slot %s."), *Slot);
				}
			}
		}
	}
	RestoreFixedGameViewpoint();
	return Layout.Id.IsValid();
}

void AHUICRSyncPCManagerBase::ApplyGameMotionParallax(bool bEnabled, const FHUICRSyncCalibrationLayout& Layout)
{
	if (!bEnabled && bHasTrackedGameViewpoint)
	{
		FixedViewpointRelative = LastTrackedGameViewpoint.GetRelativeTransform(GetViewpointReference());
		bHasFixedViewpoint = true;
	}
	ResetGameViewpointTracking();
	if (!SaveCommittedCalibration(Layout, bEnabled))
	{
		UE_LOG(LogTemp, Warning, TEXT("HUICRSync could not save the game viewpoint."));
	}
	if (!SyncSubsystem->bCalibrationState)
	{
		RestoreFixedGameViewpoint();
	}
}

void AHUICRSyncPCManagerBase::ResetGameViewpointTracking()
{
	bHasTrackedGameViewpoint = false;
}

bool AHUICRSyncPCManagerBase::RestoreFixedGameViewpoint()
{
	if (DefaultViewportComponent && bHasFixedViewpoint)
	{
		DefaultViewportComponent->SetWorldTransform(FixedViewpointRelative * GetViewpointReference());
		return true;
	}
	return SelectPCScreen(0) || RestoreDefaultViewport();
}

void AHUICRSyncPCManagerBase::OnSubsystemCalibrationStateChanged(bool bNewCalibrationState)
{
	ApplyPCCalibratorScale();

	for (FHUICRSyncPCScreenBinding& Binding : PCScreenBindings)
	{
		if (IsValid(Binding.SpawnedCalibrator))
		{
			Binding.SpawnedCalibrator->HandleCalibrationStateChanged(bNewCalibrationState);
		}

		if (IsValid(Binding.SpawnedVisualActor))
		{
			Binding.SpawnedVisualActor->SetCalibrationVisible(bNewCalibrationState);
			Binding.SpawnedVisualActor->UpdateTransformFromReferencedScreen();
		}
	}
}

#if WITH_EDITOR
void AHUICRSyncPCManagerBase::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(AHUICRSyncPCManagerBase, PCCalibratorScale))
	{
		ApplyPCCalibratorScale();
	}
}
#endif

void AHUICRSyncPCManagerBase::OnSubsystemSelectedScreenChanged(int32 ScreenID)
{
	if (!SyncSubsystem->UsesManagedCalibration())
	{
		SelectPCScreen(ScreenID);
	}
}

void AHUICRSyncPCManagerBase::OnSubsystemCommandReceived(const FString& Address, const TArray<FHUICRSyncCommandArg>& Args)
{
	const bool bIsCalibrationReferenceRequest =
		Address.Equals(TEXT("/FromHMD/Calibration/RequestPCReference"), ESearchCase::IgnoreCase) ||
		Address.Equals(TEXT("FromHMD/Calibration/RequestPCReference"), ESearchCase::IgnoreCase);
	if (bIsCalibrationReferenceRequest)
	{
		StartSendingPCCalibrationReferenceUntilAck();
		return;
	}

	const bool bIsCalibrationReferenceApplied =
		Address.Equals(TEXT("/FromHMD/Calibration/ReferenceApplied"), ESearchCase::IgnoreCase) ||
		Address.Equals(TEXT("FromHMD/Calibration/ReferenceApplied"), ESearchCase::IgnoreCase);
	if (bIsCalibrationReferenceApplied && bWaitingForHMDCalibrationReferenceAck)
	{
		CompleteCalibrationAfterHMDReferenceAck();
		return;
	}

	if (Args.IsEmpty())
	{
		return;
	}

	const bool bIsSelectScreenCommand =
		Address.Equals(TEXT("/FromHMD/Calibration/SelectedScreenID"), ESearchCase::IgnoreCase) ||
		Address.Equals(TEXT("FromHMD/Calibration/SelectedScreenID"), ESearchCase::IgnoreCase) ||
		Address.Equals(TEXT("/SelectScreen"), ESearchCase::IgnoreCase) ||
		Address.Equals(TEXT("SelectScreen"), ESearchCase::IgnoreCase);

	if (!bIsSelectScreenCommand || Args[0].Type != EHUICRSyncCommandArgType::Int32)
	{
		return;
	}

	SelectPCScreen(Args[0].IntValue);
}

FHUICRSyncPCScreenBinding* AHUICRSyncPCManagerBase::FindPCScreenBinding(int32 ScreenID)
{
	for (FHUICRSyncPCScreenBinding& Binding : PCScreenBindings)
	{
		if (Binding.ScreenID == ScreenID)
		{
			return &Binding;
		}
	}

	return nullptr;
}

const FHUICRSyncPCScreenBinding* AHUICRSyncPCManagerBase::FindPCScreenBinding(int32 ScreenID) const
{
	for (const FHUICRSyncPCScreenBinding& Binding : PCScreenBindings)
	{
		if (Binding.ScreenID == ScreenID)
		{
			return &Binding;
		}
	}

	return nullptr;
}

void AHUICRSyncPCManagerBase::HandleNetDataReceived()
{
	if (!SyncSubsystem)
	{
		return;
	}

	if (const FHUICRSyncNetInnerMapEntry* ScreenMap = SyncSubsystem->ReceivedDataMap.Find(EHUICRSyncActorType::HUIScreen))
	{
		TArray<FHUICRSyncScreenPayload> DecodedScreenPayloads;
		DecodedScreenPayloads.Reserve(ScreenMap->InnerMap.Num());

		for (const TPair<int32, FHUICRSyncNetEntry>& Pair : ScreenMap->InnerMap)
		{
			FHUICRSyncScreenPayload ScreenPayload;
			if (DecodeScreenEntry(Pair.Value, ScreenPayload))
			{
				LastHMDScreenPayloads.Add(ScreenPayload.ScreenID, ScreenPayload);
				DecodedScreenPayloads.Add(ScreenPayload);
			}
		}

		const FHUICRSyncScreenPayload* MainScreenPayload = DecodedScreenPayloads.FindByPredicate(
			[](const FHUICRSyncScreenPayload& ScreenPayload)
			{
				return ScreenPayload.ScreenID == 0;
			});

		if (MainScreenPayload)
		{
			ApplyHMDScreenPayload(*MainScreenPayload);
			OnScreenPayloadReceived.Broadcast(*MainScreenPayload);

			if (!MainScreenPayload->bRemoteControlsLocalScreen)
			{
				SendPCScreenPayload(MainScreenPayload->ScreenID);
			}
		}

		for (const FHUICRSyncScreenPayload& ScreenPayload : DecodedScreenPayloads)
		{
			if (ScreenPayload.ScreenID == 0)
			{
				continue;
			}

			ApplyHMDScreenPayload(ScreenPayload);
			OnScreenPayloadReceived.Broadcast(ScreenPayload);
		}
	}
}
