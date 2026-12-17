#include "TWPathfinder.h"
#include "TWPerf.h"
#include "Algo/Reverse.h"

namespace
{
	struct FOpenNode
	{
		int32 Index;
		int32 EstimatedTotal;
	};

	struct FOpenNodeLess
	{
		bool operator()(const FOpenNode& A, const FOpenNode& B) const { return A.EstimatedTotal < B.EstimatedTotal; }
	};
}

int32 FTWPathfinder::Heuristic(const FIntPoint& A, const FIntPoint& B)
{
	// Диагональ стоит меньше двух прямых шагов. Манхэттенское расстояние завысило бы оценку
	const int32 Dx = FMath::Abs(A.X - B.X);
	const int32 Dy = FMath::Abs(A.Y - B.Y);
	return BaseCost * (Dx + Dy) + (DiagonalCost - 2 * BaseCost) * FMath::Min(Dx, Dy);
}

bool FTWPathfinder::FindPath(
	const FIntPoint& Start,
	const FIntPoint& Goal,
	const FIntPoint& GridSize,
	TFunctionRef<int32(const FIntPoint&)> EnterCost,
	TFunctionRef<int32(const FIntPoint&, const FIntPoint&)> EdgePenalty,
	TArray<FIntPoint>& OutPath)
{
	TW_PERF(PathFind);
	OutPath.Reset();

	auto InBounds = [&GridSize](const FIntPoint& Cell)
	{
		return Cell.X >= 0 && Cell.Y >= 0 && Cell.X < GridSize.X && Cell.Y < GridSize.Y;
	};
	auto ToIndex = [&GridSize](const FIntPoint& Cell) { return Cell.Y * GridSize.X + Cell.X; };

	if (!InBounds(Start) || !InBounds(Goal) || Start == Goal || EnterCost(Goal) < 0)
	{
		return false;
	}

	const int32 NumCells = GridSize.X * GridSize.Y;
	TArray<int32> CostFromStart;
	CostFromStart.Init(MAX_int32, NumCells);
	TArray<int32> Parent;
	Parent.Init(INDEX_NONE, NumCells);
	TArray<uint8> Closed;
	Closed.Init(0, NumCells);

	TArray<FOpenNode> Open;
	const FOpenNodeLess Less;

	const int32 StartIndex = ToIndex(Start);
	CostFromStart[StartIndex] = 0;
	Open.HeapPush(FOpenNode{ StartIndex, Heuristic(Start, Goal) }, Less);

	static const FIntPoint Directions[8] =
	{
		FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1),
		FIntPoint(1, 1), FIntPoint(1, -1), FIntPoint(-1, 1), FIntPoint(-1, -1)
	};

	const int32 GoalIndex = ToIndex(Goal);

	while (Open.Num() > 0)
	{
		FOpenNode Current;
		Open.HeapPop(Current, Less);

		if (Closed[Current.Index])
		{
			continue;
		}
		Closed[Current.Index] = 1;

		if (Current.Index == GoalIndex)
		{
			// Первая точка пути должна быть следующим шагом, поэтому стартовую клетку пропускаем
			for (int32 Index = GoalIndex; Index != StartIndex; Index = Parent[Index])
			{
				OutPath.Add(FIntPoint(Index % GridSize.X, Index / GridSize.X));
			}
			Algo::Reverse(OutPath);
			return true;
		}

		const FIntPoint Cell(Current.Index % GridSize.X, Current.Index / GridSize.X);

		for (const FIntPoint& Offset : Directions)
		{
			const FIntPoint NextCell = Cell + Offset;
			if (!InBounds(NextCell))
			{
				continue;
			}

			const int32 NextIndex = ToIndex(NextCell);
			if (Closed[NextIndex])
			{
				continue;
			}

			const int32 Cost = EnterCost(NextCell);
			if (Cost < 0)
			{
				continue;
			}

			int32 Step = Cost;
			if (Offset.X != 0 && Offset.Y != 0)
			{
				// Иначе боец пройдёт между двумя стенами, которые касаются углами
				if (Cost != BaseCost
					|| EnterCost(FIntPoint(NextCell.X, Cell.Y)) != BaseCost
					|| EnterCost(FIntPoint(Cell.X, NextCell.Y)) != BaseCost)
				{
					continue;
				}
				Step = DiagonalCost;
			}

			const int32 CandidateCost = CostFromStart[Current.Index] + Step + EdgePenalty(Cell, NextCell);
			if (CandidateCost < CostFromStart[NextIndex])
			{
				CostFromStart[NextIndex] = CandidateCost;
				Parent[NextIndex] = Current.Index;
				Open.HeapPush(FOpenNode{ NextIndex, CandidateCost + Heuristic(NextCell, Goal) }, Less);
			}
		}
	}

	return false;
}
