#include "TWGasCloud.h"
#include "TWGameMode.h"
#include "TWDigGrid.h"
#include "ProceduralMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Components/AudioComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundAttenuation.h"
#include "Engine/World.h"

ATWGasCloud::ATWGasCloud()
{
	PrimaryActorTick.bCanEverTick = true;
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);
	Mesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Layers"));
	Mesh->SetupAttachment(Root);
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->SetCastShadow(false);
	Mesh->SetGenerateOverlapEvents(false);
	Mesh->bUseAsyncCooking = false;
}

void ATWGasCloud::InitCloud(float InTargetRadius, float InLife, float InSeed)
{
	TargetRadius = InTargetRadius;
	Life = InLife;
	Rng.Initialize(static_cast<int32>(InSeed * 1000.f));
	Drift = FVector(Rng.FRandRange(-1.f, 1.f), Rng.FRandRange(-1.f, 1.f), 0.f).GetSafeNormal() * Rng.FRandRange(10.f, 22.f);

	// клубы: много небольших пятен в три яруса — у земли плотные, выше редкие; вместе — неровное клубящееся облако
	struct FTier { int32 Count; float Z0, Z1, S0, S1, R, A; };
	const FTier Tiers[] = { { 7, 8.f, 40.f, 0.42f, 0.62f, 0.58f, 0.62f }, { 6, 50.f, 115.f, 0.38f, 0.55f, 0.5f, 0.42f },
		{ 4, 125.f, 210.f, 0.32f, 0.48f, 0.42f, 0.22f } };
	for (const FTier& Tr : Tiers)
	{
		for (int32 i = 0; i < Tr.Count; ++i)
		{
			FLayer L;
			L.Z = Rng.FRandRange(Tr.Z0, Tr.Z1);
			L.Size = Rng.FRandRange(Tr.S0, Tr.S1);
			L.Alpha = Tr.A * Rng.FRandRange(0.8f, 1.1f);
			L.Spin = Rng.FRandRange(3.f, 10.f) * (Rng.FRand() < 0.5f ? -1.f : 1.f);
			L.Angle = Rng.FRandRange(0.f, 360.f);
			const float A = Rng.FRandRange(0.f, 2.f * PI), Rr = Tr.R * FMath::Sqrt(Rng.FRand());
			L.Offset = FVector2D(FMath::Cos(A), FMath::Sin(A)) * Rr;
			const float G = Rng.FRandRange(0.8f, 1.2f);
			L.Tint = FLinearColor(G * Rng.FRandRange(0.95f, 1.1f), G, G * Rng.FRandRange(0.75f, 0.95f), 1.f);
			Layers.Add(L);
		}
	}
	// пара «языков», выползающих в стороны
	for (int32 i = 0; i < 4; ++i)
	{
		FLayer L;
		L.Z = Rng.FRandRange(15.f, 60.f);
		L.Size = Rng.FRandRange(0.35f, 0.5f);
		L.Alpha = 0.45f;
		L.Spin = Rng.FRandRange(-14.f, 14.f);
		L.Angle = Rng.FRandRange(0.f, 360.f);
		const float A = Rng.FRandRange(0.f, 2.f * PI);
		L.Offset = FVector2D(FMath::Cos(A), FMath::Sin(A)) * Rng.FRandRange(0.7f, 0.95f);
		L.Tint = FLinearColor::White;
		Layers.Add(L);
	}

	if (UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/TunnelWar/Materials/M_TWGas.M_TWGas"), nullptr, LOAD_NoWarn | LOAD_Quiet))
	{
		Mat = UMaterialInstanceDynamic::Create(Base, this);
		// болезненный жёлто-зелёный, ближе к хлору, чем к «кислотному»
		Mat->SetVectorParameterValue(TEXT("GasColor"), FLinearColor(0.19f, 0.22f, 0.065f));
		Mat->SetScalarParameterValue(TEXT("Density"), 0.95f);
	}
	BuildMesh(true);
	if (Mat)
	{
		Mesh->SetMaterial(0, Mat);
	}

	// шипение газа из трещин (тише по краю облака)
	if (USoundBase* S = LoadObject<USoundBase>(nullptr, TEXT("/Game/TunnelWar/Audio/S_GasHiss.S_GasHiss"), nullptr, LOAD_NoWarn | LOAD_Quiet))
	{
		USoundAttenuation* Att = NewObject<USoundAttenuation>(this);
		Att->Attenuation.bAttenuate = true;
		Att->Attenuation.bSpatialize = true;
		Att->Attenuation.AttenuationShape = EAttenuationShape::Sphere;
		Att->Attenuation.AttenuationShapeExtents = FVector(900.f, 0.f, 0.f);
		Att->Attenuation.FalloffDistance = 3500.f;
		Hiss = UGameplayStatics::SpawnSoundAttached(S, Root, NAME_None, FVector(0, 0, 60), EAttachLocation::KeepRelativeOffset, true,
			0.01f, 1.f, 0.f, Att);
	}
}

void ATWGasCloud::BuildMesh(bool bCreate)
{
	TArray<FVector> V; TArray<int32> Tri; TArray<FVector> N; TArray<FVector2D> UV; TArray<FLinearColor> C; TArray<FProcMeshTangent> T;
	V.Reserve(Layers.Num() * 4);
	for (const FLayer& L : Layers)
	{
		const float H = L.Size * Radius;
		const FVector Ctr(L.Offset.X * Radius, L.Offset.Y * Radius, L.Z);
		const float A = FMath::DegreesToRadians(L.Angle);
		const FVector Ax(FMath::Cos(A), FMath::Sin(A), 0.f), Ay(-FMath::Sin(A), FMath::Cos(A), 0.f);
		const int32 B = V.Num();
		V.Add(Ctr + (-Ax - Ay) * H); V.Add(Ctr + (Ax - Ay) * H); V.Add(Ctr + (Ax + Ay) * H); V.Add(Ctr + (-Ax + Ay) * H);
		UV.Add(FVector2D(0, 0)); UV.Add(FVector2D(1, 0)); UV.Add(FVector2D(1, 1)); UV.Add(FVector2D(0, 1));
		const FLinearColor Col(L.Tint.R, L.Tint.G, L.Tint.B, L.Alpha * Strength);
		for (int32 k = 0; k < 4; ++k)
		{
			N.Add(FVector::UpVector);
			C.Add(Col);
			T.Add(FProcMeshTangent(Ax, false));
		}
		Tri.Append({ B, B + 2, B + 1, B, B + 3, B + 2 });
	}
	if (bCreate)
	{
		Mesh->CreateMeshSection_LinearColor(0, V, Tri, N, UV, C, T, false);
	}
	else
	{
		Mesh->UpdateMeshSection_LinearColor(0, V, N, UV, C, T);
	}
}

float ATWGasCloud::StrengthAt(const FVector& Location) const
{
	const float D = FVector::Dist2D(Location, GetActorLocation());
	if (D >= Radius || Strength <= 0.01f)
	{
		return 0.f;
	}
	const float K = 1.f - D / Radius;
	return Strength * FMath::Clamp(K * 1.6f, 0.f, 1.f);   // у края слабее, ближе к центру — полная сила
}

void ATWGasCloud::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	Age += DeltaSeconds;

	// рост, жизнь, рассеивание
	const float Grow = FMath::Clamp(Age / GrowTime, 0.f, 1.f);
	const float Fade = FMath::Clamp((Life - Age) / FadeTime, 0.f, 1.f);
	Radius = FMath::Lerp(80.f, TargetRadius, 1.f - FMath::Square(1.f - Grow)) * (1.f + 0.15f * (1.f - Fade));
	Strength = FMath::Min(FMath::Clamp(Age / 3.f, 0.f, 1.f), Fade);

	// ползёт по штольне: если впереди скала — поворачивает
	ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>();
	ATWDigGrid* Grid = GM ? GM->EnsureGrid() : nullptr;
	DriftTimer -= DeltaSeconds;
	if (Grid)
	{
		const FVector Next = GetActorLocation() + Drift * DeltaSeconds;
		const FVector Probe = GetActorLocation() + Drift.GetSafeNormal() * 160.f;
		if (DriftTimer <= 0.f || !Grid->IsOpen(Grid->WorldToCell(Probe)))
		{
			DriftTimer = Rng.FRandRange(6.f, 12.f);
			for (int32 Try = 0; Try < 8; ++Try)
			{
				const FVector D = Drift.GetSafeNormal().RotateAngleAxis(Rng.FRandRange(-120.f, 120.f), FVector::UpVector);
				if (Grid->IsOpen(Grid->WorldToCell(GetActorLocation() + D * 160.f)))
				{
					Drift = D * Rng.FRandRange(10.f, 22.f);
					break;
				}
			}
		}
		else if (Grid->IsOpen(Grid->WorldToCell(Next)))
		{
			SetActorLocation(Next);
		}
	}

	for (FLayer& L : Layers)
	{
		L.Angle += L.Spin * DeltaSeconds;
	}
	BuildMesh(false);
	if (Hiss)
	{
		Hiss->SetVolumeMultiplier(0.6f * Strength + 0.01f);
	}

	// туман войны
	FogCheck -= DeltaSeconds;
	if (FogCheck <= 0.f && GM && Grid)
	{
		FogCheck = 0.3f;
		const bool bSee = GM->IsCellVisibleToPlayer(Grid->WorldToCell(GetActorLocation()));
		if (bSee != bVisible)
		{
			bVisible = bSee;
			Mesh->SetVisibility(bSee);
		}
	}
}
