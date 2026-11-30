#pragma once

#include "CoreMinimal.h"
#include "GameFramework/SaveGame.h"
#include "HUICRSyncTypes.h"
#include "HUICRSyncCalibrationSaveGame.generated.h"

UCLASS()
class HUICRSYNCRUNTIME_API UHUICRSyncCalibrationSaveGame : public USaveGame
{
	GENERATED_BODY()

public:
	UHUICRSyncCalibrationSaveGame();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HUICR Sync|Connection")
	FString PCIpAddress;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HUICR Sync|Connection")
	int32 TargetPCSyncPort = 4001;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HUICR Sync|Calibration")
	TMap<int32, FVector> ScreenOffsetMap;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HUICR Sync|Calibration")
	TMap<int32, FRotator> ScreenRotationMap;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HUICR Sync|Calibration")
	TMap<int32, FVector> ScreenScaleMap;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HUICR Sync|Calibration")
	TMap<int32, bool> ShouldScreenControlRemoteMap;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HUICR Sync|Calibration")
	TMap<FString, int32> ScreenIDByPersistentKey;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HUICR Sync|Calibration")
	TArray<int32> SavedScreenIDOrder;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HUICR Sync|Calibration")
	FVector HUIScale = FVector::OneVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HUICR Sync|Calibration")
	FVector RetargetPawnScale = FVector::OneVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HUICR Sync|Calibration")
	bool bMotionParallaxState = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HUICR Sync|Calibration")
	bool bHasSavedHMDPCTransforms = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HUICR Sync|Calibration")
	FTransform HMDToPCTransform = FTransform::Identity;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HUICR Sync|Calibration")
	FTransform PCToHMDTransform = FTransform::Identity;

	UPROPERTY()
	FGuid AppliedLayoutId;

	UPROPERTY()
	TMap<int32, FTransform> GuestScreenTransforms;

	UPROPERTY()
	FHUICRSyncGuestActorMapping GuestActorMapping;

	UPROPERTY()
	bool bUsesGuestScreenLayout = false;

	UPROPERTY()
	bool bUsedCalibratorScaleForHost = false;

	UPROPERTY()
	bool bScaledGuestScreenLayout = false;

	UPROPERTY()
	int32 PCLayoutVersion = 0;

	UPROPERTY()
	FGuid PCLayoutId;

	UPROPERTY()
	TArray<FHUICRSyncScreenPayload> PCLayoutScreens;

	UPROPERTY()
	FTransform PCMainReference = FTransform::Identity;

	UPROPERTY()
	FVector HostHMDCalibratorScale = FVector::ZeroVector;

	UPROPERTY()
	bool bHasFixedGameViewpoint = false;

	UPROPERTY()
	FTransform FixedGameViewpointRelative = FTransform::Identity;
};
