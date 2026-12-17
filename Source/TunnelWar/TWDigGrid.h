#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TWTypes.h"
class UMaterialInstanceDynamic;
class UTexture;
#include "TWDigGrid.generated.h"

class UProceduralMeshComponent;
class UStaticMeshComponent;
class UStaticMesh;
class UMaterialInterface;
class FTWMeshBuilder;

DECLARE_MULTICAST_DELEGATE_OneParam(FTWOnCellDug, const FIntPoint& /*Cell*/);

/**
 * Изменение одной клетки затрагивает лишь часть шахты
 * Пол и стенки собраны по участкам, чтобы при копании не перестраивать всю карту
 * У соседних клеток общая граница, внутренние грани не видны
 */
UCLASS()
class TUNNELWAR_API ATWDigGrid : public AActor
{
	GENERATED_BODY()

public:
	ATWDigGrid();


	UPROPERTY(EditAnywhere, Category = "Grid")
	int32 Width = 64;

	UPROPERTY(EditAnywhere, Category = "Grid")
	int32 Height = 64;

	UPROPERTY(EditAnywhere, Category = "Grid")
	float CellSize = 200.f;

	UPROPERTY(EditAnywhere, Category = "Grid")
	float WallHeight = 320.f;

	// Время в секундах для одного бойца на одну клетку
	UPROPERTY(EditAnywhere, Category = "Grid")
	float DigTime = 1.5f;

	// Чем дороже вход в породу, тем чаще поиск пути выберет обход
	UPROPERTY(EditAnywhere, Category = "Grid")
	int32 DigPathPenalty = 40;

	UPROPERTY(EditAnywhere, Category = "Grid")
	int32 Seed = 1337;


	void BuildMap();
	/** своя карта сюжета по плану (строки: # порода, h стена дома с фасадом, . пол, + дверной проём,
	 *  m прилавок, t стол, s табурет, b кровать, c стул, f кормушка, x ящики, o бочка, l фонарь, g грибная грядка,
	 *  A–Z — метки мест на полу). Вызвать до BuildMap. */
	void SetPlan(const TArray<FString>& Rows) { PlanRows = Rows; }
	bool IsStoryMap() const { return PlanRows.Num() > 0; }
	void CloseStoryHouse(FIntPoint First, FIntPoint Last);
	bool IsUnderStoryRoof(FIntPoint Cell) const { return ClosedRoom.Contains(Cell); }
	bool HasClosedRoom() const { return ClosedRoom.Width() > 0; }
	bool IsStoryInterior(const FIntPoint& Cell) const;
	bool SlideStoryWardrobe(const FIntPoint& Cell, float CellsX, float Seconds, class ATWUnit* Pusher = nullptr);
	bool StartStoryRockfall(const FIntPoint& Cell);
	bool TraceStoryDoor(const FVector& Origin, const FVector& Direction, FIntPoint& OutCell) const;
	bool IsStoryDoorOpen(const FIntPoint& Cell) const;
	bool CanReachStoryDoor(const FIntPoint& Cell, const FVector& From) const;
	bool ToggleStoryDoor(const FIntPoint& Cell);
	bool WaitForStoryDoor(const FVector& From, const FVector& To);
	/** Клетка метки плана (A–Z); (-1,-1) — нет такой. */
	FIntPoint GetPlanMark(TCHAR Letter) const { const FIntPoint* C = PlanMarks.Find(static_cast<int32>(Letter)); return C ? *C : FIntPoint(-1, -1); }

	bool IsInside(const FIntPoint& Cell) const;
	ETWCell GetCell(const FIntPoint& Cell) const;
	bool IsOpen(const FIntPoint& Cell) const { return GetCell(Cell) == ETWCell::Open; }
	bool IsExcavatedPlanCell(const FIntPoint& Cell) const;
	FIntPoint GetSize() const { return FIntPoint(Width, Height); }

	FIntPoint WorldToCell(const FVector& WorldLocation) const;
	FVector CellToWorld(const FIntPoint& Cell) const;

	/** Добавить прогресс копания. true — клетка уже свободна. */
	bool AddDigProgress(const FIntPoint& Cell, float Amount);
	bool AddDigProgress(const FIntPoint& Cell, float Amount, bool bDynamite);

	/** Путь A*; может проходить сквозь породу (юнит её прокопает). */
	bool FindPath(const FIntPoint& From, const FIntPoint& To, TArray<FIntPoint>& OutPath,
		const FVector* StartPos = nullptr, const FVector* EndPos = nullptr) const;

	/** Клетка под лучом мыши: первая порода на пути луча, иначе клетка пола. Без физики. */
	bool TraceCellUnderRay(const FVector& Origin, const FVector& Direction, FIntPoint& OutCell) const;

	/** Не загораживает ли порода линию между точками (для стрельбы и обзора). */
	bool HasLineOfSight(const FVector& From, const FVector& To) const;

	/** Ближайшие свободные клетки вокруг Center (для расстановки отряда). */
	void CollectOpenCellsNear(const FIntPoint& Center, int32 Count, TArray<FIntPoint>& OutCells) const;

	/** Случайная свободная клетка, далёкая от обеих баз (для волн орков). */
	bool FindRemoteOpenCell(FRandomStream& Rng, int32 MinDistanceFromBases, FIntPoint& OutCell) const;

	FIntPoint GetBaseCell(ETWFaction Faction) const;
	/** Путь бронепоезда к базе: откуда въезжает (за краем карты), где встаёт, направление. */
	void GetTrainPath(ETWFaction Faction, FVector& OutStart, FVector& OutStop, FVector& OutDir) const;
	/** Клетка рельсового тоннеля бронепоезда от края карты до базы. */
	bool IsTrainRail(const FIntPoint& Cell) const;
	const TArray<FIntPoint>& GetPointCells() const { return PointCells; }

	FVector GetWorldMin() const;
	FVector GetWorldMax() const;

	FTWOnCellDug OnCellDug;

	// Антураж шахты: реквизит, укрытия
	struct FTWProp
	{
		FVector Pos = FVector::ZeroVector;
		float Yaw = 0.f;
		uint8 Type = 0;
		bool bBuilt = false;
		float Radius = 50.f;
		float Cover = 1.f;   // множитель попадания по тому, кто за ним (1 — не укрытие)
		int32 Charges = 0;   // ящик с добычей: 1 — не вскрыт; ящик снабжения: сколько раз ещё пополнить
		uint8 Lid = 0;       // крышка ящика: 0 — на месте, 1 — в руках бойца (рисует он), 2 — лежит на полу (LidPos/LidYaw)
		float LidYaw = 0.f;
		int32 PageTile = INDEX_NONE;
		FVector LidPos = FVector::ZeroVector;   // в осях сетки, как Pos
	};
	/** Крышка ящика: 1 — боец её держит (с ящика убрать), 2 — бросил на пол в WorldPos с поворотом Yaw. */
	void SetPropLid(int32 Index, uint8 State, const FVector& WorldPos = FVector::ZeroVector, float Yaw = 0.f);
	enum EPropType : uint8 { PropCrates = 1, PropCart, PropBarrel, PropExplosiveBarrel, PropSandbags, PropOrePile, PropBones, PropMushrooms, PropLantern, PropWire, PropScorch, PropLoot, PropSupply,
		// цитадель сюжета (план карты)
		PropStall, PropTable, PropStool, PropBed, PropChair, PropFeeder, PropFacade, PropDoorway,
		// дом и улица
		PropHearth, PropShelf, PropRug, PropChest, PropWardrobe, PropWell, PropBench, PropSacks, PropPlanter, PropFirewood, PropFire, PropWallLamp, PropClothesline,
		PropFieldLitter, PropWaterStand, PropRoseStandard, PropPenBars, PropPenGate,
		PropNotice, PropSlate, PropLetter, PropLedger, PropTags, PropTickets, PropEvacCoach, PropTelephoneDesk, PropBaggageScale, PropDrain,
		PropDormCot, PropLinenPress, PropRangeLine, PropRangeSign, PropArmoredCoach, PropArmoredTrain, PropTrainHull, PropCoachInterior, PropChainPost };
	FVector PlaceReadingProp(const FIntPoint& Cell, const FString& Kind, int32 Tile);
	void CloseEvacCoach() { bCoachClosing = true; }
	bool StartStoryTrainArrival(const FIntPoint& Berth);
	bool StartStoryTrainDeparture(const FIntPoint& Berth);
	bool IsStoryTrainStopped(const FIntPoint& Berth) const;
	bool HasStoryTrainDeparted(const FIntPoint& Berth) const;
	USceneComponent* GetStoryTrainBody(const FIntPoint& Berth) const;
	bool GetStoryTrainDoor(const FIntPoint& Berth, FVector& OutWorld, int32 DoorIndex=0) const;
	bool SetStoryTrainInterior(const FIntPoint& Berth, bool bInside=true);
	void SetStoryLantern(const FVector& Position, USceneComponent* Carrier);
	void SetStoryCargo(bool bLitter, const FVector& Position, float Yaw, USceneComponent* Carrier, bool bHide, bool bServiceRifle = false);
	void HangStoryBeam(const FVector& Position);
	void HangStoryChain(const FVector& Ground);
	bool GetStoryChainGrip(const FVector& Ground, FVector& OutGrip) const;
	void DropStoryBeam();
	bool HasStoryBeamLanded() const { return bStoryBeamLanded; }
	/** сиденье рядом с точкой (лавка у стола, табурет, стул, край кровати, скамья): где сидеть, куда лицом, куда встать. */
	bool FindSeat(const FVector& Near, int32 SeatIndex, FVector& OutPos, FVector& OutFace, FVector& OutExit) const;
	/** Места продавцов за прилавками (мир) и куда им смотреть — на покупателей. */
	void GetStallSpots(TArray<FVector>& OutPos, TArray<FVector>& OutFace) const;
	/** Ближайшая взрывная бочка в радиусе: превращается в воронку, чанк перестраивается. */
	bool PopExplosiveNear(const FVector& P, float Radius, FVector& OutPos);
	float GetCoverAt(const FVector& Target, const FVector& From) const;
	bool FindCoverSpot(const FVector& Me, const FVector& Threat, float MaxDist, FVector& OutSpot) const;
	const TArray<FTWProp>& GetProps() const { return Props; }
	/** Ближайший ящик (добыча / снабжение) с зарядами в радиусе; INDEX_NONE — нет. Позиция — мировая. */
	int32 FindChargedProp(const FVector& Where, uint8 Type, float Radius, FVector* OutPos = nullptr) const;
	/** Взять один заряд ящика (вскрыть / порыться); чанк перестраивается. */
	bool UseProp(int32 Index);
	/** Выталкивание из твёрдого реквизита (ящики, вагонетки, бочки, мешки): куда и насколько сдвинуть точку. */
	FVector PropPushOut(const FVector& WorldPos, float BodyRadius, int32 IgnoreProp = INDEX_NONE) const;
	/** реквизит поперёк отрезка From->To (с запасом BodyRadius) — ближний по ходу (OutProp) и точка обхода у его
	 *  свободного конца (OutVia). false — путь чист. bOutClimb — обойти негде (мешки от стены до стены), но через него перелезают. */
	bool PropBlocking(const FVector& From, const FVector& To, float BodyRadius, int32& OutProp, FVector& OutVia, bool& bOutClimb) const;
	/** Расстояние от точки до поверхности реквизита (по его форме столкновения); < 0 — внутри. */
	float PropDistance(int32 Index, const FVector& WorldPos) const;
	/** направление от предмета к точке (в плоскости) и можно ли через него перелезть. */
	FVector PropAway(int32 Index, const FVector& WorldPos) const;
	bool PropClimbable(int32 Index) const;
	/** Стены «пухнут» в проход: вектор, на который надо отодвинуть бойца от породы (Clearance — от края клетки). */
	FVector WallPushOut(const FVector& WorldPos, float Clearance) const;
	/** Форма столкновения реквизита: отрезок A-B (мир) и радиус; false — сквозь него можно ходить. */
	bool PropCapsule(const FTWProp& Pr, FVector& OutA, FVector& OutB, float& OutR) const;
	bool HasLineOfSightCells(const FIntPoint& A, const FIntPoint& B) const;
	/** Места для отряда у точки: сперва за укрытиями (со стороны, противоположной Dir), потом у стен впереди,
	 *  остальные — шеренга поперёк Dir. OutCover[i] — место в укрытии. */
	bool PointAtCover(const FVector& Floor, FVector& Facing) const;
	void CollectFormationSpots(const FVector& Center, const FVector& Dir, int32 N, TArray<FVector>& Out, TArray<bool>& OutCover, int32 Rows = 1, bool bSeekCover = true) const;
	/** Инженер построил укрытие (мешки / колючку) в клетке. false — клетка занята или закрыта. */
	bool AddBuiltProp(const FVector& WorldPos, uint8 Type, float Yaw);
	/** Можно ли строить в клетке: открыта, не база/точка, нет мешков/колючки. */
	bool CanBuildAt(const FIntPoint& Cell) const;
	/** Поместится ли постройка с габаритом (полудлина вдоль Yaw, полуширина поперёк) в точке — не в стену и не в другой реквизит. */
	bool CanPlaceFootprint(const FVector& WorldPos, float Yaw, float HalfFwd, float HalfSide) const;
	/** Воронка от взрыва (обгорелое пятно на полу). */
	void AddScorchAt(const FVector& WorldPos);
	/** Колючая проволока рядом (замедляет, ранит гулей). */
	bool IsWireNear(const FVector& WorldPos, float Radius = 75.f) const;

	// Туман войны
	void SetFogTexture(UTexture* Fog);
	void SetChunkExplored(int32 ChunkIndex, bool bExplored);
	int32 GetChunkCount() const { return Chunks.Num(); }
	int32 GetChunkIndexOfCell(const FIntPoint& Cell) const { return ChunkIndexOf(Cell); }

protected:
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

private:
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> StoryLantern;
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> StoryCargo[2];
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> StoryServiceRifle;
	UPROPERTY() TObjectPtr<UStaticMesh> ServiceRifleMesh;
	TWeakObjectPtr<USceneComponent> CargoCarrier[2];
	void UpdateStoryCargoGrip(int32 Slot);
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> StoryBeam;
	float BeamDropTime = -1.f;
	bool bStoryBeamLanded = false;
	float BeamStartZ = 0.f;
	int32 ToIndex(const FIntPoint& Cell) const { return Cell.Y * Width + Cell.X; }
	FIntPoint Mirror(const FIntPoint& Cell) const { return FIntPoint(Width - 1 - Cell.X, Height - 1 - Cell.Y); }
	void CarveRoom(const FIntPoint& Center, int32 Radius);

	void CreateChunks();
	void RebuildChunk(int32 ChunkIndex);
	int32 ChunkIndexOf(const FIntPoint& Cell) const;
	bool IsSolid(const FIntPoint& Cell) const;

	// Соседние клетки должны получить одинаковое смещение общей вершины, иначе между ними будет щель
	bool IsFixedRockCorner(int32 CX, int32 CY) const;
	FVector CornerTop(int32 CX, int32 CY) const;
	FVector CornerMid(int32 CX, int32 CY) const;
	FVector CornerBottom(int32 CX, int32 CY) const;
	/** Скругление углов пещеры: выпуклый угол породы срезается, внутренний — заполняется (только вид). */
	FVector CornerRound(int32 CX, int32 CY) const;

	// Декор пещер (сталагмиты, валуны, кристаллы, крепи, факелы) — часть меша чанка, без лишних draw call'ов
	void AddCellDecor(const FIntPoint& Cell, FTWMeshBuilder& RockDecor, FTWMeshBuilder& Wood, FTWMeshBuilder& Glow, FTWMeshBuilder& Misc, FTWMeshBuilder& Pages) const;
	void AddReadingPage(const FTWProp& Prop, FTWMeshBuilder& Pages) const;
	void GenerateProps();
	void BuildFromPlan();
	void GeneratePlanProps();
	void CreateStoryDoors();
	void TickStoryDoors(float DeltaSeconds);
	void OpenStoryDoor(const FIntPoint& Cell);
	bool IsStoryDoorConcealed(const FIntPoint& Cell) const;
	struct FStoryDoor
	{
		TWeakObjectPtr<UProceduralMeshComponent> Leaf;
		float Yaw = 0.f;
		float Swing = 1.f;
		bool bOpen = true;
	};
	TMap<FIntPoint, FStoryDoor> StoryDoors;
	TWeakObjectPtr<UProceduralMeshComponent> CoachDoor;
	TSet<FIntPoint> StoryTrainCells;
	FIntRect CoachForegroundCells = FIntRect(0,0,0,0);
	void UpdateCoachForeground(const USceneComponent* Body);
	enum class EPlatformMotion : uint8 { Waiting, Arriving, Opening, Stopped, Closing, Leaving, Departed };
	struct FPlatformTrain
	{
		TWeakObjectPtr<USceneComponent> Body;
		TWeakObjectPtr<USceneComponent> EngineBody;
		TWeakObjectPtr<UProceduralMeshComponent> Door, CabDoor;
		TWeakObjectPtr<UProceduralMeshComponent> Cutaway, TunnelCover;
		TWeakObjectPtr<UProceduralMeshComponent> GateNegative, GatePositive;
		float GateOffset = 0.f, GateOpening = 0.f;
		double GateRunSeconds = 0.;
		TArray<TWeakObjectPtr<USceneComponent>> InteriorLights;
		TArray<int32> Hull;
		TArray<float> HullLocalX;
		TSet<FIntPoint> WreckCells;
		EPlatformMotion Motion = EPlatformMotion::Stopped;
		FVector BerthPosition = FVector::ZeroVector;
		float Offset = 0.f, DepartureStop = 0.f, Speed = 0.f;
		float Opening = 1.f;
		float ChugTimer = 0.f;
		bool bEngine = false;
		bool bInteriorView = false;
	};
	TMap<FIntPoint,FPlatformTrain> PlatformTrains;
	struct FStoryChainGrip
	{
		TWeakObjectPtr<UProceduralMeshComponent> Mesh;
		FVector Local = FVector::ZeroVector;
	};
	TMap<FIntPoint,FStoryChainGrip> StoryChainGrips;
	void TickPlatformTrains(float DeltaSeconds);
	void MovePlatformTrain(FPlatformTrain& Train, float Offset);
	void PoseStoryWreck(FPlatformTrain& Train, float Offset);
	void SetPlatformTrainDoors(FPlatformTrain& Train, float Opening);
	FVector CoachDoorClosedAt = FVector::ZeroVector;
	float CoachDoorTravel = 100.f;
	float CoachDoorOpen = 1.f;
	bool bCoachClosing = false;
	// цитадель — дома с крышами, комнаты в разрезе, свет
	enum : uint8 { PkRock = 0, PkStreet, PkRoom, PkHouse, PkCut, PkDoor };
	struct FTWHouse { FIntPoint Min = FIntPoint(0, 0); FIntPoint Size = FIntPoint(1, 1); float Eave = 240.f; float Ridge = 320.f; uint8 Roof = 0; uint8 Wall = 0; };
	struct FTWPlanLight { FVector Pos = FVector::ZeroVector; FLinearColor Color = FLinearColor::White; float Intensity = 10.f; float Radius = 600.f; bool bFlicker = false; };
	struct FTWFlicker { TWeakObjectPtr<class UPointLightComponent> Light; float Base = 0.f; float Phase = 0.f; };
	TArray<uint8> PlanKind;
	TArray<FTWHouse> Houses;
	FIntRect ClosedRoom = FIntRect(0, 0, 0, 0);
	TArray<FTWPlanLight> PlanLights;
	TArray<FTWFlicker> Flickers;
	uint8 KindAt(const FIntPoint& C) const;
	void BuildPlanKinds();
	void AddHouse(const FTWHouse& H, FTWMeshBuilder& Wood, FTWMeshBuilder& Rock, FTWMeshBuilder& Glow, FTWMeshBuilder& Misc) const;
	void AddFacade(const FVector& Mid, const FVector& Out, float E, int32 CX, int32 CY, int32 DX, int32 DY,
		FTWMeshBuilder& Wood, FTWMeshBuilder& Rock, FTWMeshBuilder& Glow, FTWMeshBuilder& Misc) const;
	void AddCutWall(const FIntPoint& C, FTWMeshBuilder& Wood, FTWMeshBuilder& Rock) const;
	void AddCitadelProp(const FTWProp& P, FTWMeshBuilder& Wood, FTWMeshBuilder& Rock, FTWMeshBuilder& Glow, FTWMeshBuilder& Misc) const;
	bool CitadelCapsule(const FTWProp& Pr, FVector& OutA, FVector& OutB, float& OutR) const;
	enum class EFurnitureApproach : uint8 { NoFurniture, NoSpace, Found };
	EFurnitureApproach FindFurnitureApproach(const FVector& Click, const FVector& Direction, FVector& OutSpot) const;
	TArray<FString> PlanRows;
	TMap<int32, FIntPoint> PlanMarks;
	TCHAR PlanChar(const FIntPoint& Cell) const;
	void AddProp(const FTWProp& P, FTWMeshBuilder& Wood, FTWMeshBuilder& Rock, FTWMeshBuilder& Glow, FTWMeshBuilder& Misc) const;
	bool IsRailCell(const FIntPoint& Cell) const;
	void AddTorch(const FVector& Base, FTWMeshBuilder& Wood, FTWMeshBuilder& Glow) const;
	float DistanceToSpecial(const FIntPoint& Cell) const;
	void LoadMaterials();

	static constexpr int32 ChunkSize = 16;
	int32 ChunksX = 0;
	int32 ChunksY = 0;

	bool bBuilt = false;
	TArray<ETWCell> Cells;
	TArray<uint8> WasDug;
	TArray<float> DigProgress;
	TSet<int32> DirtyChunks;

	FIntPoint BaseCells[2];
	TArray<FIntPoint> PointCells;

	UPROPERTY(VisibleAnywhere, Category = "Grid")
	TObjectPtr<USceneComponent> Root;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UProceduralMeshComponent>> Chunks;

	UPROPERTY(Transient) TObjectPtr<UMaterialInterface> FloorMaterial;
	UPROPERTY(Transient) TObjectPtr<UMaterialInterface> RockMaterial;
	UPROPERTY(Transient) TObjectPtr<UMaterialInterface> CliffMaterial;
	UPROPERTY(Transient) TObjectPtr<UMaterialInterface> WoodMaterial;
	UPROPERTY(Transient) TObjectPtr<UMaterialInterface> GlowMaterial;
	UPROPERTY(Transient) TObjectPtr<UMaterialInterface> MiscMaterial;
	UPROPERTY(Transient) TObjectPtr<UMaterialInterface> ReadingMaterial;
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> FogMIDs;
	bool bTextured = false;

	TArray<FTWProp> Props;
	struct FStoryWardrobeMove
	{
		TWeakObjectPtr<UProceduralMeshComponent> Mesh;
		TWeakObjectPtr<class ATWUnit> Pusher;
		FVector Start = FVector::ZeroVector;
		FVector End = FVector::ZeroVector;
		double PusherStartX = 0.0;
		float Elapsed = 0.f;
		float Duration = 1.f;
		int32 Prop = INDEX_NONE;
		int32 CellIndex = INDEX_NONE;
	};
	FStoryWardrobeMove StoryWardrobe;
	struct FDrainDrip
	{
		TWeakObjectPtr<UProceduralMeshComponent> Drop, Ripple;
		FVector Impact = FVector::ZeroVector;
		float Time = 0.f;
		float Interval = 2.2f;
		int32 Chunk = INDEX_NONE;
		int32 Pulse = 0;
	};
	TArray<FDrainDrip> Drains;
	void CreateDrainDrips();
	void TickDrainDrips(float DeltaSeconds);
	struct FStoryRockfall
	{
		FIntPoint Cell;
		float Elapsed = 0.f;
		TArray<TWeakObjectPtr<UProceduralMeshComponent>, TInlineAllocator<9>> Stones;
	};
	FVector StoryRubbleFacing(const FIntPoint& Cell) const;
	FVector StoryStoneOffset(const FIntPoint& Cell, int32 Stone) const;
	void AddStoryRubble(const FIntPoint& Cell, int32 Stone, FTWMeshBuilder& Rock) const;
	void TickStoryRockfalls(float DeltaSeconds);
	TArray<FStoryRockfall> StoryRockfalls;
	TSet<FIntPoint> SettledStoryRockfalls;
	TMultiMap<int32, int32> PropsByCell;
};
