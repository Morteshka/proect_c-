#include "TWGrenade.h"
#include "TWGameMode.h"
#include "TWDigGrid.h"
#include "TWUnit.h"
#include "TWMeshBuilder.h"
#include "ProceduralMeshComponent.h"
#include "Engine/World.h"

ATWGrenade::ATWGrenade()
{
	PrimaryActorTick.bCanEverTick = true;
	Mesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Mesh"));
	SetRootComponent(Mesh);
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->SetCastShadow(true);
}

void ATWGrenade::BuildMesh()
{
	// текстурные поверхности — дерево с волокнами (ручка), воронёная сталь с потёртостями (банка, «яйцо»),
	// краска и трафарет цветом поверх; мелкие детали (шнур, кольцо, фарфоровый шарик) — цвет вершин
	FTWSurfMesh M(20.f);
	FTWMeshBuilder& Wd = M[ETWSurf::Wood];
	FTWMeshBuilder& Gn = M[ETWSurf::Gun];
	FTWMeshBuilder& Pl = M[ETWSurf::Plain];
	if (Faction == ETWFaction::KingsLeave)
	{
		// колотушка: деревянная ручка, стальная обойма-переходник, банка с фиолетовой полосой и трафаретом, крышка со шнуром
		const FLinearColor Wood(0.62f, 0.42f, 0.24f), Can(0.32f, 0.33f, 0.3f), Ferr(0.22f, 0.22f, 0.21f);
		Wd.AddPrism(FVector(-13.f, 0, 0), FVector(3.f, 0, 0), 1.65f, 1.8f, 10, Wood);
		Gn.AddPrism(FVector(-14.2f, 0, 0), FVector(-13.f, 0, 0), 1.95f, 1.95f, 10, Ferr);                // донная крышка ручки
		Gn.AddPrism(FVector(2.5f, 0, 0), FVector(4.f, 0, 0), 2.1f, 2.1f, 10, Ferr);                       // обойма на стыке
		Gn.AddPrism(FVector(4.f, 0, 0), FVector(11.8f, 0, 0), 3.4f, 3.4f, 14, Can);                       // банка
		Gn.AddPrism(FVector(11.8f, 0, 0), FVector(12.8f, 0, 0), 3.4f, 3.0f, 14, Can * 0.85f);              // скос верха
		Gn.AddPrism(FVector(3.6f, 0, 0), FVector(4.3f, 0, 0), 3.55f, 3.55f, 14, Ferr);                    // закатка шва
		Pl.AddPrism(FVector(5.2f, 0, 0), FVector(6.4f, 0, 0), 3.47f, 3.47f, 14, FLinearColor(0.3f, 0.08f, 0.42f));   // фиолетовая полоса
		for (int32 k = 0; k < 3; ++k)
		{
			Pl.AddBox(FVector(8.2f + k * 1.3f, 0.f, 3.42f), FVector(0.45f, 1.2f, 0.05f), FLinearColor(0.85f, 0.82f, 0.7f));   // трафарет
		}
		Pl.AddPrism(FVector(-14.2f, 0, 0), FVector(-15.6f, 0, 0), 0.25f, 0.25f, 4, FLinearColor(0.75f, 0.7f, 0.55f));   // шнур
		Pl.AddPrism(FVector(-15.6f, 0, 0), FVector(-16.6f, 0, 0), 0.6f, 0.6f, 8, FLinearColor(0.9f, 0.88f, 0.84f));    // фарфоровый шарик
	}
	else
	{
		// «яйцо»: латунь с поясами насечки, гладкий пояс с маркировкой, головка запала, рычаг-ложка и кольцо чеки
		const FLinearColor Brass(0.7f, 0.52f, 0.24f), Dark(0.32f, 0.23f, 0.11f);
		Gn.AddPrism(FVector(-4.6f, 0, 0), FVector(-3.0f, 0, 0), 1.2f, 3.0f, 14, Brass * 0.85f);
		Gn.AddPrism(FVector(-3.0f, 0, 0), FVector(2.6f, 0, 0), 3.0f, 3.6f, 14, Brass);
		Gn.AddPrism(FVector(2.6f, 0, 0), FVector(4.8f, 0, 0), 3.6f, 1.7f, 14, Brass * 0.9f);
		for (const float X : { -2.6f, -1.2f, 1.6f, 3.0f })
		{
			Gn.AddPrism(FVector(X, 0, 0), FVector(X + 0.35f, 0, 0), 3.75f, 3.75f, 14, Dark);                  // поперечная насечка
		}
		for (int32 k = 0; k < 8; ++k)
		{
			const float A = k * 45.f;
			const FVector R = FRotator(0.f, 0.f, A).RotateVector(FVector(0.f, 0.f, 3.55f));
			Gn.AddBox(FVector(0.2f, 0, 0) + R, FVector(3.2f, 0.18f, 0.18f), Dark, 1.f, FRotator(0.f, 0.f, A));   // продольная насечка
		}
		Pl.AddPrism(FVector(-0.3f, 0, 0), FVector(0.7f, 0, 0), 3.62f, 3.62f, 14, FLinearColor(0.42f, 0.38f, 0.3f));   // гладкий пояс маркировки
		Gn.AddPrism(FVector(4.8f, 0, 0), FVector(6.8f, 0, 0), 1.05f, 1.05f, 8, FLinearColor(0.5f, 0.48f, 0.44f));       // головка запала
		Gn.AddBox(FVector(1.0f, 0.f, 3.95f), FVector(4.6f, 0.75f, 0.2f), FLinearColor(0.4f, 0.38f, 0.35f), 1.f, FRotator(-6.f, 0.f, 0.f));   // рычаг-ложка
		Pl.AddRing(FVector(6.9f, 1.4f, 0), 0.8f, 1.5f, 10, FLinearColor(0.82f, 0.78f, 0.66f));                                       // кольцо чеки
	}
	M.ApplyTo(Mesh);
}

void ATWGrenade::Launch(ATWUnit* InThrower, ETWFaction InFaction, const FVector& Start, const FVector& Velocity, float InFuse)
{
	Thrower = InThrower;
	Faction = InFaction;
	Vel = Velocity;
	Fuse = InFuse;
	SetActorLocation(Start);
	SetActorRotation(Velocity.Rotation());
	Spin = FRotator(FMath::FRandRange(500.f, 900.f), FMath::FRandRange(-120.f, 120.f), FMath::FRandRange(-300.f, 300.f));
	BuildMesh();
}

void ATWGrenade::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	ATWGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<ATWGameMode>() : nullptr;
	ATWDigGrid* Grid = GM ? GM->EnsureGrid() : nullptr;
	if (!GM || !Grid)
	{
		Destroy();
		return;
	}
	const float Dt = FMath::Min(DeltaSeconds, 0.05f);
	Age += Dt;
	Fuse -= Dt;

	if (!bResting)
	{
		// полёт: шаги по 1/120 с, чтобы не проскакивать стены
		const int32 Steps = FMath::Max(1, FMath::CeilToInt(Dt * 120.f));
		const float H = Dt / Steps;
		FVector P = GetActorLocation();
		for (int32 s = 0; s < Steps; ++s)
		{
			Vel.Z -= 980.f * H;
			FVector N = P + Vel * H;
			// стены: какая ось упёрлась — та и отражается
			if (!Grid->IsOpen(Grid->WorldToCell(N)))
			{
				const bool bX = !Grid->IsOpen(Grid->WorldToCell(FVector(N.X, P.Y, P.Z)));
				const bool bY = !Grid->IsOpen(Grid->WorldToCell(FVector(P.X, N.Y, P.Z)));
				if (bX || (!bX && !bY)) { Vel.X = -Vel.X * 0.42f; N.X = P.X; }
				if (bY || (!bX && !bY)) { Vel.Y = -Vel.Y * 0.42f; N.Y = P.Y; }
				Vel.Z *= 0.8f;
				Spin = Spin * 0.7f;
				if (Vel.Size() > 250.f)
				{
					GM->PlaySfx(TEXT("S_ShieldHit1"), N, 0.18f, 0.25f);
				}
			}
			// потолок
			if (N.Z > Grid->WallHeight * 0.92f && Vel.Z > 0.f)
			{
				Vel.Z = -Vel.Z * 0.35f;
				N.Z = Grid->WallHeight * 0.92f;
			}
			// пол
			if (N.Z < 3.5f)
			{
				N.Z = 3.5f;
				if (Vel.Z < 0.f)
				{
					if (!bLanded || Vel.Z < -150.f)
					{
						GM->AddEffect(ETWFx::Dust, N + FVector(0, 0, 8.f), 16.f, 0.5f);
					}
					bLanded = true;
					Vel.Z = -Vel.Z * 0.3f;
					Vel.X *= 0.55f; Vel.Y *= 0.55f;
					Spin = Spin * 0.5f;
					if (Vel.Z < 70.f)
					{
						Vel.Z = 0.f;
					}
				}
				// катится и тормозит
				const float Fr = FMath::Max(0.f, 1.f - 4.f * H);
				Vel.X *= Fr; Vel.Y *= Fr;
				if (Vel.Size2D() < 12.f && FMath::Abs(Vel.Z) < 1.f)
				{
					Vel = FVector::ZeroVector;
					bResting = true;
					break;
				}
			}
			P = N;
		}
		SetActorLocation(P);
		if (!bResting)
		{
			AddActorLocalRotation(Spin * Dt);
		}
		else
		{
			// улеглась на бок
			SetActorRotation(FRotator(0.f, GetActorRotation().Yaw, 90.f * (Faction == ETWFaction::QueensDecree ? 1.f : 0.f)));
		}
	}

	// дымок запала и искорка — граната заметна даже сверху
	FxTimer -= Dt;
	if (FxTimer <= 0.f)
	{
		FxTimer = 0.07f;
		const FVector P = GetActorLocation();
		GM->AddEffect(ETWFx::Flash, P + FVector(0, 0, 4.f), 7.f + 3.f * FMath::FRand(), 0.06f);
		GM->AddEffect(ETWFx::Dust, P + FVector(0, 0, 10.f), 9.f, 0.7f);
	}
	if (ATWDigGrid* G = GM->EnsureGrid())
	{
		Mesh->SetVisibility(GM->IsCellVisibleToPlayer(G->WorldToCell(GetActorLocation())));
	}

	if (StoryVictims.IsEmpty() && !bWarned && (Age > 0.85f || (bLanded && Age > 0.5f)))
	{
		bWarned = true;
		WarnNearby();
	}
	if (Fuse <= 0.f)
	{
		Explode();
	}
}

void ATWGrenade::WarnNearby()
{
	ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>();
	if (!GM)
	{
		return;
	}
	const FVector P = GetActorLocation();
	ATWUnit* Shouter = nullptr;
	float Best = WarnRadius * 1.3f;
	for (ATWUnit* U : GM->GetUnits())
	{
		if (!U || !U->IsActive() || U->GetFaction() == ETWFaction::Infected)
		{
			continue;
		}
		const float D = FVector::Dist2D(U->GetActorLocation(), P);
		if (D < WarnRadius)
		{
			U->ReactToGrenade(P, Fuse);
		}
		if (D < Best && U != Thrower.Get())
		{
			Best = D;
			Shouter = U;
		}
	}
	if (Shouter)
	{
		GM->GetBarks().Say(*GM, Shouter, ETWBark::GrenadeWarn);
	}
}

void ATWGrenade::Explode()
{
	ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>();
	if (GM)
	{
		const FVector P = GetActorLocation();
		if (StoryVictims.IsEmpty())
		{
			GM->GrenadeBlast(P, BlastRadius, BlastDamage, Thrower.Get());
		}
		else
		{
			GM->ExplodeAt(P, BlastRadius, 0.f, Thrower.Get(), false);
			for (const TWeakObjectPtr<ATWUnit>& Victim : StoryVictims)
			{
				if (Victim.IsValid() && Victim->IsAlive()) { Victim->StoryKill(); }
			}
			UE_LOG(LogTemp, Log, TEXT("TWStory: corner grenade detonated at %s (%d scripted targets)"), *P.ToCompactString(), StoryVictims.Num());
		}
	}
	Destroy();
}
