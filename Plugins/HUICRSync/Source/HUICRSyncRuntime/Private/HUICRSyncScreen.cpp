#include "HUICRSyncScreen.h"

#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/GameInstance.h"
#include "HUICRSyncCalibrationSaveGame.h"
#include "HUICRSyncSubsystem.h"
#include "HUICRSyncSpaceSetupSubsystem.h"
#include "UObject/UnrealType.h"

AHUICRSyncScreen::AHUICRSyncScreen()
{
	PrimaryActorTick.bCanEverTick = false;

	DefaultSceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("DefaultSceneRoot"));
	RootComponent = DefaultSceneRoot;

	ScreenMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("ScreenMesh"));
	ScreenMesh->SetupAttachment(DefaultSceneRoot);

	TextComponent = CreateDefaultSubobject<UTextRenderComponent>(TEXT("TextComponent"));
	TextComponent->SetupAttachment(ScreenMesh);
}

void AHUICRSyncScreen::ChangeScreenID(int32 NewScreenID)
{
	const bool bChanged = ScreenID != NewScreenID;
	ScreenID = NewScreenID;

	if (TextComponent)
	{
		TextComponent->SetText(FText::AsNumber(ScreenID));
	}
	if (bChanged && SyncSubsystem)
	{
		SyncSubsystem->OnCalibrationUIStateChanged.Broadcast();
	}
}

void AHUICRSyncScreen::ChangeScreenScaleY(float ScaleY)
{
	if (SyncSubsystem && !SyncSubsystem->CanEditCalibrationScreenSize())
	{
		return;
	}
	const FVector CurrentScale = GetActorScale3D();
	SetActorScale3D(FVector(CurrentScale.X, ScaleY, CurrentScale.Z));
}

void AHUICRSyncScreen::ChangeScreenScaleZ(float ScaleZ)
{
	if (SyncSubsystem && !SyncSubsystem->CanEditCalibrationScreenSize())
	{
		return;
	}
	const FVector CurrentScale = GetActorScale3D();
	SetActorScale3D(FVector(CurrentScale.X, CurrentScale.Y, ScaleZ));
}

void AHUICRSyncScreen::ChangeIfControlRemoteScreen(bool bChecked)
{
	if (SyncSubsystem && SyncSubsystem->UsesManagedCalibration() && !SyncSubsystem->bCanEditPCScreenLayout)
	{
		return;
	}
	bControlRemoteScreen = bChecked;
}

FString AHUICRSyncScreen::ResolvePersistentScreenKey()
{
	PersistentScreenKey.TrimStartAndEndInline();
	if (PersistentScreenKey.StartsWith(TEXT("AnchorUUID:")))
	{
		const FString ExistingUUID = PersistentScreenKey.RightChop(11);
		if (ExistingUUID.Len() == 32)
		{
			return PersistentScreenKey;
		}

		// Earlier versions used ExportText on FOculusXRUUID, whose bytes are not
		// reflected UPROPERTY fields. That produced the same "()" key for every anchor.
		PersistentScreenKey.Reset();
	}
	else if (!PersistentScreenKey.IsEmpty())
	{
		return PersistentScreenKey;
	}

	for (AActor* ParentActor = GetAttachParentActor(); ParentActor; ParentActor = ParentActor->GetAttachParentActor())
	{
		const FStructProperty* AnchorUUIDProperty = CastField<FStructProperty>(
			ParentActor->GetClass()->FindPropertyByName(TEXT("AnchorUUID")));
		if (!AnchorUUIDProperty || !AnchorUUIDProperty->Struct || AnchorUUIDProperty->Struct->GetStructureSize() < 16)
		{
			continue;
		}

		const uint8* UUIDBytes = AnchorUUIDProperty->ContainerPtrToValuePtr<uint8>(ParentActor);
		if (!UUIDBytes)
		{
			continue;
		}

		FString UUIDString;
		UUIDString.Reserve(32);
		bool bHasNonZeroByte = false;
		for (int32 ByteIndex = 0; ByteIndex < 16; ++ByteIndex)
		{
			UUIDString += FString::Printf(TEXT("%02X"), UUIDBytes[ByteIndex]);
			bHasNonZeroByte |= UUIDBytes[ByteIndex] != 0;
		}

		if (bHasNonZeroByte)
		{
			PersistentScreenKey = FString::Printf(TEXT("AnchorUUID:%s"), *UUIDString);
			break;
		}
	}

	return PersistentScreenKey;
}

void AHUICRSyncScreen::InitScreen(UHUICRSyncCalibrationSaveGame* SaveGame)
{
	if (!bHasInitializedScreen)
	{
		InitialTransform = GetActorTransform();
		ResolvePersistentScreenKey();

		if (bAutoAssignScreenID && SyncSubsystem)
		{
			ChangeScreenID(SyncSubsystem->AllocateActorID(EHUICRSyncActorType::HUIScreen));
		}
		else
		{
			ChangeScreenID(ScreenID);
		}

		bHasInitializedScreen = true;
	}
	else
	{
		ChangeScreenID(ScreenID);
	}

	if (SaveGame)
	{
		// Loading may run more than once while MRUK screens are being registered.
		// Always rebuild the saved pose from the original spawn transform.
		SetActorTransform(InitialTransform);

		const FVector SavedScale = SaveGame->ScreenScaleMap.FindRef(ScreenID);
		SetActorScale3D(SavedScale.IsNearlyZero() ? GetActorScale3D() : SavedScale);

		if (const FRotator* SavedRotation = SaveGame->ScreenRotationMap.Find(ScreenID))
		{
			AddActorLocalRotation(*SavedRotation);
		}

		if (const FVector* SavedOffset = SaveGame->ScreenOffsetMap.Find(ScreenID))
		{
			AddActorWorldOffset(*SavedOffset);
		}

		if (const bool* SavedControlState = SaveGame->ShouldScreenControlRemoteMap.Find(ScreenID))
		{
			bControlRemoteScreen = *SavedControlState;
		}
		else
		{
			SaveGame->ShouldScreenControlRemoteMap.Add(ScreenID, bControlRemoteScreen);
		}
	}

}

void AHUICRSyncScreen::SaveScreenCalibration(UHUICRSyncCalibrationSaveGame* SaveGame) const
{
	if (!SaveGame)
	{
		return;
	}

	SaveGame->ScreenOffsetMap.Add(ScreenID, GetActorLocation() - InitialTransform.GetLocation());
	// InitScreen reapplies the saved rotation in the original screen's local axes.
	const FQuat LocalRotation = InitialTransform.GetRotation().Inverse() * GetActorQuat();
	SaveGame->ScreenRotationMap.Add(ScreenID, LocalRotation.Rotator());
	SaveGame->ScreenScaleMap.Add(ScreenID, GetActorScale3D());
	SaveGame->ShouldScreenControlRemoteMap.Add(ScreenID, bControlRemoteScreen);
}

FHUICRSyncScreenPayload AHUICRSyncScreen::BuildScreenPayload() const
{
	FHUICRSyncScreenPayload Payload;
	Payload.ScreenID = ScreenID;
	Payload.Transform = GetActorTransform();
	Payload.InitialTransform = InitialTransform;
	Payload.bRemoteControlsLocalScreen = bControlRemoteScreen;
	return Payload;
}

void AHUICRSyncScreen::ApplyScreenPayload(const FHUICRSyncScreenPayload& Payload)
{
	const FQuat CurrentRotation = GetActorQuat();
	FTransform ResolvedTransform = Payload.Transform;
	if (Payload.ScreenID == 0 && !Payload.bRemoteControlsLocalScreen)
	{
		// The HMD main screen defines the active calibration frame. When PC owns
		// the screen, accept its converted position/size without resetting that frame.
		ResolvedTransform.SetRotation(CurrentRotation);
	}

	ChangeScreenID(Payload.ScreenID);
	SetActorTransform(ResolvedTransform);
	bControlRemoteScreen = Payload.bRemoteControlsLocalScreen;

	if (IsValid(SpawnedDissolveBox))
	{
		SpawnedDissolveBox->SetActorTransform(GetActorTransform());
		SpawnedDissolveBox->SetActorScale3D(FVector(1.0f, GetActorScale3D().Y, GetActorScale3D().Z));
	}
}

void AHUICRSyncScreen::SpawnDissolveBoxActor()
{
	if (!ScreenDissolveBoxClass)
	{
		return;
	}

	DestroyDissolveBoxActor();

	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	SpawnParams.bNoFail = true;
	SpawnParams.Owner = this;

	SpawnedDissolveBox = GetWorld()->SpawnActor<AActor>(ScreenDissolveBoxClass, GetActorTransform(), SpawnParams);
	if (SpawnedDissolveBox)
	{
		SpawnedDissolveBox->SetActorScale3D(FVector(1.0f, GetActorScale3D().Y, GetActorScale3D().Z));
	}
}

void AHUICRSyncScreen::DestroyDissolveBoxActor()
{
	if (IsValid(SpawnedDissolveBox))
	{
		SpawnedDissolveBox->Destroy();
	}

	SpawnedDissolveBox = nullptr;
}

void AHUICRSyncScreen::BeginPlay()
{
	Super::BeginPlay();

	SetActorHiddenInGame(true);

	if (UGameInstance* GameInstance = GetGameInstance())
	{
		SyncSubsystem = GameInstance->GetSubsystem<UHUICRSyncSubsystem>();
	}

	if (SyncSubsystem)
	{
		SyncSubsystem->OnCalibrationStateChanged.AddDynamic(this, &AHUICRSyncScreen::HandleCalibrationStateChanged);
		// The desktop target can run without Meta ISDK. Only authored screens with its grab component need this restriction.
		if (UClass* GrabClass = FindObject<UClass>(nullptr, TEXT("/Script/OculusInteraction.IsdkGrabTransformerComponent")))
		{
			GrabComponent = GetComponentByClass(GrabClass);
			if (GrabComponent.IsValid())
			{
				SyncSubsystem->OnCalibrationUIStateChanged.AddDynamic(this, &ThisClass::RefreshGrabPermissions);
				RefreshGrabPermissions();
			}
		}
	}

	ChangeScreenID(ScreenID);
}

void AHUICRSyncScreen::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (EndPlayReason == EEndPlayReason::Destroyed)
	{
		DestroyDissolveBoxActor();
	}
	if (SyncSubsystem)
	{
		SyncSubsystem->OnCalibrationStateChanged.RemoveDynamic(this, &AHUICRSyncScreen::HandleCalibrationStateChanged);
		SyncSubsystem->OnCalibrationUIStateChanged.RemoveDynamic(this, &ThisClass::RefreshGrabPermissions);
	}

	Super::EndPlay(EndPlayReason);
}

void AHUICRSyncScreen::RefreshGrabPermissions()
{
	UActorComponent* Grab = GrabComponent.Get();
	if (!Grab || !SyncSubsystem)
	{
		return;
	}
	const bool bAllowSingle = SyncSubsystem->CanEditCalibrationScreenPose(ScreenID);
	const bool bAllowMulti = SyncSubsystem->CanEditCalibrationScreenSize();
	const bool bOverride = !bAllowSingle || !bAllowMulti;
	if (!bOverride && !bGrabPermissionsOverridden)
	{
		return;
	}

	// Use ISDK's setters to restart any grab already in progress. Ray select and screen ID assignment stay available.
	auto Apply = [&](FName PropertyName, FName SetterName, bool bAllow, TObjectPtr<UObject>& Original)
	{
		const auto* Property = FindFProperty<FObjectPropertyBase>(Grab->GetClass(), PropertyName);
		UFunction* Setter = Grab->FindFunction(SetterName);
		if (!Property || !Setter)
		{
			return;
		}
		UObject* Current = Property->GetObjectPropertyValue_InContainer(Grab);
		if (!bGrabPermissionsOverridden)
		{
			Original = Current;
		}
		UObject* Desired = bAllow ? Original.Get() : nullptr;
		if (Current != Desired)
		{
			Grab->ProcessEvent(Setter, &Desired);
		}
	};
	Apply(TEXT("SingleGrabTransformerObject"), TEXT("SetSingleGrabTransformerObject"), bAllowSingle, OriginalSingleGrabTransformer);
	Apply(TEXT("MultiGrabTransformerObject"), TEXT("SetMultiGrabTransformerObject"), bAllowMulti, OriginalMultiGrabTransformer);
	bGrabPermissionsOverridden = bOverride;
	if (!bOverride)
	{
		OriginalSingleGrabTransformer = nullptr;
		OriginalMultiGrabTransformer = nullptr;
	}
}

void AHUICRSyncScreen::HandleCalibrationStateChanged(bool bNewCalibrationState)
{
	const auto* SpaceSetup = UGameInstance::GetSubsystem<UHUICRSyncSpaceSetupSubsystem>(GetGameInstance());
	SetActorHiddenInGame(!bNewCalibrationState || (SpaceSetup && SpaceSetup->IsScreenFromOtherRoom(this)));

	if (bNewCalibrationState)
	{
		DestroyDissolveBoxActor();
	}
}
