#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TWTypes.h"
#include "TWTrain.h"
#include "TWFieldProps.generated.h"

class UProceduralMeshComponent;
class UPointLightComponent;
class ATWUnit;

/**
 * Сигнальная ракета офицера: летит дугой к точке, горит 12 с красным огнём —
 * освещает туннель (свет + видно сквозь туман войны) и даёт +15% меткости по целям в круге.
 */
UCLASS()
class TUNNELWAR_API ATWFlare : public AActor
{
	GENERATED_BODY()
public:
	ATWFlare();
	void Launch(ETWFaction InFaction, const FVector& From, const FVector& To);
	virtual void Tick(float DeltaSeconds) override;
	bool IsBurning() const { return bLanded && Burn > 0.f; }
	ETWFaction GetFaction() const { return Faction; }
	static constexpr float Radius = 650.f;
	static constexpr float BurnTime = 12.f;
private:
	UPROPERTY(VisibleAnywhere, Category = "FX") TObjectPtr<UProceduralMeshComponent> Mesh;
	UPROPERTY(VisibleAnywhere, Category = "FX") TObjectPtr<UPointLightComponent> Light;
	ETWFaction Faction = ETWFaction::KingsLeave;
	FVector Start = FVector::ZeroVector, Goal = FVector::ZeroVector;
	float Flight = 0.f, FlightTime = 1.f, Burn = BurnTime, FxTimer = 0.f;
	bool bLanded = false;
};

/**
 * Воткнутое знамя: древко, перекладина, полотнище цвета фракции (колышется).
 * Аура 6 м: свои получают броню до 1/3 макс. здоровья (тратится первой). Забрать — знаменосец подходит.
 */
UCLASS()
class TUNNELWAR_API ATWPlantedBanner : public AActor
{
	GENERATED_BODY()
public:
	ATWPlantedBanner();
	void Init(ETWFaction InFaction, ATWUnit* InOwner);
	virtual void Tick(float DeltaSeconds) override;
	ETWFaction GetFaction() const { return Faction; }
	ATWUnit* GetBearer() const { return Bearer.Get(); }
	static constexpr float AuraRadius = 600.f;
private:
	void BuildMesh(float Phase);
	UPROPERTY(VisibleAnywhere, Category = "FX") TObjectPtr<UProceduralMeshComponent> Mesh;
	ETWFaction Faction = ETWFaction::KingsLeave;
	TWeakObjectPtr<ATWUnit> Bearer;
	float Age = 0.f, RebuildTimer = 0.f;
};

/**
 * Установленное устройство: капкан / растяжка / копьё-ловушка трапера, динамит инженера.
 * Ловушки видит только своя сторона; срабатывают на врага в 60 см (растяжка — на проволоку поперёк прохода).
 * Динамит: фитиль 5 с с искрами, взрыв 3 клетки — рушит породу вокруг и бьёт всех рядом.
 */
enum class ETWDevice : uint8 { BearTrap = 1, Tripwire, Spear, Dynamite };

UCLASS()
class TUNNELWAR_API ATWDevice : public AActor
{
	GENERATED_BODY()
public:
	ATWDevice();
	void Init(ETWDevice InKind, ETWFaction InFaction, ATWUnit* InOwner, float Yaw);
	virtual void Tick(float DeltaSeconds) override;
	ETWDevice GetKind() const { return Kind; }
	ETWFaction GetFaction() const { return Faction; }
private:
	void BuildMesh(bool bSprung);
	void Trigger(ATWUnit* Victim);
	UPROPERTY(VisibleAnywhere, Category = "FX") TObjectPtr<UProceduralMeshComponent> Mesh;
	ETWDevice Kind = ETWDevice::BearTrap;
	ETWFaction Faction = ETWFaction::KingsLeave;
	TWeakObjectPtr<ATWUnit> Owner;
	TWeakObjectPtr<ATWUnit> Held;
	float Age = 0.f, Fuse = 5.f, HoldTimer = 0.f, FxTimer = 0.f, CheckTimer = 0.f;
	bool bSprung = false;
};

/**
 * Станковый пулемёт (инженер, 60 припасов, 8 с): «Максим» на станке со щитком.
 * Бьёт очередями в секторе 70° на 22 м, сильно прижимает к земле. Пустой пулемёт ждёт расчёт.
 * С111: своего стрелка игрок сажает сам (ПКМ по пулемёту), сами садятся только у ИИ;
 * лента на 100 патронов лежит складками на земле справа и втягивается при стрельбе, стреляная выходит слева;
 * кончилась — стрелок меняет ленту (≈3.4 с: вынул пустую, положил новую, заправил, взвёл дважды).
 */
UCLASS()
class TUNNELWAR_API ATWMachineGun : public AActor
{
	GENERATED_BODY()
public:
	ATWMachineGun();
	void Init(ETWFaction InFaction, float Yaw);
	virtual void Tick(float DeltaSeconds) override;
	ETWFaction GetFaction() const { return Faction; }
	/** Место стрелка: за затыльником, поворачивается вместе со стволом (рукоятки — в 37 см перед ним на высоте 38.5). */
	FVector GetSeat() const { return GetActorLocation() + FRotator(0.f, BaseYaw, 0.f).RotateVector(FVector(-6.f, 0.f, 0.f)) + FRotator(0.f, Yaw, 0.f).RotateVector(FVector(-62.f, 0.f, 0.f)); }
	float GetGunYaw() const { return Yaw; }
	/** Только что стрелял (очередь идёт) — стрелок трясётся вместе с пулемётом. */
	bool IsFiring() const { return FireHold > 0.f; }
	ATWUnit* GetGunner() const { return Gunner.Get(); }
	void ReleaseGunner(ATWUnit* U) { if (Gunner.Get() == U) { Gunner = nullptr; } }
	/** С111: приказ игрока — этот боец садится за пулемёт (прежний стрелок встаёт). */
	void AssignGunner(ATWUnit* U);
	static constexpr float Range = 2200.f;
	static constexpr int32 BeltCap = 100;
	static constexpr float BeltDur = 3.4f;
	int32 GetAmmo() const { return Ammo; }
	bool IsChangingBelt() const { return BeltT >= 0.f; }
	float GetBeltChange01() const { return BeltT >= 0.f ? FMath::Clamp(BeltT / BeltDur, 0.f, 1.f) : 0.f; }
	/** Сам ли ищет себе стрелка (ИИ и фон меню); у игрока — только по приказу. */
	bool IsAutoCrew() const;
	/** Самопроверка (-twshot): выставить ленту. */
	void ShotSetAmmo(int32 A) { Ammo = FMath::Clamp(A, 0, BeltCap); if (Ammo <= 0) { BeltT = 0.f; } BuildBelt(); }   // 0 — сразу меняет ленту
private:
	void BuildMesh();
	void BuildBelt();
	UPROPERTY(VisibleAnywhere, Category = "FX") TObjectPtr<UProceduralMeshComponent> Mesh;
	UPROPERTY(VisibleAnywhere, Category = "FX") TObjectPtr<UProceduralMeshComponent> BeltMesh;
	int32 Ammo = BeltCap;
	float BeltT = -1.f;          // смена ленты: сколько секунд идёт (-1 — не идёт)
	float NoTargetT = 0.f;       // сколько нет цели — в затишье меняет неполную ленту
	ETWFaction Faction = ETWFaction::KingsLeave;
	TWeakObjectPtr<ATWUnit> Gunner;
	TWeakObjectPtr<ATWUnit> Aim;
	float BaseYaw = 0.f, Yaw = 0.f, ShotTimer = 0.f, Burst = 0.f, SearchTimer = 0.f, FireHold = 0.f;
	int32 BurstLeft = 0;
};

/**
 * Бронепоезд: выезжает из тоннеля у края карты, тормозит у базы, из бронированного вагона
 * выходят заказанные бойцы, гудок — и уезжает обратно. Паровоз с трубой и дымом, прожектор, вагон с башенкой.
 */
UCLASS()
class TUNNELWAR_API ATWTrain : public AActor
{
	GENERATED_BODY()
public:
	ATWTrain();
	void Init(ETWFaction InFaction, const FVector& InStart, const FVector& InStop, const FVector& InDir, const TArray<ETWUnitClass>& InCargo);
	virtual void Tick(float DeltaSeconds) override;
	ETWFaction GetFaction() const { return Faction; }
	/** 0 — едет к базе, 1 — стоит (высадка), 2 — уезжает. */
	int32 GetState() const { return State; }
	/** Отрезок пути бойца A->B проходит сквозь поезд (с запасом Margin)? Если боец уже стоит на путях — нет (пусть уходит). */
	bool BlocksSegment(const FVector& A, const FVector& B, float Margin) const;
private:
	void BuildMesh();
	UPROPERTY(VisibleAnywhere, Category = "FX") TObjectPtr<UProceduralMeshComponent> Mesh;
	UPROPERTY(VisibleAnywhere, Category = "FX") TObjectPtr<UPointLightComponent> Lamp;
	UPROPERTY(VisibleAnywhere, Category = "FX") TObjectPtr<UPointLightComponent> Firebox;
	/** Бронепоезд крупнее бойцов: весь меш (и точки высадки) в этом масштабе. */
	static constexpr float TrainScale = TWTrain::BattleScale;
	ETWFaction Faction = ETWFaction::KingsLeave;
	FVector Start = FVector::ZeroVector, Stop = FVector::ZeroVector, Dir = FVector::ForwardVector;
	TArray<ETWUnitClass> Cargo;
	int32 State = 0;
	float Speed = 900.f, StateTime = 0.f, SmokeTimer = 0.f, ChugTimer = 0.f, UnloadTimer = 0.f;
	int32 Unloaded = 0;
};

/**
 * Гильзы, гильзы дробовика, патроны и пустые обоймы: вылетают из оружия, отскакивают от пола
 * со звоном, лежат ~25 с и исчезают. Один процедурный меш на всех; перестраивается, пока что-то летит.
 */
UCLASS()
class TUNNELWAR_API ATWCasings : public AActor
{
	GENERATED_BODY()
public:
	ATWCasings();
	/** Kind: 0 — винтовочная гильза, 1 — гильза дробовика, 2 — револьверная гильза, 3 — пустая обойма. */
	void Add(const FVector& Pos, const FVector& Vel, uint8 Kind);
	virtual void Tick(float DeltaSeconds) override;
private:
	struct FItem
	{
		FVector Pos = FVector::ZeroVector, Vel = FVector::ZeroVector;
		FRotator Rot = FRotator::ZeroRotator, Spin = FRotator::ZeroRotator;
		float Life = 0.f;
		uint8 Kind = 0;
		uint8 Bounces = 0;
		bool bRest = false;
	};
	void Rebuild();
	UPROPERTY(VisibleAnywhere, Category = "FX") TObjectPtr<UProceduralMeshComponent> Mesh;
	TArray<FItem> Items;
	float SoundGate = 0.f;
	bool bDirty = false;
};
