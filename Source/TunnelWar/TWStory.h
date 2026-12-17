#pragma once

#include "CoreMinimal.h"
#include "TWTypes.h"

class ATWGameMode;
class ATWUnit;
class ATWCapturePoint;
class USceneComponent;
class FJsonObject;
class FJsonValue;

/**
 * Страница задач остаётся на экране после выполнения, пока HUD рисует зачёркивание
 * Отдельный флаг таймера нужен, чтобы одно истечение срока не запускало событие каждый кадр
 * У задач без срока TimeLeft отрицателен
 * Ноль оставляем для момента истечения таймера
 */
struct FTWStoryObjective
{
	FString Id;
	FString Text;
	uint8 State = 0;          // 0 — в работе, 1 — выполнено, 2 — провалено
	float TimeLeft = -1.f;    // таймер задачи («удержать N секунд»), < 0 — без таймера
	bool bTimerFired = false;
	float Age = 0.f;          // сколько задача на экране (появляется «от руки»)
	float DoneAge = -1.f;     // сколько прошло с выполнения/провала (зачёркивается и уходит)
};

struct FTWStoryLine
{
	FString ActorTag;
	TWeakObjectPtr<ATWUnit> SpeakerUnit;
	TArray<FString> FrameTags;
	FString Speaker;          // имя на экране
	FString Text;
	ETWFaction Faction = ETWFaction::KingsLeave;
	ETWUnitClass Class = ETWUnitClass::Officer;
	float TimeLeft = 0.f;
	float Duration = 0.f;
	FString Voice;            // звук реплики (V_...), проигрывается при показе
	bool bStarted = false;
	FString Portrait;         // свой портрет говорящего (P_SK_Civ_...), пусто — портрет класса
};

/** запись блокнота Ивана (пишется на экране загрузки главы и по сценарию; блокнот можно открыть в игре). */
struct FTWJournalEntry
{
	FString Id;
	FString Title;
	FString Text;
	FString Sketch;           // текстура наброска (/Game/TunnelWar/UI/Sketch/...), пусто — без рисунка
};

class TUNNELWAR_API FTWStoryDirector
{
public:
	/** Загрузить Story/<Id>.json. false + текст ошибки — файла нет или он битый. */
	bool Load(const FString& InId, FString& OutError);
	bool IsActive() const { return bLoaded; }
	/** Правило миссии (rules в сценарии, может меняться действием rules). */
	bool Rule(const TCHAR* Name, bool bDefault) const;
	float RuleNum(const TCHAR* Name, float Default) const;
	int32 GetSeed() const { return Seed; }
	int32 GetSideIndex() const { return SideIndex; }   // -1 — сторона не задана
	bool HasUnits() const;
	void CollectPreloadAssets(ATWGameMode& GM, TSet<FString>& Direct, TSet<FString>& Positional, TSet<FString>& Critical, TSet<FString>& UITextures) const;
	void OnStoryGrenadeReleased(ATWGameMode& GM, ATWUnit& Thrower);

	void Begin(ATWGameMode& GM);
	bool PrepareOpeningCamera(ATWGameMode& GM);
	void Tick(ATWGameMode& GM, float DeltaSeconds);
	void OnUnitKilled(ATWGameMode& GM, ATWUnit* Victim);
	void OnPointChanged(ATWGameMode& GM, ATWCapturePoint* Point);

	const FString& GetId() const { return Id; }
	const TOptional<FIntPoint>& GetInteriorBerth() const { return InteriorBerth; }
	const FString& GetTitle() const { return Title; }
	const FString& GetBriefing() const { return Briefing; }
	bool IsBriefingOpen() const { return bBriefing; }
	void CloseBriefing(ATWGameMode& GM);
	const TArray<FTWStoryObjective>& GetObjectives() const { return Objectives; }
	const FTWStoryLine* GetLine() const { return Lines.Num() && Lines[0].bStarted ? &Lines[0] : nullptr; }
	bool IsSpeaking() const;
	void SkipLine();
	const FString& GetHint() const { return Hint; }
	float GetHintTime() const { return HintTime; }
	bool IsEnded() const { return bEnded; }
	bool IsWon() const { return bWon; }
	const FString& GetEndText() const { return EndText; }
	/** Состояние для отладки (TWStoryState): часы, флаги, задачи, сработавшие триггеры. */
	FString DebugState() const;

	/** Кампания: (id, название, пройдена?) из Story/campaign.json по порядку. */
	struct FEntry { FString Id; FString Title; bool bDone = false; bool bStandalone = false; };
	static TArray<FEntry> ListCampaign();
	static FString StoryDir();

	// цитадель, ролики, блокнот
	const TArray<FString>& GetPlan() const { return PlanRows; }
	bool IsCinema() const { return bLoaded && (bCinema || bOpeningView); }
	float GetFade() const { return FadeAlpha; }
	const FString& GetFadeTitle() const { return FadeTitle; }
	const FString& GetFadeSub() const { return FadeSub; }
	const FString& GetLoadingTitle() const { return LoadingTitle; }
	const FString& GetLoadingText() const { return LoadingText; }
	/** Пока на экране загрузки пишется страница блокнота, сценарий ждёт. */
	bool IsHoldingForLoading() const { return bHoldLoading; }
	void ReleaseLoading() { bHoldLoading = false; }
	/** Запись, которую сценарий открыл «пишется сейчас» (пусто — нет). */
	const FString& GetJournalWrite() const { return JournalWriteId; }
	void JournalClosed() { JournalWriteId.Reset(); bJournalClosedEvent = true; }
	static TArray<FTWJournalEntry> LoadJournal();
	/** Игра в камешки: бросок (анимация броска, камень по дуге, попадание или стук о прилавок). */
	void ThrowStone(ATWGameMode& GM, ATWUnit* From, ATWUnit* To);
	struct FStone { FVector From, To; float T = 0.f, Dur = 0.6f, Delay = 0.f; TWeakObjectPtr<ATWUnit> Target; bool bBlocked = false; };
	const TArray<FStone>& GetStones() const { return Stones; }
	static void SaveJournalEntry(const FTWJournalEntry& E);

	// интерфейс по ходу сюжета, указатель, блокнот по сюжету, мирная жизнь
	/** Части интерфейса, показанные в сюжете (сценарий открывает их по мере получения снаряжения и задач). */
	enum EHud : uint32 { HudTop = 1, HudMinimap = 2, HudSelection = 4, HudReinforce = 8, HudCommands = 16, HudBars = 32, HudBayonet = 64, HudAll = 127 };
	uint32 GetHudMask() const { return bOpeningView ? 0u : (bLoaded ? HudMask : static_cast<uint32>(HudAll)); }
	/** Блокнот получен (подарок отца) — до этого кнопки и клавиши J нет. */
	bool IsJournalUnlocked() const { return bJournalUnlocked; }
	bool IsJournalNew() const { return bJournalNew; }
	void ClearJournalNew() { bJournalNew = false; }
	/** Указатель «куда идти / на кого нажать»: мигающая стрелка над местом или юнитом, у края экрана — если цель не видна. */
	struct FPointer { bool bOn = false; FVector Pos = FVector::ZeroVector; TWeakObjectPtr<ATWUnit> Unit; TWeakObjectPtr<USceneComponent> Coach; FString Text; float Age = 0.f; FString ShotFlag, ShooterTag, InteractFlag, InteractorTag; };
	bool CanInteractAtPointer(const ATWUnit* Unit) const;
	bool InteractAtPointer(ATWUnit* Unit);
	bool TryShootStoryTarget(ATWGameMode& GM, ATWUnit& Unit, const FVector& AimWorld);
	const FPointer& GetPointer() const { return Pointer; }
	bool HasStoryFlag(const FString& Name) const { return Flags.Contains(Name); }
	ATWUnit* FindTaggedUnit(const FString& Tag) const;
#if !UE_BUILD_SHIPPING
	void GetPlaytestTaggedActors(const FString& Tag, TArray<TWeakObjectPtr<ATWUnit>>& Out) const;
#endif
	void OnHandshakeContact() { Flags.Add(TEXT("handshake_contact")); }
	void OnTrainPullContact() { Flags.Add(TEXT("pull_load_contact")); }
	struct FLore { FVector Position; FTWJournalEntry Entry; };
	const TArray<FLore>& GetLore() const { return Lore; }
	/** Мирная жизнь: горожане переговариваются о быте, жуткого фона шахты нет. */
	bool IsPeace() const { return bLoaded && bPeace; }
	/** Экран загрузки главы — простая карточка с текстом (а не страница блокнота, которого у героя ещё нет). */
	bool IsLoadingPlain() const { return bLoadingPlain; }
	/** Отладка (снимки -twstoryshot): выполнить одно действие сценария, записанное JSON-ом. */
	void DebugAction(ATWGameMode& GM, const FString& Json);

private:
	TArray<FLore> Lore;
	struct FRunner
	{
		TArray<TSharedPtr<FJsonValue>> Actions;
		int32 Next = 0;
		float Wait = 0.f;
		bool bWaitLines = false;
		bool bWaitJournal = false;
		TOptional<FIntPoint> WaitingForTrain;
		TOptional<FVector> ApproachCameraLimit;
		bool bAwaitDeparture = false;
		TArray<TWeakObjectPtr<ATWUnit>, TInlineAllocator<2>> WaitingForActors;
	};
	struct FWanderer { TWeakObjectPtr<ATWUnit> Unit; FIntPoint Home; int32 Radius = 4; float Timer = 0.f; };
	struct FTrigger { FString Name; TSharedPtr<FJsonObject> When; TArray<TSharedPtr<FJsonValue>> Actions; bool bOnce = true; bool bFired = false; };
	struct FTagged { TWeakObjectPtr<ATWUnit> Unit; FString Tag; };

	bool Resolve(ATWGameMode& GM, const FString& Place, FIntPoint& OutCell, bool bSnapToOpen = true) const;
	bool FactionOf(ATWGameMode& GM, const FString& S, ETWFaction& Out) const;
	static bool ClassOf(const FString& S, ETWUnitClass& Out);
	bool Check(ATWGameMode& GM, const FJsonObject& When) const;
	bool RunAction(ATWGameMode& GM, const FJsonObject& A, FRunner& R);
	bool RunCoachAction(ATWGameMode& GM, const FJsonObject& A, FRunner& R, const FString& Action);
	TArray<ATWUnit*> Spawn(ATWGameMode& GM, const FJsonObject& A);
	void Order(ATWGameMode& GM, const TArray<ATWUnit*>& Who, const FJsonObject& A);
	TArray<ATWUnit*> Select(ATWGameMode& GM, const FJsonObject& A) const;
	FTWStoryObjective* FindObjective(const FString& ObjId);
	void End(ATWGameMode& GM, bool bInWon, const FString& Text);
	void Say(ATWGameMode& GM, const FJsonObject& A);
	void StartLine(ATWGameMode& GM, FTWStoryLine& Line);
	void FrameDialogue(ATWGameMode& GM);

	bool bLoaded = false;
	bool bBegun = false;
	FString Id, Title, Briefing;
	int32 Seed = 1337;
	int32 SideIndex = -1;
	TSharedPtr<FJsonObject> Root;
	TMap<FString, FString> RuleOverride;
	TMap<FString, FString> Places;
	TSet<FString> Flags;
	TArray<FTrigger> Triggers;
	TArray<FRunner> Runners;
	TArray<FTWStoryObjective> Objectives;
	TArray<FTWStoryLine> Lines;
	TWeakObjectPtr<class UAudioComponent> LineAudio;
	TArray<FTagged> Tags;
	TSet<FString> EverTagged;        // теги, у которых кто-то появлялся (для «все мертвы»)
	TArray<FString> Events;          // события этого кадра: start, killed:<тег>, captured:<A>:<сторона>
	FString Hint;
	float HintTime = 0.f;
	float Clock = 0.f;
	bool bBriefing = false;
	bool bBriefingPending = false;   // брифинг откроется, когда сойдёт экран загрузки (пауза мира остановила бы и его)
	float BriefingWait = 0.f;
	bool bEnded = false;
	bool bWon = false;
	FString EndText;

	TArray<FString> PlanRows;
	bool bCinema = false;
	bool bOpeningView = false;
	TArray<TWeakObjectPtr<ATWUnit>> PreCinemaSelection;
	float FadeAlpha = 0.f, FadeTarget = 0.f, FadeSpeed = 1.f;
	FString FadeTitle, FadeSub;
	FString LoadingTitle, LoadingText;
	bool bHoldLoading = false;
	FString JournalWriteId;
	bool bJournalClosedEvent = false;
	TArray<FWanderer> Wanderers;
	TArray<FStone> Stones;
	struct FThrower { TWeakObjectPtr<ATWUnit> Who; FString At; float Timer = 1.f; };
	TArray<FThrower> Throwers;
	void TickStones(ATWGameMode& GM, float DeltaSeconds);
	void TickWanderers(ATWGameMode& GM, float DeltaSeconds);
	FVector PlaceWorld(ATWGameMode& GM, const FString& Place, bool& bOk) const;

	uint32 HudMask = HudAll;
	bool bJournalUnlocked = false;
	bool bJournalNew = false;
	bool bPeace = false;
	bool bLoadingPlain = false;
	FPointer Pointer;
	TOptional<FIntPoint> InteriorBerth;
	TMap<uint32, FVector> SeatExits;
	float PeaceNext = 4.f;
	struct FReply { TWeakObjectPtr<ATWUnit> Unit; FString Voice; FString Text; float Delay = 0.f; };
	FReply Reply;
	int32 PeaceLast[3] = { -1, -1, -1 };
	void TickPeace(ATWGameMode& GM, float DeltaSeconds);      // куда встать с сиденья (по id юнита)
};
