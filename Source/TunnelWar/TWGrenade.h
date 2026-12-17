#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TWTypes.h"
#include "TWGrenade.generated.h"

class UProceduralMeshComponent;
class ATWUnit;

/**
 * Граната («В тылу врага»): летит по дуге, отскакивает от пола и стен, катится, шипит запалом.
 * Через ~1 с после броска все рядом её замечают: кричат «Граната!» и разбегаются / падают.
 * Запал 3 с: взрыв (урон с падением, подавление, разлёт тел, осколки, пыль с потолка, воронка,
 * детонация бочек). У «Отпуска короля» — колотушка на деревянной ручке, у «Декрета» — латунное «яйцо».
 */
UCLASS()
class TUNNELWAR_API ATWGrenade : public AActor
{
	GENERATED_BODY()

public:
	ATWGrenade();

	void Launch(ATWUnit* InThrower, ETWFaction InFaction, const FVector& Start, const FVector& Velocity, float InFuse = 3.0f);
	void SetStoryVictims(TArray<TWeakObjectPtr<ATWUnit>>&& Victims) { StoryVictims = MoveTemp(Victims); }
	virtual void Tick(float DeltaSeconds) override;

	float GetFuseLeft() const { return Fuse; }
	ETWFaction GetFaction() const { return Faction; }
	bool IsResting() const { return bResting; }

	static constexpr float BlastRadius = 380.f;
	static constexpr float BlastDamage = 95.f;
	static constexpr float WarnRadius = 560.f;

private:
	void BuildMesh();
	void Explode();
	void WarnNearby();

	UPROPERTY(VisibleAnywhere, Category = "Grenade") TObjectPtr<UProceduralMeshComponent> Mesh;

	TWeakObjectPtr<ATWUnit> Thrower;
	TArray<TWeakObjectPtr<ATWUnit>> StoryVictims;
	ETWFaction Faction = ETWFaction::KingsLeave;
	FVector Vel = FVector::ZeroVector;
	float Fuse = 3.f;
	float Age = 0.f;
	float FxTimer = 0.f;
	bool bWarned = false;
	bool bResting = false;
	bool bLanded = false;
	FRotator Spin = FRotator::ZeroRotator;
};
