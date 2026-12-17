#pragma once

#include "CoreMinimal.h"
#include "TWTypes.generated.h"


UENUM(BlueprintType)
enum class ETWFaction : uint8
{
	KingsLeave   UMETA(DisplayName = "Kings Leave"),
	QueensDecree UMETA(DisplayName = "Queens Decree"),
	Infected     UMETA(DisplayName = "Infected")
};

// Тип клетки подземной карты
UENUM(BlueprintType)
enum class ETWCell : uint8
{
	Open,
	Rock,
	Bedrock
};

// Классы юнитов
UENUM(BlueprintType)
enum class ETWUnitClass : uint8
{
	Soldier   UMETA(DisplayName = "Soldier"),
	Officer   UMETA(DisplayName = "Officer"),
	Medic     UMETA(DisplayName = "Medic"),
	Engineer  UMETA(DisplayName = "Engineer"),
	Banner    UMETA(DisplayName = "Banner Bearer"),
	Trapper   UMETA(DisplayName = "Trapper"),
	Shield    UMETA(DisplayName = "Shield Bearer"),
	Ghoul     UMETA(DisplayName = "Ghoul")
};

// Характеристики класса
struct FTWUnitStats
{
	float MaxHealth = 100.f;
	float Damage = 12.f;
	float AttackRange = 1400.f;
	float AttackCooldown = 1.2f;
	float SightRange = 1700.f;
	float MoveSpeed = 260.f;
	float Accuracy = 0.7f;
	float DigPower = 1.f;
	bool bMelee = false;
	int32 Cost = 0;
	int32 Grenades = 0;     // сколько гранат носит (пополняются на базе)
	// Ближний бой гулей: укус заражает
	float BiteDamage = 0.f;
	float BiteRange = 0.f;
	float BiteCooldown = 1.2f;
	float InfectPerBite = 0.f;
};

// Как класс выглядит: суффикс костей-вариантов в модели, набор анимаций, видимое оружие
struct FTWClassVisual
{
	const TCHAR* BoneSuffix = TEXT("soldier");
	const TCHAR* AnimSet = TEXT("Rifle");
	TArray<FName> Weapons;
	FName MuzzleBone = NAME_None;
};

namespace TW
{
	// Песочница: можно выключить войну людей между собой и/или нападения гулей (в обычной игре всегда false)
	inline bool GHumansPeace = false;
	inline bool GGhoulsPeace = false;
	inline bool AreEnemies(ETWFaction A, ETWFaction B)
	{
		if (A == B)
		{
			return false;
		}
		if (A == ETWFaction::Infected || B == ETWFaction::Infected)
		{
			return !GGhoulsPeace;
		}
		return !GHumansPeace;
	}

	// Классы, которые можно вызывать за припасы (клавиши 1..7)
	static constexpr int32 NumBuyableClasses = 7;
	inline ETWUnitClass BuyableClass(int32 Index) { return static_cast<ETWUnitClass>(FMath::Clamp(Index, 0, NumBuyableClasses - 1)); }

	inline FTWUnitStats GetStats(ETWUnitClass Class)
	{
		FTWUnitStats S;
		switch (Class)
		{
		case ETWUnitClass::Soldier:
			S.MaxHealth = 100; S.Damage = 13; S.AttackRange = 1400; S.AttackCooldown = 1.25f; S.Accuracy = 0.7f; S.Cost = 100; S.Grenades = 2;
			break;
		case ETWUnitClass::Officer:
			S.MaxHealth = 90; S.Damage = 10; S.AttackRange = 950; S.AttackCooldown = 0.9f; S.SightRange = 1900; S.MoveSpeed = 270; S.Accuracy = 0.75f; S.Cost = 150; S.Grenades = 1;
			break;
		case ETWUnitClass::Medic:
			S.MaxHealth = 90; S.Damage = 9; S.AttackRange = 1200; S.AttackCooldown = 1.4f; S.Accuracy = 0.6f; S.Cost = 130;
			break;
		case ETWUnitClass::Engineer:
			S.MaxHealth = 100; S.Damage = 11; S.AttackRange = 1300; S.AttackCooldown = 1.3f; S.DigPower = 2.2f; S.Cost = 110; S.Grenades = 2;
			break;
		case ETWUnitClass::Banner:
			S.MaxHealth = 210; S.Damage = 26; S.AttackRange = 240; S.AttackCooldown = 1.2f; S.MoveSpeed = 250; S.Accuracy = 0.9f; S.bMelee = true; S.Cost = 180;
			break;
		case ETWUnitClass::Trapper:
			S.MaxHealth = 100; S.Damage = 30; S.AttackRange = 650; S.AttackCooldown = 1.6f; S.Accuracy = 0.85f; S.Cost = 130;
			break;
		case ETWUnitClass::Shield:
			S.MaxHealth = 150; S.Damage = 9; S.AttackRange = 900; S.AttackCooldown = 1.0f; S.MoveSpeed = 230; S.Accuracy = 0.7f; S.Cost = 160;
			break;
		case ETWUnitClass::Ghoul:
			// Гуль: стреляет плохо, но вблизи кусает — и заражает
			S.MaxHealth = 110; S.Damage = 9; S.AttackRange = 800; S.AttackCooldown = 2.6f; S.SightRange = 1500; S.MoveSpeed = 210;
			S.Accuracy = 0.3f; S.bMelee = false; S.DigPower = 1.2f;
			S.BiteDamage = 7.f; S.BiteRange = 170.f; S.BiteCooldown = 1.2f; S.InfectPerBite = 0.25f;
			break;
		}
		return S;
	}

	inline FTWClassVisual GetVisual(ETWUnitClass Class)
	{
		FTWClassVisual V;
		switch (Class)
		{
		case ETWUnitClass::Soldier:  V.BoneSuffix = TEXT("soldier");  V.AnimSet = TEXT("Rifle");   V.Weapons = { TEXT("rifle_r") };  V.MuzzleBone = TEXT("rifle_r"); break;
		case ETWUnitClass::Officer:  V.BoneSuffix = TEXT("officer");  V.AnimSet = TEXT("Pistol");  V.Weapons = { TEXT("pistol_r") }; V.MuzzleBone = TEXT("pistol_r"); break;
		case ETWUnitClass::Medic:    V.BoneSuffix = TEXT("medic");    V.AnimSet = TEXT("Rifle");   V.Weapons = { TEXT("rifle_r") };  V.MuzzleBone = TEXT("rifle_r"); break;
		case ETWUnitClass::Engineer: V.BoneSuffix = TEXT("engineer"); V.AnimSet = TEXT("Rifle");   V.Weapons = { TEXT("rifle_r") };  V.MuzzleBone = TEXT("rifle_r"); break;
		case ETWUnitClass::Banner:   V.BoneSuffix = TEXT("banner");   V.AnimSet = TEXT("Halberd"); V.Weapons = { TEXT("halberd_r") }; break;
		case ETWUnitClass::Trapper:  V.BoneSuffix = TEXT("trapper");  V.AnimSet = TEXT("Rifle");   V.Weapons = { TEXT("shotgun_r") }; V.MuzzleBone = TEXT("shotgun_r"); break;
		case ETWUnitClass::Shield:   V.BoneSuffix = TEXT("shield");   V.AnimSet = TEXT("Shield");  V.Weapons = { TEXT("pistol_r"), TEXT("shield_l") }; V.MuzzleBone = TEXT("pistol_r"); break;
		case ETWUnitClass::Ghoul:    V.BoneSuffix = TEXT("");         V.AnimSet = TEXT("Rifle");   V.Weapons = { TEXT("rifle_r") };  V.MuzzleBone = TEXT("rifle_r"); break;
		}
		return V;
	}

	inline const TCHAR* ClassName(ETWUnitClass Class)
	{
		switch (Class)
		{
		case ETWUnitClass::Soldier:  return TEXT("Солдат");
		case ETWUnitClass::Officer:  return TEXT("Офицер");
		case ETWUnitClass::Medic:    return TEXT("Медик");
		case ETWUnitClass::Engineer: return TEXT("Инженер");
		case ETWUnitClass::Banner:   return TEXT("Знаменосец");
		case ETWUnitClass::Trapper:  return TEXT("Траппер");
		case ETWUnitClass::Shield:   return TEXT("Щитовик");
		case ETWUnitClass::Ghoul:    return TEXT("Гуль");
		}
		return TEXT("?");
	}

	inline FLinearColor FactionColor(ETWFaction Faction)
	{
		switch (Faction)
		{
		case ETWFaction::KingsLeave:   return FLinearColor(0.35f, 0.12f, 0.55f);
		case ETWFaction::QueensDecree: return FLinearColor(0.95f, 0.78f, 0.15f);
		case ETWFaction::Infected:     return FLinearColor(0.50f, 0.68f, 0.28f);
		}
		return FLinearColor::White;
	}

	inline const TCHAR* FactionName(ETWFaction Faction)
	{
		switch (Faction)
		{
		case ETWFaction::KingsLeave:   return TEXT("Отпуск короля");
		case ETWFaction::QueensDecree: return TEXT("Декрет королевы");
		case ETWFaction::Infected:     return TEXT("Заражённые");
		}
		return TEXT("?");
	}

	// Имя ассета модели класса (Tools/CharGen/out3/*.glb): SK_KingsLeave_soldier, SK_Orc...
	inline FString MeshAssetName(ETWFaction Faction, ETWUnitClass Class)
	{
		if (Faction == ETWFaction::Infected)
		{
			return TEXT("SK_Infected_KingsLeave_a");
		}
		const TCHAR* FactionPart = Faction == ETWFaction::KingsLeave ? TEXT("SK_KingsLeave") : TEXT("SK_QueensDecree");
		return FString::Printf(TEXT("%s_%s"), FactionPart, GetVisual(Class).BoneSuffix);
	}

	// Модель гуля: как выглядела его фракция до заражения + вариант (b — с рогами)
	inline FString InfectedMeshName(ETWFaction Look, int32 Variant)
	{
		return FString::Printf(TEXT("SK_Infected_%s_%s"), Look == ETWFaction::QueensDecree ? TEXT("QueensDecree") : TEXT("KingsLeave"),
			Variant == 1 ? TEXT("b") : TEXT("a"));
	}

	// Имя ассета общей модели фракции (старый вариант, все классы в одной модели)
	inline const TCHAR* FactionMeshName(ETWFaction Faction)
	{
		switch (Faction)
		{
		case ETWFaction::KingsLeave:   return TEXT("SK_KingsLeave");
		case ETWFaction::QueensDecree: return TEXT("SK_QueensDecree");
		case ETWFaction::Infected:         return TEXT("SK_Orc");
		}
		return TEXT("SK_Orc");
	}
}
