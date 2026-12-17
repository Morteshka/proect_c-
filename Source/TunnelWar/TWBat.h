#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TWBat.generated.h"

class UProceduralMeshComponent;

/**
 * Летучая мышь шахты: кружит у фонаря, машет крыльями,
 * от выстрелов и взрывов рядом шарахается в сторону и возвращается.
 * В тумане войны не видна.
 */
UCLASS()
class TUNNELWAR_API ATWBat : public AActor
{
	GENERATED_BODY()

public:
	ATWBat();

	void InitBat(const FVector& InHome, float InPhase);
	/** Испугать, если шум ближе Radius. Возвращает true, если мышь испугалась. */
	bool Scare(const FVector& NoiseLocation, float Radius);

	virtual void Tick(float DeltaSeconds) override;

private:
	FVector OrbitPoint(float Time) const;

	UPROPERTY(VisibleAnywhere, Category = "Bat") TObjectPtr<USceneComponent> Root;
	UPROPERTY(VisibleAnywhere, Category = "Bat") TObjectPtr<UProceduralMeshComponent> BodyMesh;
	UPROPERTY(VisibleAnywhere, Category = "Bat") TObjectPtr<UProceduralMeshComponent> WingL;
	UPROPERTY(VisibleAnywhere, Category = "Bat") TObjectPtr<UProceduralMeshComponent> WingR;

	FVector Home = FVector::ZeroVector;
	float T = 0.f;
	float Speed = 0.9f;
	float RadiusX = 300.f;
	float RadiusY = 200.f;
	float FlapPhase = 0.f;
	float Scared = 0.f;
	FVector ScatterDir = FVector::ForwardVector;
	float FogCheck = 0.f;
	FVector LastPos = FVector::ZeroVector;

	static constexpr float ScareTime = 3.2f;
};
