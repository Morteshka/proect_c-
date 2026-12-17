#include "TWCapturePoint.h"
#include "TWDigGrid.h"
#include "TWUnit.h"
#include "TWGameMode.h"
#include "TWMeshBuilder.h"
#include "ProceduralMeshComponent.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"

ATWCapturePoint::ATWCapturePoint()
{
	PrimaryActorTick.bCanEverTick = true;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	FlagMesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Flag"));
	FlagMesh->SetupAttachment(Root);
	FlagMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);

	RingMesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Ring"));
	RingMesh->SetupAttachment(Root);
	RingMesh->SetRelativeLocation(FVector(0, 0, 2));
	RingMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	RingMesh->SetCastShadow(false);
}

void ATWCapturePoint::InitPoint(ATWDigGrid* InGrid, const FIntPoint& InCell, int32 InIndex)
{
	Grid = InGrid;
	Cell = InCell;
	Index = InIndex;
	if (Grid.IsValid())
	{
		SetActorLocation(Grid->CellToWorld(Cell));
	}
	RefreshVisual();
}

int32 ATWCapturePoint::CountUnits(ETWFaction Faction) const
{
	return UnitCounts[static_cast<int32>(Faction)];
}

void ATWCapturePoint::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>();
	if (!GM)
	{
		return;
	}

	UnitCounts[0] = UnitCounts[1] = UnitCounts[2] = 0;
	const FVector Center = GetActorLocation();
	for (const ATWUnit* Unit : GM->GetUnits())
	{
		if (Unit && Unit->IsActive() && FVector::Dist2D(Unit->GetActorLocation(), Center) <= CaptureRadius)
		{
			++UnitCounts[static_cast<int32>(Unit->GetFaction())];
		}
	}

	const int32 Kings = CountUnits(ETWFaction::KingsLeave);
	const int32 Queens = CountUnits(ETWFaction::QueensDecree);
	bHasOrcs = CountUnits(ETWFaction::Infected) > 0;
	bContested = bHasOrcs ? (Kings + Queens > 0) : (Kings > 0 && Queens > 0);

	constexpr int32 MaxCapturingUnits = 3;
	if (!bHasOrcs && !bContested)
	{
		const int32 Advantage = FMath::Clamp(Kings - Queens, -MaxCapturingUnits, MaxCapturingUnits);
		Control = FMath::Clamp(Control + CaptureSpeedPerUnit * Advantage * DeltaSeconds, -1.f, 1.f);
	}

	// Ноль снимает прежний флаг. Новый появляется только на краю шкалы.
	ETWFaction NewOwner = OwnerFaction;
	if (Control >= 1.f)                                                      NewOwner = ETWFaction::KingsLeave;
	else if (Control <= -1.f)                                                NewOwner = ETWFaction::QueensDecree;
	else if (OwnerFaction == ETWFaction::KingsLeave && Control <= 0.f)      NewOwner = ETWFaction::Infected;
	else if (OwnerFaction == ETWFaction::QueensDecree && Control >= 0.f)    NewOwner = ETWFaction::Infected;

	if (NewOwner != OwnerFaction)
	{
		OwnerFaction = NewOwner;
		RefreshVisual();
		GM->OnPointOwnerChanged(this);
	}

	// Флаг слегка колышется
	FlagWave += DeltaSeconds;
	FlagMesh->SetRelativeRotation(FRotator(0.f, FMath::Sin(FlagWave * 1.3f) * 6.f, 0.f));
}

void ATWCapturePoint::RefreshVisual()
{
	// нейтральная точка — кость/пепел, а не цвет заражённых
	const bool bNeutral = OwnerFaction == ETWFaction::Infected;
	const FLinearColor Color = bNeutral ? FLinearColor(0.42f, 0.39f, 0.34f) : TW::FactionColor(OwnerFaction);
	const FLinearColor Dark(Color.R * 0.35f, Color.G * 0.35f, Color.B * 0.35f);

	{
		FTWMeshBuilder B;
		B.AddBox(FVector(0, 0, 8), FVector(40, 40, 8), FLinearColor(0.1f, 0.09f, 0.08f), 0.8f);   // постамент
		B.AddBox(FVector(0, 0, 150), FVector(3.5f, 3.5f, 140), FLinearColor(0.18f, 0.1f, 0.05f)); // древко
		B.AddBox(FVector(0, 0, 295), FVector(6, 6, 6), FLinearColor(0.7f, 0.5f, 0.1f), 0.f);      // навершие
		B.AddBox(FVector(0, 48, 245), FVector(1.5f, 45, 35), Color);                                // полотнище
		B.AddBox(FVector(0, 48, 205), FVector(1.6f, 45, 4), Dark);
		B.ApplyTo(FlagMesh, false);
	}
	{
		// кольцо — пунктир (как размеченная мелом граница), не сплошная белая полоса
		FTWMeshBuilder B;
		B.SetBakeLighting(false);
		const int32 Dashes = 40;
		const float R0 = CaptureRadius - 12.f, R1 = CaptureRadius;
		for (int32 i = 0; i < Dashes; ++i)
		{
			const float A0 = 2.f * PI * i / Dashes;
			const float Step = 2.f * PI / Dashes * 0.6f / 2.f;
			for (int32 k = 0; k < 2; ++k)
			{
				const float Aa = A0 + Step * k, Ab = A0 + Step * (k + 1);
				const FVector Da(FMath::Cos(Aa), FMath::Sin(Aa), 0.f), Db(FMath::Cos(Ab), FMath::Sin(Ab), 0.f);
				B.AddQuad(Da * R0, Da * R1, Db * R1, Db * R0, Color, FVector::UpVector);
			}
		}
		B.AddRing(FVector(0, 0, 1), 60.f, 70.f, 20, Dark);
		B.ApplyTo(RingMesh, false);
		if (!RingMID)
		{
			if (UMaterialInterface* Glow = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/TunnelWar/Materials/M_TWGlow.M_TWGlow"), nullptr, LOAD_NoWarn | LOAD_Quiet))
			{
				RingMID = UMaterialInstanceDynamic::Create(Glow, this);
			}
		}
		if (RingMID)
		{
			RingMID->SetScalarParameterValue(TEXT("Glow"), bNeutral ? 0.7f : 1.1f);
			RingMesh->SetMaterial(0, RingMID);
		}
	}
}
