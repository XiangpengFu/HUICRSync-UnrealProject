#include "Assembly/AssemblyRound.h"

#include "Assembly/AssemblyPiece.h"
#include "Assembly/AssemblyPuzzleDefinition.h"
#include "Components/BoxComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "HUICRSyncPayloadLibrary.h"
#include "HUICRSyncSubsystem.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"

DEFINE_LOG_CATEGORY_STATIC(LogAssemblyRound, Log, All);

namespace
{
// Grid coordinates use centimetres in the box's rotated frame. Its scale sizes the
// available space only. The piece bounding box can have an off-centre mesh pivot.
bool MakeBoxStarts(const UBoxComponent& Box, const UAssemblyPuzzleDefinition& Puzzle,
	const FVector& BoardScale, TArray<FTransform>& Starts)
{
	const int32 Count = Puzzle.Pieces.Num();
	const FVector Size = 2. * Box.GetScaledBoxExtent().GetAbs();
	if (Size.GetMin() <= UE_SMALL_NUMBER) { return false; }
	const FTransform Frame(Box.GetComponentQuat(), Box.GetComponentLocation());
	TArray<FVector> MeshCenters;
	FVector Largest = FVector::ZeroVector;
	for (const FAssemblyPieceDefinition& Def : Puzzle.Pieces)
	{
		FTransform& Pose = Starts.Emplace_GetRef(Def.StartPose.GetRotation(), FVector::ZeroVector,
			Def.StartPose.GetScale3D() * BoardScale);
		const FBox Bounds = Def.Mesh->GetBoundingBox().TransformBy(Pose);
		MeshCenters.Add(Bounds.GetCenter());
		Largest = Largest.ComponentMax(Bounds.GetSize());
	}

	// Leave a small gap between grabbable meshes. Prefer rows across the player's
	// view (Y/Z); add layers in depth only when the front row and rows above it are full.
	auto Capacity = [Count](double Available, double PieceSize)
	{
		return FMath::FloorToInt(FMath::Min<double>(Count, Available / FMath::Max(PieceSize * 1.05, UE_SMALL_NUMBER)));
	};
	const int32 MaxColumns = Capacity(Size.Y, Largest.Y);
	const int32 MaxRows = Capacity(Size.Z, Largest.Z);
	if (!MaxColumns || !MaxRows) { return false; }
	const int32 PerLayer = FMath::Min<int64>(Count, int64(MaxColumns) * MaxRows);
	const int32 Layers = FMath::DivideAndRoundUp(Count, PerLayer);
	if (Layers > Capacity(Size.X, Largest.X)) { return false; }
	const int32 Columns = FMath::Clamp(FMath::CeilToInt(FMath::Sqrt(double(PerLayer))),
		FMath::DivideAndRoundUp(PerLayer, MaxRows), MaxColumns);
	const int32 Rows = FMath::DivideAndRoundUp(PerLayer, Columns);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const int32 Layer = Index / PerLayer;
		const int32 InLayer = Index % PerLayer;
		const int32 Row = InLayer / Columns;
		const int32 InRow = FMath::Min(Columns, FMath::Min(PerLayer, Count - Layer * PerLayer) - Row * Columns);
		// A single layer sits halfway from the centre toward the +X face (screen side).
		const double X = Layers == 1 ? (Size.X - Largest.X) * .25 : Size.X * (.5 - (Layer + .5) / Layers);
		const double Y = Size.Y * ((InLayer % Columns + .5 - InRow * .5) / Columns);
		const double Z = Size.Z * ((Row + .5) / Rows - .5);
		FTransform& Pose = Starts[Index];
		Pose.SetLocation(FVector(X, Y, Z) - MeshCenters[Index]);
		Pose = Pose * Frame;
	}
	return true;
}
}

AAssemblyPlayerChannel::AAssemblyPlayerChannel()
{
	bParticipateInSyncAtStart = false;
	SharedPayloadStruct = FAssemblyChannelPayload::StaticStruct();
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
}

void AAssemblyPlayerChannel::BeginPlay()
{
	Super::BeginPlay();
	FInstancedStruct Initial;
	if (ReadInitialPayloadInternal(Initial))
	{
		Participant = Initial.Get<FAssemblyChannelPayload>().Participant;
		SeatIndex = Initial.Get<FAssemblyChannelPayload>().SeatIndex;
	}
}

void AAssemblyPlayerChannel::Admit(int32 Id)
{
	FAssemblyChannelPayload Out;
	Out.AdmittedRound = Id;
	if (SetSyncFieldSourceInternal(GET_MEMBER_NAME_CHECKED(FAssemblyChannelPayload, AdmittedRound),
		EHUICRSyncFieldSource::UseSpecifiedValue, FInstancedStruct::Make(Out)))
	{
		AdmittedRound = Id;
	}
}

bool AAssemblyPlayerChannel::Send(const FAssemblyPlayerMessage& Message)
{
	if (!SyncSubsystem || Participant <= 0 || SyncSubsystem->LocalParticipantId != Participant)
	{
		return false;
	}
	FAssemblyChannelPayload Out;
	Out.Message = Message;
	return SetSyncFieldSourceInternal(GET_MEMBER_NAME_CHECKED(FAssemblyChannelPayload, Message),
		EHUICRSyncFieldSource::UseSpecifiedValue, FInstancedStruct::Make(Out));
}

void AAssemblyPlayerChannel::OnSyncFieldsReceived_Implementation()
{
	FInstancedStruct In;
	TArray<FName> Fields;
	if (!ReadReceivedPayloadInternal(In, Fields) || !SyncSubsystem)
	{
		return;
	}
	const auto& Data = In.Get<FAssemblyChannelPayload>();
	if (SyncSubsystem->Role == EHUICRSyncRole::HMD && Fields.Contains(GET_MEMBER_NAME_CHECKED(FAssemblyChannelPayload, AdmittedRound)))
	{
		AdmittedRound = Data.AdmittedRound;
	}
	if (SyncSubsystem->Role == EHUICRSyncRole::PC && Fields.Contains(GET_MEMBER_NAME_CHECKED(FAssemblyChannelPayload, Message)))
	{
		if (AAssemblyRound* Round = AAssemblyRound::FindForWorld(this))
		{
			Round->ReceivePlayerMessage(*this, Data.Message);
		}
	}
}

AAssemblyRound::AAssemblyRound()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.065f;
	SharedPayloadStruct = FAssemblyRoundPayload::StaticStruct();
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Board")));
	Seam = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Seam"));
	Seam->SetupAttachment(GetRootComponent());
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	Seam->SetStaticMesh(Sphere.Object);
	Seam->SetRelativeScale3D(FVector(0.016f));
	Seam->SetCastShadow(false);
	Seam->SetAffectDistanceFieldLighting(false);
	Seam->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Seam->SetVisibility(false);
}

AAssemblyRound* AAssemblyRound::FindForWorld(const UObject* Context)
{
	const UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(Context, EGetWorldErrorMode::ReturnNull) : nullptr;
	if (World)
	{
		for (TActorIterator<AAssemblyRound> It(World); It; ++It)
		{
			return *It;
		}
	}
	return nullptr;
}

void AAssemblyRound::BeginPlay()
{
	Super::BeginPlay();
	if (SyncSubsystem)
	{
		SyncSubsystem->OnGameplayPauseStateChanged.AddDynamic(this, &ThisClass::HandleSessionPause);
	}
	FInstancedStruct Initial;
	if (ReadInitialPayloadInternal(Initial))
	{
		State = Initial.Get<FAssemblyRoundPayload>().State;
	}
}

void AAssemblyRound::HandleSessionPause()
{
	if (SyncSubsystem && SyncSubsystem->Role == EHUICRSyncRole::PC && SyncSubsystem->bGameStopped &&
		State.Phase == EAssemblyRoundPhase::Settling)
	{
		// Recalibration can retire headset actors and their local release receipts. Let the
		// players verify the restored layout and submit again in this same round.
		AwaitingParticipants.Reset();
		ReceivedReceipts.Reset();
		State.Phase = EAssemblyRoundPhase::Playing;
		PublishState();
	}
}

void AAssemblyRound::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!SyncSubsystem)
	{
		return;
	}
	if (SyncSubsystem->Role == EHUICRSyncRole::HMD)
	{
		UpdateHeadsetPresentation();
		AdvanceHeadset();
		return;
	}
	if (SyncSubsystem->Role != EHUICRSyncRole::PC || !PuzzleDefinition)
	{
		return;
	}
	if ((!State.RoundId && !bStartFailed) || bReplayRequested)
	{
		bReplayRequested = false;
		StartRound();
	}
	UpdateChannels();
	if (State.Phase == EAssemblyRoundPhase::Settling && !SyncSubsystem->bGameStopped)
	{
		FinishWhenSettled();
	}
	if (State.RoundId > 0)
	{
		UpdateReference();
	}
}

void AAssemblyRound::StartRound()
{
	UAssemblyPuzzleDefinition* Next = PuzzleDefinition.Get();
	int32 NextIndex = PlaylistIndex;
	if (NextPuzzleDefinition)
	{
		Next = NextPuzzleDefinition.Get();
		if (Next == (OpeningPuzzleDefinition ? OpeningPuzzleDefinition.Get() : PuzzleDefinition.Get()))
		{
			NextIndex = INDEX_NONE;
		}
		else if (const int32 OverrideIndex = AdditionalPuzzles.IndexOfByKey(Next); OverrideIndex != INDEX_NONE)
		{
			NextIndex = OverrideIndex;
		}
	}
	else if (State.RoundId > 0 && !AdditionalPuzzles.IsEmpty())
	{
		NextIndex = AdditionalPuzzles.IsValidIndex(PlaylistIndex + 1) ? PlaylistIndex + 1 : INDEX_NONE;
		Next = NextIndex == INDEX_NONE ? OpeningPuzzleDefinition.Get() : AdditionalPuzzles[NextIndex].Get();
	}
	if (!Next || !Next->IsUsable())
	{
		UE_LOG(LogAssemblyRound, Error, TEXT("Invalid piece definitions in %s"), *GetNameSafe(Next));
		bStartFailed = true;
		return;
	}
	const int32 NextRound = State.RoundId + 1;
	TArray<FTransform> Starts;
	if (PieceSpawnArea)
	{
		const UBoxComponent* Box = PieceSpawnArea->FindComponentByClass<UBoxComponent>();
		if (!Box || !MakeBoxStarts(*Box, *Next, GetActorScale3D(), Starts))
		{
			bStartFailed = true;
			UE_LOG(LogAssemblyRound, Error, TEXT("Cannot fit puzzle in Piece Spawn Area %s. Check the Box Collision component and its size."), *GetNameSafe(PieceSpawnArea));
			return;
		}
	}
	// Build a complete replacement first; an unsuccessful replay leaves the scored build intact.
	TArray<TObjectPtr<AAssemblyPiece>> NewPieces;
	for (int32 Index = 0; Index < Next->Pieces.Num(); ++Index)
	{
		const FAssemblyPieceDefinition& Def = Next->Pieces[Index];
		const FTransform WorldStart = Starts.IsEmpty() ? Def.StartPose * GetActorTransform() : Starts[Index];
		const TArray<uint8> Initial = AAssemblyPiece::BuildInitialPayload(NextRound, Def, WorldStart);
		AAssemblyPiece* Piece = Initial.IsEmpty() ? nullptr : Cast<AAssemblyPiece>(
			SyncSubsystem->SpawnSyncActorAsAuthority(AAssemblyPiece::StaticClass(), WorldStart, Initial));
		if (!Piece)
		{
			for (AAssemblyPiece* Spawned : NewPieces)
			{
				Spawned->DestroySyncActor();
			}
			bStartFailed = true;
			UE_LOG(LogAssemblyRound, Error, TEXT("Failed to start round %d at piece %s."), NextRound, *Def.PieceKey.ToString());
			return;
		}
		NewPieces.Add(Piece);
	}
	for (AAssemblyPiece* Old : Pieces)
	{
		if (IsValid(Old))
		{
			Old->DestroySyncActor();
		}
	}
	Pieces = MoveTemp(NewPieces);
	if (!State.RoundId)
	{
		OpeningPuzzleDefinition = PuzzleDefinition;
	}
	PlaylistIndex = NextIndex;
	PuzzleDefinition = Next;
	NextPuzzleDefinition = nullptr;
	AwaitingParticipants.Reset();
	ReceivedReceipts.Reset();
	bStartFailed = false;
	State = FAssemblyRoundState();
	State.RoundId = NextRound;
	State.Phase = EAssemblyRoundPhase::Playing;
	State.PieceCount = Pieces.Num();
	BuildReference();
	PublishState();
}

bool AAssemblyRound::SetNextPuzzle(UAssemblyPuzzleDefinition* Definition)
{
	if (!SyncSubsystem || SyncSubsystem->Role != EHUICRSyncRole::PC || !Definition || !Definition->IsUsable())
	{
		return false;
	}
	NextPuzzleDefinition = Definition;
	bStartFailed = false;
	return true;
}

void AAssemblyRound::BuildReference()
{
	for (UStaticMeshComponent* Ghost : Ghosts)
	{
		Ghost->DestroyComponent();
	}
	Ghosts.Reset();
	for (const FAssemblyPieceDefinition& Def : PuzzleDefinition->Pieces)
	{
		UStaticMeshComponent* Ghost = NewObject<UStaticMeshComponent>(this);
		Ghost->SetupAttachment(GetRootComponent());
		Ghost->SetRelativeTransform(Def.TargetPose);
		// The shared reference materials are translucent, including on meshes authored for Nanite.
		Ghost->SetForceDisableNanite(true);
		Ghost->SetStaticMesh(Def.Mesh);
		Ghost->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Ghost->SetCastShadow(false);
		Ghost->SetAffectDistanceFieldLighting(false);
		Ghost->SetMaterial(0, PuzzleDefinition->GhostMaterial);
		Ghost->SetVisibility(PuzzleDefinition->GhostMaterial != nullptr);
		Ghost->RegisterComponent();
		Ghosts.Add(Ghost);
	}
	Seam->SetMaterial(0, PuzzleDefinition->SeamMaterial);
	Seam->SetVisibility(false);
}

void AAssemblyRound::UpdateReference()
{
	FVector SeamPoints[2];
	bool bSeamAligned[2] = { false, false };
	for (int32 Index = 0; Index < Pieces.Num(); ++Index)
	{
		const AAssemblyPiece* Piece = Pieces[Index];
		if (!IsValid(Piece))
		{
			continue;
		}
		const FAssemblyPieceDefinition& Def = PuzzleDefinition->Pieces[Index];
		UMaterialInterface* Reference = Piece->IsPieceHeld() && PuzzleDefinition->SelectedGhostMaterial ?
			PuzzleDefinition->SelectedGhostMaterial.Get() : PuzzleDefinition->GhostMaterial.Get();
		if (Ghosts[Index]->GetMaterial(0) != Reference)
		{
			Ghosts[Index]->SetMaterial(0, Reference);
		}
		const bool bFirst = Def.PieceKey == PuzzleDefinition->SeamPieceA;
		if (!bFirst && Def.PieceKey != PuzzleDefinition->SeamPieceB)
		{
			continue;
		}
		const FTransform Pose = Piece->GetPiecePCTransform();
		if (Def.ScoreFraction(Pose.GetRelativeTransform(GetActorTransform())) < 0.8f)
		{
			continue;
		}
		const FVector LocalPoint = bFirst ? PuzzleDefinition->SeamLocalA : PuzzleDefinition->SeamLocalB;
		const int32 EndIndex = bFirst ? 0 : 1;
		SeamPoints[EndIndex] = Pose.TransformPosition(LocalPoint);
		bSeamAligned[EndIndex] = true;
	}
	const bool bShow = bSeamAligned[0] && bSeamAligned[1] && PuzzleDefinition->SeamMaterial &&
		FVector::Distance(SeamPoints[0], SeamPoints[1]) <= PuzzleDefinition->SeamToleranceCm * GetActorScale3D().GetAbsMax();
	if (bShow)
	{
		Seam->SetWorldLocation((SeamPoints[0] + SeamPoints[1]) * 0.5);
	}
	Seam->SetVisibility(bShow);
}

void AAssemblyRound::PublishState()
{
	FAssemblyRoundPayload Data;
	Data.State = State;
	SetSyncFieldSourceInternal(GET_MEMBER_NAME_CHECKED(FAssemblyRoundPayload, State),
		EHUICRSyncFieldSource::UseSpecifiedValue, FInstancedStruct::Make(Data));
	UE_LOG(LogAssemblyRound, Display, TEXT("Round %d phase %s, pieces %d, score %d, submission %d"),
		State.RoundId, *UEnum::GetValueAsString(State.Phase), State.PieceCount, State.Score, State.Submission);
	if (State.Phase == EAssemblyRoundPhase::Playing && State.Submission == 0)
	{
		UE_LOG(LogAssemblyRound, Display, TEXT("Round %d puzzle %s"), State.RoundId, *GetNameSafe(PuzzleDefinition));
	}
	OnRoundChanged.Broadcast();
}

void AAssemblyRound::OnSyncFieldsReceived_Implementation()
{
	if (!SyncSubsystem || SyncSubsystem->Role != EHUICRSyncRole::HMD)
	{
		return;
	}
	FInstancedStruct In;
	TArray<FName> Fields;
	if (ReadReceivedPayloadInternal(In, Fields) && Fields.Contains(GET_MEMBER_NAME_CHECKED(FAssemblyRoundPayload, State)))
	{
		const auto& Incoming = In.Get<FAssemblyRoundPayload>().State;
		if (Incoming.RoundId != State.RoundId)
		{
			// Allow a normal split delivery to assemble a full board. A delayed piece can join later.
			PresentationDeadline = FPlatformTime::Seconds() + 0.5;
		}
		State = Incoming;
		UpdateHeadsetPresentation();
		NextChannelRetry = 0;
		if (State.Phase == EAssemblyRoundPhase::Scored)
		{
			for (TActorIterator<AAssemblyPiece> It(GetWorld()); It; ++It)
			{
				if (It->GetRoundId() == State.RoundId)
				{
					It->SetFrozen(true);
				}
			}
		}
		OnRoundChanged.Broadcast();
	}
}

void AAssemblyRound::UpdateHeadsetPresentation()
{
	if (!State.RoundId || State.RoundId == PresentedRoundId)
	{
		return;
	}
	if (FPlatformTime::Seconds() < PresentationDeadline)
	{
		int32 Arrived = 0;
		for (TActorIterator<AAssemblyPiece> It(GetWorld()); It; ++It)
		{
			if (It->GetRoundId() == State.RoundId) { ++Arrived; }
		}
		if (Arrived < State.PieceCount) { return; }
	}
	PresentedRoundId = State.RoundId;
	for (TActorIterator<AAssemblyPiece> It(GetWorld()); It; ++It)
	{
		It->SetRoundVisible(It->GetRoundId() == PresentedRoundId);
	}
}

int32 AAssemblyRound::GetSeatForParticipant(int32 ParticipantId) const
{
	if (ParticipantId <= 0 || !SyncSubsystem)
	{
		return INDEX_NONE;
	}
	if (SyncSubsystem->Role == EHUICRSyncRole::PC)
	{
		const auto* Seat = Channels.FindRef(ParticipantId).Get();
		return IsValid(Seat) ? Seat->SeatIndex : INDEX_NONE;
	}
	for (TActorIterator<AAssemblyPlayerChannel> It(GetWorld()); It; ++It)
	{
		if (It->Participant == ParticipantId)
		{
			return It->SeatIndex;
		}
	}
	return INDEX_NONE;
}

AAssemblyPlayerChannel* AAssemblyRound::GetLocalChannel() const
{
	if (!SyncSubsystem || SyncSubsystem->LocalParticipantId <= 0)
	{
		return nullptr;
	}
	if (LocalChannel.IsValid() && LocalChannel->Participant == SyncSubsystem->LocalParticipantId)
	{
		return LocalChannel.Get();
	}
	for (TActorIterator<AAssemblyPlayerChannel> It(GetWorld()); It; ++It)
	{
		if (It->Participant == SyncSubsystem->LocalParticipantId)
		{
			LocalChannel = *It;
			return *It;
		}
	}
	return nullptr;
}

void AAssemblyRound::UpdateChannels()
{
	for (auto It = Channels.CreateIterator(); It; ++It)
	{
		if (!SyncSubsystem->ConnectedParticipantIds.Contains(It.Key()) || !IsValid(It.Value()))
		{
			AwaitingParticipants.Remove(It.Key());
			ReceivedReceipts.Remove(It.Key());
			if (IsValid(It.Value()))
			{
				It.Value()->DestroySyncActor();
			}
			It.RemoveCurrent();
		}
	}
	for (int32 Participant : SyncSubsystem->ConnectedParticipantIds)
	{
		if (Channels.Contains(Participant))
		{
			continue;
		}
		// Each seat has an independent manipulation field on every piece. Spectators beyond
		// the two interactive seats can join later when an existing participant leaves.
		int32 Seat = 0;
		for (const auto& Existing : Channels)
		{
			if (Existing.Value->SeatIndex == 0)
			{
				Seat = 1;
			}
		}
		if (Channels.Num() >= 2)
		{
			break;
		}
		FAssemblyChannelPayload Initial;
		Initial.Participant = Participant;
		Initial.SeatIndex = Seat;
		TArray<uint8> Bytes;
		if (UHUICRSyncPayloadLibrary::WriteInitialValues(Bytes, FAssemblyChannelPayload::StaticStruct(), FInstancedStruct::Make(Initial)))
		{
			auto* Channel = Cast<AAssemblyPlayerChannel>(SyncSubsystem->SpawnSyncActorAsAuthority(
				AAssemblyPlayerChannel::StaticClass(), GetActorTransform(), Bytes));
			if (Channel)
			{
				Channels.Add(Participant, Channel);
			}
		}
	}
}

bool AAssemblyRound::IsRoundInteractive(int32 RoundId) const
{
	if (State.Phase != EAssemblyRoundPhase::Playing || RoundId != State.RoundId || !SyncSubsystem || SyncSubsystem->bGameStopped)
	{
		return false;
	}
	if (SyncSubsystem->Role == EHUICRSyncRole::PC)
	{
		return true;
	}
	const auto* Channel = GetLocalChannel();
	return PresentedRoundId == RoundId && Channel && Channel->AdmittedRound == RoundId && SyncSubsystem->bLocalSceneReady;
}

bool AAssemblyRound::RequestSubmit(int32 ExpectedRoundId)
{
	if (!IsRoundInteractive(ExpectedRoundId))
	{
		return false;
	}
	if (SyncSubsystem->Role == EHUICRSyncRole::PC)
	{
		return BeginSubmission();
	}
	FAssemblyPlayerMessage Msg;
	Msg.Action = EAssemblyAction::Submit;
	Msg.RoundId = ExpectedRoundId;
	return GetLocalChannel()->Send(Msg);
}

bool AAssemblyRound::RequestReplay(int32 ExpectedRoundId)
{
	if (ExpectedRoundId != State.RoundId || State.Phase != EAssemblyRoundPhase::Scored || !SyncSubsystem || SyncSubsystem->bGameStopped)
	{
		return false;
	}
	if (SyncSubsystem->Role == EHUICRSyncRole::PC)
	{
		bReplayRequested = true;
		return true;
	}
	auto* Channel = GetLocalChannel();
	FAssemblyPlayerMessage Msg;
	Msg.Action = EAssemblyAction::Replay;
	Msg.RoundId = ExpectedRoundId;
	return Channel && Channel->Send(Msg);
}

bool AAssemblyRound::BeginSubmission()
{
	if (State.Phase != EAssemblyRoundPhase::Playing)
	{
		return false;
	}
	AwaitingParticipants.Reset();
	ReceivedReceipts.Reset();
	for (const auto& Pair : Channels)
	{
		// An uncalibrated headset cannot have made an edit, so it must not block the result.
		if (Pair.Value->AdmittedRound == State.RoundId && SyncSubsystem->ConnectedParticipantIds.Contains(Pair.Key))
		{
			AwaitingParticipants.Add(Pair.Key);
		}
	}
	++State.Submission;
	State.Phase = EAssemblyRoundPhase::Settling;
	PublishState();
	return true;
}

void AAssemblyRound::ReceivePlayerMessage(AAssemblyPlayerChannel& Channel, const FAssemblyPlayerMessage& Message)
{
	if (!SyncSubsystem || SyncSubsystem->bGameStopped || Message.RoundId != State.RoundId ||
		!State.RoundId || Channels.FindRef(Channel.Participant) != &Channel ||
		!SyncSubsystem->ConnectedParticipantIds.Contains(Channel.Participant))
	{
		return;
	}
	switch (Message.Action)
	{
	case EAssemblyAction::Join:
		if (State.Phase == EAssemblyRoundPhase::Playing && Channel.AdmittedRound != State.RoundId)
		{
			Channel.Admit(State.RoundId);
		}
		break;
	case EAssemblyAction::Submit:
		if (Channel.AdmittedRound == State.RoundId)
		{
			BeginSubmission();
		}
		break;
	case EAssemblyAction::Replay:
		RequestReplay(Message.RoundId);
		break;
	case EAssemblyAction::Settled:
		if (State.Phase == EAssemblyRoundPhase::Settling && AwaitingParticipants.Contains(Channel.Participant) &&
			Message.Submission == State.Submission && Message.Releases.Num() <= Pieces.Num())
		{
			ReceivedReceipts.Add(Channel.Participant, Message.Releases);
		}
		break;
	default:
		break;
	}
}

void AAssemblyRound::AdvanceHeadset()
{
	if (!SyncSubsystem->bLocalSceneReady || SyncSubsystem->bGameStopped || !State.RoundId ||
		FPlatformTime::Seconds() < NextChannelRetry)
	{
		return;
	}
	AAssemblyPlayerChannel* Channel = GetLocalChannel();
	if (!Channel)
	{
		return;
	}
	FAssemblyPlayerMessage Message;
	Message.RoundId = State.RoundId;
	if (State.Phase == EAssemblyRoundPhase::Playing && Channel->AdmittedRound != State.RoundId)
	{
		Message.Action = EAssemblyAction::Join;
	}
	else if (State.Phase == EAssemblyRoundPhase::Settling && Channel->AdmittedRound == State.RoundId)
	{
		Message.Action = EAssemblyAction::Settled;
		Message.Submission = State.Submission;
		int32 Count = 0;
		for (TActorIterator<AAssemblyPiece> It(GetWorld()); It; ++It)
		{
			if (It->GetRoundId() != State.RoundId)
			{
				continue;
			}
			if (It->IsLocallyHeld())
			{
				return;
			}
			++Count;
			if (It->GetLocalReleaseRevision() > 0)
			{
				FAssemblyReleaseReceipt& Receipt = Message.Releases.AddDefaulted_GetRef();
				Receipt.ActorId = It->ActorID;
				Receipt.Revision = It->GetLocalReleaseRevision();
			}
		}
		if (Count != State.PieceCount)
		{
			return; // Spawn and field snapshots can arrive in separate ticks.
		}
	}
	else
	{
		return;
	}
	if (Channel->Send(Message))
	{
		NextChannelRetry = FPlatformTime::Seconds() + 0.65;
	}
}

void AAssemblyRound::FinishWhenSettled()
{
	for (int32 Participant : AwaitingParticipants)
	{
		const auto* Receipts = ReceivedReceipts.Find(Participant);
		if (!Receipts)
		{
			return;
		}
		for (const FAssemblyReleaseReceipt& Receipt : *Receipts)
		{
			const auto* Found = Pieces.FindByPredicate([&Receipt](const AAssemblyPiece* Piece)
			{
				return IsValid(Piece) && Piece->ActorID == Receipt.ActorId;
			});
			if (!Found || Receipt.Revision <= 0 || !(*Found)->HasPCSettledRelease(Participant, Receipt.Revision))
			{
				return;
			}
		}
	}
	float Total = 0.f;
	for (int32 Index = 0; Index < Pieces.Num(); ++Index)
	{
		if (!IsValid(Pieces[Index]) || Pieces[Index]->IsPieceHeld())
		{
			return;
		}
		Total += PuzzleDefinition->Pieces[Index].ScoreFraction(Pieces[Index]->GetPiecePCTransform().GetRelativeTransform(GetActorTransform()));
	}
	for (AAssemblyPiece* Piece : Pieces)
	{
		Piece->SetFrozen(true);
	}
	State.Score = FMath::RoundToInt(100.f * Total / Pieces.Num());
	State.Phase = EAssemblyRoundPhase::Scored;
	PublishState();
}
