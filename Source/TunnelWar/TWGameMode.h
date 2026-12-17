#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "TWTypes.h"
#include "TWAICommander.h"
#include "TWBarks.h"
#include "Engine/StreamableManager.h"
#include "ContentStreaming.h"
#include "TWStory.h"
#include "TWGameMode.generated.h"

class ATWDigGrid;
class ATWUnit;
class ATWCapturePoint;


enum class ETWFx : uint8 { Flash, Blood, GhoulBlood, Dust, Smoke, Explosion };
struct FTWEffect
{
	ETWFx Type = ETWFx::Flash;
	FVector Location = FVector::ZeroVector;
	float TimeLeft = 0.1f;
	float Duration = 0.1f;
	float Size = 30.f;      // радиус в см
	float Rotation = 0.f;
};

// Одна отметка нужна сразу в двух местах, над событием и на миникарте
struct FTWPing
{
	FVector At = FVector::ZeroVector;
	FString Icon;
	FLinearColor Tint = FLinearColor::White;
	ETWFaction Faction = ETWFaction::KingsLeave;
	float TimeLeft = 3.f;
};

// павший боец игрока — HUD вешает жетон на цепочке под верхней панелью
struct FTWFallen
{
	FString Name;                                   // «Григорий» (пусто — без имени)
	ETWUnitClass Class = ETWUnitClass::Soldier;
	double Time = 0.0;                              // время мира
};


struct FTWTracer
{
	FVector Start;
	FVector End;
	FLinearColor Color;
	float TimeLeft;
	float Duration;    // пуля-«штрих» пролетает путь за это время
};

/**
 * В обычном матче перевес по точкам снижает боевой дух соперника
 * В кампании исход миссии задают события сценария
 */
UCLASS()
class TUNNELWAR_API ATWGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	ATWGameMode();

	ATWDigGrid* EnsureGrid();


	/** Карта открыта без опции ?play — это главное меню: на фоне идёт бой ИИ против ИИ, камера облетает шахту. */
	virtual void InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage) override;
	bool IsMenuMode() const { return bMenuMode; }
	/** тяжёлая загрузка содержимого прошла (до этого HUD показывает экран загрузки). */
	bool IsLoadingDone() const { return bLevelPrepared; }
	/** Progress of the asset stream; -1 when no transfer is in progress. */
	float GetPreloadProgress() const;
	/** идёт ли сборка шейдеров (только в редакторской сборке) — экран загрузки ждёт её конца. */
	bool IsShaderBusy() const;
	/** под экраном загрузки показать крошечный взрыв и копоть — их шейдеры соберутся до первого настоящего взрыва. */
	bool WarmupEffects();

	// Песочница (кнопка «Песочница» в главном меню, опция ?sandbox)
	/** Правила песочницы: всё переключается кнопками панели справа. */
	struct FSandboxRules
	{
		bool bHumansFight = true;   // люди воюют между собой
		bool bGhoulsFight = true;   // гули нападают (и по ним стреляют)
		bool bEnemyAI = false;      // ИИ противника отдаёт приказы
		bool bWaves = false;        // волны заражённых из стен
		bool bFog = false;          // туман войны
		bool bControlAll = true;    // выделять и вести бойцов любой стороны
		bool bInfinite = true;      // бесконечные припасы
	};
	bool IsSandbox() const { return bSandbox; }
	FSandboxRules Sb;
	/** Перенести правила в общие флаги враждебности и остановить драки, ставшие «мирными». */
	void ApplySandboxRules();
	ETWFaction GetChosenSide() const { return PlayerSide; }
	/** Путь текущей карты без PIE-префикса — для «Заново» и «Главное меню». */
	FString GetMapPath() const;


	ATWUnit* SpawnUnit(ETWFaction Faction, ETWUnitClass Class, const FIntPoint& Cell, ETWFaction Look = ETWFaction::KingsLeave, int32 Variant = -1, const FString& Practice = FString());
	/** Заражённый солдат обращается: на его месте встаёт гуль его фракции. */
	void ConvertToInfected(ATWUnit* Victim);
	/** Сообщение игроку указанной фракции. */
	void PushNotice(ETWFaction Faction, const FString& Text, const FVector& Location = FVector::ZeroVector, bool bAlarm = false);
	bool GetLastAlert(FVector& OutLocation) const { OutLocation = LastAlertLocation; return bHasAlert; }

	// Звук и эффекты
	void PlaySfx(const TCHAR* Name, const FVector& Location, float Volume = 1.f, float PitchVariance = 0.08f);
	void PlaySfx2D(const TCHAR* Name, float Volume = 1.f);
	void PlayDrainDrop(const FVector& Location, int32 Pulse);
	class USoundBase* GetSound(const TCHAR* Name);
	/** Голоса бойцов: реплики, болтовня, жуткий фон, субтитры. */
	FTWBarks& GetBarks() { return Barks; }
	/** Держит объект (настройки звука и т.п.) живым, пока жив режим игры. */
	void KeepAlive(UObject* Object) { KeepAliveObjects.Add(Object); }
	void AddEffect(ETWFx Type, const FVector& Location, float Size, float Duration);
	const TArray<FTWEffect>& GetEffects() const { return Effects; }
	const TArray<FTWPing>& GetPings() const { return Pings; }
	const TArray<FTWFallen>& GetFallen() const { return Fallen; }
	void AddPing(ETWFaction Faction, const FVector& At, const TCHAR* Icon, const FLinearColor& Tint = FLinearColor::White, float Time = 3.f);
	/** Взрыв: урон и подавление по радиусу, звук, вспышка, дым. */
	void ExplodeAt(const FVector& Location, float Radius, float Damage, class ATWUnit* Source, bool bBig = true);
	/** Граната: взрыв + осколки, пыль с потолка, воронка, детонация бочек рядом. */
	void GrenadeBlast(const FVector& Location, float Radius, float Damage, class ATWUnit* Source);
	/** Потратить припасы (стройка инженера). */
	bool TrySpendSupplies(ETWFaction Faction, float Amount);
	/** Шальная пуля могла попасть во взрывную бочку рядом с точкой. */
	void StrayShot(const FVector& Impact, class ATWUnit* Shooter);
	/** Множитель попадания по цели в Target из точки From: укрытия рядом с целью (1 — открыто). */
	float CoverFactor(const FVector& Target, const FVector& From) const;
	/** Копать клетку может один боец: true — копай (место за тобой), false — жди, там уже копают. */
	bool TryClaimDig(const FIntPoint& Cell, class ATWUnit* Unit);
	/** Ограничение частоты звуков одной группы (например, удары кирок): true — можно играть. */
	bool TryPlayGroup(FName Group, float MinInterval);
	// Газ
	/** Сила газа в точке 0..1; OutEdge — расстояние до края ближайшего облака (меньше нуля — внутри). */
	float GasAt(const FVector& Location, float* OutEdge = nullptr) const;
	/** Газ из трещин: облако растёт, ползёт по штольням, рассеивается. bAnnounce — тревога игроку. */
	void SpawnGasCloud(const FVector& Location, bool bAnnounce);
	const TArray<TObjectPtr<class ATWGasCloud>>& GetGasClouds() const { return GasClouds; }
	/** Шум боя (выстрел, взрыв) вспугивает летучих мышей вокруг. */
	void ScareWildlife(const FVector& Location, float Radius);

	// Туман войны (для фракции игрока)
	ETWFaction GetPlayerFaction() const;
	bool IsCellVisibleToPlayer(const FIntPoint& Cell) const;
	bool IsCellExploredByPlayer(const FIntPoint& Cell) const;
	bool IsUnitVisibleToPlayer(const ATWUnit* Unit) const;
	bool TryBuyUnit(ETWFaction Faction, ETWUnitClass Class);
	void RegisterUnit(ATWUnit* Unit);
	void UnregisterUnit(ATWUnit* Unit);
	const TArray<TObjectPtr<ATWUnit>>& GetUnits() const { return Units; }
	int32 CountUnits(ETWFaction Faction) const;
	ATWUnit* FindNearestEnemy(const ATWUnit* Seeker, float MaxRange) const;
	/** Есть ли рядом живой союзник указанного класса (аура офицера/знаменосца). */
	bool HasAuraNear(ETWFaction Faction, ETWUnitClass Class, const FVector& Location, float Radius) const;
	/** Сигнальные ракеты: свет + видимость в тумане войны, +15% меткости по целям в круге. */
	void RegisterFlare(class ATWFlare* Flare);
	/** Бронепоезд: заказы копятся 10 с, потом поезд привозит всех разом. */
	void OnTrainGone(ETWFaction Faction);
	float GetTrainEta(ETWFaction Faction) const { return Faction == ETWFaction::Infected ? -1.f : (Orders[static_cast<int32>(Faction)].Num() > 0 && !bTrainOut[static_cast<int32>(Faction)] ? TrainTimer[static_cast<int32>(Faction)] : -1.f); }
	int32 GetQueuedOrders(ETWFaction Faction) const { return Faction == ETWFaction::Infected ? 0 : Orders[static_cast<int32>(Faction)].Num(); }
	bool IsTrainOut(ETWFaction Faction) const { return Faction != ETWFaction::Infected && bTrainOut[static_cast<int32>(Faction)]; }
	void TickTrains(float DeltaSeconds);
	/** Отрезок A->B проходит сквозь стоящий/едущий поезд — боец ждёт, пока тот уйдёт. */
	bool IsTrainBlocking(const FVector& A, const FVector& B, float Margin = 45.f) const;
	/** Гули-«дирижёр»: свободные гули стаей идут к раненым и на шум боя. */
	void TickGhoulDirector(float DeltaSeconds);
	/** Вскрыт ящик с добычей: припасы стороне, сообщение. */
	void OnCrateLooted(ETWFaction Faction, const FVector& Where);
	bool IsLitByFlare(const FVector& Location) const;
	void OnUnitKilled(ATWUnit* Victim, ATWUnit* Killer);

	// Точки и экономика
	const TArray<TObjectPtr<ATWCapturePoint>>& GetCapturePoints() const { return CapturePoints; }
	void OnPointOwnerChanged(ATWCapturePoint* Point);
	int32 CountOwnedPoints(ETWFaction Faction) const;
	float GetSupplies(ETWFaction Faction) const;
	float GetMorale(ETWFaction Faction) const;
	float GetMaxMorale() const { return StartingMorale; }
	bool IsMatchOver() const { return bMatchOver; }
	/** сюжетная миссия (?mission=<id>, сценарий Story/<id>.json). */
	bool IsStory() const { return Story.IsActive(); }
	/** ролик по сценарию — приказы и выделение игрока не принимаются. */
	bool IsStoryCinema() const { return Story.IsCinema(); }
	FTWStoryDirector& GetStory() { return Story; }
	const FTWStoryDirector& GetStory() const { return Story; }
	/** Конец сюжетной миссии: победа/поражение игрока. */
	void StoryEnd(bool bPlayerWon);
	void AddSupplies(ETWFaction Faction, float Amount);
	int32 GetDifficulty() const { return Difficulty; }
	ETWFaction GetWinner() const { return Winner; }
	float GetTimeToNextOrcWave() const { return OrcWaveTimer; }
	void DebugTriggerWave() { OrcWaveTimer = 0.5f; }

	// Эффекты
	void AddTracer(const FVector& Start, const FVector& End, const FLinearColor& Color);
	const TArray<FTWTracer>& GetTracers() const { return Tracers; }

	// Настройки баланса
	UPROPERTY(EditAnywhere, Category = "TunnelWar") int32 StartingUnitsPerFaction = 8;
	UPROPERTY(EditAnywhere, Category = "TunnelWar") int32 OrcsPerPoint = 3;
	UPROPERTY(EditAnywhere, Category = "TunnelWar") float StartingSupplies = 200.f;
	UPROPERTY(EditAnywhere, Category = "TunnelWar") float IncomePerPoint = 3.f;
	UPROPERTY(EditAnywhere, Category = "TunnelWar") float BaseIncome = 1.f;
	UPROPERTY(EditAnywhere, Category = "TunnelWar") float StartingMorale = 300.f;
	UPROPERTY(EditAnywhere, Category = "TunnelWar") float MoraleDrainPerPoint = 1.f;
	UPROPERTY(EditAnywhere, Category = "TunnelWar") int32 MaxUnitsPerFaction = 25;
	UPROPERTY(EditAnywhere, Category = "TunnelWar") float FirstOrcWaveDelay = 75.f;

protected:
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual AActor* ChoosePlayerStart_Implementation(AController* Player) override;

private:
	void SpawnLights();
	void SpawnCapturePoints();
	void SpawnStartingUnits();
	void TickEconomy(float DeltaSeconds);
	void TickOrcWaves(float DeltaSeconds);
	void TickFog(float DeltaSeconds);
	void SpawnAtmosphere();
	void SpawnBats();
	void TickGas(float DeltaSeconds);
	bool PickGasSpot(FVector& OutLocation);
	UPROPERTY(Transient) TArray<TObjectPtr<class ATWGasCloud>> GasClouds;
	float GasTimer = 95.f;

	UPROPERTY(Transient) TArray<TObjectPtr<class ATWBat>> Bats;
	struct FDigClaim { TWeakObjectPtr<ATWUnit> Unit; double Time = 0.0; };
	TMap<FIntPoint, FDigClaim> DigClaims;
	TMap<FName, double> GroupLastPlay;
	double LastBatSqueak = -10.0;

	UPROPERTY(Transient) TObjectPtr<class UTexture2D> FogTex;
	UPROPERTY(Transient) TMap<FName, TObjectPtr<class USoundBase>> SoundCache;
	UPROPERTY(Transient) TArray<TObjectPtr<class UTexture2D>> StoryUITextures;
	/** Фоновая подгрузка моделей бойцов, анимаций и звуков в начале матча — без рывков при первой высадке/реплике. */
	void PreloadAssets();
	void QueueLevelAudio();
	bool PrepareLevelAudio();
	FStreamableManager Streamable;
	TSharedPtr<FStreamableHandle> PreloadHandle;
	TSharedPtr<FStreamableHandle> StoryAudioHandle;
	TSet<FName> CriticalStoryAudioNames;
	TArray<FAudioChunkHandle> StoryAudioChunks;
	int32 PreloadFrames = 0;   // загрузка через 2 кадра — сперва нарисовать экран загрузки
	double PreloadStart = 0.0;
	bool bPreloadFinished = false;
	bool bLevelPrepared = false;
	bool bStoryScreenReady = false;
	float PerfTime = 0.f;
	int32 PerfFrames = 0;
	float PerfWorst = 0.f;
	int32 PerfHitches = 0;
	double PerfGame = 0.0, PerfRender = 0.0, PerfGpu = 0.0;
	void TickAutoResolution(float DeltaSeconds);
	int32 AutoResPct = 100;
	float AutoResGpu = 0.f;
	float AutoResClock = 0.f;
	UPROPERTY(Transient) TObjectPtr<class USoundAttenuation> SfxAttenuation;
	UPROPERTY(Transient) TObjectPtr<class UAudioComponent> AmbientAudio;
	// звуковой дизайн «безнадёжности» (слои музыки-атмосферы, контузия, жизнь шахты)
	UPROPERTY(Transient) TObjectPtr<class UAudioComponent> MusDread;
	UPROPERTY(Transient) TObjectPtr<class UAudioComponent> MusTension;
	UPROPERTY(Transient) TObjectPtr<class UAudioComponent> MusCombat;
	UPROPERTY(Transient) TObjectPtr<class UAudioComponent> MusHeart;
	UPROPERTY(Transient) TObjectPtr<class UAudioComponent> MusAftermath;
	UPROPERTY(Transient) TObjectPtr<class UReverbEffect> MineReverb;
	void TickSoundscape(float DeltaSeconds);
	void NoteSoundEvent(const TCHAR* Name, const FVector& Location);
	bool GetListenFocus(FVector& OutFocus) const;
	float Intensity = 0.f;          // накал боя рядом с камерой 0..1
	float IntensityHold = 0.f;      // сколько ещё держать накал без спада
	float PeakIntensity = 0.f;      // пик с последнего затишья — для гитары после боя
	float DeafenTime = 0.f;         // контузия: сколько ещё мир приглушён
	float DeafenLen = 1.f;
	float AmbEventTimer = 8.f;
	double LastMelody = -1000.0;
	float VolDread = 0.f, VolTension = 0.f, VolCombat = 0.f, VolHeart = 0.f;
	// варианты звуков, дальние версии, свист пуль, гули рядом, развязки
	UPROPERTY(Transient) TObjectPtr<class UAudioComponent> MusInfected;
	float VolInfected = 0.f;
	float VoiceDuck = 0.f;          // С100: 0..1 — кто-то говорит, музыка и фон уступают
	float AudioReviewClock = 0.f;
	float ClickTimer = 4.f;
	bool bEndMusicPlayed = false;
	double LastWhiz = 0.0, LastRico = 0.0;
	TMap<FString, int32> VariantCounts;
	/** Сколько вариантов Base_0..Base_N есть в /Game/TunnelWar/Audio (кэш). */
	int32 VariantCount(const FString& Base);
	UPROPERTY(Transient) TArray<TObjectPtr<UObject>> KeepAliveObjects;
	FTWBarks Barks;
	TArray<FTWEffect> Effects;
	FVector LastAlertLocation = FVector::ZeroVector;
	bool bHasAlert = false;
	float AlarmCooldown = 0.f;
	TArray<uint8> FogVisible;
	TArray<uint8> FogExplored;
	float FogTimer = 0.f;

	UPROPERTY(Transient) TObjectPtr<ATWDigGrid> Grid;
	UPROPERTY(Transient) TArray<TObjectPtr<ATWUnit>> Units;
	UPROPERTY(Transient) TArray<TObjectPtr<ATWCapturePoint>> CapturePoints;

	float Supplies[2] = { 0.f, 0.f };
	float Morale[2] = { 0.f, 0.f };
	bool bMatchOver = false;
	int32 Difficulty = 1;
	TArray<ETWUnitClass> Orders[2];
	float TrainTimer[2] = { 0.f, 0.f };
	bool bTrainOut[2] = { false, false };
	TArray<TWeakObjectPtr<class ATWTrain>> Trains;
	TArray<FTWPing> Pings;
	TArray<FTWFallen> Fallen;
	/** Копоть от взрывов (декали на полу и низу стен); старые убираются, когда их больше 48. */
	TArray<TWeakObjectPtr<class UDecalComponent>> Scorches;
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInterface> ScorchMaterial;
	bool bScorchMaterialLoadAttempted = false;
	/** крошечная (2 см) декаль копоти всегда в центре кадра — буфер декалей не пропадает, и первая настоящая копоть не рисуется серым квадратом. */
	TWeakObjectPtr<class UDecalComponent> KeepDecal;
	int32 ScorchSerial = 0;
	UMaterialInterface* GetScorchMaterial();
	void AddScorchDecal(const FVector& Location, float Radius, bool bBig);
	UPROPERTY(Transient) TObjectPtr<class ATWCasings> Casings;
	double GhoulVoiceNext = 0.0;
	int32 GhoulVoiceCount = 0;
public:
	/** Гильза/патрон/обойма вылетает (Kind — см. ATWCasings::Add). */
	void SpawnCasing(const FVector& Pos, const FVector& Vel, uint8 Kind);
	/** Голос гуля: не больше трёх за ~2.5 с на всю карту — иначе каша. true — можно. */
	bool TryGhoulVoice();
private:
	FVector LastNoise = FVector::ZeroVector;
	double LastNoiseTime = -100.0;
	// «Не паниковать!» — офицер собирает бойцов после серии потерь
	float LossHeat[3] = { 0.f, 0.f, 0.f };
	double LossTime[3] = { -100.0, -100.0, -100.0 };
	double RallyNext[3] = { 0.0, 0.0, 0.0 };
	void TryOfficerRally(const ATWUnit* Victim);
	float GhoulThink = 2.f;
	TArray<TWeakObjectPtr<class ATWFlare>> Flares;
	ETWFaction Winner = ETWFaction::Infected;

	float OrcWaveTimer = 75.f;
	int32 OrcWaveNumber = 0;
	FRandomStream Rng;

	TArray<FTWTracer> Tracers;
	FTWAICommander EnemyAI = FTWAICommander(ETWFaction::QueensDecree);
	FTWAICommander MenuAI = FTWAICommander(ETWFaction::KingsLeave);   // в меню командует и «нашими»
	bool bMenuMode = false;
	FTWStoryDirector Story;
	bool bSandbox = false;
	ETWFaction PlayerSide = ETWFaction::KingsLeave;
	int32 DebugLookClass = -1;
	float DebugLookArm = 420.f;   // опция ?lookarm=N — насколько близко камера    // опция ?look=N — через 3 с камера крупно на бойца класса N (для скриншотов)
	bool bDebugBarks = false;     // опция ?barktest — болтовня и жуткий фон почти сразу
	bool bDebugWound = false;     // опция ?woundtest — через 4 с двое своих тяжело ранены (медик рядом)
	bool bDebugPatch = false;
	bool bDebugBrace = false;     // опция ?bracetest — через 5 с щитовики игрока раскрывают щиты
	int32 DebugBooms = 0;         // опция ?boomtest — серия взрывов у камеры без урона (проверка эффекта)
	double DebugBoomNext = 4.0;
	bool bDebugNade = false;      // опция ?nadetest — через 5 с враги кучей перед солдатом, он бросает гранату
	bool bDebugGas = false;       // опция ?gastest — через 4 с газ у камеры     // опция ?patchtest — через 4 с двое своих легко ранены (медик подойдёт бинтовать)
};
