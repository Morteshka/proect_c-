#pragma once

#include "CoreMinimal.h"
#include "HAL/PlatformTime.h"

/**
 * ATWGameMode выводит среднее время и число вызовов на кадр раз в 30 секунд.
 * Сводка относится только к игровому потоку, время GPU сюда не входит
 */
namespace TWPerfStat
{
	enum ESlot : int32 { UnitTick, Combat, Follow, Separation, Anim, GasInf, PathFind, Commander, GameMode, Fog, Barks, GhoulDir, Hud, Controller, Grid, Num };
	TUNNELWAR_API extern double GMs[Num];
	TUNNELWAR_API extern int32 GCalls[Num];
	TUNNELWAR_API const TCHAR* Name(int32 Slot);
	struct FScope
	{
		int32 S;
		double T0;
		explicit FScope(int32 InS) : S(InS), T0(FPlatformTime::Seconds()) {}
		~FScope() { GMs[S] += (FPlatformTime::Seconds() - T0) * 1000.0; ++GCalls[S]; }
	};
}

#define TW_PERF(Slot) TWPerfStat::FScope TWPerfScope_##Slot(TWPerfStat::Slot)
