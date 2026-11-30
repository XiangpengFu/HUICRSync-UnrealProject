#pragma once

#include "CoreMinimal.h"
#include "HUICRSyncActor.h"
#include "AssemblyPiece.generated.h"

struct FAssemblyPieceDefinition;
class UStaticMeshComponent;

/** Each participant has a separate input. The release carries the full final pose. */
USTRUCT(BlueprintType)
struct FAssemblyGripSample
{
	GENERATED_BODY()
	UPROPERTY() int32 Participant = 0;
	UPROPERTY() int32 Revision = 0;
	UPROPERTY() bool bHeld = false;
	UPROPERTY() FTransform Pose = FTransform::Identity;
};

USTRUCT(BlueprintType)
struct FAssemblyPiecePlacement
{
	GENERATED_BODY()
	UPROPERTY() FTransform Pose = FTransform::Identity;
	UPROPERTY() int32 Holder = 0;
	UPROPERTY() int32 ReceiptA = 0;
	UPROPERTY() int32 ReceiptB = 0;
};

USTRUCT(BlueprintType)
struct FAssemblyPiecePayload
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly) int32 RoundId = 0;
	UPROPERTY(BlueprintReadOnly) FName PieceKey;
	/** An asset path survives serialization between the PC and Android packages. */
	UPROPERTY(BlueprintReadOnly) FString MeshAsset;
	UPROPERTY(BlueprintReadOnly) FAssemblyPiecePlacement Placement;
	UPROPERTY(BlueprintReadOnly) FAssemblyGripSample GripA;
	UPROPERTY(BlueprintReadOnly) FAssemblyGripSample GripB;
};

UCLASS(NotPlaceable)
class HUICRSYNCDEMOS_API AAssemblyPiece : public AHUICRSyncActor
{
	GENERATED_BODY()

public:
	AAssemblyPiece();
	static TArray<uint8> BuildInitialPayload(int32 RoundId, const FAssemblyPieceDefinition& Definition, const FTransform& WorldStart);
	int32 GetRoundId() const { return Data.RoundId; }
	FName GetPieceKey() const { return Data.PieceKey; }
	FTransform GetPiecePCTransform() const;
	bool IsPieceHeld() const;
	bool IsLocallyHeld() const { return bLocalGrip; }
	int32 GetLocalReleaseRevision() const { return LocalReleaseRevision; }
	bool HasPCSettledRelease(int32 ParticipantId, int32 Revision) const;
	bool IsFrozen() const { return bFrozen; }
	void SetFrozen(bool bFreeze);
	void SetRoundVisible(bool bVisible);

protected:
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void OnPrepareSyncFields_Implementation(const TArray<FName>& FieldsToPrepare) override;
	virtual void OnSyncFieldsReceived_Implementation() override;

private:
	UPROPERTY(VisibleAnywhere, Category="Puzzle") TObjectPtr<UStaticMeshComponent> PieceMesh;
	UPROPERTY(Transient) TObjectPtr<USceneComponent> HandTarget;
	UPROPERTY(Transient) TObjectPtr<UActorComponent> GrabTransformer;
	FAssemblyPiecePayload Data;
	TMap<int32, int32> SettledRevisions;
	TMap<int32, int32> RejectedGrips;
	int32 HolderRevision = 0;
	int32 LocalSeat = INDEX_NONE;
	int32 LocalReleaseRevision = 0;
	bool bLocalGrip = false;
	bool bReleaseNeedsSend = false;
	bool bAwaitingPlacement = false;
	bool bFrozen = false;
	void InstallHandInteraction();
	void UpdateHandInteraction();
	void CancelHandInteraction();
	bool BeginGrip();
	void FinishGrip();
	void SendRelease();
	void ApplyInput(int32 Seat, const FAssemblyGripSample& Input);
	void RecordReceipt(int32 Seat, int32 Participant, int32 Revision);
	void ApplyMirrorPlacement();
	UFUNCTION() void HandlePauseChanged();
};
