#include "TWDigGrid.h"
#include "TWPerf.h"
#include "TWTrain.h"
#include "TWPathfinder.h"
#include "TWMeshBuilder.h"
#include "TWUnit.h"
#include "TWGameMode.h"
#include "ProceduralMeshComponent.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Texture.h"
#include "Components/BoxComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	constexpr float CitadelCutWallHeight = 118.f;
	constexpr float StoryDoorOpenAngle = 88.f;
	constexpr float StoryDoorPassAngle = 72.f;
	constexpr float StoryDoorUseRange = 225.f;
	constexpr float StoryDoorApproachRange = 130.f;
	constexpr float StoryDoorPlayerWidth = 34.f;
	struct FRubbleBlock { float X, Y, Z, RadiusX, RadiusY, Height; };
	// In a 2 m cell, X runs toward the supporting wall. Foundation slabs share
	// the floor; the upper blocks bed into their shoulders and overlap the wall.
	constexpr FRubbleBlock RubbleBlocks[] = {
		{ 29, -15, -12, 83, 78, 135 }, { -45, 28, -9, 57, 65, 85 },
		{ 42, 61, -9, 72, 44, 104 }, { -29, -62, -8, 55, 40, 72 },
		{ 68, -67, -12, 46, 49, 86 }, { 51, -7, 76, 69, 63, 127 },
		{ -10, 43, 48, 48, 42, 81 }, { 20, -55, 47, 53, 39, 85 },
		{ 58, 2, 147, 46, 48, 83 }, { -73, -22, -5, 22, 29, 31 },
		{ -72, 68, -5, 25, 26, 33 }, { -71, -75, -5, 19, 20, 24 },
		{ 7, 83, -4, 24, 18, 29 }, { -48, -88, -4, 17, 12, 17 },
	};
	constexpr int32 StoryStoneCount = UE_ARRAY_COUNT(RubbleBlocks);

	bool IsRubbleCell(TCHAR Symbol) { return Symbol == TEXT('~') || Symbol == TEXT('%'); }
	bool IsFortWall(TCHAR Symbol) { return Symbol == TEXT('|') || Symbol == TEXT(';'); }
	bool NeedsBlast(TCHAR Symbol) { return Symbol == TEXT('*') || Symbol == TEXT(';'); }

	constexpr float GateSwingTravel = 210.f;
	constexpr float EnginePivotX = 570.f * TWTrain::BattleScale * 1.12f;
	constexpr float CoachCouplerX = 290.f * TWTrain::BattleScale * 1.12f;
	// The leading buffer is 18 cm in front of the locomotive origin.
	// It hits the near steel face of the gate, 6.5 cm before the hinge axis.
	float GateContactOffset(float GateOffset)
	{
		return GateOffset - 6.5f - (18.f - TWTrain::CoachCenterX) * TWTrain::StoryScale.X;
	}

	// Absolute positions avoid accumulating integration error at low frame rates.
	// Keep speed through both leaves, then ease all the way to rest on the siding.
	float GateRunPosition(double Seconds, float Contact, float Stop, float& Speed)
	{
		constexpr double Acceleration = 220., MaxSpeed = 900.;
		const double BrakeAt = FMath::Clamp<double>(Contact+GateSwingTravel, Stop*.05, Stop*.94);
		const double Peak = FMath::Min(MaxSpeed,FMath::Sqrt(2.*Acceleration*BrakeAt));
		const double RampTime = Peak/Acceleration;
		const double RampDistance = Peak*RampTime*.5;
		const double BrakeTime = RampTime+(BrakeAt-RampDistance)/Peak;
		if (Seconds < RampTime)
		{
			Speed = Acceleration*Seconds;
			return .5*Acceleration*Seconds*Seconds;
		}
		if (Seconds < BrakeTime)
		{
			Speed = Peak;
			return RampDistance+Peak*(Seconds-RampTime);
		}
		const double Duration = 2.*(Stop-BrakeAt)/Peak;
		const double Left = FMath::Clamp(1.-(Seconds-BrakeTime)/Duration,0.,1.);
		Speed = Peak*Left;
		return Stop-(Stop-BrakeAt)*Left*Left;
	}

	float StoryStoneDelay(int32 Stone)
	{
		return Stone * 0.034f;
	}

	uint32 HashCell(int32 X, int32 Y, int32 Salt)
	{
		uint32 H = static_cast<uint32>(X) * 73856093u ^ static_cast<uint32>(Y) * 19349663u ^ static_cast<uint32>(Salt) * 83492791u;
		H ^= H >> 13;
		H *= 0x5bd1e995u;
		H ^= H >> 15;
		return H;
	}

	float Rand01(int32 X, int32 Y, int32 Salt)
	{
		return static_cast<float>(HashCell(X, Y, Salt) & 0xFFFF) / 65535.f;
	}

	FLinearColor Vary(const FLinearColor& C, float Amount, int32 X, int32 Y, int32 Salt)
	{
		const float K = 1.f + (Rand01(X, Y, Salt) - 0.5f) * 2.f * Amount;
		return FLinearColor(C.R * K, C.G * K, C.B * K, 1.f);
	}

	void AddFortWall(const FIntPoint& Cell, float Size, bool bSeam, FTWMeshBuilder& Stone, FTWMeshBuilder& Metal)
	{
		const float X = (Cell.X + .5f) * Size, Y = Cell.Y * Size;
		const FLinearColor Mortar(.23f,.23f,.21f), Block(.64f,.60f,.52f), Cap(.73f,.70f,.63f);
		const FLinearColor Iron(.17f,.19f,.20f), Rivet(.34f,.32f,.28f);
		// The dark core is recessed on all faces, including the crown. Each
		// chunk owns only the span of its cell, so a breach exposes closed ends.
		Stone.AddBox(FVector(X,Y + Size*.5f,207),FVector(80,Size*.5f-.5f,207),Mortar);
		for (int32 Row = 0; Row < 7; ++Row)
		{
			const bool bCap = Row == 6;
			const float Z = bCap ? 402.f : Row * 64.f + 32.f;
			const float HalfZ = bCap ? 18.f : 30.5f;
			const float HalfX = bCap ? 90.f : 84.f + Rand01(Cell.X,Cell.Y,Row)*1.5f;
			const float Split = Size * (bSeam ? (Row%2 ? .54f : .45f) : (Row%2 ? .73f : .34f));
			const float Gap = bSeam ? 5.f : 1.5f;
			for (int32 Piece = 0; Piece < 2; ++Piece)
			{
				const float From = Piece ? Split+Gap : .8f;
				const float To = Piece ? Size-.8f : Split-Gap;
				Stone.AddBox(FVector(X,Y+(From+To)*.5f,Z),FVector(HalfX,(To-From)*.5f,HalfZ),
					Vary(bCap ? Cap : Block,.12f,Cell.X,Cell.Y,2*Row+Piece));
			}
		}
		for (const float Z : {128.f,320.f})
		{
			for (const float Side : {-1.f,1.f})
			{
				const float FaceX = X + Side * 86.5f;
				const int32 Pieces = bSeam ? 2 : 1;
				for (int32 Piece = 0; Piece < Pieces; ++Piece)
				{
					const float From = Piece ? Size*.5f+11.f : .8f;
					const float To = Piece+1 == Pieces ? Size-.8f : Size*.5f-11.f;
					Metal.AddBox(FVector(FaceX,Y+(From+To)*.5f,Z),FVector(2.5f,(To-From)*.5f,5.f),Iron);
					for (const float Stud : {From+10.f,To-10.f})
					{
						const FVector Pin(FaceX+Side*2.5f,Y+Stud,Z);
						Metal.AddPrism(Pin,Pin+FVector(Side*1.6f,0,0),3.f,2.4f,6,Rivet);
					}
				}
			}
		}
	}

	// Пол светлее, верх стен почти чёрный — проходы хорошо читаются сверху
	// Цвет вершин = оттенок поверх текстуры (если текстур нет — сам цвет)
	FLinearColor FloorColor(0.17f, 0.13f, 0.09f);
	FLinearColor DugFloorColor(0.26f, 0.19f, 0.12f);
	FLinearColor RockSideColor(0.11f, 0.085f, 0.06f);
	FLinearColor RockMidColor(0.075f, 0.06f, 0.045f);
	FLinearColor RockTopColor(0.018f, 0.016f, 0.015f);
	FLinearColor BedrockColor(0.03f, 0.032f, 0.045f);

	void UseTextureTints()
	{
		FloorColor = FLinearColor(0.85f, 0.82f, 0.78f);
		DugFloorColor = FLinearColor(1.15f, 1.0f, 0.85f);
		RockSideColor = FLinearColor(0.62f, 0.58f, 0.55f);
		RockMidColor = FLinearColor(0.48f, 0.45f, 0.43f);
		RockTopColor = FLinearColor(0.07f, 0.065f, 0.06f);
		BedrockColor = FLinearColor(0.22f, 0.23f, 0.3f);
	}
}

ATWDigGrid::ATWDigGrid()
{
	PrimaryActorTick.bCanEverTick = true;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Root->SetMobility(EComponentMobility::Movable);
	SetRootComponent(Root);
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Rifle(TEXT("/Game/TunnelWar/Props/SM_StoryServiceRifle.SM_StoryServiceRifle"));
	ServiceRifleMesh = Rifle.Object;
}


// Генерация карты


void ATWDigGrid::BuildMap()
{
	if (bBuilt)
	{
		return;
	}
	bBuilt = true;
	if (PlanRows.Num() > 0)
	{
		BuildFromPlan();
		return;
	}

	Width = FMath::Max(Width, 24);
	Height = FMath::Max(Height, 24);

	Cells.Init(ETWCell::Rock, Width * Height);
	WasDug.Init(0, Width * Height);
	DigProgress.Init(0.f, Width * Height);

	for (int32 X = 0; X < Width; ++X)
	{
		Cells[ToIndex(FIntPoint(X, 0))] = ETWCell::Bedrock;
		Cells[ToIndex(FIntPoint(X, Height - 1))] = ETWCell::Bedrock;
	}
	for (int32 Y = 0; Y < Height; ++Y)
	{
		Cells[ToIndex(FIntPoint(0, Y))] = ETWCell::Bedrock;
		Cells[ToIndex(FIntPoint(Width - 1, Y))] = ETWCell::Bedrock;
	}

	// Естественные пещеры, зеркально для честности
	FRandomStream Rng(Seed);
	for (int32 i = 0; i < 14; ++i)
	{
		const FIntPoint C(Rng.RandRange(3, Width - 4), Rng.RandRange(3, Height / 2));
		const int32 R = Rng.RandRange(1, 2);
		CarveRoom(C, R);
		CarveRoom(Mirror(C), R);
	}

	BaseCells[0] = FIntPoint(7, 7);
	BaseCells[1] = Mirror(BaseCells[0]);
	CarveRoom(BaseCells[0], 5);
	CarveRoom(BaseCells[1], 5);
	// тоннели бронепоезда: от края карты по прямой к каждой базе
	for (int32 X = 1; X <= BaseCells[0].X; ++X)
	{
		for (const FIntPoint& C : { FIntPoint(X, BaseCells[0].Y - 3), Mirror(FIntPoint(X, BaseCells[0].Y - 3)) })
		{
			if (IsInside(C) && Cells[ToIndex(C)] != ETWCell::Bedrock)
			{
				Cells[ToIndex(C)] = ETWCell::Open;
			}
		}
	}

	PointCells.Reset();
	PointCells.Add(FIntPoint(11, Height - 12));
	PointCells.Add(FIntPoint(Width / 2, Height / 2));
	PointCells.Add(Mirror(PointCells[0]));
	for (const FIntPoint& P : PointCells)
	{
		CarveRoom(P, 4);
	}
}

void ATWDigGrid::CarveRoom(const FIntPoint& Center, int32 Radius)
{
	for (int32 Dy = -Radius; Dy <= Radius; ++Dy)
	{
		for (int32 Dx = -Radius; Dx <= Radius; ++Dx)
		{
			if (Dx * Dx + Dy * Dy > Radius * Radius + Radius)
			{
				continue;
			}
			const FIntPoint C(Center.X + Dx, Center.Y + Dy);
			if (IsInside(C) && Cells[ToIndex(C)] != ETWCell::Bedrock)
			{
				Cells[ToIndex(C)] = ETWCell::Open;
			}
		}
	}
}


// Графика


void ATWDigGrid::BeginPlay()
{
	Super::BeginPlay();
	BuildMap();
	if (IsStoryMap())
	{
		GeneratePlanProps();
	}
	else
	{
		GenerateProps();
	}
	CreateChunks();
	CreateStoryDoors();
	if (IsStoryMap()) CreateDrainDrips();
	// тёплый свет цитадели — фонари, очаги, окна, пожары (без теней, не больше 40)
	if (IsStoryMap())
	{
		Flickers.Reset();
		int32 NLamps = 0;
		for (const FTWPlanLight& L : PlanLights)
		{
			if (NLamps >= 40)
			{
				break;
			}
			UPointLightComponent* Lt = NewObject<UPointLightComponent>(this);
			Lt->SetMobility(EComponentMobility::Movable);
			Lt->SetCastShadows(false);
			Lt->SetIntensityUnits(ELightUnits::Candelas);
			Lt->SetIntensity(L.Intensity);
			Lt->SetLightColor(L.Color);
			Lt->SetAttenuationRadius(L.Radius);
			Lt->SetupAttachment(GetRootComponent());
			Lt->RegisterComponent();
			Lt->SetWorldLocation(GetActorLocation() + L.Pos);
			if (L.bFlicker)
			{
				FTWFlicker Fl;
				Fl.Light = Lt;
				Fl.Base = L.Intensity;
				Fl.Phase = NLamps * 1.7f;
				Flickers.Add(Fl);
			}
			++NLamps;
		}
	}
	// слабый бирюзовый отсвет от крупных кластеров светящихся грибов (без теней, не больше 14 на карту)
	int32 NLights = 0;
	TArray<FVector> Lit;
	for (const FTWProp& Pr : Props)
	{
		if (Pr.Type != PropMushrooms || NLights >= 14)
		{
			continue;
		}
		bool bNear = false;
		for (const FVector& L : Lit)
		{
			bNear |= FVector::DistSquared2D(L, Pr.Pos) < 900.f * 900.f;
		}
		if (bNear)
		{
			continue;
		}
		UPointLightComponent* Lt = NewObject<UPointLightComponent>(this);
		Lt->SetMobility(EComponentMobility::Movable);
		Lt->SetCastShadows(false);
		Lt->SetIntensityUnits(ELightUnits::Candelas);
		Lt->SetIntensity(2.2f);
		Lt->SetLightColor(FLinearColor(0.3f, 1.f, 0.75f));
		Lt->SetAttenuationRadius(260.f);
		Lt->SetupAttachment(GetRootComponent());
		Lt->RegisterComponent();
		Lt->SetWorldLocation(Pr.Pos + FVector(0, 0, 45.f));
		Lit.Add(Pr.Pos);
		++NLights;
	}
}

void ATWDigGrid::LoadMaterials()
{
	auto Load = [](const TCHAR* Path) { return LoadObject<UMaterialInterface>(nullptr, Path, nullptr, LOAD_NoWarn | LOAD_Quiet); };
	FloorMaterial = Load(TEXT("/Game/TunnelWar/Materials/MI_Floor.MI_Floor"));
	RockMaterial = Load(TEXT("/Game/TunnelWar/Materials/MI_Rock.MI_Rock"));
	CliffMaterial = IsStoryMap() ? RockMaterial.Get() : nullptr;
	WoodMaterial = Load(TEXT("/Game/TunnelWar/Materials/MI_WoodPlanks.MI_WoodPlanks"));
	if (!WoodMaterial)
	{
		WoodMaterial = Load(TEXT("/Game/TunnelWar/Materials/MI_Wood.MI_Wood"));
	}
	GlowMaterial = Load(TEXT("/Game/TunnelWar/Materials/M_TWGlow.M_TWGlow"));
	MiscMaterial = Load(TEXT("/Game/TunnelWar/Materials/M_TWProp.M_TWProp"));
	ReadingMaterial = IsStoryMap() ? Load(TEXT("/Game/TunnelWar/Materials/MI_ReadingPages.MI_ReadingPages")) : nullptr;
	bTextured = FloorMaterial && RockMaterial && WoodMaterial;
	if (bTextured)
	{
		UseTextureTints();
	}
	// динамические копии материалов — в них передаётся текстура тумана войны
	FogMIDs.Reset();
	for (TObjectPtr<UMaterialInterface>* M : { &FloorMaterial, &RockMaterial, &WoodMaterial, &GlowMaterial, &MiscMaterial, &CliffMaterial, &ReadingMaterial })
	{
		if (*M)
		{
			UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(M->Get(), this);
			if (M == &CliffMaterial)
			{
				// The permanent outer rock has no indirect light in this renderer.
				// Keep the strata readable inside its own shadow.
				MID->SetScalarParameterValue(TEXT("RockShadowFill"), 1.4f);
			}
			FogMIDs.Add(MID);
			*M = MID;
		}
	}
}

void ATWDigGrid::CreateChunks()
{
	LoadMaterials();

	ChunksX = FMath::DivideAndRoundUp(Width, ChunkSize);
	ChunksY = FMath::DivideAndRoundUp(Height, ChunkSize);

	Chunks.Reset();
	for (int32 i = 0; i < ChunksX * ChunksY; ++i)
	{
		UProceduralMeshComponent* Mesh = NewObject<UProceduralMeshComponent>(this, *FString::Printf(TEXT("Chunk_%d"), i));
		Mesh->SetMobility(EComponentMobility::Movable);
		Mesh->SetupAttachment(Root);
		// Коллизия не нужна: клики считаются по сетке (TraceCellUnderRay), это экономит пересчёт физики при копании
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetCastShadow(true);
		Mesh->RegisterComponent();
		Chunks.Add(Mesh);
		RebuildChunk(i);
	}

	// Невидимый пол только для физики тел (регдолл): мешает телам проваливаться, клики и юнитов не трогает
	UBoxComponent* Floor = NewObject<UBoxComponent>(this, TEXT("RagdollFloor"));
	Floor->SetupAttachment(Root);
	Floor->SetBoxExtent(FVector(Width * CellSize * 0.5f, Height * CellSize * 0.5f, 25.f));
	Floor->SetRelativeLocation(FVector(Width * CellSize * 0.5f, Height * CellSize * 0.5f, -25.f));
	Floor->SetCollisionObjectType(ECC_WorldStatic);
	Floor->SetCollisionResponseToAllChannels(ECR_Ignore);
	Floor->SetCollisionResponseToChannel(ECC_PhysicsBody, ECR_Block);
	Floor->SetCollisionEnabled(ECollisionEnabled::PhysicsOnly);
	Floor->SetGenerateOverlapEvents(false);
	Floor->RegisterComponent();
}

bool ATWDigGrid::IsSolid(const FIntPoint& Cell) const
{
	const ETWCell C = GetCell(Cell);
	return C == ETWCell::Rock || C == ETWCell::Bedrock;
}

bool ATWDigGrid::IsFixedRockCorner(int32 CX, int32 CY) const
{
	if (CX == 0 || CY == 0 || CX == Width || CY == Height) { return true; }
	if (PlanKind.IsEmpty()) { return false; }
	for (int32 Y = CY - 1; Y <= CY; ++Y)
	{
		for (int32 X = CX - 1; X <= CX; ++X)
		{
			const uint8 Kind = KindAt(FIntPoint(X, Y));
			if (Kind == PkCut || Kind == PkHouse || IsFortWall(PlanChar(FIntPoint(X,Y)))) { return true; }
		}
	}
	return false;
}

FVector ATWDigGrid::CornerTop(int32 CX, int32 CY) const
{
	const float Z = WallHeight * (0.82f + 0.36f * Rand01(CX, CY, 3));
	if (IsFixedRockCorner(CX, CY)) { return FVector(CX * CellSize, CY * CellSize, Z); }
	return CornerRound(CX, CY) * 0.6f + FVector(
		(CX + (Rand01(CX, CY, 1) - 0.5f) * 0.3f) * CellSize,
		(CY + (Rand01(CX, CY, 2) - 0.5f) * 0.3f) * CellSize,
		Z);
}

FVector ATWDigGrid::CornerMid(int32 CX, int32 CY) const
{
	const float Z = WallHeight * (0.38f + 0.2f * Rand01(CX, CY, 6));
	if (IsFixedRockCorner(CX, CY)) { return FVector(CX * CellSize, CY * CellSize, Z); }
	return CornerRound(CX, CY) + FVector(
		(CX + (Rand01(CX, CY, 4) - 0.5f) * 0.4f) * CellSize,
		(CY + (Rand01(CX, CY, 5) - 0.5f) * 0.4f) * CellSize,
		Z);
}

FVector ATWDigGrid::CornerBottom(int32 CX, int32 CY) const
{
	if (IsFixedRockCorner(CX, CY)) { return FVector(CX * CellSize, CY * CellSize, 0.f); }
	return CornerRound(CX, CY) * 0.85f + FVector(
		(CX + (Rand01(CX, CY, 7) - 0.5f) * 0.25f) * CellSize,
		(CY + (Rand01(CX, CY, 8) - 0.5f) * 0.25f) * CellSize,
		0.f);
}

FVector ATWDigGrid::CornerRound(int32 CX, int32 CY) const
{
	// угол сетки (CX, CY) окружён клетками (CX-1..CX, CY-1..CY)
	int32 Solid = 0;
	FVector2D SolidSum(0, 0), OpenSum(0, 0);
	for (int32 DY = -1; DY <= 0; ++DY)
	{
		for (int32 DX = -1; DX <= 0; ++DX)
		{
			const FIntPoint C(CX + DX, CY + DY);
			const FVector2D Off(DX + 0.5f, DY + 0.5f);
			if (!IsInside(C) || IsSolid(C))
			{
				++Solid;
				SolidSum += Off;
			}
			else
			{
				OpenSum += Off;
			}
		}
	}
	FVector2D Shift(0, 0);
	if (Solid == 1)
	{
		Shift = SolidSum * 0.62f;   // выступ породы: срезать угол
	}
	else if (Solid == 3)
	{
		Shift = OpenSum * 0.5f;     // внутренний угол туннеля: скруглить, заполнив
	}
	return FVector(Shift.X * CellSize, Shift.Y * CellSize, 0.f);
}

int32 ATWDigGrid::ChunkIndexOf(const FIntPoint& Cell) const
{
	return (Cell.Y / ChunkSize) * ChunksX + (Cell.X / ChunkSize);
}

float ATWDigGrid::DistanceToSpecial(const FIntPoint& Cell) const
{
	float Best = 1e9f;
	auto Check = [&](const FIntPoint& P) { Best = FMath::Min(Best, FVector2D::Distance(FVector2D(Cell.X, Cell.Y), FVector2D(P.X, P.Y))); };
	Check(BaseCells[0]);
	Check(BaseCells[1]);
	for (const FIntPoint& P : PointCells)
	{
		Check(P);
	}
	return Best;
}

void ATWDigGrid::AddTorch(const FVector& Base, FTWMeshBuilder& Wood, FTWMeshBuilder& Glow) const
{
	Wood.AddPrism(Base, Base + FVector(0, 0, 150), 4.f, 3.f, 5, FLinearColor(0.7f, 0.6f, 0.5f));
	Wood.AddPrism(Base + FVector(0, 0, 145), Base + FVector(0, 0, 160), 7.f, 8.f, 6, FLinearColor(0.35f, 0.3f, 0.28f));
	Glow.AddPrism(Base + FVector(0, 0, 158), Base + FVector(0, 0, 188), 7.f, 0.f, 5, FLinearColor(1.f, 0.45f, 0.08f));
	Glow.AddPrism(Base + FVector(2, 1, 160), Base + FVector(-1, 0, 178), 4.f, 0.f, 4, FLinearColor(1.f, 0.85f, 0.3f), 0.5f);
}

void ATWDigGrid::AddCellDecor(const FIntPoint& Cell, FTWMeshBuilder& RockDecor, FTWMeshBuilder& Wood, FTWMeshBuilder& Glow, FTWMeshBuilder& Misc, FTWMeshBuilder& Pages) const
{
	// Реквизит шахты этой клетки (рельсы, вагонетки, ящики, бочки, мешки, кости, грибы...)
	// The loading tracks match the bogies of the armoured train. Mine carts use the narrower gauge.
	bool bArmoredTrack = StoryTrainCells.Contains(Cell);
	if (!bArmoredTrack && !StoryTrainCells.IsEmpty() && IsOpen(Cell))
	{
		for (int32 Direction : {-1, 1})
		{
			const FIntPoint Next = Cell + FIntPoint(Direction, 0);
			bArmoredTrack |= StoryTrainCells.Contains(Next) ||
				(IsOpen(Next) && StoryTrainCells.Contains(Next + FIntPoint(Direction, 0)));
		}
	}
	// On the breach map the continuous track mesh owns the rails. Wreck
	// occupancy follows the tilted hulls and must not draw a second siding.
	const bool bUsesBreachTrack = bArmoredTrack && PlanRows.ContainsByPredicate(
		[](const FString& Row) { return Row.Contains(TEXT("}")); });
	if ((bArmoredTrack && !bUsesBreachTrack) || IsRailCell(Cell))
	{
		const float Y0 = (Cell.Y + 0.5f) * CellSize, X0 = Cell.X * CellSize;
		const FLinearColor Iron(0.16f, 0.15f, 0.15f), Sleeper(0.55f, 0.45f, 0.34f);
		const float HalfGauge = bArmoredTrack ? 58.f * TWTrain::StoryScale.Y : 34.f;
		for (const float DY : { -HalfGauge, HalfGauge })
		{
			Misc.AddBox(FVector(X0 + CellSize * 0.5f, Y0 + DY, 5.f), FVector(CellSize * 0.5f, 3.f, 4.f), Iron);
		}
		for (int32 k = 0; k < 4; ++k)
		{
			Wood.AddBox(FVector(X0 + (k + 0.5f) * CellSize * 0.25f, Y0, 2.5f), FVector(8.f, HalfGauge + 16.f, 3.f), Vary(Sleeper, 0.2f, Cell.X, Cell.Y, 300 + k));
		}
	}
	{
		TArray<int32> Here;
		PropsByCell.MultiFind(ToIndex(Cell), Here);
		for (int32 PropIdx : Here)
		{
			if (PropIdx != StoryWardrobe.Prop)
			{
				AddProp(Props[PropIdx], Wood, RockDecor, Glow, Misc);
				if (ReadingMaterial && Props[PropIdx].PageTile != INDEX_NONE) AddReadingPage(Props[PropIdx],Pages);
			}
		}
	}
	if (IsStoryMap())
	{
		return;   // улицы цитадели — только реквизит плана
	}

	const int32 X = Cell.X, Y = Cell.Y;
	const FVector Center((X + 0.5f) * CellSize, (Y + 0.5f) * CellSize, 0.f);
	const float H = Rand01(X, Y, 20);
	const bool bDug = WasDug[ToIndex(Cell)] != 0;
	const float Special = DistanceToSpecial(Cell);

	static const FIntPoint Dirs[4] = { FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1) };
	int32 SolidCount = 0;
	FIntPoint WallDir(0, 0);
	for (const FIntPoint& D : Dirs)
	{
		if (IsSolid(Cell + D))
		{
			++SolidCount;
			WallDir = D;
		}
	}

	// Факелы вокруг баз и точек захвата
	for (const FIntPoint& P : { BaseCells[0], BaseCells[1] })
	{
		if (Cell == P + FIntPoint(3, 3) || Cell == P + FIntPoint(-3, -3) || Cell == P + FIntPoint(3, -3) || Cell == P + FIntPoint(-3, 3))
		{
			AddTorch(Center, Wood, Glow);
		}
	}
	for (const FIntPoint& P : PointCells)
	{
		if (Cell == P + FIntPoint(3, 0) || Cell == P + FIntPoint(-3, 0) || Cell == P + FIntPoint(0, 3) || Cell == P + FIntPoint(0, -3))
		{
			AddTorch(Center, Wood, Glow);
		}
	}

	if (bDug)
	{
		// Деревянные крепи в выкопанных туннелях (каждая третья клетка коридора)
		const bool bCorridorY = IsSolid(Cell + FIntPoint(1, 0)) && IsSolid(Cell + FIntPoint(-1, 0)) && !IsSolid(Cell + FIntPoint(0, 1)) && !IsSolid(Cell + FIntPoint(0, -1));
		const bool bCorridorX = IsSolid(Cell + FIntPoint(0, 1)) && IsSolid(Cell + FIntPoint(0, -1)) && !IsSolid(Cell + FIntPoint(1, 0)) && !IsSolid(Cell + FIntPoint(-1, 0));
		if ((bCorridorX || bCorridorY) && ((X + Y) % 3 == 0))
		{
			const FVector Across = bCorridorY ? FVector(1, 0, 0) : FVector(0, 1, 0);
			const float Half = CellSize * 0.42f;
			const float PostH = WallHeight * 0.72f;
			const FLinearColor WoodTint(0.8f, 0.72f, 0.62f);
			Wood.AddBox(Center + Across * Half + FVector(0, 0, PostH * 0.5f), FVector(7, 7, PostH * 0.5f), WoodTint);
			Wood.AddBox(Center - Across * Half + FVector(0, 0, PostH * 0.5f), FVector(7, 7, PostH * 0.5f), WoodTint);
			const FVector BeamHalf = bCorridorY ? FVector(Half + 10, 8, 7) : FVector(8, Half + 10, 7);
			Wood.AddBox(Center + FVector(0, 0, PostH + 6), BeamHalf, WoodTint * 0.9f);
		}
		return;
	}

	if (Special < 3.5f)
	{
		return; // не загромождаем базы и точки
	}

	if (SolidCount > 0)
	{
		const FVector ToWall(WallDir.X, WallDir.Y, 0.f);
		const FVector Side(-ToWall.Y, ToWall.X, 0.f);
		if (H < 0.2f)
		{
			// Сталагмиты у стены
			const int32 Count = 1 + FMath::FloorToInt(Rand01(X, Y, 21) * 3.f);
			for (int32 i = 0; i < Count; ++i)
			{
				const FVector Base = Center + ToWall * CellSize * (0.28f + 0.12f * Rand01(X, Y, 30 + i))
					+ Side * CellSize * (Rand01(X, Y, 40 + i) - 0.5f) * 0.7f;
				const float StalHeight = 50.f + 130.f * Rand01(X, Y, 50 + i);
				const float Radius = 10.f + 16.f * Rand01(X, Y, 60 + i);
				RockDecor.AddPrism(Base, Base + FVector(0, 0, StalHeight), Radius, 0.f, 6, FLinearColor(0.6f, 0.56f, 0.52f), Rand01(X, Y, 70 + i));
			}
		}
		else if (H < 0.27f)
		{
			// Светящиеся кристаллы, растущие из стены
			const bool bViolet = Rand01(X, Y, 22) < 0.5f;
			const FLinearColor Color = bViolet ? FLinearColor(0.55f, 0.2f, 1.f) : FLinearColor(0.15f, 0.8f, 1.f);
			const FVector CrystalRoot = Center + ToWall * CellSize * 0.45f + FVector(0, 0, 25.f + 60.f * Rand01(X, Y, 23));
			for (int32 i = 0; i < 4; ++i)
			{
				const FVector Dir = (-ToWall * 0.7f + Side * (Rand01(X, Y, 80 + i) - 0.5f) * 1.2f + FVector(0, 0, 0.4f + Rand01(X, Y, 90 + i))).GetSafeNormal();
				const float Len = 30.f + 55.f * Rand01(X, Y, 100 + i);
				Glow.AddPrism(CrystalRoot, CrystalRoot + Dir * Len, 6.f + 5.f * Rand01(X, Y, 110 + i), 0.f, 6, Color * (0.7f + 0.3f * Rand01(X, Y, 120 + i)));
			}
		}
	}
	else if (H < 0.08f)
	{
		// Валун посреди пещеры
		const FVector Base = Center + FVector((Rand01(X, Y, 24) - 0.5f) * 80.f, (Rand01(X, Y, 25) - 0.5f) * 80.f, 0.f);
		const float R = 25.f + 25.f * Rand01(X, Y, 26);
		RockDecor.AddPrism(Base - FVector(0, 0, 5), Base + FVector(0, 0, R * 0.9f), R, R * 0.45f, 7, FLinearColor(0.55f, 0.52f, 0.5f), Rand01(X, Y, 27));
	}
}

void ATWDigGrid::RebuildChunk(int32 ChunkIndex)
{
	if (!Chunks.IsValidIndex(ChunkIndex) || !Chunks[ChunkIndex])
	{
		return;
	}

	const int32 StartX = (ChunkIndex % ChunksX) * ChunkSize;
	const int32 StartY = (ChunkIndex / ChunksX) * ChunkSize;

	// Секции: 0 — пол, 1 — стены (обе с коллизией для кликов), 2 — каменный декор, 3 — дерево, 4 — свечение
	FTWMeshBuilder FloorB, WallB, RockDecorB, WoodB, GlowB, MiscB, PageB;
	MiscB.SetBakeLighting(MiscMaterial == nullptr);
	for (FTWMeshBuilder* B : { &FloorB, &WallB, &RockDecorB, &WoodB })
	{
		if (bTextured)
		{
			B->SetBakeLighting(false);
			B->SetWorldUV(true, B == &FloorB ? 320.f : (B == &WoodB ? 150.f : 380.f));
		}
	}
	GlowB.SetBakeLighting(false);

	const bool bStory = IsStoryMap() && PlanKind.Num() == Width * Height;
	struct FEdge { FIntPoint Offset; FIntPoint C0; FIntPoint C1; FVector Out; };
	static const FEdge Edges[4] =
	{
		{ FIntPoint(1, 0),  FIntPoint(1, 0), FIntPoint(1, 1), FVector(1, 0, 0) },
		{ FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, 0), FVector(-1, 0, 0) },
		{ FIntPoint(0, 1),  FIntPoint(1, 1), FIntPoint(0, 1), FVector(0, 1, 0) },
		{ FIntPoint(0, -1), FIntPoint(0, 0), FIntPoint(1, 0), FVector(0, -1, 0) },
	};

	const int32 EndX = FMath::Min(StartX + ChunkSize, Width), EndY = FMath::Min(StartY + ChunkSize, Height);
	const FVector A(StartX * CellSize, StartY * CellSize, 0), B(EndX * CellSize, StartY * CellSize, 0);
	const FVector C(EndX * CellSize, EndY * CellSize, 0), D(StartX * CellSize, EndY * CellSize, 0);
	const FVector Depth(0, 0, 50.f);
	FloorB.AddQuad(A - Depth, B - Depth, C - Depth, D - Depth, FloorColor, -FVector::UpVector);
	auto AddSkirt = [&](const FVector& P, const FVector& Q, const FVector& Normal)
	{
		FloorB.AddQuad(P, Q, Q - Depth, P - Depth, FloorColor, Normal);
	};
	if (StartY == 0) { AddSkirt(A, B, FVector(0, -1, 0)); }
	if (EndX == Width) { AddSkirt(B, C, FVector(1, 0, 0)); }
	if (EndY == Height) { AddSkirt(C, D, FVector(0, 1, 0)); }
	if (StartX == 0) { AddSkirt(D, A, FVector(-1, 0, 0)); }

	for (int32 Y = StartY; Y < EndY; ++Y)
	{
		for (int32 X = StartX; X < EndX; ++X)
		{
			const FIntPoint Cell(X, Y);
			const ETWCell Type = Cells[ToIndex(Cell)];
			const uint8 PK = bStory ? KindAt(Cell) : static_cast<uint8>(PkRock);

			// Пол — под каждой клеткой, чтобы не было дыр под неровными стенами
			{
				FLinearColor Base = WasDug[ToIndex(Cell)] ? DugFloorColor : FloorColor;
				if (PK == PkStreet || PK == PkDoor)
				{
					Base = FLinearColor(Base.R * 0.8f, Base.G * 0.82f, Base.B * 0.86f, 1.f);   // мостовая темнее и холоднее земли шахты
				}
				const FVector P0(X * CellSize, Y * CellSize, 0.f);
				// The tiled ground texture already supplies continuous colour variation.
				// Independent tint per cell would outline the navigation grid in the dirt.
				FloorB.AddQuad(P0, P0 + FVector(CellSize, 0, 0), P0 + FVector(CellSize, CellSize, 0), P0 + FVector(0, CellSize, 0),
					bTextured ? Base : Vary(Base, 0.12f, X, Y, 11), FVector::UpVector);
				if (PK == PkRoom || PK == PkDoor)
				{
					// дощатый пол в доме
					const FVector Z1(0.f, 0.f, 1.5f);
					WoodB.AddQuad(P0 + Z1, P0 + FVector(CellSize, 0, 0) + Z1, P0 + FVector(CellSize, CellSize, 0) + Z1, P0 + FVector(0, CellSize, 0) + Z1,
						Vary(FLinearColor(0.44f, 0.36f, 0.27f), 0.08f, X, Y, 15), FVector::UpVector);
				}
			}

			const TCHAR Plan = bStory ? PlanChar(Cell) : TEXT(' ');
			if (IsRubbleCell(Plan))
			{
				if (Plan == TEXT('~') || SettledStoryRockfalls.Contains(Cell))
				{
					for (int32 Stone = 0; Stone < StoryStoneCount; ++Stone)
					{
						AddStoryRubble(Cell, Stone, RockDecorB);
					}
				}
				continue;
			}
			if (Type == ETWCell::Open)
			{
				if (Plan == TEXT(';'))
				{
					// Leave torn courses against the jambs, clear of the walking line.
					const FVector Centre((X+.5f)*CellSize,(Y+.5f)*CellSize,0);
					const FLinearColor BrokenStone(.58f,.54f,.47f);
					for (const float Side : {-1.f,1.f})
					{
						const FVector Edge = Centre + FVector(0,Side*(CellSize*.5f-9.f),0);
						RockDecorB.AddBox(Edge+FVector(-19,0,9),FVector(49,9,9),BrokenStone);
						RockDecorB.AddBox(Edge+FVector(Side*29,Side*3,26),FVector(23,6,8),BrokenStone*.87f);
						RockDecorB.AddBox(Edge+FVector(-97,-Side*12,5),FVector(16,8,5),BrokenStone*.93f);
					}
				}
				AddCellDecor(Cell, RockDecorB, WoodB, GlowB, MiscB, PageB);
				continue;
			}

			if (PK == PkHouse)
			{
				continue;   // дом рисуется целиком (стены, фасад, крыша) — AddHouse
			}
			if (IsFortWall(Plan))
			{
				AddFortWall(Cell, CellSize, Plan == TEXT(';'), RockDecorB, MiscB);
				continue;
			}
			if (PK == PkCut)
			{
				AddCutWall(Cell, WoodB, RockDecorB);
				continue;
			}
			const bool bBedrock = Type == ETWCell::Bedrock;
			const bool bLowerRock = Plan == TEXT('#') && CoachForegroundCells.Contains(Cell);
			// The camera can look across this strip from the platform side. Only
			// compress the visual rock profile; the logical cell stays solid.
			auto Profile = [](FVector Point, bool bLower)
			{
				if (bLower) Point.Z *= 0.075f;
				return Point;
			};

			WallB.AddQuad(Profile(CornerTop(X, Y),bLowerRock), Profile(CornerTop(X + 1, Y),bLowerRock),
				Profile(CornerTop(X + 1, Y + 1),bLowerRock), Profile(CornerTop(X, Y + 1),bLowerRock),
				Vary(bBedrock ? BedrockColor * 0.3f : RockTopColor, 0.3f, X, Y, 12), FVector::UpVector);

			for (const FEdge& E : Edges)
			{
				const FIntPoint N = Cell + E.Offset;
				const bool bInside = IsInside(N);
				const uint8 Neighbour = bStory ? KindAt(N) : static_cast<uint8>(PkRock);
				const bool bMasonry = Neighbour == PkCut || Neighbour == PkHouse || (bStory && IsFortWall(PlanChar(N)));
				if (bInside && IsSolid(N) && !bMasonry && !(bStory && IsRubbleCell(PlanChar(N))))
				{
					if (!bLowerRock && CoachForegroundCells.Contains(N) && PlanChar(N)==TEXT('#'))
					{
						const FVector T0=CornerTop(X+E.C0.X,Y+E.C0.Y), T1=CornerTop(X+E.C1.X,Y+E.C1.Y);
						WallB.AddQuad(Profile(T0,true),Profile(T1,true),T1,T0,RockSideColor,E.Out);
					}
					continue;
				}

				const int32 AX = X + E.C0.X, AY = Y + E.C0.Y;
				const int32 BX = X + E.C1.X, BY = Y + E.C1.Y;
				const bool bDarkStone = bBedrock && !bStory;
				const FLinearColor Low = Vary(bDarkStone ? BedrockColor : RockSideColor, 0.15f, AX + BX, AY + BY, 13);
				const FLinearColor High = Vary(bDarkStone ? BedrockColor : RockMidColor, 0.15f, AX + BX, AY + BY, 14);

				const FVector T0 = Profile(CornerTop(AX, AY),bLowerRock), T1 = Profile(CornerTop(BX, BY),bLowerRock);
				if (bMasonry)
				{
					// Regular masonry has straight edges. Close the exposed cliff above
					// a low wall; ease a house-facing face inward below the roof.
					const float BaseZ = Neighbour == PkCut ? CitadelCutWallHeight : 0.f;
					const FVector Inset = Neighbour == PkHouse ? -E.Out : FVector::ZeroVector;
					const FVector P(AX * CellSize, AY * CellSize, BaseZ), Q(BX * CellSize, BY * CellSize, BaseZ);
					WallB.AddQuad(P + Inset, Q + Inset, T1, T0, High, E.Out);
					continue;
				}

				// грань делим пополам: середина низа и середины пухнут наружу (неровная скала, без прямых линий);
				// верхний край прямой — стыкуется с крышкой породы без щелей
				const FVector Out = E.Out;
				const float BulgeB = bInside ? (0.06f + 0.12f * Rand01(AX + BX, AY + BY, 21)) * CellSize : 0.f;
				const float BulgeM = bInside ? (0.04f + 0.14f * Rand01(AX + BX, AY + BY, 22)) * CellSize : 0.f;
				const FVector B0 = CornerBottom(AX, AY), B1 = CornerBottom(BX, BY);
				const FVector M0 = Profile(CornerMid(AX, AY),bLowerRock), M1 = Profile(CornerMid(BX, BY),bLowerRock);
				const FVector BC = (B0 + B1) * 0.5f + Out * BulgeB;
				const FVector MC = (M0 + M1) * 0.5f + Out * BulgeM + Profile(FVector(0, 0, (Rand01(AX + BX, AY + BY, 23) - 0.5f) * 0.12f * WallHeight),bLowerRock);
				const FVector TC = (T0 + T1) * 0.5f;
				WallB.AddQuad(B0, BC, MC, M0, Low, Out);
				WallB.AddQuad(BC, B1, M1, MC, Low * 0.96f, Out);
				WallB.AddQuad(M0, MC, TC, T0, High, Out);
				WallB.AddQuad(MC, M1, T1, TC, High * 0.95f, Out);
			}
		}
	}

	if (bStory)
	{
		for (const FTWHouse& Hs : Houses)
		{
			if (Hs.Min.X >= StartX && Hs.Min.X < StartX + ChunkSize && Hs.Min.Y >= StartY && Hs.Min.Y < StartY + ChunkSize)
			{
				AddHouse(Hs, WoodB, RockDecorB, GlowB, MiscB);
			}
		}
	}

	UProceduralMeshComponent* Mesh = Chunks[ChunkIndex];
	Mesh->ClearAllMeshSections();
	UMaterialInterface* VC = FTWMeshBuilder::GetVertexColorMaterial();
	FloorB.ApplyToSection(Mesh, 0, false, bTextured ? FloorMaterial.Get() : VC);
	WallB.ApplyToSection(Mesh, 1, false, bTextured ? (CliffMaterial ? CliffMaterial.Get() : RockMaterial.Get()) : VC);
	RockDecorB.ApplyToSection(Mesh, 2, false, bTextured ? RockMaterial.Get() : VC);
	WoodB.ApplyToSection(Mesh, 3, false, bTextured ? WoodMaterial.Get() : VC);
	GlowB.ApplyToSection(Mesh, 4, false, GlowMaterial ? GlowMaterial.Get() : VC);
	MiscB.ApplyToSection(Mesh, 5, false, MiscMaterial ? MiscMaterial.Get() : VC);
	PageB.ApplyToSection(Mesh, 6, false, ReadingMaterial);
}

void ATWDigGrid::CreateDrainDrips()
{
	for (const FTWProp& P : Props)
	{
		if (P.Type != PropDrain) continue;
		FDrainDrip& Drip = Drains.AddDefaulted_GetRef();
		Drip.Impact = P.Pos + FRotator(0.f, P.Yaw, 0.f).RotateVector(FVector(6,-19,25.6f));
		Drip.Chunk = ChunkIndexOf(WorldToCell(Drip.Impact + GetActorLocation()));
		auto MakeMesh = [&](const FTWMeshBuilder& Shape)
		{
			UProceduralMeshComponent* Mesh = NewObject<UProceduralMeshComponent>(this);
			Mesh->SetupAttachment(GetRootComponent());
			Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Mesh->SetCastShadow(false);
			Mesh->SetVisibility(false);
			Mesh->RegisterComponent();
			Shape.ApplyToSection(Mesh, 0, false, MiscMaterial ? MiscMaterial.Get() : FTWMeshBuilder::GetVertexColorMaterial());
			return Mesh;
		};
		FTWMeshBuilder Drop, Ring;
		const FLinearColor Highlight(.33f,.49f,.50f);
		Drop.AddPrism(FVector(0,0,-1.7), FVector::ZeroVector, 0.6f, 1.4f, 6, Highlight);
		Drop.AddPrism(FVector::ZeroVector, FVector(0,0,3.8), 1.4f, .2f, 6, Highlight);
		Ring.AddRing(FVector::ZeroVector, .88f, 1.f, 18, Highlight);
		Drip.Drop = MakeMesh(Drop);
		Drip.Ripple = MakeMesh(Ring);
		Drip.Ripple->SetRelativeLocation(Drip.Impact);
	}
}

void ATWDigGrid::TickDrainDrips(float DeltaSeconds)
{
	constexpr float Fall = .26f, Spread = .63f;
	for (FDrainDrip& Drip : Drains)
	{
		if (!Chunks[Drip.Chunk]->IsVisible())
		{
			Drip.Drop->SetVisibility(false);
			Drip.Ripple->SetVisibility(false);
			continue;
		}
		const float Prev = Drip.Time;
		Drip.Time += DeltaSeconds;
		if (Prev < Fall && Drip.Time >= Fall)
		{
			if (ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>())
				GM->PlayDrainDrop(GetActorLocation() + Drip.Impact, Drip.Pulse);
		}
		if (Drip.Time >= Drip.Interval)
		{
			Drip.Time = 0.f;
			++Drip.Pulse;
			Drip.Interval = 1.7f + Rand01(Drip.Chunk, Drip.Pulse, 73) * 1.8f;
		}
		const bool bFalling = Drip.Time < Fall;
		const bool bSpreading = !bFalling && Drip.Time < Fall + Spread;
		Drip.Drop->SetVisibility(bFalling);
		Drip.Ripple->SetVisibility(bSpreading);
		if (bFalling)
			Drip.Drop->SetRelativeLocation(Drip.Impact + FVector::UpVector * (34.f * (1.f - FMath::Square(Drip.Time / Fall))));
		if (bSpreading)
		{
			const float R = FMath::Lerp(1.5f, 13.f, (Drip.Time - Fall) / Spread);
			Drip.Ripple->SetRelativeScale3D(FVector(R, R, 1.f));
		}
	}
}

void ATWDigGrid::Tick(float DeltaSeconds)
{
	TW_PERF(Grid);
	Super::Tick(DeltaSeconds);
	TickPlatformTrains(DeltaSeconds);
	for (int32 Slot = 0; Slot < 2; ++Slot)
		if (CargoCarrier[Slot].IsValid()) UpdateStoryCargoGrip(Slot);
	if (StoryBeam && BeamDropTime >= 0.f)
	{
		BeamDropTime += DeltaSeconds;
		const float T = FMath::Min(BeamDropTime / .75f, 1.f);
		FVector P = StoryBeam->GetRelativeLocation();
		P.Z = FMath::Lerp(BeamStartZ, 45.f, T * T);
		StoryBeam->SetRelativeLocationAndRotation(P, FRotator(0.f, 0.f, -11.f * T));
		if (T >= 1.f)
		{
			BeamDropTime = -1.f;
			bStoryBeamLanded = true;
		}
	}
	TickStoryRockfalls(DeltaSeconds);
	TickStoryDoors(DeltaSeconds);
	TickDrainDrips(DeltaSeconds);

	if (StoryWardrobe.Mesh.IsValid() && StoryWardrobe.Elapsed < StoryWardrobe.Duration)
	{
		StoryWardrobe.Elapsed = FMath::Min(StoryWardrobe.Duration, StoryWardrobe.Elapsed + DeltaSeconds);
		float Alpha = FMath::SmoothStep(0.f, 1.f, StoryWardrobe.Elapsed / StoryWardrobe.Duration);
		if (ATWUnit* Pusher = StoryWardrobe.Pusher.Get())
		{
			if (StoryWardrobe.Elapsed < StoryWardrobe.Duration)
			{
				const double Travel = StoryWardrobe.End.X - StoryWardrobe.Start.X;
				Alpha = static_cast<float>(FMath::Clamp((Pusher->GetActorLocation().X - StoryWardrobe.PusherStartX) / Travel, 0.0, 1.0));
			}
			else
			{
				RemoveTickPrerequisiteActor(Pusher);
				StoryWardrobe.Pusher.Reset();
			}
		}
		FVector& Pos = Props[StoryWardrobe.Prop].Pos;
		Pos = FMath::Lerp(StoryWardrobe.Start, StoryWardrobe.End, Alpha);
		StoryWardrobe.Mesh->SetRelativeLocation(Pos);
		const int32 CellIndex = ToIndex(WorldToCell(GetActorLocation() + Pos));
		if (CellIndex != StoryWardrobe.CellIndex)
		{
			PropsByCell.RemoveSingle(StoryWardrobe.CellIndex, StoryWardrobe.Prop);
			PropsByCell.Add(CellIndex, StoryWardrobe.Prop);
			StoryWardrobe.CellIndex = CellIndex;
		}
	}
	if (DirtyChunks.Num() > 0)
	{
		for (int32 ChunkIndex : DirtyChunks)
		{
			RebuildChunk(ChunkIndex);
		}
		DirtyChunks.Reset();
	}
	if (Flickers.Num() > 0)
	{
		// огонь очагов, свечей и пожаров дрожит
		const float T = GetWorld()->GetTimeSeconds();
		for (const FTWFlicker& Fl : Flickers)
		{
			if (Fl.Light.IsValid())
			{
				Fl.Light->SetIntensity(Fl.Base * (0.82f + 0.18f * FMath::Sin(T * 9.1f + Fl.Phase) * FMath::Sin(T * 5.3f + Fl.Phase * 1.7f)));
			}
		}
	}
}

FVector ATWDigGrid::StoryRubbleFacing(const FIntPoint& Cell) const
{
	static const FIntPoint Sides[] = { {1,0}, {0,1}, {-1,0}, {0,-1} };
	const int32 First = HashCell(Cell.X, Cell.Y, 653) % 4;
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const FIntPoint D = Sides[(First + Index) % 4];
		if (IsSolid(Cell + D) && !IsRubbleCell(PlanChar(Cell + D))) { return FVector(D.X, D.Y, 0); }
	}
	return FVector(Sides[First].X, Sides[First].Y, 0);
}

FVector ATWDigGrid::StoryStoneOffset(const FIntPoint& Cell, int32 Stone) const
{
	const FRubbleBlock& B = RubbleBlocks[Stone];
	const FVector Forward = StoryRubbleFacing(Cell), Side(-Forward.Y, Forward.X, 0);
	const float Mirror = (HashCell(Cell.X, Cell.Y, 655) & 1) ? 1.f : -1.f;
	return (Forward * B.X + Side * (B.Y * Mirror) + FVector(0, 0, B.Z)) * (CellSize / 200.f);
}

void ATWDigGrid::AddStoryRubble(const FIntPoint& Cell, int32 Stone, FTWMeshBuilder& Rock) const
{
	const FRubbleBlock& B = RubbleBlocks[Stone];
	const FVector Mid = CellToWorld(Cell) - GetActorLocation();
	const FVector Base = Mid + StoryStoneOffset(Cell, Stone);
	const FVector Forward = StoryRubbleFacing(Cell), Side(-Forward.Y, Forward.X, 0);
	const int32 Salt = 680 + Stone * 43;
	const float Scale = CellSize / 200.f;
	const float H = B.Height * Scale * (0.93f + 0.16f * Rand01(Cell.X, Cell.Y, Salt));
	const FLinearColor Tint = Vary(RockSideColor, 0.26f, Cell.X, Cell.Y, Salt + 1);
	const float Phase = 2.f * PI * Rand01(Cell.X, Cell.Y, Salt + 2);
	// Rock can bed into blocked neighbours. Keep every vertex inside the cell
	// on a walkable side, including the small fragments along the toe.
	const float Limit = CellSize * 0.49f, Embed = CellSize * 0.60f;
	const float MinX = Mid.X - (IsSolid(Cell + FIntPoint(-1, 0)) ? Embed : Limit);
	const float MaxX = Mid.X + (IsSolid(Cell + FIntPoint(1, 0)) ? Embed : Limit);
	const float MinY = Mid.Y - (IsSolid(Cell + FIntPoint(0, -1)) ? Embed : Limit);
	const float MaxY = Mid.Y + (IsSolid(Cell + FIntPoint(0, 1)) ? Embed : Limit);
	constexpr int32 Sides = 7;
	FVector Foot[Sides], Shoulder[Sides], Crown[Sides];
	auto Point = [&](float RX, float RY, float Z)
	{
		FVector P = Base + (Forward * (B.RadiusX * RX) + Side * (B.RadiusY * RY)) * Scale;
		P.X = FMath::Clamp<double>(P.X, MinX, MaxX);
		P.Y = FMath::Clamp<double>(P.Y, MinY, MaxY);
		// Chamfer a corner shared by two walls and an open diagonal cell.
		// The half-plane keeps the whole triangle out, including its edges.
		const double DX = P.X - Mid.X, DY = P.Y - Mid.Y;
		const int32 SX = DX >= 0 ? 1 : -1, SY = DY >= 0 ? 1 : -1;
		const double CornerExcess = FMath::Abs(DX) + FMath::Abs(DY) - 2.0 * Limit;
		if (CornerExcess > 0.0 && !IsSolid(Cell + FIntPoint(SX, SY)))
		{
			P.X -= SX * CornerExcess * 0.5;
			P.Y -= SY * CornerExcess * 0.5;
		}
		P.Z += H * Z;
		return P;
	};
	for (int32 I = 0; I < Sides; ++I)
	{
		const float Angle = Phase + 2.f * PI * (I + 0.26f * Rand01(Cell.X, Cell.Y, Salt + 3 + I)) / Sides;
		const float RX = FMath::Cos(Angle), RY = FMath::Sin(Angle);
		const float WidthK = 0.87f + 0.14f * Rand01(Cell.X, Cell.Y, Salt + 10 + I);
		Foot[I] = Point(RX * 0.81f, RY * 0.81f, 0.f);
		Shoulder[I] = Point(RX * WidthK, RY * WidthK, 0.36f + 0.23f * Rand01(Cell.X, Cell.Y, Salt + 17 + I));
		Crown[I] = Point(RX * 0.55f + 0.16f, RY * 0.62f - 0.12f, 0.64f + 0.20f * RX + 0.12f * Rand01(Cell.X, Cell.Y, Salt + 24 + I));
	}
	const FVector Apex = Point(0.32f, -0.18f, 1.f);
	for (int32 I = 0; I < Sides; ++I)
	{
		const int32 J = (I + 1) % Sides;
		const FVector Out = ((Shoulder[I] + Shoulder[J]) * 0.5f - Base) * FVector(1, 1, 0);
		const FLinearColor Face = Vary(Tint, 0.09f, Cell.X, Cell.Y, Salt + 31 + I);
		Rock.AddTriangle(Base, Foot[J], Foot[I], Face, -FVector::UpVector);
		Rock.AddQuad(Foot[I], Foot[J], Shoulder[J], Shoulder[I], Face, Out);
		Rock.AddQuad(Shoulder[I], Shoulder[J], Crown[J], Crown[I], Face, Out);
		Rock.AddTriangle(Crown[I], Crown[J], Apex, Face, FVector::UpVector);
	}
}

bool ATWDigGrid::StartStoryRockfall(const FIntPoint& Cell)
{
	if (PlanChar(Cell) != TEXT('%') || SettledStoryRockfalls.Contains(Cell)
		|| StoryRockfalls.ContainsByPredicate([&](const FStoryRockfall& Fall) { return Fall.Cell == Cell; }))
	{
		return false;
	}

	FStoryRockfall& Fall = StoryRockfalls.AddDefaulted_GetRef();
	Fall.Cell = Cell;
	for (int32 Stone = 0; Stone < StoryStoneCount; ++Stone)
	{
		UProceduralMeshComponent* Mesh = NewObject<UProceduralMeshComponent>(this);
		Mesh->SetupAttachment(GetRootComponent());
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetVisibility(false);
		Mesh->RegisterComponent();
		FTWMeshBuilder Rock;
		Rock.SetBakeLighting(!bTextured);
		Rock.SetWorldUV(bTextured, 380.f);
		AddStoryRubble(Cell, Stone, Rock);
		Rock.ApplyToSection(Mesh, 0, false, bTextured ? RockMaterial.Get() : FTWMeshBuilder::GetVertexColorMaterial());
		Fall.Stones.Add(Mesh);
	}
	return true;
}

void ATWDigGrid::TickStoryRockfalls(float DeltaSeconds)
{
	constexpr float FallTime = 0.56f;
	for (int32 Index = StoryRockfalls.Num() - 1; Index >= 0; --Index)
	{
		FStoryRockfall& Fall = StoryRockfalls[Index];
		Fall.Elapsed += DeltaSeconds;
		const FVector Base = CellToWorld(Fall.Cell) - GetActorLocation();
		for (int32 Stone = 0; Stone < Fall.Stones.Num(); ++Stone)
		{
			if (UProceduralMeshComponent* Mesh = Fall.Stones[Stone].Get(); Mesh && Fall.Elapsed >= StoryStoneDelay(Stone))
			{
				const float T = FMath::Min(1.f, (Fall.Elapsed - StoryStoneDelay(Stone)) / FallTime);
				const FVector Offset = StoryStoneOffset(Fall.Cell, Stone);
				const FVector Drift(-Offset.X * 0.6f, -Offset.Y * 0.55f, 250.f + 8.f * Stone);
				const FRotator Rotation = FRotator(60.f, Stone * 33.f, -35.f) * (1.f - T);
				const FVector Pivot = Base + Offset;
				Mesh->SetRelativeLocationAndRotation(Pivot - Rotation.RotateVector(Pivot) + Drift * (1.f - T * T), Rotation);
				Mesh->SetVisibility(true);
			}
		}
		if (Fall.Elapsed >= FallTime + StoryStoneDelay(StoryStoneCount - 1))
		{
			for (const TWeakObjectPtr<UProceduralMeshComponent>& Stone : Fall.Stones)
			{
				if (Stone.IsValid()) { Stone->DestroyComponent(); }
			}
			SettledStoryRockfalls.Add(Fall.Cell);
			DirtyChunks.Add(ChunkIndexOf(Fall.Cell));
			UE_LOG(LogTemp, Log, TEXT("TWStory: rockfall settled at %d,%d"), Fall.Cell.X, Fall.Cell.Y);
			StoryRockfalls.RemoveAtSwap(Index);
		}
	}
}


// Запросы и копание


bool ATWDigGrid::IsInside(const FIntPoint& Cell) const
{
	return Cell.X >= 0 && Cell.Y >= 0 && Cell.X < Width && Cell.Y < Height;
}

ETWCell ATWDigGrid::GetCell(const FIntPoint& Cell) const
{
	if (!IsInside(Cell) || !Cells.IsValidIndex(ToIndex(Cell)))
	{
		return ETWCell::Bedrock;
	}
	return Cells[ToIndex(Cell)];
}

FIntPoint ATWDigGrid::WorldToCell(const FVector& WorldLocation) const
{
	const FVector Local = WorldLocation - GetActorLocation();
	return FIntPoint(FMath::FloorToInt(Local.X / CellSize), FMath::FloorToInt(Local.Y / CellSize));
}

FVector ATWDigGrid::CellToWorld(const FIntPoint& Cell) const
{
	return GetActorLocation() + FVector((Cell.X + 0.5f) * CellSize, (Cell.Y + 0.5f) * CellSize, 0.f);
}

bool ATWDigGrid::IsStoryInterior(const FIntPoint& Cell) const
{
	return KindAt(Cell) == PkRoom || KindAt(Cell) == PkDoor;
}

bool ATWDigGrid::SlideStoryWardrobe(const FIntPoint& Cell, float CellsX, float Seconds, ATWUnit* Pusher)
{
	if (!IsInside(Cell) || StoryWardrobe.Mesh.IsValid() || !IsOpen(Cell + FIntPoint(FMath::RoundToInt(CellsX), 0)))
	{
		return false;
	}
	TArray<int32> Here;
	PropsByCell.MultiFind(ToIndex(Cell), Here);
	const int32* Index = Here.FindByPredicate([this](int32 Prop) { return Props[Prop].Type == PropWardrobe; });
	if (!Index)
	{
		return false;
	}

	FTWProp Prop = Props[*Index];
	StoryWardrobe.Start = Prop.Pos;
	StoryWardrobe.End = Prop.Pos + FVector(CellsX * CellSize, 0, 0);
	StoryWardrobe.Duration = Seconds;
	StoryWardrobe.Prop = *Index;
	StoryWardrobe.CellIndex = ToIndex(Cell);
	if (Pusher)
	{
		StoryWardrobe.Pusher = Pusher;
		StoryWardrobe.PusherStartX = Pusher->GetActorLocation().X;
		AddTickPrerequisiteActor(Pusher);
	}
	Prop.Pos = FVector::ZeroVector;

	UProceduralMeshComponent* Mesh = NewObject<UProceduralMeshComponent>(this);
	Mesh->SetupAttachment(GetRootComponent());
	Mesh->SetRelativeLocation(StoryWardrobe.Start);
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->RegisterComponent();
	FTWMeshBuilder Wood, Rock, Glow, Misc;
	Wood.SetBakeLighting(!bTextured);
	Wood.SetWorldUV(bTextured, 150.f);
	Misc.SetBakeLighting(MiscMaterial == nullptr);
	AddProp(Prop, Wood, Rock, Glow, Misc);
	Wood.ApplyToSection(Mesh, 0, false, bTextured ? WoodMaterial.Get() : FTWMeshBuilder::GetVertexColorMaterial());
	Misc.ApplyToSection(Mesh, 1, false, MiscMaterial ? MiscMaterial.Get() : FTWMeshBuilder::GetVertexColorMaterial());
	StoryWardrobe.Mesh = Mesh;
	RebuildChunk(ChunkIndexOf(Cell));
	return true;
}

FVector ATWDigGrid::GetWorldMin() const
{
	return GetActorLocation();
}

FVector ATWDigGrid::GetWorldMax() const
{
	return GetActorLocation() + FVector(Width * CellSize, Height * CellSize, 0.f);
}

bool ATWDigGrid::AddDigProgress(const FIntPoint& Cell, float Amount)
{
	return AddDigProgress(Cell, Amount, false);
}

bool ATWDigGrid::AddDigProgress(const FIntPoint& Cell, float Amount, bool bDynamite)
{
	if (!IsInside(Cell))
	{
		return false;
	}

	const int32 Index = ToIndex(Cell);
	if (Cells[Index] == ETWCell::Open)
	{
		return true;
	}
	if (Cells[Index] != ETWCell::Rock || (!bDynamite && IsStoryMap() && NeedsBlast(PlanChar(Cell))))
	{
		return false;
	}

	DigProgress[Index] += Amount;
	if (DigProgress[Index] >= DigTime)
	{
		Cells[Index] = ETWCell::Open;
		WasDug[Index] = 1;
		DigProgress[Index] = 0.f;

		if (ChunksX > 0)
		{
			// Стены соседних клеток могут лежать в соседних чанках
			DirtyChunks.Add(ChunkIndexOf(Cell));
			static const FIntPoint Around[4] = { FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1) };
			for (const FIntPoint& D : Around)
			{
				if (IsInside(Cell + D))
				{
					DirtyChunks.Add(ChunkIndexOf(Cell + D));
				}
			}
		}
		OnCellDug.Broadcast(Cell);
		return true;
	}
	return false;
}

bool ATWDigGrid::FindPath(const FIntPoint& From, const FIntPoint& To, TArray<FIntPoint>& OutPath, const FVector* StartPos, const FVector* EndPos) const
{
	const int32 RockCost = FTWPathfinder::BaseCost + FMath::Max(0, DigPathPenalty);

	return FTWPathfinder::FindPath(From, To, GetSize(),
		[this, RockCost](const FIntPoint& Cell) -> int32
		{
			if (StoryTrainCells.Contains(Cell)) { return -1; }
			if (IsStoryMap())
			{
				const TCHAR Plan=PlanChar(Cell);
				if (Plan==TEXT('<') || Plan==TEXT('>') || Plan==TEXT('4') || Plan==TEXT('5')) { return -1; }
			}
			switch (GetCell(Cell))
			{
			case ETWCell::Open:  return FTWPathfinder::BaseCost;
			case ETWCell::Rock:  return IsStoryMap() && NeedsBlast(PlanChar(Cell)) ? -1 : RockCost;
			default:             return -1;
			}
		},
		[this, From, To, StartPos, EndPos](const FIntPoint& P, const FIntPoint& Q)
		{
			if (!IsStoryMap()) { return 0; }
			const FVector Start = ((P == From && StartPos) ? *StartPos : CellToWorld(P)) * FVector(1, 1, 0);
			const FVector End = ((Q == To && EndPos) ? *EndPos : CellToWorld(Q)) * FVector(1, 1, 0);
			for (int32 Y = FMath::Max(0, FMath::Min(P.Y, Q.Y) - 1); Y <= FMath::Min(Height - 1, FMath::Max(P.Y, Q.Y) + 1); ++Y)
			{
				for (int32 X = FMath::Max(0, FMath::Min(P.X, Q.X) - 1); X <= FMath::Min(Width - 1, FMath::Max(P.X, Q.X) + 1); ++X)
				{
					for (auto It = PropsByCell.CreateConstKeyIterator(ToIndex(FIntPoint(X, Y))); It; ++It)
					{
						FVector A, B;
						float Radius;
						if (!PropCapsule(Props[It.Value()], A, B, Radius)) { continue; }
						A.Z = B.Z = 0.f;
						const float ClearanceSq = FMath::Square(Radius + 24.f);
						// The first/last cell may contain an offset seat, vendor or cover spot.
						if ((P == From && FVector::DistSquared(Start, FMath::ClosestPointOnSegment(Start, A, B)) < ClearanceSq)
							|| (Q == To && FVector::DistSquared(End, FMath::ClosestPointOnSegment(End, A, B)) < ClearanceSq))
						{
							continue;
						}
						FVector OnStep, OnProp;
						FMath::SegmentDistToSegmentSafe(Start, End, A, B, OnStep, OnProp);
						if (FVector::DistSquared(OnStep, OnProp) < ClearanceSq)
						{
							// Keep narrow compulsory passages reachable through local climb/avoidance.
							return 2000;
						}
					}
				}
			}
			return 0;
		}, OutPath);
}

bool ATWDigGrid::TraceCellUnderRay(const FVector& Origin, const FVector& Direction, FIntPoint& OutCell) const
{
	const FVector Dir = Direction.GetSafeNormal();
	if (Dir.Z > -0.01f)
	{
		return false;
	}

	const float FloorZ = GetActorLocation().Z;
	const float TopZ = FloorZ + WallHeight * 0.9f;
	const float TStart = FMath::Max(0.f, (TopZ - Origin.Z) / Dir.Z);
	const float TEnd = (FloorZ - Origin.Z) / Dir.Z;

	// Идём по лучу от высоты верха стен до пола: первая порода — это клик по стене
	const int32 Steps = 240;
	for (int32 i = 0; i <= Steps; ++i)
	{
		const FVector P = Origin + Dir * FMath::Lerp(TStart, TEnd, static_cast<float>(i) / Steps);
		const FIntPoint C = WorldToCell(P);
		if (IsInside(C) && IsSolid(C))
		{
			OutCell = C;
			return true;
		}
	}
	OutCell = WorldToCell(Origin + Dir * TEnd);
	return IsInside(OutCell);
}

bool ATWDigGrid::HasLineOfSight(const FVector& From, const FVector& To) const
{
	const FIntPoint StartCell = WorldToCell(From);
	const FIntPoint EndCell = WorldToCell(To);
	const float Distance = FVector::Dist2D(From, To);
	const int32 Steps = FMath::Max(1, FMath::CeilToInt(Distance / (CellSize * 0.25f)));

	for (int32 i = 1; i < Steps; ++i)
	{
		const FVector P = FMath::Lerp(From, To, static_cast<float>(i) / Steps);
		const FIntPoint C = WorldToCell(P);
		if (C != StartCell && C != EndCell && (!IsOpen(C) || !IsStoryDoorOpen(C)))
		{
			return false;
		}
	}
	return true;
}

void ATWDigGrid::CollectOpenCellsNear(const FIntPoint& Center, int32 Count, TArray<FIntPoint>& OutCells) const
{
	OutCells.Reset();
	if (Count <= 0 || !IsInside(Center))
	{
		return;
	}

	if (IsOpen(Center))
	{
		TArray<FIntPoint> Queue;
		TSet<FIntPoint> Visited;
		Queue.Add(Center);
		Visited.Add(Center);

		static const FIntPoint Directions[4] = { FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1) };

		for (int32 Head = 0; Head < Queue.Num() && OutCells.Num() < Count; ++Head)
		{
			const FIntPoint P = Queue[Head];
			OutCells.Add(P);

			for (const FIntPoint& D : Directions)
			{
				const FIntPoint Q = P + D;
				if (!Visited.Contains(Q) && IsOpen(Q))
				{
					Visited.Add(Q);
					Queue.Add(Q);
				}
			}
		}
	}

	while (OutCells.Num() < Count)
	{
		OutCells.Add(Center);
	}
}

bool ATWDigGrid::FindRemoteOpenCell(FRandomStream& Rng, int32 MinDistanceFromBases, FIntPoint& OutCell) const
{
	for (int32 Attempt = 0; Attempt < 400; ++Attempt)
	{
		const FIntPoint C(Rng.RandRange(1, Width - 2), Rng.RandRange(1, Height - 2));
		if (!IsOpen(C))
		{
			continue;
		}
		const float D0 = FVector2D::Distance(FVector2D(C.X, C.Y), FVector2D(BaseCells[0].X, BaseCells[0].Y));
		const float D1 = FVector2D::Distance(FVector2D(C.X, C.Y), FVector2D(BaseCells[1].X, BaseCells[1].Y));
		if (D0 >= MinDistanceFromBases && D1 >= MinDistanceFromBases)
		{
			OutCell = C;
			return true;
		}
	}
	return false;
}

FIntPoint ATWDigGrid::GetBaseCell(ETWFaction Faction) const
{
	switch (Faction)
	{
	case ETWFaction::KingsLeave:   return BaseCells[0];
	case ETWFaction::QueensDecree: return BaseCells[1];
	default:                       return PointCells.Num() > 0 ? PointCells[0] : FIntPoint(Width / 2, Height / 2);
	}
}


// Антураж шахты: генерация реквизита и укрытия


bool ATWDigGrid::IsTrainRail(const FIntPoint& Cell) const
{
	if (IsStoryMap() || !IsInside(Cell) || Cells[ToIndex(Cell)] != ETWCell::Open)
	{
		return false;
	}
	return (Cell.Y == BaseCells[0].Y - 3 && Cell.X <= BaseCells[0].X + 3) || (Cell.Y == BaseCells[1].Y + 3 && Cell.X >= BaseCells[1].X - 3);
}

void ATWDigGrid::GetTrainPath(ETWFaction Faction, FVector& OutStart, FVector& OutStop, FVector& OutDir) const
{
	const bool bFirst = Faction == ETWFaction::KingsLeave;
	const FIntPoint B = BaseCells[bFirst ? 0 : 1];
	const float Y = ((bFirst ? B.Y - 3 : B.Y + 3) + 0.5f) * CellSize;
	OutDir = bFirst ? FVector(1, 0, 0) : FVector(-1, 0, 0);
	const float StopX = (B.X + 0.5f) * CellSize + OutDir.X * CellSize * 2.5f;
	const float StartX = bFirst ? -CellSize * 6.f : (Width + 6) * CellSize;
	const FVector Org = GetActorLocation() * FVector(1, 1, 0);
	OutStart = Org + FVector(StartX, Y, 0.f);
	OutStop = Org + FVector(StopX, Y, 0.f);
}

bool ATWDigGrid::IsRailCell(const FIntPoint& Cell) const
{
	if (IsStoryMap())
	{
		const TCHAR Mark = PlanChar(Cell);
		return Mark == TEXT('7') || Mark == TEXT('8') || Mark == TEXT('9');
	}
	if (IsTrainRail(Cell))
	{
		return true;
	}
	if (Cell.Y % 9 != 4 || !IsInside(Cell) || Cells[ToIndex(Cell)] != ETWCell::Open || WasDug[ToIndex(Cell)])
	{
		return false;
	}
	const FIntPoint L(Cell.X - 1, Cell.Y), R(Cell.X + 1, Cell.Y);
	return IsInside(L) && IsInside(R) && Cells[ToIndex(L)] == ETWCell::Open && Cells[ToIndex(R)] == ETWCell::Open
		&& DistanceToSpecial(Cell) >= 2.5f;
}


// карта сюжета по плану (цитадель): улицы, дома в скале с фасадами, мебель, метки мест


TCHAR ATWDigGrid::PlanChar(const FIntPoint& Cell) const
{
	const int32 Row = Cell.Y - 1, Col = Cell.X - 1;
	if (!PlanRows.IsValidIndex(Row) || Col < 0 || Col >= PlanRows[Row].Len())
	{
		return TEXT('#');
	}
	return PlanRows[Row][Col];
}

bool ATWDigGrid::IsExcavatedPlanCell(const FIntPoint& Cell) const
{
	if (!IsInside(Cell) || !IsOpen(Cell)) { return false; }
	const TCHAR Symbol = PlanChar(Cell);
	return Symbol == TEXT('=') || NeedsBlast(Symbol);
}

void ATWDigGrid::BuildFromPlan()
{
	int32 MaxLen = 0;
	for (const FString& R : PlanRows)
	{
		MaxLen = FMath::Max(MaxLen, R.Len());
	}
	Width = FMath::Clamp(MaxLen + 2, 8, 160);
	Height = FMath::Clamp(PlanRows.Num() + 2, 8, 160);
	Cells.Init(ETWCell::Bedrock, Width * Height);
	WasDug.Init(0, Width * Height);
	DigProgress.Init(0.f, Width * Height);
	PlanMarks.Reset();
	FIntPoint FirstOpen(-1, -1);
	for (int32 Y = 1; Y < Height - 1; ++Y)
	{
		for (int32 X = 1; X < Width - 1; ++X)
		{
			const FIntPoint C(X, Y);
			const TCHAR Ch = PlanChar(C);
			const bool bSolid = Ch == TEXT('#') || Ch == TEXT('h') || Ch == TEXT(' ') || Ch == TEXT('!') || Ch == TEXT('~') || Ch == TEXT('%') || Ch == TEXT('|');
			const bool bDiggable = Ch == TEXT('=') || NeedsBlast(Ch);
			Cells[ToIndex(C)] = bDiggable ? ETWCell::Rock : (bSolid ? ETWCell::Bedrock : ETWCell::Open);
			WasDug[ToIndex(C)] = bDiggable ? 0 : 1;
			if (Cells[ToIndex(C)] == ETWCell::Open && FirstOpen.X < 0)
			{
				FirstOpen = C;
			}
			if (Ch >= TEXT('A') && Ch <= TEXT('Z'))
			{
				PlanMarks.Add(static_cast<int32>(Ch), C);
			}
		}
	}
	const FIntPoint* P = PlanMarks.Find(static_cast<int32>(TEXT('P')));
	const FIntPoint* Q = PlanMarks.Find(static_cast<int32>(TEXT('Q')));
	BaseCells[0] = P ? *P : FirstOpen;
	BaseCells[1] = Q ? *Q : BaseCells[0];
	PointCells.Reset();
	BuildPlanKinds();
	UE_LOG(LogTemp, Log, TEXT("TWStory: карта по плану %dx%d, меток %d"), Width, Height, PlanMarks.Num());
}



void ATWDigGrid::GenerateProps()
{
	Props.Reset();
	PropsByCell.Reset();
	FRandomStream R(Seed + 777);
	auto Add = [&](const FIntPoint& Cell, uint8 Type, float Radius, float Cover, float Yaw, const FVector& Offset)
	{
		if (IsTrainRail(Cell) || IsTrainRail(Cell + FIntPoint(0, 1)) || IsTrainRail(Cell - FIntPoint(0, 1)))
		{
			return;   // путь бронепоезда и обочины свободны
		}
		FTWProp P;
		P.Pos = FVector((Cell.X + 0.5f) * CellSize, (Cell.Y + 0.5f) * CellSize, 0.f) + Offset;
		P.Type = Type; P.Radius = Radius; P.Cover = Cover; P.Yaw = Yaw;
		const int32 Index = Props.Add(P);
		PropsByCell.Add(ToIndex(Cell), Index);
	};
	static const FIntPoint Dirs[4] = { FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1) };

	for (int32 Y = 1; Y < Height - 1; ++Y)
	{
		for (int32 X = 1; X < Width - 1; ++X)
		{
			const FIntPoint Cell(X, Y);
			if (Cells[ToIndex(Cell)] != ETWCell::Open)
			{
				continue;
			}
			const float Special = DistanceToSpecial(Cell);
			int32 Solid = 0;
			FIntPoint WallDir(0, 0);
			for (const FIntPoint& D : Dirs)
			{
				if (IsSolid(Cell + D)) { ++Solid; WallDir = D; }
			}
			const FVector Jitter(R.FRandRange(-40.f, 40.f), R.FRandRange(-40.f, 40.f), 0.f);

			// Мешки с песком кольцом вокруг точек захвата, колючка перед базами
			for (const FIntPoint& P : PointCells)
			{
				const int32 Cheb = FMath::Max(FMath::Abs(X - P.X), FMath::Abs(Y - P.Y));
				if (Cheb == 4 && ((X + Y) % 2 == 0) && R.FRand() < 0.7f)
				{
					const float Yaw = FMath::RadiansToDegrees(FMath::Atan2(float(Y - P.Y), float(X - P.X)));
					Add(Cell, PropSandbags, 100.f, 0.3f, Yaw, FVector::ZeroVector);
				}
			}
			for (const FIntPoint& B : { BaseCells[0], BaseCells[1] })
			{
				const int32 Cheb = FMath::Max(FMath::Abs(X - B.X), FMath::Abs(Y - B.Y));
				if (Cheb == 6 && ((X + Y) % 3 == 0))
				{
					const float Yaw = FMath::RadiansToDegrees(FMath::Atan2(float(Y - B.Y), float(X - B.X))) + 90.f;
					Add(Cell, PropWire, 60.f, 0.9f, Yaw, FVector::ZeroVector);
				}
			}
			if (Special < 3.5f)
			{
				continue;
			}
			if (IsTrainRail(Cell))
			{
				continue;   // путь бронепоезда свободен
			}
			if (IsRailCell(Cell))
			{
				if (R.FRand() < 0.13f)
				{
					Add(Cell, PropCart, 80.f, 0.45f, 0.f, FVector(R.FRandRange(-30.f, 30.f), 0.f, 0.f));
				}
				else if (X % 6 == 0)
				{
					Add(Cell, PropLantern, 20.f, 1.f, 0.f, FVector(0.f, 72.f, 0.f));
				}
				continue;
			}
			const float H = R.FRand();
			if (H < 0.045f)       Add(Cell, PropCrates, 60.f, 0.5f, R.FRandRange(0.f, 90.f), Jitter);
			else if (H < 0.070f)  Add(Cell, PropBarrel, 36.f, 0.7f, 0.f, Jitter);
			else if (H < 0.080f)  Add(Cell, PropExplosiveBarrel, 36.f, 0.7f, 0.f, Jitter);
			else if (H < 0.095f)  Add(Cell, PropBones, 40.f, 1.f, R.FRandRange(0.f, 360.f), Jitter);
			else if (Solid > 0 && H < 0.145f)
			{
				const FVector ToWall(WallDir.X, WallDir.Y, 0.f);
				Add(Cell, R.FRand() < 0.6f ? PropMushrooms : PropOrePile, 45.f, 0.65f, 0.f, ToWall * CellSize * 0.3f);
			}
		}
	}
	// ящики с добычей (6-10): вдали от баз и точек; вскрыть ломиком — припасы, гранаты, фильтры
	{
		TArray<FIntPoint> Spots;
		for (int32 Y = 2; Y < Height - 2; ++Y)
		{
			for (int32 X = 2; X < Width - 2; ++X)
			{
				const FIntPoint Cell(X, Y);
				if (Cells[ToIndex(Cell)] == ETWCell::Open && DistanceToSpecial(Cell) >= 6.f && !IsRailCell(Cell) && !PropsByCell.Contains(ToIndex(Cell)))
				{
					Spots.Add(Cell);
				}
			}
		}
		const int32 Want = 6 + R.RandRange(0, 4);
		for (int32 k = 0; k < Want && Spots.Num() > 0; ++k)
		{
			const int32 Pick = R.RandRange(0, Spots.Num() - 1);
			const FIntPoint Cell = Spots[Pick];
			Spots.RemoveAtSwap(Pick);
			// не кучей: убрать соседей ближе 8 клеток
			Spots.RemoveAll([&](const FIntPoint& O) { return FMath::Abs(O.X - Cell.X) + FMath::Abs(O.Y - Cell.Y) < 8; });
			Add(Cell, PropLoot, 45.f, 0.6f, R.FRandRange(0.f, 360.f), FVector(R.FRandRange(-25.f, 25.f), R.FRandRange(-25.f, 25.f), 0.f));
			if (Props.Num() > 0 && Props.Last().Type == PropLoot)
			{
				Props.Last().Charges = 1;
			}
		}
	}
	UE_LOG(LogTemp, Log, TEXT("TunnelWar: props %d"), Props.Num());
}

int32 ATWDigGrid::FindChargedProp(const FVector& Where, uint8 Type, float Radius, FVector* OutPos) const
{
	const FVector Org = GetActorLocation() * FVector(1, 1, 0);
	const FIntPoint C = WorldToCell(Where);
	const int32 RC = FMath::CeilToInt(Radius / CellSize) + 1;
	int32 Best = INDEX_NONE;
	float BestD = Radius * Radius;
	for (int32 DY = -RC; DY <= RC; ++DY)
	{
		for (int32 DX = -RC; DX <= RC; ++DX)
		{
			const FIntPoint N(C.X + DX, C.Y + DY);
			if (!IsInside(N))
			{
				continue;
			}
			TArray<int32> Here;
			PropsByCell.MultiFind(ToIndex(N), Here);
			for (const int32 Idx : Here)
			{
				const FTWProp& Pr = Props[Idx];
				const float D = FVector::DistSquared2D(Org + Pr.Pos, Where);
				if (Pr.Type == Type && Pr.Charges > 0 && D < BestD)
				{
					BestD = D;
					Best = Idx;
				}
			}
		}
	}
	if (Best != INDEX_NONE && OutPos)
	{
		*OutPos = Org + Props[Best].Pos;
	}
	return Best;
}

bool ATWDigGrid::PropCapsule(const FTWProp& Pr, FVector& OutA, FVector& OutB, float& OutR) const
{
	// форма столкновения — по тому же раскладу, что и меш в AddProp (ряд бочек, штабель ящиков, вагонетка)
	const FVector Org = GetActorLocation() * FVector(1, 1, 0);
	const int32 S0 = FMath::FloorToInt(Pr.Pos.X * 0.37f + Pr.Pos.Y * 0.71f);
	auto Rnd = [&](int32 Salt) { return Rand01(S0, int32(Pr.Type), Salt); };
	const FVector Fwd = FRotator(0.f, Pr.Yaw, 0.f).Vector();
	OutA = OutB = Org + Pr.Pos;
	switch (Pr.Type)
	{
	case PropCrates:
	{
		const int32 N = 1 + FMath::FloorToInt(Rnd(1) * 3.f);
		const float A = 24.f + 5.f * Rnd(2);
		if (N >= 2)
		{
			OutB = OutA + Fwd * (A * 2.2f);
		}
		OutR = A * 1.12f;
		return true;
	}
	case PropCart:
		OutA -= FVector(30.f, 0.f, 0.f);
		OutB += FVector(30.f, 0.f, 0.f);
		OutR = 42.f;
		return true;
	case PropBarrel:
	case PropExplosiveBarrel:
		if (Rnd(7) < 0.4f)
		{
			OutB = OutA + Fwd * 60.f;   // вторая бочка в ряду
		}
		OutR = 31.f;
		return true;
	case PropLoot:
	case PropSupply:
		OutR = 36.f;
		return true;
	case PropSandbags:
	{
		const FVector Side = FRotator(0.f, Pr.Yaw + 90.f, 0.f).Vector();
		OutA = OutA - Side * 100.f;
		OutB = OutB + Side * 100.f;
		OutR = 22.f;
		return true;
	}
	case PropStall:
	{
		const FVector Side = FRotator(0.f, Pr.Yaw + 90.f, 0.f).Vector();
		OutA = OutA - Side * 62.f;
		OutB = OutB + Side * 62.f;
		OutR = 34.f;
		return true;
	}
	case PropTable:
	{
		const FVector Side = FRotator(0.f, Pr.Yaw + 90.f, 0.f).Vector();
		OutA = OutA - Side * 30.f;
		OutB = OutB + Side * 30.f;
		OutR = 74.f;      // стол с лавками по обе стороны
		return true;
	}
	case PropDormCot:
	case PropBed:
		OutA = OutA - Fwd * 62.f;
		OutB = OutB + Fwd * 62.f;
		OutR = 42.f;
		return true;
	case PropFeeder:
		OutA = OutA - Fwd * 48.f;
		OutB = OutB + Fwd * 48.f;
		OutR = 22.f;
		return true;
	default:
		return CitadelCapsule(Pr, OutA, OutB, OutR);
	}
}

FVector ATWDigGrid::PropPushOut(const FVector& WorldPos, float BodyRadius, int32 IgnoreProp) const
{
	const FIntPoint C = WorldToCell(WorldPos);
	FVector Push = FVector::ZeroVector;
	for (int32 DY = -1; DY <= 1; ++DY)
	{
		for (int32 DX = -1; DX <= 1; ++DX)
		{
			const FIntPoint N(C.X + DX, C.Y + DY);
			if (!IsInside(N))
			{
				continue;
			}
			TArray<int32> Here;
			PropsByCell.MultiFind(ToIndex(N), Here);
			for (const int32 Idx : Here)
			{
				FVector A, B;
				float R = 0.f;
				if (Idx == IgnoreProp || !PropCapsule(Props[Idx], A, B, R))
				{
					continue;
				}
				const FVector Closest = FMath::ClosestPointOnSegment(FVector(WorldPos.X, WorldPos.Y, A.Z), A, B);
				FVector D = WorldPos - Closest;
				D.Z = 0.f;
				const float Dist = D.Size();
				const float Need = R + BodyRadius;
				if (Dist < Need)
				{
					Push += (Dist > 1.f ? D / Dist : FVector(1, 0, 0)) * (Need - Dist);
				}
			}
		}
	}
	return Push;
}

float ATWDigGrid::PropDistance(int32 Index, const FVector& WorldPos) const
{
	FVector A, B;
	float R = 0.f;
	if (!Props.IsValidIndex(Index) || !PropCapsule(Props[Index], A, B, R))
	{
		return TNumericLimits<float>::Max();
	}
	const FVector Closest = FMath::ClosestPointOnSegment(FVector(WorldPos.X, WorldPos.Y, A.Z), A, B);
	return FVector::Dist2D(WorldPos, Closest) - R;
}

FVector ATWDigGrid::PropAway(int32 Index, const FVector& WorldPos) const
{
	FVector A, B;
	float R = 0.f;
	if (!Props.IsValidIndex(Index) || !PropCapsule(Props[Index], A, B, R))
	{
		return FVector::ZeroVector;
	}
	const FVector Closest = FMath::ClosestPointOnSegment(FVector(WorldPos.X, WorldPos.Y, A.Z), A, B);
	FVector D(WorldPos.X - Closest.X, WorldPos.Y - Closest.Y, 0.f);
	if (D.SizeSquared() < 1.f)
	{
		const FVector Ax = (B - A).GetSafeNormal2D();
		D = Ax.IsNearlyZero() ? FVector(1.f, 0.f, 0.f) : FVector(-Ax.Y, Ax.X, 0.f);
	}
	return D.GetSafeNormal();
}

bool ATWDigGrid::PropClimbable(int32 Index) const
{
	if (!Props.IsValidIndex(Index))
	{
		return false;
	}
	const uint8 Ty = Props[Index].Type;
	return Ty == PropSandbags || Ty == PropCrates || Ty == PropLoot || Ty == PropSupply;
}

bool ATWDigGrid::PropBlocking(const FVector& From, const FVector& To, float BodyRadius, int32& OutProp, FVector& OutVia, bool& bOutClimb) const
{
	// ячейки пути 2 м, реквизит в них не учитывается — боец упирался в мешки/ящики посреди туннеля и стоял.
	// Теперь: кто поперёк пути — обойти у свободного конца; мешки от стены до стены (они длиннее ширины туннеля) — перелезть.
	OutProp = INDEX_NONE;
	bOutClimb = false;
	const FVector F(From.X, From.Y, 0.f), T(To.X, To.Y, 0.f);
	const FIntPoint C0 = WorldToCell(From), C1 = WorldToCell(To);
	float Best = TNumericLimits<float>::Max();
	FVector BA = F, BB = F;
	float BR = 0.f;
	TSet<int32> Seen;
	for (int32 Y = FMath::Min(C0.Y, C1.Y) - 1; Y <= FMath::Max(C0.Y, C1.Y) + 1; ++Y)
	{
		for (int32 X = FMath::Min(C0.X, C1.X) - 1; X <= FMath::Max(C0.X, C1.X) + 1; ++X)
		{
			const FIntPoint N(X, Y);
			if (!IsInside(N))
			{
				continue;
			}
			TArray<int32> Here;
			PropsByCell.MultiFind(ToIndex(N), Here);
			for (const int32 Idx : Here)
			{
				if (Seen.Contains(Idx))
				{
					continue;
				}
				Seen.Add(Idx);
				FVector A, B;
				float R = 0.f;
				if (!PropCapsule(Props[Idx], A, B, R))
				{
					continue;
				}
				A.Z = 0.f;
				B.Z = 0.f;
				FVector PS, PQ;
				FMath::SegmentDistToSegmentSafe(F, T, A, B, PS, PQ);
				if (FVector::Dist(PS, PQ) >= R + BodyRadius - 3.f)
				{
					continue;
				}
				const float Along = FVector::Dist(F, PS);
				if (Along < Best)
				{
					Best = Along;
					OutProp = Idx;
					BA = A;
					BB = B;
					BR = R;
				}
			}
		}
	}
	if (OutProp == INDEX_NONE)
	{
		return false;
	}
	// обход у концов (у круглого — сбоку от направления хода)
	const FVector Move = (T - F).GetSafeNormal();
	FVector Axis = (BB - BA).GetSafeNormal();
	if (Axis.IsNearlyZero())
	{
		Axis = FVector(-Move.Y, Move.X, 0.f);
	}
	const float Off = BR + BodyRadius + 16.f;
	float BestCost = TNumericLimits<float>::Max();
	bool bFound = false;
	for (int32 e = 0; e < 2; ++e)
	{
		const FVector End = e == 0 ? BA - Axis * Off : BB + Axis * Off;
		const FVector Via(End.X, End.Y, From.Z);
		if (!IsOpen(WorldToCell(Via)) || !IsOpen(WorldToCell((From + Via) * 0.5f)) || WallPushOut(Via, 50.f).Size2D() > 8.f || PropPushOut(Via, BodyRadius).Size2D() > 4.f)
		{
			continue;
		}
		const float Cost = FVector::Dist2D(From, Via) + FVector::Dist2D(Via, To);
		if (Cost < BestCost)
		{
			BestCost = Cost;
			OutVia = Via;
			bFound = true;
		}
	}
	if (bFound)
	{
		return true;
	}
	// обойти у концов нельзя: вызывающий идёт вдоль предмета (ATWUnit: FollowProp), а в тупике — перелезает
	bOutClimb = false;
	OutVia = From;
	return true;
}

FVector ATWDigGrid::WallPushOut(const FVector& WorldPos, float Clearance) const
{
	// стены пещеры «пухнут» в проход до ~40 см (неровная скала, скруглённые углы) — держим бойца на расстоянии
	const FIntPoint C = WorldToCell(WorldPos);
	if (!IsInside(C))
	{
		return FVector::ZeroVector;
	}
	const FVector Min = CellToWorld(C) - FVector(CellSize * 0.5f, CellSize * 0.5f, 0.f);
	const float Lx = WorldPos.X - Min.X, Ly = WorldPos.Y - Min.Y;
	auto Solid = [&](int32 DX, int32 DY) { const FIntPoint N(C.X + DX, C.Y + DY); return !IsInside(N) || IsSolid(N); };
	FVector Push = FVector::ZeroVector;
	const bool L = Solid(-1, 0), Rr = Solid(1, 0), D = Solid(0, -1), U = Solid(0, 1);
	if (L && Lx < Clearance) Push.X += Clearance - Lx;
	if (Rr && CellSize - Lx < Clearance) Push.X -= Clearance - (CellSize - Lx);
	if (D && Ly < Clearance) Push.Y += Clearance - Ly;
	if (U && CellSize - Ly < Clearance) Push.Y -= Clearance - (CellSize - Ly);
	// одиночный каменный угол по диагонали (выступ породы срезан) — зазор поменьше
	const float Diag = Clearance * 0.75f;
	const struct { int32 DX, DY; float CX, CY; bool bA, bB; } Corners[4] =
	{
		{ -1, -1, 0.f, 0.f, L, D }, { 1, -1, CellSize, 0.f, Rr, D }, { -1, 1, 0.f, CellSize, L, U }, { 1, 1, CellSize, CellSize, Rr, U }
	};
	for (const auto& K : Corners)
	{
		if (!K.bA && !K.bB && Solid(K.DX, K.DY))
		{
			const FVector2D V(Lx - K.CX, Ly - K.CY);
			const float Dist = V.Size();
			if (Dist < Diag && Dist > 0.1f)
			{
				Push.X += V.X / Dist * (Diag - Dist);
				Push.Y += V.Y / Dist * (Diag - Dist);
			}
		}
	}
	return Push;
}

void ATWDigGrid::SetPropLid(int32 Index, uint8 State, const FVector& WorldPos, float Yaw)
{
	if (!Props.IsValidIndex(Index))
	{
		return;
	}
	FTWProp& P = Props[Index];
	P.Lid = State;
	if (State == 2)
	{
		P.LidPos = FVector(WorldPos.X, WorldPos.Y, 0.f) - GetActorLocation() * FVector(1, 1, 0);
		P.LidYaw = Yaw;
	}
	DirtyChunks.Add(ChunkIndexOf(WorldToCell(GetActorLocation() * FVector(1, 1, 0) + P.Pos)));
}

bool ATWDigGrid::UseProp(int32 Index)
{
	if (!Props.IsValidIndex(Index) || Props[Index].Charges <= 0)
	{
		return false;
	}
	--Props[Index].Charges;
	DirtyChunks.Add(ChunkIndexOf(WorldToCell(GetActorLocation() * FVector(1, 1, 0) + Props[Index].Pos)));
	return true;
}

namespace
{
	// Череп: свод из колец (почти шар, вытянут назад), глазницы, нос, скулы, верхняя челюсть с зубами, нижняя челюсть отдельно.
	// Up — «макушка» черепа (можно наклонить: лежит на боку), Fwd — куда смотрит лицо.
	void TWAddSkull(FTWMeshBuilder& B, const FVector& Base, FVector Fwd, FVector Up, float S, const FLinearColor& Bone)
	{
		Up.Normalize();
		Fwd = (Fwd - Up * FVector::DotProduct(Fwd, Up)).GetSafeNormal();
		const FVector Side = FVector::CrossProduct(Up, Fwd);
		const FVector C = Base + Up * (7.5f * S) - Fwd * (1.2f * S);
		const FLinearColor Dark(0.05f, 0.04f, 0.03f), Dirt = Bone * 0.72f;
		const FRotator R = FRotationMatrix::MakeFromXZ(Fwd, Up).Rotator();
		// свод: кольца по высоте (сфера r=8)
		const float Hs[] = { -5.5f, -3.5f, -1.f, 1.5f, 4.f, 6.f, 7.4f, 8.1f };
		for (int32 k = 0; k + 1 < UE_ARRAY_COUNT(Hs); ++k)
		{
			const float R0 = FMath::Sqrt(FMath::Max(0.6f, 64.f - Hs[k] * Hs[k]));
			const float R1 = FMath::Sqrt(FMath::Max(0.f, 64.f - Hs[k + 1] * Hs[k + 1]));
			B.AddPrism(C + Up * (Hs[k] * S), C + Up * (Hs[k + 1] * S), R0 * S, R1 * S, 10, k < 2 ? Dirt : Bone, 0.3f);
		}
		const FVector Face = C + Fwd * (6.6f * S);
		for (const float Sy : { -1.f, 1.f })
		{
			B.AddBox(Face + Side * (Sy * 2.9f * S) + Up * (0.6f * S), FVector(1.6f, 1.7f, 1.6f) * S, Dark, 1.f, R);       // глазницы
			B.AddBox(C + Fwd * (4.6f * S) + Side * (Sy * 5.2f * S) - Up * (2.2f * S), FVector(2.2f, 1.1f, 1.3f) * S, Bone, 0.8f, R);   // скулы
		}
		B.AddBox(Face + Fwd * (0.6f * S) - Up * (2.0f * S), FVector(0.9f, 0.9f, 1.4f) * S, Dark, 0.4f, R);                 // нос
		// верхняя челюсть с зубами
		const FVector Jaw = C + Fwd * (5.2f * S) - Up * (4.6f * S);
		B.AddBox(Jaw, FVector(2.6f, 3.3f, 1.4f) * S, Bone * 0.95f, 0.9f, R);
		for (int32 t = 0; t < 6; ++t)
		{
			const float Y = (-2.5f + t * 1.0f) * S;
			B.AddBox(Jaw + Fwd * (2.2f * S) + Side * Y - Up * (1.6f * S), FVector(0.45f, 0.42f, 0.8f) * S, FLinearColor(0.86f, 0.82f, 0.7f), 0.7f, R);
		}
		// нижняя челюсть: отвалилась и лежит чуть впереди
		const FVector Md = Base + Fwd * (9.f * S) + Side * (1.5f * S) + Up * (0.8f * S);
		B.AddBox(Md, FVector(1.f, 3.6f, 0.8f) * S, Dirt, 1.f, R);
		for (const float Sy : { -1.f, 1.f })
		{
			B.AddBox(Md - Fwd * (3.f * S) + Side * (Sy * 3.4f * S), FVector(3.f, 0.7f, 0.8f) * S, Dirt, 1.f, R);
		}
	}

	// Пещерный гриб: изогнутая ножка с юбочкой, тёмные пластинки снизу, куполообразная шляпка (светится — в Glow) с пятнами.
	void TWAddMushroom(FTWMeshBuilder& Stem, FTWMeshBuilder& Cap, const FVector& Base, const FVector& Lean, float H, float Rad,
		const FLinearColor& CapC, float SpotSeed)
	{
		const FVector U(0, 0, 1);
		const FLinearColor StemC(0.74f, 0.73f, 0.64f), Gill(0.16f, 0.2f, 0.17f);
		const FVector P1 = Base + U * (H * 0.4f) + Lean * (H * 0.05f);
		const FVector P2 = Base + U * (H * 0.75f) + Lean * (H * 0.15f);
		const FVector T = Base + U * H + Lean * (H * 0.25f);
		Stem.AddPrism(Base - U * 1.f, P1, Rad * 0.26f, Rad * 0.17f, 7, StemC * 0.85f);
		Stem.AddPrism(P1, P2, Rad * 0.17f, Rad * 0.15f, 7, StemC);
		Stem.AddPrism(P2, T, Rad * 0.15f, Rad * 0.14f, 7, StemC);
		Stem.AddPrism(P2, P2 - U * (Rad * 0.28f), Rad * 0.16f, Rad * 0.34f, 9, StemC * 0.9f);     // юбочка
		Stem.AddPrism(T + U * (Rad * 0.02f), T - U * (Rad * 0.22f), Rad * 0.96f, Rad * 0.18f, 14, Gill);   // пластинки
		Cap.AddPrism(T, T + U * (Rad * 0.22f), Rad, Rad * 0.86f, 14, CapC * 0.85f);
		Cap.AddPrism(T + U * (Rad * 0.22f), T + U * (Rad * 0.44f), Rad * 0.86f, Rad * 0.56f, 14, CapC);
		Cap.AddPrism(T + U * (Rad * 0.44f), T + U * (Rad * 0.56f), Rad * 0.56f, 0.f, 14, CapC * 1.1f);
		for (int32 k = 0; k < 4; ++k)
		{
			const float A = (SpotSeed * 7.f + k * 1.7f) * 6.2832f;
			const float Rr = Rad * (0.35f + 0.25f * FMath::Frac(SpotSeed * 13.f + k * 0.37f));
			const FVector Sp = T + FVector(FMath::Cos(A) * Rr, FMath::Sin(A) * Rr, Rad * (0.44f - 0.25f * (Rr / Rad - 0.35f)));
			Cap.AddBox(Sp, FVector(Rad * 0.09f), CapC * 1.7f, 0.5f);
		}
	}
}

void ATWDigGrid::AddProp(const FTWProp& P, FTWMeshBuilder& Wood, FTWMeshBuilder& Rock, FTWMeshBuilder& Glow, FTWMeshBuilder& Misc) const
{
	const int32 S0 = FMath::FloorToInt(P.Pos.X * 0.37f + P.Pos.Y * 0.71f);
	auto Rnd = [&](int32 Salt) { return Rand01(S0, int32(P.Type), Salt); };
	const FRotator Rot(0.f, P.Yaw, 0.f);
	const FVector Fwd = Rot.Vector();
	const FVector Side = FRotator(0.f, P.Yaw + 90.f, 0.f).Vector();
	const FLinearColor WoodC(0.7f, 0.58f, 0.42f), Iron(0.15f, 0.14f, 0.14f), Burlap(0.30f, 0.24f, 0.15f), Bone(0.8f, 0.76f, 0.64f);

	switch (P.Type)
	{
	case PropCrates:
	{
		// штабель армейских ящиков: доски с щелями, рейки по рёбрам, диагональная укосина, железные уголки, трафарет
		auto Crate = [&](const FVector& Base, float A, float YawDeg, int32 Salt)
		{
			const FRotator R(0.f, YawDeg, 0.f);
			auto L = [&](float X, float Y, float Z) { return Base + R.RotateVector(FVector(X, Y, Z)); };
			const FLinearColor Board = Vary(WoodC * 0.85f, 0.18f, S0, Salt, 3), Batten = Board * 0.7f;
			Wood.AddBox(L(0, 0, A), FVector(A, A * 0.8f, A), Board, 1.f, R);
			for (const float Z : { A * 0.5f, A * 1.5f })
			{
				Wood.AddBox(L(0, 0, Z), FVector(A + 0.3f, A * 0.8f + 0.3f, 0.7f), Board * 0.45f, 1.f, R);   // щели между досками
			}
			for (const float Sx : { -1.f, 1.f })
			{
				for (const float Sy : { -1.f, 1.f })
				{
					Wood.AddBox(L(Sx * (A - 1.5f), Sy * (A * 0.8f - 1.5f), A), FVector(2.f, 2.f, A + 0.2f), Batten, 1.f, R);   // стойки
					Misc.AddBox(L(Sx * (A - 1.f), Sy * (A * 0.8f - 1.f), 2.f * A - 2.f), FVector(2.4f, 2.4f, 2.4f), Iron, 1.f, R);   // уголки
					Misc.AddBox(L(Sx * (A - 1.f), Sy * (A * 0.8f - 1.f), 2.f), FVector(2.4f, 2.4f, 2.4f), Iron, 1.f, R);
				}
				// рейки по верху и низу
				Wood.AddBox(L(Sx * (A - 1.5f), 0, 2.f * A - 1.5f), FVector(2.f, A * 0.8f, 2.f), Batten, 1.f, R);
				Wood.AddBox(L(Sx * (A - 1.5f), 0, 1.5f), FVector(2.f, A * 0.8f, 2.f), Batten, 1.f, R);
			}
			// диагональная укосина на длинной стороне и трафарет
			for (const float Sy : { -1.f, 1.f })
			{
				Wood.AddBox(L(0, Sy * (A * 0.8f + 0.6f), A), FVector(A * 1.3f, 0.8f, 2.f), Batten, 1.f, FRotator(42.f, YawDeg, 0.f));
				Misc.AddBox(L(-A * 0.35f, Sy * (A * 0.8f + 1.2f), A * 1.35f), FVector(A * 0.4f, 0.3f, A * 0.18f), FLinearColor(0.75f, 0.68f, 0.42f), 1.f, R);
			}
		};
		const int32 N = 1 + FMath::FloorToInt(Rnd(1) * 3.f);
		const float A = 24.f + 5.f * Rnd(2);
		Crate(P.Pos, A, P.Yaw, 1);
		if (N >= 2) Crate(P.Pos + Fwd * (A * 2.2f), A * 0.85f, P.Yaw + 12.f, 2);
		if (N >= 3) Crate(P.Pos + FVector(0, 0, A * 2.f), A * 0.8f, P.Yaw - 9.f, 3);
		break;
	}
	case PropCart:
	{
		// рудничная вагонетка на рельсах: стальной кузов-корыто с бортиком, рёбрами и заклёпками,
		// рама, колёса с ребордами на осях, сцепки; часто — с рудой и светящимися кристаллами
		const FLinearColor Body(0.34f, 0.23f, 0.15f), Rust(0.42f, 0.24f, 0.12f), Dark(0.11f, 0.1f, 0.1f);
		const FVector C = P.Pos + FVector(0, 0, 50);
		Misc.AddBox(C, FVector(50, 30, 21), Body, 1.22f);                                            // кузов
		Misc.AddBox(C + FVector(0, 0, 22), FVector(62, 37, 2.2f), Rust);                              // бортик
		Misc.AddBox(C + FVector(0, 0, 21), FVector(57, 33, 0.5f), Dark);                              // темнота внутри
		for (const float DY : { -1.f, 1.f })
		{
			for (int32 k = 0; k < 4; ++k)
			{
				const float X = -42.f + k * 28.f;
				Misc.AddBox(C + FVector(X, DY * 33.5f, 0), FVector(2.f, 1.2f, 21.f), Rust, 1.f, FRotator(0.f, 0.f, DY * -10.f));   // рёбра
				Misc.AddBox(C + FVector(X, DY * 37.f, 17.f), FVector(1.f, 0.8f, 1.f), Dark);                                     // заклёпки
			}
		}
		for (const float DY : { -20.f, 20.f })
		{
			Misc.AddBox(P.Pos + FVector(0, DY, 27.f), FVector(62.f, 3.f, 3.f), Dark);                   // продольные балки рамы
		}
		for (const float DX : { -36.f, 36.f })
		{
			Misc.AddPrism(P.Pos + FVector(DX, -38.f, 14.f), P.Pos + FVector(DX, 38.f, 14.f), 2.f, 2.f, 6, Dark);   // ось
			for (const float DY : { -34.f, 34.f })
			{
				const FVector W = P.Pos + FVector(DX, DY, 14.f);
				const float S = DY > 0.f ? 1.f : -1.f;
				Misc.AddPrism(W - FVector(0, 3.f * S, 0), W + FVector(0, 3.f * S, 0), 13.f, 13.f, 14, Iron);          // колесо
				Misc.AddPrism(W - FVector(0, 4.5f * S, 0), W - FVector(0, 3.f * S, 0), 15.5f, 15.5f, 14, Iron * 0.8f); // реборда
				Misc.AddPrism(W + FVector(0, 3.f * S, 0), W + FVector(0, 4.5f * S, 0), 4.f, 3.f, 8, Rust);             // ступица
				for (int32 k = 0; k < 4; ++k)
				{
					const float Ang = k * PI * 0.25f;
					Misc.AddBox(W + FVector(0, 3.3f * S, 0), FVector(11.f, 0.6f, 1.2f), Rust, 1.f, FRotator(FMath::RadiansToDegrees(Ang), 0.f, 0.f));   // спицы
				}
			}
		}
		for (const float SX : { -1.f, 1.f })
		{
			Misc.AddPrism(P.Pos + FVector(SX * 62.f, 0, 28.f), P.Pos + FVector(SX * 74.f, 0, 28.f), 2.5f, 2.5f, 6, Dark);   // сцепка
			Misc.AddRing(P.Pos + FVector(SX * 78.f, 0, 28.f), 2.f, 3.5f, 10, Dark);
		}
		// груз: кузов засыпан с горкой — уголь, руда с кристаллами или металлолом; поверх — куски
		{
			const float Kind = Rnd(4);
			const int32 Load = Kind < 0.45f ? 0 : (Kind < 0.75f ? 1 : 2);   // 0 уголь, 1 руда, 2 металлолом
			const FLinearColor Coal(0.035f, 0.033f, 0.032f), Ore(0.36f, 0.32f, 0.28f), Scrap(0.2f, 0.12f, 0.07f);
			const FLinearColor Fill = Load == 0 ? Coal : (Load == 1 ? Ore : Scrap * 0.55f);
			FTWMeshBuilder& FB = Load == 1 ? Rock : Misc;
			// горка: сетка 7x5 над кузовом, края у бортика, середина выше на 10-14 см
			constexpr int32 NX = 7, NY = 5;
			FVector G[NX][NY];
			for (int32 ix = 0; ix < NX; ++ix)
			{
				for (int32 iy = 0; iy < NY; ++iy)
				{
					const float U = ix / float(NX - 1) * 2.f - 1.f, V = iy / float(NY - 1) * 2.f - 1.f;
					const float Edge = FMath::Max(FMath::Abs(U), FMath::Abs(V));
					const float Mound = (1.f - U * U) * (1.f - V * V) * (11.f + 4.f * Rnd(500));
					const float Lump = Edge < 0.99f ? (Rnd(510 + ix * 7 + iy) - 0.5f) * 5.f : 0.f;
					G[ix][iy] = C + FVector(U * 56.f, V * 32.f, 21.3f + Mound + Lump);
				}
			}
			for (int32 ix = 0; ix + 1 < NX; ++ix)
			{
				for (int32 iy = 0; iy + 1 < NY; ++iy)
				{
					FB.AddQuad(G[ix][iy], G[ix + 1][iy], G[ix + 1][iy + 1], G[ix][iy + 1], Vary(Fill, 0.25f, S0 + ix, iy, 520), FVector::UpVector);
				}
			}
			for (int32 k = 0; k < 18; ++k)
			{
				const float U = (Rnd(530 + k) - 0.5f) * 1.7f, V = (Rnd(540 + k) - 0.5f) * 1.6f;
				const float Mound = (1.f - U * U) * (1.f - V * V) * 12.f;
				const FVector B = C + FVector(U * 54.f, V * 30.f, 22.f + Mound);
				const FRotator R(Rnd(550 + k) * 50.f - 25.f, Rnd(560 + k) * 360.f, Rnd(570 + k) * 50.f - 25.f);
				const float Sz = 3.5f + 4.5f * Rnd(580 + k);
				if (Load == 0)
				{
					Misc.AddBox(B, FVector(Sz, Sz * 0.8f, Sz * 0.7f), Vary(Coal, 0.4f, S0, k, 590), 0.7f, R);          // куски угля
				}
				else if (Load == 1)
				{
					Rock.AddBox(B, FVector(Sz * 1.2f, Sz, Sz * 0.8f), Vary(Ore, 0.2f, S0, k, 600), 0.7f, R);          // куски руды
				}
				else if (k % 3 == 0)
				{
					Misc.AddPrism(B - R.Vector() * 14.f, B + R.Vector() * 14.f, 1.6f, 1.6f, 6, Scrap, Rnd(610 + k));   // ржавая труба/пруток
				}
				else if (k % 3 == 1)
				{
					Misc.AddBox(B, FVector(Sz * 2.f, Sz * 1.4f, 0.5f), Vary(Scrap, 0.3f, S0, k, 620), 1.f, R);          // гнутый лист
				}
				else
				{
					Misc.AddRing(B + FVector(0, 0, 1.f), Sz * 0.5f, Sz * 1.1f, 8, FLinearColor(0.16f, 0.15f, 0.14f));   // шестерня/шайба
				}
			}
			if (Load == 1)
			{
				for (int32 k = 0; k < 3; ++k)
				{
					const FVector Gp = C + FVector(-20.f + k * 18.f, (Rnd(60 + k) - 0.5f) * 30.f, 30.f + 6.f * Rnd(65 + k));
					Glow.AddPrism(Gp, Gp + FVector(2, 2, 8.f + 5.f * Rnd(70 + k)), 2.6f, 0.f, 5, k == 1 ? FLinearColor(0.3f, 1.f, 0.4f) : FLinearColor(1.f, 0.6f, 0.15f));
				}
			}
		}
		break;
	}
	case PropBarrel:
	case PropExplosiveBarrel:
	{
		// бочка: пузатые клёпки (3 пояса), обручи, крышка с пробкой; взрывная — красная с жёлтой полосой и знаком
		const bool bBoom = P.Type == PropExplosiveBarrel;
		const FLinearColor C = bBoom ? FLinearColor(0.5f, 0.07f, 0.04f) : Vary(FLinearColor(0.5f, 0.38f, 0.26f), 0.15f, S0, 5, 6);
		const int32 N = 1 + (Rnd(7) < 0.4f ? 1 : 0);
		for (int32 k = 0; k < N; ++k)
		{
			const FVector B = P.Pos + Fwd * (k * 60.f);
			FTWMeshBuilder& BB = bBoom ? Misc : Wood;
			BB.AddPrism(B, B + FVector(0, 0, 28), 24.f, 28.f, 14, C);
			BB.AddPrism(B + FVector(0, 0, 28), B + FVector(0, 0, 60), 28.f, 28.f, 14, C * 1.05f);
			BB.AddPrism(B + FVector(0, 0, 60), B + FVector(0, 0, 88), 28.f, 24.f, 14, C);
			for (const float Z : { 5.f, 26.f, 60.f, 81.f })
			{
				const float Rr = (Z < 10.f || Z > 80.f) ? 25.5f : 29.f;
				Misc.AddPrism(B + FVector(0, 0, Z), B + FVector(0, 0, Z + 3.f), Rr, Rr, 14, Iron);
			}
			BB.AddPrism(B + FVector(0, 0, 87.f), B + FVector(0, 0, 88.5f), 22.f, 22.f, 14, C * 0.7f);                   // крышка (у деревянной — дерево, не блестит)
			Misc.AddPrism(B + FVector(9.f, 6.f, 88.f), B + FVector(9.f, 6.f, 91.f), 3.f, 2.6f, 8, bBoom ? FLinearColor(0.8f, 0.7f, 0.2f) : Iron);   // пробка
			if (bBoom)
			{
				Misc.AddPrism(B + FVector(0, 0, 40), B + FVector(0, 0, 50), 28.4f, 28.4f, 14, FLinearColor(0.85f, 0.7f, 0.1f));
				// знак «огнеопасно»: чёрный ромб с жёлтым центром на боку
				const FVector Sg = B + Fwd * 28.6f + FVector(0, 0, 66.f);
				Misc.AddBox(Sg, FVector(0.6f, 7.f, 7.f), FLinearColor(0.05f, 0.05f, 0.05f), 1.f, FRotator(0.f, P.Yaw, 45.f));
				Misc.AddBox(Sg + Fwd * 0.4f, FVector(0.6f, 4.f, 4.f), FLinearColor(0.9f, 0.75f, 0.1f), 1.f, FRotator(0.f, P.Yaw, 45.f));
			}
		}
		break;
	}
	case PropSandbags:
	{
		// мешковина — на шершавом материале породы (у реквизита блестящий, мешки выглядели как камень/пластик)
		// бруствер по пояс (~76 см): 4 ряда мешков вперевязку, каждый ряд чуть сдвинут назад;
		// мешок — «подушка»: плоское основание + пухлый верх + завязанные уголки
		for (int32 Layer = 0; Layer < 4; ++Layer)
		{
			const int32 N = (Layer % 2 == 0) ? 4 : 3;
			const float Z = 9.5f + Layer * 19.f;
			for (int32 i = 0; i < N; ++i)
			{
				const int32 Id = Layer * 8 + i;
				const float T = (i - (N - 1) * 0.5f) * 52.f + (Rnd(60 + Id) - 0.5f) * 5.f;
				const FVector C = P.Pos + Side * T - Fwd * (Layer * 3.f) + FVector(0, 0, Z);
				const FRotator R(0.f, P.Yaw + (Rnd(90 + Id) - 0.5f) * 8.f, (Rnd(120 + Id) - 0.5f) * 5.f);
				const FLinearColor Col = Vary(FLinearColor(1.15f, 0.92f, 0.6f), 0.18f, S0, Id, 50 + Layer);
				Rock.AddBox(C - FVector(0, 0, 3.f), FVector(16.f, 26.f, 6.5f), Col * 0.92f, 1.f, R);
				Rock.AddBox(C + FVector(0, 0, 2.f), FVector(14.f, 23.5f, 7.5f), Col, 0.78f, R);
				// завязка на торце
				const FVector E = R.RotateVector(FVector(0.f, 1.f, 0.f));
				Rock.AddPrism(C + E * 25.f, C + E * 31.f, 5.f, 2.f, 5, Col * 0.8f);
			}
		}
		break;
	}
	case PropOrePile:
	{
		// куча руды у стены: крупные глыбы внизу, щебень сверху, друзы кристаллов, воткнутая кайла и ведро
		const FLinearColor Stone(0.42f, 0.4f, 0.38f);
		for (int32 k = 0; k < 9; ++k)
		{
			const float Rr = k < 4 ? 22.f + 8.f * Rnd(100 + k) : 9.f + 7.f * Rnd(100 + k);
			const float Sp = k < 4 ? 40.f : 70.f;
			const FVector B = P.Pos + FVector((Rnd(70 + k) - 0.5f) * Sp, (Rnd(80 + k) - 0.5f) * Sp, k < 4 ? 0.f : 6.f + 10.f * Rnd(85 + k));
			Rock.AddPrism(B, B + FVector(0, 0, Rr * (0.8f + 0.6f * Rnd(90 + k))), Rr, Rr * 0.25f, 6, Vary(Stone, 0.15f, S0, k, 9), Rnd(110 + k));
		}
		for (int32 c = 0; c < 3; ++c)
		{
			// друза: 3-4 кристалла веером из одной точки
			const FVector B = P.Pos + FVector((Rnd(120 + c) - 0.5f) * 50.f, (Rnd(130 + c) - 0.5f) * 50.f, 16.f + 6.f * Rnd(140 + c));
			const FLinearColor G = c == 1 ? FLinearColor(0.3f, 1.f, 0.4f) : FLinearColor(1.f, 0.55f, 0.1f);
			for (int32 k = 0; k < 4; ++k)
			{
				const FVector Dir = (FVector((Rnd(150 + c * 7 + k) - 0.5f) * 1.2f, (Rnd(160 + c * 7 + k) - 0.5f) * 1.2f, 1.f)).GetSafeNormal();
				Glow.AddPrism(B, B + Dir * (8.f + 9.f * Rnd(170 + c * 7 + k)), 2.6f, 0.f, 5, G * (0.7f + 0.3f * Rnd(180 + k)));
			}
		}
		// кайла, воткнутая в кучу
		const FVector Pk = P.Pos + FVector(10.f, -6.f, 30.f);
		Wood.AddPrism(Pk, Pk + FVector(-24.f, 10.f, 52.f), 1.8f, 1.6f, 6, WoodC * 0.7f);
		Misc.AddPrism(Pk + FVector(-8.f, -10.f, 6.f), Pk + FVector(8.f, 10.f, -4.f), 1.6f, 0.3f, 4, Iron);
		// ведро рядом
		const FVector Bk = P.Pos + Side * 52.f + Fwd * 18.f;
		Misc.AddPrism(Bk, Bk + FVector(0, 0, 22.f), 11.f, 13.f, 12, FLinearColor(0.32f, 0.3f, 0.27f));
		Misc.AddPrism(Bk + FVector(0, 0, 21.f), Bk + FVector(0, 0, 21.5f), 11.5f, 11.5f, 12, FLinearColor(0.08f, 0.07f, 0.06f));
		Misc.AddPrism(Bk + FVector(-12.f, 0, 22.f), Bk + FVector(0, 0, 32.f), 0.5f, 0.5f, 4, Iron);
		Misc.AddPrism(Bk + FVector(0, 0, 32.f), Bk + FVector(12.f, 0, 22.f), 0.5f, 0.5f, 4, Iron);
		break;
	}
	case PropBones:
	{
		// останки: череп (свод, глазницы, челюсть), грудная клетка из рёбер, кости с суставами, помятая каска, ржавая винтовка
		const FVector Sk = P.Pos + Fwd * 4.f;
		// череп лежит, чуть завален набок
		TWAddSkull(Misc, Sk, Fwd + Side * 0.3f, FVector(0, 0, 1) + Side * (0.35f * (Rnd(131) - 0.5f)), 1.f, Bone);
		// рёбра: дуги вокруг позвоночника
		const FVector Ch = P.Pos - Fwd * 30.f + Side * 6.f;
		Misc.AddPrism(Ch - Fwd * 22.f + FVector(0, 0, 2), Ch + Fwd * 16.f + FVector(0, 0, 2), 1.6f, 1.4f, 6, Bone * 0.95f);   // позвоночник
		for (int32 k = 0; k < 5; ++k)
		{
			const FVector Base = Ch + Fwd * (-14.f + k * 6.f) + FVector(0, 0, 2.f);
			for (const float Sy : { -1.f, 1.f })
			{
				const FVector Mid = Base + Side * (Sy * 9.f) + FVector(0, 0, 6.f - k * 0.5f);
				const FVector End = Base + Side * (Sy * 13.f) + Fwd * 3.f + FVector(0, 0, 1.f);
				Misc.AddPrism(Base, Mid, 0.9f, 0.8f, 4, Bone);
				Misc.AddPrism(Mid, End, 0.8f, 0.5f, 4, Bone);
			}
		}
		for (int32 k = 0; k < 3; ++k)
		{
			const FVector D = FRotator(0.f, P.Yaw + 70.f * k + 30.f * Rnd(140 + k), 0.f).Vector();
			const FVector B = P.Pos + D * (24.f + 14.f * Rnd(150 + k)) + FVector(0, 0, 2.5f);
			Misc.AddPrism(B, B + D * 36.f, 2.f, 1.7f, 6, Bone * (0.85f + 0.15f * Rnd(160 + k)));
			Misc.AddPrism(B - D * 1.5f, B + D * 1.5f, 3.f, 3.f, 6, Bone);          // суставы
			Misc.AddPrism(B + D * 34.5f, B + D * 37.5f, 2.8f, 2.8f, 6, Bone);
		}
		// каска набок и ржавая винтовка
		const FVector Hm = P.Pos + Side * 34.f;
		Misc.AddPrism(Hm, Hm + FVector(0, 0, 10), 14.f, 9.f, 12, FLinearColor(0.26f, 0.27f, 0.26f));
		Misc.AddPrism(Hm, Hm + FVector(0, 0, 1.2f), 17.f, 17.f, 12, FLinearColor(0.22f, 0.23f, 0.22f));
		const FVector Rf = P.Pos - Side * 30.f;
		Wood.AddBox(Rf - Fwd * 18.f + FVector(0, 0, 3), FVector(14.f, 2.f, 3.f), FLinearColor(0.32f, 0.22f, 0.13f), 0.8f, Rot);
		Misc.AddPrism(Rf - Fwd * 4.f + FVector(0, 0, 3), Rf + Fwd * 50.f + FVector(0, 0, 3), 1.f, 0.8f, 6, FLinearColor(0.38f, 0.22f, 0.12f));
		if (Rnd(300) < 0.5f)
		{
			// грибы проросли сквозь рёбра
			for (int32 k = 0; k < 3; ++k)
			{
				const FVector Mb = Ch + Fwd * (-10.f + k * 9.f) + Side * (6.f * (Rnd(310 + k) - 0.5f));
				TWAddMushroom(Misc, Glow, Mb, FRotator(0.f, 360.f * Rnd(320 + k), 0.f).Vector(), 9.f + 9.f * Rnd(330 + k), 3.5f + 2.5f * Rnd(340 + k),
					FLinearColor(0.25f, 1.f, 0.6f) * (0.12f + 0.08f * Rnd(350 + k)), Rnd(360 + k));
			}
		}
		break;
	}
	case PropMushrooms:
	{
		// кластер пещерных грибов на мшистой кочке; почти в половине — растут из черепа и костей
		const FLinearColor Moss(0.16f, 0.19f, 0.1f);
		// мох и гнилая труха: несколько неровных кочек, а не «тарелка»
		for (int32 m = 0; m < 6; ++m)
		{
			const FVector Mp = P.Pos + FRotator(0.f, 60.f * m + 40.f * Rnd(150 + m), 0.f).Vector() * (8.f + 22.f * Rnd(156 + m));
			const float Mr = 7.f + 9.f * Rnd(162 + m);
			Rock.AddPrism(Mp - FVector(0, 0, 2.f), Mp + FVector(0, 0, 2.5f + 3.f * Rnd(168 + m)), Mr, Mr * 0.45f, 6, Moss * (0.8f + 0.4f * Rnd(174 + m)), Rnd(180 + m));
		}
		const bool bOnBones = Rnd(165) < 0.45f;
		FVector Center = P.Pos + FVector(0, 0, 5.f);
		if (bOnBones)
		{
			const FVector F2 = FRotator(0.f, 360.f * Rnd(166), 0.f).Vector();
			TWAddSkull(Misc, Center, F2, FVector(0, 0, 1) + FVector::CrossProduct(FVector::UpVector, F2) * 0.5f, 1.15f, Bone);
			for (int32 k = 0; k < 3; ++k)
			{
				const FVector D = FRotator(0.f, 360.f * Rnd(167 + k), 0.f).Vector();
				const FVector B0 = Center + D * (16.f + 10.f * Rnd(170 + k));
				Misc.AddPrism(B0, B0 + FRotator(0.f, 90.f * Rnd(173 + k), 0.f).RotateVector(D) * 30.f, 1.8f, 1.5f, 6, Bone * 0.85f);
				Misc.AddPrism(B0 - D * 1.5f, B0 + D * 1.5f, 2.7f, 2.7f, 6, Bone * 0.8f);
			}
			// гриб растёт прямо из макушки черепа
			TWAddMushroom(Misc, Glow, Center + FVector(0, 0, 15.f), F2 * -0.4f, 20.f + 8.f * Rnd(176), 7.f + 2.f * Rnd(177),
				FLinearColor(0.25f, 1.f, 0.55f) * 0.2f, Rnd(178));
		}
		const int32 N = 5 + FMath::FloorToInt(Rnd(180) * 5.f);
		for (int32 k = 0; k < N; ++k)
		{
			const float A = 6.2832f * (k / float(N) + 0.15f * Rnd(181 + k));
			const float Rr = 10.f + 24.f * Rnd(190 + k);
			const FVector Dir(FMath::Cos(A), FMath::Sin(A), 0.f);
			const FVector B0 = P.Pos + Dir * Rr + FVector(0, 0, 4.f);
			const float Kind = Rnd(200 + k);
			if (Kind < 0.3f)
			{
				// бурые «пуговки» без свечения
				TWAddMushroom(Misc, Misc, B0, Dir, 4.f + 5.f * Rnd(210 + k), 3.f + 2.f * Rnd(220 + k), FLinearColor(0.42f, 0.31f, 0.2f), Rnd(230 + k));
			}
			else
			{
				// светящиеся: бирюзовые, голубые, изредка жёлто-зелёные; высокие ближе к стене
				const FLinearColor Pal[] = { FLinearColor(0.25f, 1.f, 0.6f), FLinearColor(0.2f, 0.75f, 1.f), FLinearColor(0.7f, 1.f, 0.25f) };
				const int32 Pi = Kind < 0.75f ? 0 : (Kind < 0.93f ? 1 : 2);
				const float Hgt = (bOnBones ? 8.f : 12.f) + 26.f * Rnd(240 + k) * (1.f - Rr / 45.f);
				TWAddMushroom(Misc, Glow, B0, Dir, Hgt, 4.f + 5.f * Rnd(250 + k), Pal[Pi] * (0.11f + 0.09f * Rnd(260 + k)), Rnd(270 + k));
			}
		}
		break;
	}
	case PropLantern:
	{
		// шахтный фонарь: столб с подкосом на каменной подушке, кронштейн, цепь, лампа с каркасом и стеклом
		const FLinearColor Post = WoodC * 0.7f;
		for (int32 k = 0; k < 3; ++k)
		{
			const FVector D = FRotator(0.f, k * 120.f + 15.f, 0.f).Vector() * 9.f;
			Rock.AddPrism(P.Pos + D, P.Pos + D + FVector(0, 0, 9.f), 9.f, 5.f, 5, FLinearColor(0.32f, 0.3f, 0.28f), k * 0.4f);
		}
		Wood.AddPrism(P.Pos, P.Pos + FVector(0, 0, 192), 5.5f, 4.5f, 6, Post);
		Wood.AddPrism(P.Pos + FVector(0, 0, 150), P.Pos + FVector(0, -24, 184), 2.2f, 2.2f, 5, Post);        // подкос
		Wood.AddBox(P.Pos + FVector(0, -16, 186), FVector(3.5f, 20, 3.5f), Post);
		Misc.AddPrism(P.Pos + FVector(0, -32, 183), P.Pos + FVector(0, -32, 176), 0.5f, 0.5f, 4, Iron);       // цепь
		const FVector L = P.Pos + FVector(0, -32, 152);
		Misc.AddPrism(L, L + FVector(0, 0, 3), 6.5f, 6.5f, 8, Iron);                                         // донце
		Glow.AddPrism(L + FVector(0, 0, 3), L + FVector(0, 0, 19), 4.6f, 4.0f, 8, FLinearColor(1.f, 0.62f, 0.2f));
		for (int32 k = 0; k < 4; ++k)
		{
			const FVector D = FRotator(0.f, k * 90.f + 45.f, 0.f).Vector() * 5.6f;
			Misc.AddPrism(L + D, L + D * 0.85f + FVector(0, 0, 20), 0.5f, 0.5f, 4, Iron);                    // каркас
		}
		Misc.AddPrism(L + FVector(0, 0, 19), L + FVector(0, 0, 25), 6.5f, 1.5f, 8, Iron);                    // колпак
		Misc.AddRing(L + FVector(0, 0, 25.5f), 1.f, 2.f, 8, Iron);
		break;
	}
	case PropScorch:
	{
		// воронка: насыпной вал выброшенной земли — внутренний скат к обугленному дну, гребень, пологий
		// внешний скат; веер комьев, камней, обгорелых щепок и рваных осколков. Чёрную копоть кладёт декаль (GM).
		constexpr int32 Seg = 24;
		const FLinearColor Char(0.028f, 0.024f, 0.02f), SoilD(0.13f, 0.1f, 0.075f), Soil(0.22f, 0.17f, 0.12f), SoilL(0.27f, 0.22f, 0.16f);
		float Rin[Seg + 1], Hr[Seg + 1], Rout[Seg + 1];
		for (int32 k = 0; k < Seg; ++k)
		{
			const float W = 0.6f * Rnd(300 + k) + 0.4f * Rnd(300 + (k + 1) % Seg);   // соседние сегменты похожи — без зубцов
			Rin[k] = 42.f + 14.f * W;
			Hr[k] = 8.f + 9.f * (0.5f * Rnd(310 + k) + 0.5f * W);
			Rout[k] = Rin[k] + 36.f + 22.f * Rnd(320 + k);
		}
		Rin[Seg] = Rin[0]; Hr[Seg] = Hr[0]; Rout[Seg] = Rout[0];
		auto Ring = [&](int32 k, float R, float Z) { return P.Pos + FRotator(0.f, k * 360.f / Seg, 0.f).Vector() * R + FVector(0, 0, Z); };
		for (int32 k = 0; k < Seg; ++k)
		{
			const int32 k1 = k + 1;
			// обугленное дно (чуть выше пола, чтобы не мерцало)
			Misc.AddTriangle(P.Pos + FVector(0, 0, 1.2f), Ring(k, Rin[k] * 0.45f, 0.9f), Ring(k1, Rin[k1] * 0.45f, 0.9f), Char, FVector::UpVector);
			// внутренний скат: тёмная взрыхлённая земля, к гребню светлее
			Rock.AddQuad(Ring(k, Rin[k] * 0.45f, 0.9f), Ring(k, Rin[k], Hr[k]), Ring(k1, Rin[k1], Hr[k1]), Ring(k1, Rin[k1] * 0.45f, 0.9f),
				FMath::Lerp(SoilD, Soil, 0.3f * Rnd(330 + k)), FVector::UpVector);
			// гребень вала
			Rock.AddQuad(Ring(k, Rin[k], Hr[k]), Ring(k, Rin[k] + 10.f, Hr[k] * 0.9f), Ring(k1, Rin[k1] + 10.f, Hr[k1] * 0.9f), Ring(k1, Rin[k1], Hr[k1]),
				FMath::Lerp(Soil, SoilL, Rnd(340 + k)), FVector::UpVector);
			// внешний пологий скат до пола
			Rock.AddQuad(Ring(k, Rin[k] + 10.f, Hr[k] * 0.9f), Ring(k, Rout[k], 0.4f), Ring(k1, Rout[k1], 0.4f), Ring(k1, Rin[k1] + 10.f, Hr[k1] * 0.9f),
				FMath::Lerp(Soil, SoilD, 0.4f * Rnd(350 + k)), FVector::UpVector);
		}
		// веер комьев земли и камней — больше и крупнее у вала, мельче дальше
		for (int32 k = 0; k < 16; ++k)
		{
			const float D = 70.f + 110.f * FMath::Square(Rnd(360 + k));
			const FVector B = P.Pos + FRotator(0.f, Rnd(370 + k) * 360.f, 0.f).Vector() * D;
			const float Sz = FMath::Lerp(7.f, 3.f, (D - 70.f) / 110.f) * (0.7f + 0.6f * Rnd(380 + k));
			const FRotator R(Rnd(390 + k) * 30.f - 15.f, Rnd(400 + k) * 360.f, Rnd(410 + k) * 30.f - 15.f);
			if (k % 3 == 2)
			{
				Rock.AddPrism(B, B + FVector(0, 0, Sz * 0.9f), Sz, Sz * 0.35f, 5, FLinearColor(0.3f, 0.28f, 0.26f), Rnd(420 + k));   // камень
			}
			else
			{
				Rock.AddBox(B + FVector(0, 0, Sz * 0.45f), FVector(Sz, Sz * 0.8f, Sz * 0.5f), FMath::Lerp(SoilD, Soil, Rnd(430 + k)), 0.65f, R);   // ком земли
			}
		}
		// обгорелые щепки и рваные осколки (корпус гранаты, ящики рядом)
		for (int32 k = 0; k < 4; ++k)
		{
			const FVector B = P.Pos + FRotator(0.f, Rnd(440 + k) * 360.f, 0.f).Vector() * (55.f + 70.f * Rnd(450 + k)) + FVector(0, 0, 1.2f);
			Wood.AddBox(B, FVector(7.f + 6.f * Rnd(460 + k), 1.2f, 0.8f), FLinearColor(0.08f, 0.06f, 0.045f), 0.8f, FRotator(0.f, Rnd(470 + k) * 360.f, 0.f));
			Misc.AddBox(B + FVector(4.f, 3.f, 0.f), FVector(1.8f, 1.2f, 0.4f), FLinearColor(0.09f, 0.085f, 0.08f), 0.6f, FRotator(0.f, Rnd(480 + k) * 360.f, 20.f));
		}
		break;
	}
	case PropLoot:
	{
		// армейский ящик: доски, железные уголки, трафаретная полоса; вскрытый — крышка сдвинута, внутри солома
		const bool bOpen = P.Charges <= 0 || P.Lid != 0;   // крышку сняли — уже открыт, пусть ещё и не обыскан
		const FLinearColor Board(0.46f, 0.34f, 0.2f), Dark(0.3f, 0.21f, 0.12f), Paint(0.62f, 0.55f, 0.32f);
		const FRotator Rot0(0.f, P.Yaw, 0.f);
		const FVector C = P.Pos + FVector(0, 0, 22.f);
		Wood.AddBox(C, FVector(36.f, 24.f, 21.f), Board, 1.f, Rot0);
		for (const float Z : { -10.f, 10.f })
		{
			Wood.AddBox(C + FVector(0, 0, Z), FVector(36.5f, 24.5f, 1.2f), Dark, 1.f, Rot0);   // щели между досками
		}
		Misc.AddBox(C + Rot0.RotateVector(FVector(0.f, -24.6f, 2.f)), FVector(20.f, 0.6f, 5.f), Paint, 1.f, Rot0);   // трафарет
		Misc.AddBox(C + Rot0.RotateVector(FVector(-8.f, -24.8f, 2.f)), FVector(3.f, 0.4f, 3.f), Board * 0.5f, 1.f, Rot0);   // знак на трафарете
		for (const float Sx : { -1.f, 1.f })
		{
			// верёвочные ручки по торцам
			const FVector H0 = C + Rot0.RotateVector(FVector(Sx * 37.f, -8.f, 8.f)), H1 = C + Rot0.RotateVector(FVector(Sx * 41.f, 0.f, 4.f));
			const FVector H2 = C + Rot0.RotateVector(FVector(Sx * 37.f, 8.f, 8.f));
			Misc.AddPrism(H0, H1, 1.1f, 1.1f, 5, FLinearColor(0.6f, 0.5f, 0.32f));
			Misc.AddPrism(H1, H2, 1.1f, 1.1f, 5, FLinearColor(0.6f, 0.5f, 0.32f));
		}
		for (const float Sx : { -1.f, 1.f })
		{
			for (const float Sy : { -1.f, 1.f })
			{
				Misc.AddBox(C + Rot0.RotateVector(FVector(Sx * 35.f, Sy * 23.f, 0.f)), FVector(2.2f, 2.2f, 21.5f), Iron, 1.f, Rot0);
			}
		}
		if (bOpen)
		{
			Misc.AddBox(C + FVector(0, 0, 20.f), FVector(33.f, 21.f, 1.f), FLinearColor(0.7f, 0.62f, 0.3f), 1.f, Rot0);   // солома
			if (P.Lid == 2)
			{
				// крышка там, куда её отбросил боец
				const FRotator LidRot(0.f, P.LidYaw, 6.f);
				Wood.AddBox(P.LidPos + FVector(0, 0, 4.f), FVector(36.f, 24.f, 2.5f), Board * 0.9f, 1.f, LidRot);
				for (const float X : { -24.f, 0.f, 24.f })
				{
					Wood.AddBox(P.LidPos + LidRot.RotateVector(FVector(X, 0.f, 2.8f)) + FVector(0, 0, 4.f), FVector(3.f, 23.f, 1.f), Dark, 1.f, LidRot);
				}
			}
			else if (P.Lid == 0)
			{
				const FRotator LidRot(0.f, P.Yaw + 25.f, 8.f);
				Wood.AddBox(P.Pos + Rot0.RotateVector(FVector(10.f, 44.f, 4.f)), FVector(36.f, 24.f, 2.5f), Board * 0.9f, 1.f, LidRot);
			}
		}
		else
		{
			Wood.AddBox(C + FVector(0, 0, 22.f), FVector(37.f, 25.f, 2.5f), Board * 1.05f, 1.f, Rot0);
		}
		break;
	}
	case PropSupply:
	{
		// Зелёные ящики легко спутать с фоном шахты.
		// Контрастные швы и светлый трафарет на торце видны с игровой камеры
		const FRotator R0(0.f, P.Yaw, 0.f);
		auto At = [&](float X, float Y, float Z) { return P.Pos + R0.RotateVector(FVector(X, Y, Z)); };
		const FLinearColor Green(0.16f, 0.24f, 0.09f), Seam(0.05f, 0.07f, 0.035f), Dark(0.07f, 0.09f, 0.05f), Steel(0.32f, 0.33f, 0.31f),
			Canvas(0.45f, 0.4f, 0.28f), Stencil(0.03f, 0.03f, 0.025f), Brass(0.78f, 0.6f, 0.28f);
		for (int32 L = 0; L < 2; ++L)
		{
			const float Z = 12.f + L * 24.f;
			const float Yw = L ? 6.f : 0.f;
			const FRotator RL(0.f, P.Yaw + Yw, 0.f);
			auto AtL = [&](float X, float Y, float ZZ) { return P.Pos + RL.RotateVector(FVector(X, Y, ZZ)); };
			Misc.AddBox(AtL(0.f, 0.f, Z), FVector(28.f, 17.f, 11.f), Green * (L ? 1.06f : 0.94f), 1.f, RL);
			Misc.AddBox(AtL(0.f, 0.f, Z + 11.4f), FVector(28.6f, 17.6f, 1.2f), Green * 0.8f, 1.f, RL);            // крышка
			for (const float SZ : { -3.6f, 3.6f })
			{
				Misc.AddBox(AtL(0.f, -17.15f, Z + SZ), FVector(28.f, 0.25f, 0.25f), Seam, 1.f, RL);                 // швы досок спереди
				Misc.AddBox(AtL(0.f, 17.15f, Z + SZ), FVector(28.f, 0.25f, 0.25f), Seam, 1.f, RL);                  // и сзади
			}
			for (const float S : { -1.f, 1.f })
			{
				Misc.AddBox(AtL(S * 28.4f, 0.f, Z), FVector(0.8f, 17.4f, 11.2f), Green * 0.72f, 1.f, RL);           // торцевые планки
				Misc.AddBox(AtL(S * 29.6f, 0.f, Z + 3.f), FVector(1.0f, 6.f, 1.0f), Steel, 1.f, RL);                // ручки
				Misc.AddBox(AtL(S * 14.f, -17.7f, Z + 7.f), FVector(2.f, 0.6f, 3.f), Steel, 1.f, RL);               // замки
			}
			// трафарет: строки «7,62 … 440 шт» — чёрные полосы
			Misc.AddBox(AtL(4.f, -17.45f, Z + 6.2f), FVector(9.f, 0.12f, 0.9f), Stencil, 1.f, RL);
			Misc.AddBox(AtL(6.5f, -17.45f, Z + 2.4f), FVector(6.5f, 0.12f, 0.7f), Stencil, 1.f, RL);
			Misc.AddBox(AtL(2.f, -17.45f, Z - 1.2f), FVector(11.f, 0.12f, 0.6f), Stencil, 1.f, RL);
			// значок патрона: латунная гильза + пуля, светлый
			const FVector G0 = AtL(-19.f, -17.5f, Z + 1.f), G1 = AtL(-13.5f, -17.5f, Z + 1.f), G2 = AtL(-10.f, -17.5f, Z + 1.f);
			Misc.AddPrism(G0, G1, 1.7f, 1.7f, 8, Brass);
			Misc.AddPrism(G1, G2, 1.25f, 0.f, 8, FLinearColor(0.55f, 0.36f, 0.2f));
			Misc.AddPrism(G0 - (G1 - G0).GetSafeNormal() * 0.6f, G0, 1.95f, 1.95f, 8, Brass * 0.8f);                // закраина
			Misc.AddBox(AtL(-15.f, -17.42f, Z + 1.f), FVector(6.6f, 0.08f, 3.2f), Dark, 1.f, RL);                     // тёмная плашка под значком
		}
		if (P.Charges >= 3)
		{
			// сумка с гранатами: брезент, ремень, торчат рукоятки «колотушек»
			Misc.AddBox(At(-6.f, 32.f, 11.f), FVector(15.f, 10.f, 11.f), Canvas, 0.85f, R0 + FRotator(0.f, 14.f, 0.f));
			Misc.AddPrism(At(-18.f, 32.f, 20.f), At(6.f, 32.f, 20.f), 1.f, 1.f, 4, Canvas * 0.7f);
			for (int32 k = 0; k < 3; ++k)
			{
				Wood.AddPrism(At(-12.f + k * 6.f, 30.f, 20.f), At(-12.f + k * 6.f, 28.f, 32.f), 1.4f, 1.4f, 6, FLinearColor(0.45f, 0.3f, 0.16f));
			}
		}
		for (int32 k = 0; k < FMath::Min(P.Charges, 4); ++k)
		{
			// банки фильтров: ребристые, с горлышком
			const FVector B = At(38.f + (k % 2) * 10.f, -12.f + (k / 2) * 11.f, 0.f);
			Misc.AddPrism(B, B + FVector(0, 0, 13.f), 4.5f, 4.5f, 10, FLinearColor(0.34f, 0.36f, 0.32f));
			Misc.AddPrism(B + FVector(0, 0, 4.f), B + FVector(0, 0, 5.f), 4.9f, 4.9f, 10, Dark);
			Misc.AddPrism(B + FVector(0, 0, 13.f), B + FVector(0, 0, 16.f), 2.f, 1.6f, 8, Steel);
		}
		if (P.Charges >= 2)
		{
			// аптечка: белая с красным крестом
			Misc.AddBox(At(-34.f, -16.f, 6.f), FVector(8.f, 6.f, 6.f), FLinearColor(0.85f, 0.83f, 0.78f), 1.f, R0);
			Misc.AddBox(At(-34.f, -16.f, 12.2f), FVector(5.f, 1.4f, 0.3f), FLinearColor(0.7f, 0.08f, 0.06f), 1.f, R0);
			Misc.AddBox(At(-34.f, -16.f, 12.2f), FVector(1.4f, 4.f, 0.3f), FLinearColor(0.7f, 0.08f, 0.06f), 1.f, R0);
		}
		break;
	}
	case PropWire:
	{
		// заграждение: три «рогатки» (скрещённые колья) и спираль Бруно между ними, с шипами
		const FLinearColor Wire(0.3f, 0.28f, 0.26f), Rust(0.36f, 0.2f, 0.1f);
		for (const float T : { -72.f, 0.f, 72.f })
		{
			const FVector B = P.Pos + Side * T;
			for (const float Sg : { -1.f, 1.f })
			{
				Wood.AddPrism(B + Fwd * 26.f * Sg, B - Fwd * 22.f * Sg + FVector(0, 0, 74), 2.6f, 2.0f, 5, WoodC * 0.55f);
			}
			Wood.AddPrism(B - Side * 10.f + FVector(0, 0, 40), B + Side * 10.f + FVector(0, 0, 40), 2.2f, 2.2f, 5, WoodC * 0.5f);
		}
		const float Len = 170.f, Rad = 27.f, Pitch = 13.f;
		const int32 PerCoil = 9;
		const int32 Steps = FMath::CeilToInt(Len / Pitch) * PerCoil;
		FVector Prev = FVector::ZeroVector;
		for (int32 k = 0; k <= Steps; ++k)
		{
			const float U = float(k) / PerCoil;
			const float Ang = U * 2.f * PI;
			const float Wob = 1.f + 0.12f * FMath::Sin(U * 1.7f + Rnd(400) * 6.f);
			const FVector Pt = P.Pos + Side * (-Len * 0.5f + U * Pitch) + Fwd * (FMath::Cos(Ang) * Rad * Wob)
				+ FVector(0, 0, 33.f + FMath::Sin(Ang) * Rad * Wob);
			if (k > 0)
			{
				Misc.AddPrism(Prev, Pt, 0.55f, 0.55f, 3, (k / PerCoil) % 3 == 0 ? Rust : Wire);
				if (k % 3 == 0)
				{
					const FVector Barb = (FMath::VRand() * 4.f);
					Misc.AddPrism(Pt - Barb, Pt + Barb, 0.4f, 0.1f, 3, Wire);
				}
			}
			Prev = Pt;
		}
		// две прямые нитки поверху
		for (const float Z : { 58.f, 70.f })
		{
			Misc.AddPrism(P.Pos - Side * 72.f + FVector(0, 0, Z), P.Pos + Side * 72.f + FVector(0, 0, Z + 2.f), 0.5f, 0.5f, 3, Wire);
		}
		break;
	}
	case PropStall:
	{
		// прилавок рынка: стойка из досок, столешница, навес в полоску на четырёх столбах, корзины с грибами, мешки, кувшины
		const FLinearColor Board = WoodC * (0.75f + 0.2f * Rnd(1));
		Wood.AddBox(P.Pos - Fwd * 6.f + FVector(0, 0, 44), FVector(26, 82, 44), Board, 1.f, Rot);
		Wood.AddBox(P.Pos + Fwd * 2.f + FVector(0, 0, 91), FVector(36, 92, 3), Board * 1.1f, 1.f, Rot);
		for (int32 k = 0; k < 5; ++k)
		{
			Wood.AddBox(P.Pos + Fwd * 21.f + Side * (-68.f + k * 34.f) + FVector(0, 0, 44), FVector(1.5f, 15.5f, 42), Board * 0.85f, 1.f, Rot);   // доски лицевой стенки
		}
		for (const float F : { -30.f, 30.f })
		{
			for (const float S : { -88.f, 88.f })
			{
				Wood.AddPrism(P.Pos + Fwd * F + Side * S, P.Pos + Fwd * F + Side * S + FVector(0, 0, F < 0 ? 222.f : 196.f), 3.f, 2.6f, 5, WoodC * 0.6f);
			}
		}
		// ткань навеса темнее (на свету 0.6 выгорало в белое); у части прилавков — фиолетовая полоса
		const FLinearColor Cloth[2] = { Rnd(3) < 0.5f ? FLinearColor(0.2f, 0.045f, 0.04f) : FLinearColor(0.11f, 0.06f, 0.17f), FLinearColor(0.27f, 0.24f, 0.18f) };
		for (int32 k = 0; k < 6; ++k)
		{
			const float SA = -98.f + k * 32.7f, SB = SA + 32.7f;
			Misc.AddQuad(P.Pos - Fwd * 40.f + Side * SA + FVector(0, 0, 224), P.Pos - Fwd * 40.f + Side * SB + FVector(0, 0, 224),
				P.Pos + Fwd * 46.f + Side * SB + FVector(0, 0, 192), P.Pos + Fwd * 46.f + Side * SA + FVector(0, 0, 192), Cloth[(k + int32(Rnd(2) * 2.f)) % 2], FVector::UpVector);
		}
		for (int32 k = 0; k < 3; ++k)
		{
			const FVector B = P.Pos + Fwd * 4.f + Side * (-55.f + k * 52.f + 8.f * Rnd(10 + k)) + FVector(0, 0, 94);
			Wood.AddPrism(B, B + FVector(0, 0, 11), 15.f, 17.f, 8, WoodC * 0.55f);                       // корзина
			for (int32 j = 0; j < 4; ++j)
			{
				const FVector M = B + FVector(0, 0, 11) + FRotator(0.f, j * 90.f + 40.f * Rnd(20 + k), 0.f).Vector() * 7.f;
				TWAddMushroom(Misc, Glow, M, FRotator(0.f, j * 90.f, 0.f).Vector() * 0.25f, 7.f + 4.f * Rnd(30 + j), 4.f, FLinearColor(0.25f, 1.f, 0.6f) * 0.12f, Rnd(40 + j));
			}
		}
		Misc.AddBox(P.Pos - Fwd * 50.f + Side * 60.f + FVector(0, 0, 22), FVector(18, 22, 22), Burlap, 0.8f, Rot);   // мешки за прилавком
		Misc.AddBox(P.Pos - Fwd * 52.f + Side * 26.f + FVector(0, 0, 18), FVector(16, 18, 18), Burlap * 1.1f, 0.8f, Rot);
		Misc.AddPrism(P.Pos + Fwd * 8.f - Side * 80.f + FVector(0, 0, 94), P.Pos + Fwd * 8.f - Side * 80.f + FVector(0, 0, 116), 7.f, 4.f, 8, FLinearColor(0.42f, 0.22f, 0.12f));   // кувшин
		break;
	}
	case PropTable:
	{
		const FLinearColor Board = WoodC * 0.8f;
		Wood.AddBox(P.Pos + FVector(0, 0, 74), FVector(42, 72, 3.5f), Board, 1.f, Rot);
		for (const float F : { -34.f, 34.f })
		{
			for (const float S : { -62.f, 62.f })
			{
				Wood.AddBox(P.Pos + Fwd * F + Side * S + FVector(0, 0, 36), FVector(3, 3, 36), Board * 0.8f, 1.f, Rot);
			}
		}
		Wood.AddBox(P.Pos + FVector(0, 0, 22), FVector(2, 60, 2.5f), Board * 0.7f, 1.f, Rot);   // перекладина
		// лавки по обе стороны (сиденье на 45 см, центр в 64 см от середины стола) — см. FindSeat
		for (const float F : { -64.f, 64.f })
		{
			Wood.AddBox(P.Pos + Fwd * F + FVector(0, 0, 42.5f), FVector(14, 70, 2.5f), Board * 0.9f, 1.f, Rot);
			for (const float S : { -54.f, 54.f })
			{
				Wood.AddBox(P.Pos + Fwd * F + Side * S + FVector(0, 0, 20), FVector(12, 3, 20), Board * 0.75f, 1.f, Rot);
			}
		}
		const FVector Up = FVector::UpVector;
		const FVector TableTop = P.Pos + Up * 77.5f;
		const FLinearColor Clay(0.145f, 0.062f, 0.029f), Glaze(0.20f, 0.106f, 0.051f);
		const FLinearColor CastIron(0.043f, 0.048f, 0.050f), IronEdge(0.10f, 0.103f, 0.096f);
		const FLinearColor Broth(0.098f, 0.041f, 0.012f), Grain(0.225f, 0.142f, 0.055f);
		// Revolve the wall section back down its inside. The lip stays above the food.
		auto Vessel = [&](const FVector& Base, float Radius, float Depth, bool bPot)
		{
			const FVector2D Profile[] = {
				{bPot ? .66f : .47f, 0.f}, {.86f,.24f}, {.98f,.76f}, {1.f,.94f},
				{.97f,1.f}, {.90f,.96f}, {.86f,.70f}, {.65f,.22f}
			};
			constexpr int32 Sides = 24;
			for (int32 I = 0; I < Sides; ++I)
			{
				const float Angle = UE_TWO_PI * I / Sides;
				const float Next = UE_TWO_PI * (I + 1) / Sides;
				const FVector A = Fwd * FMath::Cos(Angle) + Side * FMath::Sin(Angle);
				const FVector B = Fwd * FMath::Cos(Next) + Side * FMath::Sin(Next);
				for (int32 J = 1; J < UE_ARRAY_COUNT(Profile); ++J)
				{
					const FVector2D& P0 = Profile[J - 1];
					const FVector2D& P1 = Profile[J];
					const FVector Lower = Base + Up * (Depth * P0.Y), Upper = Base + Up * (Depth * P1.Y);
					const bool bRim = J == 4 || J == 5;
					const FLinearColor Tint = bPot ? (bRim ? IronEdge : CastIron) : (bRim ? Glaze : Clay);
					const FVector Normal = (A + B) * ((P1.Y - P0.Y) * Depth * 0.5f) - Up * ((P1.X - P0.X) * Radius);
					Misc.AddQuad(Lower + A * (P0.X * Radius), Lower + B * (P0.X * Radius),
						Upper + B * (P1.X * Radius), Upper + A * (P1.X * Radius), Tint, Normal);
				}
				const FVector Surface = Base + Up * (Depth * .70f);
				Misc.AddTriangle(Surface, Surface + A * (.86f * Radius), Surface + B * (.86f * Radius), Broth, Up);
			}
			for (int32 I = 0; I < (bPot ? 7 : 4); ++I)
			{
				const float Angle = I * 2.40f;
				const float Distance = Radius * (0.21f + 0.07f * I);
				const FVector At = Base + (Fwd * FMath::Cos(Angle) + Side * FMath::Sin(Angle)) * Distance
					+ Up * (Depth * .70f + .10f);
				Misc.AddPrism(At, At + Up * .45f, 1.12f, .68f, 6, I % 3 ? Grain : FLinearColor(.054f,.086f,.025f));
			}
		};
		Vessel(TableTop, 15.f, 18.f, true);
		for (const float Sign : {-1.f, 1.f})
		{
			const FVector Grip = TableTop + Side * (Sign * 13.7f) + Up * 13.f;
			const FVector End = Grip + Side * (Sign * 4.7f) + Up * 2.f;
			for (const float Offset : {-4.f, 4.f})
				Misc.AddPrism(Grip + Fwd * Offset, End + Fwd * Offset, 1.4f, 1.2f, 8, IronEdge);
			Misc.AddPrism(End - Fwd * 4.f, End + Fwd * 4.f, 1.3f, 1.3f, 8, IronEdge);
		}
		for (int32 k = 0; k < 4; ++k)
		{
			const float Sign = k % 2 ? 1.f : -1.f;
			const FVector B = TableTop + Fwd * (Sign * 22.f) + Side * (k < 2 ? -40.f : 40.f);
			Vessel(B, 9.f, 5.f, false);
			if (k == 0 || k == 3)
			{
				const FVector Spoon = B + Side * (Sign * 12.f) - Fwd * (Sign * 5.f) + Up * .6f;
				Misc.AddPrism(Spoon, Spoon + Fwd * (Sign * 13.f), .65f, .90f, 7, IronEdge);
				for (int32 I = 0; I < 12; ++I)
				{
					auto Edge = [&](int32 Corner) {
						const float Angle = UE_TWO_PI * Corner / 12.f;
						return Spoon + Fwd * (3.6f * FMath::Cos(Angle)) + Side * (2.25f * FMath::Sin(Angle)) + Up * .85f;
					};
					Misc.AddTriangle(Spoon, Edge(I), Edge(I + 1), IronEdge, Up);
				}
			}
		}
		const FVector Candle = TableTop + Side * 55.f;
		Misc.AddPrism(Candle, Candle + Up * 10.5f, 1.6f, 1.4f, 10, FLinearColor(.33f,.22f,.11f));
		Glow.AddPrism(Candle + Up * 10.5f, Candle + Up * 12.5f, .65f, .08f, 6, FLinearColor(.50f,.17f,.025f));
		break;
	}
	case PropStool:
	{
		const FLinearColor Board = WoodC * (0.65f + 0.2f * Rnd(1));
		Wood.AddPrism(P.Pos + FVector(0, 0, 40), P.Pos + FVector(0, 0, 45), 17.f, 17.f, 10, Board);
		for (int32 k = 0; k < 3; ++k)
		{
			const FVector D = FRotator(0.f, P.Yaw + k * 120.f, 0.f).Vector();
			Wood.AddPrism(P.Pos + D * 13.f, P.Pos + D * 9.f + FVector(0, 0, 41), 2.2f, 2.f, 5, Board * 0.8f);
		}
		break;
	}
	case PropChair:
	{
		const FLinearColor Board = WoodC * 0.7f;
		Wood.AddBox(P.Pos + FVector(0, 0, 45), FVector(20, 20, 2.5f), Board, 1.f, Rot);
		for (const float F : { -16.f, 16.f })
		{
			for (const float S : { -16.f, 16.f })
			{
				Wood.AddBox(P.Pos + Fwd * F + Side * S + FVector(0, 0, 22), FVector(2, 2, 22), Board * 0.85f, 1.f, Rot);
			}
		}
		Wood.AddBox(P.Pos - Fwd * 18.f + FVector(0, 0, 72), FVector(2, 19, 26), Board, 1.f, Rot);   // спинка
		break;
	}
	case PropBed:
	{
		const FLinearColor Board = WoodC * 0.7f;
		Wood.AddBox(P.Pos + FVector(0, 0, 18), FVector(96, 44, 18), Board, 1.f, Rot);
		Wood.AddBox(P.Pos + Fwd * 92.f + FVector(0, 0, 40), FVector(4, 44, 40), Board * 0.9f, 1.f, Rot);   // изголовье
		Misc.AddBox(P.Pos + FVector(0, 0, 40), FVector(90, 41, 5), FLinearColor(0.16f, 0.13f, 0.08f), 1.f, Rot);               // тюфяк
		// одеяло тёмное — серое/бурое/фиолетовое (было розовым на свету)
		{
			const FLinearColor Blankets[3] = { FLinearColor(0.07f, 0.035f, 0.1f), FLinearColor(0.09f, 0.06f, 0.04f), FLinearColor(0.07f, 0.07f, 0.075f) };
			Misc.AddBox(P.Pos - Fwd * 22.f + FVector(0, 0, 47), FVector(60, 43, 3.5f), Blankets[FMath::Abs(S0) % 3], 1.f, Rot);   // одеяло
		}
		Misc.AddBox(P.Pos + Fwd * 70.f + FVector(0, 0, 50), FVector(13, 28, 6), FLinearColor(0.24f, 0.22f, 0.18f), 0.85f, Rot);   // подушка
		break;
	}
	case PropFeeder:
	{
		// кормушка (для подземных кур): корыто из досок на коротких ножках, сено
		const FLinearColor Board = WoodC * 0.55f;
		for (const float S : { -16.f, 16.f })
		{
			Wood.AddBox(P.Pos + Side * S + FVector(0, 0, 30), FVector(58, 2.5f, 14), Board, 1.f, Rot);
		}
		Wood.AddBox(P.Pos + FVector(0, 0, 17), FVector(58, 16, 2), Board, 1.f, Rot);
		for (const float F : { -56.f, 56.f })
		{
			Wood.AddBox(P.Pos + Fwd * F + FVector(0, 0, 22), FVector(2.5f, 18, 22), Board * 0.9f, 1.f, Rot);
		}
		Misc.AddBox(P.Pos + FVector(0, 0, 26), FVector(54, 13, 6), FLinearColor(0.42f, 0.34f, 0.14f), 0.7f, Rot);   // сено
		break;
	}
	case PropFacade:
	{
		// фасад дома, вырубленного в скале: кладка/штукатурка, дощатый низ, окно (тёплый свет, если Charges=1), дверь, ставни, козырёк
		const FVector Inward = -Fwd;   // в стену
		const float Wd = 96.f, Ht = 300.f;
		const FLinearColor Plaster = FLinearColor(0.42f, 0.38f, 0.32f) * (0.8f + 0.25f * Rnd(1));
		Misc.AddBox(P.Pos + Inward * 14.f + FVector(0, 0, Ht * 0.5f), FVector(14, Wd + 4.f, Ht * 0.5f), Plaster, 1.f, Rot);
		Wood.AddBox(P.Pos + Inward * 1.f + FVector(0, 0, 40), FVector(2, Wd, 40), WoodC * 0.6f, 1.f, Rot);           // дощатый цоколь
		Wood.AddBox(P.Pos + Fwd * 10.f + FVector(0, 0, 262), FVector(14, Wd + 8.f, 3), WoodC * 0.5f, 1.f, Rot);   // козырёк
		const float Kind = Rnd(2);
		auto Window = [&](float S, float Z)
		{
			const FVector C = P.Pos + Side * S + FVector(0, 0, Z);
			Wood.AddBox(C + Fwd * 1.f, FVector(3, 26, 3), WoodC * 0.45f, 1.f, Rot);
			Wood.AddBox(C + Fwd * 1.f + FVector(0, 0, 30), FVector(3, 26, 3), WoodC * 0.45f, 1.f, Rot);
			Wood.AddBox(C + Fwd * 1.f - FVector(0, 0, 30), FVector(3, 26, 3), WoodC * 0.45f, 1.f, Rot);
			for (const float SS : { -24.f, 0.f, 24.f })
			{
				Wood.AddBox(C + Fwd * 1.f + Side * SS, FVector(3, 2.5f, 30), WoodC * 0.45f, 1.f, Rot);
			}
			const FLinearColor Light = P.Charges == 1 ? FLinearColor(1.f, 0.6f, 0.25f) * 0.55f : FLinearColor(0.02f, 0.02f, 0.025f);
			Glow.AddBox(C - Fwd * 1.f, FVector(1, 23, 28), Light, 1.f, Rot);
			for (const float SS : { -40.f, 40.f })
			{
				Wood.AddBox(C + Fwd * 3.f + Side * SS + FVector(0, 0, 0), FVector(2, 13, 31), WoodC * (0.4f + 0.2f * Rnd(5)), 1.f, Rot);   // ставни
			}
		};
		if (Kind < 0.45f)
		{
			Window(0.f, 150.f);
		}
		else if (Kind < 0.78f)
		{
			// дверь с железной ручкой и окошко рядом
			Wood.AddBox(P.Pos + Side * -34.f + Fwd * 1.f + FVector(0, 0, 100), FVector(4, 30, 100), WoodC * 0.42f, 1.f, Rot);
			for (const float Z : { 40.f, 160.f })
			{
				Misc.AddBox(P.Pos + Side * -34.f + Fwd * 5.f + FVector(0, 0, Z), FVector(1, 28, 3), Iron, 1.f, Rot);   // железные полосы
			}
			Misc.AddPrism(P.Pos + Side * -12.f + Fwd * 5.f + FVector(0, 0, 100), P.Pos + Side * -12.f + Fwd * 10.f + FVector(0, 0, 100), 2.f, 2.f, 6, Iron);
			Window(48.f, 155.f);
			Misc.AddPrism(P.Pos + Side * -34.f + Fwd * 4.f + FVector(0, 0, 214), P.Pos + Side * -34.f + Fwd * 22.f + FVector(0, 0, 214), 1.f, 1.f, 4, Iron);
			Glow.AddPrism(P.Pos + Side * -34.f + Fwd * 22.f + FVector(0, 0, 196), P.Pos + Side * -34.f + Fwd * 22.f + FVector(0, 0, 210), 4.f, 3.5f, 8, FLinearColor(1.f, 0.62f, 0.2f) * 0.8f);
		}
		else
		{
			Window(-46.f, 150.f);
			Window(46.f, 150.f);
		}
		break;
	}
	case PropDoorway:
	{
		// The leaf has its own pivot and is built once outside the chunk.
		const FLinearColor Board = WoodC * 0.5f;
		for (const float S : { -84.f, 84.f })
		{
			Wood.AddBox(P.Pos + Side * S + FVector(0, 0, 118), FVector(9, 9, 118), Board, 1.f, Rot);
		}
		Wood.AddBox(P.Pos + FVector(0, 0, 238), FVector(10, 96, 9), Board, 1.f, Rot);
		break;
	}
	default:
		AddCitadelProp(P, Wood, Rock, Glow, Misc);
		break;
	}
}

float ATWDigGrid::GetCoverAt(const FVector& Target, const FVector& From) const
{
	const FIntPoint C = WorldToCell(Target);
	const FVector Dir = (From - Target).GetSafeNormal2D();
	float Best = 1.f;
	for (int32 DY = -1; DY <= 1; ++DY)
	{
		for (int32 DX = -1; DX <= 1; ++DX)
		{
			const FIntPoint N(C.X + DX, C.Y + DY);
			if (!IsInside(N))
			{
				continue;
			}
			TArray<int32> Here;
			PropsByCell.MultiFind(ToIndex(N), Here);
			for (int32 PropIdx : Here)
			{
				const FTWProp& P = Props[PropIdx];
				if (P.Cover >= 0.99f)
				{
					continue;
				}
				const FVector V = (P.Pos - Target) * FVector(1, 1, 0);
				const float Along = FVector::DotProduct(V, Dir);
				if (Along <= 0.f || Along > 170.f)
				{
					continue;
				}
				const float Lateral = (V - Dir * Along).Size();
				if (Lateral < P.Radius + 25.f)
				{
					Best = FMath::Min(Best, P.Cover);
				}
			}
		}
	}
	return Best;
}

bool ATWDigGrid::FindCoverSpot(const FVector& Me, const FVector& Threat, float MaxDist, FVector& OutSpot) const
{
	float BestDist = MaxDist;
	bool bFound = false;
	const FIntPoint C = WorldToCell(Me);
	const int32 R = FMath::CeilToInt(MaxDist / CellSize);
	for (int32 DY = -R; DY <= R; ++DY)
	{
		for (int32 DX = -R; DX <= R; ++DX)
		{
			const FIntPoint N(C.X + DX, C.Y + DY);
			if (!IsInside(N))
			{
				continue;
			}
			TArray<int32> Here;
			PropsByCell.MultiFind(ToIndex(N), Here);
			for (int32 PropIdx : Here)
			{
				const FTWProp& P = Props[PropIdx];
				if (P.Cover >= 0.99f)
				{
					continue;
				}
				const FVector Away = (P.Pos - Threat).GetSafeNormal2D();
				const FVector Spot = P.Pos + Away * (P.Radius + 45.f);
				const float D = FVector::Dist2D(Me, Spot);
				if (D < BestDist && IsOpen(WorldToCell(Spot)))
				{
					BestDist = D;
					OutSpot = Spot;
					bFound = true;
				}
			}
		}
	}
	return bFound;
}

bool ATWDigGrid::HasLineOfSightCells(const FIntPoint& A, const FIntPoint& B) const
{
	int32 X0 = A.X, Y0 = A.Y;
	const int32 DX = FMath::Abs(B.X - A.X), DY = -FMath::Abs(B.Y - A.Y);
	const int32 SX = A.X < B.X ? 1 : -1, SY = A.Y < B.Y ? 1 : -1;
	int32 Err = DX + DY;
	while (!(X0 == B.X && Y0 == B.Y))
	{
		const int32 E2 = 2 * Err;
		if (E2 >= DY) { Err += DY; X0 += SX; }
		if (E2 <= DX) { Err += DX; Y0 += SY; }
		if (X0 == B.X && Y0 == B.Y)
		{
			break;
		}
		const FIntPoint Cell(X0, Y0);
		if (!IsOpen(Cell) || !IsStoryDoorOpen(Cell))
		{
			return false;
		}
	}
	return true;
}

void ATWDigGrid::CreateStoryDoors()
{
	for (const FTWProp& Prop : Props)
	{
		if (Prop.Type == PropArmoredCoach || Prop.Type == PropArmoredTrain)
		{
			const FIntPoint CarCell = WorldToCell(GetActorLocation()+Prop.Pos);
			FPlatformTrain& Train = PlatformTrains.FindChecked(CarCell);
			auto* CarRoot = NewObject<USceneComponent>(this);
			CarRoot->SetupAttachment(Root);
			CarRoot->SetRelativeLocation(Prop.Pos);
			CarRoot->RegisterComponent();
			Train.Body = CarRoot;
			const FVector& Scale = TWTrain::StoryScale;
			auto MakePart=[&](USceneComponent* Parent, FVector Location, FVector PartScale, FName Tag)
			{
				auto* Part=NewObject<UProceduralMeshComponent>(this);
				Part->SetupAttachment(Parent);
				Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				Part->SetCanEverAffectNavigation(false);
				Part->SetRelativeScale3D(PartScale);
				Part->SetRelativeLocation(Location);
				Part->ComponentTags.Add(Tag);
				Part->RegisterComponent();
				return Part;
			};
			const FVector HullOrigin(-TWTrain::CoachCenterX*Scale.X,0,0);
			auto* Exterior=MakePart(CarRoot,HullOrigin,Scale,TEXT("StoryCoachHull"));
			auto* Cutaway=MakePart(CarRoot,HullOrigin,Scale,TEXT("StoryCoachCutaway"));
			Train.Cutaway=Cutaway;
			auto* Interior=MakePart(CarRoot,FVector::ZeroVector,FVector::OneVector,TEXT("StoryCoachInterior"));
			TWTrain::BuildCarriageInterior(Interior);
			FIntPoint Tail = CarCell, Head = CarCell;
			auto IsRailRun = [](TCHAR Ch) { return Ch == TEXT('>') || Ch == TEXT('}'); };
			while (IsOpen(Tail-FIntPoint(1,0))) --Tail.X;
			while (IsOpen(Head+FIntPoint(1,0)))
			{
				const FIntPoint Next=Head+FIntPoint(1,0);
				// Stop at the bore's back wall even when another playable room lies beyond it.
				if (IsRailRun(PlanChar(Head)) && !IsRailRun(PlanChar(Next))) break;
				Head=Next;
			}
			const TCHAR TailWall = PlanChar(Tail-FIntPoint(1,0));
			const bool bBuried = TailWall == TEXT('%') || TailWall == TEXT('~');
			auto* Track=MakePart(Root,Prop.Pos,FVector::OneVector,TEXT("StoryCoachRails"));
			auto* TunnelCover=MakePart(Root,Prop.Pos,FVector::OneVector,TEXT("StoryCoachTunnelCover"));
			Train.TunnelCover=TunnelCover;
			// The breach line ends in rubble, the long departure line runs into the mine.
			// The short parallel sidings terminate at buffer stops.
			const float RailEnd=(Head.X-CarCell.X+.5f)*CellSize;
			int32 TunnelCell=Head.X+1;
			while (TunnelCell>CarCell.X && IsRailRun(PlanChar({TunnelCell-1,CarCell.Y}))) --TunnelCell;
			const bool bExitTunnel = TunnelCell <= Head.X;
			const bool bGate = bExitTunnel && PlanChar({TunnelCell,CarCell.Y}) == TEXT('}');
			const float Mouth=bExitTunnel ? (TunnelCell-CarCell.X-.5f)*CellSize : RailEnd-116;
			TWTrain::BuildStoryTrack(Track,(Tail.X-CarCell.X-.5f)*CellSize,RailEnd,
				bBuried, bExitTunnel || (Train.bEngine && !bBuried), Mouth, TunnelCover, bGate);
			USceneComponent* EngineRoot = CarRoot;
			UProceduralMeshComponent* EngineMesh = nullptr;
			if (bGate)
			{
				const FVector At = CellToWorld({TunnelCell,CarCell.Y}) - GetActorLocation();
				auto* Frame = MakePart(Root,At,FVector::OneVector,TEXT("StoryGatePosts"));
				auto* Negative = MakePart(Frame,FVector::ZeroVector,FVector::OneVector,TEXT("StoryGateLeaf"));
				auto* Positive = MakePart(Frame,FVector::ZeroVector,FVector::OneVector,TEXT("StoryGateLeaf"));
				TWTrain::BuildBreachGate(Frame,Negative,Positive);
				Train.GateNegative = Negative;
				Train.GatePositive = Positive;
				Train.GateOffset = At.X - Prop.Pos.X;
				EngineRoot = NewObject<USceneComponent>(this);
				EngineRoot->SetupAttachment(Root);
				EngineRoot->SetRelativeLocation(Prop.Pos + FVector(EnginePivotX,0,0));
				EngineRoot->RegisterComponent();
				Train.EngineBody = EngineRoot;
				EngineMesh = MakePart(EngineRoot,HullOrigin-FVector(EnginePivotX,0,0),Scale,TEXT("StoryLocomotiveHull"));
				for (const int32 Index : Train.Hull)
				{
					const FVector Position = Props[Index].Pos;
					Train.HullLocalX.Add(Position.X - Prop.Pos.X);
					const FIntPoint Cell = WorldToCell(GetActorLocation()+Position);
					if (StoryTrainCells.Contains(Cell)) Train.WreckCells.Add(Cell);
				}
			}
			if (bExitTunnel && Mouth+530.f+(Train.bEngine ? 1200.f : 480.f) < RailEnd-20.f)
				Train.DepartureStop = Mouth+530.f;
			TWTrain::BuildExterior(Exterior,true,true,Train.bEngine,Cutaway,EngineMesh);
			if (bBuried && Train.bEngine)
			{
				const float Available = FMath::Max(0.f,RailEnd-812.f*Scale.X-120.f);
				const float RunUp = bExitTunnel ? Available : FMath::Min(Available,820.f);
				Train.Motion = EPlatformMotion::Waiting;
				MovePlatformTrain(Train,RunUp);
			}
			// Each car keeps its own open leaf. The departure cue operates the last car.
			auto* Leaf = NewObject<UProceduralMeshComponent>(this);
			Leaf->ComponentTags.Add(TEXT("StoryCoachSlidingLeaf"));
			Leaf->SetupAttachment(CarRoot);
			Leaf->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Leaf->SetRelativeScale3D(Scale);
			CoachDoorClosedAt = FVector(0,77*Scale.Y,147*Scale.Z);
			CoachDoorTravel = 103.f*Scale.X;
			Leaf->SetRelativeLocation(CoachDoorClosedAt + FVector(CoachDoorTravel,0,0));
			Leaf->RegisterComponent();
			TWTrain::BuildPlatformDoor(Leaf,true);
			CoachDoor = Leaf;
			Train.Door = Leaf;
			if (Train.bEngine)
			{
				auto* CabLeaf = NewObject<UProceduralMeshComponent>(this);
				CabLeaf->SetupAttachment(EngineRoot);
				CabLeaf->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				CabLeaf->SetRelativeScale3D(Scale*FVector(.44f,1.f,.98f));
				CabLeaf->RegisterComponent();
				TWTrain::BuildPlatformDoor(CabLeaf,false);
				Train.CabDoor=CabLeaf;
			}
			SetPlatformTrainDoors(Train,Train.Motion==EPlatformMotion::Waiting ? 0.f : 1.f);
			auto TrainLight = [&](FVector Offset, FLinearColor Color, float Radius, float Intensity, bool bCab = false)
			{
				auto* Lamp = NewObject<UPointLightComponent>(this);
				Lamp->SetupAttachment(bCab ? EngineRoot : CarRoot);
				Lamp->SetRelativeLocation(Offset*Scale - FVector(bCab && EngineMesh ? EnginePivotX : 0.f,0,0));
				Lamp->SetLightColor(Color);
				Lamp->SetIntensityUnits(ELightUnits::Candelas);
				Lamp->SetIntensity(Intensity);
				Lamp->SetAttenuationRadius(Radius);
				Lamp->SetCastShadows(false);
				Lamp->RegisterComponent();
				return Lamp;
			};
			for (float X : {-207.f,207.f})
			{
				// Interior-only practicals; exterior boarding lighting remains independent.
				auto* Lamp=TrainLight(FVector(X,-34,TWTrain::CoachFloorZ+178.f)/Scale,
					FLinearColor(1.f,.82f,.62f),460.f,9.f);
				Lamp->SetSourceRadius(12.f);
				Lamp->ComponentTags.Add(TEXT("StoryCoachInteriorLight"));
				Lamp->SetVisibility(false);
				Train.InteriorLights.Add(Lamp);
			}
			// The lamp at the final berth sits close to Sofia's white hood and gold mask.
			const bool bFinalBoarding = Train.DepartureStop>0.f && !bBuried;
			const float BoardingLight = bFinalBoarding ? 7.f : (Train.bEngine ? 32.f : 14.f);
			TrainLight(FVector(-72,123,197),FLinearColor(1.f,.76f,.48f),490,BoardingLight);
			if (bFinalBoarding)
				TrainLight(FVector(52,170,174),FLinearColor(.85f,.88f,1.f),260,4.f);
			if (Train.bEngine)
			{
				TrainLight(FVector(-TWTrain::CoachCenterX+16,0,206),FLinearColor(1.f,.85f,.65f),550,46,true);
				// Both cab lights travel with the service door.
				TrainLight(FVector(-397-TWTrain::CoachCenterX,140,201),FLinearColor(1.f,.82f,.62f),420,14,true);
				TrainLight(FVector(-452-TWTrain::CoachCenterX,96,60),FLinearColor(1.f,.74f,.50f),170,2,true);
			}
			continue;
		}
		if (Prop.Type == PropEvacCoach)
		{
			CoachDoorTravel = 100.f;
			CoachDoorClosedAt = Prop.Pos + FVector(0,73,142);
			UProceduralMeshComponent* Leaf = NewObject<UProceduralMeshComponent>(this);
			Leaf->SetupAttachment(Root);
			Leaf->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Leaf->SetRelativeLocation(CoachDoorClosedAt + FVector(100,0,0));
			Leaf->RegisterComponent();
			FTWMeshBuilder Panel;
			Panel.AddBox(FVector::ZeroVector,FVector(48,3,66),FLinearColor(.24f,.28f,.22f));
			Panel.AddBox(FVector(0,4,-11),FVector(48,1,5),FLinearColor(.65f,.62f,.48f));
			Panel.AddBox(FVector(-34,6,6),FVector(2,2,13),FLinearColor(.14f,.12f,.10f));
			Panel.ApplyToSection(Leaf,0,false,MiscMaterial ? MiscMaterial.Get() : FTWMeshBuilder::GetVertexColorMaterial());
			CoachDoor = Leaf;
			continue;
		}
		if (Prop.Type != PropDoorway)
		{
			continue;
		}
		const FIntPoint Cell = WorldToCell(GetActorLocation() + Prop.Pos);
		FStoryDoor& Door = StoryDoors.Add(Cell);
		Door.Yaw = Prop.Yaw;
		UProceduralMeshComponent* Leaf = NewObject<UProceduralMeshComponent>(this);
		Leaf->SetupAttachment(Root);
		Leaf->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Leaf->SetRelativeLocation(Prop.Pos + FRotator(0.f, Prop.Yaw + 90.f, 0.f).Vector() * 75.f);
		Leaf->SetRelativeRotation(FRotator(0.f, Door.Yaw + StoryDoorOpenAngle, 0.f));
		Leaf->RegisterComponent();
		Door.Leaf = Leaf;

		FTWMeshBuilder Wood, Iron;
		Wood.SetBakeLighting(!bTextured);
		Wood.SetWorldUV(bTextured, 150.f);
		Iron.SetBakeLighting(MiscMaterial == nullptr);
		const FLinearColor Timber(0.53f, 0.36f, 0.23f);
		const FLinearColor Fasteners(0.22f, 0.20f, 0.17f);
		for (int32 Board = 0; Board < 6; ++Board)
		{
			const float Y = -12.5f - Board * 25.f;
			Wood.AddBox(FVector(0, Y, 108), FVector(3.1, 12.48, 104), Timber * (0.83f + 0.06f * (Board % 4)));
		}
		for (float X : {-4.f, 4.f})
		{
			for (float Z : {46.f, 169.f})
			{
				Iron.AddBox(FVector(X, -69, Z), FVector(1.1, 65, 3), Fasteners);
				for (float Y : {-21.f, -66.f, -115.f})
					Iron.AddBox(FVector(X * 1.4f, Y, Z), FVector(.6, 1.6, 1.6), Fasteners * 1.25f);
			}
			Iron.AddBox(FVector(X, -130, 110), FVector(1.3, 5.5, 13), Fasteners);
			const float HandleX = X * 2.55f;
			for (float Z : {103.f, 118.f})
				Iron.AddPrism(FVector(X, -130, Z), FVector(HandleX, -130, Z), 1.7f, 1.7f, 8, Fasteners * 1.6f);
			Iron.AddPrism(FVector(HandleX, -130, 102), FVector(HandleX, -130, 119), 1.7f, 1.7f, 8, Fasteners * 1.6f);
		}
		Wood.ApplyToSection(Leaf, 0, false, bTextured ? WoodMaterial.Get() : FTWMeshBuilder::GetVertexColorMaterial());
		Iron.ApplyToSection(Leaf, 1, false, MiscMaterial ? MiscMaterial.Get() : FTWMeshBuilder::GetVertexColorMaterial());
	}
}

USceneComponent* ATWDigGrid::GetStoryTrainBody(const FIntPoint& Berth) const
{
	const FPlatformTrain* Train=PlatformTrains.Find(Berth);
	return Train ? Train->Body.Get() : nullptr;
}

bool ATWDigGrid::SetStoryTrainInterior(const FIntPoint& Berth, bool bInside)
{
	FPlatformTrain* Train=PlatformTrains.Find(Berth);
	if (!Train || !Train->Cutaway.IsValid() || !Train->Door.IsValid()) return false;
	Train->bInteriorView=bInside;
	UpdateCoachForeground(bInside ? Train->Body.Get() : nullptr);
	Train->Cutaway->SetVisibility(!bInside);
	Train->Door->SetVisibility(!bInside);
	if (Train->TunnelCover.IsValid()) Train->TunnelCover->SetVisibility(!bInside);
	for (const auto& Lamp : Train->InteriorLights)
		if (Lamp.IsValid()) Lamp->SetVisibility(bInside);
	return true;
}

void ATWDigGrid::UpdateCoachForeground(const USceneComponent* Body)
{
	FIntRect Next(0,0,0,0);
	if (Body)
	{
		const FVector Center=Body->GetComponentLocation();
		Next=FIntRect(WorldToCell(Center+FVector(-600,105,0)),
			WorldToCell(Center+FVector(600,900,0))+FIntPoint(1,1));
	}
	if (Next==CoachForegroundCells) return;
	// A full-height neighbour at the edge needs its return face rebuilt too.
	for (const FIntRect& Rect : {CoachForegroundCells,Next})
	{
		if (Rect.IsEmpty()) continue;
		for (int32 Y=Rect.Min.Y-1;Y<=Rect.Max.Y;++Y)
			for (int32 X=Rect.Min.X-1;X<=Rect.Max.X;++X)
				if (IsInside(FIntPoint(X,Y))) DirtyChunks.Add(ChunkIndexOf(FIntPoint(X,Y)));
	}
	CoachForegroundCells=Next;
}

bool ATWDigGrid::GetStoryTrainDoor(const FIntPoint& Berth, FVector& OutWorld, int32 DoorIndex) const
{
	const FPlatformTrain* Train=PlatformTrains.Find(Berth);
	if (!Train || !Train->Body.IsValid() || (DoorIndex!=0 && !(DoorIndex==1 && Train->bEngine))) return false;
	const FVector Door(DoorIndex==1 ? -430.f-TWTrain::CoachCenterX : 0.f, 74.f, 66.f);
	const bool bSplitCab = DoorIndex == 1 && Train->EngineBody.IsValid();
	const USceneComponent* Body = bSplitCab ? Train->EngineBody.Get() : Train->Body.Get();
	OutWorld=Body->GetComponentTransform().TransformPosition(Door*TWTrain::StoryScale-FVector(bSplitCab ? EnginePivotX : 0.f,0,0));
	return true;
}

bool ATWDigGrid::StartStoryTrainArrival(const FIntPoint& Berth)
{
	FPlatformTrain* Train=PlatformTrains.Find(Berth);
	if (!Train || Train->Motion!=EPlatformMotion::Waiting || !Train->Body.IsValid()) return false;
	Train->Motion=EPlatformMotion::Arriving;
	UE_LOG(LogTemp,Log,TEXT("TWTrain arriving berth=%s offset=%.0f"),*Berth.ToString(),Train->Offset);
	return true;
}

bool ATWDigGrid::IsStoryTrainStopped(const FIntPoint& Berth) const
{
	const FPlatformTrain* Train=PlatformTrains.Find(Berth);
	return Train && Train->Motion==EPlatformMotion::Stopped;
}

bool ATWDigGrid::StartStoryTrainDeparture(const FIntPoint& Berth)
{
	FPlatformTrain* Train=PlatformTrains.Find(Berth);
	if (!Train || Train->Motion!=EPlatformMotion::Stopped || Train->DepartureStop<=0 || !Train->Body.IsValid()) return false;
	Train->Motion=EPlatformMotion::Closing;
	if (Train->Door==CoachDoor) bCoachClosing=false;
	Train->Speed=0;
	Train->GateRunSeconds=0.;
	UE_LOG(LogTemp,Log,TEXT("TWTrain closing berth=%s offset=%.0f to=%.0f"),*Berth.ToString(),Train->Offset,Train->DepartureStop);
	return true;
}

bool ATWDigGrid::HasStoryTrainDeparted(const FIntPoint& Berth) const
{
	const FPlatformTrain* Train=PlatformTrains.Find(Berth);
	return Train && Train->Motion==EPlatformMotion::Departed;
}

void ATWDigGrid::MovePlatformTrain(FPlatformTrain& Train, float Offset)
{
	const float Delta = Offset-Train.Offset;
	const float Left = -281.f*TWTrain::StoryScale.X;
	const float Right = (Train.bEngine ? 812.f : 308.f)*TWTrain::StoryScale.X;
	if (Train.GateNegative.IsValid() && Train.GatePositive.IsValid())
	{
		const float Opening = FMath::Clamp((Offset-GateContactOffset(Train.GateOffset))/GateSwingTravel,0.f,1.f);
		if (Opening > Train.GateOpening)
		{
			if (Train.GateOpening == 0.f)
				UE_LOG(LogTemp,Log,TEXT("TWTrain gate contact speed=%.1f cm/s time=%.3f s"),Train.Speed,Train.GateRunSeconds);
			TWTrain::PoseBreachGate(Train.GateNegative.Get(),Train.GatePositive.Get(),Opening);
			Train.GateOpening = Opening;
		}
	}
	if (Train.EngineBody.IsValid())
	{
		PoseStoryWreck(Train,Offset);
		return;
	}
	const FIntPoint Base=WorldToCell(GetActorLocation()+Train.BerthPosition);
	auto UpdateCells = [&](float X, bool bAdd)
	{
		const int32 First=FMath::CeilToInt((X+Left)/CellSize), Last=FMath::FloorToInt((X+Right)/CellSize);
		for (int32 I=First; I<=Last; ++I)
		{
			const FIntPoint Cell(Base.X+I,Base.Y);
			if (bAdd) StoryTrainCells.Add(Cell); else StoryTrainCells.Remove(Cell);
		}
	};
	UpdateCells(Train.Offset,false);
	UpdateCells(Offset,true);
	Train.Offset=Offset;
	Train.Body->SetRelativeLocation(Train.BerthPosition+FVector(Offset,0,0));
	if (Train.bInteriorView) UpdateCoachForeground(Train.Body.Get());
	for (int32 Index : Train.Hull)
	{
		FTWProp& Hull=Props[Index];
		const FIntPoint Old=WorldToCell(GetActorLocation()+Hull.Pos);
		Hull.Pos.X+=Delta;
		const FIntPoint New=WorldToCell(GetActorLocation()+Hull.Pos);
		if (Old!=New)
		{
			PropsByCell.RemoveSingle(ToIndex(Old),Index);
			PropsByCell.Add(ToIndex(New),Index);
		}
	}
}

void ATWDigGrid::PoseStoryWreck(FPlatformTrain& Train, float Offset)
{
	// Give the gate time to clear the locomotive before the bogies slide off the rails.
	const float WreckStart = GateContactOffset(Train.GateOffset) + 540.f;
	const float WreckEnd = Train.DepartureStop;
	const float T = FMath::SmoothStep(WreckStart,FMath::Max(WreckStart+1.f,WreckEnd),Offset);
	const float Bounce = 13.f*FMath::Sin(T*2.f*PI)*(1.f-T);
	const FVector Base = Train.BerthPosition + FVector(Offset,0,0);
	Train.Body->SetRelativeLocationAndRotation(Base+FVector(-12.f*T,158.f*T,12.f*T+Bounce),
		FRotator(-1.5f*T,15.f*T,9.f*T));
	Train.EngineBody->SetRelativeLocationAndRotation(Base+FVector(EnginePivotX,-172.f*T,18.f*T-Bounce),
		FRotator(3.f*T,-17.f*T,-12.f*T));
	if (Train.bInteriorView) UpdateCoachForeground(Train.Body.Get());

	for (const FIntPoint& Cell : Train.WreckCells) StoryTrainCells.Remove(Cell);
	Train.WreckCells.Reset();
	for (int32 Part = 0; Part < Train.Hull.Num(); ++Part)
	{
		const int32 Index = Train.Hull[Part];
		FTWProp& Hull = Props[Index];
		const FIntPoint Old = WorldToCell(GetActorLocation()+Hull.Pos);
		const float X = Train.HullLocalX[Part];
		const bool bEngine = X >= CoachCouplerX;
		const USceneComponent* Body = bEngine ? Train.EngineBody.Get() : Train.Body.Get();
		const FVector World = Body->GetComponentTransform().TransformPositionNoScale(FVector(X-(bEngine ? EnginePivotX : 0.f),0,0));
		Hull.Pos = World-GetActorLocation();
		Hull.Yaw = Body->GetComponentRotation().Yaw;
		const FIntPoint Cell = WorldToCell(World);
		Train.WreckCells.Add(Cell);
		StoryTrainCells.Add(Cell);
		if (Old!=Cell)
		{
			PropsByCell.RemoveSingle(ToIndex(Old),Index);
			PropsByCell.Add(ToIndex(Cell),Index);
		}
	}
	if (Train.Offset < WreckStart && Offset >= WreckStart)
	{
		if (auto* GM = GetWorld()->GetAuthGameMode<ATWGameMode>())
		{
			const FVector Rail = GetActorLocation()+Base+FVector(680,0,16);
			GM->PlaySfx(TEXT("S_AmbCreak1"),Rail,.92f,-.08f);
			GM->PlaySfx(TEXT("S_Debris0"),Rail,.72f,.06f);
			GM->AddEffect(ETWFx::Dust,Rail,210.f,2.4f);
			GM->AddEffect(ETWFx::Smoke,Rail+FVector(210,0,40),220.f,4.2f);
		}
	}
	Train.Offset = Offset;
}

void ATWDigGrid::SetPlatformTrainDoors(FPlatformTrain& Train, float Opening)
{
	Train.Opening=FMath::Clamp(Opening,0.f,1.f);
	const float Slide=FMath::SmoothStep(0.f,1.f,Train.Opening);
	if (Train.Door.IsValid()) Train.Door->SetRelativeLocation(FVector(Slide*103,77,147)*TWTrain::StoryScale);
	if (Train.CabDoor.IsValid()) Train.CabDoor->SetRelativeLocation(
		FVector(-430.f-TWTrain::CoachCenterX+Slide*51,77,143)*TWTrain::StoryScale - FVector(Train.EngineBody.IsValid() ? EnginePivotX : 0.f,0,0));
}

void ATWDigGrid::TickPlatformTrains(float DeltaSeconds)
{
	for (auto& Pair : PlatformTrains)
	{
		FPlatformTrain& Train=Pair.Value;
		if (Train.Motion==EPlatformMotion::Opening || Train.Motion==EPlatformMotion::Closing)
		{
			const bool bOpening=Train.Motion==EPlatformMotion::Opening;
			SetPlatformTrainDoors(Train,Train.Opening+(bOpening ? DeltaSeconds : -DeltaSeconds));
			if (bOpening && Train.Opening==1.f)
			{
				Train.Motion=EPlatformMotion::Stopped;
				UE_LOG(LogTemp,Log,TEXT("TWTrain stopped berth=%s doors=open"),*Pair.Key.ToString());
			}
			else if (!bOpening && Train.Opening==0.f)
			{
				Train.Motion=EPlatformMotion::Leaving;
				if (auto* GM=GetWorld()->GetAuthGameMode<ATWGameMode>())
					GM->PlaySfx(TEXT("S_TrainWhistle"),Train.Body->GetComponentLocation()+FVector(80,0,180),.59f,.025f);
				UE_LOG(LogTemp,Log,TEXT("TWTrain leaving berth=%s doors=closed"),*Pair.Key.ToString());
			}
			continue;
		}
		const bool bArrival=Train.Motion==EPlatformMotion::Arriving;
		if ((!bArrival && Train.Motion!=EPlatformMotion::Leaving) || !Train.Body.IsValid()) continue;
		const float Goal=bArrival ? 0.f : Train.DepartureStop;
		const float Remaining=FMath::Abs(Goal-Train.Offset);
		float NextOffset;
		if (!bArrival && Train.GateNegative.IsValid() && Train.GatePositive.IsValid())
		{
			Train.GateRunSeconds += DeltaSeconds;
			NextOffset=GateRunPosition(Train.GateRunSeconds,GateContactOffset(Train.GateOffset),Goal,Train.Speed);
		}
		else
		{
			Train.Speed=bArrival ? FMath::Min(320.f,TWTrain::ApproachSpeed(Remaining)) : FMath::Min(230.f,Train.Speed+160.f*DeltaSeconds);
			const float Travel=FMath::Min(Remaining,Train.Speed*DeltaSeconds);
			NextOffset=Travel>=Remaining ? Goal : Train.Offset+(bArrival ? -Travel : Travel);
		}
		MovePlatformTrain(Train,NextOffset);
		Train.ChugTimer-=DeltaSeconds;
		if (Train.Speed>30.f && Train.ChugTimer<=0.f)
		{
			Train.ChugTimer=FMath::Clamp(120.f/Train.Speed,.12f,.8f);
			const FVector Sound=Train.Body->GetComponentLocation()+FVector(Train.bEngine ? 750.f : 180.f,0,58);
			if (auto* GM=GetWorld()->GetAuthGameMode<ATWGameMode>())
				GM->PlaySfx(TEXT("S_TrainChug"),Sound,.54f,.06f);
		}
		if (NextOffset==Goal)
		{
			Train.Speed=0.f;
			Train.Motion=bArrival ? EPlatformMotion::Opening : EPlatformMotion::Departed;
			if (Train.EngineBody.IsValid()) SetPlatformTrainDoors(Train,1.f);
			if (bArrival)
			{
				if (auto* GM=GetWorld()->GetAuthGameMode<ATWGameMode>())
					GM->PlaySfx(TEXT("S_GasHiss"),Train.Body->GetComponentLocation()+FVector(120,0,40),.7f,.06f);
			}
			UE_LOG(LogTemp,Log,TEXT("TWTrain %s berth=%s offset=%.0f"),bArrival ? TEXT("opening") : TEXT("departed"),*Pair.Key.ToString(),Train.Offset);
		}
	}
}

void ATWDigGrid::TickStoryDoors(float DeltaSeconds)
{
	if (bCoachClosing && CoachDoorOpen > 0.f && CoachDoor.IsValid())
	{
		CoachDoorOpen = FMath::Max(0.f, CoachDoorOpen - DeltaSeconds);
		CoachDoor->SetRelativeLocation(CoachDoorClosedAt + FVector(CoachDoorTravel*FMath::SmoothStep(0.f,1.f,CoachDoorOpen),0,0));
	}
	for (auto& [Cell, Door] : StoryDoors)
	{
		const float Target = Door.bOpen ? 1.f : 0.f;
		if (UProceduralMeshComponent* Leaf = Door.Leaf.Get(); Leaf && Door.Swing != Target)
		{
			Door.Swing = FMath::FInterpConstantTo(Door.Swing, Target, DeltaSeconds, 2.8f);
			Leaf->SetRelativeRotation(FRotator(0.f, Door.Yaw + FMath::SmoothStep(0.f, 1.f, Door.Swing) * StoryDoorOpenAngle, 0.f));
			if (Door.Swing == 0.f)
			{
				if (ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>())
				{
					GM->PlaySfx(TEXT("S_LidThud"), CellToWorld(Cell) + FVector(0, 0, 95), .42f, .045f);
				}
			}
		}
	}
}

bool ATWDigGrid::IsStoryDoorConcealed(const FIntPoint& Cell) const
{
	// The scripted soldiers' entrance puts a facade around the room and hides the interior.
	return IsUnderStoryRoof(Cell) || IsUnderStoryRoof(Cell + FIntPoint(1, 0))
		|| IsUnderStoryRoof(Cell - FIntPoint(1, 0)) || IsUnderStoryRoof(Cell + FIntPoint(0, 1))
		|| IsUnderStoryRoof(Cell - FIntPoint(0, 1));
}

bool ATWDigGrid::IsStoryDoorOpen(const FIntPoint& Cell) const
{
	const FStoryDoor* Door = StoryDoors.Find(Cell);
	return !Door || (Door->bOpen && FMath::SmoothStep(0.f, 1.f, Door->Swing) * StoryDoorOpenAngle >= StoryDoorPassAngle);
}

bool ATWDigGrid::TraceStoryDoor(const FVector& Origin, const FVector& Direction, FIntPoint& OutCell) const
{
	if (StoryDoors.IsEmpty() || Direction.Z >= -0.01f)
	{
		return false;
	}
	const float BaseZ = GetActorLocation().Z;
	const FVector End = Origin + Direction * ((BaseZ - Origin.Z) / Direction.Z);
	float Best = 1.f;
	for (const auto& [Cell, Door] : StoryDoors)
	{
		const UProceduralMeshComponent* Leaf = Door.Leaf.Get();
		if (!Leaf || !Leaf->IsVisible())
		{
			continue;
		}
		const FTransform& Transform = Leaf->GetComponentTransform();
		FVector HitPoint, Normal;
		float T = 0.f;
		if (!FMath::LineExtentBoxIntersection(FBox(FVector(-11, -153, 3), FVector(11, 3, 215)),
			Transform.InverseTransformPosition(Origin), Transform.InverseTransformPosition(End),
			FVector(7, 5, 5), HitPoint, Normal, T) || T >= Best)
		{
			continue;
		}
		// Account for the cutaway height when picking a visible leaf beyond an interior wall.
		const FVector Hit = Transform.TransformPosition(HitPoint);
		bool bOccluded = false;
		for (FVector P = Hit - Direction * 12.f; P.Z < BaseZ + WallHeight + 90.f && P.Z < Origin.Z; P -= Direction * 18.f)
		{
			const FIntPoint At = WorldToCell(P);
			const float WallTop = KindAt(At) == PkCut ? CitadelCutWallHeight : WallHeight;
			if ((IsInside(At) && IsSolid(At) && P.Z < BaseZ + WallTop) || IsUnderStoryRoof(At))
			{
				bOccluded = true;
				break;
			}
		}
		if (!bOccluded)
		{
			Best = T;
			OutCell = Cell;
		}
	}
	return Best < 1.f;
}

bool ATWDigGrid::CanReachStoryDoor(const FIntPoint& Cell, const FVector& From) const
{
	const FVector Center = CellToWorld(Cell);
	return StoryDoors.Contains(Cell) && FVector::DistSquared2D(From, Center) <= FMath::Square(StoryDoorUseRange)
		&& HasLineOfSight(From, Center);
}

void ATWDigGrid::OpenStoryDoor(const FIntPoint& Cell)
{
	FStoryDoor* Door = StoryDoors.Find(Cell);
	if (Door && !Door->bOpen)
	{
		Door->bOpen = true;
		if (ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>())
		{
			GM->PlaySfx(TEXT("S_LidCreak"), CellToWorld(Cell) + FVector(0, 0, 95), .52f, .035f);
		}
	}
}

bool ATWDigGrid::ToggleStoryDoor(const FIntPoint& Cell)
{
	FStoryDoor* Door = StoryDoors.Find(Cell);
	if (!Door)
	{
		return false;
	}
	if (!Door->bOpen)
	{
		OpenStoryDoor(Cell);
		return true;
	}
	if (ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>())
	{
		const FVector Center = CellToWorld(Cell);
		const FVector Side = FRotator(0.f, Door->Yaw + 90.f, 0.f).Vector();
		const FVector Hinge = Center + Side * 75.f;
		const FVector Forward = FRotator(0.f, Door->Yaw, 0.f).Vector();
		const auto InSwing = [&](const ATWUnit* Unit)
		{
			if (!Unit || !Unit->IsAlive())
			{
				return false;
			}
			const FVector Offset = Unit->GetActorLocation() - Hinge;
			const float Ahead = FVector::DotProduct(Offset, Forward);
			const float Lateral = FVector::DotProduct(Offset, Side);
			const float Extent = StoryDoorPlayerWidth + 150.f;
			return Offset.SizeSquared2D() <= FMath::Square(Extent)
				&& Ahead >= -StoryDoorPlayerWidth && Lateral <= StoryDoorPlayerWidth;
		};
		if (GM->GetUnits().ContainsByPredicate(InSwing))
		{
			return false;
		}
		Door->bOpen = false;
	}
	return !Door->bOpen;
}

bool ATWDigGrid::WaitForStoryDoor(const FVector& From, const FVector& To)
{
	if (StoryDoors.IsEmpty())
	{
		return false;
	}
	const FIntPoint Start = WorldToCell(From);
	const int32 Steps = FMath::CeilToInt(FVector::Dist2D(From, To) / (CellSize * .4f));
	for (int32 Step = 1; Step <= Steps; ++Step)
	{
		const FIntPoint Cell = WorldToCell(FMath::Lerp(From, To, static_cast<float>(Step) / Steps));
		if (Cell != Start && !IsStoryDoorOpen(Cell) && FVector::DistSquared2D(From, CellToWorld(Cell)) < FMath::Square(StoryDoorApproachRange))
		{
			OpenStoryDoor(Cell);
			return true;
		}
	}
	return false;
}

void ATWDigGrid::SetFogTexture(UTexture* Fog)
{
	const float Inv = 1.f / FMath::Max(1.f, FMath::Max(Width, Height) * CellSize);
	for (UMaterialInstanceDynamic* MID : FogMIDs)
	{
		if (MID)
		{
			MID->SetTextureParameterValue(TEXT("FogTex"), Fog);
			MID->SetScalarParameterValue(TEXT("FogInvSize"), Inv);
		}
	}
}

void ATWDigGrid::SetChunkExplored(int32 ChunkIndex, bool bExplored)
{
	if (Chunks.IsValidIndex(ChunkIndex) && Chunks[ChunkIndex] && Chunks[ChunkIndex]->IsVisible() != bExplored)
	{
		Chunks[ChunkIndex]->SetVisibility(bExplored);
		for (const TPair<FIntPoint, FStoryDoor>& Item : StoryDoors)
		{
			if (Item.Value.Leaf.IsValid() && ChunkIndexOf(Item.Key) == ChunkIndex)
			{
				Item.Value.Leaf->SetVisibility(bExplored && !IsStoryDoorConcealed(Item.Key));
			}
		}
	}
}

bool ATWDigGrid::PointAtCover(const FVector& Floor, FVector& Facing) const
{
	const FIntPoint Cell = WorldToCell(Floor);
	if (!IsOpen(Cell)) return false;
	float Best = 65.f;
	bool bFound = false;
	for (const FIntPoint Side : {FIntPoint(1,0), FIntPoint(-1,0), FIntPoint(0,1), FIntPoint(0,-1)})
	{
		if (!IsSolid(Cell + Side)) continue;
		const FVector Normal(Side.X, Side.Y, 0);
		const float Gap = CellSize*.5f - FVector::DotProduct(Floor-CellToWorld(Cell),Normal);
		if (Gap < Best)
		{
			Best = Gap;
			Facing = Normal;
			bFound = true;
		}
	}
	for (int32 Y=-1; Y<=1; ++Y) for (int32 X=-1; X<=1; ++X)
	{
		const FIntPoint Neighbour = Cell + FIntPoint(X,Y);
		if (!IsInside(Neighbour)) continue;
		for (auto It=PropsByCell.CreateConstKeyIterator(ToIndex(Neighbour)); It; ++It)
		{
			const FTWProp& Prop = Props[It.Value()];
			if (Prop.Cover >= .95f || Prop.Type == PropWire) continue;
			FVector A,B;
			float Radius;
			if (!PropCapsule(Prop,A,B,Radius)) continue;
			const FVector Delta = (FMath::ClosestPointOnSegment(Floor,A,B)-Floor) * FVector(1,1,0);
			const float Gap = Delta.Size2D()-Radius;
			if (Gap >= Best) continue;
			Best = Gap;
			if (Delta.Size2D() > 4.f) Facing = Delta.GetSafeNormal2D();
			else if (Prop.Type == PropSandbags)
			{
				const FVector Normal = FRotator(0,Prop.Yaw,0).Vector();
				Facing = FVector::DotProduct(Normal,Facing) < 0 ? -Normal : Normal;
			}
			bFound = true;
		}
	}
	return bFound;
}

ATWDigGrid::EFurnitureApproach ATWDigGrid::FindFurnitureApproach(const FVector& Click, const FVector& Direction, FVector& OutSpot) const
{
	const FIntPoint Cell = WorldToCell(Click);
	bool bOnFurniture = false;
	for (int32 Y = Cell.Y-1; Y <= Cell.Y+1 && !bOnFurniture; ++Y)
	for (int32 X = Cell.X-1; X <= Cell.X+1 && !bOnFurniture; ++X)
	{
		if (!IsInside({X,Y})) continue;
		for (auto It = PropsByCell.CreateConstKeyIterator(ToIndex({X,Y})); It; ++It)
		{
			const uint8 Type = Props[It.Value()].Type;
			if (Type == PropTable || Type == PropStool || Type == PropChair || Type == PropBench ||
				Type == PropDormCot || Type == PropBed || Type == PropChest)
			{
				if (PropDistance(It.Value(), Click) < 30.f) { bOnFurniture = true; break; }
			}
		}
	}
	if (!bOnFurniture) return EFurnitureApproach::NoFurniture;

	TArray<FVector, TInlineAllocator<8>> Seated;
	if (const ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>())
		for (const ATWUnit* Unit : GM->GetUnits())
			if (IsValid(Unit) && Unit->IsStorySeated() && FVector::DistSquared2D(Unit->GetActorLocation(), Click) < FMath::Square(250.f))
				Seated.Add(Unit->GetActorLocation());

	// Work outward from the exact click. For equally close points try the
	// approaching side first, so a bench doesn't send Ivan behind the table.
	const FVector TowardPlayer = -Direction.GetSafeNormal2D();
	for (int32 Radius = 14; Radius <= 182; Radius += 14)
	for (int32 I = 0; I < 16; ++I)
	{
		const float Angle = ((I+1)/2) * (I%2 ? 22.5f : -22.5f);
		const FVector P = Click + TowardPlayer.RotateAngleAxis(Angle, FVector::UpVector) * Radius;
		if (!IsOpen(WorldToCell(P)) || !HasLineOfSightCells(Cell, WorldToCell(P)) ||
			!PropPushOut(P, 30.f).IsNearlyZero(0.5f) || !WallPushOut(P, 61.f).IsNearlyZero(0.5f)) continue;
		if (Seated.ContainsByPredicate([&](const FVector& Seat) { return FVector::DistSquared2D(Seat, P) < FMath::Square(62.f); })) continue;
		OutSpot = P;
		return EFurnitureApproach::Found;
	}
	return EFurnitureApproach::NoSpace;
}

void ATWDigGrid::CollectFormationSpots(const FVector& Center, const FVector& Dir, int32 N, TArray<FVector>& Out, TArray<bool>& OutCover, int32 Rows, bool bSeekCover) const
{
	Out.Reset();
	OutCover.Reset();
	FVector D = Dir.GetSafeNormal2D();
	if (D.IsNearlyZero())
	{
		D = FVector::ForwardVector;
	}
	if (IsStoryMap() && N == 1 && !bSeekCover)
	{
		FVector Approach;
		const EFurnitureApproach Result = FindFurnitureApproach(Center, D, Approach);
		if (Result == EFurnitureApproach::Found)
		{
			Out.Add(Approach);
			OutCover.Add(false);
		}
		if (Result != EFurnitureApproach::NoFurniture) return;
	}
	const FVector Side(-D.Y, D.X, 0.f);
	const FIntPoint C = WorldToCell(Center);
	const float MaxR = CellSize * (1.3f + 0.12f * N);   // плотнее к центру: не разбегаться по стенам
	auto Free = [&](const FVector& P)
	{
		if (!IsOpen(WorldToCell(P)))
		{
			return false;
		}
		for (const FVector& Q : Out)
		{
			if (FVector::DistSquared2D(P, Q) < 75.f * 75.f)
			{
				return false;
			}
		}
		return true;
	};
	struct FCand { FVector P; float Score; };
	TArray<FCand> Cands;
	const int32 R = FMath::CeilToInt(MaxR / CellSize);
	for (int32 DY = -R; bSeekCover && Rows <= 1 && DY <= R; ++DY)
	{
		for (int32 DX = -R; DX <= R; ++DX)
		{
			const FIntPoint Cell(C.X + DX, C.Y + DY);
			if (!IsInside(Cell))
			{
				continue;
			}
			// укрытия: встать позади (от стрелки)
			TArray<int32> Here;
			PropsByCell.MultiFind(ToIndex(Cell), Here);
			for (int32 PropIdx : Here)
			{
				const FTWProp& P = Props[PropIdx];
				if (P.Cover >= 0.95f || P.Type == PropWire)
				{
					continue;
				}
				FVector A, B;
				float Radius;
				if (!PropCapsule(P,A,B,Radius)) continue;
				// Stand clear of the actual long axis, even when aiming along the end of a barricade.
				const FVector Edge = FMath::ClosestPointOnSegment(Center,A,B);
				const FVector Base = Edge - D * (Radius + 38.f);
				const int32 K = P.Type == PropSandbags ? 1 : 0;
				for (int32 j = -K; j <= K; ++j)
				{
					const FVector S = Base + Side * ((P.Type == PropSandbags ? 65.f : 55.f) * j);
					const float Dist = FVector::Dist2D(S, Center);
					if (Dist < MaxR)
					{
						Cands.Add({ S, Dist * (1.f + 0.4f * P.Cover) });
					}
				}
			}
			// стена прямо впереди: прижаться к ней
			if (IsOpen(Cell))
			{
				const FVector CW = CellToWorld(Cell);
				const FIntPoint Ahead = WorldToCell(CW + D * CellSize * 0.8f);
				if (IsSolid(Ahead))
				{
					const FVector S = CW + D * (CellSize*.5f - 62.f)
						+ Side * FMath::Clamp(FVector::DotProduct(Center-CW,Side), -CellSize*.36, CellSize*.36);
					const float Dist = FVector::Dist2D(S, Center);
					if (Dist < CellSize * 1.2f)
					{
						Cands.Add({ S, Dist * 1.6f + 90.f });
					}
				}
			}
		}
	}
	if (Rows > 1)
	{
		Cands.Reset();   // заданный строй в несколько рядов важнее укрытий
	}
	Cands.Sort([](const FCand& A, const FCand& B) { return A.Score < B.Score; });
	for (const FCand& Cd : Cands)
	{
		if (Out.Num() >= N)
		{
			break;
		}
		if (Free(Cd.P) && PropPushOut(Cd.P,26.f).SizeSquared2D() < 9.f && WallPushOut(Cd.P,55.f).SizeSquared2D() < 16.f
			&& HasLineOfSightCells(C,WorldToCell(Cd.P)))
		{
			Out.Add(FVector(Cd.P.X, Cd.P.Y, 0.f));
			OutCover.Add(true);
		}
	}
	// остальные — шеренга поперёк стрелки, ряды назад
	// ширина шеренги: при 1 ряде — до 7, при нескольких — поровну (строй «коробкой», ряды через 110 см)
	const int32 PerRow = Rows <= 1 ? 7 : FMath::Max(1, FMath::DivideAndRoundUp(N, FMath::Clamp(Rows, 1, 4)));
	for (int32 k = 0; Out.Num() < N && k < 80; ++k)
	{
		const int32 Row = k / PerRow, Col = k % PerRow;
		const float Off = (Col % 2 ? 1.f : -1.f) * ((Col + 1) / 2) * 110.f;
		const FVector S = Center + Side * Off - D * (Row * 110.f);
		if (Free(S))
		{
			Out.Add(FVector(S.X, S.Y, 0.f));
			OutCover.Add(false);
		}
	}
	while (Out.Num() < N)
	{
		Out.Add(FVector(Center.X, Center.Y, 0.f));
		OutCover.Add(false);
	}
}

bool ATWDigGrid::CanBuildAt(const FIntPoint& Cell) const
{
	if (!IsInside(Cell) || Cells[ToIndex(Cell)] != ETWCell::Open || DistanceToSpecial(Cell) < 1.5f)
	{
		return false;
	}
	TArray<int32> Here;
	PropsByCell.MultiFind(ToIndex(Cell), Here);
	for (int32 PropIdx : Here)
	{
		const uint8 T = Props[PropIdx].Type;
		if (T == PropSandbags || T == PropWire || T == PropCrates || T == PropCart || T == PropLoot || T == PropSupply)
		{
			return false;
		}
	}
	return true;
}

bool ATWDigGrid::CanPlaceFootprint(const FVector& WorldPos, float Yaw, float HalfFwd, float HalfSide) const
{
	if (!CanBuildAt(WorldToCell(WorldPos)))
	{
		return false;
	}
	const FVector F = FRotator(0.f, Yaw, 0.f).Vector(), S = FRotator(0.f, Yaw + 90.f, 0.f).Vector();
	for (const float A : { -1.f, -0.5f, 0.f, 0.5f, 1.f })
	{
		for (const float B : { -1.f, 0.f, 1.f })
		{
			const FVector Pt = WorldPos + S * (A * HalfSide) + F * (B * HalfFwd);
			if (!IsOpen(WorldToCell(Pt)) || WallPushOut(Pt, 22.f).Size2D() > 6.f || PropPushOut(Pt, 6.f).Size2D() > 2.f)
			{
				return false;
			}
		}
	}
	return true;
}

bool ATWDigGrid::AddBuiltProp(const FVector& WorldPos, uint8 Type, float Yaw)
{
	const FIntPoint Cell = WorldToCell(WorldPos);
	if (!CanBuildAt(Cell))
	{
		return false;
	}
	FTWProp P;
	P.Pos = FVector(WorldPos.X, WorldPos.Y, 0.f) - GetActorLocation() * FVector(1, 1, 0);
	P.Type = Type;
	P.bBuilt = true;
	P.Yaw = Yaw;
	P.Radius = Type == PropSandbags ? 100.f : (Type == PropSupply ? 45.f : 60.f);
	P.Cover = Type == PropSandbags ? 0.3f : (Type == PropSupply ? 0.7f : 0.9f);
	P.Charges = Type == PropSupply ? 6 : 0;
	const int32 Index = Props.Add(P);
	PropsByCell.Add(ToIndex(Cell), Index);
	DirtyChunks.Add(ChunkIndexOf(Cell));
	return true;
}

FVector ATWDigGrid::PlaceReadingProp(const FIntPoint& Cell, const FString& Kind, int32 Tile)
{
	const FVector Center = CellToWorld(Cell);
	FTWProp Prop;
	Prop.Type = PropNotice;
	Prop.PageTile = Tile >= 0 && Tile < 64 ? Tile : INDEX_NONE;
	if (Kind == TEXT("slate")) Prop.Type = PropSlate;
	else if (Kind == TEXT("letter")) Prop.Type = PropLetter;
	else if (Kind == TEXT("ledger")) Prop.Type = PropLedger;
	else if (Kind == TEXT("tags")) Prop.Type = PropTags;
	else if (Kind == TEXT("tickets")) Prop.Type = PropTickets;

	// Keep the middle of the aisle clear. Prefer a wall with room for the reader in front.
	FVector At = Center;
	float Best = -FLT_MAX;
	for (const FIntPoint Side : { FIntPoint(0,1), FIntPoint(1,0), FIntPoint(0,-1), FIntPoint(-1,0) })
	{
		const FVector Normal(Side.X, Side.Y, 0);
		const FVector Candidate = Center + Normal * (CellSize * .34f);
		const float Overlap = PropPushOut(Candidate, 41.f).Size2D();
		const float Score = (IsSolid(Cell + Side) ? 15.f : 0.f) - Overlap * 3.f
			- PropPushOut(Candidate - Normal * 75.f, 26.f).Size2D();
		if (Score > Best)
		{
			Best = Score;
			At = Candidate;
			Prop.Yaw = (-Normal).Rotation().Yaw;
		}
	}
	Prop.Pos = At - GetActorLocation();
	// With an axial RTS view an upright board aligned to the grid disappears edge-on.
	// Turn the complete free-standing frame, including its readable faces and capsule.
	if (Prop.Type == PropNotice || Prop.Type == PropSlate)
		Prop.Yaw += 32.f;
	Prop.Radius = 28.f;
	PropsByCell.Add(ToIndex(Cell), Props.Add(Prop));
	DirtyChunks.Add(ChunkIndexOf(Cell));
	return At + FVector(0,0,Prop.Type == PropNotice || Prop.Type == PropSlate ? 132.f : 82.f);
}

void ATWDigGrid::AddReadingPage(const FTWProp& P, FTWMeshBuilder& Pages) const
{
	const FVector Fwd = FRotator(0,P.Yaw,0).Vector();
	const FVector Side(-Fwd.Y,Fwd.X,0);
	const FVector Up = FVector::UpVector;
	if (P.Type == PropNotice || P.Type == PropSlate)
	{
		for (const float Face : {-1.f,1.f})
			Pages.AddAtlasPage(P.Pos+Fwd*(Face*5.f)+Up*117.f,-Side*Face*27.f,-Up*29.f,Fwd*Face,P.PageTile);
	}
	else if (P.Type == PropLedger)
	{
		for (int32 I=0; I<2; ++I)
			Pages.AddAtlasPage(P.Pos+Side*(-12.f+24.f*I)+Up*79.6f,Side*11.5f,-Fwd*15.f,Up,P.PageTile,I*.5f,(I+1)*.5f);
	}
	else if (P.Type == PropLetter)
		Pages.AddAtlasPage(P.Pos-Fwd*2.f-Side*7.f+Up*76.6f,Side*11.f,-Fwd*14.f,Up,P.PageTile);
	else
		for (int32 I=0; I<6; ++I)
			Pages.AddAtlasPage(P.Pos+Fwd*(-7+14*(I%2))+Side*(-15+15*(I/2))+Up*82.8f,Side*6.f,-Fwd*5.f,Up,P.PageTile);
}

void ATWDigGrid::AddScorchAt(const FVector& WorldPos)
{
	const FIntPoint Cell = WorldToCell(WorldPos);
	if (!IsInside(Cell) || Cells[ToIndex(Cell)] != ETWCell::Open)
	{
		return;
	}
	TArray<int32> Here;
	PropsByCell.MultiFind(ToIndex(Cell), Here);
	for (int32 PropIdx : Here)
	{
		if (Props[PropIdx].Type == PropScorch && FVector::Dist2D(Props[PropIdx].Pos, WorldPos) < 90.f)
		{
			return;   // воронка уже есть
		}
	}
	FTWProp P;
	P.Pos = FVector(WorldPos.X, WorldPos.Y, 0.f) - GetActorLocation() * FVector(1, 1, 0);
	P.Type = PropScorch;
	P.Yaw = FMath::FRandRange(0.f, 360.f);
	P.Radius = 50.f;
	P.Cover = 1.f;
	const int32 Index = Props.Add(P);
	PropsByCell.Add(ToIndex(Cell), Index);
	DirtyChunks.Add(ChunkIndexOf(Cell));
}

bool ATWDigGrid::IsWireNear(const FVector& WorldPos, float Radius) const
{
	const FIntPoint C = WorldToCell(WorldPos);
	for (int32 DY = -1; DY <= 1; ++DY)
	{
		for (int32 DX = -1; DX <= 1; ++DX)
		{
			const FIntPoint N(C.X + DX, C.Y + DY);
			if (!IsInside(N))
			{
				continue;
			}
			TArray<int32> Here;
			PropsByCell.MultiFind(ToIndex(N), Here);
			for (int32 PropIdx : Here)
			{
				const FTWProp& P = Props[PropIdx];
				if (P.Type != PropWire)
				{
					continue;
				}
				// колючка тянется поперёк (вдоль Side) на ~70 см в обе стороны
				const FVector Side = FRotator(0.f, P.Yaw + 90.f, 0.f).Vector();
				const FVector V = (WorldPos - P.Pos) * FVector(1, 1, 0);
				const float Along = FVector::DotProduct(V, Side);
				const float Across = (V - Side * Along).Size();
				if (FMath::Abs(Along) < 75.f && Across < Radius * 0.6f)
				{
					return true;
				}
			}
		}
	}
	return false;
}

bool ATWDigGrid::PopExplosiveNear(const FVector& P, float Radius, FVector& OutPos)
{
	const FIntPoint C = WorldToCell(P);
	for (int32 DY = -1; DY <= 1; ++DY)
	{
		for (int32 DX = -1; DX <= 1; ++DX)
		{
			const FIntPoint N(C.X + DX, C.Y + DY);
			if (!IsInside(N))
			{
				continue;
			}
			TArray<int32> Here;
			PropsByCell.MultiFind(ToIndex(N), Here);
			for (int32 PropIdx : Here)
			{
				FTWProp& Prop = Props[PropIdx];
				if (Prop.Type == PropExplosiveBarrel && FVector::Dist2D(Prop.Pos, P) < Radius)
				{
					OutPos = Prop.Pos;
					Prop.Type = PropScorch;
					Prop.Cover = 1.f;
					DirtyChunks.Add(ChunkIndexOf(N));
					return true;
				}
			}
		}
	}
	return false;
}


// цитадель — дома с крышами, комнаты в разрезе, мебель с сиденьями, уличная утварь, свет


namespace
{
	FLinearColor TWTint(const FLinearColor& C, float K) { return FLinearColor(C.R * K, C.G * K, C.B * K, 1.f); }
	const FLinearColor GTWWoodC(0.7f, 0.58f, 0.42f);
	const FLinearColor GTWIron(0.15f, 0.14f, 0.14f);
	const FLinearColor GTWBurlap(0.30f, 0.24f, 0.15f);
	const FLinearColor GTWStone(0.5f, 0.47f, 0.45f);
	// оттенки стен домов (поверх текстуры камня) и крыш (поверх текстуры дерева)
	const FLinearColor GTWWallTint[4] = { FLinearColor(0.8f, 0.72f, 0.6f), FLinearColor(0.62f, 0.62f, 0.66f), FLinearColor(0.6f, 0.54f, 0.68f), FLinearColor(0.74f, 0.6f, 0.48f) };
	const FLinearColor GTWRoofTint[4] = { FLinearColor(0.62f, 0.48f, 0.36f), FLinearColor(0.42f, 0.42f, 0.5f), FLinearColor(0.72f, 0.36f, 0.28f), FLinearColor(0.36f, 0.33f, 0.31f) };
	// приглушённые ткани (бельё на верёвках, коврики): серые, коричневые, фиолетовые
	const FLinearColor GTWCloth[6] = { FLinearColor(0.24f, 0.22f, 0.17f), FLinearColor(0.13f, 0.07f, 0.19f), FLinearColor(0.17f, 0.1f, 0.06f),
		FLinearColor(0.12f, 0.12f, 0.13f), FLinearColor(0.2f, 0.12f, 0.24f), FLinearColor(0.2f, 0.07f, 0.06f) };

	// что на стене дома со стороны улицы: 0 — окно, 1 — дверь и окошко, 2 — два окна, 3 — глухая стена (вывеска/полотнище); bLit — в окне свет
	int32 TWFacadeKind(int32 X, int32 Y, int32 DX, int32 DY, bool& bLit)
	{
		const float K = Rand01(X * 3 + DX, Y * 5 + DY, 62);
		bLit = Rand01(X * 7 + DX, Y * 3 + DY, 63) < 0.6f;
		return K < 0.42f ? 0 : (K < 0.7f ? 1 : (K < 0.9f ? 2 : 3));
	}
}

uint8 ATWDigGrid::KindAt(const FIntPoint& C) const
{
	return (IsInside(C) && PlanKind.Num() == Width * Height) ? PlanKind[ToIndex(C)] : static_cast<uint8>(PkRock);
}

void ATWDigGrid::BuildPlanKinds()
{
	static const FIntPoint Dirs[4] = { FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1) };
	PlanKind.Init(PkRock, Width * Height);
	for (int32 Y = 1; Y < Height - 1; ++Y)
	{
		for (int32 X = 1; X < Width - 1; ++X)
		{
			const FIntPoint C(X, Y);
			const TCHAR Ch = PlanChar(C);
			if (Ch == TEXT('h'))
			{
				PlanKind[ToIndex(C)] = PkHouse;
			}
			else if (Ch == TEXT('!'))
			{
				PlanKind[ToIndex(C)] = PkCut;
			}
			else if (Cells[ToIndex(C)] == ETWCell::Open)
			{
				PlanKind[ToIndex(C)] = Ch == TEXT('r') ? PkRoom : (Ch == TEXT('+') ? PkDoor : PkStreet);
			}
		}
	}
	// мебель и метки внутри комнаты — тоже комната (пол из досок)
	for (bool bChanged = true; bChanged; )
	{
		bChanged = false;
		for (int32 Y = 1; Y < Height - 1; ++Y)
		{
			for (int32 X = 1; X < Width - 1; ++X)
			{
				const FIntPoint C(X, Y);
				if (PlanKind[ToIndex(C)] != PkStreet || PlanChar(C) == TEXT('.'))
				{
					continue;
				}
				for (const FIntPoint& D : Dirs)
				{
					if (KindAt(C + D) == PkRoom)
					{
						PlanKind[ToIndex(C)] = PkRoom;
						bChanged = true;
						break;
					}
				}
			}
		}
	}
	// стены вокруг комнаты — в разрезе (низкие), чтобы сверху было видно, что внутри
	for (int32 Y = 1; Y < Height - 1; ++Y)
	{
		for (int32 X = 1; X < Width - 1; ++X)
		{
			if (PlanKind[ToIndex(FIntPoint(X, Y))] != PkHouse)
			{
				continue;
			}
			bool bRoomNear = false;
			for (int32 DY = -1; DY <= 1; ++DY)
			{
				for (int32 DX = -1; DX <= 1; ++DX)
				{
					bRoomNear = bRoomNear || KindAt(FIntPoint(X + DX, Y + DY)) == PkRoom;
				}
			}
			if (bRoomNear)
			{
				PlanKind[ToIndex(FIntPoint(X, Y))] = PkCut;
			}
		}
	}
	// дома: сплошные кварталы режутся на прямоугольники 2–5 клеток — ряд домов с разными крышами
	Houses.Reset();
	ClosedRoom = FIntRect(0, 0, 0, 0);
	TArray<uint8> Used;
	Used.Init(0, Width * Height);
	for (int32 Y = 1; Y < Height - 1; ++Y)
	{
		for (int32 X = 1; X < Width - 1; ++X)
		{
			if (PlanKind[ToIndex(FIntPoint(X, Y))] != PkHouse || Used[ToIndex(FIntPoint(X, Y))])
			{
				continue;
			}
			const int32 MaxW = 2 + static_cast<int32>(Rand01(X, Y, 81) * 3.99f);
			const int32 MaxH = 2 + static_cast<int32>(Rand01(X, Y, 82) * 3.99f);
			int32 W = 0;
			while (W < MaxW && X + W < Width - 1 && PlanKind[ToIndex(FIntPoint(X + W, Y))] == PkHouse && !Used[ToIndex(FIntPoint(X + W, Y))])
			{
				++W;
			}
			int32 H = 1;
			for (; H < MaxH && Y + H < Height - 1; ++H)
			{
				bool bRow = true;
				for (int32 K = 0; K < W; ++K)
				{
					const int32 I = ToIndex(FIntPoint(X + K, Y + H));
					bRow = bRow && PlanKind[I] == PkHouse && !Used[I];
				}
				if (!bRow)
				{
					break;
				}
			}
			for (int32 DY = 0; DY < H; ++DY)
			{
				for (int32 DX = 0; DX < W; ++DX)
				{
					Used[ToIndex(FIntPoint(X + DX, Y + DY))] = 1;
				}
			}
			FTWHouse Hs;
			Hs.Min = FIntPoint(X, Y);
			Hs.Size = FIntPoint(W, H);
			Hs.Eave = 225.f + 50.f * Rand01(X, Y, 83);
			Hs.Ridge = Hs.Eave + FMath::Clamp(FMath::Min(W, H) * CellSize * 0.28f, 55.f, 150.f);
			Hs.Roof = static_cast<uint8>(Rand01(X, Y, 84) * 3.99f);
			Hs.Wall = static_cast<uint8>(Rand01(X, Y, 85) * 3.99f);
			Houses.Add(Hs);
		}
	}
	UE_LOG(LogTemp, Log, TEXT("TWStory: домов %d"), Houses.Num());
}

void ATWDigGrid::AddFacade(const FVector& Mid, const FVector& Out, float E, int32 CX, int32 CY, int32 DX, int32 DY,
	FTWMeshBuilder& Wood, FTWMeshBuilder& Rock, FTWMeshBuilder& Glow, FTWMeshBuilder& Misc) const
{
	const FVector Side(-Out.Y, Out.X, 0.f);
	const FRotator Rot = Out.Rotation();           // X — наружу, Y — вдоль стены
	const FLinearColor Frame = TWTint(GTWWoodC, 0.45f);
	auto Rnd = [&](int32 Salt) { return Rand01(CX * 3 + DX, CY * 5 + DY, Salt); };
	bool bLit = false;
	const bool bRoomDoor = IsUnderStoryRoof(FIntPoint(CX, CY)) && KindAt(FIntPoint(CX + DX, CY + DY)) == PkDoor;
	const int32 FacadeKind = TWFacadeKind(CX, CY, DX, DY, bLit);
	const int32 Kind = bRoomDoor ? 1 : (FacadeKind == 1 ? 0 : FacadeKind);
	// каменный цоколь и балка под карнизом
	Rock.AddBox(Mid + Out * 3.f + FVector(0, 0, 19), FVector(3.f, CellSize * 0.5f, 19.f), GTWStone, 1.f, Rot);
	Wood.AddBox(Mid + Out * 2.5f + FVector(0, 0, E - 9.f), FVector(2.5f, CellSize * 0.5f, 6.f), Frame, 1.f, Rot);
	auto Window = [&](float S, float Z, float HW, float HH, bool bGlow, int32 Salt)
	{
		const FVector C = Mid + Side * S + FVector(0, 0, Z);
		Wood.AddBox(C + Out * 2.f + FVector(0, 0, HH + 2.5f), FVector(2.5f, HW + 5.f, 2.5f), Frame, 1.f, Rot);
		Wood.AddBox(C + Out * 2.f - FVector(0, 0, HH + 2.5f), FVector(4.f, HW + 7.f, 2.5f), Frame, 1.f, Rot);    // подоконник
		for (const float SS : { -1.f, 1.f })
		{
			Wood.AddBox(C + Out * 2.f + Side * (SS * (HW + 2.5f)), FVector(2.5f, 2.5f, HH), Frame, 1.f, Rot);
		}
		Wood.AddBox(C + Out * 2.5f, FVector(1.2f, 1.2f, HH), Frame, 1.f, Rot);          // переплёт
		Wood.AddBox(C + Out * 2.5f, FVector(1.2f, HW, 1.2f), Frame, 1.f, Rot);
		// стекло: свет в окне — тусклое тёплое свечение (материал свечения сильно усиливает цвет), тёмное окно — без свечения
		if (bGlow)
		{
			Glow.AddBox(C + Out * 1.f, FVector(0.8f, HW, HH), FLinearColor(0.15f, 0.075f, 0.022f), 1.f, Rot);
		}
		else
		{
			Misc.AddBox(C + Out * 1.f, FVector(0.8f, HW, HH), FLinearColor(0.012f, 0.014f, 0.02f), 1.f, Rot);
		}
		if (Rnd(Salt) < 0.6f)
		{
			const FLinearColor Sh = TWTint(GTWWoodC, 0.35f + 0.25f * Rnd(Salt + 1));
			for (const float SS : { -1.f, 1.f })
			{
				Wood.AddBox(C + Out * 3.f + Side * (SS * (HW + 5.f + HW * 0.5f)), FVector(1.5f, HW * 0.5f, HH), Sh, 1.f, Rot);   // ставни
			}
		}
		else if (Rnd(Salt + 2) < 0.5f)
		{
			// ящик с грибами под окном
			Wood.AddBox(C + Out * 9.f - FVector(0, 0, HH + 12.f), FVector(7.f, HW + 2.f, 6.f), TWTint(GTWWoodC, 0.55f), 1.f, Rot);
			for (int32 k = 0; k < 3; ++k)
			{
				Glow.AddBox(C + Out * 9.f + Side * ((k - 1) * HW * 0.6f) - FVector(0, 0, HH + 3.f), FVector(3.f, 3.f, 2.5f), FLinearColor(0.02f, 0.07f, 0.045f), 0.6f, Rot);
			}
		}
	};
	switch (Kind)
	{
	case 0:
		Window(0.f, 148.f, 24.f, 28.f, bLit, 5);
		break;
	case 1:
	{
		const FVector D = bRoomDoor ? Mid : Mid + Side * -42.f;
		Wood.AddBox(D + Out * 2.f + FVector(0, 0, 98), FVector(3.f, 30.f, 98.f), TWTint(GTWWoodC, 0.4f), 1.f, Rot);          // дверь
		for (const float Z : { 44.f, 150.f })
		{
			Misc.AddBox(D + Out * 5.5f + FVector(0, 0, Z), FVector(0.8f, 28.f, 3.f), GTWIron, 1.f, Rot);                     // железные полосы
		}
		Misc.AddBox(D + Out * 6.f + Side * 20.f + FVector(0, 0, 100), FVector(2.f, 2.f, 2.f), GTWIron, 1.f, Rot);           // ручка
		Wood.AddBox(D + Out * 3.f + FVector(0, 0, 200), FVector(4.f, 36.f, 4.f), Frame, 1.f, Rot);                          // притолока
		Rock.AddBox(D + Out * 16.f + FVector(0, 0, 5), FVector(16.f, 36.f, 5.f), GTWStone, 1.f, Rot);                       // ступенька
		Misc.AddBox(D + Out * 10.f + FVector(0, 0, 216), FVector(10.f, 1.f, 1.f), GTWIron, 1.f, Rot);                       // фонарь над дверью
		Glow.AddBox(D + Out * 19.f + FVector(0, 0, 207), FVector(4.f, 4.f, 6.f), FLinearColor(0.5f, 0.3f, 0.09f), 1.f, Rot);
		Window(50.f, 152.f, 18.f, 22.f, bLit, 5);
		break;
	}
	case 2:
		Window(-48.f, 148.f, 20.f, 26.f, bLit, 5);
		Window(48.f, 148.f, 20.f, 26.f, Rnd(9) < 0.5f, 12);
		break;
	default:
		if (Rnd(10) < 0.5f)
		{
			// вывеска на кронштейне
			const FVector B = Mid + FVector(0, 0, 196);
			Misc.AddBox(B + Out * 22.f, FVector(22.f, 1.f, 1.f), GTWIron, 1.f, Rot);
			Wood.AddBox(B + Out * 30.f - FVector(0, 0, 20), FVector(14.f, 2.f, 14.f), TWTint(GTWWoodC, 0.7f), 1.f, Rot);
			Misc.AddBox(B + Out * 30.f - FVector(0, 0, 20), FVector(8.f, 2.4f, 8.f), FLinearColor(0.16f, 0.1f, 0.2f), 1.f, Rot);
		}
		else
		{
			// полотнище «Отпуска короля»: фиолетовое с золотой каймой
			Misc.AddBox(Mid + Out * 3.f + FVector(0, 0, 150), FVector(0.8f, 26.f, 62.f), FLinearColor(0.12f, 0.06f, 0.17f), 1.f, Rot);
			Misc.AddBox(Mid + Out * 3.6f + FVector(0, 0, 92), FVector(0.8f, 26.f, 4.f), FLinearColor(0.3f, 0.22f, 0.07f), 1.f, Rot);
			Wood.AddBox(Mid + Out * 4.f + FVector(0, 0, 214), FVector(2.f, 30.f, 2.f), Frame, 1.f, Rot);
		}
		break;
	}
}

void ATWDigGrid::CloseStoryHouse(FIntPoint First, FIntPoint Last)
{
	if (HasClosedRoom() || !IsInside(First) || !IsInside(Last) || Last.X < First.X || Last.Y < First.Y)
	{
		return;
	}
	ClosedRoom = FIntRect(First, Last + FIntPoint(1, 1));
	for (auto& [Cell, Door] : StoryDoors)
	{
		if (IsStoryDoorConcealed(Cell) && Door.Leaf.IsValid())
		{
			Door.Leaf->SetVisibility(false);
		}
	}
	FTWHouse House;
	House.Min = First;
	House.Size = ClosedRoom.Size();
	House.Eave = 252.f;
	House.Ridge = 352.f;
	House.Roof = 2;
	Houses.Add(House);
	RebuildChunk(ChunkIndexOf(First));
}

void ATWDigGrid::AddHouse(const FTWHouse& H, FTWMeshBuilder& Wood, FTWMeshBuilder& Rock, FTWMeshBuilder& Glow, FTWMeshBuilder& Misc) const
{
	const float X0 = H.Min.X * CellSize, Y0 = H.Min.Y * CellSize, X1 = (H.Min.X + H.Size.X) * CellSize, Y1 = (H.Min.Y + H.Size.Y) * CellSize;
	const FLinearColor Wall = GTWWallTint[H.Wall & 3];
	const float E = H.Eave, R = H.Ridge;
	struct FSide { FIntPoint D; FVector Out; };
	static const FSide Sides[4] = { { FIntPoint(1, 0), FVector(1, 0, 0) }, { FIntPoint(-1, 0), FVector(-1, 0, 0) }, { FIntPoint(0, 1), FVector(0, 1, 0) }, { FIntPoint(0, -1), FVector(0, -1, 0) } };
	for (int32 DY = 0; DY < H.Size.Y; ++DY)
	{
		for (int32 DX = 0; DX < H.Size.X; ++DX)
		{
			const FIntPoint C(H.Min.X + DX, H.Min.Y + DY);
			for (const FSide& S : Sides)
			{
				const FIntPoint N = C + S.D;
				if (N.X >= H.Min.X && N.X < H.Min.X + H.Size.X && N.Y >= H.Min.Y && N.Y < H.Min.Y + H.Size.Y)
				{
					continue;   // внутри того же дома
				}
				const FVector Mid((C.X + 0.5f + S.D.X * 0.5f) * CellSize, (C.Y + 0.5f + S.D.Y * 0.5f) * CellSize, 0.f);
				const FVector Along(-S.Out.Y, S.Out.X, 0.f);
				const FVector A = Mid - Along * (CellSize * 0.5f), B = Mid + Along * (CellSize * 0.5f);
				Rock.AddQuad(A, B, B + FVector(0, 0, E), A + FVector(0, 0, E), Vary(Wall, 0.06f, C.X + S.D.X, C.Y + S.D.Y, 86), S.Out);
				const uint8 NK = KindAt(N);
				if (NK == PkStreet || NK == PkDoor)
				{
					AddFacade(Mid, S.Out, E, C.X, C.Y, S.D.X, S.D.Y, Wood, Rock, Glow, Misc);
				}
			}
		}
	}
	// угловые стойки
	const FLinearColor Beam = TWTint(GTWWoodC, 0.42f);
	for (const float PX : { X0, X1 })
	{
		for (const float PY : { Y0, Y1 })
		{
			Wood.AddBox(FVector(PX, PY, E * 0.5f), FVector(6.f, 6.f, E * 0.5f), Beam);
		}
	}
	// двускатная крыша: конёк вдоль длинной стороны
	const bool bAlongX = H.Size.X >= H.Size.Y;
	const float OH = 20.f, EZ = E - 5.f;
	const FLinearColor RoofC = GTWRoofTint[H.Roof & 3];
	const float XC = (X0 + X1) * 0.5f, YC = (Y0 + Y1) * 0.5f;
	FVector SA[2][4];
	if (bAlongX)
	{
		SA[0][0] = FVector(X0 - OH, Y0 - OH, EZ); SA[0][1] = FVector(X1 + OH, Y0 - OH, EZ); SA[0][2] = FVector(X1 + OH, YC, R); SA[0][3] = FVector(X0 - OH, YC, R);
		SA[1][0] = FVector(X1 + OH, Y1 + OH, EZ); SA[1][1] = FVector(X0 - OH, Y1 + OH, EZ); SA[1][2] = FVector(X0 - OH, YC, R); SA[1][3] = FVector(X1 + OH, YC, R);
	}
	else
	{
		SA[0][0] = FVector(X0 - OH, Y1 + OH, EZ); SA[0][1] = FVector(X0 - OH, Y0 - OH, EZ); SA[0][2] = FVector(XC, Y0 - OH, R); SA[0][3] = FVector(XC, Y1 + OH, R);
		SA[1][0] = FVector(X1 + OH, Y0 - OH, EZ); SA[1][1] = FVector(X1 + OH, Y1 + OH, EZ); SA[1][2] = FVector(XC, Y1 + OH, R); SA[1][3] = FVector(XC, Y0 - OH, R);
	}
	for (int32 k = 0; k < 2; ++k)
	{
		const FVector* Q = SA[k];
		FVector Up = FVector::CrossProduct(Q[1] - Q[0], Q[3] - Q[0]).GetSafeNormal();
		if (Up.Z < 0.f)
		{
			Up = -Up;
		}
		Wood.AddQuad(Q[0], Q[1], Q[2], Q[3], Vary(RoofC, 0.08f, H.Min.X, H.Min.Y, 87 + k), Up);
		for (int32 r = 1; r <= 4; ++r)
		{
			// ряды дранки: тёмные полоски поперёк ската
			const float T0 = r / 5.f, T1 = T0 + 0.035f;
			const FVector A0 = FMath::Lerp(Q[0], Q[3], T0) + Up * 1.2f, B0 = FMath::Lerp(Q[1], Q[2], T0) + Up * 1.2f;
			const FVector A1 = FMath::Lerp(Q[0], Q[3], T1) + Up * 1.2f, B1 = FMath::Lerp(Q[1], Q[2], T1) + Up * 1.2f;
			Wood.AddQuad(A0, B0, B1, A1, TWTint(RoofC, 0.55f), Up);
		}
		const FVector OutH = FVector(Up.X, Up.Y, 0.f).GetSafeNormal();
		Wood.AddQuad(Q[0], Q[1], Q[1] - FVector(0, 0, 9), Q[0] - FVector(0, 0, 9), TWTint(RoofC, 0.5f), OutH);   // доска по карнизу
		// слуховое окошко со светом — у части домов
		if (Rand01(H.Min.X, H.Min.Y, 90 + k) < 0.4f)
		{
			const FVector Tu = (Q[1] - Q[0]).GetSafeNormal(), Tv = (Q[3] - Q[0]).GetSafeNormal();
			const float Uo = 0.25f + 0.5f * Rand01(H.Min.X, H.Min.Y, 92 + k);
			const FVector P = FMath::Lerp(FMath::Lerp(Q[0], Q[1], Uo), FMath::Lerp(Q[3], Q[2], Uo), 0.45f);
			Wood.AddQuad(P - Tu * 27.f - Tv * 21.f + Up * 1.6f, P + Tu * 27.f - Tv * 21.f + Up * 1.6f, P + Tu * 27.f + Tv * 21.f + Up * 1.6f, P - Tu * 27.f + Tv * 21.f + Up * 1.6f,
				TWTint(RoofC, 0.4f), Up);
			Misc.AddQuad(P - Tu * 22.f - Tv * 16.f + Up * 2.2f, P + Tu * 22.f - Tv * 16.f + Up * 2.2f, P + Tu * 22.f + Tv * 16.f + Up * 2.2f, P - Tu * 22.f + Tv * 16.f + Up * 2.2f,
				FLinearColor(0.015f, 0.014f, 0.016f), Up);   // тёмное стекло слухового окна (светящееся выглядело бежевым квадратом)
		}
	}
	// фронтоны и конёк
	if (bAlongX)
	{
		Rock.AddTriangle(FVector(X0, Y0, E), FVector(X0, Y1, E), FVector(X0, YC, R - 3.f), Wall, FVector(-1, 0, 0));
		Rock.AddTriangle(FVector(X1, Y0, E), FVector(X1, Y1, E), FVector(X1, YC, R - 3.f), Wall, FVector(1, 0, 0));
		Wood.AddBox(FVector(XC, YC, R + 2.f), FVector((X1 - X0) * 0.5f + OH, 5.f, 4.f), TWTint(RoofC, 0.45f));
	}
	else
	{
		Rock.AddTriangle(FVector(X0, Y0, E), FVector(X1, Y0, E), FVector(XC, Y0, R - 3.f), Wall, FVector(0, -1, 0));
		Rock.AddTriangle(FVector(X0, Y1, E), FVector(X1, Y1, E), FVector(XC, Y1, R - 3.f), Wall, FVector(0, 1, 0));
		Wood.AddBox(FVector(XC, YC, R + 2.f), FVector(5.f, (Y1 - Y0) * 0.5f + OH, 4.f), TWTint(RoofC, 0.45f));
	}
	// труба
	const float Ct = 0.25f + 0.5f * Rand01(H.Min.X, H.Min.Y, 88);
	const FVector Ch = bAlongX ? FVector(X0 + (X1 - X0) * Ct, YC + (Y1 - YC) * 0.45f, 0.f) : FVector(XC + (X1 - XC) * 0.45f, Y0 + (Y1 - Y0) * Ct, 0.f);
	Rock.AddBox(Ch + FVector(0, 0, (E + R + 40.f) * 0.5f), FVector(15.f, 15.f, (R + 40.f - E) * 0.5f), TWTint(Wall, 0.7f));
	Rock.AddBox(Ch + FVector(0, 0, R + 43.f), FVector(19.f, 19.f, 3.f), TWTint(GTWStone, 0.6f));
	if (Rand01(H.Min.X, H.Min.Y, 89) < 0.6f)
	{
		Glow.AddBox(Ch + FVector(0, 0, R + 46.f), FVector(9.f, 9.f, 1.f), FLinearColor(0.08f, 0.03f, 0.008f));   // отсвет очага в трубе
	}
}

void ATWDigGrid::AddCutWall(const FIntPoint& C, FTWMeshBuilder& Wood, FTWMeshBuilder& Rock) const
{
	static const FIntPoint Dirs[4] = { FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1) };
	const float HZ = CitadelCutWallHeight;
	const FVector P0(C.X * CellSize, C.Y * CellSize, 0.f);
	const FLinearColor Top = Vary(FLinearColor(0.2f, 0.185f, 0.17f), 0.1f, C.X, C.Y, 94);
	const FLinearColor Inside(1.15f, 1.02f, 0.84f), Outside(0.9f, 0.86f, 0.8f);
	if (PlanChar(C) == TEXT('!'))
	{
		// The crack passes through the same cutaway wall as its two neighbours.
		const FVector Mid = P0 + FVector(CellSize * 0.5f, CellSize * 0.5f, 0.f);
		constexpr float Depths[] = { -1.f, -.76f, -.49f, -.18f, .05f, .29f, .46f, .74f, 1.f };
		constexpr int32 ProfileSlices[] = { 0, 3, 6, 8 };
		constexpr float Teeth[] = { 2.f, -3.f, 4.f, -2.f };
		// Spalls break away from the crown on opposite sides at different depths.
		constexpr float LeftSpalls[] = { 4.f, 24.f, 12.f, 0.f, 5.f, 18.f, 29.f, 5.f, 2.f };
		constexpr float RightSpalls[] = { 11.f, 0.f, 4.f, 27.f, 15.f, 2.f, 0.f, 21.f, 6.f };
		// The two faces follow one fault: where one side recedes, the other projects.
		constexpr float Left[] = { 45.f, 38.f, 34.f, 42.f, 48.f, 38.f };
		constexpr float Right[] = { 35.f, 42.f, 47.f, 38.f, 33.f, 41.f };
		constexpr int32 TopRow = UE_ARRAY_COUNT(Left) - 1;
		constexpr int32 LastSlice = UE_ARRAY_COUNT(Depths) - 1;
		const float HalfCell = CellSize * 0.5f;
		for (const float Side : { -1.f, 1.f })
		{
			const float* Profile = Side < 0.f ? Left : Right;
			const float* Spalls = Side < 0.f ? LeftSpalls : RightSpalls;
			const auto Point = [&](int32 Slice, int32 Row, bool bEdge)
			{
				// Interpolate the original contact surface below the crown.
				const int32 Segment = Slice <= ProfileSlices[1] ? 0 : (Slice <= ProfileSlices[2] ? 1 : 2);
				const float Start = Depths[ProfileSlices[Segment]];
				const float End = Depths[ProfileSlices[Segment + 1]];
				const float Tooth = FMath::Lerp(Teeth[(Segment + Row) % 4], Teeth[(Segment + Row + 1) % 4],
					(Depths[Slice] - Start) / (End - Start));
				const float X = bEdge ? HalfCell : Profile[Row] + Tooth + (Row == TopRow ? Spalls[Slice] : 0.f);
				const bool bMouth = Slice == 0 || Slice == LastSlice;
				const float Recess = !bEdge && bMouth ? 5.f : 0.f;
				return Mid + FVector(Side * X, (HalfCell - Recess) * Depths[Slice], HZ * Row / TopRow);
			};
			// A strip of exposed masonry connects the recessed fracture to the plaster.
			const auto Lip = [&](int32 Slice, int32 Row)
			{
				const float Chip = 4.f + 8.f * Rand01(C.X + Slice, C.Y + Row, Side < 0.f ? 781 : 782);
				return Point(Slice, Row, false) + FVector(Side * Chip, Depths[Slice] * 5.f, 0.f);
			};
			for (int32 Slice = 0; Slice < LastSlice; ++Slice)
			{
				for (int32 Row = 0; Row < TopRow; ++Row)
				{
					Rock.AddQuad(Point(Slice, Row, false), Point(Slice + 1, Row, false),
						Point(Slice + 1, Row + 1, false), Point(Slice, Row + 1, false),
						TWTint(Top, Row + 1 == TopRow ? 1.65f : 1.85f), FVector(-Side, 0, 0));
				}
				Rock.AddQuad(Point(Slice, TopRow, true), Point(Slice + 1, TopRow, true),
					Point(Slice + 1, TopRow, false), Point(Slice, TopRow, false), Top, FVector::UpVector);
			}
			for (const int32 Slice : { 0, LastSlice })
			{
				const float Normal = Depths[Slice];
				for (int32 Row = 0; Row < TopRow; ++Row)
				{
					Rock.AddQuad(Point(Slice, Row, true), Lip(Slice, Row),
						Lip(Slice, Row + 1), Point(Slice, Row + 1, true),
						Normal < 0.f ? Inside : Outside, FVector(0, Normal, 0));
					Rock.AddQuad(Lip(Slice, Row), Point(Slice, Row, false),
						Point(Slice, Row + 1, false), Lip(Slice, Row + 1),
						TWTint(Top, 1.7f), FVector(-Side, Normal, 0));
				}
				Rock.AddTriangle(Point(Slice, TopRow, true), Lip(Slice, TopRow), Point(Slice, TopRow, false), Top, FVector::UpVector);
				const auto Trim = [&](int32 Row, float HalfDepth, float HalfHeight, float Z, bool bWood)
				{
					const FVector LipPoint = Lip(Slice, Row);
					const float OuterX = Mid.X + Side * HalfCell;
					const FVector Center((OuterX + LipPoint.X) * 0.5f, LipPoint.Y + Normal * HalfDepth, Z);
					const FVector Half(FMath::Abs(OuterX - LipPoint.X) * 0.5f, HalfDepth, HalfHeight);
					if (bWood)
						Wood.AddBox(Center, Half, TWTint(GTWWoodC, Row == 0 ? 0.5f : 0.45f));
					else
						Rock.AddBox(Center, Half, GTWStone);
				};
				if (Normal < 0.f)
				{
					Trim(0, 1.5f, 7.f, 7.f, true);
					Trim(TopRow, 1.5f, 4.f, HZ - 4.f, true);
				}
				else
				{
					Trim(1, 3.f, 19.f, 19.f, false);
				}
			}
		}
		return;
	}
	// срез стены сверху — тёмный камень
	Rock.AddQuad(P0 + FVector(0, 0, HZ), P0 + FVector(CellSize, 0, HZ), P0 + FVector(CellSize, CellSize, HZ), P0 + FVector(0, CellSize, HZ),
		Top, FVector::UpVector);
	for (const FIntPoint& D : Dirs)
	{
		const FIntPoint N = C + D;
		const uint8 NK = KindAt(N);
		if (IsInside(N) && (NK == PkCut || NK == PkHouse
			|| (NK == PkRock && IsSolid(N) && !IsRubbleCell(PlanChar(N)))))
		{
			continue;
		}
		const FVector Out(D.X, D.Y, 0.f), Along(-Out.Y, Out.X, 0.f);
		const FVector Mid = P0 + FVector(CellSize * 0.5f, CellSize * 0.5f, 0.f) + Out * (CellSize * 0.5f);
		const FVector A = Mid - Along * (CellSize * 0.5f), B = Mid + Along * (CellSize * 0.5f);
		const bool bRoom = NK == PkRoom;
		Rock.AddQuad(A, B, B + FVector(0, 0, HZ), A + FVector(0, 0, HZ), bRoom ? Inside : Outside, Out);
		const FRotator Rot = Out.Rotation();
		if (bRoom)
		{
			Wood.AddBox(Mid + Out * 1.5f + FVector(0, 0, 7), FVector(1.5f, CellSize * 0.5f, 7.f), TWTint(GTWWoodC, 0.5f), 1.f, Rot);         // плинтус
			Wood.AddBox(Mid + Out * 1.5f + FVector(0, 0, HZ - 4.f), FVector(1.5f, CellSize * 0.5f, 4.f), TWTint(GTWWoodC, 0.45f), 1.f, Rot);
		}
		else
		{
			Rock.AddBox(Mid + Out * 3.f + FVector(0, 0, 19), FVector(3.f, CellSize * 0.5f, 19.f), GTWStone, 1.f, Rot);
		}
	}
}

bool ATWDigGrid::FindSeat(const FVector& Near, int32 SeatIndex, FVector& OutPos, FVector& OutFace, FVector& OutExit) const
{
	const FVector Org = GetActorLocation() * FVector(1, 1, 0);
	const FVector L = Near - Org;
	const FIntPoint Requested = WorldToCell(Near);
	int32 Best = INDEX_NONE;
	float BestD = 520.f * 520.f;
	bool bExactSeat = false;
	for (int32 i = 0; i < Props.Num(); ++i)
	{
		const uint8 T = Props[i].Type;
		if (T != PropTable && T != PropStool && T != PropChair && T != PropBed && T != PropDormCot && T != PropBench)
		{
			continue;
		}
		const float D = FVector::DistSquared2D(Props[i].Pos, L);
		const bool bInRequestedCell = WorldToCell(Org + Props[i].Pos) == Requested;
		if (bInRequestedCell ? (!bExactSeat || D < BestD) : (!bExactSeat && D < BestD))
		{
			BestD = D;
			Best = i;
			bExactSeat = bInRequestedCell;
		}
	}
	if (Best == INDEX_NONE)
	{
		return false;
	}
	const FTWProp& P = Props[Best];
	const FVector Fwd = FRotator(0.f, P.Yaw, 0.f).Vector(), Side = FRotator(0.f, P.Yaw + 90.f, 0.f).Vector();
	const FVector C = Org + P.Pos;
	const int32 S = FMath::Max(0, SeatIndex);
	if (P.Type == PropTable)
	{
		// лавки по обе стороны стола, по два места: 0, 1 — с одной стороны, 2, 3 — напротив
		const float F = (S & 2) ? -1.f : 1.f, Sd = (S & 1) ? 1.f : -1.f;
		OutPos = C + Fwd * (F * 64.f) + Side * (Sd * 33.f);
		OutFace = Fwd * -F;
		OutExit = OutPos + Fwd * (F * 62.f);
	}
	else if (P.Type == PropBench)
	{
		OutPos = C + Side * ((S & 1) ? 38.f : -38.f);
		OutFace = Fwd;
		OutExit = OutPos + Fwd * 55.f;
	}
	else if (P.Type == PropBed || P.Type == PropDormCot)
	{
		// на краю кровати, с той стороны, что не у стены
		const FVector Cell = CellToWorld(WorldToCell(C)) * FVector(1, 1, 0);
		FVector Free = (Cell - C) * FVector(1, 1, 0);
		Free = Free.IsNearlyZero(1.f) ? Side : Free.GetSafeNormal();
		OutPos = C + Fwd * ((S & 1) ? 28.f : -24.f) + Free * 24.f;
		OutFace = Free;
		OutExit = OutPos + Free * 52.f;
	}
	else if (P.Type == PropChair)
	{
		OutPos = C;
		OutFace = Fwd;
		OutExit = C + Side * 58.f;
	}
	else
	{
		// табурет: лицом к ближайшему столу
		FVector Face = Fwd;
		float BestT = 170.f * 170.f;
		for (const FTWProp& Q : Props)
		{
			if (Q.Type == PropTable && FVector::DistSquared2D(Q.Pos, P.Pos) < BestT)
			{
				BestT = FVector::DistSquared2D(Q.Pos, P.Pos);
				Face = ((Q.Pos - P.Pos) * FVector(1, 1, 0)).GetSafeNormal();
			}
		}
		OutPos = C;
		OutFace = Face;
		OutExit = C - Face * 58.f;
	}
	return true;
}

void ATWDigGrid::SetStoryLantern(const FVector& Position, USceneComponent* Carrier)
{
	if (!StoryLantern)
	{
		StoryLantern = NewObject<UProceduralMeshComponent>(this);
		StoryLantern->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		StoryLantern->RegisterComponent();
		FTWMeshBuilder Mesh;
		const FLinearColor Iron(.18f,.15f,.12f);
		Mesh.AddBox(FVector(0,0,-12), FVector(9,8,2), Iron);
		Mesh.AddBox(FVector(0,0,9), FVector(9,8,2), Iron);
		Mesh.AddBox(FVector(0,0,-1), FVector(6,5,9), FLinearColor(1.f,.72f,.24f));
		for (float X : {-7.f, 7.f})
		{
			Mesh.AddPrism(FVector(X,0,-12), FVector(X,0,18), 1.4f,1.4f,5,Iron);
		}
		Mesh.AddPrism(FVector(-7,0,18), FVector(7,0,18), 1.5f,1.5f,5,Iron);
		Mesh.ApplyTo(StoryLantern, false);
		auto* Light = NewObject<UPointLightComponent>(this);
		Light->SetupAttachment(StoryLantern);
		Light->SetLightColor(FLinearColor(1.f,.68f,.27f));
		Light->SetIntensity(1250.f);
		Light->SetAttenuationRadius(440.f);
		Light->SetCastShadows(false);
		Light->RegisterComponent();
	}
	if (Carrier)
	{
		StoryLantern->AttachToComponent(Carrier, FAttachmentTransformRules::SnapToTargetNotIncludingScale, TEXT("hand_l"));
		StoryLantern->AddWorldOffset(FVector(0,0,-18));
	}
	else
	{
		StoryLantern->AttachToComponent(GetRootComponent(), FAttachmentTransformRules::KeepWorldTransform);
		StoryLantern->SetWorldLocationAndRotation(Position, FRotator::ZeroRotator);
	}
}

void ATWDigGrid::UpdateStoryCargoGrip(int32 Slot)
{
	USceneComponent* Body = CargoCarrier[Slot].Get();
	if (!Body) return;
	// Keep the litter level while its front handle tracks the bearer's walking hand.
	const bool bLitter = Slot == 0;
	const FVector Hand = Body->GetSocketLocation(bLitter ? TEXT("hand_r") : TEXT("hand_l"));
	if (!bLitter && StoryServiceRifle && StoryServiceRifle->IsVisible())
	{
		const FRotator Rotation(17.f, Body->GetOwner()->GetActorRotation().Yaw + 34.f, 0.f);
		StoryServiceRifle->SetWorldLocationAndRotation(Hand, Rotation);
		return;
	}
	if (!StoryCargo[Slot]) return;
	const FRotator Rotation(bLitter ? 0.f : 26.f, Body->GetOwner()->GetActorRotation().Yaw, 0.f);
	const FVector Grip = bLitter ? FVector(108,-41,4.5f) : FVector(-10,0,31);
	StoryCargo[Slot]->SetWorldLocationAndRotation(Hand - Rotation.RotateVector(Grip), Rotation);
}

void ATWDigGrid::SetStoryCargo(bool bLitter, const FVector& Position, float Yaw, USceneComponent* Carrier, bool bHide, bool bServiceRifle)
{
	const int32 Slot = bLitter ? 0 : 1;
	CargoCarrier[Slot] = Carrier;
	auto& Cargo = StoryCargo[Slot];
	if (!bLitter && StoryServiceRifle) StoryServiceRifle->SetVisibility(false);
	if (bHide)
	{
		if (Cargo) Cargo->SetVisibility(false);
		return;
	}
	if (bServiceRifle && ServiceRifleMesh)
	{
		if (Cargo) Cargo->SetVisibility(false);
		if (!StoryServiceRifle)
		{
			StoryServiceRifle = NewObject<UStaticMeshComponent>(this);
			StoryServiceRifle->SetupAttachment(GetRootComponent());
			StoryServiceRifle->SetStaticMesh(ServiceRifleMesh);
			StoryServiceRifle->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			StoryServiceRifle->SetMaterial(0, LoadObject<UMaterialInterface>(nullptr,
				TEXT("/Game/TunnelWar/CharacterShared/M_TWCharacter.M_TWCharacter")));
			StoryServiceRifle->RegisterComponent();
		}
		StoryServiceRifle->SetVisibility(true);
		if (Carrier) UpdateStoryCargoGrip(Slot);
		else StoryServiceRifle->SetWorldLocationAndRotation(Position, FRotator(0,Yaw,0));
		return;
	}
	if (!Cargo)
	{
		Cargo = NewObject<UProceduralMeshComponent>(this);
		Cargo->SetupAttachment(GetRootComponent());
		Cargo->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Cargo->RegisterComponent();
		FTWMeshBuilder Mesh;
		if (bLitter)
		{
			FTWProp Stretcher;
			Stretcher.Type = PropFieldLitter;
			AddCitadelProp(Stretcher, Mesh, Mesh, Mesh, Mesh);
			// A covered head, shoulders, hips, knees and boots make a continuous blanket profile.
			const FVector Sections[] = {{-90,7,9},{-80,11,21},{-70,13,22},{-62,13,14},{-49,25,25},
				{-31,29,30},{-9,24,24},{12,22,23},{33,20,20},{52,16,19},{66,12,11},{80,12,16},{88,6,9}};
			const FLinearColor Wool(.33f,.34f,.275f);
			auto Fold = [](const FVector& S, int32 R)
			{
				constexpr float Widths[] = {-1,-.8f,-.37f,.12f,.62f,1};
				constexpr float Heights[] = {0,.53f,.93f,1,.72f,0};
				return FVector(S.X,S.Y*Widths[R],5.5f+(S.Z-5.5f)*Heights[R]);
			};
			for (int32 I=1; I<UE_ARRAY_COUNT(Sections); ++I)
				for (int32 R=0; R<5; ++R)
					Mesh.AddQuad(Fold(Sections[I-1],R),Fold(Sections[I],R),Fold(Sections[I],R+1),
						Fold(Sections[I-1],R+1), Wool*(.9f+.045f*((I+R)%4)), FVector::UpVector);
			for (int32 End : {0, int32(UE_ARRAY_COUNT(Sections))-1})
				for (int32 R=0; R<5; ++R)
					Mesh.AddTriangle(FVector(Sections[End].X,0,5),Fold(Sections[End],R),Fold(Sections[End],R+1),
						Wool, End == 0 ? -FVector::ForwardVector : FVector::ForwardVector);
		}
		else
		{
			const FLinearColor Steel(.17f,.20f,.21f), Stock(.32f,.16f,.075f), Strap(.40f,.27f,.13f);
			Mesh.AddBox(FVector(-58,0,8), FVector(18,3.8f,6),Stock,.8f,FRotator(5,0,0));
			Mesh.AddBox(FVector(-29,0,13), FVector(17,3.1f,3.3f),Stock);
			Mesh.AddBox(FVector(-5,0,15), FVector(11,3.7f,4),Steel);
			Mesh.AddPrism(FVector(5,0,16),FVector(83,0,16),3.7f,2.4f,10,Steel);
			Mesh.AddBox(FVector(84,0,16),FVector(5,4,3.9f),Steel);
			Mesh.AddBox(FVector(22,0,12),FVector(18,3.1f,2.4f),Stock);
			Mesh.AddPrism(FVector(-45,0,13),FVector(-10,0,31),1.6f,1.9f,5,Strap);
			Mesh.AddPrism(FVector(-10,0,31),FVector(39,0,15),1.9f,1.6f,5,Strap);
			for (float Side : {-1.f,1.f})
				Mesh.AddPrism(FVector(50,0,15),FVector(57,Side*8,1),1.1f,1.f,6,Steel);
		}
		Mesh.ApplyTo(Cargo,false);
	}
	Cargo->SetVisibility(true);
	if (Carrier) UpdateStoryCargoGrip(Slot);
	else Cargo->SetWorldLocationAndRotation(Position, FRotator(0,Yaw,0));
}

void ATWDigGrid::HangStoryChain(const FVector& Ground)
{
	const FPlatformTrain* Train=PlatformTrains.Find(WorldToCell(Ground)-FIntPoint(0,1));
	const bool bAtPlatform=Train && Train->DepartureStop>0.f;
	const FVector Origin = bAtPlatform ? Ground+FVector(-90,0,0) : Ground;
	UProceduralMeshComponent* Chain = NewObject<UProceduralMeshComponent>(this);
	Chain->ComponentTags.Add(TEXT("StoryHangingChain"));
	Chain->SetupAttachment(GetRootComponent());
	Chain->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Chain->RegisterComponent();
	Chain->SetWorldLocation(Origin);
	FStoryChainGrip& Grip = StoryChainGrips.Add(WorldToCell(Ground));
	Grip.Mesh = Chain;
	FTWMeshBuilder Mesh;
	const FLinearColor Iron(.39f, .32f, .25f);
	if (bAtPlatform)
	{
		Mesh.SetWorldUV(true,46.f);
		Mesh.SetBakeLighting(false);
		auto* Post=NewObject<UProceduralMeshComponent>(this);
		Post->ComponentTags.Add(TEXT("StoryChainPlatformPost"));
		Post->SetupAttachment(GetRootComponent());
		Post->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Post->RegisterComponent();
		Post->SetWorldLocation(Origin);
		FTWMeshBuilder Stand;
		Stand.SetWorldUV(true,65.f);
		Stand.SetBakeLighting(false);
		const FVector Base(-142,88,0), Up=FVector::UpVector, Tip(0,0,339);
		const FVector Shoulder=Base+Up*346;
		Stand.AddBox(Base+Up*2.5f,FVector(15,14,2.5f),Iron*.75f);
		for (float X : {-10.f,10.f})
			for (float Y : {-9.f,9.f})
				Stand.AddPrism(Base+FVector(X,Y,5),Base+FVector(X,Y,8),2.2f,2.2f,6,Iron);
		Stand.AddPrism(Base+Up*4,Shoulder,8,6,8,Iron);
		Stand.AddPrism(Shoulder,Tip,5.6f,3.8f,8,Iron);
		Stand.AddPrism(Base+Up*277,FMath::Lerp(Shoulder,Tip,.65f),3.7f,3.f,8,Iron);
		FTWProp PostObstacle;
		PostObstacle.Type=PropChainPost;
		PostObstacle.Pos=Origin+Base-GetActorLocation();
		PropsByCell.Add(ToIndex(WorldToCell(Origin+Base)),Props.Add(PostObstacle));
		// An eye in the XZ plane interlocks with the chain's uppermost YZ link.
		for (int32 Segment=0; Segment<12; ++Segment)
		{
			const float A=Segment*(2.f*PI/12.f), B=(Segment+1)*(2.f*PI/12.f);
			Stand.AddPrism(FVector(5.f*FMath::Cos(A),0,332.f+7.f*FMath::Sin(A)),
				FVector(5.f*FMath::Cos(B),0,332.f+7.f*FMath::Sin(B)),2.1f,2.1f,6,Iron);
		}
		Stand.ApplyToSection(Post,0,false,FTWSurfMesh::GetMaterial(ETWSurf::Gun));
	}
	else Mesh.AddBox(FVector(0,0,330), FVector(18,20,6), Iron*.7f);
	for (int32 Link = 0; Link < 15; ++Link)
	{
		const FVector Center(0,0,319.f - Link * 15.f);
		const FVector Side = (Link % 2 == 0 ? FVector::RightVector : FVector::ForwardVector) * 5.2f;
		if (Link==12) Grip.Local=Center+Side;
		for (int32 Segment = 0; Segment < 10; ++Segment)
		{
			const float A = Segment * (2.f * PI / 10.f), B = (Segment + 1) * (2.f * PI / 10.f);
			Mesh.AddPrism(Center + Side * FMath::Cos(A) + FVector::UpVector * (10.f * FMath::Sin(A)),
				Center + Side * FMath::Cos(B) + FVector::UpVector * (10.f * FMath::Sin(B)), 1.8f, 1.8f, 6, Iron);
		}
	}
	if (bAtPlatform) Mesh.ApplyToSection(Chain,0,false,FTWSurfMesh::GetMaterial(ETWSurf::Gun));
	else Mesh.ApplyTo(Chain,false);
}

bool ATWDigGrid::GetStoryChainGrip(const FVector& Ground, FVector& OutGrip) const
{
	const FStoryChainGrip* Grip=StoryChainGrips.Find(WorldToCell(Ground));
	if (!Grip || !Grip->Mesh.IsValid()) return false;
	OutGrip=Grip->Mesh->GetComponentTransform().TransformPosition(Grip->Local);
	return true;
}

void ATWDigGrid::HangStoryBeam(const FVector& Position)
{
	if (StoryBeam) return;
	StoryBeam = NewObject<UProceduralMeshComponent>(this);
	StoryBeam->SetupAttachment(GetRootComponent());
	StoryBeam->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	StoryBeam->RegisterComponent();
	StoryBeam->SetWorldLocation(Position);
	BeamStartZ = StoryBeam->GetRelativeLocation().Z;
	FTWMeshBuilder Mesh;
	const FLinearColor Steel(.33f,.21f,.14f);
	Mesh.AddBox(FVector::ZeroVector, FVector(145,5,14), Steel);
	for (float Z : {-14.f, 14.f})
		Mesh.AddBox(FVector(0,0,Z), FVector(150,15,3), Steel * 1.25f);
	for (float X : {-110.f, 110.f})
		Mesh.AddBox(FVector(X,0,0), FVector(6,17,18), FLinearColor(.65f,.48f,.23f));
	Mesh.ApplyTo(StoryBeam,false);
}

void ATWDigGrid::DropStoryBeam()
{
	if (StoryBeam && !bStoryBeamLanded && BeamDropTime < 0.f) BeamDropTime = 0.f;
}

void ATWDigGrid::GeneratePlanProps()
{
	Props.Reset();
	PropsByCell.Reset();
	StoryTrainCells.Reset();
	PlanLights.Reset();
	static const FIntPoint Dirs[4] = { FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1) };
	auto YawOf = [](const FIntPoint& D) { return FMath::RadiansToDegrees(FMath::Atan2(float(D.Y), float(D.X))); };
	auto Add = [&](const FIntPoint& Cell, uint8 Type, float Yaw, const FVector& Offset, float Cover, int32 Charges = 0) -> FVector
	{
		FTWProp Pr;
		Pr.Pos = FVector((Cell.X + 0.5f) * CellSize, (Cell.Y + 0.5f) * CellSize, 0.f) + Offset;
		Pr.Type = Type; Pr.Yaw = Yaw; Pr.Cover = Cover; Pr.Radius = 50.f; Pr.Charges = Charges;
		PropsByCell.Add(ToIndex(Cell), Props.Add(Pr));
		return Pr.Pos;
	};
	const FLinearColor Warm(1.f, 0.62f, 0.3f);
	auto AddLight = [&](const FVector& Pos, const FLinearColor& Col, float Intensity, float Radius, bool bFlicker, bool bFront)
	{
		FTWPlanLight L;
		L.Pos = Pos; L.Color = Col; L.Intensity = Intensity; L.Radius = Radius; L.bFlicker = bFlicker;
		if (bFront)
		{
			PlanLights.Insert(L, 0);   // важные (очаг, пожар, фонари) — первыми: число огней ограничено
		}
		else
		{
			PlanLights.Add(L);
		}
	};
	auto OpenRun = [&](const FIntPoint& C, const FIntPoint& D)   // сколько свободных клеток подряд в сторону D
	{
		int32 N = 0;
		for (FIntPoint X = C + D; IsInside(X) && Cells[ToIndex(X)] == ETWCell::Open && N < 6; X += D) ++N;
		return N;
	};
	auto WallDir = [&](const FIntPoint& C)   // ближайшая стена (для кровати, очага, полок); нет стены — (1, 0)
	{
		for (const FIntPoint& D : Dirs) if (!IsInside(C + D) || Cells[ToIndex(C + D)] != ETWCell::Open) return D;
		return FIntPoint(1, 0);
	};
	auto HasWall = [&](const FIntPoint& C)
	{
		for (const FIntPoint& D : Dirs) if (!IsInside(C + D) || Cells[ToIndex(C + D)] != ETWCell::Open) return true;
		return false;
	};
	auto V = [](const FIntPoint& D) { return FVector(D.X, D.Y, 0.f); };
	for (int32 Y = 1; Y < Height - 1; ++Y)
	{
		for (int32 X = 1; X < Width - 1; ++X)
		{
			const FIntPoint C(X, Y);
			if (Cells[ToIndex(C)] != ETWCell::Open)
			{
				continue;
			}
			const TCHAR Ch = PlanChar(C);
			const float R0 = Rand01(X, Y, 61);
			const FIntPoint W = WallDir(C);
			const FIntPoint In(-W.X, -W.Y);                     // от стены в комнату/на улицу
			const float AlongWall = YawOf(FIntPoint(W.Y, W.X));  // вдоль стены
			switch (Ch)
			{
			case TEXT('m'):
			{
				// прилавок лицом туда, где улица шире
				FIntPoint Best = Dirs[0];
				for (const FIntPoint& D : Dirs) if (OpenRun(C, D) > OpenRun(C, Best)) Best = D;
				Add(C, PropStall, YawOf(Best), FVector::ZeroVector, 0.3f);
				break;
			}
			case TEXT('t'):
			{
				const bool bAlongX = OpenRun(C, FIntPoint(1, 0)) + OpenRun(C, FIntPoint(-1, 0)) >= OpenRun(C, FIntPoint(0, 1)) + OpenRun(C, FIntPoint(0, -1));
				const FVector P = Add(C, PropTable, bAlongX ? 90.f : 0.f, FVector::ZeroVector, 0.65f);
				// Use the flame's actual spot at the far end of the tabletop.
				// A centre light at face height bleaches the nearest seated child.
				const FVector Along = bAlongX ? FVector(-1, 0, 0) : FVector(0, 1, 0);
				AddLight(P + Along * 55.f + FVector(0, 0, 99), Warm, 0.65f, 190.f, true, false);
				break;
			}
			case TEXT('s'):
			{
				// табурет придвинут к соседнему столу (к его торцу)
				FVector Off = FVector::ZeroVector;
				for (const FIntPoint& D : Dirs) if (PlanChar(C + D) == TEXT('t')) Off = V(D) * 20.f;
				Add(C, PropStool, R0 * 360.f, Off, 1.f);
				break;
			}
			case TEXT('c'):
			{
				FIntPoint Face = FIntPoint(0, 0);
				for (const FIntPoint& D : Dirs) if (PlanChar(C + D) == TEXT('t')) Face = D;
				if (Face == FIntPoint(0, 0)) { Face = In; }
				Add(C, PropChair, YawOf(Face), HasWall(C) && Face == In ? V(W) * 55.f : V(Face) * 30.f, 1.f);
				break;
			}
			case TEXT('b'): Add(C, PropBed, AlongWall, V(W) * 45.f, 1.f); break;
			case TEXT('['): Add(C, PropDormCot, AlongWall, V(W) * 45.f, 1.f); break;
			case TEXT('?'): Add(C, PropLinenPress, YawOf(In), V(W) * 60.f, 1.f); break;
			case TEXT('1'): Add(C, PropFieldLitter, 0.f, FVector::ZeroVector, 0.f); break;
			case TEXT('2'): Add(C, PropWaterStand, YawOf(In), V(W)*45.f, 0.f); break;
			case TEXT(':'): Add(C, PropDrain, YawOf(In), V(W)*52.f, 0.f); break;
			case TEXT('3'): Add(C, PropRoseStandard, YawOf(In), V(W)*62.f, 0.f); break;
			case TEXT('4'): Add(C, PropPenBars, 0.f, FVector::ZeroVector, 0.f); break;
			case TEXT('5'): Add(C, PropPenGate, 0.f, FVector::ZeroVector, 0.f); break;
			case TEXT('7'): Add(C, PropCart, 0.f, FVector::ZeroVector, 0.55f); break;
			case TEXT('8'): Add(C, PropEvacCoach, 0.f, FVector::ZeroVector, 1.f); break;
			case TEXT('@'): // locomotive coupled to its armoured coach
			case TEXT('$'): // detached armoured coach, platform on +Y
			{
				const bool bEngine = Ch == TEXT('@');
				const FVector At = Add(C,bEngine ? PropArmoredTrain : PropArmoredCoach,0,FVector::ZeroVector,1.f);
				FPlatformTrain& Train = PlatformTrains.Add(C);
				Train.BerthPosition = At;
				Train.bEngine = bEngine;
				const float HullStart = -281.f*TWTrain::StoryScale.X;
				const float HullEnd = (bEngine ? 812.f : 308.f)*TWTrain::StoryScale.X;
				for (int32 Offset=FMath::RoundToInt(HullStart/CellSize); Offset<=FMath::RoundToInt(HullEnd/CellSize); ++Offset)
				{
					const FIntPoint HullCell = C + FIntPoint(Offset,0);
					if (!IsInside(HullCell)) continue;
					const float Center = Offset*CellSize;
					const float MinX = FMath::Max(HullStart,Center-CellSize*.5f);
					const float MaxX = FMath::Min(HullEnd,Center+CellSize*.5f);
					if (Center >= HullStart && Center <= HullEnd) StoryTrainCells.Add(HullCell);
					Add(HullCell,PropTrainHull,0,FVector((MinX+MaxX)*.5f-Center,0,0),1.f);
					Props.Last().Radius = (MaxX-MinX)*.5f;
					Train.Hull.Add(Props.Num()-1);
				}
				break;
			}
			case TEXT('0'): Add(C, PropTelephoneDesk, 0.f, FVector::ZeroVector, 1.f); break;
			case TEXT('&'): Add(C, PropBaggageScale, 0.f, FVector::ZeroVector, 1.f); break;
			case TEXT('f'): Add(C, PropFeeder, AlongWall, V(W) * 60.f, 1.f); break;
			case TEXT('+'):
			{
				// дверной проём: косяки поперёк прохода (проход — туда, где по обе стороны пол)
				const bool bPassX = Cells[ToIndex(C + FIntPoint(1, 0))] == ETWCell::Open && Cells[ToIndex(C - FIntPoint(1, 0))] == ETWCell::Open;
				Add(C, PropDoorway, bPassX ? 0.f : 90.f, FVector::ZeroVector, 1.f);
				break;
			}
			case TEXT('x'): Add(C, PropCrates, R0 * 360.f, FVector::ZeroVector, 0.55f); break;
			case TEXT('o'): Add(C, PropBarrel, R0 * 360.f, FVector::ZeroVector, 0.6f); break;
			case TEXT('l'):
			{
				const FVector P = Add(C, PropLantern, YawOf(In), HasWall(C) ? V(W) * 60.f : FVector::ZeroVector, 1.f);
				AddLight(P + FVector(0, -32, 150), Warm, 20.f, 850.f, false, true);
				break;
			}
			case TEXT('j'):
			{
				const FVector P = Add(C, PropLantern, 0.f, FVector::ZeroVector, 1.f);
				AddLight(P + FVector(0, -32, 150), Warm, 22.f, 900.f, false, true);
				break;
			}
			case TEXT('g'): Add(C, PropMushrooms, R0 * 360.f, FVector::ZeroVector, 1.f); break;
			// дом и улица
			case TEXT('k'):
			{
				const FVector P = Add(C, PropHearth, YawOf(In), V(W) * 62.f, 1.f);
				AddLight(P + V(In) * 34.f + FVector(0, 0, 60), FLinearColor(1.f, 0.5f, 0.2f), 18.f, 650.f, true, true);
				break;
			}
			case TEXT('p'): Add(C, PropShelf, YawOf(In), V(W) * 80.f, 1.f); break;
			case TEXT('u'): Add(C, PropRug, (R0 < 0.5f ? 0.f : 90.f), FVector::ZeroVector, 1.f); break;
			case TEXT('e'): Add(C, PropChest, YawOf(In), V(W) * 66.f, 1.f); break;
			case TEXT('a'):
				if (PlanChar(C + FIntPoint(0, 1)) == TEXT('!'))
				{
					const FVector Cabinet = Add(C, PropWardrobe, -90.f, FVector(0, 64, 0), 1.f);
					// Light the doors from the room side across the whole slide.
					const FVector Fill = Cabinet + FVector(-0.38f * CellSize, -125.f, 173.f);
					AddLight(Fill, FLinearColor(1.f, 0.80f, 0.62f), 5.f, 255.f, false, true);
				}
				else
				{
					Add(C, PropWardrobe, YawOf(In), V(W) * 72.f, 1.f);
				}
				break;
			case TEXT('w'): Add(C, PropWell, R0 * 90.f, FVector::ZeroVector, 0.6f); break;
			case TEXT('n'): Add(C, PropBench, YawOf(In), HasWall(C) ? V(W) * 70.f : FVector::ZeroVector, 1.f); break;
			case TEXT('z'): Add(C, PropSacks, R0 * 360.f, HasWall(C) ? V(W) * 55.f : FVector::ZeroVector, 0.6f); break;
			case TEXT('d'): Add(C, PropPlanter, AlongWall, HasWall(C) ? V(W) * 78.f : FVector::ZeroVector, 1.f); break;
			case TEXT('v'): Add(C, PropFirewood, AlongWall, HasWall(C) ? V(W) * 80.f : FVector::ZeroVector, 1.f); break;
			case TEXT('y'): // flames climbing a house front
			case TEXT('i'):
			{
				const bool bFacade = Ch == TEXT('y');
				const FVector P = Add(C, PropFire, bFacade ? YawOf(In) : R0 * 360.f,
					bFacade ? V(W)*84.f : FVector::ZeroVector, 1.f);
				AddLight(P + FVector(0, 0, 90), FLinearColor(1.f, 0.42f, 0.14f), 55.f, 1100.f, true, true);
				break;
			}
			case TEXT('6'): // sandbags across the north-facing firing lane
				Add(C, PropSandbags, 90.f, FVector::ZeroVector, 0.45f);
				break;
			case TEXT('_'): Add(C, PropRangeLine, 0.f, FVector::ZeroVector, 1.f); break;
			case TEXT('^'): Add(C, PropRangeSign, 72.f, FVector::ZeroVector, 1.f); break;
			case TEXT(']'): Add(C, PropRangeSign, -110.f, FVector::ZeroVector, 1.f, 1); break;
			case TEXT('q'):
			{
				// баррикада из мешков поперёк улицы
				const bool bStreetX = OpenRun(C, FIntPoint(1, 0)) + OpenRun(C, FIntPoint(-1, 0)) >= OpenRun(C, FIntPoint(0, 1)) + OpenRun(C, FIntPoint(0, -1));
				Add(C, PropSandbags, bStreetX ? 0.f : 90.f, FVector::ZeroVector, 0.45f);
				break;
			}
			default: break;
			}
		}
	}
	// улицы не должны быть пустыми: утварь у стен домов, фонари на стенах, бельё на верёвках
	auto NearMark = [&](const FIntPoint& C)
	{
		for (int32 DY = -1; DY <= 1; ++DY)
		{
			for (int32 DX = -1; DX <= 1; ++DX)
			{
				const TCHAR Ch = PlanChar(FIntPoint(C.X + DX, C.Y + DY));
				if ((Ch >= TEXT('A') && Ch <= TEXT('Z')) || Ch == TEXT('+'))
				{
					return true;
				}
			}
		}
		return false;
	};
	auto IsHouseWall = [&](const FIntPoint& C) { const uint8 K = KindAt(C); return K == PkHouse || K == PkCut; };
	int32 NLines = 0;
	for (int32 Y = 1; Y < Height - 1; ++Y)
	{
		for (int32 X = 1; X < Width - 1; ++X)
		{
			const FIntPoint C(X, Y);
			if (PlanChar(C) != TEXT('.') || KindAt(C) != PkStreet)
			{
				continue;
			}
			// бельё на верёвке поперёк неширокой улицы (от стены до стены)
			for (const FIntPoint& D : { FIntPoint(1, 0), FIntPoint(0, 1) })
			{
				if (!IsHouseWall(C - D) || Rand01(X, Y, 73) > 0.16f || (X + Y) % 3 != 0 || NLines >= 14)
				{
					continue;
				}
				int32 Span = 1;
				while (Span <= 4 && KindAt(FIntPoint(C.X + D.X * Span, C.Y + D.Y * Span)) == PkStreet)
				{
					++Span;
				}
				if (Span >= 2 && Span <= 4 && IsHouseWall(FIntPoint(C.X + D.X * Span, C.Y + D.Y * Span)))
				{
					Add(C, PropClothesline, YawOf(D), V(D) * ((Span - 1) * 0.5f * CellSize), 1.f, Span * static_cast<int32>(CellSize));
					++NLines;
				}
			}
			if (NearMark(C))
			{
				continue;
			}
			FIntPoint W(0, 0);
			int32 NWalls = 0;
			for (const FIntPoint& D : Dirs)
			{
				if (IsHouseWall(C + D))
				{
					W = D;
					++NWalls;
				}
			}
			if (NWalls != 1 || KindAt(FIntPoint(C.X - W.X, C.Y - W.Y)) != PkStreet)
			{
				continue;   // только у ровной стены и не в проходе шириной в одну клетку
			}
			const bool bWide = KindAt(FIntPoint(C.X - 2 * W.X, C.Y - 2 * W.Y)) == PkStreet;
			const float P = Rand01(X, Y, 71), K = Rand01(X, Y, 72);
			const float Along = YawOf(FIntPoint(W.Y, W.X));
			const FIntPoint In(-W.X, -W.Y);
			if (P < 0.1f)
			{
				// фонарь на стене дома
				FVector MountOffset = V(W) * 97.f;
				if (PlanChar(C + W) == TEXT('!') && W.Y != 0)
				{
					// The crack opens along Y. Anchor to its solid right jamb.
					MountOffset.X += 72.f;
				}
				const FVector At = Add(C, PropWallLamp, YawOf(In), MountOffset, 1.f);
				AddLight(At + V(In) * 34.f + FVector(0, 0, 196), Warm, 12.f, 620.f, false, false);
			}
			else if (P < 0.36f)
			{
				if (K < 0.2f) Add(C, PropPlanter, Along, V(W) * 80.f, 1.f);
				else if (K < 0.38f) Add(C, PropFirewood, Along, V(W) * 82.f, 1.f);
				else if (!bWide) Add(C, PropPlanter, Along, V(W) * 80.f, 1.f);
				else if (K < 0.56f) Add(C, PropBarrel, Along, V(W) * 64.f, 0.6f);
				else if (K < 0.72f) Add(C, PropCrates, Along, V(W) * 66.f, 0.55f);
				else if (K < 0.86f) Add(C, PropSacks, Along, V(W) * 64.f, 0.6f);
				else Add(C, PropBench, YawOf(In), V(W) * 72.f, 1.f);
			}
		}
	}
	// свет из окон домов (не у каждого, не ближе 5 м друг к другу)
	{
		struct FSide { FIntPoint D; FVector Out; };
		static const FSide Sides[4] = { { FIntPoint(1, 0), FVector(1, 0, 0) }, { FIntPoint(-1, 0), FVector(-1, 0, 0) }, { FIntPoint(0, 1), FVector(0, 1, 0) }, { FIntPoint(0, -1), FVector(0, -1, 0) } };
		TArray<FVector> Lit;
		for (int32 Y = 1; Y < Height - 1; ++Y)
		{
			for (int32 X = 1; X < Width - 1; ++X)
			{
				const FIntPoint C(X, Y);
				if (KindAt(C) != PkHouse)
				{
					continue;
				}
				for (const FSide& S : Sides)
				{
					const uint8 NK = KindAt(C + S.D);
					bool bLit = false;
					if ((NK != PkStreet && NK != PkDoor) || TWFacadeKind(C.X, C.Y, S.D.X, S.D.Y, bLit) == 3 || !bLit)
					{
						continue;
					}
					const FVector At = FVector((C.X + 0.5f + S.D.X * 0.5f) * CellSize, (C.Y + 0.5f + S.D.Y * 0.5f) * CellSize, 150.f) + S.Out * 60.f;
					bool bNear = false;
					for (const FVector& L : Lit)
					{
						bNear = bNear || FVector::DistSquared2D(L, At) < 500.f * 500.f;
					}
					if (!bNear)
					{
						Lit.Add(At);
						AddLight(At, Warm, 4.f, 400.f, false, false);
					}
				}
			}
		}
	}
	UE_LOG(LogTemp, Log, TEXT("TWStory: реквизит плана %d, огней %d"), Props.Num(), PlanLights.Num());
}

bool ATWDigGrid::CitadelCapsule(const FTWProp& Pr, FVector& OutA, FVector& OutB, float& OutR) const
{
	const FVector Fwd = FRotator(0.f, Pr.Yaw, 0.f).Vector();
	const FVector Side = FRotator(0.f, Pr.Yaw + 90.f, 0.f).Vector();
	switch (Pr.Type)
	{
	case PropHearth:   OutA -= Side * 30.f; OutB += Side * 30.f; OutR = 34.f; return true;
	case PropSlate:
	case PropNotice: OutA -= Side*32.f; OutB += Side*32.f; OutR = 5.f; return true;
	case PropLedger:
	case PropLetter:
	case PropTags:
	case PropTickets: OutA -= Side*14.f; OutB += Side*14.f; OutR = 21.f; return true;
	case PropShelf:    OutA -= Side * 40.f; OutB += Side * 40.f; OutR = 18.f; return true;
	case PropChest:    OutA -= Side * 20.f; OutB += Side * 20.f; OutR = 24.f; return true;
	case PropWardrobe: OutA -= Side * 28.f; OutB += Side * 28.f; OutR = 26.f; return true;
	case PropWell:     OutR = 62.f; return true;
	case PropWaterStand: OutA -= Side*36.f; OutB += Side*36.f; OutR = 23.f; return true;
	case PropLinenPress: OutA -= Side * 36.f; OutB += Side * 36.f; OutR = 27.f; return true;
	case PropRangeSign: OutA -= Side * 32.f; OutB += Side * 32.f; OutR = 12.f; return true;
	case PropDrain: OutA -= Side * 29.f; OutB += Side * 29.f; OutR = 31.f; return true;
	case PropRoseStandard: OutR = 17.f; return true;
	case PropChainPost: OutR = 15.f; return true;
	case PropEvacCoach: OutA -= Fwd*171.f; OutB += Fwd*171.f; OutR = 66.f; return true;
	case PropTrainHull:
		OutA -= Fwd*FMath::Max(0.f,Pr.Radius-24.f);
		OutB += Fwd*FMath::Max(0.f,Pr.Radius-24.f);
		OutR = 74.f*TWTrain::StoryScale.Y;
		return true;
	case PropTelephoneDesk: OutA -= Fwd*28.f; OutB += Fwd*28.f; OutR = 29.f; return true;
	case PropBaggageScale: OutR = 45.f; return true;
	case PropPenBars:
	case PropPenGate: OutA -= Fwd*100.f; OutB += Fwd*100.f; OutR = 6.f; return true;
	case PropBench:    OutA -= Side * 58.f; OutB += Side * 58.f; OutR = 18.f; return true;
	case PropSacks:    OutR = 36.f; return true;
	case PropPlanter:  OutA -= Fwd * 40.f; OutB += Fwd * 40.f; OutR = 18.f; return true;
	case PropFirewood: OutA -= Fwd * 40.f; OutB += Fwd * 40.f; OutR = 16.f; return true;
	case PropFire:     OutR = 44.f; return true;
	case PropStool:    OutR = 16.f; return true;
	case PropChair:    OutR = 18.f; return true;
	default: return false;
	}
}

void ATWDigGrid::AddCitadelProp(const FTWProp& P, FTWMeshBuilder& Wood, FTWMeshBuilder& Rock, FTWMeshBuilder& Glow, FTWMeshBuilder& Misc) const
{
	const int32 S0 = FMath::FloorToInt(P.Pos.X * 0.37f + P.Pos.Y * 0.71f);
	auto Rnd = [&](int32 Salt) { return Rand01(S0, int32(P.Type), Salt); };
	const FRotator Rot(0.f, P.Yaw, 0.f);
	const FVector Fwd = Rot.Vector();
	const FVector Side = FRotator(0.f, P.Yaw + 90.f, 0.f).Vector();
	const FVector Up(0, 0, 1);
	const FLinearColor WoodC = GTWWoodC, Iron = GTWIron, Burlap = GTWBurlap;
	const FLinearColor Clay(0.42f, 0.25f, 0.15f);
	switch (P.Type)
	{
	case PropTelephoneDesk:
	{
		const FLinearColor Ebony(.045f,.044f,.038f), Brass(.48f,.34f,.15f);
		Wood.AddBox(P.Pos+Up*80,FVector(57,27,3),WoodC);
		for (float X : {-49.f,49.f}) for (float Y : {-22.f,22.f})
			Wood.AddBox(P.Pos+Fwd*X+Side*Y+Up*39,FVector(3,3,39),WoodC);
		const FVector Base = P.Pos+Up*84;
		Misc.AddBox(Base+Up*3,FVector(18,13,4),Ebony);
		Misc.AddPrism(Base+Up*6,Base+Up*31,8.f,5.f,12,Brass);
		Misc.AddPrism(Base-Fwd*13+Up*32,Base+Fwd*13+Up*32,3.f,3.f,8,Ebony);
		for (float X : {-13.f,13.f})
			Misc.AddPrism(Base+Fwd*X+Up*31,Base+Fwd*X+Up*21,3.5f,7.f,10,Ebony);
		Misc.AddBox(Base+Fwd*35,FVector(11,13,1),FLinearColor(.56f,.48f,.32f));
		break;
	}
	case PropBaggageScale:
	{
		const FLinearColor Enamel(.105f,.15f,.15f), Dial(.69f,.62f,.47f);
		Misc.AddBox(P.Pos+Up*8,FVector(37,32,8),Iron);
		Misc.AddBox(P.Pos+Up*19,FVector(39,34,3),Enamel);
		const FVector Stem = P.Pos-Side*35;
		Misc.AddPrism(Stem,Stem+Up*100,5.f,4.f,8,Enamel);
		const FVector Pin = Stem+Up*101;
		Misc.AddPrism(Pin-Side*3,Pin+Side*3,24.f,24.f,24,Enamel);
		Misc.AddPrism(Pin+Side*3,Pin+Side*4,21.f,21.f,24,Dial);
		Misc.AddPrism(Pin+Side*5,Pin+Side*5-Fwd*11+Up*9,1.4f,1.f,7,Iron);
		Wood.AddBox(P.Pos+Up*31+Fwd*8,FVector(16,12,9),WoodC);
		break;
	}
	case PropEvacCoach:
	{
		// Narrow-gauge coach. Keep the platform-side sliding door open for the evacuation.
		const FLinearColor Body(.23f,.26f,.22f), FieldWhite(.64f,.62f,.49f), Roof(.105f,.125f,.13f);
		auto At = [&](float X,float Y,float Z) { return P.Pos+Fwd*X+Side*Y+Up*Z; };
		auto Panel = [&](float X,float Y,float Z,FVector Half,const FLinearColor& Color)
		{
			Misc.AddBox(At(X,Y,Z),Half,Color,1.f,Rot);
		};
		for (float X : {-161.f,161.f})
		{
			Misc.AddPrism(At(X,-48,32),At(X,48,32),7.f,7.f,10,Iron);
			for (float Y : {-34.f,34.f})
				Misc.AddPrism(At(X,Y-4,32),At(X,Y+4,32),26.f,26.f,16,Roof);
		}
		Panel(0,0,52,FVector(236,61,10),Iron);
		Wood.AddBox(At(0,0,69),FVector(239,68,7),WoodC,1.f,Rot);
		Panel(0,-65,142,FVector(234,4,66),Body);
		for (float X : {-231.f,231.f}) Panel(X,0,140,FVector(5,66,66),Body);
		for (float Sign : {-1.f,1.f})
		{
			const float X = Sign*139.f;
			Panel(X,65,108,FVector(94,4,33),Body);
			Panel(X,65,131,FVector(94,5,5),FieldWhite);
			Panel(X,65,201,FVector(94,4,8),Body);
			for (float Rib : {-89.f,0.f,89.f})
				Panel(X+Rib,65,165,FVector(4,5,32),Roof);
			Wood.AddBox(At(X,-42,95),FVector(77,15,5),WoodC,1.f,Rot);
			for (float Y : {-61.f,62.f})
				Panel(Sign*227.f,Y,140,FVector(4,4,66),Iron);
		}
		// Slightly pitched roof, grab rails and two steps below the bright door opening.
		for (float Sign : {-1.f,1.f})
			Misc.AddBox(At(0,Sign*35,213),FVector(242,36,4),Roof,1.f,FRotator(0,P.Yaw,Sign*7.f));
		for (float X : {-42.f,42.f}) Misc.AddPrism(At(X,73,79),At(X,73,163),2.f,2.f,8,FieldWhite);
		Panel(0,82,48,FVector(38,13,3),Roof);
		Panel(0,100,26,FVector(38,9,3),Roof);
		break;
	}
	case PropNotice:
	case PropSlate:
	case PropLetter:
	case PropLedger:
	case PropTags:
	case PropTickets:
	{
		const FLinearColor Paper(.81f,.68f,.45f), Ink(.12f,.075f,.045f), Seal(.39f,.055f,.036f);
		auto Box = [&](FTWMeshBuilder& Mesh, float X, float Y, float Z, FVector Half, FLinearColor Tint)
		{
			Mesh.AddBox(P.Pos + Fwd*X + Side*Y + Up*Z, Half, Tint, 1.f, Rot);
		};
		if (P.Type == PropNotice || P.Type == PropSlate)
		{
			for (float Y : {-30.f,30.f})
				Box(Wood,0,Y,75,FVector(3,3,75),WoodC);
			Box(Wood,0,0,117,FVector(3.5,39,36),WoodC);
			const bool Chalk = P.Type == PropSlate;
			for (float Face : {-1.f,1.f})
			{
				Box(Misc,Face*4,0,117,FVector(.6,27,29),Chalk ? Ink : Paper);
				if (ReadingMaterial && P.PageTile != INDEX_NONE) continue;
				Box(Misc,Face*5,0,137,FVector(.55,16,2),Chalk ? Paper : Seal);
				for (int32 I=0; I<5; ++I)
					Box(Misc,Face*5,-2+(I%3)*1.7f,127-I*7,FVector(.55,12+Rnd(I)*8,1),Chalk ? Paper : Ink);
			}
		}
		else
		{
			for (float X : {-14.f,14.f}) for (float Y : {-26.f,26.f})
				Box(Wood,X,Y,37,FVector(2.7,2.7,37),WoodC);
			Box(Wood,0,0,72,FVector(20,33,3),WoodC);
			if (P.Type == PropLedger)
			{
				Box(Misc,0,0,76,FVector(17,25,1.3),Seal);
				for (float Y : {-12.f,12.f})
				{
					Box(Misc,0,Y,78,FVector(15,11.5,1.4),Paper);
					if (ReadingMaterial && P.PageTile != INDEX_NONE) continue;
					for (int32 I=0; I<5; ++I) Box(Misc,I*4-8,Y,79.6f,FVector(.55,7+Rnd(I)*2,.22),Ink);
				}
			}
			else if (P.Type == PropLetter)
			{
				Box(Misc,-2,-7,75.7f,FVector(14,11,.65),Paper);
				if (!ReadingMaterial || P.PageTile == INDEX_NONE)
					for (int32 I=0; I<4; ++I) Box(Misc,I*4-7,-7,76.5f,FVector(.5,7,.22),Ink);
				Box(Misc,3,15,76,FVector(8,11,.8),Paper*.78f);
				const FVector Wax = P.Pos+Fwd*3.f+Side*15.f+Up*76.8f;
				Misc.AddPrism(Wax,Wax+Up*.9f,2.5f,2.15f,10,Seal);
			}
			else
			{
				Box(Wood,0,0,77,FVector(16,25,2),WoodC*.52f);
				for (float Y : {-25.f,25.f}) Box(Wood,0,Y,80,FVector(17,1.2,4),WoodC);
				for (float X : {-16.f,16.f}) Box(Wood,X,0,80,FVector(1.2,26,4),WoodC);
				for (int32 I=0; I<6; ++I)
				{
					const float X=-7+14*(I%2), Y=-15+15*(I/2);
					Box(Misc,X,Y,81,FVector(5,6,1.5),Paper*(.8f+.18f*Rnd(I)));
					if (ReadingMaterial && P.PageTile != INDEX_NONE) continue;
					Box(Misc,X-2,Y,82.7f,FVector(.8,3,.28),P.Type==PropTags ? Ink : Seal);
				}
			}
		}
		break;
	}
	case PropPenBars:
	case PropPenGate:
	{
		const FLinearColor Wrought(.070f,.089f,.097f), Edge(.16f,.17f,.16f);
		// Each two-metre bay has masonry sockets and through-bolted iron straps.
		for (int32 I = 0; I < 7; ++I)
		{
			const FVector Foot = P.Pos + Fwd*(-96.f + I*28.f);
			const float Radius = I == 0 ? 5.5f : 2.9f;
			Misc.AddPrism(Foot,Foot+Up*215.f,Radius,Radius,8,Wrought);
		}
		for (const float RailHeight : {15.f,86.f,208.f})
		{
			Misc.AddBox(P.Pos+Up*RailHeight,FVector(100.f,3.5f,3.5f), Edge, 1.f, Rot);
		}
		if (P.Type == PropPenGate)
		{
			for (float X : {-91.f,91.f})
				Misc.AddBox(P.Pos+Fwd*X+Up*108.f,FVector(4.f,5.f,104.f),Edge,1.f,Rot);
			Misc.AddBox(P.Pos+Fwd*76.f-Side*7.f+Up*93.f,FVector(20.f,4.f,5.f),Wrought,1.f,Rot);
			Misc.AddBox(P.Pos+Fwd*74.f-Side*11.f+Up*84.f,FVector(6.f,3.f,8.f),FLinearColor(.34f,.21f,.075f),1.f,Rot);
		}
		break;
	}
	case PropFieldLitter:
	{
		const FLinearColor Canvas(.065f,.09f,.072f), Binding(.08f,.052f,.035f);
		for (float Lateral : {-41.f,41.f})
		{
			const FVector Rail = P.Pos + Side*Lateral + Up*4.5f;
			Wood.AddPrism(Rail-Fwd*115.f, Rail+Fwd*115.f, 2.6f,2.6f,8, WoodC);
			for (float Along : {-84.f,-24.f,32.f,84.f})
			{
				Misc.AddBox(Rail+Fwd*Along,FVector(3.f,3.7f,3.f),Binding,1.f,Rot);
			}
		}
		// Low field litter rests on the floor so the kneeling medic can reach across it.
		for (int32 S = -1; S <= 1; S += 2)
		{
			const FVector Edge = P.Pos + Side*(S*40.f) + Up*4.5f;
			const FVector Seam = P.Pos + Up*1.8f;
			Misc.AddQuad(Edge-Fwd*96.f,Edge+Fwd*96.f,Seam+Fwd*96.f,Seam-Fwd*96.f,Canvas,Up);
			for (float Along : {-68.f, 70.f})
			{
				const FVector A = Edge + Fwd*Along + Up*0.4f;
				const FVector B = Seam + Fwd*Along + Up*0.4f;
				Misc.AddQuad(A, A+Fwd*3.f, B+Fwd*3.f, B, Binding, Up);
			}
		}
		break;
	}
	case PropWaterStand:
	{
		const FVector Top = P.Pos + Up*72.f;
		Wood.AddBox(Top,FVector(23,49,3),WoodC,1.f,Rot);
		for (float X : {-17.f,17.f}) for (float Y : {-42.f,42.f})
		{
			Wood.AddBox(P.Pos+Fwd*X+Side*Y+Up*35.f,FVector(3.5f,3.5f,35),WoodC,1.f,Rot);
		}
		const FVector Jug = Top+Side*15.f+Up*3.f;
		Misc.AddPrism(Jug,Jug+Up*16.f,8.f,14.f,12,Clay);
		Misc.AddPrism(Jug+Up*16.f,Jug+Up*28.f,14.f,7.f,12,Clay);
		Misc.AddPrism(Jug+Up*28.f,Jug+Up*32.f,7.f,8.4f,12,Clay);
		Misc.AddPrism(Jug+Up*32.1f,Jug+Up*32.3f,6.5f,6.5f,12,Iron);
		const FVector Handle = Jug+Side*18.f+Up*19.f;
		Misc.AddPrism(Jug+Side*6.f+Up*27.f,Handle,2.2f,2.2f,6,Clay);
		Misc.AddPrism(Handle,Jug+Side*12.f+Up*11.f,2.2f,2.2f,6,Clay);
		for (float Y : {-27.f,-12.f})
		{
			const FVector Cup = Top+Side*Y+Fwd*4.f+Up*3.f;
			Misc.AddPrism(Cup,Cup+Up*9.f,3.9f,5.6f,10,Iron);
			Misc.AddPrism(Cup+Up*9.1f,Cup+Up*9.25f,4.6f,4.6f,10,FLinearColor(.03f,.025f,.02f));
		}
		break;
	}
	case PropDrain:
	{
		const FLinearColor Zinc(.27f,.32f,.30f), Oxide(.23f,.105f,.052f), Water(.085f,.19f,.19f);
		auto At = [&](float X, float Y, float Z) { return P.Pos + Fwd*X + Side*Y + Up*Z; };
		// The brackets tie the downpipe to the wall. The outlet overhangs the basin.
		Misc.AddPrism(At(-23,-19,78), At(-23,-19,196), 8.f, 8.f, 12, Zinc);
		for (float Z : {99.f, 174.f})
		{
			Misc.AddBox(At(-35,-19,Z), FVector(13,13,3), Iron, 1.f, Rot);
			Misc.AddPrism(At(-23,-19,Z-3), At(-23,-19,Z+3), 9.5f, 9.5f, 12, Oxide);
		}
		Misc.AddPrism(At(-23,-19,196), At(-48,-19,210), 8.f, 9.f, 12, Zinc);
		Misc.AddPrism(At(-23,-19,80), At(6,-19,67), 8.f, 6.f, 12, Zinc);
		Misc.AddPrism(At(6,-19,68), At(6,-19,60), 6.f, 7.f, 12, Oxide);
		Rock.AddBox(At(0,0,9), FVector(33,56,9), GTWStone, 1.f, Rot);
		for (float X : {-28.f,28.f})
			Rock.AddBox(At(X,0,24), FVector(5,56,8), GTWStone, 1.f, Rot);
		for (float Y : {-51.f,51.f})
			Rock.AddBox(At(0,Y,24), FVector(23,5,8), GTWStone, 1.f, Rot);
		Misc.AddQuad(At(-23,-46,25), At(23,-46,25), At(23,46,25), At(-23,46,25), Water, Up);
		// The removable grate covers only the outlet half; the open water catches the drips.
		for (float Y = 4.f; Y <= 44.f; Y += 8.f)
			Misc.AddBox(At(0,Y,30), FVector(27,1.8f,1.8f), Iron, 1.f, Rot);
		break;
	}
	case PropRangeLine:
	{
		// A strip of lime breaks up on the dirt. The flush end blocks mark its edge in low light.
		const FLinearColor Lime(.41f, .35f, .22f);
		for (int32 I = 0; I < 5; ++I)
		{
			const float X = -80.f + 40.f * I;
			const FVector Center = P.Pos + Fwd * X + Side * (Rnd(I) - .5f) * 2.f + Up * 2.8f;
			Misc.AddBox(Center, FVector(17.f + Rnd(I+5)*2.f, 4.f, .6f), Lime * (.70f + .3f * Rnd(I+12)), 1.f, Rot);
		}
		for (float X : {-92.f,92.f})
			Wood.AddBox(P.Pos + Fwd*X + Side*8.f + Up*2.f, FVector(4.f,15.f,2.f), WoodC, 1.f, Rot);
		break;
	}
	case PropRangeSign:
	{
		const FLinearColor Plank = TWTint(WoodC,.82f);
		const bool bMedical = P.Charges == 1;
		const FLinearColor Paint = bMedical ? FLinearColor(.32f,.043f,.025f) : FLinearColor(.50f,.40f,.20f);
		for (float Y : {-35.f,35.f})
			Wood.AddBox(P.Pos + Side*Y + Up*58.f, FVector(4,4,58), Plank, 1.f, Rot);
		for (int32 Row = 0; Row < 3; ++Row)
			Wood.AddBox(P.Pos + Up*(85.f + 16.f*Row), FVector(4,49,7.8f), Plank*(1.f-.07f*Row), 1.f, Rot);
		for (float Face : {-1.f,1.f})
		{
			const FVector Center = P.Pos + Fwd*(Face*5.f) + Up*102.f;
			if (bMedical)
			{
				Misc.AddBox(Center, FVector(1,21,21), FLinearColor(.52f,.49f,.37f), 1.f, Rot);
				const FVector Emblem = Center + Fwd*(Face*1.6f);
				Misc.AddBox(Emblem, FVector(.7f,5,16), Paint, 1.f, Rot);
				Misc.AddBox(Emblem, FVector(.8f,16,5), Paint, 1.f, Rot);
			}
			else
			{
				// A pale mine arch matches the timber at the excavation station.
				for (float Y : {-17.f,17.f})
					Misc.AddBox(Center + Side*Y, FVector(1,3,15), Paint, 1.f, Rot);
				Misc.AddBox(Center + Up*15.f, FVector(1,23,3), Paint, 1.f, Rot);
			}
		}
		break;
	}
	case PropDormCot:
	{
		// The mattress edge and pillow keep the same contact heights as the sleep and rise clips.
		const FLinearColor Frame(.105f,.125f,.118f), Ticking(.42f,.39f,.32f), Piping(.31f,.32f,.27f);
		const FLinearColor Wool = FMath::Lerp(FLinearColor(.095f,.135f,.16f), FLinearColor(.155f,.108f,.13f), Rnd(11));
		auto At = [&](float X, float Y, float Z) { return P.Pos + Fwd*X + Side*Y + Up*Z; };
		for (float X : {-94.f,94.f})
		{
			const float Top = X > 0.f ? 77.f : 54.f;
			for (float Y : {-42.f,42.f})
			{
				Misc.AddPrism(At(X,Y,0), At(X,Y,Top), 2.7f, 2.7f, 8, Frame);
				Misc.AddPrism(At(X,Y,Top), At(X,Y,Top+2.5f), 3.2f, 1.8f, 8, Piping);
			}
			Misc.AddPrism(At(X,-42,Top-3), At(X,42,Top-3), 2.7f, 2.7f, 8, Frame);
			for (float Y : {-24.f,0.f,24.f})
				Misc.AddPrism(At(X,Y,36), At(X,Y,Top-3), 1.6f, 1.6f, 8, Frame);
		}
		for (float Y : {-41.f,41.f}) Misc.AddBox(At(0,Y,33), FVector(94,2,3), Frame, 1.f, Rot);
		Wood.AddBox(At(0,0,34), FVector(89,40,2), WoodC, 1.f, Rot);
		Misc.AddBox(At(0,0,41), FVector(90,41,6), Ticking, .98f, Rot);
		// Shallow folds run across the cot. Both edges hang down over the ticking.
		const float Ends[] = {-88.f,-64.f,-39.f,-17.f,8.f,31.f,44.f};
		const float Heights[] = {48.f,50.f,48.5f,51.f,49.f,50.f,49.f};
		for (int32 I=0; I<UE_ARRAY_COUNT(Ends)-1; ++I)
		{
			const float A=Ends[I], B=Ends[I+1], H=Heights[I], J=Heights[I+1];
			Misc.AddQuad(At(A,-40,H), At(B,-40,J), At(B,40,J), At(A,40,H), Wool, Up);
			for (float S : {-1.f,1.f})
				Misc.AddQuad(At(A,S*40,H), At(B,S*40,J), At(B,S*43,J-9), At(A,S*43,H-9), Wool*.83f, Side*S);
		}
		Misc.AddBox(At(35,0,50.2f), FVector(3,40,.8f), Piping, 1.f, Rot);
		Misc.AddBox(At(69,0,51), FVector(18,30,4.7f), FLinearColor(.57f,.54f,.43f), .79f, Rot);
		Wood.AddBox(At(-46,0,13), FVector(31,35,12), TWTint(WoodC,.58f), .98f, Rot);
		Misc.AddBox(At(-46,34,16), FVector(5,1.8f,3), Frame, 1.f, Rot);
		break;
	}
	case PropLinenPress:
	{
		auto At = [&](float X,float Y,float Z) { return P.Pos + Fwd*X + Side*Y + Up*Z; };
		const FLinearColor Birch = TWTint(WoodC,.83f), Canvas(.38f,.37f,.30f), Blanket(.18f,.22f,.22f);
		Wood.AddBox(At(-22,0,58), FVector(2,55,58), Birch, 1.f, Rot);
		for (float Y : {-54.f,54.f}) Wood.AddBox(At(0,Y,58), FVector(24,2,58), Birch, 1.f, Rot);
		for (float Z : {8.f,46.f,84.f,115.f}) Wood.AddBox(At(0,0,Z), FVector(25,55,2), Birch, 1.f, Rot);
		for (int32 Shelf=0; Shelf<3; ++Shelf) for (int32 Stack=0; Stack<2; ++Stack)
		{
			const float Y=Stack==0 ? -26.f : 25.f;
			for (int32 Layer=0; Layer < (Stack==0 ? 3 : 2); ++Layer)
			{
				const float Z=14.f+Shelf*38.f+Layer*6.4f;
				const FLinearColor Color=(Shelf==1 ? Blanket : Canvas)*(.9f + .06f*Layer);
				Misc.AddBox(At(Layer%2 ? 3.f : 0.f,Y,Z), FVector(18,21,3.2f), Color, .93f, Rot);
			}
		}
		break;
	}
	case PropRoseStandard:
	{
		const FLinearColor Wine(.25f,.045f,.075f), Brass(.48f,.29f,.095f);
		Rock.AddBox(P.Pos+Up*6.f,FVector(15,18,6),Iron,.78f,Rot);
		Wood.AddPrism(P.Pos+Up*12.f,P.Pos+Up*186.f,2.8f,2.8f,8,WoodC);
		const FVector Staff = P.Pos+Up*178.f;
		Misc.AddPrism(Staff-Side*33.f,Staff+Side*33.f,2.f,2.f,8,Brass);
		const FVector Cloth = P.Pos+Fwd*3.5f;
		Misc.AddBox(Cloth+Up*135.f,FVector(1,25,40),Wine,1.f,Rot);
		for (int32 S : {-1,1}) Misc.AddBox(Cloth+Side*(S*23.f)+Up*136.f,FVector(1.4f,1,38),Brass,1.f,Rot);
		const FVector Crest = Cloth+Fwd*1.2f+Up*143.f;
		for (int32 Petal=0; Petal<5; ++Petal)
		{
			const float T=2.f*PI*Petal/5.f;
			const FVector At=Crest+(Up*FMath::Cos(T)+Side*FMath::Sin(T))*7.f;
			Misc.AddPrism(At-Fwd*3.f,At+Fwd*3.f,5.6f,4.6f,8,Brass);
		}
		break;
	}
	case PropHearth:
	{
		// очаг у стены: каменная печь с топкой (огонь), полка, вытяжной колпак, котелок на крюке, дрова
		const FLinearColor St = TWTint(GTWStone, 0.9f + 0.2f * Rnd(1));
		Rock.AddBox(P.Pos - Fwd * 8.f + Up * 50.f, FVector(26.f, 58.f, 50.f), St, 1.f, Rot);
		Rock.AddBox(P.Pos - Fwd * 14.f + Up * 150.f, FVector(18.f, 46.f, 50.f), TWTint(St, 0.85f), 0.55f, Rot);    // колпак сужается кверху
		Wood.AddBox(P.Pos + Fwd * 2.f + Up * 103.f, FVector(30.f, 62.f, 3.f), TWTint(WoodC, 0.55f), 1.f, Rot);      // полка
		Misc.AddBox(P.Pos + Fwd * 17.f + Up * 38.f, FVector(2.f, 30.f, 30.f), FLinearColor(0.02f, 0.018f, 0.016f), 1.f, Rot);   // топка
		for (int32 k = 0; k < 5; ++k)
		{
			const FVector B = P.Pos + Fwd * 20.f + Side * (-18.f + k * 9.f) + Up * 12.f;
			Glow.AddPrism(B, B + Up * (16.f + 14.f * Rnd(10 + k)) + Side * (4.f * (Rnd(20 + k) - 0.5f)), 5.f, 0.5f, 5, k % 2 ? FLinearColor(0.5f, 0.26f, 0.05f) : FLinearColor(0.5f, 0.15f, 0.025f));
		}
		Glow.AddBox(P.Pos + Fwd * 19.f + Up * 9.f, FVector(3.f, 24.f, 3.f), FLinearColor(0.9f, 0.25f, 0.04f), 1.f, Rot);   // угли
		Misc.AddPrism(P.Pos + Fwd * 26.f + Up * 44.f, P.Pos + Fwd * 26.f + Up * 58.f, 9.f, 11.f, 9, Iron);              // котелок
		for (int32 k = 0; k < 3; ++k)
		{
			const FVector B = P.Pos + Fwd * 26.f + Side * (64.f + 3.f * k) + Up * (5.f + 9.f * k);
			Wood.AddPrism(B - Fwd * 20.f, B + Fwd * 20.f, 5.f, 5.f, 6, TWTint(WoodC, 0.5f + 0.1f * k));                 // поленья сбоку
		}
		for (int32 k = 0; k < 3; ++k)
		{
			Misc.AddPrism(P.Pos + Side * (-38.f + k * 34.f) + Up * 106.f, P.Pos + Side * (-38.f + k * 34.f) + Up * (116.f + 8.f * Rnd(30 + k)), 6.f, 4.f, 8, Clay);   // горшки на полке
		}
		break;
	}
	case PropShelf:
	{
		// стеллаж у стены: стойки, три полки, посуда, свёртки, книги
		const FLinearColor Board = TWTint(WoodC, 0.6f + 0.15f * Rnd(1));
		for (const float S : { -46.f, 46.f })
		{
			Wood.AddBox(P.Pos + Side * S + Up * 84.f, FVector(13.f, 2.5f, 84.f), Board, 1.f, Rot);
		}
		for (int32 k = 0; k < 4; ++k)
		{
			const float Z = 14.f + k * 50.f;
			Wood.AddBox(P.Pos + Up * Z, FVector(13.f, 46.f, 2.f), Board, 1.f, Rot);
			if (k == 3)
			{
				continue;
			}
			for (int32 j = 0; j < 4; ++j)
			{
				const FVector B = P.Pos + Side * (-34.f + j * 23.f + 4.f * Rnd(k * 7 + j)) + Up * (Z + 2.f);
				const float T = Rnd(40 + k * 5 + j);
				if (T < 0.35f) Misc.AddPrism(B, B + Up * (10.f + 8.f * T), 6.f, 4.f, 8, T < 0.18f ? Clay : TWTint(Clay, 0.6f));
				else if (T < 0.6f) Misc.AddBox(B + Up * 9.f, FVector(8.f, 3.f, 9.f), GTWCloth[(j + k) % 6], 1.f, Rot);            // книга
				else if (T < 0.8f) Misc.AddBox(B + Up * 6.f, FVector(9.f, 9.f, 6.f), Burlap, 0.8f, Rot);                          // мешочек
				else Wood.AddBox(B + Up * 7.f, FVector(9.f, 8.f, 7.f), TWTint(WoodC, 0.8f), 1.f, Rot);                            // шкатулка
			}
		}
		break;
	}
	case PropRug:
	{
		// коврик: тканый, с каймой и полосами
		const FLinearColor A = TWTint(GTWCloth[int32(Rnd(1) * 5.99f)], 0.45f), B = TWTint(GTWCloth[int32(Rnd(2) * 5.99f)], 0.45f);
		auto Rect = [&](float HF, float HS, float Z, const FLinearColor& Col)
		{
			Misc.AddQuad(P.Pos - Fwd * HF - Side * HS + Up * Z, P.Pos + Fwd * HF - Side * HS + Up * Z, P.Pos + Fwd * HF + Side * HS + Up * Z, P.Pos - Fwd * HF + Side * HS + Up * Z, Col, Up);
		};
		Rect(88.f, 62.f, 2.4f, TWTint(A, 0.8f));
		Rect(80.f, 54.f, 2.8f, B);
		Rect(60.f, 36.f, 3.2f, A);
		Rect(34.f, 14.f, 3.6f, TWTint(B, 1.3f));
		break;
	}
	case PropChest:
	{
		const FLinearColor Board = TWTint(WoodC, 0.55f + 0.15f * Rnd(1));
		Wood.AddBox(P.Pos + Up * 19.f, FVector(22.f, 38.f, 19.f), Board, 1.f, Rot);
		Wood.AddBox(P.Pos + Up * 43.f, FVector(22.f, 38.f, 6.f), TWTint(Board, 1.15f), 0.82f, Rot);     // крышка
		for (const float S : { -26.f, 26.f })
		{
			Misc.AddBox(P.Pos + Side * S + Up * 24.f, FVector(22.8f, 2.f, 24.5f), Iron, 1.f, Rot);    // железные полосы
		}
		Misc.AddBox(P.Pos + Fwd * 23.f + Up * 34.f, FVector(1.f, 4.f, 5.f), Iron, 1.f, Rot);          // замок
		break;
	}
	case PropWardrobe:
	{
		const FLinearColor Board = TWTint(WoodC, 0.5f + 0.15f * Rnd(1));
		Wood.AddBox(P.Pos + Up * 94.f, FVector(22.f, 46.f, 94.f), Board, 1.f, Rot);
		Wood.AddBox(P.Pos + Up * 191.f, FVector(25.f, 49.f, 3.f), TWTint(Board, 0.8f), 1.f, Rot);      // карниз
		Wood.AddBox(P.Pos + Fwd * 22.5f + Up * 96.f, FVector(0.8f, 1.f, 84.f), TWTint(Board, 0.5f), 1.f, Rot);   // щель между створками
		for (const float S : { -8.f, 8.f })
		{
			Misc.AddBox(P.Pos + Fwd * 23.5f + Side * S + Up * 100.f, FVector(1.f, 1.5f, 5.f), Iron, 1.f, Rot);  // ручки
		}
		break;
	}
	case PropWell:
	{
		// колодец: каменное кольцо, тёмная вода, стойки с воротом и ведром
		for (int32 k = 0; k < 10; ++k)
		{
			const float A0 = k * 36.f;
			const FVector D = FRotator(0.f, A0, 0.f).Vector();
			Rock.AddBox(P.Pos + D * 50.f + Up * 34.f, FVector(10.f, 17.f, 34.f), Vary(GTWStone, 0.2f, S0, k, 4), 1.f, FRotator(0.f, A0, 0.f));
		}
		Misc.AddPrism(P.Pos + Up * 40.f, P.Pos + Up * 41.f, 44.f, 44.f, 12, FLinearColor(0.01f, 0.014f, 0.02f));    // вода
		const FLinearColor Post = TWTint(WoodC, 0.55f);
		for (const float S : { -58.f, 58.f })
		{
			Wood.AddBox(P.Pos + Side * S + Up * 95.f, FVector(5.f, 5.f, 95.f), Post, 1.f, Rot);
		}
		Wood.AddPrism(P.Pos - Side * 62.f + Up * 150.f, P.Pos + Side * 62.f + Up * 150.f, 6.f, 6.f, 8, TWTint(Post, 0.9f));   // ворот
		Wood.AddBox(P.Pos + Up * 196.f, FVector(34.f, 70.f, 3.f), TWTint(WoodC, 0.45f), 0.6f, Rot);                              // навес
		Misc.AddPrism(P.Pos + Side * 12.f + Up * 150.f, P.Pos + Side * 12.f + Up * 96.f, 0.8f, 0.8f, 4, Burlap);                // верёвка
		Wood.AddPrism(P.Pos + Side * 12.f + Up * 80.f, P.Pos + Side * 12.f + Up * 96.f, 9.f, 11.f, 8, TWTint(WoodC, 0.6f));     // ведро
		Misc.AddBox(P.Pos + Side * 70.f + Up * 150.f, FVector(1.5f, 1.5f, 14.f), Iron, 1.f, Rot);                               // ручка ворота
		break;
	}
	case PropBench:
	{
		// скамья: доска на двух опорах, спинка
		const FLinearColor Board = TWTint(WoodC, 0.6f + 0.2f * Rnd(1));
		Wood.AddBox(P.Pos + Up * 43.f, FVector(15.f, 74.f, 2.5f), Board, 1.f, Rot);
		for (const float S : { -58.f, 58.f })
		{
			Wood.AddBox(P.Pos + Side * S + Up * 20.f, FVector(13.f, 3.f, 20.f), TWTint(Board, 0.8f), 1.f, Rot);
		}
		if (Rnd(2) < 0.6f)
		{
			Wood.AddBox(P.Pos - Fwd * 15.f + Up * 72.f, FVector(1.5f, 74.f, 7.f), Board, 1.f, Rot);
			for (const float S : { -58.f, 58.f })
			{
				Wood.AddBox(P.Pos - Fwd * 15.f + Side * S + Up * 60.f, FVector(2.f, 2.5f, 20.f), TWTint(Board, 0.8f), 1.f, Rot);
			}
		}
		break;
	}
	case PropSacks:
	{
		// мешки с припасами: три-четыре, один сверху, один развязан
		const int32 N = 3 + (Rnd(1) < 0.5f ? 1 : 0);
		for (int32 k = 0; k < N; ++k)
		{
			const FRotator R2(0.f, P.Yaw + k * 77.f + 30.f * Rnd(10 + k), 0.f);
			const FVector B = k == 3 ? P.Pos + Up * 30.f : P.Pos + FRotator(0.f, P.Yaw + k * 120.f, 0.f).Vector() * 20.f;
			Misc.AddBox(B + Up * 16.f, FVector(19.f, 15.f, 16.f), Vary(Burlap, 0.2f, S0, k, 5), 0.72f, R2);
			Misc.AddBox(B + Up * 34.f, FVector(4.f, 4.f, 3.f), TWTint(Burlap, 0.7f), 1.f, R2);     // завязка
		}
		break;
	}
	case PropPlanter:
	{
		// ящик с землёй и светящимися грибами у стены (длинной стороной вдоль Fwd)
		Wood.AddBox(P.Pos + Up * 14.f, FVector(52.f, 15.f, 14.f), TWTint(WoodC, 0.5f + 0.15f * Rnd(1)), 1.f, Rot);
		Misc.AddBox(P.Pos + Up * 27.f, FVector(48.f, 12.f, 2.f), FLinearColor(0.035f, 0.028f, 0.02f), 1.f, Rot);
		for (int32 k = 0; k < 5; ++k)
		{
			const FVector M = P.Pos + Fwd * (-40.f + k * 20.f + 6.f * Rnd(10 + k)) + Side * (6.f * (Rnd(20 + k) - 0.5f)) + Up * 28.f;
			TWAddMushroom(Misc, Glow, M, FRotator(0.f, k * 70.f, 0.f).Vector() * 0.2f, 9.f + 9.f * Rnd(30 + k), 4.5f + 2.f * Rnd(40 + k),
				(k % 2 ? FLinearColor(0.25f, 1.f, 0.6f) : FLinearColor(0.45f, 0.5f, 1.f)) * 0.14f, Rnd(50 + k));
		}
		break;
	}
	case PropFirewood:
	{
		// поленница у стены
		for (int32 r = 0; r < 4; ++r)
		{
			for (int32 k = 0; k < 7 - r; ++k)
			{
				const FVector B = P.Pos + Fwd * (-42.f + k * 14.f + r * 7.f) + Up * (7.f + r * 12.f);
				Wood.AddPrism(B - Side * 15.f, B + Side * 15.f, 6.5f, 6.5f, 6, Vary(TWTint(WoodC, 0.6f), 0.25f, S0, r * 9 + k, 6), Rnd(r * 9 + k));
			}
		}
		break;
	}
	case PropFire:
	{
		// горящий завал: обугленные балки, угли, языки пламени
		if (PlanChar(WorldToCell(GetActorLocation()+P.Pos)) == TEXT('y'))
		{
			for (int32 K=0; K<11; ++K)
			{
				const FVector Base = P.Pos + Side*(K-5)*14.f - Fwd*8.f;
				const float FlameHeight = 100.f + 116.f*Rnd(K+44);
				const FVector Mid = Base + Up*FlameHeight*.51f + Side*11.f;
				Glow.AddPrism(Base,Mid,14.f,8.f,5,FLinearColor(.11f,.012f,.0004f));
				Glow.AddPrism(Mid,Base + Up*FlameHeight - Side*8.f,8.f,.6f,5,FLinearColor(.075f,.007f,.0003f));
			}
		}
		for (int32 k = 0; k < 5; ++k)
		{
			const FRotator R2(8.f + 20.f * Rnd(k), P.Yaw + k * 71.f, 0.f);
			Wood.AddBox(P.Pos + R2.Vector() * 6.f + Up * (8.f + 6.f * k), FVector(46.f - 5.f * k, 5.f, 5.f), FLinearColor(0.06f, 0.05f, 0.045f), 1.f, R2);
		}
		Glow.AddPrism(P.Pos + Up * 2.f, P.Pos + Up * 5.f, 40.f, 30.f, 9, FLinearColor(0.8f, 0.2f, 0.03f));     // угли
		for (int32 k = 0; k < 9; ++k)
		{
			const FVector B = P.Pos + FRotator(0.f, k * 40.f + 30.f * Rnd(10 + k), 0.f).Vector() * (8.f + 22.f * Rnd(20 + k)) + Up * 8.f;
			const float Hh = 40.f + 60.f * Rnd(30 + k);
			Glow.AddPrism(B, B + Up * Hh + FVector(8.f * (Rnd(40 + k) - 0.5f), 8.f * (Rnd(50 + k) - 0.5f), 0.f), 8.f + 5.f * Rnd(60 + k), 0.4f, 5,
				k % 3 == 0 ? FLinearColor(0.6f, 0.42f, 0.1f) : (k % 3 == 1 ? FLinearColor(0.6f, 0.24f, 0.04f) : FLinearColor(0.5f, 0.11f, 0.02f)));
		}
		break;
	}
	case PropWallLamp:
	{
		// фонарь на кронштейне (стена — позади, за -Fwd)
		const FIntPoint MountCell = WorldToCell(GetActorLocation() + P.Pos - Fwd * (CellSize * 0.55f));
		if (KindAt(MountCell) == PkCut)
		{
			// A cutaway wall needs a visible support up to the original bracket.
			const float PostHalfHeight = (214.f - CitadelCutWallHeight) * 0.5f;
			Misc.AddBox(P.Pos - Fwd * 2.f + Up * (CitadelCutWallHeight + PostHalfHeight),
				FVector(3.f, 3.f, PostHalfHeight), Iron, 1.f, Rot);
			Misc.AddBox(P.Pos - Fwd * 5.f + Up * (CitadelCutWallHeight + 2.f),
				FVector(8.f, 7.f, 2.f), Iron, 1.f, Rot);
		}
		Misc.AddBox(P.Pos + Fwd * 16.f + Up * 214.f, FVector(18.f, 1.2f, 1.2f), Iron, 1.f, Rot);
		Misc.AddPrism(P.Pos + Fwd * 4.f + Up * 190.f, P.Pos + Fwd * 28.f + Up * 213.f, 0.8f, 0.8f, 4, Iron);         // подкос
		const FVector L = P.Pos + Fwd * 32.f + Up * 190.f;
		Misc.AddPrism(L + Up * 22.f, L + Up * 16.f, 0.5f, 0.5f, 4, Iron);
		Misc.AddPrism(L, L + Up * 2.f, 6.f, 6.f, 8, Iron);
		Glow.AddPrism(L + Up * 2.f, L + Up * 14.f, 4.4f, 3.8f, 8, FLinearColor(1.f, 0.62f, 0.2f));
		Misc.AddPrism(L + Up * 14.f, L + Up * 19.f, 6.5f, 1.5f, 8, Iron);
		break;
	}
	case PropClothesline:
	{
		// верёвка от стены до стены (вдоль Fwd, длина — Charges см) с бельём
		const float Len = static_cast<float>(P.Charges);
		const FVector A = P.Pos - Fwd * (Len * 0.5f) + Up * 222.f, B = P.Pos + Fwd * (Len * 0.5f) + Up * 222.f;
		const int32 Seg = 6;
		FVector Prev = A;
		for (int32 k = 1; k <= Seg; ++k)
		{
			const float T = static_cast<float>(k) / Seg;
			const FVector Pt = FMath::Lerp(A, B, T) - Up * (18.f * FMath::Sin(T * PI));
			Misc.AddPrism(Prev, Pt, 0.7f, 0.7f, 4, TWTint(Burlap, 0.8f));
			Prev = Pt;
		}
		const int32 N = FMath::Clamp(FMath::RoundToInt(Len / 70.f), 2, 7);
		for (int32 k = 0; k < N; ++k)
		{
			const float T = (k + 0.5f + 0.3f * (Rnd(10 + k) - 0.5f)) / N;
			const FVector Top = FMath::Lerp(A, B, T) - Up * (18.f * FMath::Sin(T * PI) + 1.f);
			const float HW = 16.f + 12.f * Rnd(20 + k), HH = 22.f + 22.f * Rnd(30 + k);
			const FLinearColor Col = TWTint(GTWCloth[int32(Rnd(40 + k) * 5.99f)], 0.5f);
			Misc.AddQuad(Top - Fwd * HW, Top + Fwd * HW, Top + Fwd * (HW * 0.92f) - Up * (2.f * HH), Top - Fwd * (HW * 0.92f) - Up * (2.f * HH), Col, Side);
			Misc.AddQuad(Top - Fwd * HW + Side * 0.6f, Top + Fwd * HW + Side * 0.6f, Top + Fwd * (HW * 0.92f) - Up * (2.f * HH) + Side * 0.6f, Top - Fwd * (HW * 0.92f) - Up * (2.f * HH) + Side * 0.6f, TWTint(Col, 0.8f), -Side);
		}
		break;
	}
	default:
		break;
	}
}

void ATWDigGrid::GetStallSpots(TArray<FVector>& OutPos, TArray<FVector>& OutFace) const
{
	const FVector Org = GetActorLocation() * FVector(1, 1, 0);
	for (const FTWProp& P : Props)
	{
		if (P.Type != PropStall)
		{
			continue;
		}
		const FVector Fwd = FRotator(0.f, P.Yaw, 0.f).Vector();
		FVector Spot = Org + P.Pos - Fwd * 62.f;
		if (!IsOpen(WorldToCell(Spot)))
		{
			Spot = Org + P.Pos + Fwd * 62.f;   // позади стена — встаёт с другой стороны
			OutFace.Add(-Fwd);
		}
		else
		{
			OutFace.Add(Fwd);
		}
		OutPos.Add(Spot);
	}
}
