#include "TWFieldProps.h"
#include "TWTrain.h"
#include "TWGameMode.h"
#include "TWDigGrid.h"
#include "TWUnit.h"
#include "TWMeshBuilder.h"
#include "ProceduralMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Engine/World.h"


// Ракета


ATWFlare::ATWFlare()
{
	PrimaryActorTick.bCanEverTick = true;
	Mesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Mesh"));
	SetRootComponent(Mesh);
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Light = CreateDefaultSubobject<UPointLightComponent>(TEXT("Light"));
	Light->SetupAttachment(Mesh);
	Light->SetRelativeLocation(FVector(0, 0, 40));
	Light->SetMobility(EComponentMobility::Movable);
	Light->SetCastShadows(false);
	Light->SetIntensityUnits(ELightUnits::Candelas);
	Light->SetIntensity(0.f);
	Light->SetLightColor(FLinearColor(1.f, 0.25f, 0.15f));
	Light->SetAttenuationRadius(Radius * 1.6f);
}

void ATWFlare::Launch(ETWFaction InFaction, const FVector& From, const FVector& To)
{
	Faction = InFaction;
	Start = From;
	Goal = FVector(To.X, To.Y, 4.f);
	FlightTime = FMath::Clamp(FVector::Dist2D(From, To) / 1400.f, 0.5f, 1.4f);
	SetActorLocation(From);
	FTWMeshBuilder B;
	B.SetBakeLighting(FTWMeshBuilder::ShouldBakeLighting());
	B.AddPrism(FVector(-9.f, 0, 0), FVector(9.f, 0, 0), 2.2f, 2.2f, 8, FLinearColor(0.6f, 0.08f, 0.06f));
	B.AddPrism(FVector(9.f, 0, 0), FVector(11.f, 0, 0), 2.2f, 1.f, 8, FLinearColor(0.9f, 0.8f, 0.6f));
	B.ApplyTo(Mesh, false);
	Mesh->SetMaterial(0, FTWMeshBuilder::GetVertexColorMaterial());
}

void ATWFlare::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>();
	const float Dt = FMath::Min(DeltaSeconds, 0.05f);
	if (!bLanded)
	{
		Flight += Dt;
		const float T = FMath::Clamp(Flight / FlightTime, 0.f, 1.f);
		const float Arc = FMath::Min(260.f, FVector::Dist2D(Start, Goal) * 0.3f);
		const FVector P = FMath::Lerp(Start, Goal, T) + FVector(0, 0, Arc * 4.f * T * (1.f - T));
		SetActorRotation((P - GetActorLocation()).Rotation());
		SetActorLocation(P);
		if (GM && FMath::FRand() < 0.6f)
		{
			GM->AddEffect(ETWFx::Flash, P, 10.f, 0.08f);
			GM->AddEffect(ETWFx::Smoke, P, 14.f, 0.9f);
		}
		Light->SetIntensity(30.f);
		if (T >= 1.f)
		{
			bLanded = true;
			SetActorRotation(FRotator(0.f, GetActorRotation().Yaw, 0.f));
			if (GM)
			{
				GM->PlaySfx(TEXT("S_GasHiss"), Goal, 0.35f, 0.2f);
			}
		}
		return;
	}
	Burn -= Dt;
	// живой огонь: мерцание + розовый дым
	const float Fade = FMath::Clamp(Burn / 1.5f, 0.f, 1.f);
	Light->SetIntensity(90.f * Fade * (0.8f + 0.2f * FMath::Sin(Burn * 37.f) * FMath::Sin(Burn * 13.f)));
	FxTimer -= Dt;
	if (GM && FxTimer <= 0.f && Burn > 0.f)
	{
		FxTimer = 0.06f;
		GM->AddEffect(ETWFx::Flash, Goal + FVector(0, 0, 6), 16.f + 6.f * FMath::FRand(), 0.07f);
		if (FMath::FRand() < 0.35f)
		{
			GM->AddEffect(ETWFx::Smoke, Goal + FVector(FMath::FRandRange(-10.f, 10.f), FMath::FRandRange(-10.f, 10.f), 30.f), 40.f, 2.5f);
		}
	}
	if (Burn <= -1.f)
	{
		Destroy();
	}
}


// Знамя


ATWPlantedBanner::ATWPlantedBanner()
{
	PrimaryActorTick.bCanEverTick = true;
	Mesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Mesh"));
	SetRootComponent(Mesh);
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->SetCastShadow(true);
}

void ATWPlantedBanner::Init(ETWFaction InFaction, ATWUnit* InOwner)
{
	Faction = InFaction;
	Bearer = InOwner;
	BuildMesh(0.f);
}

void ATWPlantedBanner::BuildMesh(float Phase)
{
	FTWMeshBuilder B;
	B.SetBakeLighting(FTWMeshBuilder::ShouldBakeLighting());
	const bool bKL = Faction == ETWFaction::KingsLeave;
	const FLinearColor Pole(0.32f, 0.22f, 0.12f), Metal(0.55f, 0.5f, 0.4f);
	const FLinearColor Cloth = bKL ? FLinearColor(0.3f, 0.1f, 0.42f) : FLinearColor(0.85f, 0.83f, 0.78f);
	const FLinearColor Trim = bKL ? FLinearColor(0.12f, 0.1f, 0.12f) : FLinearColor(0.75f, 0.58f, 0.18f);
	B.AddPrism(FVector(0, 0, 0), FVector(0, 0, 250), 2.6f, 2.2f, 6, Pole);
	B.AddPrism(FVector(0, 0, 250), FVector(0, 0, 268), 3.f, 0.f, 6, Metal);          // наконечник
	B.AddPrism(FVector(0, -40, 238), FVector(0, 40, 238), 1.6f, 1.6f, 5, Pole);        // перекладина
	for (const float Y : { -40.f, 40.f })
	{
		B.AddPrism(FVector(0, Y, 238), FVector(0, Y * 1.08f, 230), 2.4f, 0.5f, 5, Metal);
	}
	// полотнище: сетка 6x8, волна по ветру из туннеля
	const int32 NX = 6, NZ = 8;
	auto Pt = [&](int32 i, int32 j)
	{
		const float Y = -38.f + 76.f * i / NX;
		const float Z = 236.f - 120.f * j / NZ;
		const float Wave = FMath::Sin(Phase * 2.3f + j * 0.55f + i * 0.4f) * (2.f + 5.f * j / NZ);
		return FVector(Wave, Y, Z - (j == NZ && (i == NX / 2) ? 14.f : 0.f));
	};
	for (int32 j = 0; j < NZ; ++j)
	{
		for (int32 i = 0; i < NX; ++i)
		{
			const bool bEdge = j == 0 || j == NZ - 1 || i == 0 || i == NX - 1;
			const FLinearColor C = bEdge ? Trim : Cloth * (0.9f + 0.1f * ((i + j) % 2));
			B.AddQuad(Pt(i, j), Pt(i + 1, j), Pt(i + 1, j + 1), Pt(i, j + 1), C, FVector(1, 0, 0));
			B.AddQuad(Pt(i, j), Pt(i, j + 1), Pt(i + 1, j + 1), Pt(i + 1, j), C, FVector(-1, 0, 0));
		}
	}
	// эмблема: ромб в центре
	const FLinearColor Em = bKL ? FLinearColor(0.75f, 0.7f, 0.85f) : FLinearColor(0.6f, 0.12f, 0.1f);
	for (const float Sx : { 1.5f, -1.5f })
	{
		const FVector C = Pt(NX / 2, NZ / 2) + FVector(Sx * 2.f, 0, 0);
		B.AddQuad(C + FVector(0, 0, 18), C + FVector(0, 14, 0), C + FVector(0, 0, -18), C + FVector(0, -14, 0), Em, FVector(Sx, 0, 0));
	}
	// подставка: три камня
	for (int32 k = 0; k < 3; ++k)
	{
		const FVector D = FRotator(0.f, k * 120.f + 20.f, 0.f).Vector() * 12.f;
		B.AddPrism(D, D + FVector(0, 0, 8), 8.f, 4.f, 5, FLinearColor(0.3f, 0.28f, 0.26f), k * 0.3f);
	}
	B.ApplyTo(Mesh, false);
	Mesh->SetMaterial(0, FTWMeshBuilder::GetVertexColorMaterial());
}

void ATWPlantedBanner::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	Age += DeltaSeconds;
	RebuildTimer -= DeltaSeconds;
	ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>();
	if (RebuildTimer <= 0.f)
	{
		RebuildTimer = 0.1f;
		BuildMesh(Age);
		if (GM)
		{
			if (ATWDigGrid* G = GM->EnsureGrid())
			{
				Mesh->SetVisibility(Faction == GM->GetPlayerFaction() || GM->IsCellVisibleToPlayer(G->WorldToCell(GetActorLocation())));
			}
		}
	}
	if (!Bearer.IsValid() || !Bearer->IsAlive())
	{
		// знаменосец погиб — знамя падает через 20 с (его ещё видно)
		if (Age > 0.f)
		{
			Age = -20.f;
		}
	}
	if (Age < 0.f && Age > -0.2f)
	{
		Destroy();
	}
}


// Ловушки и динамит


ATWDevice::ATWDevice()
{
	PrimaryActorTick.bCanEverTick = true;
	Mesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Mesh"));
	SetRootComponent(Mesh);
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void ATWDevice::Init(ETWDevice InKind, ETWFaction InFaction, ATWUnit* InOwner, float Yaw)
{
	Kind = InKind;
	Faction = InFaction;
	Owner = InOwner;
	SetActorRotation(FRotator(0.f, Yaw, 0.f));
	BuildMesh(false);
}

void ATWDevice::BuildMesh(bool bOpenJaws)
{
	// текстуры: ржавое железо капкана, древесина кольев, вощёная бумага шашек, воронёная сталь проволоки и капсюля
	FTWSurfMesh M(40.f);
	FTWMeshBuilder& Mt = M[ETWSurf::Rust];
	FTWMeshBuilder& Gn = M[ETWSurf::Gun];
	FTWMeshBuilder& Wd = M[ETWSurf::Wood];
	FTWMeshBuilder& Pp = M[ETWSurf::Paper];
	FTWMeshBuilder& Pl = M[ETWSurf::Plain];
	const FLinearColor Iron(0.05f, 0.047f, 0.045f), Rust(0.14f, 0.06f, 0.025f), Wood(0.85f, 0.7f, 0.55f);
	switch (Kind)
	{
	case ETWDevice::BearTrap:
	{
		// капкан: основание-рамка, две полукруглые челюсти с зубьями (взведён — лежат плашмя, сработал — сомкнуты),
		// тарелка-насторожка, две пластинчатые пружины, цепь к колу
		Mt.AddBox(FVector(0, 0, 1.2f), FVector(18.f, 2.f, 1.2f), Iron);                                   // основание
		Mt.AddPrism(FVector(0, 0, 0.5f), FVector(0, 0, 3.f), 5.5f, 5.5f, 12, Rust);                      // тарелка
		for (const float S : { -1.f, 1.f })
		{
			// челюсть: дуга из 9 сегментов, повёрнута вокруг оси X (шарнир на основании)
			const float Ang = bOpenJaws ? (S * 80.f) : 0.f;
			const FRotator Jr(0.f, 0.f, Ang);
			FVector Prev = FVector::ZeroVector;
			for (int32 k = 0; k <= 9; ++k)
			{
				const float A = PI * k / 9.f;
				const FVector Pt = FVector(-FMath::Cos(A) * 17.f, S * FMath::Sin(A) * 16.f, 2.f);
				const FVector W = Jr.RotateVector(Pt - FVector(0, 0, 2.f)) + FVector(0, 0, 2.f);
				if (k > 0)
				{
					Mt.AddPrism(Prev, W, 1.1f, 1.1f, 5, Iron);
					// зуб внутрь/вверх
					const FVector In = Jr.RotateVector(FVector(0, -S * 1.f, 0.6f)).GetSafeNormal();
					Mt.AddPrism(W, W + In * 4.f + Jr.RotateVector(FVector(0, 0, 3.f)), 0.9f, 0.1f, 4, k % 2 ? Rust : Iron);
				}
				Prev = W;
			}
			// пружина: длинная пластина наружу с петлёй на конце
			Mt.AddBox(FVector(S * 0.f + 26.f * S, 0.f, 2.f), FVector(9.f, 1.6f, 0.5f), Iron, 1.f, FRotator(0.f, 0.f, 0.f));
			Mt.AddPrism(FVector(35.f * S, -2.f, 2.f), FVector(35.f * S, 2.f, 2.f), 2.4f, 2.4f, 8, Iron);
		}
		// цепь из звеньев и кол
		for (int32 k = 0; k < 6; ++k)
		{
			const FVector C(18.f + k * 4.f, 4.f + k * 1.2f, 1.f);
			Mt.AddPrism(C, C + FVector(3.f, 0.8f, 0.f), 0.9f, 0.9f, 5, k % 2 ? Iron : Rust);
		}
		Wd.AddPrism(FVector(43.f, 11.f, 0.f), FVector(43.f, 11.f, 9.f), 1.6f, 1.2f, 6, Wood);
		Wd.AddPrism(FVector(43.f, 11.f, 9.f), FVector(43.f, 11.f, 10.f), 2.2f, 2.2f, 6, Wood * 0.8f);
		break;
	}
	case ETWDevice::Tripwire:
	{
		// растяжка: два кола с зарубками, натянутая проволока на щиколотке, обмотки; у правого кола —
		// привязанная граната-«колотушка», от чеки идёт проволока
		const FLinearColor WireC(0.55f, 0.52f, 0.45f);
		for (const float Y : { -110.f, 110.f })
		{
			Wd.AddPrism(FVector(0, Y, -4), FVector(0, Y, 24), 1.8f, 1.1f, 6, Wood);
			Wd.AddPrism(FVector(0, Y, 24), FVector(0, Y, 27), 1.1f, 0.2f, 6, Wood);
			for (int32 k = 0; k < 3; ++k)
			{
				Gn.AddPrism(FVector(0, Y, 12.f + k * 1.2f), FVector(0, Y, 12.6f + k * 1.2f), 2.f, 2.f, 6, WireC * 0.8f);   // обмотка
			}
		}
		Gn.AddPrism(FVector(0, -108, 13), FVector(0, 108, 13.5f), 0.3f, 0.3f, 3, WireC);
		// граната на колу: ручка + банка, перетянута проволокой
		const FVector G(-3.f, 104.f, 4.f);
		Wd.AddPrism(G, G + FVector(0, 0, 14.f), 1.3f, 1.3f, 8, Wood);
		Gn.AddPrism(G + FVector(0, 0, 14.f), G + FVector(0, 0, 22.f), 3.2f, 3.2f, 10, FLinearColor(0.22f, 0.24f, 0.2f));
		Gn.AddPrism(G + FVector(0, 0, 8.f), G + FVector(3.f, 0, 8.5f), 2.f, 2.f, 6, WireC);
		break;
	}
	case ETWDevice::Spear:
	{
		// волчья яма: замаскирована жердями, ветками и сухой травой; сработала — тёмная яма с кольями
		if (!bOpenJaws)
		{
			for (int32 k = 0; k < 6; ++k)
			{
				const float Y = -27.f + k * 11.f;
				Wd.AddPrism(FVector(-34.f, Y, 1.5f), FVector(34.f, Y + (k % 2 ? 4.f : -4.f), 1.5f), 1.6f, 1.4f, 5, Wood * (0.8f + 0.1f * (k % 3)));
			}
			for (int32 k = 0; k < 10; ++k)
			{
				const float A = k * 0.63f;
				const FVector C(FMath::Cos(A * 3.1f) * 20.f, FMath::Sin(A * 2.3f) * 20.f, 3.f);
				Pl.AddPrism(C, C + FVector(FMath::Cos(A) * 14.f, FMath::Sin(A) * 14.f, 0.5f), 0.6f, 0.2f, 3, FLinearColor(0.45f, 0.4f, 0.22f));   // трава
			}
		}
		else
		{
			Pl.AddBox(FVector(0, 0, 0.6f), FVector(32.f, 32.f, 0.5f), FLinearColor(0.02f, 0.015f, 0.01f));      // чёрная яма
			for (int32 k = 0; k < 8; ++k)
			{
				const FVector P((k % 3 - 1) * 18.f, (k / 3 - 1) * 18.f, -20.f);
				Wd.AddPrism(P, P + FVector((k - 4) * 2.f, (k % 2) * 3.f, 75.f), 2.5f, 0.3f, 5, Wood);
			}
			for (int32 k = 0; k < 4; ++k)
			{
				const FVector E = FRotator(0.f, k * 90.f + 20.f, 0.f).Vector() * 42.f;
				Wd.AddPrism(E, E + FRotator(0.f, k * 90.f + 60.f, 0.f).Vector() * 30.f + FVector(0, 0, 2.f), 1.4f, 1.2f, 5, Wood * 0.8f);   // раскиданные жерди
			}
		}
		break;
	}
	case ETWDevice::Dynamite:
	{
		// связка из 6 шашек в вощёной бумаге, перетянута бечёвкой, капсюль и бухта бикфордова шнура
		const FLinearColor Red(0.68f, 0.12f, 0.08f), Paper(0.85f, 0.8f, 0.68f), FuseCol(0.12f, 0.11f, 0.1f);
		for (int32 k = 0; k < 6; ++k)
		{
			const FVector P0(-7.5f + (k % 3) * 7.5f, 0.f, 3.8f + (k / 3) * 6.8f);
			Pp.AddPrism(P0 - FVector(0, 12.f, 0), P0 + FVector(0, 12.f, 0), 3.6f, 3.6f, 10, Red * (0.92f + 0.08f * (k % 2)));
			Pp.AddPrism(P0 + FVector(0, 12.f, 0), P0 + FVector(0, 12.6f, 0), 3.2f, 3.2f, 10, Paper);   // торцы
			Pp.AddPrism(P0 - FVector(0, 12.6f, 0), P0 - FVector(0, 12.f, 0), 3.2f, 3.2f, 10, Paper);
		}
		for (const float Y : { -6.f, 6.f })
		{
			Pl.AddPrism(FVector(-12.f, Y, 7.f), FVector(12.f, Y, 7.f), 6.9f, 6.9f, 8, Paper * 0.8f);   // бечёвка
		}
		Gn.AddPrism(FVector(0, 12.6f, 10.6f), FVector(0, 16.f, 10.6f), 1.f, 1.f, 6, FLinearColor(0.6f, 0.5f, 0.25f));   // капсюль
		FVector Prev(0, 16.f, 10.6f);
		for (int32 k = 1; k <= 14; ++k)
		{
			const float A = k * 0.9f;
			const FVector Pt(FMath::Cos(A) * (6.f + k * 0.6f) + 4.f, 26.f + FMath::Sin(A) * (6.f + k * 0.6f), 1.f);
			Pl.AddPrism(Prev, Pt, 0.6f, 0.6f, 4, FuseCol);
			Prev = Pt;
		}
		break;
	}
	}
	M.ApplyTo(Mesh);
}

void ATWDevice::Trigger(ATWUnit* Victim)
{
	ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>();
	if (!GM || bSprung)
	{
		return;
	}
	bSprung = true;
	const FVector P = GetActorLocation();
	switch (Kind)
	{
	case ETWDevice::BearTrap:
		BuildMesh(true);
		GM->PlaySfx(TEXT("S_ShieldHit0"), P, 1.f, 0.05f);
		if (Victim)
		{
			Victim->Stun(4.f);
			Victim->TakeHit(30.f, Owner.Get());
			GM->AddEffect(Victim->GetFaction() == ETWFaction::Infected ? ETWFx::GhoulBlood : ETWFx::Blood, P + FVector(0, 0, 25), 30.f, 0.6f);
			Held = Victim;
			HoldTimer = 4.f;
		}
		break;
	case ETWDevice::Tripwire:
		GM->PlaySfx(TEXT("S_ShieldHit1"), P, 0.6f, 0.2f);
		GM->GrenadeBlast(P + GetActorRightVector() * 100.f, 380.f, 95.f, Owner.Get());
		Destroy();
		return;
	case ETWDevice::Spear:
		BuildMesh(true);
		GM->PlaySfx(TEXT("S_Bite"), P, 1.f, 0.05f);
		if (Victim)
		{
			Victim->SetHitImpulse(FVector(0, 0, 350.f));
			Victim->TakeHit(120.f, Owner.Get());
			GM->AddEffect(Victim->GetFaction() == ETWFaction::Infected ? ETWFx::GhoulBlood : ETWFx::Blood, P + FVector(0, 0, 60), 50.f, 0.7f);
		}
		HoldTimer = 6.f;
		break;
	case ETWDevice::Dynamite:
	{
		// рушит породу в 3 клетках и бьёт всех рядом
		if (ATWDigGrid* G = GM->EnsureGrid())
		{
			const FIntPoint C = G->WorldToCell(P);
			for (int32 DY = -3; DY <= 3; ++DY)
			{
				for (int32 DX = -3; DX <= 3; ++DX)
				{
					if (DX * DX + DY * DY <= 9 + FMath::RandRange(-2, 1))
					{
						G->AddDigProgress(FIntPoint(C.X + DX, C.Y + DY), 1.0e6f, true);
					}
				}
			}
		}
		GM->ExplodeAt(P + FVector(0, 0, 40), 520.f, 160.f, Owner.Get(), true);
		Destroy();
		return;
	}
	}
}

void ATWDevice::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>();
	if (!GM)
	{
		return;
	}
	Age += DeltaSeconds;
	// ловушки видит только своя сторона (и враг — уже сработавшие)
	if (ATWDigGrid* G = GM->EnsureGrid())
	{
		const bool bMine = Faction == GM->GetPlayerFaction();
		Mesh->SetVisibility((bMine || bSprung || Kind == ETWDevice::Dynamite) && GM->IsCellVisibleToPlayer(G->WorldToCell(GetActorLocation())));
	}
	if (Kind == ETWDevice::Dynamite)
	{
		const float PrevFuse = Fuse;
		Fuse -= DeltaSeconds;
		if (PrevFuse > 2.5f && Fuse <= 2.5f)
		{
			// «Ложись!» — все рядом бегут от связки
			for (ATWUnit* U : GM->GetUnits())
			{
				if (U && U->IsActive() && U->GetFaction() != ETWFaction::Infected && FVector::DistSquared2D(U->GetActorLocation(), GetActorLocation()) < 700.f * 700.f)
				{
					U->ReactToGrenade(GetActorLocation(), Fuse);
				}
			}
		}
		FxTimer -= DeltaSeconds;
		if (FxTimer <= 0.f)
		{
			FxTimer = 0.06f;
			const FVector Spark = GetActorLocation() + GetActorRotation().RotateVector(FVector(14, 30, 4)) * FMath::Clamp(Fuse / 5.f, 0.f, 1.f);
			GM->AddEffect(ETWFx::Flash, Spark, 6.f + 4.f * FMath::FRand(), 0.06f);
			if (FMath::FRand() < 0.3f)
			{
				GM->AddEffect(ETWFx::Dust, Spark + FVector(0, 0, 8), 10.f, 0.7f);
			}
		}
		if (Fuse <= 0.f)
		{
			Trigger(nullptr);
		}
		return;
	}
	if (bSprung)
	{
		HoldTimer -= DeltaSeconds;
		if (ATWUnit* H = Held.Get())
		{
			if (H->IsAlive() && HoldTimer > 0.f)
			{
				H->Stun(0.2f);   // держит, пока не вырвется
			}
		}
		if (HoldTimer <= -20.f)
		{
			Destroy();   // сработавшая ловушка лежит ещё 20 с
		}
		return;
	}
	CheckTimer -= DeltaSeconds;
	if (CheckTimer > 0.f || Age < 1.5f)
	{
		return;
	}
	CheckTimer = 0.1f;
	const FVector P = GetActorLocation();
	const FVector Right = GetActorRightVector();
	for (ATWUnit* U : GM->GetUnits())
	{
		if (!U || !U->IsAlive() || U->IsDowned() || !TW::AreEnemies(Faction, U->GetFaction()))
		{
			continue;
		}
		const FVector D = U->GetActorLocation() - P;
		bool bHit = false;
		if (Kind == ETWDevice::Tripwire)
		{
			// проволока поперёк: вдоль Right на ±110, задеть ногой (ближе 25 см к линии)
			const float Along = FVector::DotProduct(D, Right);
			const float Across = FMath::Abs(FVector::DotProduct(D, GetActorForwardVector()));
			bHit = FMath::Abs(Along) < 110.f && Across < 25.f;
		}
		else
		{
			bHit = D.SizeSquared2D() < 60.f * 60.f;
		}
		if (bHit)
		{
			Trigger(U);
			break;
		}
	}
}


// Пулемёт


ATWMachineGun::ATWMachineGun()
{
	PrimaryActorTick.bCanEverTick = true;
	Mesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Mesh"));
	SetRootComponent(Mesh);
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->SetCastShadow(true);
	BeltMesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("BeltMesh"));
	BeltMesh->SetupAttachment(Mesh);
	BeltMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	BeltMesh->SetCastShadow(true);
}

void ATWMachineGun::Init(ETWFaction InFaction, float InYaw)
{
	Faction = InFaction;
	BaseYaw = Yaw = InYaw;
	SetActorRotation(FRotator(0.f, InYaw, 0.f));
	BuildMesh();
	BuildBelt();
}

bool ATWMachineGun::IsAutoCrew() const
{
	const ATWGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<ATWGameMode>() : nullptr;
	if (!GM)
	{
		return true;
	}
	if (GM->IsMenuMode())
	{
		return true;
	}
	if (Faction == GM->GetPlayerFaction())
	{
		return false;   // своего стрелка игрок сажает сам
	}
	return !GM->IsSandbox() || (GM->Sb.bEnemyAI && !GM->Sb.bControlAll);
}

void ATWMachineGun::AssignGunner(ATWUnit* U)
{
	if (!U)
	{
		return;
	}
	if (ATWUnit* Old = Gunner.Get())
	{
		if (Old != U)
		{
			Old->SetGunPost(nullptr);   // прежний стрелок встаёт
		}
	}
	Gunner = U;
}

namespace
{
	// С111: путь ленты в осях пулемёта. Turn — поворот ствола; bLeft — стреляная лента (выходит слева).
	// Справа: от приёмника провисает на землю и лежит складками назад; слева: свисает и ложится назад.
	struct FTWBeltPath
	{
		TArray<FVector> P;
		TArray<float> S;
		void Build(float Turn, bool bLeft)
		{
			P.Reset();
			S.Reset();
			const FRotator R(0.f, Turn, 0.f);
			const FVector Pv(-6.f, 0.f, 38.f);
			const float Sy = bLeft ? -1.f : 1.f;
			const FVector F0 = Pv + R.RotateVector(FVector(1.f, Sy * 7.6f, 0.f));
			const FVector F1 = Pv + R.RotateVector(FVector(3.f, Sy * 16.f, -9.f));
			const FVector G0(bLeft ? 4.f : 8.f, Sy * (bLeft ? 36.f : 42.f), 1.2f);   // С113: живая лента дальше от стрелка — не заслоняет
			for (int32 k = 0; k <= 14; ++k)
			{
				const float T = k / 14.f;
				P.Add(F0 * FMath::Square(1.f - T) + F1 * (2.f * (1.f - T) * T) + G0 * FMath::Square(T));
			}
			if (bLeft)
			{
				P.Add(FVector(-60.f, -40.f, 1.2f));   // стреляная — прямо назад
			}
			else
			{
				// складки: ряды назад-вперёд вдоль X, полукруглые повороты наружу (С113: ряды длиннее и шире — лента читается сверху)
				const float XA = 10.f, XB = -58.f, Gap = 9.5f, Rr = Gap * 0.5f;
				float Y = 42.f;
				bool bBack = true;
				for (int32 Row = 0; Row < 5; ++Row)
				{
					const float To = bBack ? XB : XA;
					P.Add(FVector(To, Y, 1.2f));
					const float Dir = bBack ? -1.f : 1.f;
					for (int32 s = 1; s <= 6; ++s)
					{
						const float A = PI * s / 6.f;
						P.Add(FVector(To + Dir * FMath::Sin(A) * Rr, Y + Rr - FMath::Cos(A) * Rr, 1.2f));
					}
					Y += Gap;
					bBack = !bBack;
				}
			}
			S.Add(0.f);
			for (int32 i = 1; i < P.Num(); ++i)
			{
				S.Add(S.Last() + FVector::Dist(P[i - 1], P[i]));
			}
		}
		float Length() const { return S.Num() ? S.Last() : 0.f; }
		/** Точка и касательная на длине X от приёмника. */
		void At(float X, FVector& OutP, FVector& OutT) const
		{
			X = FMath::Clamp(X, 0.f, Length());
			int32 i = 1;
			while (i < S.Num() - 1 && S[i] < X)
			{
				++i;
			}
			const float L = FMath::Max(0.001f, S[i] - S[i - 1]);
			const float A = FMath::Clamp((X - S[i - 1]) / L, 0.f, 1.f);
			OutP = FMath::Lerp(P[i - 1], P[i], A);
			OutT = (P[i] - P[i - 1]).GetSafeNormal();
		}
	};
}

void ATWMachineGun::BuildBelt()
{
	// лента: брезент с латунными патронами; чем меньше патронов — тем короче хвост на земле
	FTWSurfMesh M(40.f);
	FTWMeshBuilder& Pl = M[ETWSurf::Plain];
	// С113: брезент тёмный, патроны крупнее и на «Plain» (чистый цвет вершин) — на светлом полу видна латунная «гребёнка»
	const FLinearColor Brass(0.46f, 0.29f, 0.07f), Tip(0.3f, 0.12f, 0.045f), Canvas(0.1f, 0.085f, 0.052f), CanvasOld(0.07f, 0.06f, 0.04f);
	const float D = 2.8f, Lead = 1.8f;
	const float Turn = Yaw - BaseYaw;
	auto Piece = [&](const FVector& Pt, const FVector& Tn, bool bRound, const FLinearColor& Cv)
	{
		FVector A = FVector::CrossProduct(Tn, FVector::UpVector).GetSafeNormal();   // поперёк ленты; у приёмника пулями вперёд, к стволу
		if (A.IsNearlyZero())
		{
			A = FRotator(0.f, Turn, 0.f).RotateVector(FVector::ForwardVector);
		}
		const FRotator Rot = FRotationMatrix::MakeFromXY(Tn, A).Rotator();
		Pl.AddBox(Pt, FVector(D * 0.5f, 4.2f, 0.25f), Cv, 1.f, Rot);
		if (bRound)
		{
			const FVector Up(0.f, 0.f, 0.75f);
			Pl.AddPrism(Pt + Up - A * 3.7f, Pt + Up + A * 2.5f, 0.95f, 0.95f, 6, Brass);
			Pl.AddPrism(Pt + Up + A * 2.5f, Pt + Up + A * 4.6f, 0.85f, 0.22f, 6, Tip);
		}
	};
	// живая лента справа
	FTWBeltPath Live;
	Live.Build(Turn, false);
	float Shift = 0.f;            // смена ленты: новая лежит на земле, потом её голову заправляют в приёмник
	int32 Rounds = Ammo;
	if (BeltT >= 0.f)
	{
		const float Rise = Live.S.IsValidIndex(14) ? Live.S[14] : 40.f;
		if (BeltT < 0.6f)
		{
			Rounds = 0;
		}
		else
		{
			Rounds = BeltCap;
			Shift = Rise * (1.f - FMath::SmoothStep(1.6f, 2.35f, BeltT));
		}
	}
	for (int32 k = 0; k < Rounds; ++k)
	{
		const float X = Shift + Lead + k * D;
		if (X > Live.Length())
		{
			break;
		}
		FVector Pt, Tn;
		Live.At(X, Pt, Tn);
		Piece(Pt, Tn, true, Canvas);
	}
	if (Rounds > 0)
	{
		// хвост ленты без патронов
		for (int32 e = 1; e <= 2; ++e)
		{
			const float X = Shift + Lead + (Rounds - 1 + e) * D;
			if (X <= Live.Length())
			{
				FVector Pt, Tn;
				Live.At(X, Pt, Tn);
				Piece(Pt, Tn, false, Canvas);
			}
		}
	}
	// стреляная лента слева — растёт с каждым выстрелом, при смене её выдёргивают
	const int32 Spent = BeltT >= 0.f ? (BeltT < 0.4f ? BeltCap - Ammo : 0) : BeltCap - Ammo;
	if (Spent > 0)
	{
		FTWBeltPath Out;
		Out.Build(Turn, true);
		for (int32 k = 0; k < FMath::Min(Spent, 34); ++k)
		{
			const float X = Lead + k * D;
			if (X > Out.Length())
			{
				break;
			}
			FVector Pt, Tn;
			Out.At(X, Pt, Tn);
			Piece(Pt, Tn, false, CanvasOld);
		}
	}
	M.ApplyTo(BeltMesh);
}

void ATWMachineGun::BuildMesh()
{
	// «Максим» обр. 1910 на станке Соколова: колёса со спицами, хобот, щиток с прорезью,
	// гофрированный кожух с пробкой, дульный ускоритель, короб с затыльными рукоятками, лента с патронами в коробку
	// текстуры: воронёная сталь (тело, кожух, ствол), клёпаный щиток и станок в облупленной зелёной краске с ржавчиной,
	// дерево рукояток, брезентовая лента — цвет вершин задаёт итоговый средний тон
	FTWSurfMesh M(40.f);
	FTWMeshBuilder& Gn = M[ETWSurf::Gun];
	FTWMeshBuilder& Mt = M[ETWSurf::Rust];
	FTWMeshBuilder& Wd = M[ETWSurf::Wood];
	FTWMeshBuilder& Pl = M[ETWSurf::Plain];
	const FLinearColor Steel(0.05f, 0.052f, 0.056f), Green(0.08f, 0.1f, 0.055f), Jacket(0.085f, 0.1f, 0.07f), Brass(0.38f, 0.26f, 0.09f),
		Wheel(0.04f, 0.038f, 0.035f), Canvas(0.3f, 0.26f, 0.17f), Rivet(0.025f, 0.025f, 0.025f), Wood(0.8f, 0.6f, 0.42f);
	const float Turn = Yaw - BaseYaw;
	const FRotator R(0.f, Turn, 0.f);
	auto T = [&](const FVector& V) { return R.RotateVector(V); };

	// станок: колёса со спицами и ободом
	for (const float S : { -1.f, 1.f })
	{
		const FVector Hub(-16.f, S * 30.f, 16.f);
		Gn.AddPrism(Hub - FVector(0, 2.f * S, 0), Hub + FVector(0, 2.f * S, 0), 3.f, 3.f, 8, Steel);        // ступица
		for (int32 k = 0; k < 16; ++k)
		{
			const float A0 = k * 2.f * PI / 16.f, A1 = (k + 1) * 2.f * PI / 16.f;
			const FVector P0 = Hub + FVector(FMath::Cos(A0) * 15.f, 0, FMath::Sin(A0) * 15.f);
			const FVector P1 = Hub + FVector(FMath::Cos(A1) * 15.f, 0, FMath::Sin(A1) * 15.f);
			Mt.AddPrism(P0, P1, 1.6f, 1.6f, 5, Wheel);                                                     // обод
		}
		for (int32 k = 0; k < 6; ++k)
		{
			const float A = k * PI / 3.f;
			Gn.AddPrism(Hub, Hub + FVector(FMath::Cos(A) * 14.f, 0, FMath::Sin(A) * 14.f), 0.8f, 0.8f, 4, Steel);   // спицы
		}
		// хобот-рамы: от оси назад и вниз к общей скобе
		Mt.AddPrism(Hub, FVector(-62.f, S * 6.f, 6.f), 1.6f, 1.4f, 6, Green);
	}
	Gn.AddPrism(FVector(-16.f, -30.f, 16.f), FVector(-16.f, 30.f, 16.f), 1.5f, 1.5f, 6, Steel);              // ось
	Mt.AddPrism(FVector(-62.f, -7.f, 6.f), FVector(-62.f, 7.f, 6.f), 1.6f, 1.6f, 6, Green);                  // поперечина
	Gn.AddRing(FVector(-68.f, 0.f, 5.f), 2.f, 3.4f, 10, Steel);                                            // проушина
	Mt.AddPrism(FVector(-16.f, 0.f, 16.f), FVector(-6.f, 0.f, 30.f), 3.f, 2.6f, 8, Green);                    // стойка-вертлюг
	Gn.AddPrism(FVector(-6.f, 0.f, 30.f), FVector(-6.f, 0.f, 34.f), 4.f, 4.f, 10, Steel);

	// поворотная часть
	const FVector Pv(-6.f, 0.f, 38.f);
	// короб (ствольная коробка) с крышкой и шарниром
	Gn.AddBox(Pv + T(FVector(-6.f, 0.f, 0.f)), FVector(11.f, 4.6f, 5.2f), Steel, 1.f, R);
	Mt.AddBox(Pv + T(FVector(-6.f, 0.f, 5.6f)), FVector(10.5f, 4.2f, 0.5f), Green, 1.f, R);
	Gn.AddPrism(Pv + T(FVector(4.5f, -4.4f, 5.8f)), Pv + T(FVector(4.5f, 4.4f, 5.8f)), 0.7f, 0.7f, 6, Steel);
	// затыльник с двумя рукоятками и гашеткой
	Gn.AddBox(Pv + T(FVector(-17.5f, 0.f, 0.f)), FVector(0.8f, 4.8f, 5.f), Steel, 1.f, R);
	for (const float Sy : { -1.f, 1.f })
	{
		Gn.AddPrism(Pv + T(FVector(-18.f, Sy * 4.f, 0.f)), Pv + T(FVector(-25.f, Sy * 6.5f, 0.f)), 0.9f, 0.9f, 5, Steel);
		Wd.AddPrism(Pv + T(FVector(-25.f, Sy * 6.5f, -4.f)), Pv + T(FVector(-25.f, Sy * 6.5f, 4.f)), 1.5f, 1.5f, 6, Wood);
	}
	Gn.AddBox(Pv + T(FVector(-20.f, 0.f, 1.f)), FVector(0.4f, 2.f, 1.6f), Brass, 1.f, R);                  // гашетка
	// прицел: рамка с хомутиком
	Gn.AddBox(Pv + T(FVector(-11.f, 0.f, 8.f)), FVector(0.5f, 1.4f, 2.4f), Steel, 1.f, R);
	// гофрированный кожух водяного охлаждения
	const FVector J0 = Pv + T(FVector(5.f, 0.f, 0.5f));
	for (int32 k = 0; k < 18; ++k)
	{
		const FVector A = J0 + T(FVector(k * 3.f, 0.f, 0.f)), C = J0 + T(FVector((k + 1) * 3.f, 0.f, 0.f));
		const float Rr = (k % 2) ? 5.6f : 6.2f;
		Gn.AddPrism(A, C, Rr, Rr, 12, Jacket);
	}
	Gn.AddPrism(J0 + T(FVector(14.f, 0, 5.5f)), J0 + T(FVector(14.f, 0, 8.f)), 1.8f, 1.6f, 8, Brass);      // заливная пробка
	Gn.AddPrism(J0 + T(FVector(40.f, 0, -5.5f)), J0 + T(FVector(40.f, 0, -7.f)), 1.2f, 1.2f, 6, Steel);    // сливная пробка
	Gn.AddBox(J0 + T(FVector(50.f, 0, 6.8f)), FVector(0.5f, 0.3f, 1.4f), Steel, 1.f, R);                  // мушка
	// дульный ускоритель и ствол
	Gn.AddPrism(J0 + T(FVector(54.f, 0, 0)), J0 + T(FVector(60.f, 0, 0)), 4.f, 2.4f, 10, Steel);
	Gn.AddPrism(J0 + T(FVector(60.f, 0, 0)), J0 + T(FVector(66.f, 0, 0)), 2.f, 2.f, 10, Steel);
	Gn.AddPrism(J0 + T(FVector(66.f, 0, 0)), J0 + T(FVector(66.5f, 0, 0)), 1.2f, 1.2f, 8, Rivet);
	// приёмник ленты справа (сама лента — отдельный меш BeltMesh, С111), окно выхода стреляной ленты слева
	Gn.AddBox(Pv + T(FVector(1.f, 6.f, 1.f)), FVector(3.f, 1.6f, 2.6f), Steel, 1.f, R);
	Gn.AddBox(Pv + T(FVector(1.f, -6.f, 1.f)), FVector(2.4f, 1.4f, 2.2f), Steel, 1.f, R);
	// запасная патронная коробка за сложенной лентой (не поворачивается со стволом)
	Mt.AddBox(FVector(-84.f, 60.f, 8.f), FVector(8.f, 12.f, 8.f), Green, 1.f, FRotator(0.f, 8.f, 0.f));
	Gn.AddBox(FVector(-84.f, 60.f, 16.4f), FVector(8.4f, 12.4f, 0.6f), Steel, 1.f, FRotator(0.f, 8.f, 0.f));
	Gn.AddPrism(FVector(-84.f, 52.f, 17.f), FVector(-84.f, 68.f, 17.f), 0.7f, 0.7f, 5, Steel);   // ручка коробки
	(void)Pl;
	(void)Canvas;
	// щиток: две половины с прорезью для прицела, загнуты назад по краям, заклёпки
	for (const float Sy : { -1.f, 1.f })
	{
		const FVector C = Pv + T(FVector(6.f, Sy * 14.f, 2.f));
		Mt.AddBox(C, FVector(0.6f, 12.f, 20.f), Green, 1.f, R + FRotator(0.f, Sy * -14.f, 0.f));
		for (const float Z : { -14.f, 0.f, 14.f })
		{
			Gn.AddBox(C + T(FVector(1.f, Sy * 8.f, Z)), FVector(0.4f, 0.8f, 0.8f), Rivet, 1.f, R);
		}
	}
	Mt.AddBox(Pv + T(FVector(6.f, 0.f, -9.f)), FVector(0.6f, 3.f, 11.f), Green, 1.f, R);                  // перемычка под стволом
	Mt.AddBox(Pv + T(FVector(6.f, 0.f, 17.f)), FVector(0.6f, 3.f, 5.f), Green, 1.f, R);                   // над прорезью
	M.ApplyTo(Mesh);
}

void ATWMachineGun::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>();
	ATWDigGrid* G = GM ? GM->EnsureGrid() : nullptr;
	if (!GM || !G)
	{
		return;
	}
	Mesh->SetVisibility(Faction == GM->GetPlayerFaction() || GM->IsCellVisibleToPlayer(G->WorldToCell(GetActorLocation())), true);   // С111: и лента
	FireHold = FMath::Max(0.f, FireHold - DeltaSeconds);

	// расчёт: ближайший свободный стрелок
	ATWUnit* Gun = Gunner.Get();
	if (Gun && (!Gun->IsActive() || Gun->GetGunPost() != this))
	{
		Gunner = nullptr;
		Gun = nullptr;
	}
	SearchTimer -= DeltaSeconds;
	if (!Gun && SearchTimer <= 0.f && IsAutoCrew())   // С111: у игрока — только по приказу
	{
		SearchTimer = 1.f;
		float Best = 600.f * 600.f;
		ATWUnit* Pick = nullptr;
		for (ATWUnit* U : GM->GetUnits())
		{
			const ETWUnitClass C = U ? U->GetUnitClass() : ETWUnitClass::Ghoul;
			if (U && U->IsActive() && U->GetFaction() == Faction && U->IsIdle() && !U->GetGunPost()
				&& (C == ETWUnitClass::Soldier || C == ETWUnitClass::Engineer || C == ETWUnitClass::Trapper))
			{
				const float D = FVector::DistSquared2D(U->GetActorLocation(), GetActorLocation());
				if (D < Best)
				{
					Best = D;
					Pick = U;
				}
			}
		}
		if (Pick)
		{
			Gunner = Pick;
			Pick->SetGunPost(this);
		}
	}
	if (!Gun || FVector::Dist2D(Gun->GetActorLocation(), GetSeat()) > 60.f)
	{
		return;   // без расчёта не стреляет (и ленту не меняет)
	}

	// С111: смена ленты — вынул пустую, бросил новую на землю, заправил в приёмник, взвёл рукоятку дважды
	if (BeltT >= 0.f)
	{
		const float Was = BeltT;
		BeltT += DeltaSeconds;
		auto Cross = [&](float T0) { return Was < T0 && BeltT >= T0; };
		const FVector Feed = GetActorLocation() + FRotator(0.f, BaseYaw, 0.f).RotateVector(FVector(-5.f, 8.f, 38.f));
		const FVector Floor = GetActorLocation() + FRotator(0.f, BaseYaw, 0.f).RotateVector(FVector(-20.f, 45.f, 5.f));
		if (Cross(0.05f))
		{
			GM->PlaySfx(TEXT("S_MGBeltOut"), Feed, 0.7f, 0.05f);
		}
		if (Cross(0.6f))
		{
			GM->PlaySfx(TEXT("S_MGBeltDrop"), Floor, 0.8f, 0.06f);
		}
		if (Cross(1.6f))
		{
			GM->PlaySfx(TEXT("S_MGBeltFeed"), Feed, 0.75f, 0.05f);
		}
		if (Cross(2.45f) || Cross(2.95f))
		{
			GM->PlaySfx(TEXT("S_MGCock"), Feed, 0.85f, 0.04f);
		}
		if (BeltT >= BeltDur)
		{
			BeltT = -1.f;
			Ammo = BeltCap;
			BurstLeft = 0;
			ShotTimer = 0.25f;
		}
		BuildBelt();
		return;
	}

	// цель в секторе 70°
	ATWUnit* T = Aim.Get();
	auto Valid = [&](const ATWUnit* U)
	{
		if (!U || !U->IsAlive() || U->IsDowned() || !TW::AreEnemies(Faction, U->GetFaction()))
		{
			return false;
		}
		const FVector D = U->GetActorLocation() - GetActorLocation();
		const float Ang = FMath::Abs(FMath::FindDeltaAngleDegrees(BaseYaw, D.Rotation().Yaw));
		return D.SizeSquared2D() < Range * Range && Ang < 35.f && G->HasLineOfSight(GetActorLocation() + FVector(0, 0, 40), U->GetActorLocation() + FVector(0, 0, 100));
	};
	if (!Valid(T))
	{
		T = nullptr;
		float Best = Range * Range;
		for (ATWUnit* U : GM->GetUnits())
		{
			if (Valid(U))
			{
				const float D = FVector::DistSquared2D(U->GetActorLocation(), GetActorLocation());
				if (D < Best)
				{
					Best = D;
					T = U;
				}
			}
		}
		Aim = T;
	}
	if (!T)
	{
		// затишье: неполную ленту стрелок меняет заранее
		NoTargetT += DeltaSeconds;
		if (NoTargetT > 2.5f && Ammo < 30)
		{
			BeltT = 0.f;
			NoTargetT = 0.f;
		}
		return;
	}
	NoTargetT = 0.f;
	const float Want = (T->GetActorLocation() - GetActorLocation()).Rotation().Yaw;
	const float Prev = Yaw;
	Yaw = FMath::FixedTurn(Yaw, Want, 90.f * DeltaSeconds);
	if (FMath::Abs(Prev - Yaw) > 0.5f)
	{
		BuildMesh();
		BuildBelt();
	}
	// С111: очереди чаще и длиннее — 10 выстрелов по 0.075 с, пауза 0.6 с
	ShotTimer -= DeltaSeconds;
	if (ShotTimer > 0.f)
	{
		return;
	}
	if (Ammo <= 0)
	{
		BeltT = 0.f;    // лента кончилась — менять
		GM->PlaySfx(TEXT("S_MGEmpty"), GetActorLocation() + FVector(0, 0, 40), 0.7f, 0.05f);
		return;
	}
	if (BurstLeft <= 0)
	{
		BurstLeft = 10;
	}
	--BurstLeft;
	--Ammo;
	ShotTimer = BurstLeft > 0 ? 0.075f : 0.6f;
	FireHold = 0.2f;
	BuildBelt();
	const FVector Muzzle = GetActorLocation() + FRotator(0.f, BaseYaw, 0.f).RotateVector(FVector(-6.f, 0.f, 38.5f)) + FRotator(0.f, Yaw, 0.f).RotateVector(FVector(71.f, 0.f, 0.f));
	const float Dist = FVector::Dist2D(Muzzle, T->GetActorLocation());
	// пулемёт бьёт сильнее, но разбрасывает — больше промахов (пыль вокруг цели), попадание ощутимо
	float Chance = FMath::Lerp(0.40f, 0.12f, FMath::Clamp(Dist / Range, 0.f, 1.f)) * GM->CoverFactor(T->GetActorLocation(), Muzzle);   // С111: чуть убойнее
	const bool bHit = FMath::FRand() < Chance;
	FVector End = T->GetActorLocation() + FVector(0, 0, FMath::FRandRange(60.f, 150.f));
	if (!bHit)
	{
		End += FVector(FMath::FRandRange(-150.f, 150.f), FMath::FRandRange(-150.f, 150.f), FMath::FRandRange(-70.f, 40.f));
	}
	const FLinearColor C = Faction == ETWFaction::KingsLeave ? FLinearColor(0.85f, 0.6f, 1.f) : FLinearColor(1.f, 0.9f, 0.5f);
	GM->AddTracer(Muzzle, End, C);
	GM->AddEffect(ETWFx::Flash, Muzzle, 26.f, 0.05f);
	GM->PlaySfx(TEXT("S_Rifle2"), Muzzle, 0.5f, 0.12f);
	GM->ScareWildlife(Muzzle, 1500.f);
	// прижимает всех вокруг цели
	for (ATWUnit* U : GM->GetUnits())
	{
		if (U && U->IsAlive() && U->GetFaction() == T->GetFaction() && FVector::DistSquared2D(U->GetActorLocation(), End) < 300.f * 300.f)
		{
			U->AddSuppression(0.09f);
		}
	}
	if (bHit)
	{
		GM->AddEffect(T->GetFaction() == ETWFaction::Infected ? ETWFx::GhoulBlood : ETWFx::Blood, End, 30.f, 0.5f);
		T->TakeHit(22.f * FMath::FRandRange(0.85f, 1.2f), Gun);
	}
	else
	{
		GM->AddEffect(ETWFx::Dust, FVector(End.X, End.Y, 15.f), 26.f, 0.6f);
	}
}


// Бронепоезд


ATWTrain::ATWTrain()
{
	PrimaryActorTick.bCanEverTick = true;
	Mesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Mesh"));
	SetRootComponent(Mesh);
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->SetCastShadow(true);
	// прожектор светит вперёд-вниз на путь, а не на сам паровоз (раньше точечный свет над котлом пересвечивал броню добела)
	USpotLightComponent* Spot = CreateDefaultSubobject<USpotLightComponent>(TEXT("Lamp"));
	Spot->SetInnerConeAngle(12.f);
	Spot->SetOuterConeAngle(32.f);
	Lamp = Spot;
	Lamp->SetupAttachment(Mesh);
	Lamp->SetRelativeLocation(FVector(30.f, 0.f, 205.f));
	Lamp->SetRelativeRotation(FRotator(-18.f, 0.f, 0.f));
	Lamp->SetMobility(EComponentMobility::Movable);
	Lamp->SetCastShadows(false);
	Lamp->SetIntensityUnits(ELightUnits::Candelas);
	Lamp->SetIntensity(140.f);
	Lamp->SetLightColor(FLinearColor(1.f, 0.82f, 0.55f));
	Lamp->SetAttenuationRadius(1600.f);
	// отсвет топки под будкой — тёплое мерцание у колёс
	Firebox = CreateDefaultSubobject<UPointLightComponent>(TEXT("Firebox"));
	Firebox->SetupAttachment(Mesh);
	Firebox->SetRelativeLocation(FVector(-345.f, 0.f, 50.f));
	Firebox->SetMobility(EComponentMobility::Movable);
	Firebox->SetCastShadows(false);
	Firebox->SetIntensityUnits(ELightUnits::Candelas);
	Firebox->SetIntensity(14.f);
	Firebox->SetLightColor(FLinearColor(1.f, 0.42f, 0.12f));
	Firebox->SetAttenuationRadius(320.f);
	Mesh->SetRelativeScale3D(FVector(TrainScale));
}

void ATWTrain::Init(ETWFaction InFaction, const FVector& InStart, const FVector& InStop, const FVector& InDir, const TArray<ETWUnitClass>& InCargo)
{
	Faction = InFaction;
	Start = InStart;
	Stop = InStop;
	Dir = InDir.GetSafeNormal2D();
	Cargo = InCargo;
	SetActorLocation(Start);
	SetActorRotation(Dir.Rotation());
	BuildMesh();
	if (ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>())
	{
		GM->PlaySfx(TEXT("S_TrainWhistle"), Stop, 1.f, 0.03f);
	}
}

bool ATWTrain::BlocksSegment(const FVector& A, const FVector& B, float Margin) const
{
	// корпус в осях поезда: нос в 0, вагон до -1070, борта ±76 (всё ×TrainScale)
	const FVector P = GetActorLocation();
	const FVector Side(-Dir.Y, Dir.X, 0.f);
	const FVector2D a(FVector::DotProduct(A - P, Dir), FVector::DotProduct(A - P, Side));
	const FVector2D b(FVector::DotProduct(B - P, Dir), FVector::DotProduct(B - P, Side));
	const float X0 = -1070.f * TrainScale - Margin, X1 = 45.f * TrainScale + Margin;
	const float Y1 = 76.f * TrainScale + Margin, Y0 = -Y1;
	if (a.X > X0 && a.X < X1 && a.Y > Y0 && a.Y < Y1)
	{
		return false;
	}
	// отсечение Лианга-Барски
	const FVector2D d = b - a;
	const double Pp[4] = { -d.X, d.X, -d.Y, d.Y };
	const double Qq[4] = { a.X - X0, X1 - a.X, a.Y - Y0, Y1 - a.Y };
	double T0 = 0.0, T1 = 1.0;
	for (int32 i = 0; i < 4; ++i)
	{
		if (FMath::Abs(Pp[i]) < 1e-4f)
		{
			if (Qq[i] < 0.f)
			{
				return false;
			}
			continue;
		}
		const double R = Qq[i] / Pp[i];
		if (Pp[i] < 0.f)
		{
			if (R > T1)
			{
				return false;
			}
			T0 = FMath::Max(T0, R);
		}
		else
		{
			if (R < T0)
			{
				return false;
			}
			T1 = FMath::Min(T1, R);
		}
	}
	return T0 <= T1;
}

void ATWTrain::BuildMesh()
{
	TWTrain::BuildExterior(Mesh, Faction == ETWFaction::KingsLeave, false, true);
}

void ATWTrain::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>();
	ATWDigGrid* G = GM ? GM->EnsureGrid() : nullptr;
	if (!GM || !G)
	{
		return;
	}
	const float Dt = FMath::Min(DeltaSeconds, 0.05f);
	StateTime += Dt;
	FVector P = GetActorLocation();
	if (State == 0)
	{
		// подъезд: тормозит к точке остановки
		const float Dist = FVector::DotProduct(Stop - P, Dir);
		Speed = TWTrain::ApproachSpeed(Dist);
		P += Dir * FMath::Min(Speed * Dt, FMath::Max(0.f, Dist));
		if (Dist <= 2.f)
		{
			State = 1;
			GM->AddPing(Faction, GetActorLocation() + FVector(0, 0, 250), TEXT("I_EvTrain"), FLinearColor::White, 3.f);   // подкрепление прибыло
			StateTime = 0.f;
			Speed = 0.f;
			GM->PlaySfx(TEXT("S_GasHiss"), P, 0.8f, 0.1f);   // тормоза — пар
		}
	}
	else if (State == 1)
	{
		// высадка через двери вагона, по очереди с обеих сторон
		UnloadTimer -= Dt;
		if (StateTime > 0.8f && Unloaded < Cargo.Num() && UnloadTimer <= 0.f)
		{
			UnloadTimer = 0.42f;
			// бойцы выпрыгивают из дверей броневагона по очереди с обеих сторон, приземляются в шаге от борта
			const FVector Side(-Dir.Y, Dir.X, 0.f);
			float ExitSide = (Unloaded % 2) ? 1.f : -1.f;
			const FVector DoorC = P - Dir * (790.f * TrainScale) + Dir * FMath::FRandRange(-20.f, 20.f);
			FVector To = DoorC + Side * ExitSide * (74.f * TrainScale + 110.f) + Dir * FMath::FRandRange(-45.f, 45.f);
			FIntPoint Cell = G->WorldToCell(To);
			if (!G->IsOpen(Cell))
			{
				To = DoorC - Side * ExitSide * (74.f * TrainScale + 110.f);
				Cell = G->WorldToCell(To);
				if (G->IsOpen(Cell))
				{
					ExitSide = -ExitSide;
				}
				else
				{
					Cell = G->WorldToCell(DoorC);
					To = DoorC;
				}
			}
			if (ATWUnit* U = GM->SpawnUnit(Faction, Cargo[Unloaded], Cell))
			{
				const FVector From = DoorC + Side * ExitSide * (74.f * TrainScale);
				const float GroundZ = U->GetActorLocation().Z;
				U->StartDrop(FVector(From.X, From.Y, GroundZ + 58.f * TrainScale), FVector(To.X, To.Y, GroundZ), 0.5f);
				TArray<FIntPoint> Cells;
				G->CollectOpenCellsNear(G->GetBaseCell(Faction), 14, Cells);
				// место сбора — по ту же сторону путей, куда спрыгнул: не надо обходить поезд
				TArray<FIntPoint> SameSide;
				for (const FIntPoint& C : Cells)
				{
					if (FVector::DotProduct(G->CellToWorld(C) - P, Side) * ExitSide > 120.f)
					{
						SameSide.Add(C);
					}
				}
				const TArray<FIntPoint>& Pick = SameSide.Num() > 0 ? SameSide : Cells;
				if (Pick.Num() > 0)
				{
					U->CommandMoveTo(Pick[FMath::RandRange(0, Pick.Num() - 1)], false);   // если путь через пути — подождёт, пока поезд уйдёт
				}
			}
			++Unloaded;
		}
		if (Unloaded >= Cargo.Num() && StateTime > 2.f + Cargo.Num() * 0.45f)
		{
			State = 2;
			StateTime = 0.f;
			GM->PlaySfx(TEXT("S_TrainWhistle"), P, 1.f, 0.03f);
		}
	}
	else
	{
		// обратно в тоннель задним ходом
		Speed = FMath::Min(900.f, Speed + 300.f * Dt);
		P -= Dir * Speed * Dt;
		if (FVector::DotProduct(P - Start, Dir) <= 0.f)
		{
			GM->OnTrainGone(Faction);
			Destroy();
			return;
		}
	}
	SetActorLocation(P);
	// дым из трубы и пар у колёс, «чух-чух» на ходу
	SmokeTimer -= Dt;
	if (SmokeTimer <= 0.f)
	{
		SmokeTimer = Speed > 50.f ? 0.12f : 0.4f;
		const FVector Chim = P + Dir * (-80.f * TrainScale) + FVector(0, 0, 282.f * TrainScale);
		GM->AddEffect(ETWFx::Smoke, Chim, Speed > 50.f ? 70.f : 45.f, 2.5f);
		if (Speed > 50.f && FMath::FRand() < 0.4f)
		{
			GM->AddEffect(ETWFx::Dust, P - Dir * 200.f + FVector(0, 0, 30.f), 50.f, 1.f);
		}
	}
	ChugTimer -= Dt;
	if (Speed > 30.f && ChugTimer <= 0.f)
	{
		ChugTimer = FMath::Clamp(120.f / Speed, 0.12f, 0.8f);
		GM->PlaySfx(TEXT("S_TrainChug"), P - Dir * 100.f, 0.7f, 0.08f);
	}
	// видно, только если клетка паровоза видна (или это свой поезд и он уже на карте)
	const FIntPoint C = G->WorldToCell(P - Dir * 400.f);
	Mesh->SetVisibility(G->IsInside(C) && (Faction == GM->GetPlayerFaction() || GM->IsCellVisibleToPlayer(C)));
	Lamp->SetVisibility(Mesh->IsVisible());
	Firebox->SetVisibility(Mesh->IsVisible());
	Firebox->SetIntensity(11.f + 6.f * FMath::Abs(FMath::Sin(StateTime * 7.3f) * FMath::Sin(StateTime * 3.1f + 1.f)));
}


// Гильзы и обоймы


ATWCasings::ATWCasings()
{
	PrimaryActorTick.bCanEverTick = true;
	Mesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Mesh"));
	SetRootComponent(Mesh);
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->SetCastShadow(false);
}

void ATWCasings::Add(const FVector& Pos, const FVector& Vel, uint8 Kind)
{
	if (Items.Num() >= 90)
	{
		Items.RemoveAt(0);
	}
	FItem I;
	I.Pos = Pos;
	I.Vel = Vel;
	I.Kind = Kind;
	I.Rot = FRotator(FMath::FRandRange(0.f, 360.f), FMath::FRandRange(0.f, 360.f), 0.f);
	I.Spin = FRotator(FMath::FRandRange(-900.f, 900.f), FMath::FRandRange(-600.f, 600.f), FMath::FRandRange(-900.f, 900.f));
	Items.Add(I);
	bDirty = true;
}

void ATWCasings::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>();
	ATWDigGrid* G = GM ? GM->EnsureGrid() : nullptr;
	const float Dt = FMath::Min(DeltaSeconds, 0.05f);
	const float Floor = (G ? G->GetActorLocation().Z : 0.f) + 0.8f;
	SoundGate = FMath::Max(0.f, SoundGate - Dt);
	bool bMoving = false;
	for (int32 i = Items.Num() - 1; i >= 0; --i)
	{
		FItem& I = Items[i];
		I.Life += Dt;
		if (I.Life > 26.f)
		{
			Items.RemoveAt(i);
			bDirty = true;
			continue;
		}
		if (I.bRest)
		{
			continue;
		}
		bMoving = true;
		I.Vel.Z -= 980.f * Dt;
		FVector Next = I.Pos + I.Vel * Dt;
		// стена: отскок по горизонтали
		if (G && !G->IsOpen(G->WorldToCell(Next)))
		{
			I.Vel.X *= -0.4f;
			I.Vel.Y *= -0.4f;
			Next = I.Pos + FVector(0.f, 0.f, I.Vel.Z * Dt);
		}
		I.Pos = Next;
		I.Rot += I.Spin * Dt;
		if (I.Pos.Z <= Floor)
		{
			I.Pos.Z = Floor;
			const float Impact = -I.Vel.Z;
			I.Vel.Z = Impact * 0.32f;
			I.Vel.X *= 0.55f;
			I.Vel.Y *= 0.55f;
			I.Spin *= 0.5f;
			++I.Bounces;
			// звон о камень: первые касания, не чаще ~12 раз в секунду на всех
			if (GM && Impact > 60.f && I.Bounces <= 1 && SoundGate <= 0.f)   // С111: тише и реже — толпа звенела гильзами на нервы
			{
				SoundGate = 0.16f;
				static const TCHAR* Tinks[3] = { TEXT("S_CasingTink0"), TEXT("S_CasingTink1"), TEXT("S_CasingTink2") };
				const TCHAR* Snd = I.Kind == 1 ? (FMath::RandBool() ? TEXT("S_ShellDrop0") : TEXT("S_ShellDrop1"))
					: (I.Kind == 3 ? TEXT("S_ClipDrop") : Tinks[FMath::RandRange(0, 2)]);
				GM->PlaySfx(Snd, I.Pos, I.Kind == 2 ? 0.14f : 0.2f, 0.12f);
			}
			if (I.Bounces >= 3 || Impact < 40.f)
			{
				// лёг на бок
				I.bRest = true;
				I.Vel = FVector::ZeroVector;
				I.Rot = FRotator(0.f, I.Rot.Yaw, 90.f);
				bDirty = true;
			}
		}
	}
	if (bMoving || bDirty)
	{
		Rebuild();
	}
}

void ATWCasings::Rebuild()
{
	bDirty = false;
	FTWSurfMesh M(10.f);
	FTWMeshBuilder& Gn = M[ETWSurf::Gun];
	FTWMeshBuilder& Pl = M[ETWSurf::Plain];
	const FLinearColor Brass(0.62f, 0.44f, 0.16f), Red(0.42f, 0.06f, 0.04f), Steel(0.25f, 0.25f, 0.24f);
	constexpr float K = 1.4f;   // чуть крупнее настоящих — видно с камеры RTS
	for (const FItem& I : Items)
	{
		const float Fade = FMath::Clamp((26.f - I.Life) / 1.5f, 0.f, 1.f);
		if (Fade <= 0.f)
		{
			continue;
		}
		const FQuat Q = I.Rot.Quaternion();
		auto P = [&](float X, float Y, float Z) { return I.Pos + Q.RotateVector(FVector(X, Y, Z) * K * Fade); };
		switch (I.Kind)
		{
		case 0:
			Gn.AddPrism(P(-2.7f, 0, 0), P(1.6f, 0, 0), 0.6f * K * Fade, 0.6f * K * Fade, 6, Brass);
			Gn.AddPrism(P(1.6f, 0, 0), P(2.7f, 0, 0), 0.6f * K * Fade, 0.35f * K * Fade, 6, Brass * 0.9f);
			break;
		case 1:
			Pl.AddPrism(P(-3.2f, 0, 0), P(1.8f, 0, 0), 1.0f * K * Fade, 1.0f * K * Fade, 8, Red);
			Gn.AddPrism(P(1.8f, 0, 0), P(3.3f, 0, 0), 1.05f * K * Fade, 1.05f * K * Fade, 8, Brass);
			break;
		case 2:
			Gn.AddPrism(P(-1.9f, 0, 0), P(1.9f, 0, 0), 0.5f * K * Fade, 0.5f * K * Fade, 6, Brass);
			break;
		default:
			Gn.AddBox(P(0, 0, 0), FVector(2.3f, 0.7f, 0.15f) * K * Fade, Steel, 1.f, I.Rot);
			break;
		}
	}
	M.ApplyTo(Mesh);
}
