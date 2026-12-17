#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "TWCameraPawn.generated.h"

class USpringArmComponent;
class UCameraComponent;

/** Камера RTS: WASD/стрелки и края экрана — движение, колесо — зум, Q/E — поворот. */
UCLASS()
class TUNNELWAR_API ATWCameraPawn : public APawn
{
	GENERATED_BODY()

public:
	ATWCameraPawn();

	virtual void Tick(float DeltaSeconds) override;
	/** Отладка/скриншоты: приблизить камеру сильнее обычного предела. */
	void DebugZoom(float ArmLength) { TargetZoom = ArmLength; }
	void SetStoryPitch(float Pitch);
	void SetStoryFraming(float FocusHeightCm, bool bCut = false);
	virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;

	/** Перенести камеру к точке (клик по миникарте / портрету). */
	void FocusOn(const FVector& WorldLocation);

	UPROPERTY(EditAnywhere, Category = "Camera")
	float PanSpeed = 2200.f;

	UPROPERTY(EditAnywhere, Category = "Camera")
	float EdgeScrollMargin = 60.f;

	UPROPERTY(EditAnywhere, Category = "Camera")
	float MinZoom = 900.f;

	UPROPERTY(EditAnywhere, Category = "Camera")
	float MaxZoom = 5500.f;

	UPROPERTY(EditAnywhere, Category = "Camera")
	float ZoomStep = 350.f;

	UPROPERTY(EditAnywhere, Category = "Camera")
	float RotateSpeed = 90.f;

protected:
	virtual void BeginPlay() override;

private:
	void MoveForward(float Value) { ForwardInput = Value; }
	void MoveRight(float Value) { RightInput = Value; }
	void Rotate(float Value) { RotateInput = Value; }
	void Zoom(float Value);

	/** перетаскивание карты с зажатым колесом мыши. */
	bool bMidDrag = false;
	FVector2D MidLast = FVector2D::ZeroVector;

	UPROPERTY(VisibleAnywhere, Category = "Camera")
	TObjectPtr<USceneComponent> Root;

	UPROPERTY(VisibleAnywhere, Category = "Camera")
	TObjectPtr<USpringArmComponent> SpringArm;

	UPROPERTY(VisibleAnywhere, Category = "Camera")
	TObjectPtr<UCameraComponent> Camera;

	float ForwardInput = 0.f;
	float RightInput = 0.f;
	float RotateInput = 0.f;
	float TargetZoom = 2800.f;
	float MenuTime = 0.f;

	FVector BoundsMin = FVector(-1e6f);
	FVector BoundsMax = FVector(1e6f);
};
