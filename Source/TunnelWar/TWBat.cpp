#include "TWBat.h"
#include "TWGameMode.h"
#include "TWDigGrid.h"
#include "TWMeshBuilder.h"
#include "ProceduralMeshComponent.h"
#include "Engine/World.h"

namespace
{
	const FLinearColor BatFur(0.012f, 0.010f, 0.011f);
	const FLinearColor BatSkin(0.026f, 0.018f, 0.018f);

	/** Перепонка крыла вдоль +Y (Side = 1) или -Y (Side = -1), с двух сторон. */
	void BuildWing(UProceduralMeshComponent* Mesh, float Side)
	{
		FTWMeshBuilder B;
		B.SetBakeLighting(false);
		const FVector Root0(7.f, 0.f, 0.f), Root1(-7.f, 0.f, 0.f);
		const FVector Elbow(4.f, 18.f * Side, 2.f), Tip(-2.f, 38.f * Side, 0.f);
		const FVector Back0(-9.f, 14.f * Side, 0.f), Back1(-12.f, 28.f * Side, 0.f);
		for (int32 Face = 0; Face < 2; ++Face)
		{
			const FVector Hint = Face == 0 ? FVector::UpVector : -FVector::UpVector;
			B.AddQuad(Root0, Elbow, Back0, Root1, BatSkin, Hint);
			B.AddQuad(Elbow, Tip, Back1, Back0, BatSkin, Hint);
		}
		B.AddPrism(FVector(0, 0, 0), Elbow, 1.4f, 1.f, 4, BatFur);   // «кость» крыла
		B.AddPrism(Elbow, Tip, 1.f, 0.4f, 4, BatFur);
		B.ApplyTo(Mesh, false);
	}
}

ATWBat::ATWBat()
{
	PrimaryActorTick.bCanEverTick = true;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	auto MakeMesh = [this](const TCHAR* Name)
	{
		UProceduralMeshComponent* M = CreateDefaultSubobject<UProceduralMeshComponent>(Name);
		M->SetupAttachment(Root);
		M->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		M->SetCastShadow(false);
		M->SetGenerateOverlapEvents(false);
		return M;
	};
	BodyMesh = MakeMesh(TEXT("Body"));
	WingL = MakeMesh(TEXT("WingL"));
	WingR = MakeMesh(TEXT("WingR"));
}

void ATWBat::InitBat(const FVector& InHome, float InPhase)
{
	Home = InHome;
	T = InPhase;
	FlapPhase = InPhase * 3.f;
	Speed = FMath::FRandRange(0.7f, 1.15f) * (FMath::RandBool() ? 1.f : -1.f);
	RadiusX = FMath::FRandRange(220.f, 420.f);
	RadiusY = FMath::FRandRange(140.f, 300.f);
	SetActorScale3D(FVector(FMath::FRandRange(0.75f, 1.0f)));

	{
		FTWMeshBuilder B;
		B.SetBakeLighting(false);
		B.AddPrism(FVector(-9.f, 0, 0), FVector(8.f, 0, 0), 4.5f, 3.5f, 6, BatFur);        // тело
		B.AddPrism(FVector(8.f, 0, 0), FVector(14.f, 0, 1.f), 3.5f, 1.5f, 6, BatFur);       // морда
		B.AddPrism(FVector(10.f, 2.f, 2.f), FVector(11.f, 3.5f, 7.f), 1.2f, 0.f, 3, BatSkin); // уши
		B.AddPrism(FVector(10.f, -2.f, 2.f), FVector(11.f, -3.5f, 7.f), 1.2f, 0.f, 3, BatSkin);
		B.ApplyTo(BodyMesh, false);
	}
	BuildWing(WingL, 1.f);
	BuildWing(WingR, -1.f);

	LastPos = OrbitPoint(T);
	SetActorLocation(LastPos);
}

FVector ATWBat::OrbitPoint(float Time) const
{
	// петля-восьмёрка вокруг фонаря, высота «дышит»
	return Home + FVector(FMath::Cos(Time) * RadiusX, FMath::Sin(Time) * FMath::Cos(Time * 0.5f) * RadiusY, FMath::Sin(Time * 1.7f) * 45.f);
}

bool ATWBat::Scare(const FVector& NoiseLocation, float Radius)
{
	if (FVector::DistSquared2D(NoiseLocation, GetActorLocation()) > Radius * Radius)
	{
		return false;
	}
	if (Scared <= 0.5f)
	{
		FVector Away = (GetActorLocation() - NoiseLocation).GetSafeNormal2D();
		if (Away.IsNearlyZero())
		{
			Away = FVector(FMath::FRandRange(-1.f, 1.f), FMath::FRandRange(-1.f, 1.f), 0.f).GetSafeNormal();
		}
		ScatterDir = (Away.RotateAngleAxis(FMath::FRandRange(-40.f, 40.f), FVector::UpVector) + FVector(0, 0, 0.25f)).GetSafeNormal();
		Scared = ScareTime;
		return true;
	}
	return false;
}

void ATWBat::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	const bool bPanic = Scared > 0.f;
	T += DeltaSeconds * Speed * (bPanic ? 2.2f : 1.f);
	FVector Pos = OrbitPoint(T);
	if (bPanic)
	{
		Scared = FMath::Max(0.f, Scared - DeltaSeconds);
		const float K = FMath::Sin(PI * (1.f - Scared / ScareTime));   // улетела и вернулась
		Pos += ScatterDir * 950.f * K;
	}

	// направление полёта — по скорости
	const FVector Vel = Pos - LastPos;
	LastPos = Pos;
	FRotator Rot = GetActorRotation();
	if (Vel.SizeSquared2D() > 0.01f)
	{
		Rot.Yaw = FMath::RadiansToDegrees(FMath::Atan2(Vel.Y, Vel.X));
		Rot.Pitch = FMath::Clamp(FMath::RadiansToDegrees(FMath::Atan2(Vel.Z, Vel.Size2D())), -30.f, 30.f);
	}
	SetActorLocationAndRotation(Pos, Rot);

	// взмахи крыльев (в панике чаще)
	FlapPhase += DeltaSeconds * (bPanic ? 26.f : 15.f);
	const float Roll = FMath::Sin(FlapPhase) * 55.f;
	WingL->SetRelativeRotation(FRotator(0.f, 0.f, -Roll));
	WingR->SetRelativeRotation(FRotator(0.f, 0.f, Roll));

	// туман войны: летучую мышь видно только там, где видят свои
	FogCheck -= DeltaSeconds;
	if (FogCheck <= 0.f)
	{
		FogCheck = 0.25f;
		if (ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>())
		{
			ATWDigGrid* Grid = GM->EnsureGrid();
			const bool bVisible = !Grid || GM->IsCellVisibleToPlayer(Grid->WorldToCell(Pos));
			SetActorHiddenInGame(!bVisible);
		}
	}
}
