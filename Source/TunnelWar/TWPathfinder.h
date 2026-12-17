#pragma once

#include "CoreMinimal.h"

// EnterCost < 0 запрещает вход. Для диагонали обе боковые клетки должны стоить BaseCost.
class TUNNELWAR_API FTWPathfinder
{
public:
	static constexpr int32 BaseCost = 10;
	static constexpr int32 DiagonalCost = 14;

	static bool FindPath(
		const FIntPoint& Start,
		const FIntPoint& Goal,
		const FIntPoint& GridSize,
		TFunctionRef<int32(const FIntPoint&)> EnterCost,
		TFunctionRef<int32(const FIntPoint&, const FIntPoint&)> EdgePenalty,
		TArray<FIntPoint>& OutPath);

private:
	static int32 Heuristic(const FIntPoint& A, const FIntPoint& B);
};
