#include "TWCameraPawn.h"
#include "Misc/CommandLine.h"
#include "TWHUD.h"
#include "TWDigGrid.h"
#include "TWGameMode.h"
#include "TWPlayerController.h"
#include "Camera/CameraComponent.h"
#include "GameFramework/SpringArmComponent.h"
#include "Components/InputComponent.h"
#include "Engine/World.h"
#include "Misc/App.h"
#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

ATWCameraPawn::ATWCameraPawn()
{
	PrimaryActorTick.bCanEverTick = true;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	SpringArm = CreateDefaultSubobject<USpringArmComponent>(TEXT("SpringArm"));
	SpringArm->SetupAttachment(Root);
	SpringArm->SetRelativeRotation(FRotator(-58.f, 0.f, 0.f));
	SpringArm->TargetArmLength = TargetZoom;
	SpringArm->bDoCollisionTest = false;
	SpringArm->bEnableCameraLag = true;
	SpringArm->CameraLagSpeed = 10.f;

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(SpringArm, USpringArmComponent::SocketName);
	Camera->SetFieldOfView(55.f);
}

void ATWCameraPawn::BeginPlay()
{
	Super::BeginPlay();

	// Ставим камеру над своей базой
	if (ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>())
	{
		if (ATWDigGrid* Grid = GM->EnsureGrid())
		{
			BoundsMin = Grid->GetWorldMin();
			BoundsMax = Grid->GetWorldMax();

			ETWFaction Faction = ETWFaction::KingsLeave;
			if (const ATWPlayerController* PC = Cast<ATWPlayerController>(GetController()))
			{
				Faction = PC->PlayerFaction;
			}
			SetActorLocation(Grid->CellToWorld(Grid->GetBaseCell(Faction)));
			// Смотрим в сторону центра карты
			const FVector ToCenter = (BoundsMin + BoundsMax) * 0.5f - GetActorLocation();
			SetActorRotation(FRotator(0.f, ToCenter.Rotation().Yaw, 0.f));
		}
	}
}

void ATWCameraPawn::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);

	PlayerInputComponent->BindAxis(TEXT("MoveForward"), this, &ATWCameraPawn::MoveForward);
	PlayerInputComponent->BindAxis(TEXT("MoveRight"), this, &ATWCameraPawn::MoveRight);
	PlayerInputComponent->BindAxis(TEXT("Rotate"), this, &ATWCameraPawn::Rotate);
	PlayerInputComponent->BindAxis(TEXT("Zoom"), this, &ATWCameraPawn::Zoom);
}

void ATWCameraPawn::Zoom(float Value)
{
	if (FMath::IsNearlyZero(Value))
	{
		return;
	}
	// при протяжке ПКМ колесо меняет число рядов строя, а не масштаб
	if (ATWPlayerController* TPC = Cast<ATWPlayerController>(GetController()))
	{
		if (!TPC->CanCommand())
		{
			return;
		}
		if (TPC->IsCommandDragging())
		{
			if (FMath::Abs(Value) > 0.1f)
			{
				TPC->AdjustRows(Value > 0.f ? 1 : -1);
			}
			return;
		}
		if (TPC->IsPlacing())
		{
			// ставим постройку — колесо поворачивает её на 15°
			if (FMath::Abs(Value) > 0.1f)
			{
				TPC->RotatePlacement(Value > 0.f ? 15.f : -15.f);
			}
			return;
		}
	}
	TargetZoom = FMath::Clamp(TargetZoom - Value * ZoomStep, MinZoom, MaxZoom);
}

void ATWCameraPawn::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	// Главное меню: камера медленно облетает шахту, управление выключено
	if (const ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>())
	{
		if (GM->IsMenuMode() && BoundsMax.X > BoundsMin.X && BoundsMax.X < 1e5f)
		{
			MenuTime += DeltaSeconds;
			const FVector C = (BoundsMin + BoundsMax) * 0.5f;
			const FVector Ext = (BoundsMax - BoundsMin) * 0.3f;
			SetActorLocation(FVector(C.X + FMath::Cos(MenuTime * 0.04f) * Ext.X, C.Y + FMath::Sin(MenuTime * 0.055f) * Ext.Y, GetActorLocation().Z));
			SetActorRotation(FRotator(0.f, 30.f + MenuTime * 2.2f, 0.f));
			SpringArm->TargetArmLength = FMath::FInterpTo(SpringArm->TargetArmLength, 1750.f, DeltaSeconds, 0.8f);
			return;
		}
	}

	if (const ATWPlayerController* PC = Cast<ATWPlayerController>(GetController()); PC && !PC->CanCommand())
	{
		bMidDrag = false;
		SpringArm->TargetArmLength = FMath::FInterpTo(SpringArm->TargetArmLength, TargetZoom, DeltaSeconds, 8.f);
		return;
	}

	float Forward = ForwardInput;
	float Right = RightInput;

	// У края панели оставляем узкую зону прокрутки, чтобы курсор над кнопкой не уводил камеру
	// + перетаскивание карты с зажатым колесом мыши
	if (APlayerController* PC = Cast<APlayerController>(GetController()))
	{
		float MouseX = 0.f, MouseY = 0.f;
		int32 ViewX = 0, ViewY = 0;
		PC->GetViewportSize(ViewX, ViewY);
		static const bool bOffscreen = FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen"));
		const bool bMouse = !bOffscreen && PC->GetMousePosition(MouseX, MouseY)
			&& MouseX >= 0.f && MouseY >= 0.f && MouseX < ViewX && MouseY < ViewY;
		const bool bMid = bMouse && PC->IsInputKeyDown(EKeys::MiddleMouseButton);
		if (bMid)
		{
			if (bMidDrag)
			{
				// точка карты под курсором «прилипает» к курсору: сдвиг в пикселях -> сантиметры на уровне пола
				const FVector2D Delta(MouseX - MidLast.X, MouseY - MidLast.Y);
				const float CmPerPx = SpringArm->TargetArmLength * 1.15f / FMath::Max(1, ViewY);
				const FRotator YawR(0.f, GetActorRotation().Yaw, 0.f);
				const FVector Fw = FRotationMatrix(YawR).GetUnitAxis(EAxis::X);
				const FVector Rt = FRotationMatrix(YawR).GetUnitAxis(EAxis::Y);
				FVector L = GetActorLocation() - Rt * Delta.X * CmPerPx + Fw * Delta.Y * CmPerPx;
				L.X = FMath::Clamp(L.X, BoundsMin.X, BoundsMax.X);
				L.Y = FMath::Clamp(L.Y, BoundsMin.Y, BoundsMax.Y);
				SetActorLocation(L);
			}
			MidLast = FVector2D(MouseX, MouseY);
		}
		bMidDrag = bMid;
		// на самопроверке (-twshot/-twstoryshot) мышь пользователя может лежать в углу экрана — край не крутит камеру
		static const bool bShotRun = FParse::Param(FCommandLine::Get(), TEXT("twshot")) || FParse::Param(FCommandLine::Get(), TEXT("twstoryshot"))
			|| FParse::Param(FCommandLine::Get(), TEXT("twbench"));
		if (bMouse && !bMid && !bShotRun)
		{
			const ATWHUD* Hud = Cast<ATWHUD>(PC->GetHUD());
			const bool bOverUI = Hud && Hud->IsOverUI(FVector2D(MouseX, MouseY));
			const float M = FMath::Max(EdgeScrollMargin, 0.07f * FMath::Min(ViewX, ViewY));
			const float Rim = 6.f;    // у самой кромки — всегда, даже над панелью
			auto Ramp = [M](float D) { return FMath::Lerp(1.f, 0.3f, FMath::Clamp(D / M, 0.f, 1.f)); };
			auto Zone = [&](float D) { return D <= Rim || (D <= M && !bOverUI); };
			if (Zone(MouseX))                Right -= Ramp(MouseX);
			if (Zone(ViewX - MouseX))        Right += Ramp(ViewX - MouseX);
			if (Zone(MouseY))                Forward += Ramp(MouseY);
			if (Zone(ViewY - MouseY))        Forward -= Ramp(ViewY - MouseY);
		}
	}

	// WASD/стрелки напрямую (работает и при русской раскладке), Shift — быстрее
	float Boost = 1.f;
#if PLATFORM_WINDOWS
	if (FApp::HasFocus())
	{
		auto Down = [](int Vk) { return (::GetAsyncKeyState(Vk) & 0x8000) != 0; };
		if (Down('W') || Down(VK_UP))    Forward += 1.f;
		if (Down('S') || Down(VK_DOWN))  Forward -= 1.f;
		if (Down('D') || Down(VK_RIGHT)) Right += 1.f;
		if (Down('A') || Down(VK_LEFT))  Right -= 1.f;
		if (Down('E')) RotateInput = FMath::Max(RotateInput, 1.f);
		if (Down('Q')) RotateInput = FMath::Min(RotateInput, -1.f);
		if (Down(VK_SHIFT)) Boost = 2.f;
	}
#endif
	Forward = FMath::Clamp(Forward, -1.f, 1.f);
	Right = FMath::Clamp(Right, -1.f, 1.f);

	const FRotator YawRotation(0.f, GetActorRotation().Yaw, 0.f);
	const FVector ForwardDir = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::X);
	const FVector RightDir = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::Y);

	// Чем дальше камера, тем быстрее движение
	const float SpeedScale = SpringArm->TargetArmLength / 2800.f;
	FVector NewLocation = GetActorLocation() + (ForwardDir * Forward + RightDir * Right) * PanSpeed * SpeedScale * Boost * DeltaSeconds;
	NewLocation.X = FMath::Clamp(NewLocation.X, BoundsMin.X, BoundsMax.X);
	NewLocation.Y = FMath::Clamp(NewLocation.Y, BoundsMin.Y, BoundsMax.Y);
	SetActorLocation(NewLocation);

	if (!FMath::IsNearlyZero(RotateInput))
	{
		AddActorWorldRotation(FRotator(0.f, RotateInput * RotateSpeed * DeltaSeconds, 0.f));
	}

	SpringArm->TargetArmLength = FMath::FInterpTo(SpringArm->TargetArmLength, TargetZoom, DeltaSeconds, 8.f);
}

void ATWCameraPawn::FocusOn(const FVector& WorldLocation)
{
	FVector L = GetActorLocation();
	L.X = FMath::Clamp(WorldLocation.X, BoundsMin.X, BoundsMax.X);
	L.Y = FMath::Clamp(WorldLocation.Y, BoundsMin.Y, BoundsMax.Y);
	SetActorLocation(L);
}

void ATWCameraPawn::SetStoryPitch(float Pitch)
{
	SpringArm->SetRelativeRotation(FRotator(FMath::Clamp(Pitch,-68.f,-33.f),0,0));
}

void ATWCameraPawn::SetStoryFraming(float FocusHeightCm, bool bCut)
{
	SpringArm->TargetOffset.Z = FocusHeightCm;
	SpringArm->bEnableCameraLag = !bCut;
	if (bCut)
	{
		SpringArm->TargetArmLength = TargetZoom;
	}
}
