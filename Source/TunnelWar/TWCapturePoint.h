#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TWTypes.h"
#include "TWCapturePoint.generated.h"

class ATWDigGrid;
class UProceduralMeshComponent;

/**
 * Точка захвата. Контроль от -1 (Декрет королевы) до +1 (Отпуск короля).
 * Пока на точке есть орки — захватывать нельзя. Если на точке обе фракции — она оспаривается.
 * Владелец "Орки" = точка нейтральная.
 */
UCLASS()
class TUNNELWAR_API ATWCapturePoint : public AActor
{
	GENERATED_BODY()

public:
	ATWCapturePoint();

	void InitPoint(ATWDigGrid* InGrid, const FIntPoint& InCell, int32 InIndex);

	ETWFaction GetOwnerFaction() const { return OwnerFaction; }
	bool IsOwnedBy(ETWFaction Faction) const { return OwnerFaction == Faction; }
	float GetControl() const { return Control; }
	bool IsContested() const { return bContested; }
	bool HasOrcs() const { return bHasOrcs; }
	FIntPoint GetCell() const { return Cell; }
	int32 GetIndex() const { return Index; }
	int32 CountUnits(ETWFaction Faction) const;

	UPROPERTY(EditAnywhere, Category = "Capture")
	float CaptureRadius = 650.f;

	// Скорость захвата на одного юнита (учитывается до 3 юнитов)
	UPROPERTY(EditAnywhere, Category = "Capture")
	float CaptureSpeedPerUnit = 0.07f;

	virtual void Tick(float DeltaSeconds) override;

private:
	void RefreshVisual();

	UPROPERTY(VisibleAnywhere, Category = "Capture") TObjectPtr<USceneComponent> Root;
	UPROPERTY(VisibleAnywhere, Category = "Capture") TObjectPtr<UProceduralMeshComponent> FlagMesh;
	UPROPERTY(VisibleAnywhere, Category = "Capture") TObjectPtr<UProceduralMeshComponent> RingMesh;
	/** Мягко светящееся кольцо цвета владельца (M_TWGlow, приглушённое). */
	UPROPERTY(Transient) TObjectPtr<class UMaterialInstanceDynamic> RingMID;

	TWeakObjectPtr<ATWDigGrid> Grid;
	FIntPoint Cell = FIntPoint::ZeroValue;
	int32 Index = 0;
	ETWFaction OwnerFaction = ETWFaction::Infected;
	float Control = 0.f;
	bool bContested = false;
	bool bHasOrcs = false;
	int32 UnitCounts[3] = { 0, 0, 0 };
	float FlagWave = 0.f;
};
