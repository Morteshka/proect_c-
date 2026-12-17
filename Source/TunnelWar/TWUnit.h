#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "TWTypes.h"
#include "TWUnit.generated.h"

class ATWDigGrid;
class ATWGameMode;
class UProceduralMeshComponent;
class UBoxComponent;
class USkeletalMeshComponent;
class USkeletalMesh;
class UAnimSequence;
enum class EVisibilityBasedAnimTickOption : uint8;

/**
 * Один скелет на фракцию даёт бойцам общий набор анимаций
 * Детали других классов скрываем через HideBoneByName,
 * чтобы при смене роли не менять скелет модели
 */
UCLASS()
class TUNNELWAR_API ATWUnit : public APawn
{
	GENERATED_BODY()

public:
	ATWUnit();

	void InitUnit(ATWDigGrid* InGrid, ETWFaction InFaction, ETWUnitClass InClass, ETWFaction InLook = ETWFaction::KingsLeave, int32 InVariant = -1);

	// заражение / подавление
	void ReceiveBite(ATWUnit* Biter, float Damage, float Infect);
	void CureInfection(float Amount) { if (!bTurning) { Infection = FMath::Max(0.f, Infection - Amount); } }
	float GetInfection01() const { return Infection; }
	bool IsTurning() const { return bTurning; }
	float GetTurnTimeLeft() const { return TurnTimer; }
	float GetSuppression01() const { return Suppression; }
	void AddSuppression(float Amount);
	void ReduceSuppression(float Amount) { Suppression = FMath::Max(0.f, Suppression - Amount); }
	ETWFaction GetLookFaction() const { return LookFaction; }
	bool IsMovingNow() const { return bMovedThisFrame; }
	bool IsInCover() const { return bInCover; }
	/** поставить на пост за укрытием (после CommandMoveToSpot). */
	void SetCoverPost(const FVector& Dir, bool bLow);
	bool HasCoverPost() const { return bCoverPost; }
	/** Уже стоит на своём посту (дошёл). */
	bool IsOnCoverPost() const;
	/** выглядывает из-за угла (+1 вправо, -1 влево). */
	bool IsPeeking() const { return PeekSide != 0; }
	/** рядом рванул снаряд/граната — пригнуться или бегом в укрытие. */
	void OnNearExplosion(const FVector& Where, float Radius);
	// магазин и перезарядка
	int32 GetAmmo() const { return Ammo; }
	int32 GetMagSize() const { return MagSize; }
	bool IsReloading() const { return ReloadTimer > 0.f; }
	float GetReload01() const { return ReloadTime > 0.f ? 1.f - ReloadTimer / ReloadTime : 0.f; }
	/** Развёрнутый/поднятый щит прикрывает от выстрела с этой стороны (пуля в сталь). */
	bool ShieldStops(const FVector& From) const;
	// способности ролей
	/** Офицер: бинокль — смотрит 1.5 с в сторону точки, помечает врагов в конусе 25° на 15 с (+25% меткости всем по ним). */
	bool AbilityBinoculars(const FVector& Where);
	/** Офицер: сигнальная ракета в точку (2 шт.). */
	bool AbilityFlare(const FVector& Where);
	/** Офицер: свисток. 1 — «Стойко!» (−25% урона), 2 — «Бегом!» (+25% скорости), 3 — «Прицельно!» (+20% меткости, чаще в голову). Общий кд 45 с. */
	bool AbilityWhistle(uint8 Kind);
	/** Знаменосец: воткнуть знамя / забрать (подойти к нему). */
	bool AbilityBanner();
	/** Знаменосец: рывок с алебардой к точке — первого врага на пути насмерть. Кд 20 с. */
	bool AbilityCharge(const FVector& Where);
	void ApplyBuff(uint8 Kind, float Time) { BuffKind = Kind; BuffTimer = Time; }
	uint8 GetBuff() const { return BuffTimer > 0.f ? BuffKind : 0; }
	void Mark(float Time) { MarkedTimer = FMath::Max(MarkedTimer, Time); }
	bool IsMarked() const { return MarkedTimer > 0.f; }
	void Stun(float Time) { StunTimer = FMath::Max(StunTimer, Time); }
	/** Высадка из вагона: прыжок по дуге From -> To (ноги на земле в To), потом присел и встал. */
	void StartDrop(const FVector& From, const FVector& To, float Duration);
	void StartStoryTraverse(const FVector& To, const FVector& FaceTo, float Seconds, const FString& Animation, bool bSlide, float YawOffset = 0.f, bool bSyncAnimation = false, TOptional<float> EndYaw = {});
	bool IsStoryTraversing() const { return !bDead && !bDowned && StoryTraverseLeft > 0.f; }
	bool BoardStoryTrain(USceneComponent* Carriage);
	bool StartTrainWalk(FVector2D LocalXY, float EndYaw, float Seconds, const FString& Animation);
	bool IsTrainWalking() const { return bTrainWalking && IsStoryTraversing(); }
	bool IsRidingStoryTrain(const USceneComponent* Carriage) const { return Carriage && RidingStoryTrain.Get() == Carriage; }
	bool IsDropping() const { return DropTimer > 0.f; }
	/** Прогрев: заранее загрузить модель и анимации класса (без спавна) — чтобы первый боец не давал рывка кадра. */
	static void PreloadVisual(ETWFaction Faction, ETWUnitClass Class, ETWFaction Look, int32 Variant, TArray<UObject*>& OutKeep);
	/** Следующий созданный гуль: 1 — с винтовкой, 0 — голыми руками, -1 — случайно (~35% с винтовкой). */
	static void SetNextGhoulArmed(int32 V) { NextGhoulArmed = V; }
	bool IsGhoulArmed() const { return bGhoulArmed; }
	bool IsStunned() const { return StunTimer > 0.f; }
	/** Схватка «гуль вцепился»: гуль держит бойца ~3 с, тот отпихивает; потом — либо отбросил, либо укус. */
	bool StartGrab(ATWUnit* Victim);
	bool IsPaired() const { return PairTimer > 0.f; }
	float GetArmor01() const { return Stats.MaxHealth > 0.f ? Armor / Stats.MaxHealth : 0.f; }
	float GetWhistleCd() const { return WhistleCd; }
	float GetBinocCd() const { return BinocCd; }
	float GetChargeCd() const { return ChargeCd; }
	int32 GetFlares() const { return Flares; }
	void AddFlares(int32 N) { Flares = FMath::Clamp(Flares + N, 0, 9); }
	void ForceIdleVariation() { IdleVarNext = 0.05f; IdleVarLeft = 0.f; }
	/** Имя бойца: индекс в GTWNameNom/GTWNameAcc своей фракции, -1 — без имени (гули). */
	int32 GetNameIdx() const { return NameIdx; }
	bool HasPlantedBanner() const { return PlantedBanner.IsValid(); }

	/** Приказ идти. bForced = true — игнорировать врагов по пути (приказ игрока). */
	void CommandMoveTo(const FIntPoint& TargetCell, bool bForced = true, const FVector* ExactGoal = nullptr);
	void CommandAttack(ATWUnit* Enemy, bool bUseBayonet = false);
	bool CanOrderBayonet() const;
	bool CanBeBayonetTarget(ETWFaction AttackingFaction) const;
	bool RequiresBayonetOrder() const { return bStoryBayonetOnly || PracticeTarget == EPracticeTarget::Melee; }
	void SetStoryBayonetOnly() { bStoryBayonetOnly = true; SetStoryPassive(true); }
	float GetBayonetReach() const;
#if !UE_BUILD_SHIPPING
	bool IsOrderedBayonetSwing() const { return StrikeTimer > 0.f && bOrderedJab; }
#endif
	void CommandStop();
	void StopMoving();

	/** Щитовик: развернуть/свернуть щит. */
	void ToggleBrace();
	bool IsBraced() const { return bBraced; }

	void TakeHit(float Amount, ATWUnit* Attacker, bool bBlast = false);
	/** Импульс тела, если следующее попадание окажется смертельным (взрыв подбрасывает сильнее пули). */
	void SetHitImpulse(const FVector& Impulse) { PendingImpulse = Impulse; }
	void Heal(float Amount);

	void SetSelected(bool bInSelected);
	// сюжет — гражданские, подростки, имена, анимации по сценарию
	/** Мирный житель: без снаряжения и оружия, не воюет (на него могут напасть). */
	void SetCivilian(bool bOn);
	/** Новобранец в казарме: своя форма и плащ, но без каски, маски и оружия; не воюет. */
	void SetBare();
	/** своя модель по сценарию (SK_Civ_*: горожане, подростки, новобранцы) и набор анимаций «Civ». false — модели нет на диске. */
	bool SetStoryLook(const FString& MeshName);
	bool HasStoryLook() const { return !LookAnimSet.IsEmpty(); }
	const FString& GetStoryLook() const { return StoryLookName; }
	bool WearsSisterHabit() const { return SisterHabit != nullptr; }
	/** Усадить на сиденье (лавка, табурет, край кровати): пока сидит — не идёт и его не выталкивают из мебели. */
	void StorySit(const FVector& SeatPos, const FVector& FaceDir, const FString& AnimKey, float Blend = 0.f);
	void StoryStand(const FVector& ExitPos);
	void WalkAtStorySeat(FVector Destination, float Speed, TOptional<float> EndYaw = {});
	bool IsStorySeated() const { return bStorySeat; }
	/** Не может погибнуть (сюжетные бойцы и герой): урон не опускает здоровье ниже 1. */
	void SetStoryImmortal(bool bOn) { bStoryImmortal = bOn; }
	bool IsStoryImmortal() const { return bStoryImmortal; }
	/** По сценарию стоит без собственной воли: не ищет врагов, не ест, враги его не выбирают целью (гуль над телом до своей сцены). */
	void SetStoryPassive(bool bOn) { bStoryPassive = bOn; if (bOn) { Target = nullptr; } }
	bool IsStoryPassive() const { return bStoryPassive; }
	void GiveGrenades(int32 N) { Grenades += N; }
	void SetStoryPracticeTarget(const FString& Mode);
	/** держит в правой руке книгу (блокнот-подарок). */
	void SetHeldBook(bool bOn);
	bool StartStoryHandshake(ATWUnit* Partner);
	void HoldStoryChain(const FVector& Link, bool bHold);
	bool StartStoryPull(ATWUnit* Sofia, ATWUnit* Roma, const FVector& Sill);
	bool IsStoryPullActive() const { return PullTime >= 0.f; }
	float GetStoryPullTime() const { return PullTime; }
	bool IsShakingHands() const { return HandshakePartner.IsValid(); }
	void SetEvacuationList(bool bOn);
	void StageEvacuationList(ATWUnit* Recipient);
	void PassEvacuationList(ATWUnit* Recipient);
	void PlaceStoryKit(const FVector& ChestTop, float Yaw);
	void SetStoryAttire(const FString& Style);
	void SetStoryCommanderCrest();
	void ApproachStoryKit();
	void AttachStoryKit(bool bWorn);
	/** Убить по сценарию (и «бессмертного» тоже): падает с анимацией смерти, тело остаётся. */
	void StoryKill() { bStoryImmortal = false; bStoryPassive = false; if (!bDead) { Health = 0.f; Die(nullptr); } }
	void StoryPlaceCorpse(const FString& Animation);
	bool StartStoryShieldRescue(ATWUnit& Victim, ATWUnit* Witness = nullptr);
	bool IsStoryShieldRescuing() const { return !bDead && StoryShieldPhase != EStoryShieldPhase::None; }
	bool IsCivilian() const { return bCivilian; }
	/** Игрок не может выделить (массовка, сюжетные персонажи до своей сцены). */
	void SetNoSelect(bool bOn) { bNoSelect = bOn; if (bOn) SetSelected(false); }
	bool IsPlayerSelectable() const { return !bNoSelect; }
	/** Игра в камешки: в этого можно кинуть камень (ПКМ выделенным подростком). */
	void SetStoneTarget(bool bOn) { bStoneTarget = bOn; }
	bool IsStoneTarget() const { return bStoneTarget && !bDead; }
	void SetStoryName(const FString& InName);
	const FString& GetStoryName() const;
	/** Анимация по сценарию: ключ целиком (Wounded_Fall) или действие набора (Throw -> Pistol_Throw). Пусто — снять. */
	void PlayScriptAnim(const FString& InKey, bool bLoop, float Blend = 0.f);
	const FString& GetScriptAnim() const { return ScriptAnim; }
	void SetBodyScale(float S);
	/** Мгновенно переставить (затемнение экрана между сценами) и развернуть лицом к точке. */
	void StoryTeleport(const FVector& WorldPos, const FVector& FaceTo, bool bUseFloor = false);
	void FaceTowards(const FVector& WorldPos);
	bool IsSelected() const { return bSelected; }

	ETWFaction GetFaction() const { return Faction; }
	ETWUnitClass GetUnitClass() const { return UnitClass; }
	const FTWUnitStats& GetStats() const { return Stats; }
	bool IsAlive() const { return !bDead; }
	/** Жив и в строю: не лежит раненым. Только такие стреляют, держат точки, выбираются игроком. */
	bool IsActive() const { return !bDead && !bDowned; }

	// раненые («В тылу врага»): 40% смертельных попаданий — не смерть, а ранение
	bool IsDowned() const { return bDowned; }
	bool HasRegainedFooting() const { return IsActive() && !bStoryFieldLitter && GetUpTimer <= 0.f; }
	bool IsWaitingForFieldMedic() const { return bDowned && bWaitingForMedicInPlace; }
	bool IsImpaled() const { return bOnHalberd || bHeldVictim; }
	/** Вблизи и «следующий удар убьёт» — парная сцена вместо выстрела. bForce — без проверок здоровья (тест). */
	bool TryMeleeKill(ATWUnit* V, bool bForce = false);
	float GetBleed01() const { return FMath::Clamp(BleedLeft / BleedTime, 0.f, 1.f); }
	/** Прогресс перевязки 0..1 (0 — никто не перевязывает). */
	float GetTreat01() const;
	bool IsBeingEaten() const { return Feeder.IsValid(); }
	// противогаз
	bool IsMasked() const { return bMaskOn; }
	bool IsInGas() const { return GasHere > 0.01f; }
	/** Нужен ли медик: лежит раненым, или стоит с ранами/заразой. */
	bool NeedsMedic() const;
	/** Медик взялся перевязывать (false — уже занят другим или его жрут). */
	bool TryStartTreatment(ATWUnit* Medic);
	void StopTreatment(ATWUnit* Medic) { if (Caretaker.Get() == Medic) { Caretaker = nullptr; } }
	/** Перевязан: встаёт с частью здоровья. */
	void ReviveFromWounds();
	/** Гуль взялся за тело (false — уже кто-то ест). */
	bool TryStartFeeding(ATWUnit* Ghoul);
	/** Кто-то идёт добивать — второй не нужен. */
	bool IsClaimedForFinish(const ATWUnit* By) const { return FinishClaim.IsValid() && FinishClaim.Get() != By && FinishClaim->IsActive(); }
	void ClaimFinish(ATWUnit* By) { FinishClaim = By; }
	/** Отладка: уложить раненым. */
	void DebugDown(bool bWaitForMedic = false) { if (IsActive() && Faction != ETWFaction::Infected) { EnterDowned(nullptr, bWaitForMedic); } }
	void BindToStoryLitter();
	void DebugHurt(float Fraction = 0.4f) { if (IsActive()) { Health = Stats.MaxHealth * FMath::Clamp(Fraction, 0.01f, 1.f); } }
	/** Песочница: заразить — обратится в гуля через 4 с. */
	void SandboxTurn() { if (IsActive() && Faction != ETWFaction::Infected) { BeginTurning(); TurnTimer = FMath::Min(TurnTimer, 4.f); } }
	/** Самопроверка (-twshot, С105): выставить патроны и при желании начать перезарядку — снимки магазина в HUD. */
	void ShotSetAmmo(int32 A, bool bReload) { Ammo = FMath::Clamp(A, 0, MagSize); if (bReload) { StartReload(); } }
	/** Песочница: поставить на ноги, полное здоровье, патроны, гранаты, снять заражение и подавление. */
	void SandboxRestore()
	{
		if (bDead)
		{
			return;
		}
		if (bDowned)
		{
			ReviveFromWounds();
		}
		Health = Stats.MaxHealth;
		Ammo = MagSize;
		Grenades = Stats.Grenades;
		Suppression = 0.f;
		if (bTurning && Faction != ETWFaction::Infected)
		{
			bTurning = false;
			Infection = 0.f;
		}
	}
	// гранаты
	int32 GetGrenades() const { return Grenades; }
	int32 GetMaxGrenades() const { return Stats.Grenades; }
	bool CanThrowGrenade() const { return IsActive() && Grenades > 0 && ThrowTimer <= 0.f; }
	/** Бросить гранату в точку (если далеко или не видно — подойти). */
	void CommandThrowGrenade(const FVector& Where);
	void CommandStoryGrenade(const FVector& Where, const TArray<ATWUnit*>& Victims);
	void SetStoryShadow(bool bOn, bool bWholeBody, float RevealSeconds = 0.f);
	/** Рядом граната: заметить (с задержкой), крикнуть, отбежать или залечь. */
	void ReactToGrenade(const FVector& Where, float FuseLeft);
	/** Прижался к земле (на колене / залёг, не бежит) — меньше осколков. */
	bool IsHuggingGround() const { return !bMovedThisFrame && (Suppression > 0.45f || bInCover || DuckTimer > 0.f); }
	bool IsThrowing() const { return ThrowTimer > 0.f || bThrowPending; }
	bool IsAwaitingStoryGrenadeRelease() const
	{
		return IsActive() && !StoryGrenadeVictims.IsEmpty() && (bThrowPending || (ThrowTimer > 0.f && !bThrowReleased));
	}
	// поведение: 0 — на усмотрение, 1 — держать позицию, 2 — держать дистанцию
	void SetStance(uint8 S) { Stance = S; }
	uint8 GetStance() const { return Stance; }
	void SetMedicAuto(bool b) { bMedicAuto = b; }
	bool IsMedicAuto() const { return bMedicAuto; }
	/** Игрок: надеть (true) / снять (false) противогаз. */
	void RequestMask(bool bOn) { if (!bNativeMask && IsActive()) { MaskRequest = bOn ? 1 : 0; } }
	bool HasNativeMask() const { return bNativeMask; }
	float GetFilter01() const { return FMath::Clamp(MaskFilter / 45.f, 0.f, 1.f); }
	/** Идти в точную точку (место в строю/за укрытием) и встать лицом по FaceDir (щитовик — упереть щит). */
	void CommandMoveToSpot(const FVector& Spot, const FVector& FaceDir);
	/** Куда боец идёт по приказу «встать сюда» (для меток на полу); false — уже пришёл / приказ сменился. */
	bool GetOrderSpot(FVector& OutSpot, FVector& OutFace) const;
	/** Бегом (двойной ПКМ): быстрее, но до прибытия не отвлекается на стрельбу. */
	void SetRunOrder(bool bRun) { bRunOrder = bRun; }
	/** ИИ идёт на место в строю, но по пути отвечает на огонь (приказ не «жёсткий», как у игрока). */
	void SoftenOrder() { bMoveOrder = false; }
	bool IsRunning() const { return bRunOrder; }
	// инженер: мешки с песком / колючая проволока
	static constexpr uint8 BuildMG = 200;   // тип стройки «пулемёт» (не проп сетки, а актор)
	void CommandBuild(const FVector& Where, uint8 PropType, float Yaw = -1000.f);
	bool IsBuilding() const { return bBuilding; }
	/** Вскрыть ящик с добычей ломиком (индекс пропа сетки). */
	void CommandOpenCrate(int32 PropIndex);
	bool IsLooting() const { return LootProp != INDEX_NONE; }
	/** Трапер: капкан(1) / растяжка(2) / копьё(3); инженер: динамит(4). Подходит, ставит 1.5 с. */
	bool CommandPlaceDevice(uint8 Kind, const FVector& Where, float Yaw = -1000.f);
	class ATWMachineGun* GetGunPost() const;
	/** Сидит за пулемётом (MG_Sit / MG_Fire), оружие убрано. */
	bool IsSeatedAtGun() const;
	void SetGunPost(class ATWMachineGun* Gun);
	/** С111: приказ игрока — сесть за этот пулемёт (бросает прочие приказы, идёт к месту стрелка). */
	void CommandManGun(class ATWMachineGun* Gun);
	void RefillPracticeDynamite() { if (UnitClass == ETWUnitClass::Engineer) { Devices[3] = FMath::Max(Devices[3], 1); } }
	int32 GetDevices(uint8 Kind) const { return (Kind >= 1 && Kind <= 4) ? Devices[Kind - 1] : 0; }
	float GetBuild01() const { return bBuilding ? FMath::Clamp(BuildProgress / FMath::Max(0.1f, BuildDuration), 0.f, 1.f) : 0.f; }
	bool IsDigging() const { return bDigging; }
	bool IsIdle() const;
	ATWUnit* GetTargetUnit() const { return Target.Get(); }
	bool IsBandaging() const { return bBandaging; }
	bool IsWounded() const { return !bDead && Health < Stats.MaxHealth - 1.f; }
	float GetHealth01() const { return Stats.MaxHealth > 0.f ? Health / Stats.MaxHealth : 0.f; }
	/** «призрак» у укрытия (как в «В тылу врага») — модель бойца, поза на месте
	 *  (за низким укрытием — на колене с прицелом, у стены — стоя с прицелом, щитовик — щит упёрт) и смещение модели от точки бойца. */
	USkeletalMesh* GetGhostMesh() const;
	class UAnimSequence* GetGhostPose(bool bLow) const;
	FTransform GetBodyRelative() const;
	/** Скрытые у бойца кости (инструмент за спиной и т.п.) скрыть и у призрака. */
	void CopyHiddenBones(USkeletalMeshComponent* To) const;

	virtual void Tick(float DeltaSeconds) override;

protected:
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	UPROPERTY(VisibleAnywhere, Category = "Unit") TObjectPtr<USceneComponent> Root;
	UPROPERTY(VisibleAnywhere, Category = "Unit") TObjectPtr<UBoxComponent> ClickBox;
	UPROPERTY(VisibleAnywhere, Category = "Unit") TObjectPtr<USkeletalMeshComponent> Body;
	UPROPERTY(VisibleAnywhere, Category = "Unit") TObjectPtr<UProceduralMeshComponent> SelectionRing;

private:
	void SetupVisual();
	void SetToolVisible(bool bTool);
	UAnimSequence* FindAnim(const FString& Key) const;
	/** свой экземпляр анимации с плавными переходами (nullptr до загрузки модели). */
	class UTWAnimInstance* GetAnimInst() const;
	/** Длительность перехода к анимации Key (выстрел — коротко, покой — мягко). */
	float AnimBlendFor(const FString& Key) const;
	void UpdateAnimation(float DeltaSeconds);

	void UpdateCombat(float DeltaSeconds);
	void UpdateInfection(float DeltaSeconds);
	void UpdateAbilities(float DeltaSeconds);
	bool FollowPath(float DeltaSeconds);
	void SetPathTo(const FIntPoint& Cell, const FVector* ExactGoal = nullptr);
	void FireAt(ATWUnit* Enemy);
	void Die(ATWUnit* Killer, UAnimSequence* CorpsePose = nullptr);
	void PlayLockedStoryPose(UAnimSequence* Animation, bool bFinalFrame);
	void TickStoryShieldRescue(float DeltaSeconds);
	void EnterDowned(ATWUnit* Attacker, bool bWaitForMedic = false);
	void UpdateDowned(float DeltaSeconds);
	/** Медик: найти раненого рядом, подойти, перевязать. true — занят этим (не воюет). */
	bool UpdateMedicWork(float DeltaSeconds);
	/** Гуль: учуял раненого — идёт жрать. true — занят этим. */
	bool UpdateFeeding(float DeltaSeconds);
	/** Боец без цели: раненый враг рядом — подойти и добить. true — занят этим. */
	bool UpdateFinishing(float DeltaSeconds);
	/** Подойти вплотную к точке (последние метры — напрямую, без сетки). true — уже рядом. */
	bool ApproachPoint(const FVector& Where, float Reach, float DeltaSeconds);
	void SetWeaponsHidden(bool bHide);
	/** Граната: бросок по приказу или сам, когда враги кучей; подойти на дальность броска. true — занят. */
	bool UpdateGrenade(float DeltaSeconds);
	void ReleaseGrenade();
	bool FindGrenadeCluster(FVector& OutPoint) const;
	/** Инженер строит укрытие. true — занят. */
	bool UpdateBuilding(float DeltaSeconds);
	bool UpdateLooting(float DeltaSeconds);
	int32 LootProp = INDEX_NONE;
	float LootTimer = 0.f;
	float SupplyCheck = 0.f;
	float RummageTimer = 0.f;
	int32 RummageProp = INDEX_NONE;
	bool UpdatePlacing(float DeltaSeconds);
	uint8 PlaceKind = 0;
	FVector PlaceSpot = FVector::ZeroVector;
	float PlaceTimer = 0.f;
	float PlaceYaw = -1000.f;   // поворот, выбранный игроком колесом (-1000 — «как встанет»)
	int32 Devices[4] = { 0, 0, 0, 0 };
	float StruggleSfx = 0.f;   // С111: звуки возни, пока гуль держит
	TWeakObjectPtr<class ATWMachineGun> GunPost;
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> Crowbar;
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> BinocMesh;
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> FlareGunMesh;   // ракетница в руке офицера на время выстрела
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> PhotoMesh;      // фото родных (вариация покоя)
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> WatchMesh;      // карманные часы офицера
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> AmmoMesh;       // обойма/патроны в руке при перезарядке
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> RagMesh;        // тряпка знаменосца
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> LidMesh;        // крышка ящика в руках
	int32 LidProp = INDEX_NONE;
	FVector LidLand = FVector::ZeroVector;
	float LidLandYaw = 0.f;
	void UpdateLid();
	float ShotFxT = -1.f;          // с момента выстрела из винтовки: затвор (звук) и гильза
	uint8 ShotFxFlags = 0;
	uint8 ReloadFxFlags = 0;       // разовые события перезарядки (гильзы, обойма)
	int32 AmmoMeshKind = -1;
	float RandomCoughTimer = 90.f;
	/** затвор, гильзы, патроны в руке, тряпка, кашель. */
	void UpdateWeaponFx(float DeltaSeconds);
	void PlayCough();
	void UpdateBinoc();
	float DropTimer = 0.f, DropDuration = 0.5f, LandTimer = 0.f, BashAnimTimer = 0.f;
	uint64 DropStartFrame = 0;
	FVector StoryTraverseFrom = FVector::ZeroVector, StoryTraverseTo = FVector::ZeroVector;
	TWeakObjectPtr<USceneComponent> RidingStoryTrain;
	bool bTrainWalking = false;
	float StoryTraverseLeft = 0.f, StoryTraverseDuration = 1.f;
	bool bStorySlide = false;
	bool bWalkingAtStorySeat = false;
	bool bStorySyncTraversal = false;
	float StoryTraverseStartYaw = 0.f, StoryTraverseTurn = 0.f;
	TOptional<float> StoryTraverseEndYaw;
	FVector DropFrom = FVector::ZeroVector, DropTo = FVector::ZeroVector;
	bool bCrowbarInHand = false;
	TWeakObjectPtr<ATWUnit> PairPartner;
	float PairTimer = 0.f;
	bool bPairGrabber = false;
	bool UpdatePair(float DeltaSeconds);
	void EndPair();
	// рывок знаменосца: «насадил и сбросил»
	float ImpaleTimer = 0.f;
	TWeakObjectPtr<ATWUnit> ImpaleVictim;    // у знаменосца — кого держит на алебарде
	TWeakObjectPtr<ATWUnit> ImpaledBy;       // у жертвы — на чьей алебарде висит
	FVector ImpaleStartLoc = FVector::ZeroVector;
	bool bOnHalberd = false;
	int32 NameIdx = -1;
	// добивание СТОЯЩЕГО вблизи: штык в живот / выстрел в упор / удар щитом
	float MeleeKillTimer = 0.f, MeleeKillDur = 1.2f;
	uint8 MeleeKillKind = 0;              // 0 штык, 1 пистолет в упор, 2 щит
	bool bMeleeHitDone = false;
	TWeakObjectPtr<ATWUnit> MeleeKillVictim;
	bool bHeldVictim = false;             // у жертвы: стоит на штыке / под выстрелом в упор
	TWeakObjectPtr<ATWUnit> HeldBy;
	FVector HeldStartLoc = FVector::ZeroVector;
	void UpdateMeleeKill(float DeltaSeconds);
	void ReleaseHeld(ATWUnit* Victim, FVector Impulse = FVector::ZeroVector);
	// парные сцены (штык / приклад / за ворот), удары вблизи, реакции на удар
	int32 PairScene = INDEX_NONE;         // у атакующего: индекс GTWPairScenes, пока идёт сцена
	uint8 PairEvMask = 0;                 // какие события сцены уже сработали
	FString HeldAnimKey;                  // у жертвы: её половина парной сцены
	float HeldStartYaw = 0.f;
	bool bHeldHurt = false;               // у жертвы: удар уже прошёл — без добивающего всё равно не выживет
	float StrikeTimer = 0.f, StrikeDur = 0.f, StrikeHitK = 0.f;
	FString StrikeKey;
	bool bStrikeHitDone = false;
	TWeakObjectPtr<ATWUnit> StrikeVictim;
	float HitReactTimer = 0.f;
	FString HitReactKey;
	// детализация по расстоянию до камеры с запасом (без мелькания), самый грубый уровень не используется
	float LodTimer = 0.f;
	int32 CurLod = -1;
	void UpdateLod(float DeltaSeconds);
	// медик оттаскивает раненого в укрытие, бойцы выносят раненых на плече к медику
	TWeakObjectPtr<ATWUnit> CarryVictim;   // у несущего/тащащего
	uint8 CarryPhase = 0;                  // 0 нет; 1 идёт к ногам, 2 поднимает, 3 несёт, 4 кладёт; 11 медик идёт к голове, 12 тащит
	float CarryT = 0.f, CarrySearch = 0.f, CarryRepath = 0.f, CarryMoveHold = 0.f;
	FVector DragGoal = FVector::ZeroVector;
	float MoveMul = 1.f;                   // множитель скорости шага (с ношей медленнее)
	bool bWalkBackward = false;            // пятится (медик тащит)
	TWeakObjectPtr<ATWUnit> CarriedBy;     // у раненого: кто несёт/тащит
	FString CarriedAnimKey;                // у раненого: своя половина (на плече, волокут)
	bool bDragDone = false;                // у раненого: уже оттащили / тащить не нужно
	bool UpdateCarry(float DeltaSeconds);
	bool UpdateMedicDrag(ATWUnit* P, float DeltaSeconds);
	void PlaceCarried();
	void EndCarry(bool bPutDown);
	void SetCarryAnims(const TCHAR* Mine, const TCHAR* His, float Blend, bool bLoop);
	bool IsSpotExposed(const FVector& Loc) const;
	bool FindHiddenSpot(const FVector& From, float MaxDist, FVector& OutSpot) const;
	// укрытия — выглянуть из-за угла, пригнуться под обстрелом, перезаряжаться за укрытием
	int8 PeekSide = 0;
	float PeekSeekTimer = 0.f;
	float ShellTimer = 0.f;
	bool CanPeekFrom(const FVector& From, const FVector& TargetLoc, int8& OutSide) const;
	bool FindPeekSpot(const FVector& TargetLoc, float MaxDist, FVector& OutSpot) const;
	bool SeekCoverFrom(const FVector& Threat, float MaxDist, bool bAllowPeek);
	int32 ChoosePairScene(const ATWUnit* V, float Dist) const;
	bool TryMeleeStrike(ATWUnit* V, bool bUseBayonet = false);
	void UpdateBayonetOrder(float DeltaSeconds);
	void DamagePracticeTarget(float Amount);
	void UpdateStrike(float DeltaSeconds);
	void PlayHitReact(bool bFace);
	void FirePairEvent(ATWUnit* V, int32 EventIdx);
	/** Запустить анимацию сразу (обе половины парной сцены — в один кадр). */
	void StartAnimNow(const FString& AnimKey, float Blend, bool bLoop = false);
	void StartImpale(ATWUnit* Victim);
	void UpdateImpaleBearer(float DeltaSeconds);
	void ReleaseImpaled(ATWUnit* Victim, const FVector& ThrowDir);
	void UpdateCrowbar();
	void LeaveGunPost();
	/** Газ: надеть/снять противогаз, отравление (заражение -> гуль), кашель. */
	void UpdateGas(float DeltaSeconds);
	void SetMaskVisible(bool bOn);
	/** Заражение дошло до конца: через 10 с обратится в гуля. */
	void BeginTurning();
	float GetSightRange() const { return Stats.SightRange * ((bMaskOn && !bNativeMask) ? 0.75f : 1.f); }
	void UpdateSeparation(float DeltaSeconds);
	/** Сдвиг из бочек/ящиков и от неровной стены для точки Loc (не больше ~шага). */
	FVector ClearanceFix(const FVector& Loc, float Step) const;
	void FaceTowards(const FVector& WorldTarget, float DeltaSeconds);
	FVector GetMuzzleLocation() const;
	ATWGameMode* GetGM() const;

	TWeakObjectPtr<ATWDigGrid> Grid;
	ETWFaction Faction = ETWFaction::KingsLeave;
	ETWUnitClass UnitClass = ETWUnitClass::Soldier;
	FTWUnitStats Stats;
	FTWClassVisual Visual;
	float Health = 100.f;

	// Анимации, загруженные для этой модели (ключ — "Rifle_Walk", "Dig", "Death"...)
	UPROPERTY(Transient)
	TMap<FString, TObjectPtr<UAnimSequence>> Anims;
	FString CurrentAnimKey;
	FName MuzzleBone = NAME_None;
	bool bToolVisible = false;

	// Движение
	TArray<FIntPoint> Path;
	int32 PathIndex = 0;
	FVector FinalOffset = FVector::ZeroVector;
	bool bMoveOrder = false;

	// Бой
	TWeakObjectPtr<ATWUnit> Target;
	bool bForcedTarget = false;
	bool bBayonetOrder = false;
	bool bOrderedJab = false;
	float CooldownLeft = 0.f;
	int32 Ammo = 0;
	int32 MagSize = 0;
	float ReloadTimer = 0.f;
	float ReloadTime = 2.2f;
	void StartReload();
	bool UpdateRoleAbilities(float DeltaSeconds);
	uint8 BuffKind = 0;
	float BuffTimer = 0.f;
	float MarkedTimer = 0.f;
	float StunTimer = 0.f;
	float Armor = 0.f;
	float ArmorCheck = 0.f;
	bool bNearBanner = false;
	float BinocTimer = 0.f;
	float FlareAnimTimer = 0.f;        // офицер вскинул ракетницу (анимация Pistol_Flare, 1 с)
	bool bFlarePending = false;        // ракета ещё в стволе — вылетит на 0.35 с
	bool bFlareHidPistol = false;
	// вариации покоя: фото родных, греет руки, карманные часы
	FString IdleVarKey;
	float IdleVarLeft = 0.f, IdleVarDur = 1.f, IdleVarNext = 0.f;
	uint8 IdleVarFlags = 0;               // разовые события внутри вариации (пар, тиканье)
	void UpdateIdleProps();
	FVector PendingFlareTo = FVector::ZeroVector;
	void UpdateFlareGun();
	FVector GetFlareMuzzle() const;
	FVector BinocDir = FVector::ForwardVector;
	float BinocCd = 0.f;
	int32 Flares = 2;
	float WhistleCd = 0.f;
	float ChargeCd = 0.f;
	float ChargeTimer = 0.f;
	FVector ChargeDir = FVector::ForwardVector;
	float BashCd = 0.f;
	bool bBannerPickup = false;
	TWeakObjectPtr<class ATWPlantedBanner> PlantedBanner;
	float SearchTimer = 0.f;
	float RepathTimer = 0.f;
	float AttackAnimTimer = 0.f;
	float AbilityTimer = 0.f;

	bool bSelected = false;
	bool bDead = false;
	bool bDigging = false;
	bool bMovedThisFrame = false;
	/** шаги — пройденный путь с последнего шага и точка прошлого кадра. */
	float StepAccum = 0.f;
	FVector StepPrev = FVector::ZeroVector;
	/** Место в строю (CommandMoveToSpot): его держат, прохожие не выталкивают, после толчка возвращаются. */
	bool bHasSlot = false;
	// обход реквизита поперёк дороги и перелезание через мешки
	FVector DetourLoc = FVector::ZeroVector;
	float DetourTime = 0.f;
	int32 ClimbProp = INDEX_NONE;
	float ClimbTime = 0.f;
	float PropCheckTimer = 0.f;
	// идёт вдоль предмета, который нельзя обойти «по прямой» (ящик, бочка, вагонетка посреди дороги)
	int32 FollowProp = INDEX_NONE;
	float FollowSign = 1.f;
	float FollowTime = 0.f;
	bool bFollowFlipped = false;
	// пост за укрытием — приказ игрока «встань сюда» на место с укрытием. Боец принимает показанную позу
	// и остаётся там: не перебегает в другое укрытие, от гранаты пригибается на месте. Снимается любым новым приказом.
	bool bCoverPost = false;
	bool bCoverPostLow = false;
	FVector CoverPostDir = FVector::ZeroVector;
	FVector CoverPostLoc = FVector::ZeroVector;
	FVector SlotLoc = FVector::ZeroVector;
	bool bAiming = false;
	bool bBraced = false;

	// Гули и «В тылу врага»
	ETWFaction LookFaction = ETWFaction::KingsLeave;
	int32 Variant = 0;
	float Infection = 0.f;
	bool bTurning = false;
	float TurnTimer = 0.f;
	float BiteCooldownLeft = 0.f;
	float BiteAnimTimer = 0.f;
	float Suppression = 0.f;
	bool bSeekingCover = false;
	float CoverSeekTime = 0.f;              // сколько уже бежит к укрытию (не дольше 8 с)
	// застрял на пути (упёрся в стену/реквизит у точки укрытия) — пришёл или сдался
	float StuckTimer = 0.f;
	float StuckBestDist = 1e9f;
	int32 StuckIndex = -1;
	int32 StuckRepaths = 0;
	bool bInCover = false;
	float GrowlTimer = 0.f;
	float DigSoundTimer = 0.f;
	double LastEnemySeen = -100.0;          // для крика «Контакт!» — только после затишья
	float CoverTimer = 0.f;

	// Реакция на попадание и разные смерти (процедурно, поверх анимаций)
	float HitFlinch = 0.f;
	FVector HitDir = FVector::ZeroVector;
	float DeathRate = 1.f;

	// Регдолл: тело падает по физике, потом поза замораживается (копия-«труп» без физики)
	void StartRagdoll();
	void FreezeRagdoll(UAnimSequence* FinalSequence = nullptr);
	FVector PendingImpulse = FVector::ZeroVector;
	FVector LastImpulse = FVector::ZeroVector;
	bool bRagdoll = false;
	bool bFrozen = false;
	bool bMotorsOn = false;

	// копание в такт удару кирки, голоса боли, стойка (присед с переходами)
	float DigCycle = 0.f;
	bool bWasDigging = false;
	float PainCooldown = 0.f;
	float CrouchHold = 0.f;
	bool bWasCrouch = false;
	float StanceTimer = 0.f;
	static constexpr float MotorStrength = 8000.f;   // сила «мышц» в начале падения (тяжелее тело — сильнее мышцы)
	static constexpr float MotorDamping = 260.f;
	static constexpr float MotorFadeTime = 1.2f;     // мышцы отпускают медленнее — оседает, а не валится
	float RagdollTime = 0.f;
	float StillTime = 0.f;
	UPROPERTY(Transient) TObjectPtr<class UPoseableMeshComponent> Corpse;
	bool bRagdollLimp = false;      // умер лёжа (раненым): без «мышц», просто обмякает

	// раненый
	bool bDowned = false;
	bool bStoryFieldLitter = false;
	bool bWaitingForMedicInPlace = false;
	bool bCrawling = false;
	float DownedTime = 0.f;
	float BleedLeft = 0.f;
	float CrawlLeft = 0.f;          // сколько ещё может проползти, см
	FVector CrawlDir = FVector::ZeroVector;
	float CryTimer = 0.f;
	float GetUpTimer = 0.f;         // встаёт после перевязки
	TWeakObjectPtr<ATWUnit> Caretaker;   // медик, который перевязывает
	TWeakObjectPtr<ATWUnit> Feeder;      // гуль, который жрёт
	TWeakObjectPtr<ATWUnit> FinishClaim; // враг, который идёт добивать
	float TreatTime = 0.f;
	static constexpr float BleedTime = 80.f;      // истекает кровью без медика, с
	static constexpr float FallTime = 1.1f;       // длина Wounded_Fall
	static constexpr float GetUpTime = 1.5f;      // длина *_GetUp
	static constexpr float CrawlSpeed = 35.f;     // см/с (как в анимации Wounded_Crawl)
	static constexpr float BandageTime = 4.5f;      // перевязать лежачего
	static constexpr float PatchTime = 3.2f;        // перебинтовать руку стоящему

	// медик
	TWeakObjectPtr<ATWUnit> Patient;
	bool bBandaging = false;
	float PatientSearch = 0.f;

	// гуль над телом
	TWeakObjectPtr<ATWUnit> Meal;
	bool bFeeding = false;
	/** Гуль-стрелок (винтовка, набор Rifle) или гуль без оружия (когти и зубы, набор Claw). */
	bool bGhoulArmed = true;
	static int32 NextGhoulArmed;
	float FeedTime = 0.f;
	float FeedFx = 0.f;
	static constexpr float FeedDuration = 5.5f;

	// добивание
	TWeakObjectPtr<ATWUnit> FinishTarget;
	float FinishAnimTimer = 0.f;
	float FinishYaw = 0.f;               // парное добивание: стоит боком к лежащему, курс фиксирован на время удара
	bool bFinishPaired = false;
	bool IsFinisherNear() const;          // у раненого: тот, кто идёт добивать, уже рядом — закрывается руками, не ползёт
	bool GetFinishStand(const ATWUnit* V, FVector& OutStand, FVector& OutFace, FVector& OutHit) const;
	float FinishStrikeAt = 0.f;
	float FinishSearch = 0.f;

	bool bWeaponsHidden = false;
	float ShieldTransTimer = 0.f;   // щитовик раскрывает/складывает щит (Shield_Deploy / Shield_Fold)

	// противогаз и газ
	bool bNativeMask = false;       // маска своя, всегда на лице (солдаты «Отпуска короля»)
	bool bMaskOn = false;
	bool bMaskGoal = false;         // надевает (true) / снимает (false)
	float MaskAnimTimer = 0.f;
	float MaskAnimLen = 1.f;
	float MaskFilter = 45.f;        // секунд в газе, пока фильтр держит
	float GasCheck = 0.f;
	float GasHere = 0.f;
	float GasEdge = 1.0e6f;
	float NoGasTime = 0.f;
	float CoughTimer = 0.f;
	static constexpr float MaskOnTime = 1.2f;
	static constexpr float MaskOffTime = 0.9f;
	static constexpr float GasRate = 0.075f;   // заражение в секунду в густом газе без маски (~13 с до обращения)
	static constexpr float ShieldDeployTime = 0.7f;
	static constexpr float ShieldFoldTime = 0.6f;
	bool bDirectMove = false;       // в этом кадре подошёл напрямую (последние метры без сетки)

	uint8 Stance = 0;
	bool bMedicAuto = true;
	int8 MaskRequest = -1;
	float RetreatTimer = 0.f;
	// развернуться по прибытии (приказ с направлением)
	FVector ArriveFace = FVector::ZeroVector;
	bool bBraceOnArrive = false;
	FVector OrderSpot = FVector::ZeroVector;
	bool bHasOrderSpot = false;
	bool bRunOrder = false;
	bool bCivilian = false;
	bool bNoSelect = false;
	bool bStoneTarget = false;
	FString StoryLookName;          // SK_Civ_...
	FString LookAnimSet;            // набор анимаций своей модели («Civ»); пусто — набор класса
	bool bStorySeat = false;
	bool bStoryImmortal = false;
	enum class EPracticeTarget : uint8 { None, Rifle, Grenade, Melee };
	EPracticeTarget PracticeTarget = EPracticeTarget::None;
	bool bStoryPassive = false;
	bool bStoryBayonetOnly = false;
	bool bLockedStoryPose = false;
	TOptional<FVector> ChainGripTarget;
	float ChainGripBlend = 0.f;
	bool bHoldingStoryChain = false;
	TWeakObjectPtr<ATWUnit> PullSofia, PullRoma, PullController;
	FVector PullFrom = FVector::ZeroVector, PullTo = FVector::ZeroVector;
	float PullTime = -1.f, PullContactWait = 0.f;
	bool bPullGripped = false;
	bool bPullBodyWasTickEnabled = false;
	void TickStoryPull(float DeltaSeconds);
	void ReleaseStoryPullPose();
	void BeginGripBoneUpdates();
	void EndGripBoneUpdates();
	TWeakObjectPtr<ATWUnit> HandshakePartner;
	float HandshakeTime = 0.f;
	float HandshakeClosest = MAX_flt;
	EVisibilityBasedAnimTickOption GripPreviousTickOption{};
	bool bGripPreviousRateOptimization = false;
	bool bHandshakeLead = false, bHandshakeTouched = false;
	void TickHandshake(float DeltaSeconds);
	enum class EStoryShieldPhase : uint8 { None, Close, Bash, Fall, Step, Finish, Recover, TurnToWitness };
	EStoryShieldPhase StoryShieldPhase = EStoryShieldPhase::None;
	TWeakObjectPtr<ATWUnit> StoryShieldVictim;
	TWeakObjectPtr<ATWUnit> StoryShieldWitness;
	TWeakObjectPtr<UAnimSequence> StoryShieldFall;
	float StoryShieldLeft = 0.f;
	float StoryShieldFinishYaw = 0.f;
	bool bStoryShieldWasPassive = false;
	UPROPERTY(Transient) TObjectPtr<class UProceduralMeshComponent> HeldBook;
	UPROPERTY(Transient) TObjectPtr<class UStaticMeshComponent> EvacuationList;
	TWeakObjectPtr<ATWUnit> EvacuationListPartner;
	UPROPERTY(Transient) TObjectPtr<class UProceduralMeshComponent> HeldPencil;
	UPROPERTY(Transient) TObjectPtr<class UProceduralMeshComponent> StoryKit;
	UPROPERTY(Transient) TArray<TObjectPtr<class UProceduralMeshComponent>> StoryAttire;
	UPROPERTY(Transient) TObjectPtr<class USkeletalMeshComponent> SisterHabit;
	EVisibilityBasedAnimTickOption HabitPreviousTickOption{};
	bool bHabitBodyWasVisible = true;
	bool bStoryLegDressed = false;
	bool bDreamArmHidden = false;
	bool bFittingStoryKit = false;
	EVisibilityBasedAnimTickOption KitPreviousTickOption{};
	bool bKitPreviousRateOptimization = false;
	void UpdateHeldBookPose();
	FString StoryName;
	FString ScriptAnim;
	bool bScriptAnimLoop = true;
	float ScriptAnimLeft = 0.f;
	double OrderSpotTime = 0.0;

	// гранаты
	int32 Grenades = 0;
	bool bThrowPending = false;     // приказ бросить: идёт на дальность
	bool bThrowOrdered = false;     // приказ игрока (а не сам)
	FVector ThrowTarget = FVector::ZeroVector;
	TArray<TWeakObjectPtr<ATWUnit>> StoryGrenadeVictims;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> StoryShadowMaterial;
	float StoryShadowRevealLeft = 0.f, StoryShadowRevealDuration = 0.f;
	float ScriptAnimBlend = 0.f;
	float ThrowTimer = 0.f;         // идёт анимация броска
	float ThrowLen = 1.15f;
	bool bThrowReleased = false;
	float GrenadeCooldown = 0.f;    // авто-бросок не чаще
	float GrenadeScan = 0.f;
	float ResupplyTimer = 0.f;
	float DuckTimer = 0.f;          // залёг от гранаты
	float GrenadeReactDelay = -1.f; // заметит гранату через ...
	FVector GrenadeSeen = FVector::ZeroVector;
	float GrenadeSeenFuse = 0.f;
	static constexpr float ThrowRelease = 0.45f;   // доля анимации *_Throw, когда граната вылетает (anims_throw.THROW_RELEASE)
	static constexpr float ThrowRange = 1500.f;
	static constexpr float ThrowMinRange = 380.f;

	// стройка
	bool bBuildOrder = false;
	bool bBuilding = false;
	FVector BuildSpot = FVector::ZeroVector;
	uint8 BuildType = 0;
	float BuildProgress = 0.f;
	float BuildDuration = 4.5f;
	float BuildYaw = 0.f;
	float WireHurt = 0.f;
	static constexpr float FlinchTime = 0.22f;
};
