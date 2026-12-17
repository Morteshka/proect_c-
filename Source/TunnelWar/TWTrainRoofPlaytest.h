#pragma once

#include "CoreMinimal.h"

#if !UE_BUILD_SHIPPING
class ATWDigGrid;
class UProceduralMeshComponent;

struct FTWTrainRoofPlaytest
{
	using FMeshBlocks = TFunctionRef<bool(UProceduralMeshComponent&, const FVector&, const FVector&)>;
	FString Observe(ATWDigGrid& Grid, const FString& Folder, FMeshBlocks MeshBlocks);
	bool IsComplete() const { return bOpenCaptured && bClosedCaptured; }

private:
	bool bOpenCaptured = false;
	bool bClosedCaptured = false;
	FVector ParkedSill = FVector::ZeroVector;
};
#endif
