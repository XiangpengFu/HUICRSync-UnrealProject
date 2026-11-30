#include "Assembly/AssemblyPiece.h"

#include "Assembly/AssemblyPuzzleDefinition.h"
#include "Assembly/AssemblyRound.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "HUICRSyncPayloadLibrary.h"
#include "HUICRSyncSubsystem.h"
#include "Materials/MaterialInterface.h"

#if WITH_ASSEMBLY_ISDK
#include "Interaction/Grabbable/IsdkGrabTransformerComponent.h"
#include "Interaction/IsdkGrabbableComponent.h"
#include "Interaction/Motion/IsdkGrabMotion.h"
#include "UObject/UnrealType.h"
#endif

namespace AssemblyPiece
{
const FName PlacementField = GET_MEMBER_NAME_CHECKED(FAssemblyPiecePayload, Placement);
const FName GripFields[] = { GET_MEMBER_NAME_CHECKED(FAssemblyPiecePayload, GripA), GET_MEMBER_NAME_CHECKED(FAssemblyPiecePayload, GripB) };

FAssemblyGripSample& Grip(FAssemblyPiecePayload& Payload, int32 Seat)
{
	check(Seat == 0 || Seat == 1);
	return Seat == 0 ? Payload.GripA : Payload.GripB;
}

// A headset mirror is recreated on recalibration. Its next gesture must still be newer
// than receipts the PC kept for the same participant and piece.
int32 NextGripRevision()
{
	static int32 Sequence = 0;
	return ++Sequence;
}
}

AAssemblyPiece::AAssemblyPiece()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;
	SharedPayloadStruct = FAssemblyPiecePayload::StaticStruct();
	bParticipateInSyncAtStart = false;
	PieceMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PieceMesh"));
	SetRootComponent(PieceMesh);
	PieceMesh->SetMobility(EComponentMobility::Movable);
	PieceMesh->SetCollisionProfileName(TEXT("OverlapAllDynamic"));
	PieceMesh->SetGenerateOverlapEvents(true);
	// Only the PC screen's crossing volume should contribute to the clipping distance.
	PieceMesh->SetAffectDistanceFieldLighting(false);
	PieceMesh->SetEnableGravity(false);
}

TArray<uint8> AAssemblyPiece::BuildInitialPayload(int32 RoundId, const FAssemblyPieceDefinition& Definition, const FTransform& WorldStart)
{
	FAssemblyPiecePayload Initial;
	Initial.RoundId = RoundId;
	Initial.PieceKey = Definition.PieceKey;
	Initial.MeshAsset = GetPathNameSafe(Definition.Mesh);
	Initial.Placement.Pose = WorldStart;
	TArray<uint8> Bytes;
	UHUICRSyncPayloadLibrary::WriteInitialValues(Bytes, FAssemblyPiecePayload::StaticStruct(), FInstancedStruct::Make(Initial));
	return Bytes;
}

void AAssemblyPiece::BeginPlay()
{
	Super::BeginPlay();
	FInstancedStruct Initial;
	if (!SyncSubsystem || !ReadInitialPayloadInternal(Initial))
	{
		return;
	}
	Data = Initial.Get<FAssemblyPiecePayload>();
	PieceMesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, *Data.MeshAsset));
	const bool bHeadset = SyncSubsystem->Role == EHUICRSyncRole::HMD;
	const TCHAR* Material = bHeadset
		? TEXT("/HUICRSync/Demos/Assembly/Materials/M_BridgePiece_HMD.M_BridgePiece_HMD")
		: TEXT("/HUICRSync/Demos/Assembly/Materials/M_BridgePiece_PC.M_BridgePiece_PC");
	if (UMaterialInterface* Surface = LoadObject<UMaterialInterface>(nullptr, Material))
	{
		PieceMesh->SetMaterial(0, Surface);
	}
	if (bHeadset)
	{
		ApplyMirrorPlacement();
		InstallHandInteraction();
	}
	else
	{
		PieceMesh->SetWorldTransform(Data.Placement.Pose);
		SetSyncFieldSourceInternal(AssemblyPiece::PlacementField, EHUICRSyncFieldSource::FollowMyPayload, FInstancedStruct());
	}
	SyncSubsystem->OnGameplayPauseStateChanged.AddDynamic(this, &AAssemblyPiece::HandlePauseChanged);
	const AAssemblyRound* Round = AAssemblyRound::FindForWorld(this);
	if (bHeadset) { PieceMesh->SetVisibility(Round && Round->GetPresentedRoundId() == Data.RoundId); }
	bFrozen = Round && Round->GetRoundId() == Data.RoundId && Round->GetPhase() == EAssemblyRoundPhase::Scored;
	HandlePauseChanged();
}

FTransform AAssemblyPiece::GetPiecePCTransform() const
{
	const FTransform Actual = PieceMesh->GetComponentTransform();
	return SyncSubsystem && SyncSubsystem->Role == EHUICRSyncRole::HMD ? ConvertHMDTransformToPC(Actual) : Actual;
}

bool AAssemblyPiece::IsPieceHeld() const
{
	return Data.Placement.Holder > 0 && SyncSubsystem && SyncSubsystem->ConnectedParticipantIds.Contains(Data.Placement.Holder);
}

bool AAssemblyPiece::HasPCSettledRelease(int32 ParticipantId, int32 Revision) const
{
	return SettledRevisions.FindRef(ParticipantId) >= Revision;
}

void AAssemblyPiece::RecordReceipt(int32 Seat, int32 Participant, int32 Revision)
{
	int32& Last = SettledRevisions.FindOrAdd(Participant);
	Last = FMath::Max(Last, Revision);
	if (Seat == 0) { Data.Placement.ReceiptA = Last; }
	if (Seat == 1) { Data.Placement.ReceiptB = Last; }
}

void AAssemblyPiece::SetFrozen(bool bFreeze)
{
	if (bFrozen != bFreeze)
	{
		bFrozen = bFreeze;
		HandlePauseChanged();
	}
}

void AAssemblyPiece::SetRoundVisible(bool bVisible)
{
	if (PieceMesh->IsVisible() != bVisible)
	{
		PieceMesh->SetVisibility(bVisible);
		HandlePauseChanged();
	}
}

void AAssemblyPiece::HandlePauseChanged()
{
	if (!SyncSubsystem) { return; }
	const bool bDisabled = bFrozen || SyncSubsystem->bGameStopped || !PieceMesh->IsVisible();
	PieceMesh->SetCollisionEnabled(bDisabled ? ECollisionEnabled::NoCollision : ECollisionEnabled::QueryOnly);
	if (!bDisabled) { return; }
	if (SyncSubsystem->Role == EHUICRSyncRole::PC && Data.Placement.Holder)
	{
		const AAssemblyRound* Round = AAssemblyRound::FindForWorld(this);
		RecordReceipt(Round ? Round->GetSeatForParticipant(Data.Placement.Holder) : INDEX_NONE, Data.Placement.Holder, HolderRevision);
		Data.Placement.Holder = 0;
		HolderRevision = 0;
	}
	if (SyncSubsystem->Role == EHUICRSyncRole::HMD)
	{
		bLocalGrip = bAwaitingPlacement = bReleaseNeedsSend = false;
		CancelHandInteraction();
		ApplyMirrorPlacement();
	}
}

void AAssemblyPiece::OnPrepareSyncFields_Implementation(const TArray<FName>& FieldsToPrepare)
{
	PrepareOutgoingPayloadInternal(FInstancedStruct::Make(Data));
}

void AAssemblyPiece::OnSyncFieldsReceived_Implementation()
{
	FInstancedStruct Received;
	TArray<FName> Names, Keys;
	if (!SyncSubsystem || !ReadReceivedPayloadWithKeys(Received, Names, Keys)) { return; }
	const FAssemblyPiecePayload& Incoming = Received.Get<FAssemblyPiecePayload>();
	if (SyncSubsystem->Role == EHUICRSyncRole::PC)
	{
		if (Keys.Contains(AssemblyPiece::GripFields[0])) { ApplyInput(0, Incoming.GripA); }
		if (Keys.Contains(AssemblyPiece::GripFields[1])) { ApplyInput(1, Incoming.GripB); }
	}
	else if (Keys.Contains(AssemblyPiece::PlacementField))
	{
		Data.Placement = Incoming.Placement;
		if (bLocalGrip && Data.Placement.Holder && Data.Placement.Holder != SyncSubsystem->LocalParticipantId)
		{
			FinishGrip();
			CancelHandInteraction();
		}
		const int32 Receipt = LocalSeat == 0 ? Data.Placement.ReceiptA : Data.Placement.ReceiptB;
		if (Receipt == LocalReleaseRevision || (Data.Placement.Holder && Data.Placement.Holder != SyncSubsystem->LocalParticipantId))
		{
			bAwaitingPlacement = false;
		}
		if (!bLocalGrip && !bAwaitingPlacement) { ApplyMirrorPlacement(); }
	}
}

void AAssemblyPiece::ApplyInput(int32 Seat, const FAssemblyGripSample& Input)
{
	AAssemblyRound* Round = AAssemblyRound::FindForWorld(this);
	if (!Round || Round->GetRoundId() != Data.RoundId || bFrozen || SyncSubsystem->bGameStopped ||
		Input.Participant <= 0 || Input.Revision <= 0 || Input.Pose.ContainsNaN() ||
		Round->GetSeatForParticipant(Input.Participant) != Seat || !SyncSubsystem->ConnectedParticipantIds.Contains(Input.Participant) ||
		HasPCSettledRelease(Input.Participant, Input.Revision))
	{
		return;
	}
	const int32 Holder = Data.Placement.Holder;
	if ((Holder != 0 && Holder != Input.Participant) || RejectedGrips.FindRef(Input.Participant) >= Input.Revision)
	{
		// Another hand owns this piece. Acknowledge the losing release so submission can still finish.
		RejectedGrips.Add(Input.Participant, FMath::Max(RejectedGrips.FindRef(Input.Participant), Input.Revision));
		if (!Input.bHeld) { RecordReceipt(Seat, Input.Participant, Input.Revision); }
		return;
	}
	if (Holder && Input.Revision < HolderRevision) { return; }
	if (Input.bHeld && !Holder && !Round->IsRoundInteractive(Data.RoundId)) { return; }
	// An authorized final sample can arrive before its intermediate frames, including during submission.
	if (Round->GetPhase() != EAssemblyRoundPhase::Playing && Round->GetPhase() != EAssemblyRoundPhase::Settling) { return; }
	Data.Placement.Pose = Input.Pose;
	PieceMesh->SetWorldTransform(Input.Pose);
	Data.Placement.Holder = Input.bHeld ? Input.Participant : 0;
	HolderRevision = Input.bHeld ? Input.Revision : 0;
	if (!Input.bHeld) { RecordReceipt(Seat, Input.Participant, Input.Revision); }
}

void AAssemblyPiece::ApplyMirrorPlacement()
{
	PieceMesh->SetWorldTransform(ConvertPCTransformToHMD(Data.Placement.Pose));
	if (HandTarget) { HandTarget->SetWorldTransform(PieceMesh->GetComponentTransform()); }
}

bool AAssemblyPiece::BeginGrip()
{
	const AAssemblyRound* Round = AAssemblyRound::FindForWorld(this);
	if (!Round || !Round->IsRoundInteractive(Data.RoundId) || bFrozen ||
		(Data.Placement.Holder && Data.Placement.Holder != SyncSubsystem->LocalParticipantId))
	{
		return false;
	}
	LocalSeat = Round->GetSeatForParticipant(SyncSubsystem->LocalParticipantId);
	if (LocalSeat != 0 && LocalSeat != 1) { return false; }
	FAssemblyGripSample& Input = AssemblyPiece::Grip(Data, LocalSeat);
	Input.Participant = SyncSubsystem->LocalParticipantId;
	Input.Revision = AssemblyPiece::NextGripRevision();
	Input.bHeld = true;
	Input.Pose = GetPiecePCTransform();
	bLocalGrip = SetSyncFieldSourceInternal(AssemblyPiece::GripFields[LocalSeat], EHUICRSyncFieldSource::FollowMyPayload, FInstancedStruct());
	if (bLocalGrip)
	{
		bReleaseNeedsSend = bAwaitingPlacement = false;
	}
	return bLocalGrip;
}

void AAssemblyPiece::FinishGrip()
{
	if (!bLocalGrip) { return; }
	bLocalGrip = false;
	FAssemblyGripSample& Input = AssemblyPiece::Grip(Data, LocalSeat);
	Input.bHeld = false;
	Input.Pose = GetPiecePCTransform();
	LocalReleaseRevision = Input.Revision;
	bReleaseNeedsSend = bAwaitingPlacement = true;
	SendRelease();
}

void AAssemblyPiece::SendRelease()
{
	if (SetSyncFieldSourceInternal(AssemblyPiece::GripFields[LocalSeat], EHUICRSyncFieldSource::UseSpecifiedValue, FInstancedStruct::Make(Data)))
	{
		bReleaseNeedsSend = false;
	}
}

void AAssemblyPiece::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!SyncSubsystem || bFrozen || SyncSubsystem->bGameStopped || !PieceMesh->IsVisible()) { return; }
	if (SyncSubsystem->Role == EHUICRSyncRole::PC)
	{
		if (Data.Placement.Holder && !IsPieceHeld())
		{
			RecordReceipt(INDEX_NONE, Data.Placement.Holder, HolderRevision);
			Data.Placement.Holder = 0;
			HolderRevision = 0;
		}
	}
	else if (SyncSubsystem->Role == EHUICRSyncRole::HMD)
	{
		if (bReleaseNeedsSend) { SendRelease(); }
		UpdateHandInteraction();
	}
}

void AAssemblyPiece::InstallHandInteraction()
{
#if WITH_ASSEMBLY_ISDK
	// ISDK writes the proposed pose. Only a locally accepted grab moves the synced mesh.
	HandTarget = NewObject<USceneComponent>(this, TEXT("HandTarget"));
	// ISDK computes relative poses from the attach parent even for components with
	// UE's absolute flags. Leave this target unparented so its local pose is world space.
	AddInstanceComponent(HandTarget);
	HandTarget->RegisterComponent();
	HandTarget->SetWorldTransform(PieceMesh->GetComponentTransform());

	auto* Transformer = NewObject<UIsdkGrabTransformerComponent>(this, TEXT("GrabTransformer"));
	GrabTransformer = Transformer;
	UClass* TransformerClass = Transformer->GetClass();
	// These editable SDK options are protected and have no public setters.
	FindFieldChecked<FObjectProperty>(TransformerClass, TEXT("DistanceGrabMotion"))->SetObjectPropertyValue_InContainer(
		Transformer, NewObject<UIsdkManipulateInPlaceGrabMotion>(Transformer));
	FindFieldChecked<FBoolProperty>(TransformerClass, TEXT("bIsThrowable"))->SetPropertyValue_InContainer(Transformer, false);
	const FEnumProperty* MultiGrab = FindFieldChecked<FEnumProperty>(TransformerClass, TEXT("MultiGrabBehavior"));
	MultiGrab->GetUnderlyingProperty()->SetIntPropertyValue(MultiGrab->ContainerPtrToValuePtr<void>(Transformer),
		static_cast<uint64>(EIsdkMultiGrabBehavior::SingleGrabFirstRetained));
	Transformer->SetTransformTarget(HandTarget);
	AddInstanceComponent(Transformer);
	Transformer->RegisterComponent();

	auto* Handle = NewObject<UIsdkGrabbableComponent>(this, TEXT("HandGrabbable"));
	const auto Detectors = EIsdkGrabDetectorType::HandGrab | EIsdkGrabDetectorType::DistanceGrab | EIsdkGrabDetectorType::RayGrab;
	FindFieldChecked<FUInt32Property>(Handle->GetClass(), TEXT("AllowedGrabDetectorTypes"))->SetPropertyValue_InContainer(Handle, static_cast<uint32>(Detectors));
	Handle->SetupAttachment(PieceMesh);
	AddInstanceComponent(Handle);
	Handle->RegisterComponent();
#endif
}

void AAssemblyPiece::CancelHandInteraction()
{
#if WITH_ASSEMBLY_ISDK
	if (auto* Transformer = Cast<UIsdkGrabTransformerComponent>(GrabTransformer))
	{
		if (Transformer->GetNumGrabbers()) { Transformer->ForceCancel(); }
	}
#endif
}

void AAssemblyPiece::UpdateHandInteraction()
{
#if WITH_ASSEMBLY_ISDK
	const auto* Transformer = Cast<UIsdkGrabTransformerComponent>(GrabTransformer);
	if (!Transformer || !HandTarget) { return; }
	if (!Transformer->GetNumGrabbers())
	{
		if (bLocalGrip) { PieceMesh->SetWorldTransform(HandTarget->GetComponentTransform()); }
		FinishGrip();
		HandTarget->SetWorldTransform(PieceMesh->GetComponentTransform());
		return;
	}
	if (!bLocalGrip && !BeginGrip())
	{
		CancelHandInteraction();
		return;
	}

	PieceMesh->SetWorldTransform(HandTarget->GetComponentTransform());
	AssemblyPiece::Grip(Data, LocalSeat).Pose = GetPiecePCTransform();
#endif
}
