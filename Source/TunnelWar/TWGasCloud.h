#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TWGasCloud.generated.h"

class UProceduralMeshComponent;
class UMaterialInstanceDynamic;
class UAudioComponent;

/**
 * Облако отравляющего газа: сочится из трещин, растёт, медленно ползёт по штольням и рассеивается.
 * Вид — слои полупрозрачного жёлто-зелёного тумана у земли (M_TWGas), которые медленно крутятся.
 * Боец без противогаза внутри — травится (заражение -> обращается в гуля). В тумане войны не виден.
 */
UCLASS()
class TUNNELWAR_API ATWGasCloud : public AActor
{
	GENERATED_BODY()

public:
	ATWGasCloud();

	void InitCloud(float InTargetRadius, float InLife, float InSeed);
	/** Сила газа в точке 0..1 (0 — газа нет). */
	float StrengthAt(const FVector& Location) const;
	float GetRadius() const { return Radius; }
	float GetStrength() const { return Strength; }
	bool IsFinished() const { return Age >= Life; }

	virtual void Tick(float DeltaSeconds) override;

private:
	void BuildMesh(bool bCreate);

	UPROPERTY(VisibleAnywhere, Category = "Gas") TObjectPtr<USceneComponent> Root;
	UPROPERTY(VisibleAnywhere, Category = "Gas") TObjectPtr<UProceduralMeshComponent> Mesh;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Mat;
	UPROPERTY(Transient) TObjectPtr<UAudioComponent> Hiss;

	struct FLayer
	{
		float Z = 0.f;          // высота слоя, см
		float Size = 1.f;       // доля радиуса (полуразмер квадрата)
		float Alpha = 0.5f;
		float Spin = 0.f;       // град/с
		float Angle = 0.f;
		FVector2D Offset = FVector2D::ZeroVector;   // доля радиуса
		FLinearColor Tint = FLinearColor::White;
	};
	TArray<FLayer> Layers;

	float Radius = 60.f;
	float TargetRadius = 500.f;
	float Age = 0.f;
	float Life = 50.f;
	float Strength = 0.f;
	FVector Drift = FVector::ZeroVector;
	float DriftTimer = 0.f;
	float FogCheck = 0.f;
	bool bVisible = true;
	FRandomStream Rng;

	static constexpr float GrowTime = 9.f;
	static constexpr float FadeTime = 10.f;
};
