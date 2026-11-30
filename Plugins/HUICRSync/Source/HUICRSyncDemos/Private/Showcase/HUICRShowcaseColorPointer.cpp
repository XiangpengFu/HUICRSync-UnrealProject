#include "Showcase/HUICRShowcaseColorPointer.h"

#if WITH_ASSEMBLY_ISDK
#include "Camera/PlayerCameraManager.h"
#include "Components/ChildActorComponent.h"
#include "Components/MeshComponent.h"
#include "Components/WidgetComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EnhancedPlayerInput.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HUICRSyncSubsystem.h"
#include "Materials/MaterialInterface.h"
#include "DataSources/IsdkIHandPointerPose.h"
#include "Interaction/IsdkRayInteractor.h"
#include "Rig/IsdkControllerRigComponent.h"
#include "Rig/IsdkInputActionsRigComponent.h"
#include "Rig/IsdkRayInteractionRigComponent.h"

namespace HUICRShowcaseColor
{
AActor* FindTarget(const FTransform& Pose, const AActor& PointerOwner)
{
	const FVector Origin = Pose.GetLocation();
	const FVector End = Origin + 10000.0 * Pose.GetRotation().GetForwardVector();
	UWorld* World = PointerOwner.GetWorld();
	FCollisionQueryParams Query(SCENE_QUERY_STAT(ShowcaseColorTarget), true, &PointerOwner);
	TArray<FHitResult> Hits;
	// A collapsed controller menu can leave its collision plane active in front of the ray.
	// Skip that plane, while keeping visible menus and walls in the normal occlusion order.
	bool bSkipHiddenBlocker = false;
	do
	{
		bSkipHiddenBlocker = false;
		World->LineTraceMultiByChannel(Hits, Origin, End, ECC_Visibility, Query);
		for (const FHitResult& Hit : Hits)
		{
			AActor* Actor = Hit.GetActor();
			auto* Component = Hit.GetComponent();
			const auto* Widget = Cast<UWidgetComponent>(Component);
			// The prefab panel contains both UMG widgets and ordinary button meshes.
			const auto* Panel = Actor && Actor->GetParentActor() == &PointerOwner ? Actor->GetParentComponent() : nullptr;
			const bool bHiddenPanelPart = Panel && (Actor->IsHidden() || !Panel->IsVisible() || (Component && !Component->IsVisible()));
			if (bHiddenPanelPart || (Widget && !Widget->IsWidgetVisible()))
			{
				if (Hit.bBlockingHit)
				{
					Query.AddIgnoredComponent(Component);
					bSkipHiddenBlocker = true;
				}
				continue;
			}
			if (IsValid(Actor) && !Actor->IsHidden() && Component && Component->ComponentHasTag(TEXT("HUICR.ShowcaseColorTarget"))
				&& Component->IsVisible() && !Component->bHiddenInGame && Actor->Implements<UHUICRShowcaseColorTarget>())
			{
				return Actor;
			}
		}
	} while (bSkipHiddenBlocker);
	return nullptr;
}

FVector NextShowcaseColor(AActor& Target)
{
	static const FVector Palette[] = {
		FVector(0.95, 0.18, 0.09), FVector(0.02, 0.70, 0.65),
		FVector(1.0, 0.66, 0.04), FVector(0.53, 0.15, 0.94)
	};
	// Read the last displayed color so a different player can continue the same cycle.
	for (UActorComponent* Component : Target.GetComponentsByTag(UMeshComponent::StaticClass(), TEXT("HUICR.ShowcaseColor")))
	{
		const UMaterialInterface* Material = CastChecked<UMeshComponent>(Component)->GetMaterial(0);
		FLinearColor Current;
		if (Material && Material->GetVectorParameterValue(FMaterialParameterInfo(TEXT("Color")), Current))
		{
			for (int32 Index = 0; Index < UE_ARRAY_COUNT(Palette); ++Index)
			{
				if (Palette[Index].Equals(FVector(Current.R, Current.G, Current.B), 0.015))
				{
					return Palette[(Index + 1) % UE_ARRAY_COUNT(Palette)];
				}
			}
			break;
		}
	}
	return Palette[0];
}
}
#endif

UHUICRShowcaseColorPointer::UHUICRShowcaseColorPointer()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	SetVisibility(false);
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetHorizontalAlignment(EHTA_Center);
	SetVerticalAlignment(EVRTA_TextCenter);
	SetWorldSize(1.6f);
	SetAbsolute(false, false, true);
	CastShadow = false;
}

void UHUICRShowcaseColorPointer::BeginPlay()
{
	Super::BeginPlay();
	SetVisibility(false);
#if WITH_ASSEMBLY_ISDK
	const auto* Session = UGameInstance::GetSubsystem<UHUICRSyncSubsystem>(GetWorld()->GetGameInstance());
	if (Session && Session->GetCurrentDemoScene() == EHUICRDemoScene::Showcase)
	{
		TInlineComponentArray<UIsdkControllerRigComponent*> Rigs(GetOwner());
		for (UIsdkControllerRigComponent* Rig : Rigs)
		{
			(Rig->GetHandedness() == EIsdkHandedness::Left ? LeftControllerRig : RightControllerRig) = Rig;
		}
		if (!Rigs.IsEmpty()) { return; }
	}
#endif
	SetComponentTickEnabled(false);
}

void UHUICRShowcaseColorPointer::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction)
{
	Super::TickComponent(DeltaTime, TickType, TickFunction);
#if WITH_ASSEMBLY_ISDK
	const APawn* Pawn = Cast<APawn>(GetOwner());
	const APlayerController* PC = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	const auto* Input = PC ? Cast<UEnhancedPlayerInput>(PC->PlayerInput) : nullptr;
	const auto* Session = UGameInstance::GetSubsystem<UHUICRSyncSubsystem>(GetWorld()->GetGameInstance());
	if (!Input || !PC->IsLocalController() || !Session)
	{
		SetVisibility(false);
		return;
	}

	const bool bLeft = Session->GetPreferredHand() == EHUICRHand::Left;
	const auto* Rig = bLeft ? LeftControllerRig.Get() : RightControllerRig.Get();
	const auto* Actions = Rig ? Rig->GetInputActions() : nullptr;
	if (!Actions)
	{
		SetVisibility(false);
		return;
	}
	const bool bLeftDown = Actions->XButtonDownAction && Input->GetActionValue(Actions->XButtonDownAction).Get<bool>();
	const bool bRightDown = Actions->AButtonDownAction && Input->GetActionValue(Actions->AButtonDownAction).Get<bool>();
	const bool bPressed = bLeft ? bLeftDown && !bWasLeftDown : bRightDown && !bWasRightDown;
	bWasLeftDown = bLeftDown;
	bWasRightDown = bRightDown;
	const auto* Ray = Rig->GetRayInteraction();
	const auto* Interactor = Ray ? Ray->RayInteractor.Get() : nullptr;
	if (!Session->bConnectionState || Session->bGameStopped || !Interactor || !Ray->IsActive()
		|| Interactor->GetCurrentState() == EIsdkInteractorState::Disabled)
	{
		SetVisibility(false);
		return;
	}

	// Use the very same world-space pose that ISDK uses for its visible controller ray.
	FTransform Pose = Interactor->GetComponentTransform();
	bool bValidPose = true;
	if (UObject* PoseProvider = Interactor->GetHandPointerPose().GetObject())
	{
		IIsdkIHandPointerPose::Execute_GetPointerPose(PoseProvider, Pose, bValidPose);
	}
	if (!bValidPose) { SetVisibility(false); return; }
	AActor* Target = HUICRShowcaseColor::FindTarget(Pose, *Pawn);
	SetVisibility(Target != nullptr);
	if (!Target)
	{
		return;
	}
	const FText Hint = bLeft ? NSLOCTEXT("HUICRShowcase", "LeftColor", "X: Change color")
		: NSLOCTEXT("HUICRShowcase", "RightColor", "A: Change color");
	if (!Text.EqualTo(Hint))
	{
		SetText(Hint);
	}
	const FVector Location = Pose.GetLocation() + 6.0 * Pose.GetRotation().GetForwardVector() + 5.0 * FVector::UpVector;
	SetWorldLocation(Location);
	if (PC->PlayerCameraManager)
	{
		SetWorldRotation((PC->PlayerCameraManager->GetCameraLocation() - Location).Rotation());
	}
	if (bPressed)
	{
		IHUICRShowcaseColorTarget::Execute_OnShowcaseColorRequested(Target, HUICRShowcaseColor::NextShowcaseColor(*Target));
	}
#endif
}
