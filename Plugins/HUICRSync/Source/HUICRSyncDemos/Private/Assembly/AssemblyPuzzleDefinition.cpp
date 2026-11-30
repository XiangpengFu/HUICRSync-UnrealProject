#include "Assembly/AssemblyPuzzleDefinition.h"
#include "Engine/StaticMesh.h"

float FAssemblyPieceDefinition::ScoreFraction(const FTransform& ActualBoardPose) const
{
	if (!ActualBoardPose.IsValid())
	{
		return 0.f;
	}
	const double Offset = FVector::Distance(ActualBoardPose.GetLocation(), TargetPose.GetLocation());
	const FQuat Actual = ActualBoardPose.GetRotation();
	const FQuat Target = TargetPose.GetRotation();
	double Angle = Actual.AngularDistance(Target);
	for (const FRotator& Symmetry : EquivalentRotations)
	{
		Angle = FMath::Min(Angle, Actual.AngularDistance(Target * Symmetry.Quaternion()));
	}
	// A small hand tremor earns full credit. An error of six tolerances earns none.
	auto Accuracy = [](double Error, double Tolerance)
	{
		return FMath::Clamp((6.0 - Error / Tolerance) / 5.0, 0.0, 1.0);
	};
	const double Size = Mesh ? (Mesh->GetBoundingBox().GetSize() * TargetPose.GetScale3D()).GetAbsMax() : 0.0;
	const double PositionTolerance = FMath::Max(static_cast<double>(PositionToleranceCm), Size * PositionToleranceFraction);
	return Accuracy(Offset, PositionTolerance) * Accuracy(FMath::RadiansToDegrees(Angle), RotationToleranceDegrees);
}

bool UAssemblyPuzzleDefinition::IsUsable() const
{
	TSet<FName> Keys;
	for (const FAssemblyPieceDefinition& Piece : Pieces)
	{
		if (Piece.PieceKey.IsNone() || Keys.Contains(Piece.PieceKey) || !Piece.Mesh ||
			!Piece.StartPose.IsValid() || !Piece.TargetPose.IsValid() ||
			!(Piece.PositionToleranceCm > 0.f) || !(Piece.RotationToleranceDegrees > 0.f) ||
			!(Piece.PositionToleranceFraction >= 0.f))
		{
			return false;
		}
		Keys.Add(Piece.PieceKey);
	}
	return !Pieces.IsEmpty();
}
