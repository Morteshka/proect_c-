#include "TWAICommander.h"
#include "TWPerf.h"
#include "TWGameMode.h"
#include "TWCapturePoint.h"
#include "TWDigGrid.h"
#include "TWUnit.h"
#include "TWFieldProps.h"

void FTWAICommander::Tick(ATWGameMode& GM, float DeltaSeconds)
{
	TW_PERF(Commander);
	ThinkTimer -= DeltaSeconds;
	if (ThinkTimer > 0.f)
	{
		return;
	}
	ThinkTimer = ThinkInterval;

	ATWDigGrid* Grid = GM.EnsureGrid();
	if (!Grid)
	{
		return;
	}

	// 1) Подкрепления: случайный класс с весами
	if (!NextPurchaseChosen)
	{
		static const ETWUnitClass Pool[] = { ETWUnitClass::Soldier, ETWUnitClass::Soldier, ETWUnitClass::Soldier, ETWUnitClass::Trapper,
			ETWUnitClass::Shield, ETWUnitClass::Shield, ETWUnitClass::Medic, ETWUnitClass::Banner, ETWUnitClass::Engineer, ETWUnitClass::Officer };
		NextPurchase = Pool[FMath::RandRange(0, UE_ARRAY_COUNT(Pool) - 1)];
		NextPurchaseChosen = true;
	}
	if (GM.TryBuyUnit(Faction, NextPurchase))
	{
		NextPurchaseChosen = false;
	}

	// 2) Охрана своих точек: юниты, уже стоящие на своей (или захватываемой) точке, остаются
	TSet<const ATWUnit*> Busy;
	for (const ATWCapturePoint* Point : GM.GetCapturePoints())
	{
		const bool bOurs = Point->IsOwnedBy(Faction);
		const bool bCapturing = !bOurs && Point->CountUnits(Faction) > 0;
		if (!bOurs && !bCapturing)
		{
			continue;
		}

		int32 Kept = 0;
		const int32 Limit = bOurs ? GuardsPerPoint : 100; // пока захватываем — не уходим
		for (const ATWUnit* Unit : GM.GetUnits())
		{
			if (Kept >= Limit)
			{
				break;
			}
			if (Unit && Unit->IsActive() && Unit->GetFaction() == Faction
				&& FVector::Dist2D(Unit->GetActorLocation(), Point->GetActorLocation()) <= Point->CaptureRadius)
			{
				Busy.Add(Unit);
				++Kept;
			}
		}
	}

	// Охране нужна точка у укрытия, иначе бойцы топчутся в центре захваченной зоны
	{
		const ETWFaction FoeG = Faction == ETWFaction::KingsLeave ? ETWFaction::QueensDecree : ETWFaction::KingsLeave;
		const FVector FoeLoc = Grid->CellToWorld(Grid->GetBaseCell(FoeG));
		for (const ATWCapturePoint* Point : GM.GetCapturePoints())
		{
			if (!Point->IsOwnedBy(Faction) || Point->IsContested())
			{
				continue;
			}
			TArray<ATWUnit*> Guards;
			for (ATWUnit* Unit : GM.GetUnits())
			{
				if (Unit && Busy.Contains(Unit) && Unit->IsIdle() && !Unit->HasCoverPost() && !Unit->GetGunPost() && !Unit->IsLooting()
					&& Unit->GetUnitClass() != ETWUnitClass::Medic && Unit->GetUnitClass() != ETWUnitClass::Engineer && Unit->GetUnitClass() != ETWUnitClass::Trapper
					&& FVector::Dist2D(Unit->GetActorLocation(), Point->GetActorLocation()) <= Point->CaptureRadius)
				{
					Guards.Add(Unit);
				}
			}
			if (Guards.Num() == 0)
			{
				continue;
			}
			const FVector Dir = (FoeLoc - Point->GetActorLocation()).GetSafeNormal2D();
			TArray<FVector> Spots;
			TArray<bool> Cover;
			Grid->CollectFormationSpots(Point->GetActorLocation() + Dir * 150.f, Dir, Guards.Num(), Spots, Cover, 1);
			for (int32 i = 0; i < Guards.Num() && i < Spots.Num(); ++i)
			{
				if (!Cover.IsValidIndex(i) || !Cover[i] || FVector::Dist2D(Spots[i], Point->GetActorLocation()) > Point->CaptureRadius)
				{
					continue;
				}
				Guards[i]->CommandMoveToSpot(Spots[i], Dir);
				Guards[i]->SoftenOrder();
				Guards[i]->SetCoverPost(Dir, Grid->IsOpen(Grid->WorldToCell(Spots[i] + Dir * Grid->CellSize * 0.6f)));
			}
		}
	}

	// 2б) Инженер на своей точке обкладывает её мешками со стороны врага
	BuildTimer -= ThinkInterval;
	if (BuildTimer <= 0.f && GM.GetSupplies(Faction) >= 60.f)
	{
		const ETWFaction Foe = Faction == ETWFaction::KingsLeave ? ETWFaction::QueensDecree : ETWFaction::KingsLeave;
		const FIntPoint FoeBase = Grid->GetBaseCell(Foe);
		for (const ATWCapturePoint* Point : GM.GetCapturePoints())
		{
			if (BuildTimer > 0.f || !Point->IsOwnedBy(Faction))
			{
				continue;
			}
			for (ATWUnit* Unit : GM.GetUnits())
			{
				if (!Unit || !Unit->IsActive() || Unit->GetFaction() != Faction || Unit->GetUnitClass() != ETWUnitClass::Engineer
					|| !Unit->IsIdle() || FVector::Dist2D(Unit->GetActorLocation(), Point->GetActorLocation()) > Point->CaptureRadius)
				{
					continue;
				}
				const FIntPoint P = Point->GetCell();
				FVector2D Dir(FoeBase.X - P.X, FoeBase.Y - P.Y);
				Dir.Normalize();
				const FVector2D Side(-Dir.Y, Dir.X);
				for (const int32 K : { 0, 1, -1, 2, -2 })
				{
					const FIntPoint C(P.X + FMath::RoundToInt(Dir.X * 2.f + Side.X * K), P.Y + FMath::RoundToInt(Dir.Y * 2.f + Side.Y * K));
					if (Grid->CanBuildAt(C))
					{
						Unit->CommandBuild(Grid->CellToWorld(C), ATWDigGrid::PropSandbags);
						Busy.Add(Unit);
						BuildTimer = FMath::FRandRange(22.f, 35.f);
						break;
					}
				}
				break;
			}
		}
	}

	// 2в) роли: способности, ловушки, пулемёт, ящики
	UseRoles(GM, Busy);

	// 3) Остальных свободных — на цель (с атакой по пути)
	ATWCapturePoint* TargetPoint = ChooseTargetPoint(GM);
	if (!TargetPoint)
	{
		return;
	}

	TArray<ATWUnit*> Free;
	for (ATWUnit* Unit : GM.GetUnits())
	{
		if (Unit && Unit->GetFaction() == Faction && Unit->IsIdle() && !Busy.Contains(Unit) && !Unit->GetGunPost() && !Unit->IsLooting())
		{
			Free.Add(Unit);
		}
	}

	// оцениваем врага у цели. Сил мало — собираемся у ближайшей своей точки (или базы) и ждём подкреплений;
	// хватает (или ждали слишком долго) — идём все разом, строем, лицом к цели. Раньше шли тройками и гибли по частям.
	const FVector TargetLoc = TargetPoint->GetActorLocation();
	int32 Foes = 0;
	for (const ATWUnit* U : GM.GetUnits())
	{
		if (U && U->IsActive() && U->GetFaction() != Faction && U->GetFaction() != ETWFaction::Infected
			&& FVector::DistSquared2D(U->GetActorLocation(), TargetLoc) < 1500.f * 1500.f)
		{
			++Foes;
		}
	}
	const int32 Diff = GM.GetDifficulty();
	const float Ratio = Diff == 0 ? 1.6f : (Diff == 1 ? 1.25f : 1.05f);
	const int32 Need = TargetPoint->IsOwnedBy(Faction) ? 1 : FMath::Max(3, FMath::CeilToInt(Foes * Ratio));
	FVector Rally = Grid->CellToWorld(Grid->GetBaseCell(Faction));
	float BestRally = FVector::DistSquared2D(Rally, TargetLoc);
	for (const ATWCapturePoint* P : GM.GetCapturePoints())
	{
		const float D = FVector::DistSquared2D(P->GetActorLocation(), TargetLoc);
		if (P != TargetPoint && P->IsOwnedBy(Faction) && D < BestRally)
		{
			BestRally = D;
			Rally = P->GetActorLocation();
		}
	}
	if (Free.Num() < Need && RallyTime < (Diff == 2 ? 40.f : 60.f))
	{
		RallyTime += ThinkInterval;
		TArray<ATWUnit*> Far;
		for (ATWUnit* U : Free)
		{
			if (FVector::DistSquared2D(U->GetActorLocation(), Rally) > 700.f * 700.f)
			{
				Far.Add(U);
			}
		}
		if (Far.Num() > 0)
		{
			TArray<FIntPoint> RC;
			Grid->CollectOpenCellsNear(Grid->WorldToCell(Rally), Far.Num(), RC);
			for (int32 i = 0; i < Far.Num() && i < RC.Num(); ++i)
			{
				Far[i]->CommandMoveTo(RC[i], false);
			}
		}
		return;
	}
	if (Free.Num() < 2 && !TargetPoint->IsOwnedBy(Faction))
	{
		return;   // в одиночку не ходим
	}
	RallyTime = 0.f;

	// строем к цели: места с укрытиями, лицом от точки сбора к цели; чего не хватило — просто клетки у точки
	const FVector Dir = (TargetLoc - Rally).GetSafeNormal2D();
	TArray<FVector> Spots;
	TArray<bool> Cover;
	if (!Dir.IsNearlyZero())
	{
		Grid->CollectFormationSpots(TargetLoc, Dir, Free.Num(), Spots, Cover, Free.Num() > 5 ? 2 : 1);
	}
	TArray<FIntPoint> Cells;
	Grid->CollectOpenCellsNear(TargetPoint->GetCell(), Free.Num(), Cells);
	for (int32 i = 0; i < Free.Num(); ++i)
	{
		if (Spots.IsValidIndex(i) && FVector::Dist2D(Spots[i], TargetLoc) <= TargetPoint->CaptureRadius)
		{
			Free[i]->CommandMoveToSpot(Spots[i], Dir);
			Free[i]->SoftenOrder();
			Free[i]->SetRunOrder(Foes == 0);          // к пустой точке — бегом
		}
		else if (Cells.IsValidIndex(i))
		{
			Free[i]->CommandMoveTo(Cells[i], false);
		}
	}
}

ATWCapturePoint* FTWAICommander::ChooseTargetPoint(ATWGameMode& GM) const
{
	ATWDigGrid* Grid = GM.EnsureGrid();
	const FIntPoint Base = Grid->GetBaseCell(Faction);

	ATWCapturePoint* Best = nullptr;
	float BestScore = -1e9f;

	for (ATWCapturePoint* Point : GM.GetCapturePoints())
	{
		const float Distance = FVector2D::Distance(FVector2D(Point->GetCell().X, Point->GetCell().Y), FVector2D(Base.X, Base.Y));
		float Score = -Distance;

		if (Point->IsOwnedBy(Faction))
		{
			// Своя точка интересна, только если её атакуют
			Score = Point->IsContested() ? 50.f - Distance : -1000.f;
		}
		else if (Point->GetOwnerFaction() != ETWFaction::Infected)
		{
			Score += 10.f; // отбить точку у врага чуть важнее, чем взять нейтральную
		}

		if (Score > BestScore)
		{
			BestScore = Score;
			Best = Point;
		}
	}
	return Best;
}

void FTWAICommander::UseRoles(ATWGameMode& GM, TSet<const ATWUnit*>& Busy)
{
	ATWDigGrid* Grid = GM.EnsureGrid();
	if (!Grid)
	{
		return;
	}
	MGTimer -= ThinkInterval;
	LootTimer -= ThinkInterval;
	const ETWFaction Foe = Faction == ETWFaction::KingsLeave ? ETWFaction::QueensDecree : ETWFaction::KingsLeave;
	const FIntPoint FoeBase = Grid->GetBaseCell(Foe);
	const auto IsOnFriendlyPoint = [this](const ATWCapturePoint* Point, const ATWUnit* Unit)
	{
		return Point->IsOwnedBy(Faction)
			&& FVector::Dist2D(Point->GetActorLocation(), Unit->GetActorLocation()) <= Point->CaptureRadius;
	};
	int32 InCombat = 0, Hurt = 0;
	for (const ATWUnit* U : GM.GetUnits())
	{
		if (U && U->IsActive() && U->GetFaction() == Faction)
		{
			InCombat += U->GetTargetUnit() ? 1 : 0;
			Hurt += U->GetHealth01() < 0.5f ? 1 : 0;
		}
	}
	for (ATWUnit* U : GM.GetUnits())
	{
		if (!U || !U->IsActive() || U->GetFaction() != Faction)
		{
			continue;
		}
		const ATWUnit* Enemy = U->GetTargetUnit();
		switch (U->GetUnitClass())
		{
		case ETWUnitClass::Officer:
			if (InCombat >= 2 && U->GetWhistleCd() <= 0.f)
			{
				U->AbilityWhistle(Hurt >= 2 ? 1 : (FMath::RandBool() ? 3 : 2));
			}
			if (Enemy)
			{
				if (U->GetBinocCd() <= 0.f && FMath::FRand() < 0.5f)
				{
					U->AbilityBinoculars(Enemy->GetActorLocation());
				}
				else if (U->GetFlares() > 0 && FMath::FRand() < 0.15f)
				{
					U->AbilityFlare(Enemy->GetActorLocation());
				}
			}
			break;
		case ETWUnitClass::Banner:
			if (Enemy && U->GetChargeCd() <= 0.f && Enemy->GetFaction() != ETWFaction::Infected
				&& FVector::Dist2D(Enemy->GetActorLocation(), U->GetActorLocation()) < 650.f && FMath::FRand() < 0.5f)
			{
				U->AbilityCharge(Enemy->GetActorLocation());
			}
			else if (!U->HasPlantedBanner())
			{
				for (const ATWCapturePoint* P : GM.GetCapturePoints())
				{
					if (P->IsOwnedBy(Faction) && FVector::Dist2D(P->GetActorLocation(), U->GetActorLocation()) < P->CaptureRadius)
					{
						U->AbilityBanner();
						break;
					}
				}
			}
			break;
		case ETWUnitClass::Trapper:
			if (U->IsIdle())
			{
				// ловушки на подходе к своей точке со стороны врага
				for (const ATWCapturePoint* P : GM.GetCapturePoints())
				{
					if (!IsOnFriendlyPoint(P, U))
					{
						continue;
					}
					uint8 Kind = 0;
					for (uint8 Device = 1; Device <= 3; ++Device)
					{
						if (U->GetDevices(Device) > 0)
						{
							Kind = Device;
							break;
						}
					}
					if (Kind == 0 || FMath::FRand() > 0.35f)
					{
						break;
					}
					FVector2D Dir(FoeBase.X - P->GetCell().X, FoeBase.Y - P->GetCell().Y);
					Dir.Normalize();
					const FVector2D Side(-Dir.Y, Dir.X);
					const float K = FMath::FRandRange(-2.f, 2.f);
					const FIntPoint C(P->GetCell().X + FMath::RoundToInt(Dir.X * 4.f + Side.X * K), P->GetCell().Y + FMath::RoundToInt(Dir.Y * 4.f + Side.Y * K));
					if (Grid->IsOpen(C) && U->CommandPlaceDevice(Kind, Grid->CellToWorld(C)))
					{
						Busy.Add(U);
					}
					break;
				}
			}
			break;
		case ETWUnitClass::Engineer:
			if (U->IsIdle() && MGTimer <= 0.f && GM.GetSupplies(Faction) >= 90.f)
			{
				for (const ATWCapturePoint* P : GM.GetCapturePoints())
				{
					if (!IsOnFriendlyPoint(P, U))
					{
						continue;
					}
					FVector2D Dir(FoeBase.X - P->GetCell().X, FoeBase.Y - P->GetCell().Y);
					Dir.Normalize();
					const FIntPoint C(P->GetCell().X + FMath::RoundToInt(Dir.X * 1.f), P->GetCell().Y + FMath::RoundToInt(Dir.Y * 1.f));
					if (Grid->CanBuildAt(C))
					{
						// встаёт со стороны точки, ствол — к врагу
						U->CommandBuild(Grid->CellToWorld(C), ATWUnit::BuildMG);
						Busy.Add(U);
						MGTimer = FMath::FRandRange(90.f, 140.f);
					}
					break;
				}
			}
			break;
		default:
			break;
		}
	}
	// свободный боец вскрывает ближайший ящик с добычей
	if (LootTimer <= 0.f)
	{
		LootTimer = FMath::FRandRange(15.f, 30.f);
		for (ATWUnit* U : GM.GetUnits())
		{
			if (!U || !U->IsActive() || U->GetFaction() != Faction || !U->IsIdle() || Busy.Contains(U) || U->GetGunPost())
			{
				continue;
			}
			FVector Pos;
			const int32 Idx = Grid->FindChargedProp(U->GetActorLocation(), ATWDigGrid::PropLoot, 2000.f, &Pos);
			if (Idx != INDEX_NONE)
			{
				U->CommandOpenCrate(Idx);
				Busy.Add(U);
				break;
			}
		}
	}
}
