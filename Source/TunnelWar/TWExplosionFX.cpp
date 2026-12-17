#include "TWExplosionFX.h"
#include "TWGameMode.h"
#include "TWDigGrid.h"
#include "TWMeshBuilder.h"
#include "ProceduralMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/DecalComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"

ATWExplosionFX::ATWExplosionFX()
{
	PrimaryActorTick.bCanEverTick = true;
	Mesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Mesh"));
	SetRootComponent(Mesh);
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->SetCastShadow(false);
	Light = CreateDefaultSubobject<UPointLightComponent>(TEXT("Light"));
	Light->SetupAttachment(Mesh);
	Light->SetRelativeLocation(FVector(0, 0, 120));
	Light->SetMobility(EComponentMobility::Movable);
	Light->SetCastShadows(false);
	Light->SetIntensityUnits(ELightUnits::Candelas);
	Light->SetIntensity(0.f);
	Light->SetLightColor(FLinearColor(1.f, 0.55f, 0.22f));
}

void ATWExplosionFX::Init(float InRadius, bool bBig, float InCeiling)
{
	Ceiling = InCeiling;
	Rng.Initialize(FMath::Rand());
	Light->SetAttenuationRadius(InRadius * 2.4f);
	LightPeak = bBig ? 260.f : 160.f;   // короткая тёплая вспышка, без засветки всего экрана
	// С115: в тяжёлом бою не больше 3 вспышек света разом (встроенная видеокарта: каждая лампа — проход освещения);
	// огонь, искры и дым у «лишних» взрывов остаются, гаснет только свет
	{
		static double LitAt[3] = { -100.0, -100.0, -100.0 };
		const double Now = FPlatformTime::Seconds();
		int32 Slot = -1;
		for (int32 k = 0; k < 3; ++k)
		{
			if (Now - LitAt[k] > 0.9)
			{
				Slot = k;
				break;
			}
		}
		if (Slot >= 0)
		{
			LitAt[Slot] = Now;
		}
		else
		{
			LightPeak = 0.f;
			Light->SetVisibility(false);
		}
	}

	SetupMaterials();
	Spawn(InRadius, bBig);
	Rebuild();
}

void ATWExplosionFX::SetupMaterials()
{
	auto LoadMat = [](const TCHAR* Path) { return LoadObject<UMaterialInterface>(nullptr, Path, nullptr, LOAD_NoWarn | LOAD_Quiet); };
	auto LoadTex = [](const TCHAR* Path) { return LoadObject<UTexture2D>(nullptr, Path, nullptr, LOAD_NoWarn | LOAD_Quiet); };
	UMaterialInterface* Add = LoadMat(TEXT("/Game/TunnelWar/Materials/M_TWFxAdd.M_TWFxAdd"));
	UMaterialInterface* Smk = LoadMat(TEXT("/Game/TunnelWar/Materials/M_TWFxSmoke.M_TWFxSmoke"));
	UMaterialInstanceDynamic* MFire = Add ? UMaterialInstanceDynamic::Create(Add, this) : nullptr;
	UMaterialInstanceDynamic* MSpark = Add ? UMaterialInstanceDynamic::Create(Add, this) : nullptr;
	UMaterialInstanceDynamic* MSmoke = Smk ? UMaterialInstanceDynamic::Create(Smk, this) : nullptr;
	if (MSpark)
	{
		if (UTexture2D* T = LoadTex(TEXT("/Game/TunnelWar/FX/T_FX_Spark.T_FX_Spark")))
		{
			MSpark->SetTextureParameterValue(TEXT("Tex"), T);
		}
		MSpark->SetScalarParameterValue(TEXT("Boost"), 4.f);
	}
	Mats = { MFire, MSpark, MSmoke };
}

void ATWExplosionFX::InitBurningTimber(float Duration, float Width, float Height, bool bFallen)
{
	BurnDuration = Duration;
	BurnWidth = Width;
	BurnHeight = Height;
	Ceiling = 460.f;
	Rng.Initialize(static_cast<int32>(HashCombine(GetTypeHash(GetActorLocation()),GetTypeHash(Width))));
	Light->SetAttenuationRadius(460.f);
	Light->SetRelativeLocation(FVector(-Width * .20f,18,Height * .67f));
	Light->SetLightColor(FLinearColor(1.f,.39f,.12f));
	SetupMaterials();
	if (UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/TunnelWar/FX/M_StructureFire.M_StructureFire")))
	{
		TimberFlame = UMaterialInstanceDynamic::Create(Material, this);
		BuildBurningTimber(Width, Height, bFallen);
		TimberFlame->SetScalarParameterValue(TEXT("Heat"), 0.f);
	}
	else if (Mats[0])
	{
		if (UTexture2D* Flame = LoadObject<UTexture2D>(nullptr,TEXT("/Game/TunnelWar/FX/T_FlameTongue.T_FlameTongue")))
		{
			Mats[0]->SetTextureParameterValue(TEXT("Tex"),Flame);
		}
		Mats[0]->SetScalarParameterValue(TEXT("Boost"), 1.05f);
	}
	EmitCombustion();
}

void ATWExplosionFX::BuildBurningTimber(float Width, float Height, bool bFallen)
{
	if (UMaterialInterface* SootMaterial = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/TunnelWar/Materials/M_TWScorch.M_TWScorch"), nullptr, LOAD_NoWarn | LOAD_Quiet))
	{
		UDecalComponent* SootDecal = NewObject<UDecalComponent>(this);
		SootDecal->SetupAttachment(Mesh);
		SootDecal->SetDecalMaterial(SootMaterial);
		SootDecal->DecalSize = FVector(15.f, Width * .64f, bFallen ? 81.f : 54.f);
		SootDecal->SetRelativeLocation(FVector(0,bFallen ? 29.f : 11.f,6.f));
		SootDecal->SetRelativeRotation(FRotator(-90.f,0,0));
		SootDecal->SetFadeScreenSize(0.f);
		SootDecal->RegisterComponent();
	}

	FTWMeshBuilder Char;
	Char.SetBakeLighting(FTWMeshBuilder::ShouldBakeLighting());
	const FLinearColor Ash(.044f,.031f,.023f), Soot(.019f,.013f,.011f), Split(.098f,.058f,.030f);
	const float HalfWidth = Width * .5f;
	for (int32 Index = 0; Index < 8; ++Index)
	{
		const float X = (Index / 7.f - .5f) * Width;
		const float Y = Rng.FRandRange(-18.f,18.f);
		const FVector Bottom(X,Y,8.f);
		const FVector Tip = bFallen
			? Bottom + FVector(Rng.FRandRange(-80.f,72.f),Rng.FRandRange(40.f,82.f),Rng.FRandRange(8.f,45.f))
			: Bottom + FVector(Rng.FRandRange(-10.f,24.f),-25.f,Rng.FRandRange(.54f,1.05f)*Height);
		const float Thickness = Rng.FRandRange(3.7f,8.6f);
		Char.AddPrism(Bottom,Tip,Thickness,Thickness * .78f,5,Index % 3 == 0 ? Split : Ash);
		Char.AddPrism(FMath::Lerp(Bottom,Tip,.55),Tip,Thickness * 1.06f,Thickness * .83f,5,Soot);
	}
	for (int32 Index = 0; Index < 17; ++Index)
	{
		const FVector Chip(Rng.FRandRange(-HalfWidth-14.f,HalfWidth+14.f),Rng.FRandRange(-21.f,bFallen ? 85.f : 32.f),4.f);
		Char.AddBox(Chip,FVector(Rng.FRandRange(3.f,12.f),Rng.FRandRange(2.f,6.f),Rng.FRandRange(1.2f,3.5f)),
			Index % 4 == 0 ? Split : Soot,.64f,FRotator(0,Rng.FRandRange(0.f,180.f),0));
	}
	Char.ApplyToSection(Mesh, 4, false, FTWMeshBuilder::GetVertexColorMaterial());

	TArray<FVector> Points, Normals;
	TArray<int32> Triangles;
	TArray<FVector2D> UVs;
	TArray<FLinearColor> Seeds;
	for (int32 Index = 0; Index < 7; ++Index)
	{
		const FVector Foot((Index / 6.f - .5f) * Width,Rng.FRandRange(-18.f,26.f),bFallen ? 12.f : Rng.FRandRange(4.f,34.f));
		const float Angle = FMath::DegreesToRadians(Index % 2 == 0 ? 28.f : -38.f);
		const FVector Along(FMath::Cos(Angle),FMath::Sin(Angle),0);
		const FVector Radius = Along * Rng.FRandRange(Width*.16f,Width*.25f);
		const FVector Top = Foot + FVector(Rng.FRandRange(-23.f,18.f),Rng.FRandRange(-6.f,17.f),Rng.FRandRange(.61f,1.27f)*Height);
		const FLinearColor Seed(Rng.FRand(),0,0,1);
		const FVector Normal = FVector::CrossProduct(Along,FVector::UpVector);
		const int32 I = Points.Num();
		Points.Append({Foot-Radius,Foot+Radius,Top+Radius*.7f,Top-Radius*.7f});
		UVs.Append({{0,1},{1,1},{1,0},{0,0}});
		Normals.Append({Normal,Normal,Normal,Normal});
		Seeds.Append({Seed,Seed,Seed,Seed});
		Triangles.Append({I,I+1,I+2,I,I+2,I+3});
	}
	Mesh->CreateMeshSection_LinearColor(5,Points,Triangles,Normals,UVs,Seeds,TArray<FProcMeshTangent>(),false);
	Mesh->SetMaterial(5, TimberFlame);
}

void ATWExplosionFX::EmitCombustion()
{
	FPart Flame;
	Flame.Pos = FVector(Rng.FRandRange(-BurnWidth*.45f,BurnWidth*.45f),Rng.FRandRange(-15.f,21.f),12.f);
	Flame.Vel = FVector(10.f + 17.f*FMath::Sin(Age*4.1f), Rng.FRandRange(-9.f,9.f),Rng.FRandRange(48.f,84.f));
	Flame.Lift = 46.f;
	Flame.Size = Rng.FRandRange(16.f,29.f);
	Flame.Life = Rng.FRandRange(.68f,1.3f);
	Flame.Rot = Rng.FRandRange(-10.f,10.f);
	if (!TimberFlame) { Parts.Add(Flame); }
	if (Rng.FRand() < .36f)
	{
		FPart Plume = Flame;
		Plume.Kind = Smoke;
		Plume.Pos.Z += BurnHeight * .69f;
		Plume.Vel = FVector(Rng.FRandRange(25.f,52.f),Rng.FRandRange(-12.f,12.f),Rng.FRandRange(52.f,81.f));
		Plume.Size = Rng.FRandRange(32.f,55.f);
		Plume.Grow = 1.09f;
		Plume.Life = Rng.FRandRange(2.4f,3.4f);
		Plume.RotSpeed = Rng.FRandRange(-20.f,20.f);
		Plume.Color.A = .60f;
		Parts.Add(Plume);
	}
	if (Rng.FRand() < .12f)
	{
		FPart Ember = Flame;
		Ember.Kind = Spark;
		Ember.Size = .7f;
		Ember.Life = Rng.FRandRange(.29f,.64f);
		Ember.Vel.Z *= 1.65f;
		Parts.Add(Ember);
	}
}

void ATWExplosionFX::Spawn(float R, bool bBig)
{
	const float S = R / 380.f * (bBig ? 1.2f : 1.f);
	auto RandDir = [&](float ZMin, float ZMax)
	{
		const float A = Rng.FRandRange(0.f, 2.f * PI);
		const float Z = Rng.FRandRange(ZMin, ZMax);
		const float H = FMath::Sqrt(FMath::Max(0.f, 1.f - Z * Z));
		return FVector(FMath::Cos(A) * H, FMath::Sin(A) * H, Z);
	};
	// вспышка
	{
		FPart P; P.Kind = Flash; P.Pos = FVector(0, 0, 70); P.Size = 150.f * S; P.Grow = 1.4f; P.Life = 0.13f;
		P.Color = FLinearColor(1.f, 0.95f, 0.8f, 1.f);
		Parts.Add(P);
	}
	// огненные клубы
	for (int32 i = 0, N = bBig ? 22 : 13; i < N; ++i)
	{
		FPart P; P.Kind = Fire;
		const FVector D = RandDir(0.15f, 0.95f);
		P.Pos = D * 25.f + FVector(0, 0, 35.f);
		P.Vel = D * Rng.FRandRange(260.f, 540.f) * S;
		P.Size = Rng.FRandRange(40.f, 66.f) * S; P.Grow = 1.3f;
		P.Life = Rng.FRandRange(0.35f, 0.7f) * (bBig ? 1.4f : 1.f);
		P.Delay = Rng.FRandRange(0.f, 0.06f);
		P.Drag = 4.5f; P.Lift = 160.f;
		P.Rot = Rng.FRandRange(0.f, 360.f); P.RotSpeed = Rng.FRandRange(-120.f, 120.f);
		Parts.Add(P);
	}
	// искры
	for (int32 i = 0; i < 24; ++i)
	{
		FPart P; P.Kind = Spark;
		const FVector D = RandDir(0.1f, 0.85f);
		P.Pos = FVector(0, 0, 30.f);
		P.Vel = D * Rng.FRandRange(700.f, 1350.f) * S;
		P.Size = 3.5f; P.Life = Rng.FRandRange(0.3f, 0.75f);
		P.Gravity = 980.f; P.Drag = 0.6f;
		Parts.Add(P);
	}
	// обломки породы
	for (int32 i = 0, N = bBig ? 14 : 9; i < N; ++i)
	{
		FPart P; P.Kind = Debris;
		const FVector D = RandDir(0.35f, 0.95f);
		P.Pos = D * 15.f + FVector(0, 0, 15.f);
		P.Vel = D * Rng.FRandRange(320.f, 720.f) * S;
		P.Size = Rng.FRandRange(2.5f, 5.5f); P.Life = Rng.FRandRange(3.0f, 4.5f);
		P.Gravity = 980.f; P.Drag = 0.3f;
		P.Rot = Rng.FRandRange(0.f, 360.f); P.RotSpeed = Rng.FRandRange(-700.f, 700.f);
		const float G = Rng.FRandRange(0.06f, 0.13f);
		P.Color = (i % 4 == 0) ? FLinearColor(0.16f, 0.09f, 0.05f) : FLinearColor(G, G * 0.93f, G * 0.85f);
		Parts.Add(P);
	}
	// ударная волна пыли по полу
	for (int32 i = 0; i < 16; ++i)
	{
		FPart P; P.Kind = Dust;
		const float A = 2.f * PI * i / 16 + Rng.FRandRange(-0.15f, 0.15f);
		const FVector D(FMath::Cos(A), FMath::Sin(A), 0.f);
		P.Pos = D * 30.f + FVector(0, 0, 22.f);
		P.Vel = D * Rng.FRandRange(520.f, 760.f) * S + FVector(0, 0, 30.f);
		P.Size = 42.f * S; P.Grow = 2.4f; P.Life = Rng.FRandRange(1.0f, 1.6f);
		P.Drag = 3.4f;
		P.Rot = Rng.FRandRange(0.f, 360.f); P.RotSpeed = Rng.FRandRange(-40.f, 40.f);
		P.Color = FLinearColor(0.52f, 0.45f, 0.36f, 0.55f);
		Parts.Add(P);
	}
	// тяжёлый дым — поднимается и расползается под сводом
	for (int32 i = 0, N = bBig ? 22 : 14; i < N; ++i)
	{
		FPart P; P.Kind = Smoke;
		P.Pos = FVector(Rng.FRandRange(-60.f, 60.f), Rng.FRandRange(-60.f, 60.f), Rng.FRandRange(45.f, 120.f));
		P.Vel = FVector(Rng.FRandRange(-90.f, 90.f), Rng.FRandRange(-90.f, 90.f), Rng.FRandRange(70.f, 160.f));
		P.Size = Rng.FRandRange(55.f, 90.f) * S; P.Grow = 2.0f;
		P.Life = Rng.FRandRange(2.6f, 4.4f) * (bBig ? 1.3f : 1.f);
		P.Delay = Rng.FRandRange(0.04f, 0.3f);
		P.Drag = 0.9f; P.Lift = 18.f;
		P.Rot = Rng.FRandRange(0.f, 360.f); P.RotSpeed = Rng.FRandRange(-25.f, 25.f);
		P.Color = FLinearColor(0.1f, 0.09f, 0.085f, 0.78f);
		Parts.Add(P);
	}
	// пыль, сыплющаяся со свода
	for (int32 i = 0; i < 5; ++i)
	{
		FPart P; P.Kind = Dust;
		P.Pos = FVector(Rng.FRandRange(-220.f, 220.f), Rng.FRandRange(-220.f, 220.f), Ceiling - 30.f);
		P.Vel = FVector(0, 0, -Rng.FRandRange(60.f, 120.f));
		P.Size = Rng.FRandRange(25.f, 40.f); P.Grow = 2.0f; P.Life = Rng.FRandRange(2.0f, 3.0f);
		P.Delay = Rng.FRandRange(0.15f, 0.6f);
		P.Color = FLinearColor(0.6f, 0.55f, 0.46f, 0.4f);
		Parts.Add(P);
	}
}

void ATWExplosionFX::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const float Dt = FMath::Min(DeltaSeconds, 0.05f);
	Age += Dt;

	// свет: мгновенная вспышка, быстро гаснет, чуть мерцает
	const float L = Age < 0.04f ? Age / 0.04f : FMath::Exp(-(Age - 0.04f) * 7.f);
	if (BurnDuration > 0.f)
	{
		if (Age < BurnDuration)
		{
			EmissionClock -= Dt;
			if (EmissionClock <= 0.f)
			{
				EmitCombustion();
				EmissionClock += Rng.FRandRange(.066f,.098f);
			}
		}
		const float Heat = FMath::SmoothStep(0.f,.62f,Age) * FMath::SmoothStep(0.f,.6f,BurnDuration+.5f-Age);
		if (TimberFlame) { TimberFlame->SetScalarParameterValue(TEXT("Heat"), Heat * .70f); }
		Light->SetIntensity(Heat*(13.f+2.6f*FMath::Sin(Age*9.3f)+1.15f*FMath::Sin(Age*17.1f)));
	}
	else
	{
		Light->SetIntensity((Age < 0.9f && !bWarmup) ? LightPeak * L * (0.85f + 0.15f * FMath::Sin(Age * 63.f)) : 0.f);
	}
	if (BurnDuration <= 0.f && Age >= 0.9f && Light->IsVisible())
	{
		Light->SetVisibility(false);   // С115: погасшая лампа больше не участвует в освещении (дым и обломки живут ещё секунды)
	}
	if (bWarmup && Age > 2.5f)
	{
		Destroy();
		return;
	}

	// туман войны: в невидимой клетке взрыв только слышно
	if (!bWarmup && (!bVisibleChecked || FMath::Fmod(Age, 0.3f) < Dt))
	{
		bVisibleChecked = true;
		if (ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>())
		{
			if (ATWDigGrid* G = GM->EnsureGrid())
			{
				SetActorHiddenInGame(!GM->IsCellVisibleToPlayer(G->WorldToCell(GetActorLocation())));
			}
		}
	}

	for (FPart& P : Parts)
	{
		if (P.Delay > 0.f)
		{
			P.Delay -= Dt;
			continue;
		}
		P.Age += Dt;
		P.Vel *= FMath::Exp(-P.Drag * Dt);
		P.Vel.Z += (P.Lift - P.Gravity) * Dt;
		P.Pos += P.Vel * Dt;
		P.Rot += P.RotSpeed * Dt;
		if (P.Kind == Debris || P.Kind == Spark)
		{
			if (P.Pos.Z < 3.f)
			{
				P.Pos.Z = 3.f;
				if (P.Kind == Spark)
				{
					P.Age = FMath::Max(P.Age, P.Life * 0.85f);   // искра гаснет на полу
				}
				P.Vel.Z = FMath::Abs(P.Vel.Z) * 0.3f;
				P.Vel.X *= 0.45f; P.Vel.Y *= 0.45f;
				P.RotSpeed *= 0.4f;
				if (P.Vel.Z < 40.f)
				{
					P.Vel = FVector::ZeroVector;
					P.RotSpeed = 0.f;
					P.Gravity = 0.f;
				}
			}
			if (P.Pos.Z > Ceiling - 10.f && P.Vel.Z > 0.f)
			{
				P.Vel.Z = -P.Vel.Z * 0.3f;
			}
		}
		else if (P.Kind == Smoke || P.Kind == Fire)
		{
			// под сводом дым растекается
			const float Top = Ceiling - P.Size * 0.35f;
			if (P.Pos.Z > Top)
			{
				P.Pos.Z = Top;
				const FVector Flat(P.Pos.X, P.Pos.Y, 0.f);
				P.Vel = Flat.GetSafeNormal() * FMath::Max(40.f, FVector(P.Vel.X, P.Vel.Y, 0.f).Size());
			}
		}
	}
	Parts.RemoveAll([](const FPart& P) { return P.Age >= P.Life; });
	if (Parts.Num() == 0 && Age > FMath::Max(1.f, BurnDuration + .5f))
	{
		Destroy();
		return;
	}
	if (!IsHidden())
	{
		Rebuild();
	}
}

void ATWExplosionFX::Rebuild()
{
	APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (!PC || !PC->PlayerCameraManager)
	{
		return;
	}
	const FVector CamLoc = GetActorTransform().InverseTransformPosition(PC->PlayerCameraManager->GetCameraLocation());
	const FQuat CamQ = GetActorQuat().Inverse() * PC->PlayerCameraManager->GetCameraRotation().Quaternion();
	const FVector CR = CamQ.GetRightVector(), CU = CamQ.GetUpVector(), CF = CamQ.GetForwardVector();

	struct FSec
	{
		TArray<FVector> V; TArray<int32> T; TArray<FVector> N; TArray<FVector2D> UV; TArray<FLinearColor> C;
		void Quad(const FVector& A, const FVector& B, const FVector& Cc, const FVector& D, const FLinearColor& Col, const FVector& Nrm)
		{
			const int32 I = V.Num();
			V.Append({ A, B, Cc, D });
			UV.Append({ FVector2D(0, 1), FVector2D(1, 1), FVector2D(1, 0), FVector2D(0, 0) });
			N.Append({ Nrm, Nrm, Nrm, Nrm });
			C.Append({ Col, Col, Col, Col });
			T.Append({ I, I + 1, I + 2, I, I + 2, I + 3 });
		}
	};
	FSec Sec[3];
	FTWMeshBuilder Deb;
	Deb.SetBakeLighting(FTWMeshBuilder::ShouldBakeLighting());

	// дым — от дальних к ближним (полупрозрачное без сортировки рябит)
	TArray<const FPart*> Order;
	for (const FPart& P : Parts)
	{
		if (P.Delay <= 0.f)
		{
			Order.Add(&P);
		}
	}
	Order.Sort([&](const FPart& A, const FPart& B) { return FVector::DistSquared(A.Pos, CamLoc) > FVector::DistSquared(B.Pos, CamLoc); });

	for (const FPart* PP : Order)
	{
		const FPart& P = *PP;
		const float K = FMath::Clamp(P.Age / FMath::Max(0.01f, P.Life), 0.f, 1.f);
		switch (P.Kind)
		{
		case Flash:
		case Fire:
		case Smoke:
		case Dust:
		{
			float S = P.Size;
			FLinearColor Col = P.Color;
			int32 Si = 0;
			if (P.Kind == Flash)
			{
				S = P.Size * (1.f + P.Grow * K);
				Col.A = 1.f - K;
			}
			else if (P.Kind == Fire)
			{
				S = P.Size * (0.55f + P.Grow * FMath::Sqrt(K));
				const FLinearColor Hot(1.f, 0.85f, 0.55f), Orange(1.f, 0.48f, 0.13f), Dark(0.32f, 0.07f, 0.02f);
				Col = K < 0.3f ? FMath::Lerp(Hot, Orange, K / 0.3f) : FMath::Lerp(Orange, Dark, (K - 0.3f) / 0.7f);
				Col.A = FMath::Pow(1.f - K, 1.3f);
			}
			else
			{
				Si = 2;
				S = P.Size * (0.5f + P.Grow * FMath::Sqrt(K));
				const float In = FMath::Clamp(K / 0.08f, 0.f, 1.f);
				if (P.Kind == Smoke)
				{
					// в первые доли секунды дым подсвечен огнём
					Col = FMath::Lerp(FLinearColor(0.5f, 0.3f, 0.15f), FLinearColor(0.11f, 0.1f, 0.095f), FMath::Clamp(K * 5.f, 0.f, 1.f));
					Col.A = P.Color.A * In * FMath::Pow(1.f - K, 1.4f);
				}
				else
				{
					Col.A = P.Color.A * In * FMath::Pow(1.f - K, 1.2f);
				}
			}
			const float A = FMath::DegreesToRadians(P.Rot);
			const bool bTongue = BurnDuration > 0.f && P.Kind == Fire;
			const FVector R = (CR * FMath::Cos(A) + CU * FMath::Sin(A)) * S * (bTongue ? 1.f-.5f*K : 1.f);
			const FVector U = (-CR * FMath::Sin(A) + CU * FMath::Cos(A)) * S * (bTongue ? 2.1f : 1.f);
			Sec[Si].Quad(P.Pos - R - U, P.Pos + R - U, P.Pos + R + U, P.Pos - R + U, Col, -CF);
			break;
		}
		case Spark:
		{
			const float Sp = P.Vel.Size();
			if (Sp < 1.f)
			{
				break;
			}
			const FVector D = P.Vel / Sp;
			const float Len = FMath::Clamp(Sp * 0.045f, 12.f, 70.f);
			FVector Side = FVector::CrossProduct(D, CF);
			if (Side.IsNearlyZero())
			{
				Side = CR;
			}
			Side = Side.GetSafeNormal() * P.Size;
			const FVector Head = P.Pos, Tail = P.Pos - D * Len;
			FLinearColor Col(1.f, 0.78f, 0.38f, 1.f - K);
			Sec[1].Quad(Tail - Side, Tail + Side, Head + Side, Head - Side, Col, -CF);
			break;
		}
		case Debris:
		{
			const FVector H(P.Size, P.Size * 0.8f, P.Size * 0.6f);
			Deb.AddBox(P.Pos, H, P.Color, 0.8f, FRotator(P.Rot * 0.7f, P.Rot, P.Rot * 0.3f));
			break;
		}
		default: break;
		}
	}
	for (int32 i = 0; i < 3; ++i)
	{
		if (Sec[i].V.Num() > 0)
		{
			Mesh->CreateMeshSection_LinearColor(i, Sec[i].V, Sec[i].T, Sec[i].N, Sec[i].UV, Sec[i].C, TArray<FProcMeshTangent>(), false);
			if (Mats.IsValidIndex(i) && Mats[i])
			{
				Mesh->SetMaterial(i, Mats[i]);
			}
		}
		else
		{
			Mesh->ClearMeshSection(i);
		}
	}
	if (!Deb.IsEmpty())
	{
		Deb.ApplyToSection(Mesh, 3, false, FTWMeshBuilder::GetVertexColorMaterial());
	}
	else
	{
		Mesh->ClearMeshSection(3);
	}
}
