#pragma once

#include "CoreMinimal.h"
#include "TWTypes.h"

class ATWGameMode;
class ATWCapturePoint;
class ATWUnit;

/**
 * Отряд пересматривает цель с интервалом ThinkInterval
 * Часть бойцов остаётся у своих точек, иначе при смене цели
 * вся группа одновременно покинет уже захваченный участок
 */
class TUNNELWAR_API FTWAICommander
{
public:
	explicit FTWAICommander(ETWFaction InFaction = ETWFaction::QueensDecree) : Faction(InFaction) {}

	void Tick(ATWGameMode& GM, float DeltaSeconds);

	ETWFaction GetFaction() const { return Faction; }

	float ThinkInterval = 3.f;
	int32 GuardsPerPoint = 2;

private:
	ATWCapturePoint* ChooseTargetPoint(ATWGameMode& GM) const;
	/** Способности ролей и ящики: свистки, бинокль, ракеты, знамя, рывок, ловушки, пулемёт, вскрытие ящиков. */
	void UseRoles(ATWGameMode& GM, TSet<const ATWUnit*>& Busy);
	// копит силы у своей точки и идёт в атаку группой; охрана встаёт за укрытия лицом к врагу
	float RallyTime = 0.f;
	float MGTimer = 60.f;
	float LootTimer = 20.f;

	ETWFaction Faction;
	float ThinkTimer = 2.f;
	float BuildTimer = 20.f;   // инженер укрепляет свою точку мешками не чаще
	ETWUnitClass NextPurchase = ETWUnitClass::Soldier;
	bool NextPurchaseChosen = false;
};
