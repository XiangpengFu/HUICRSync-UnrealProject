#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "AssemblyPuzzleDefinition.generated.h"

class UStaticMesh;
class UMaterialInterface;

/** All poses and positional tolerances are expressed in the puzzle board's local space. */
USTRUCT(BlueprintType)
struct HUICRSYNCDEMOS_API FAssemblyPieceDefinition
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Puzzle") FName PieceKey;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Puzzle") TObjectPtr<UStaticMesh> Mesh;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Puzzle") FTransform StartPose;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Puzzle") FTransform TargetPose;
	/** Minimum full-credit radius in board-local centimetres. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Scoring", meta=(ClampMin="0.01")) float PositionToleranceCm = 1.5f;
	/** Larger pieces receive a proportionately larger full-credit radius. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Scoring", meta=(ClampMin="0")) float PositionToleranceFraction = 0.035f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Scoring", meta=(ClampMin="0.01")) float RotationToleranceDegrees = 5.f;
	/** Additional visually equivalent rotations in mesh-local axes. Identity is always included. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Scoring") TArray<FRotator> EquivalentRotations;

	float ScoreFraction(const FTransform& ActualBoardPose) const;
};

UCLASS(BlueprintType)
class HUICRSYNCDEMOS_API UAssemblyPuzzleDefinition : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Puzzle") TArray<FAssemblyPieceDefinition> Pieces;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Reference") TObjectPtr<UMaterialInterface> GhostMaterial;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Reference") TObjectPtr<UMaterialInterface> SelectedGhostMaterial;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Reference") TObjectPtr<UMaterialInterface> SeamMaterial;
	/** Optional matching points, each in its piece's mesh-local coordinates. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Reference") FName SeamPieceA;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Reference") FName SeamPieceB;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Reference") FVector SeamLocalA = FVector::ZeroVector;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Reference") FVector SeamLocalB = FVector::ZeroVector;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Reference", meta=(ClampMin="0.01")) float SeamToleranceCm = 1.5f;

	bool IsUsable() const;
};
