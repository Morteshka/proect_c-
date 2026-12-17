// Сгенерировано tw9/gen_pair_header.py из chargen/anims_s56.py — не править руками.
// Парные сцены рукопашной (сессия 56): атакующий в начале координат лицом по +X, жертва в (VX, VY) лицом к нему.
#pragma once

#include "CoreMinimal.h"

// Kind: 0 тупой удар, 1 штык, 2 выстрел в упор, 3 вскрик жертвы
struct FTWPairEvent { float K; uint8 Kind; const TCHAR* Bone; };
struct FTWPairScene
{
	const TCHAR* Name; const TCHAR* Set; const TCHAR* AttAnim; const TCHAR* VicAnim;
	float Dur; float VX; float VY; float Release; FVector Impulse;   // импульс регдолла — в осях жертвы
	int32 NumEvents; FTWPairEvent Events[4];
};
struct FTWStrike { const TCHAR* Anim; float Dur; float HitK; };

static const FTWPairScene GTWPairScenes[] = {
	{ TEXT("Bayonet"), TEXT("Rifle"), TEXT("Rifle_PairBayonet"), TEXT("PV_Bayonet"), 2.000f, 146.0f, 4.0f, 0.720f, FVector(120.0, 0.0, -40.0), 3, { { 0.110f, 1, TEXT("spine") }, { 0.240f, 3, TEXT("head") }, { 0.460f, 1, TEXT("spine") } } },
	{ TEXT("Butt"), TEXT("Rifle"), TEXT("Rifle_PairButt"), TEXT("PV_Butt"), 2.000f, 92.0f, -4.0f, 0.520f, FVector(40.0, 0.0, -160.0), 3, { { 0.130f, 0, TEXT("head") }, { 0.180f, 3, TEXT("head") }, { 0.500f, 0, TEXT("head") } } },
	{ TEXT("Collar"), TEXT("Pistol"), TEXT("Pistol_PairCollar"), TEXT("PV_Collar"), 2.200f, 84.0f, 6.0f, 0.550f, FVector(-260.0, 0.0, 40.0), 3, { { 0.200f, 0, TEXT("head") }, { 0.340f, 0, TEXT("head") }, { 0.480f, 2, TEXT("chest") } } },
};
static constexpr int32 GTWPairSceneCount = UE_ARRAY_COUNT(GTWPairScenes);

static const FTWStrike GTWStrikes[] = {
	{ TEXT("Rifle_Jab"), 0.750f, 0.320f },
	{ TEXT("Rifle_Butt"), 0.850f, 0.360f },
	{ TEXT("Pistol_Punch"), 0.600f, 0.380f },
};
static constexpr int32 GTWStrikeCount = UE_ARRAY_COUNT(GTWStrikes);
