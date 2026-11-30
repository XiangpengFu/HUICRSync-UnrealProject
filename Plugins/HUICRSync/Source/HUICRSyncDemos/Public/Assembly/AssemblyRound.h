#pragma once

#include "CoreMinimal.h"
#include "HUICRSyncActor.h"
#include "AssemblyRound.generated.h"

class AAssemblyPiece;
class AAssemblyPlayerChannel;
class UAssemblyPuzzleDefinition;
class UStaticMeshComponent;

UENUM(BlueprintType)
enum class EAssemblyRoundPhase : uint8 { Waiting, Playing, Settling, Scored };

/** Published as one field so a reconnect never combines a new round with an old score. */
USTRUCT(BlueprintType)
struct FAssemblyRoundState
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly) int32 RoundId = 0;
	UPROPERTY(BlueprintReadOnly) EAssemblyRoundPhase Phase = EAssemblyRoundPhase::Waiting;
	UPROPERTY(BlueprintReadOnly) int32 Score = 0;
	UPROPERTY(BlueprintReadOnly) int32 Submission = 0;
	UPROPERTY(BlueprintReadOnly) int32 PieceCount = 0;
};

USTRUCT(BlueprintType)
struct FAssemblyRoundPayload
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly) FAssemblyRoundState State;
};

UENUM()
enum class EAssemblyAction : uint8 { None, Join, Submit, Replay, Settled };

USTRUCT(BlueprintType)
struct FAssemblyReleaseReceipt
{
	GENERATED_BODY()
	UPROPERTY() int32 ActorId = INDEX_NONE;
	UPROPERTY() int32 Revision = 0;
};

USTRUCT(BlueprintType)
struct FAssemblyPlayerMessage
{
	GENERATED_BODY()
	UPROPERTY() int32 RoundId = 0;
	UPROPERTY() int32 Submission = 0;
	UPROPERTY() EAssemblyAction Action = EAssemblyAction::None;
	UPROPERTY() TArray<FAssemblyReleaseReceipt> Releases;
};

USTRUCT(BlueprintType)
struct FAssemblyChannelPayload
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly) int32 Participant = 0;
	UPROPERTY(BlueprintReadOnly) int32 SeatIndex = INDEX_NONE;
	UPROPERTY(BlueprintReadOnly) int32 AdmittedRound = 0;
	UPROPERTY(BlueprintReadOnly) FAssemblyPlayerMessage Message;
};

/** One small command channel per connected headset keeps simultaneous requests independent. */
UCLASS(NotPlaceable)
class HUICRSYNCDEMOS_API AAssemblyPlayerChannel : public AHUICRSyncActor
{
	GENERATED_BODY()
public:
	AAssemblyPlayerChannel();
	int32 Participant = 0;
	int32 SeatIndex = INDEX_NONE;
	int32 AdmittedRound = 0;
	void Admit(int32 Id);
	bool Send(const FAssemblyPlayerMessage& Message);
protected:
	virtual void BeginPlay() override;
	virtual void OnSyncFieldsReceived_Implementation() override;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FAssemblyRoundChanged);

/** Place one on the PC map. The sync layer creates its counterpart on each calibrated headset. */
UCLASS()
class HUICRSYNCDEMOS_API AAssemblyRound : public AHUICRSyncActor
{
	GENERATED_BODY()
public:
	AAssemblyRound();
	/** Opening puzzle in the level. During play, this is the puzzle currently on the board. */
	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Puzzle") TObjectPtr<UAssemblyPuzzleDefinition> PuzzleDefinition;
	/** Ordered puzzles after the opening one. Play again cycles back to the opening puzzle. */
	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Puzzle") TArray<TObjectPtr<UAssemblyPuzzleDefinition>> AdditionalPuzzles;
	/** Level actor with a Box Collision component that contains the starting pieces. */
	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Puzzle") TObjectPtr<AActor> PieceSpawnArea;
	UPROPERTY(BlueprintAssignable, Category="Puzzle") FAssemblyRoundChanged OnRoundChanged;
	UFUNCTION(BlueprintPure, Category="Puzzle", meta=(WorldContext="WorldContext"))
	static AAssemblyRound* FindForWorld(const UObject* WorldContext);
	UFUNCTION(BlueprintPure, Category="Puzzle") int32 GetRoundId() const { return State.RoundId; }
	UFUNCTION(BlueprintPure, Category="Puzzle") int32 GetScore() const { return State.Score; }
	UFUNCTION(BlueprintPure, Category="Puzzle") EAssemblyRoundPhase GetPhase() const { return State.Phase; }
	UFUNCTION(BlueprintPure, Category="Puzzle") bool IsRoundInteractive(int32 RoundId) const;
	int32 GetPresentedRoundId() const { return PresentedRoundId; }
	int32 GetSeatForParticipant(int32 ParticipantId) const;
	UFUNCTION(BlueprintCallable, Category="Puzzle") bool RequestSubmit(int32 ExpectedRoundId);
	UFUNCTION(BlueprintCallable, Category="Puzzle") bool RequestReplay(int32 ExpectedRoundId);
	/** Select a different definition for the next round while keeping the current board intact. */
	UFUNCTION(BlueprintCallable, Category="Puzzle") bool SetNextPuzzle(UAssemblyPuzzleDefinition* Definition);
	void ReceivePlayerMessage(AAssemblyPlayerChannel& Channel, const FAssemblyPlayerMessage& Message);

protected:
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void OnSyncFieldsReceived_Implementation() override;

private:
	UFUNCTION() void HandleSessionPause();
	FAssemblyRoundState State;
	bool bStartFailed = false;
	bool bReplayRequested = false;
	double NextChannelRetry = 0;
	int32 PresentedRoundId = 0;
	double PresentationDeadline = 0;
	UPROPERTY(Transient) TArray<TObjectPtr<AAssemblyPiece>> Pieces;
	UPROPERTY(Transient) TObjectPtr<UAssemblyPuzzleDefinition> OpeningPuzzleDefinition;
	/** INDEX_NONE is the opening puzzle; other indices refer to AdditionalPuzzles. */
	int32 PlaylistIndex = INDEX_NONE;
	UPROPERTY(Transient) TObjectPtr<UAssemblyPuzzleDefinition> NextPuzzleDefinition;
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> Ghosts;
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> Seam;
	UPROPERTY(Transient) TMap<int32, TObjectPtr<AAssemblyPlayerChannel>> Channels;
	TSet<int32> AwaitingParticipants;
	TMap<int32, TArray<FAssemblyReleaseReceipt>> ReceivedReceipts;
	mutable TWeakObjectPtr<AAssemblyPlayerChannel> LocalChannel;

	AAssemblyPlayerChannel* GetLocalChannel() const;
	void UpdateChannels();
	void AdvanceHeadset();
	void UpdateHeadsetPresentation();
	void StartRound();
	void PublishState();
	bool BeginSubmission();
	void FinishWhenSettled();
	void UpdateReference();
	void BuildReference();
};
