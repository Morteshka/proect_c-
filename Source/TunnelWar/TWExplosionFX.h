#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TWExplosionFX.generated.h"

class UProceduralMeshComponent;
class UMaterialInstanceDynamic;
class UPointLightComponent;

/**
 * Взрыв в 3D (вместо плоских наклеек поверх экрана): вспышка и огненные клубы, разлёт искр,
 * обломки породы с отскоком, ударная волна пыли по полу, тяжёлый дым до свода, сыплющаяся с потолка пыль,
 * короткая вспышка света. Частицы — повёрнутые к камере квадраты с глубиной (прячутся за стенами и людьми).
 */
UCLASS()
class TUNNELWAR_API ATWExplosionFX : public AActor
{
	GENERATED_BODY()

public:
	ATWExplosionFX();
	/** Radius — радиус поражения (масштаб эффекта); bBig — бочка (больше огня и дыма). */
	void Init(float InRadius, bool bBig, float InCeiling);
	void InitBurningTimber(float Duration, float Width, float Height, bool bFallen);
	virtual void Tick(float DeltaSeconds) override;
	/** Во время загрузки эффект нужен для подготовки материалов. Свет отключён, чтобы вспышка не попала в сцену */
	void SetWarmup() { bWarmup = true; }

private:
	enum EKind : uint8 { Fire, Flash, Spark, Smoke, Dust, Debris };
	struct FPart
	{
		FVector Pos = FVector::ZeroVector;
		FVector Vel = FVector::ZeroVector;
		float Size = 50.f;
		float Grow = 1.f;
		float Age = 0.f;
		float Life = 1.f;
		float Delay = 0.f;
		float Rot = 0.f;
		float RotSpeed = 0.f;
		float Drag = 0.f;
		float Gravity = 0.f;
		float Lift = 0.f;
		FLinearColor Color = FLinearColor::White;
		uint8 Kind = Fire;
	};
	void Rebuild();
	void Spawn(float Radius, bool bBig);
	void SetupMaterials();
	void EmitCombustion();
	void BuildBurningTimber(float Width, float Height, bool bFallen);

	UPROPERTY(VisibleAnywhere, Category = "FX") TObjectPtr<UProceduralMeshComponent> Mesh;
	UPROPERTY(VisibleAnywhere, Category = "FX") TObjectPtr<UPointLightComponent> Light;
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> Mats;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> TimberFlame;

	TArray<FPart> Parts;
	float Age = 0.f;
	float BurnDuration = 0.f;
	float BurnWidth = 150.f;
	float BurnHeight = 135.f;
	float EmissionClock = 0.f;
	float Ceiling = 300.f;
	float LightPeak = 900.f;
	bool bVisibleChecked = false;
	bool bWarmup = false;
	FRandomStream Rng;
};
