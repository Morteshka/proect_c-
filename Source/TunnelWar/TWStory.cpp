#include "TWStory.h"
#include "TWGameMode.h"
#include "TWStoryCurtain.h"
#include "TWExplosionFX.h"
#include "TWFieldProps.h"
#include "Engine/DirectionalLight.h"
#include "Components/LightComponent.h"
#include "EngineUtils.h"
#include "Components/AudioComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Animation/AnimSequence.h"
#include "TWAnimInstance.h"
#include "TWUnit.h"
#include "TWDigGrid.h"
#include "TWCapturePoint.h"
#include "TWCameraPawn.h"
#include "TWSettings.h"
#include "TWPlayerController.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CommandLine.h"
#include "UnrealClient.h"
#include "Kismet/GameplayStatics.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "Sound/SoundBase.h"
#if WITH_EDITOR
#include "SoundWaveCompiler.h"
#endif

namespace
{
	FString JournalPath()
	{
		return FPaths::ProjectSavedDir() / TEXT("TWJournal.json");
	}

	const TCHAR* GStoryIni = TEXT("TunnelWar.Story");

	TSharedPtr<FJsonObject> ReadJson(const FString& Path, FString& OutError)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path))
		{
			OutError = FString::Printf(TEXT("нет файла %s"), *Path);
			return nullptr;
		}
		TSharedPtr<FJsonObject> Obj;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		if (!FJsonSerializer::Deserialize(Reader, Obj) || !Obj.IsValid())
		{
			OutError = FString::Printf(TEXT("битый JSON в %s: %s"), *Path, *Reader->GetErrorMessage());
			return nullptr;
		}
		return Obj;
	}

	FString Str(const FJsonObject& O, const TCHAR* Key, const FString& Default = FString())
	{
		FString V;
		return O.TryGetStringField(Key, V) ? V : Default;
	}

	double Num(const FJsonObject& O, const TCHAR* Key, double Default)
	{
		double V = 0.0;
		return O.TryGetNumberField(Key, V) ? V : Default;
	}

	bool Bool(const FJsonObject& O, const TCHAR* Key, bool Default)
	{
		bool V = false;
		return O.TryGetBoolField(Key, V) ? V : Default;
	}

	int32 FactionIndex(ETWFaction F)
	{
		return F == ETWFaction::KingsLeave ? 0 : (F == ETWFaction::QueensDecree ? 1 : 2);
	}

	int32 TWCivKind(const FString& Look);
	void CollectCivilianVoices(TSet<FString>& Direct, const int32 (&Counts)[3]);
}

void FTWStoryDirector::CollectPreloadAssets(ATWGameMode& GM, TSet<FString>& Direct, TSet<FString>& Positional, TSet<FString>& Critical, TSet<FString>& UITextures) const
{
	const ETWFaction Side = GM.GetPlayerFaction();
	int32 HumanCounts[2] = {};
	TArray<FString> OpeningUI;
	if (Root.IsValid() && Root->TryGetStringArrayField(TEXT("opening_ui"), OpeningUI))
	{
		for (const FString& Path : OpeningUI) { UITextures.Add(Path); }
	}
	bool bHasGhoulBattle = false;
	bool bHasCasualties = false;
	bool bRiflePractice = false;
	bool bMeleePractice = false;
	bool bGrenades = false;
	bool bEngineering = false;
	bool bFlares = false;
	bool bHasJournal = false;
	bool bHasGhouls = false;
	bool bHasPeople = false;
	bool bHasPeace = false;
	bool bStartsPeaceful = false;
	bool bEndsPeace = false;
	int32 FriendlySoldiers = 0;
	bool bHasRanker = false;
	int32 CivCounts[3] = {};
	auto CollectUnit = [&](const FJsonObject& Unit)
	{
		const FString Class = Str(Unit, TEXT("class"), TEXT("soldier"));
		const FString Practice = Str(Unit, TEXT("practice"));
		bRiflePractice |= Practice == TEXT("rifle");
		bMeleePractice |= Practice == TEXT("melee");
		const FString Faction = Str(Unit, TEXT("faction"), TEXT("player"));
		if (Class == TEXT("ghoul") || Faction == TEXT("ghouls") || Faction == TEXT("INF"))
		{
			bHasGhouls = true;
			return;
		}
		bHasPeople = true;
		const int32 Count = FMath::Clamp(static_cast<int32>(Num(Unit, TEXT("count"), 1)), 1, 40);
		ETWFaction UnitSide;
		if (FactionOf(GM, Faction, UnitSide) && UnitSide != ETWFaction::Infected)
			HumanCounts[static_cast<int32>(UnitSide)] += Count;
		if (Bool(Unit, TEXT("civ"), false))
		{
			if (Bool(Unit, TEXT("noselect"), false) && Str(Unit, TEXT("name")).IsEmpty())
			{
				TArray<FString> Looks;
				Str(Unit, TEXT("look")).ParseIntoArray(Looks, TEXT("|"));
				for (int32 I = 1; I <= Count && Looks.Num() > 0; ++I)
					++CivCounts[TWCivKind(TEXT("SK_Civ_") + Looks[I % Looks.Num()])];
			}
			return;
		}
		Positional.Add(Class == TEXT("trapper") ? TEXT("S_CheckShotgun") :
			(Class == TEXT("officer") ? TEXT("S_CheckRevolver") : TEXT("S_CheckRifle")));
		Positional.Add(TEXT("S_Wipe"));
		if (Class == TEXT("officer")) { Positional.Add(TEXT("S_WatchTick")); }
		if (Class == TEXT("shield")) { Positional.Add(TEXT("S_ShieldTap")); }
		if (Faction == TEXT("player") || Faction == (Side == ETWFaction::KingsLeave ? TEXT("KL") : TEXT("QD")))
		{
			FriendlySoldiers += Count;
			bHasRanker |= Class != TEXT("officer");
		}
	};
	const TArray<TSharedPtr<FJsonValue>>* InitialUnits = nullptr;
	if (Root.IsValid() && Root->TryGetArrayField(TEXT("units"), InitialUnits) && InitialUnits)
	{
		for (const auto& Value : *InitialUnits)
			if (const auto Unit = Value->AsObject()) { CollectUnit(*Unit); }
	}
	for (const FTrigger& Trigger : Triggers)
	{
		const bool bTimedThrow = Trigger.Actions.ContainsByPredicate([](const auto& Value)
		{
			const TSharedPtr<FJsonObject> Action = Value->AsObject();
			return Action && Str(*Action, TEXT("a")) == TEXT("grenade") && !Str(*Action, TEXT("at")).IsEmpty();
		});
		if (bTimedThrow)
		{
			Positional.Add(TEXT("S_Explosion"));
			Critical.Add(TEXT("S_Explosion"));
		}
		bool bSpawnsGhouls = false;
		bool bOrdersAttack = false;
		for (const auto& Value : Trigger.Actions)
		{
			const TSharedPtr<FJsonObject> Action = Value->AsObject();
			if (!Action) { continue; }
			const FString Kind = Str(*Action, TEXT("a"));
			bSpawnsGhouls |= Kind == TEXT("spawn") && Str(*Action, TEXT("class")) == TEXT("ghoul");
			bOrdersAttack |= Kind == TEXT("attack");
			bHasCasualties |= Kind == TEXT("down");
			bGrenades |= Kind == TEXT("grenades");
			bEngineering |= Kind == TEXT("engineering_stock");
			bFlares |= Kind == TEXT("flares");
			bHasJournal |= Kind == TEXT("journal_unlock") || Kind == TEXT("journal_write");
			if (Kind == TEXT("win")) { Direct.Add(TEXT("S_EndWin")); }
			if (Kind == TEXT("lose")) { Direct.Add(TEXT("S_EndLose")); }
			if (Kind == TEXT("spawn")) { CollectUnit(*Action); }
			if (Kind == TEXT("peace"))
			{
				const bool bOn = Bool(*Action, TEXT("on"), true);
				bHasPeace |= bOn;
				bStartsPeaceful |= bOn && Trigger.When.IsValid() && Str(*Trigger.When, TEXT("type")) == TEXT("start");
				bEndsPeace |= !bOn;
			}
			if (Kind == TEXT("collapse"))
			{
				for (const TCHAR* Effect : { TEXT("S_Debris0"), TEXT("S_Debris1"), TEXT("S_Explosion"), TEXT("S_Tinnitus") })
					Positional.Add(Effect);
			}
			FString Name;
			if (Kind == TEXT("say") && Action->TryGetStringField(TEXT("voice"), Name) && !Name.IsEmpty())
			{
				Direct.Add(Name);
				if (bTimedThrow) { Critical.Add(Name); }
			}
			else if (Kind == TEXT("sfx") && Action->TryGetStringField(TEXT("name"), Name) && !Name.IsEmpty())
			{
				(Str(*Action, TEXT("place")).IsEmpty() ? Direct : Positional).Add(Name);
			}
		}
		bHasGhoulBattle |= bSpawnsGhouls && bOrdersAttack;
	}
	// Свидетель может оказаться противником. После загрузки подкрепления приходят с обеих сторон
	const bool bDynamicArmies = !HasUnits() || Rule(TEXT("trains"), true) || Rule(TEXT("ai"), true);
	for (ETWFaction Army : {ETWFaction::KingsLeave, ETWFaction::QueensDecree})
		if (bDynamicArmies || HumanCounts[static_cast<int32>(Army)] >= 2)
			FTWBarks::CollectNamedAudio(Critical, Army);
	auto AddNumbered = [](TSet<FString>& Set, const TCHAR* Prefix, int32 Count)
	{
		for (int32 Index = 0; Index < Count; ++Index) { Set.Add(FString(Prefix) + FString::FromInt(Index)); }
	};
	// Даже слой с нулевой начальной громкостью создаётся при первом вызове TickSoundscape
	const bool bNotebookIntro = !LoadingText.IsEmpty() && !IsLoadingPlain();
	if (bNotebookIntro || bHasJournal)
	{
		UITextures.Add(TEXT("T_UI_Notebook"));
		Direct.Add(TEXT("S_BookOpen"));
		Direct.Add(TEXT("S_BookClose"));
	}
	if (bNotebookIntro) { UITextures.Add(TEXT("T_UI_Vignette")); }
	if (bHasJournal)
	{
		UITextures.Add(TEXT("T_UI_Seg"));
		AddNumbered(Direct, TEXT("S_BookFlip_"), 3);
	}
	if (bRiflePractice)
	{
		for (const TCHAR* Name : { TEXT("S_Rifle"), TEXT("S_Rifle2"), TEXT("S_Reload_Rifle2"), TEXT("S_BoltCycle"), TEXT("S_ClipDrop"), TEXT("S_Whiz"), TEXT("S_Ricochet") })
			Positional.Add(Name);
		AddNumbered(Positional, TEXT("S_CasingTink"), 3);
		AddNumbered(Positional, TEXT("S_Hit"), 3);
		const ETWBark Orders[] = { ETWBark::Select, ETWBark::Move, ETWBark::Attack, ETWBark::Reload, ETWBark::Suppressed };
		FTWBarks::CollectSituationalAudio(Direct, Side, Orders);
	}
	if (bMeleePractice)
	{
		AddNumbered(Positional, TEXT("S_Blunt"), 6);
		AddNumbered(Positional, TEXT("S_Stab"), 3);
	}
	if (bGrenades || bEngineering)
	{
		Positional.Add(TEXT("S_Explosion"));
		Direct.Add(TEXT("S_Tinnitus"));
		AddNumbered(Positional, TEXT("S_Debris"), 2);
	}
	if (bGrenades)
	{
		const ETWBark Calls[] = { ETWBark::GrenadeOut, ETWBark::GrenadeWarn };
		FTWBarks::CollectSituationalAudio(Direct, Side, Calls);
	}
	if (bEngineering)
	{
		AddNumbered(Positional, TEXT("S_Dig"), 4);
		const ETWBark Work[] = { ETWBark::Build, ETWBark::Fuse };
		FTWBarks::CollectSituationalAudio(Direct, Side, Work);
	}
	if (bFlares)
	{
		Positional.Add(TEXT("S_FlareShot"));
		Positional.Add(TEXT("S_GasHiss"));
	}
	for (const TCHAR* Name : { TEXT("S_Ambient"), TEXT("L_Dread"), TEXT("L_Tension"), TEXT("L_Combat"), TEXT("L_Heart"), TEXT("L_Infected"), TEXT("S_Click") })
		Direct.Add(Name);
	AddNumbered(Direct, TEXT("S_Aftermath"), 3);
	AddNumbered(Direct, TEXT("S_AmbCreak"), 3);
	AddNumbered(Direct, TEXT("S_AmbKnock"), 2);
	const bool bMineAmbience = !bStartsPeaceful || bEndsPeace;
	if (bMineAmbience || PlanRows.ContainsByPredicate([](const FString& Row) { return Row.Contains(TEXT(":")); }))
		AddNumbered(Direct, TEXT("S_AmbDrip"), 3);
	if (bMineAmbience)
	{
		for (const TCHAR* Prefix : { TEXT("S_AmbPebbles"), TEXT("S_AmbRumble"), TEXT("S_AmbWail") })
			AddNumbered(Direct, Prefix, 2);
		AddNumbered(Direct, TEXT("H_"), GTWHauntCount);
		// Для дальних звуков TickHaunt обращается к GetSound напрямую
		for (const TCHAR* Name : { TEXT("S_Rifle"), TEXT("S_Rifle2"), TEXT("S_Musket") }) Direct.Add(Name);
	}
	if (bHasPeace) { CollectCivilianVoices(Direct, CivCounts); }
	if (bHasPeople || bHasGhouls) { AddNumbered(Positional, TEXT("S_Step"), 8); }
	if (bHasPeople)
	{
		AddNumbered(Positional, TEXT("S_Cough"), 4);
		AddNumbered(Positional, TEXT("S_CoughM"), 4);
	}
	if (FriendlySoldiers >= 2 && bHasRanker)
	{
		const ETWBark Chatter[] = { ETWBark::ChatterA, ETWBark::ChatterB };
		FTWBarks::CollectSituationalAudio(Direct, Side, Chatter);
	}
	if (bHasCasualties || bHasGhoulBattle) { AddNumbered(Positional, TEXT("S_Pain"), 8); }
	if (bHasCasualties)
	{
		const ETWBark Medical[] = { ETWBark::MedicGo, ETWBark::Wounded, ETWBark::Heal, ETWBark::Thanks };
		FTWBarks::CollectSituationalAudio(Direct, Side, Medical);
	}
	if (bHasGhouls)
	{
		Positional.Add(TEXT("S_GClick"));
		AddNumbered(Positional, TEXT("S_GMoan"), 10);
		AddNumbered(Positional, TEXT("S_GMutter"), 8);
	}
	// Волна может появиться во время перемирия и получить приказ только от следующего события
	if (!bHasGhoulBattle && !(bHasGhouls && bEndsPeace)) { return; }
	for (const TCHAR* Name : { TEXT("S_Rifle"), TEXT("S_Rifle2"), TEXT("S_Pistol"), TEXT("S_Musket"), TEXT("S_Ricochet"),
		TEXT("S_Reload_Musket"), TEXT("S_Reload_Rifle2"), TEXT("S_Reload_Pistol"), TEXT("S_BoltCycle"), TEXT("S_ClipDrop"),
		TEXT("S_GClick"), TEXT("S_GhoulDeath"), TEXT("S_Explosion"), TEXT("S_Tinnitus"), TEXT("S_Whiz"),
		TEXT("S_Reload_Revolver"), TEXT("S_Land"), TEXT("S_ShieldBodyImpact"), TEXT("S_CheckRifle"),
		TEXT("S_CheckRevolver"), TEXT("S_CheckShotgun"), TEXT("S_Wipe"), TEXT("S_ShieldTap") })
	{
		Positional.Add(Name);
	}
	AddNumbered(Positional, TEXT("S_GGrowl"), 10);
	AddNumbered(Positional, TEXT("S_GHurt"), 3);
	AddNumbered(Positional, TEXT("S_HitGhoul"), 2);
	AddNumbered(Positional, TEXT("S_Hit"), 3);
	AddNumbered(Positional, TEXT("S_DeathV"), 8);
	AddNumbered(Positional, TEXT("S_ShieldHit"), 2);
	AddNumbered(Positional, TEXT("S_CasingTink"), 3);
	AddNumbered(Positional, TEXT("S_Debris"), 2);
	AddNumbered(Positional, TEXT("S_Stab"), 3);
	AddNumbered(Positional, TEXT("S_Blunt"), 6);
	const ETWBark Combat[] = {
		ETWBark::Select, ETWBark::Move, ETWBark::Attack, ETWBark::Spotted, ETWBark::Comrade,
		ETWBark::Ghouls, ETWBark::Suppressed, ETWBark::Reload, ETWBark::GrenadeOut, ETWBark::GrenadeWarn
	};
	FTWBarks::CollectSituationalAudio(Direct, Side, Combat);
}

FString FTWStoryDirector::StoryDir()
{
	return FPaths::ProjectDir() / TEXT("Story");
}

bool FTWStoryDirector::Load(const FString& InId, FString& OutError)
{
	bLoaded = false;
	Root = ReadJson(StoryDir() / (InId + TEXT(".json")), OutError);
	if (!Root.IsValid())
	{
		return false;
	}
	Id = InId;
	Title = Str(*Root, TEXT("title"), InId);
	Briefing = Str(*Root, TEXT("briefing"));
	Seed = static_cast<int32>(Num(*Root, TEXT("seed"), 1337));
	const FString Side = Str(*Root, TEXT("side"));
	SideIndex = Side == TEXT("KL") ? 0 : (Side == TEXT("QD") ? 1 : -1);
	Places.Reset();
	if (const TSharedPtr<FJsonObject>* P = nullptr; Root->TryGetObjectField(TEXT("places"), P) && P)
	{
		for (const auto& KV : (*P)->Values)
		{
			Places.Add(FString(*KV.Key), KV.Value->AsString());
		}
	}
	Triggers.Reset();
	const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
	PlanRows.Reset();
	if (Root->TryGetArrayField(TEXT("map"), Arr) && Arr)
	{
		for (const TSharedPtr<FJsonValue>& V : *Arr)
		{
			PlanRows.Add(V->AsString());
		}
	}
	LoadingTitle.Reset();
	LoadingText.Reset();
	HudMask = HudAll;
	bJournalUnlocked = false;
	bJournalNew = false;
	bPeace = false;
	Pointer = FPointer();
	Lore.Reset();
	SeatExits.Reset();
	InteriorBerth.Reset();
	if (const TSharedPtr<FJsonObject>* LO = nullptr; Root->TryGetObjectField(TEXT("loading"), LO) && LO)
	{
		LoadingTitle = Str(**LO, TEXT("title"));
		LoadingText = Str(**LO, TEXT("text"));
	}
	bHoldLoading = !LoadingText.IsEmpty();
	bLoadingPlain = false;
	if (const TSharedPtr<FJsonObject>* LP = nullptr; Root->TryGetObjectField(TEXT("loading"), LP) && LP)
	{
		bLoadingPlain = Bool(**LP, TEXT("plain"), false);
	}
	PreCinemaSelection.Reset();
	bCinema = false; bOpeningView = false; FadeAlpha = 0.f; FadeTarget = 0.f; FadeTitle.Reset(); FadeSub.Reset();
	JournalWriteId.Reset(); bJournalClosedEvent = false; Wanderers.Reset();
	Arr = nullptr;
	if (Root->TryGetArrayField(TEXT("triggers"), Arr) && Arr)
	{
		for (const TSharedPtr<FJsonValue>& V : *Arr)
		{
			const TSharedPtr<FJsonObject> T = V->AsObject();
			if (!T.IsValid())
			{
				continue;
			}
			FTrigger Tr;
			Tr.Name = Str(*T, TEXT("name"));
			Tr.When = T->GetObjectField(TEXT("when"));
			Tr.bOnce = Bool(*T, TEXT("once"), true);
			const TArray<TSharedPtr<FJsonValue>>* Acts = nullptr;
			if (T->TryGetArrayField(TEXT("do"), Acts) && Acts)
			{
				Tr.Actions = *Acts;
			}
			if (Tr.When.IsValid())
			{
				Triggers.Add(MoveTemp(Tr));
			}
		}
	}
	if (LineAudio.IsValid()) { LineAudio->Stop(); }
	LineAudio.Reset();
	RuleOverride.Reset(); Flags.Reset(); Runners.Reset(); Objectives.Reset(); Lines.Reset(); Tags.Reset(); EverTagged.Reset(); Events.Reset();
	Clock = 0.f; bEnded = false; bWon = false; bBegun = false; Hint.Reset(); HintTime = 0.f;
	bLoaded = true;
	UE_LOG(LogTemp, Log, TEXT("TWStory: %s «%s» загружен, триггеров %d"), *Id, *Title, Triggers.Num());
	return true;
}

bool FTWStoryDirector::Rule(const TCHAR* Name, bool bDefault) const
{
	if (const FString* O = RuleOverride.Find(Name))
	{
		return O->ToBool();
	}
	const TSharedPtr<FJsonObject>* R = nullptr;
	if (bLoaded && Root->TryGetObjectField(TEXT("rules"), R) && R)
	{
		return Bool(**R, Name, bDefault);
	}
	return bDefault;
}

float FTWStoryDirector::RuleNum(const TCHAR* Name, float Default) const
{
	if (const FString* O = RuleOverride.Find(Name))
	{
		return FCString::Atof(**O);
	}
	const TSharedPtr<FJsonObject>* R = nullptr;
	if (bLoaded && Root->TryGetObjectField(TEXT("rules"), R) && R)
	{
		return static_cast<float>(Num(**R, Name, Default));
	}
	return Default;
}

bool FTWStoryDirector::HasUnits() const
{
	const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
	return bLoaded && Root->TryGetArrayField(TEXT("units"), Arr) && Arr && Arr->Num() > 0;
}

bool FTWStoryDirector::FactionOf(ATWGameMode& GM, const FString& S, ETWFaction& Out) const
{
	const ETWFaction Me = GM.GetPlayerFaction();
	const ETWFaction Foe = Me == ETWFaction::KingsLeave ? ETWFaction::QueensDecree : ETWFaction::KingsLeave;
	if (S == TEXT("player")) { Out = Me; return true; }
	if (S == TEXT("enemy")) { Out = Foe; return true; }
	if (S == TEXT("ghouls") || S == TEXT("INF")) { Out = ETWFaction::Infected; return true; }
	if (S == TEXT("KL")) { Out = ETWFaction::KingsLeave; return true; }
	if (S == TEXT("QD")) { Out = ETWFaction::QueensDecree; return true; }
	return false;
}

bool FTWStoryDirector::ClassOf(const FString& S, ETWUnitClass& Out)
{
	static const TPair<const TCHAR*, ETWUnitClass> Map[] = {
		{ TEXT("soldier"), ETWUnitClass::Soldier }, { TEXT("officer"), ETWUnitClass::Officer }, { TEXT("medic"), ETWUnitClass::Medic },
		{ TEXT("engineer"), ETWUnitClass::Engineer }, { TEXT("banner"), ETWUnitClass::Banner }, { TEXT("trapper"), ETWUnitClass::Trapper },
		{ TEXT("shield"), ETWUnitClass::Shield }, { TEXT("ghoul"), ETWUnitClass::Ghoul } };
	for (const auto& P : Map)
	{
		if (S == P.Key)
		{
			Out = P.Value;
			return true;
		}
	}
	return false;
}

bool FTWStoryDirector::Resolve(ATWGameMode& GM, const FString& InPlace, FIntPoint& OutCell, bool bSnapToOpen) const
{
	ATWDigGrid* G = GM.EnsureGrid();
	if (!G)
	{
		return false;
	}
	FString Place = InPlace;
	// своё имя места -> его определение (одна ступень)
	if (const FString* Def = Places.Find(Place))
	{
		Place = *Def;
	}
	// смещение в клетках: «A+3,-2»
	FIntPoint Off(0, 0);
	int32 Plus = INDEX_NONE;
	if (Place.FindChar(TEXT('+'), Plus) && !Place.StartsWith(TEXT("cell:")))
	{
		FString L, R;
		Place.Split(TEXT("+"), &L, &R);
		FString X, Y;
		if (R.Split(TEXT(","), &X, &Y))
		{
			Off = FIntPoint(FCString::Atoi(*X), FCString::Atoi(*Y));
		}
		Place = L;
	}
	FIntPoint C(-1, -1);
	const ETWFaction Me = GM.GetPlayerFaction();
	const ETWFaction Foe = Me == ETWFaction::KingsLeave ? ETWFaction::QueensDecree : ETWFaction::KingsLeave;
	if (Place == TEXT("base")) C = G->GetBaseCell(Me);
	else if (Place == TEXT("enemy_base")) C = G->GetBaseCell(Foe);
	else if (Place == TEXT("center")) C = G->GetSize() / 2;
	else if (Place.Len() == 1 && G->IsStoryMap() && G->GetPlanMark(Place[0]).X >= 0)
	{
		C = G->GetPlanMark(Place[0]);   // метка плана (для отладочных действий без компилятора)
	}
	else if (Place.Len() == 1 && Place[0] >= TEXT('A') && Place[0] <= TEXT('Z'))
	{
		const int32 Idx = Place[0] - TEXT('A');
		if (G->GetPointCells().IsValidIndex(Idx)) C = G->GetPointCells()[Idx];
	}
	else if (Place.StartsWith(TEXT("cell:")))
	{
		FString X, Y;
		if (Place.Mid(5).Split(TEXT(","), &X, &Y)) C = FIntPoint(FCString::Atoi(*X), FCString::Atoi(*Y));
	}
	if (C.X < 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("TWStory: неизвестное место «%s»"), *InPlace);
		return false;
	}
	C += Off;
	if (!bSnapToOpen)
	{
		OutCell = C;
		return G->IsInside(C);
	}

	TArray<FIntPoint> Near;
	G->CollectOpenCellsNear(C, 1, Near);
	OutCell = Near.Num() ? Near[0] : C;
	return true;
}

void FTWStoryDirector::Begin(ATWGameMode& GM)
{
	if (!bLoaded || bBegun)
	{
		return;
	}
	bBegun = true;
	// стартовые отряды: [{faction, class, count, at, tag, order}]
	const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
	if (Root->TryGetArrayField(TEXT("units"), Arr) && Arr)
	{
		for (const TSharedPtr<FJsonValue>& V : *Arr)
		{
			if (const TSharedPtr<FJsonObject> O = V->AsObject())
			{
				Spawn(GM, *O);
			}
		}
	}
	Events.Add(TEXT("start"));
	if (!LoadingText.IsEmpty() && !bLoadingPlain)
	{
		SaveJournalEntry({ Id + TEXT("_load"), LoadingTitle, LoadingText, Str(*Root, TEXT("loading_sketch")) });
		bJournalUnlocked = true;   // глава начинается со страницы блокнота — значит, он уже у героя
	}
	if (Root->HasField(TEXT("fade_start")))
	{
		FadeAlpha = FadeTarget = 1.f;   // глава начинается с чёрного экрана (сценарий сам делает fade in)
	}
	bBriefingPending = !Briefing.IsEmpty();
	BriefingWait = 0.f;
}

bool FTWStoryDirector::PrepareOpeningCamera(ATWGameMode& GM)
{
	const TSharedPtr<FJsonObject>* Opening = nullptr;
	if (!Root.IsValid() || !Root->TryGetObjectField(TEXT("opening_camera"), Opening) || !Opening || !Opening->IsValid())
		return true;
	if (GM.GetNetMode() == NM_DedicatedServer) return true;
	const APlayerController* PC = GM.GetWorld()->GetFirstPlayerController();
	if (!PC || !Cast<ATWCameraPawn>(PC->GetPawn())) return false;
	bOpeningView = true;
	FRunner Setup;
	RunAction(GM, **Opening, Setup);
	Flags.Add(TEXT("opening_shot_ready"));
	return true;
}

void FTWStoryDirector::CloseBriefing(ATWGameMode& GM)
{
	if (!bBriefing)
	{
		return;
	}
	bBriefing = false;
	if (APlayerController* PC = GM.GetWorld()->GetFirstPlayerController())
	{
		PC->SetPause(false);
	}
}

TArray<ATWUnit*> FTWStoryDirector::Spawn(ATWGameMode& GM, const FJsonObject& A)
{
	TArray<ATWUnit*> Out;
	ETWFaction F = ETWFaction::KingsLeave;
	ETWUnitClass C = ETWUnitClass::Soldier;
	if (!FactionOf(GM, Str(A, TEXT("faction"), TEXT("player")), F) || !ClassOf(Str(A, TEXT("class"), TEXT("soldier")), C))
	{
		UE_LOG(LogTemp, Warning, TEXT("TWStory: spawn — неизвестная сторона/класс"));
		return Out;
	}
	if (F == ETWFaction::Infected)
	{
		C = ETWUnitClass::Ghoul;
	}
	FIntPoint At;
	if (!Resolve(GM, Str(A, TEXT("at"), TEXT("base")), At))
	{
		return Out;
	}
	const int32 Count = FMath::Clamp(static_cast<int32>(Num(A, TEXT("count"), 1)), 1, 40);
	TArray<FIntPoint> Cells;
	GM.EnsureGrid()->CollectOpenCellsNear(At, Count, Cells);
	const FString Tag = Str(A, TEXT("tag"));
	const FString Practice = Str(A, TEXT("practice"));
	const bool bDecreeGhoul = F == ETWFaction::Infected && Str(A,TEXT("look")) == TEXT("infected_qd_a");
	for (const FIntPoint& Cell : Cells)
	{
		if (bDecreeGhoul) { ATWUnit::SetNextGhoulArmed(0); }
		ATWUnit* U = GM.SpawnUnit(F, C, Cell, bDecreeGhoul ? ETWFaction::QueensDecree : ETWFaction::KingsLeave, bDecreeGhoul ? 0 : -1, Practice);
		if (bDecreeGhoul) { ATWUnit::SetNextGhoulArmed(-1); }
		if (U)
		{
			Out.Add(U);
			if (bDecreeGhoul) U->SetStoryAttire(TEXT("decree_yard_uniform"));
			if (Bool(A, TEXT("civ"), false)) U->SetCivilian(true);
			if (Bool(A, TEXT("bare"), false)) U->SetBare();
			if (Bool(A, TEXT("noselect"), false)) U->SetNoSelect(true);
			if (A.HasField(TEXT("name"))) U->SetStoryName(Str(A, TEXT("name")));
			if (A.HasField(TEXT("look")) && !bDecreeGhoul)
			{
				// своя модель; у массовки — по очереди из списка «a|b|c»
				TArray<FString> Looks;
				Str(A, TEXT("look")).ParseIntoArray(Looks, TEXT("|"));
				if (Looks.Num() && !U->SetStoryLook(TEXT("SK_Civ_") + Looks[Out.Num() % Looks.Num()]))
				{
					U->SetCivilian(true);
				}
			}
			// Масштаб из сценария важнее случайного роста массовки, иначе расходятся руки в парных сценах
			if (A.HasField(TEXT("scale"))) U->SetBodyScale(static_cast<float>(Num(A, TEXT("scale"), 1.0)));
			if (A.HasField(TEXT("attire"))) U->SetStoryAttire(Str(A, TEXT("attire")));
			if (Tag==TEXT("ivan") && Id.StartsWith(TEXT("ch5"))) U->SetStoryCommanderCrest();
			if (Bool(A, TEXT("immortal"), false)) U->SetStoryImmortal(true);
			if (Bool(A, TEXT("passive"), false)) U->SetStoryPassive(true);
			if (Bool(A, TEXT("bayonet_only"), false)) U->SetStoryBayonetOnly();
			if (A.HasField(TEXT("anim"))) U->PlayScriptAnim(Str(A, TEXT("anim")), true);
			if (Bool(A, TEXT("wander"), false)) Wanderers.Add({ U, Cell, static_cast<int32>(Num(A, TEXT("radius"), 4.0)), FMath::FRandRange(0.5f, 4.f) });
			if (!Tag.IsEmpty())
			{
				Tags.Add({ U, Tag });
				EverTagged.Add(Tag);
			}
		}
	}
	const TSharedPtr<FJsonObject>* Ord = nullptr;
	if (A.TryGetObjectField(TEXT("order"), Ord) && Ord)
	{
		Order(GM, Out, **Ord);
	}
	return Out;
}

ATWUnit* FTWStoryDirector::FindTaggedUnit(const FString& Tag) const
{
	for (const FTagged& T : Tags)
	{
		if (T.Tag == Tag && T.Unit.IsValid() && T.Unit->IsAlive()) { return T.Unit.Get(); }
	}
	return nullptr;
}

#if !UE_BUILD_SHIPPING
void FTWStoryDirector::GetPlaytestTaggedActors(const FString& Tag, TArray<TWeakObjectPtr<ATWUnit>>& Out) const
{
	Out.Reset();
	for (const FTagged& T : Tags)
	{
		if (T.Tag == Tag && T.Unit.IsValid()) Out.AddUnique(T.Unit);
	}
}
#endif

TArray<ATWUnit*> FTWStoryDirector::Select(ATWGameMode& GM, const FJsonObject& A) const
{
	TArray<ATWUnit*> Out;
	const FString Tag = Str(A, TEXT("tag"));
	ETWFaction F = ETWFaction::KingsLeave;
	const bool bByFaction = Tag.IsEmpty() && FactionOf(GM, Str(A, TEXT("faction")), F);
	if (!Tag.IsEmpty())
	{
		for (const FTagged& T : Tags)
		{
			if (T.Tag == Tag && T.Unit.IsValid() && T.Unit->IsAlive())
			{
				Out.Add(T.Unit.Get());
			}
		}
	}
	else if (bByFaction)
	{
		for (ATWUnit* U : GM.GetUnits())
		{
			if (U && U->IsAlive() && U->GetFaction() == F)
			{
				Out.Add(U);
			}
		}
	}
	return Out;
}

void FTWStoryDirector::Order(ATWGameMode& GM, const TArray<ATWUnit*>& Who, const FJsonObject& A)
{
	const FString Type = Str(A, TEXT("type"), TEXT("move"));
	if (Type == TEXT("hold") || Type == TEXT("stop"))
	{
		for (ATWUnit* U : Who) { U->CommandStop(); }
		return;
	}
	FIntPoint To;
	if (!Resolve(GM, Str(A, TEXT("place"), TEXT("center")), To))
	{
		return;
	}
	TArray<FIntPoint> Cells;
	GM.EnsureGrid()->CollectOpenCellsNear(To, Who.Num(), Cells);
	for (int32 i = 0; i < Who.Num(); ++i)
	{
		// move — идёт, не отвлекаясь; attack — идёт и вступает в бой по пути; run — бегом
		Who[i]->CommandMoveTo(Cells.IsValidIndex(i) ? Cells[i] : To, Type != TEXT("attack"));
		Who[i]->SetRunOrder(Type == TEXT("run") || Bool(A, TEXT("run"), false));
	}
}

FTWStoryObjective* FTWStoryDirector::FindObjective(const FString& ObjId)
{
	return Objectives.FindByPredicate([&](const FTWStoryObjective& O) { return O.Id == ObjId; });
}

void FTWStoryDirector::Say(ATWGameMode& GM, const FJsonObject& A)
{
	FTWStoryLine L;
	L.Text = Str(A, TEXT("text"));
	L.Voice = Str(A, TEXT("voice"));
	const FString Sp = Str(A, TEXT("speaker"));
	L.ActorTag = Sp;
	Str(A, TEXT("frame")).ParseIntoArray(L.FrameTags, TEXT(","), true);
	L.Speaker = Sp;
	const TSharedPtr<FJsonObject>* Speakers = nullptr;
	const TSharedPtr<FJsonObject>* S = nullptr;
	if (Root->TryGetObjectField(TEXT("speakers"), Speakers) && Speakers && (*Speakers)->TryGetObjectField(Sp, S) && S)
	{
		L.Speaker = Str(**S, TEXT("name"), Sp);
		FactionOf(GM, Str(**S, TEXT("faction"), TEXT("player")), L.Faction);
		ClassOf(Str(**S, TEXT("class"), TEXT("officer")), L.Class);
		if ((*S)->HasField(TEXT("look")))
		{
			L.Portrait = TEXT("P_SK_Civ_") + Str(**S, TEXT("look"));
		}
	}
	L.Duration = static_cast<float>(Num(A, TEXT("dur"), FMath::Clamp(1.6f + L.Text.Len() / 15.f, 2.5f, 9.f)));
	L.TimeLeft = L.Duration;
	Lines.Add(MoveTemp(L));
}

void FTWStoryDirector::StartLine(ATWGameMode& GM, FTWStoryLine& L)
{
	L.bStarted = true;
	if (const FTagged* Speaker = Tags.FindByPredicate([&L](const FTagged& Tagged)
		{ return Tagged.Tag == L.ActorTag && Tagged.Unit.IsValid() && Tagged.Unit->IsAlive(); }))
	{
		L.SpeakerUnit = Speaker->Unit;
	}
	if (bCinema && Rule(TEXT("dialogue_camera"), false))
	{
		FrameDialogue(GM);
	}
	if (L.Voice.IsEmpty()) { return; }
	if (USoundBase* S = GM.GetSound(*L.Voice))
	{
		LineAudio = UGameplayStatics::CreateSound2D(&GM, S, TWSettings::VoiceGain());
		if (UAudioComponent* Voice = LineAudio.Get())
		{
			// При паузе голос должен остановиться вместе с субтитрами
			Voice->bIsUISound = false;
			Voice->Play();
			if (FParse::Param(FCommandLine::Get(), TEXT("twstorycapture")))
			{
				UE_LOG(LogTemp, Log, TEXT("TWStory voice %s %s %.2fs t=%.3f"), *L.ActorTag, *S->GetName(), S->GetDuration(), GM.GetWorld()->GetTimeSeconds());
#if WITH_EDITOR
				UE_LOG(LogTemp, Log, TEXT("TWStory audio at line %s pending_soundwaves=%d"),
					*S->GetName(), FSoundWaveCompilingManager::Get().GetNumRemainingSoundWaves());
#endif
			}
		}
		L.Duration = FMath::Max(L.Duration, S->GetDuration() + 0.4f);
		L.TimeLeft = L.Duration;
	}
}

void FTWStoryDirector::OnStoryGrenadeReleased(ATWGameMode& GM, ATWUnit& Thrower)
{
	if (bEnded || !Lines.IsEmpty()) { return; }
	for (FRunner& R : Runners)
	{
		if (R.WaitingForActors.Num() != 1 || R.WaitingForActors[0].Get() != &Thrower || R.Next == 0 || !R.Actions.IsValidIndex(R.Next)) { continue; }
		const TSharedPtr<FJsonObject> Previous = R.Actions[R.Next - 1]->AsObject();
		if (!Previous || Str(*Previous, TEXT("a")) != TEXT("grenade")) { continue; }
		const TSharedPtr<FJsonObject> Action = R.Actions[R.Next]->AsObject();
		if (!Action || Str(*Action, TEXT("a")) != TEXT("say")) { continue; }
		const FString Speaker = Str(*Action, TEXT("speaker"));
		if (!Tags.ContainsByPredicate([&](const FTagged& Tag) { return Tag.Tag == Speaker && Tag.Unit.Get() == &Thrower; })) { continue; }
		Say(GM, *Action);
		++R.Next;
		StartLine(GM, Lines[0]);
		return;
	}
}

bool FTWStoryDirector::IsSpeaking() const
{
	return LineAudio.IsValid() && LineAudio->IsPlaying();
}

void FTWStoryDirector::SkipLine()
{
	if (Lines.IsEmpty()) { return; }
	Lines[0].bStarted = true;
	Lines[0].TimeLeft = FMath::Min(Lines[0].TimeLeft, 0.15f);
	if (LineAudio.IsValid()) { LineAudio->FadeOut(0.08f, 0.f); }
}

void FTWStoryDirector::FrameDialogue(ATWGameMode& GM)
{
	APlayerController* PC = GM.GetWorld()->GetFirstPlayerController();
	ATWCameraPawn* Cam = PC ? Cast<ATWCameraPawn>(PC->GetPawn()) : nullptr;
	const ATWUnit* Speaker = Lines[0].SpeakerUnit.Get();
	if (!Cam || !Speaker)
	{
		return;
	}

	const FVector Origin = Speaker->GetActorLocation();
	FBox Bounds(Origin, Origin);
	const ATWDigGrid* Grid = GM.EnsureGrid();
	const TSharedPtr<FJsonObject>* Speakers = nullptr;
	Root->TryGetObjectField(TEXT("speakers"), Speakers);
	for (const FTagged& Tagged : Tags)
	{
		const bool bStaged = Lines[0].FrameTags.Contains(Tagged.Tag);
		if (!Tagged.Unit.IsValid() || Tagged.Unit.Get() == Speaker || (!Tagged.Unit->IsAlive() && !bStaged))
		{
			continue;
		}
		const bool bInConversation = Speakers && (*Speakers)->HasField(Tagged.Tag);
		const FVector At = Tagged.Unit->GetActorLocation();
		if (bStaged || (Lines[0].FrameTags.IsEmpty() && bInConversation && GM.IsUnitVisibleToPlayer(Tagged.Unit.Get()) && FVector::DistSquared2D(At, Origin) < FMath::Square(780.f)
			&& Grid->HasLineOfSightCells(Grid->WorldToCell(Origin), Grid->WorldToCell(At))))
		{
			Bounds += At;
		}
	}
	// Высокий персонаж тоже должен оставаться выше панели субтитров
	const bool bSeated = Speaker->IsStorySeated();
	const float Zoom = FMath::Clamp((bSeated ? 720.f : 950.f) + static_cast<float>(Bounds.GetSize().Size2D()) * 1.5f, bSeated ? 960.f : 1150.f, 3400.f);
	const FVector ScreenUp = Cam->GetActorForwardVector().GetSafeNormal2D();
	// Камера целится в пол. За столом нужен запас и над дальним рядом,
	// и под ближней лавкой, чтобы её не закрыли субтитры
	Cam->FocusOn(Bounds.GetCenter() - ScreenUp * Zoom * (bSeated ? 0.f : 0.12f));
	Cam->DebugZoom(Zoom);
}

void FTWStoryDirector::End(ATWGameMode& GM, bool bInWon, const FString& Text)
{
	if (bEnded)
	{
		return;
	}
	bEnded = true;
	bWon = bInWon;
	EndText = Text;
	if (bWon && GConfig)
	{
		GConfig->SetBool(GStoryIni, *Id, true, GGameUserSettingsIni);
		GConfig->Flush(false, GGameUserSettingsIni);
	}
	GM.StoryEnd(bWon);
	UE_LOG(LogTemp, Log, TEXT("TWStory: %s — %s (%s)"), *Id, bWon ? TEXT("победа") : TEXT("поражение"), *Text);
}

bool FTWStoryDirector::RunCoachAction(ATWGameMode& GM, const FJsonObject& A, FRunner& R, const FString& Action)
{
	ATWDigGrid* Grid = GM.EnsureGrid();
	FIntPoint Berth = InteriorBerth.Get(FIntPoint(-1,-1));
	if (A.HasField(TEXT("berth")) && !Resolve(GM, Str(A,TEXT("berth")), Berth, false)) return false;
	USceneComponent* Coach = Grid ? Grid->GetStoryTrainBody(Berth) : nullptr;
	FVector Sill;
	if (!Coach || !Grid->GetStoryTrainDoor(Berth, Sill)) return false;
	if (Action == TEXT("train_interior"))
	{
		const bool bInside = Bool(A,TEXT("inside"),true);
		if (!Grid->SetStoryTrainInterior(Berth,bInside)) return false;
		if (bInside) InteriorBerth = Berth;
		else InteriorBerth.Reset();
		return true;
	}
	const FVector2D Local(Num(A,TEXT("x"),0),Num(A,TEXT("y"),0));
	const float Yaw = Num(A,TEXT("yaw"),0);
	FVector At = Coach->GetComponentTransform().TransformPositionNoScale(FVector(Local.X, Local.Y, 0));
	At.Z = Sill.Z;
	if (Action == TEXT("train_point"))
	{
		Pointer = FPointer();
		Pointer.bOn = true;
		Pointer.Pos = At;
		Pointer.Coach = Coach;
		Pointer.Text = Str(A,TEXT("text"));
		Pointer.InteractFlag = Str(A,TEXT("interact_flag"));
		Pointer.InteractorTag = Str(A,TEXT("interactor"),TEXT("ivan"));
		return true;
	}
	ATWUnit* Unit = FindTaggedUnit(Str(A,TEXT("tag")));
	if (!Unit) return false;
	if (Action == TEXT("train_walk"))
	{
		if (!Unit->IsRidingStoryTrain(Coach) || !Unit->StartTrainWalk(Local, Yaw, Num(A,TEXT("dur"),1.), Str(A,TEXT("anim"),TEXT("Rifle_Walk")))) return false;
		R.WaitingForActors.Add(Unit);
		return true;
	}
	if (!Unit->IsRidingStoryTrain(Coach) && !Unit->BoardStoryTrain(Coach)) return false;
	const FRotator Rotation(0,Coach->GetComponentRotation().Yaw+Yaw,0);
	Unit->SetActorLocationAndRotation(At,Rotation);
	const bool bSeated = Bool(A,TEXT("sit"),false);
	const FString Clip = Str(A,TEXT("anim"),bSeated ? TEXT("MG_Sit") : TEXT("Rifle_Idle"));
	if (bSeated) Unit->StorySit(At,Rotation.Vector(),Clip,Num(A,TEXT("blend"),.2));
	else { Unit->StoryStand(FVector::ZeroVector); Unit->PlayScriptAnim(Clip,Bool(A,TEXT("loop"),true),.2f); }
	return true;
}

bool FTWStoryDirector::RunAction(ATWGameMode& GM, const FJsonObject& A, FRunner& R)
{
	const FString Do = Str(A, TEXT("a"));
	if (Do == TEXT("say")) { Say(GM, A); }
	else if (Do == TEXT("wait")) { R.Wait = static_cast<float>(Num(A, TEXT("t"), 1.0)); return false; }
	else if (Do == TEXT("wait_lines")) { R.bWaitLines = true; return false; }
	else if (Do == TEXT("hint")) { Hint = Str(A, TEXT("text")); HintTime = static_cast<float>(Num(A, TEXT("dur"), 8.0)); }
	else if (Do == TEXT("objective"))
	{
		FTWStoryObjective O;
		O.Id = Str(A, TEXT("id"));
		O.Text = Str(A, TEXT("text"));
		O.TimeLeft = static_cast<float>(Num(A, TEXT("timer"), -1.0));
		if (FTWStoryObjective* Old = FindObjective(O.Id)) { *Old = O; } else { Objectives.Add(O); }
		GM.PlaySfx2D(TEXT("S_BookWrite"), 0.5f);
	}
	else if (Do == TEXT("complete") || Do == TEXT("fail"))
	{
		if (FTWStoryObjective* O = FindObjective(Str(A, TEXT("id"))))
		{
			if (O->State == 0)
			{
				O->State = Do == TEXT("complete") ? 1 : 2;
				O->DoneAge = 0.f;
				GM.PlaySfx2D(TEXT("S_BookWrite"), 0.45f);
			}
		}
	}
	else if (Do == TEXT("remove"))
	{
		const FString ObjId = Str(A, TEXT("id"));
		Objectives.RemoveAll([&](const FTWStoryObjective& O) { return O.Id == ObjId; });
	}
	else if (Do == TEXT("spawn")) { Spawn(GM, A); }
	else if (Do == TEXT("order")) { Order(GM, Select(GM, A), A); }
	else if (Do == TEXT("close_house"))
	{
		FIntPoint First(0, 0), Last(0, 0);
		if (Resolve(GM, Str(A, TEXT("place")), First, false) && Resolve(GM, Str(A, TEXT("to")), Last, false))
		{
			GM.EnsureGrid()->CloseStoryHouse(First, Last);
		}
	}
	else if (Do == TEXT("camera"))
	{
		FIntPoint C;
		if (Resolve(GM, Str(A, TEXT("place")), C))
		{
			if (APlayerController* PC = GM.GetWorld()->GetFirstPlayerController())
			{
				if (ATWCameraPawn* Cam = Cast<ATWCameraPawn>(PC->GetPawn()))
				{
					FVector Focus = GM.EnsureGrid()->CellToWorld(C);
					if (A.HasField(TEXT("frame")))
					{
						TArray<FString> FrameTags;
						Str(A, TEXT("frame")).ParseIntoArray(FrameTags, TEXT(","), true);
						FBox Bounds(ForceInit);
						for (const FTagged& Tagged : Tags)
						{
							if (Tagged.Unit.IsValid() && FrameTags.Contains(Tagged.Tag)) { Bounds += Tagged.Unit->GetActorLocation(); }
						}
						if (Bounds.IsValid) { Focus = Bounds.GetCenter(); }
					}
					Cam->FocusOn(Focus);
					if (A.HasField(TEXT("yaw")))
					{
						Cam->SetActorRotation(FRotator(0.f, Num(A, TEXT("yaw"), 0.0), 0.f));
					}
					if (A.HasField(TEXT("zoom")))
					{
						Cam->DebugZoom(FMath::Clamp(static_cast<float>(Num(A, TEXT("zoom"), 1400.0)), 500.f, 5000.f));
					}
					if (A.HasField(TEXT("pitch"))) { Cam->SetStoryPitch(static_cast<float>(Num(A, TEXT("pitch"), -58.0))); }
					const bool bFrameShot = IsCinema() || InteriorBerth.IsSet();
					Cam->SetStoryFraming(bFrameShot ? static_cast<float>(Num(A, TEXT("focus_height_cm"), 0.0)) : 0.f,
						bFrameShot && Bool(A, TEXT("cut"), false));
				}
			}
		}
	}
	else if (Do == TEXT("flag"))
	{
		const FString Name = Str(A, TEXT("name"));
		if (Bool(A, TEXT("value"), true)) { Flags.Add(Name); } else { Flags.Remove(Name); }
	}
	else if (Do == TEXT("win")) { End(GM, true, Str(A, TEXT("text"))); }
	else if (Do == TEXT("lose")) { End(GM, false, Str(A, TEXT("text"))); }
	else if (Do == TEXT("rules"))
	{
		const TSharedPtr<FJsonObject>* Set = nullptr;
		if (A.TryGetObjectField(TEXT("set"), Set) && Set)
		{
			for (const auto& KV : (*Set)->Values)
			{
				bool B = false;
				double N = 0.0;
				if (KV.Value->TryGetBool(B)) RuleOverride.Add(FString(*KV.Key), FString(B ? TEXT("true") : TEXT("false")));
				else if (KV.Value->TryGetNumber(N)) RuleOverride.Add(FString(*KV.Key), FString::SanitizeFloat(N));
			}
		}
	}
	else if (Do == TEXT("supplies"))
	{
		ETWFaction F = ETWFaction::KingsLeave;
		if (FactionOf(GM, Str(A, TEXT("faction"), TEXT("player")), F))
		{
			GM.AddSupplies(F, static_cast<float>(Num(A, TEXT("amount"), 50.0)));
		}
	}
	else if (Do == TEXT("sfx"))
	{
		const FString Name = Str(A, TEXT("name"));
		const float Gain = static_cast<float>(Num(A, TEXT("volume"), 1.0));
		bool bPlaced = false;
		const FVector At = PlaceWorld(GM, Str(A, TEXT("place")), bPlaced);
		if (bPlaced) { GM.PlaySfx(*Name, At, Gain, 0.f); }
		else { GM.PlaySfx2D(*Name, Gain); }
#if !UE_BUILD_SHIPPING
		if (FParse::Param(FCommandLine::Get(), TEXT("twstorycapture")))
		{
			UE_LOG(LogTemp, Log, TEXT("TWStory sound %s placed=%d source=%s gain=%.2f"), *Name, bPlaced, *At.ToCompactString(), Gain);
		}
#endif
	}
	else if (Do == TEXT("story_fire"))
	{
		bool bPlaced = false;
		FVector At = PlaceWorld(GM, Str(A, TEXT("place")), bPlaced);
		if (bPlaced)
		{
			const float CellSize = GM.EnsureGrid()->CellSize;
			At += FVector(Num(A,TEXT("dx"),0),Num(A,TEXT("dy"),0),0) * CellSize;
			const FRotator Rotation(0,Num(A,TEXT("yaw"),0),0);
			if (auto* Fire = GM.GetWorld()->SpawnActor<ATWExplosionFX>(At,Rotation))
			{
				Fire->InitBurningTimber(FMath::Clamp(float(Num(A,TEXT("dur"),8)),.5f,120.f),
					FMath::Clamp(float(Num(A,TEXT("width"),145)),60.f,300.f),
					FMath::Clamp(float(Num(A,TEXT("height"),140)),50.f,270.f),Bool(A,TEXT("fallen"),false));
			}
		}
	}
	else if (Do == TEXT("story_cargo"))
	{
		const FString Kind = Str(A, TEXT("kind"));
		const FString Mode = Str(A, TEXT("mode"));
		const bool bServiceRifle = Kind == TEXT("service_rifle");
		if (Kind == TEXT("litter") || Kind == TEXT("rifle") || bServiceRifle)
		{
			ATWDigGrid* Grid = GM.EnsureGrid();
			const bool bLitter = Kind == TEXT("litter");
			if (Mode == TEXT("hide")) Grid->SetStoryCargo(bLitter, FVector::ZeroVector, 0.f, nullptr, true);
			else if (Mode == TEXT("carry"))
			{
				const auto Carriers = Select(GM, A);
				if (!Carriers.IsEmpty())
				{
					if (auto* Body = Carriers[0]->FindComponentByClass<USkeletalMeshComponent>())
						Grid->SetStoryCargo(bLitter, FVector::ZeroVector, 0.f, Body, false, bServiceRifle);
				}
			}
			else if (Mode == TEXT("place") || Mode == TEXT("put"))
			{
				bool bFound = false;
				const FVector At = PlaceWorld(GM, Str(A, TEXT("place")), bFound);
				if (bFound) Grid->SetStoryCargo(bLitter, At, Num(A,TEXT("yaw"),0), nullptr, false, bServiceRifle);
			}
		}
	}
	else if (Do == TEXT("story_lantern"))
	{
		const FString Mode = Str(A, TEXT("mode"));
		if (Mode == TEXT("take"))
		{
			for (ATWUnit* Carrier : Select(GM, A))
			{
				if (auto* Body = Carrier->FindComponentByClass<USkeletalMeshComponent>())
					GM.EnsureGrid()->SetStoryLantern(FVector::ZeroVector, Body);
				break;
			}
		}
		else
		{
			bool bFound = false;
			const FVector Anchor = PlaceWorld(GM, Str(A, TEXT("place")), bFound);
			if (bFound) GM.EnsureGrid()->SetStoryLantern(Anchor + FVector(0,0,Mode == TEXT("hang") ? 140 : 65), nullptr);
		}
	}
	else if (Do == TEXT("story_chain"))
	{
		bool bFound = false;
		const FVector Anchor = PlaceWorld(GM, Str(A, TEXT("place")), bFound);
		if (bFound) GM.EnsureGrid()->HangStoryChain(Anchor);
	}
	else if (Do == TEXT("hold_chain"))
	{
		bool bFound = false;
		const FVector Anchor = PlaceWorld(GM, Str(A,TEXT("place")), bFound);
		FVector Grip;
		if (bFound && GM.EnsureGrid()->GetStoryChainGrip(Anchor,Grip))
			for (ATWUnit* U : Select(GM,A)) { U->HoldStoryChain(Grip,Bool(A,TEXT("on"),true)); }
	}
	else if (Do == TEXT("suspended_beam"))
	{
		if (Bool(A, TEXT("drop"), false)) GM.EnsureGrid()->DropStoryBeam();
		else
		{
			bool bFound = false;
			const FVector Anchor = PlaceWorld(GM, Str(A, TEXT("place")), bFound);
			if (bFound) GM.EnsureGrid()->HangStoryBeam(Anchor + FVector(0,0,Num(A,TEXT("height"),250)));
		}
	}
	else if (Do == TEXT("collapse"))
	{
		FIntPoint Cell;
		if (Resolve(GM, Str(A, TEXT("place")), Cell, false))
		{
			ATWDigGrid* Grid = GM.EnsureGrid();
			const FVector At = Grid->CellToWorld(Cell);
			if (Grid->StartStoryRockfall(Cell))
			{
				GM.ExplodeAt(At, 160.f, 0.f, nullptr, false);
			}
			else
			{
				GM.PlaySfx(TEXT("S_Debris0"), At, 1.f, 0.f);
				GM.AddEffect(ETWFx::Dust, At + FVector(0, 0, 70), 155.f, 2.1f);
				GM.AddEffect(ETWFx::Smoke, At + FVector(0, 0, 25), 100.f, 2.8f);
			}
		}
	}
#if !UE_BUILD_SHIPPING
	else if (Do == TEXT("capture") && FParse::Param(FCommandLine::Get(), TEXT("twstorycapture")))
	{
		const FString Name = FPaths::MakeValidFileName(Str(A, TEXT("name"), TEXT("scene")));
		const FString Folder = FPaths::ProjectSavedDir() / TEXT("TWShots");
		bool bHasLookAt = false;
		FVector LookAt = PlaceWorld(GM, Str(A, TEXT("look_at")), bHasLookAt);
		if (A.HasField(TEXT("look_tag")))
		{
			FJsonObject Focus;
			Focus.SetStringField(TEXT("tag"), Str(A, TEXT("look_tag")));
			const TArray<ATWUnit*> Targets = Select(GM, Focus);
			if (!Targets.IsEmpty()) { LookAt = Targets[0]->GetActorLocation(); bHasLookAt = true; }
		}
		for (const FTagged& Tagged : Tags)
		{
			if (const ATWUnit* Unit = Tagged.Unit.Get())
			{
				const FVector At = Unit->GetActorLocation();
				const FIntPoint Cell = GM.EnsureGrid()->WorldToCell(At);
				UE_LOG(LogTemp, Log, TEXT("TWShot %s %s cell=%d,%d pos=%.0f,%.0f visible=%d hidden=%d"), *Name, *Tagged.Tag,
					Cell.X, Cell.Y, At.X, At.Y, GM.IsUnitVisibleToPlayer(Unit), Unit->IsHidden());
				if (bHasLookAt)
				{
					const auto* Mesh = Unit->FindComponentByClass<USkeletalMeshComponent>();
					const auto* Instance = Mesh ? Cast<UTWAnimInstance>(Mesh->GetAnimInstance()) : nullptr;
					if (Instance && Instance->GetCurrent())
					{
						const FVector Feet = (Mesh->GetBoneLocation(TEXT("foot_l")) + Mesh->GetBoneLocation(TEXT("foot_r"))) * 0.5f;
						const FVector ToFeet = (Feet - Mesh->GetBoneLocation(TEXT("pelvis"))).GetSafeNormal2D();
						const FVector ToFocus = (LookAt - At).GetSafeNormal2D();
						UE_LOG(LogTemp, Log, TEXT("TWPose %s %s clip=%s phase=%.2f feet_toward_focus=%.3f actor_toward_focus=%.3f yaw=%.1f head_z=%.1f pelvis_z=%.1f feet_z=%.1f"),
							*Name, *Tagged.Tag, *Instance->GetCurrent()->GetName(), Instance->GetPhase(),
							FVector::DotProduct(ToFeet, ToFocus), FVector::DotProduct(Unit->GetActorForwardVector(), ToFocus),
							Unit->GetActorRotation().Yaw, Mesh->GetBoneLocation(TEXT("head")).Z - At.Z,
							Mesh->GetBoneLocation(TEXT("pelvis")).Z - At.Z, Feet.Z - At.Z);
					}
				}
			}
		}
		IFileManager::Get().MakeDirectory(*Folder, true);
		FScreenshotRequest::RequestScreenshot(Folder / (Name + TEXT(".png")), true, false);
	}
#endif
	else if (Do == TEXT("lighting"))
	{
		const bool bNight = A.GetBoolField(TEXT("night"));
		const FName Dimmed(TEXT("TWStoryNightLight"));
		for (TActorIterator<ADirectionalLight> It(GM.GetWorld()); It; ++It)
		{
			if (It->ActorHasTag(Dimmed) == bNight) { continue; }
			ULightComponent* Light = It->GetLightComponent();
			Light->SetIntensity(Light->Intensity * (bNight ? 0.27f : 1.f / 0.27f));
			if (bNight) { It->Tags.AddUnique(Dimmed); }
			else { It->Tags.Remove(Dimmed); }
		}
	}
	else if (Do == TEXT("curtain"))
	{
		bool bPlaced = false;
		const FVector At = PlaceWorld(GM, Str(A, TEXT("place")), bPlaced);
		if (bPlaced) { ATWStoryCurtain::SetOpen(GM.GetWorld(), At, A.GetBoolField(TEXT("open"))); }
	}
	else if (Do == TEXT("slide_wardrobe"))
	{
		FIntPoint Cell;
		if (Resolve(GM, Str(A, TEXT("place")), Cell, false))
		{
			const TArray<ATWUnit*> Actors = Select(GM, A);
			ATWUnit* Pusher = Actors.IsEmpty() ? nullptr : Actors[0];
			GM.EnsureGrid()->SlideStoryWardrobe(Cell, static_cast<float>(Num(A, TEXT("dx"), -0.75)),
				static_cast<float>(Num(A, TEXT("dur"), 1.1)), Pusher);
		}
	}
	else if (Do == TEXT("gas"))
	{
		FIntPoint C;
		if (Resolve(GM, Str(A, TEXT("place")), C))
		{
			GM.SpawnGasCloud(GM.EnsureGrid()->CellToWorld(C), true);
		}
	}
	else if (Do == TEXT("wave")) { GM.DebugTriggerWave(); }
	else if (Do == TEXT("notice")) { GM.PushNotice(GM.GetPlayerFaction(), Str(A, TEXT("text"))); }
	else if (Do == TEXT("kill"))
	{
		for (ATWUnit* U : Select(GM, A)) { U->Destroy(); }
	}

	else if (Do == TEXT("slay")) { for (ATWUnit* U : Select(GM, A)) U->StoryKill(); }
	else if (Do == TEXT("corpse"))
	{
		for (ATWUnit* U : Select(GM, A))
		{
			if (Bool(A, TEXT("shadow"), false)) { U->SetStoryShadow(true, true); }
			U->StoryPlaceCorpse(Str(A, TEXT("anim"), TEXT("Death")));
		}
	}
	else if (Do == TEXT("immortal")) { for (ATWUnit* U : Select(GM, A)) U->SetStoryImmortal(Bool(A, TEXT("on"), true)); }
	else if (Do == TEXT("passive")) { for (ATWUnit* U : Select(GM, A)) U->SetStoryPassive(Bool(A, TEXT("on"), true)); }
	else if (Do == TEXT("down"))
	{
		for (ATWUnit* U : Select(GM, A))
		{
			U->SetStoryImmortal(false);
			U->DebugDown(Bool(A, TEXT("waiting"), false));
			if (Bool(A, TEXT("litter"), false))
			{
				U->BindToStoryLitter();
			}
			U->SetStoryImmortal(Bool(A, TEXT("protected"), false));
		}
	}
	else if (Do == TEXT("hurt"))
	{
		const float Fraction = static_cast<float>(Num(A, TEXT("frac"), 0.4));
		for (ATWUnit* U : Select(GM, A)) U->DebugHurt(Fraction);
	}
	else if (Do == TEXT("brace")) { for (ATWUnit* U : Select(GM, A)) if (U->IsBraced() != Bool(A, TEXT("on"), true)) U->ToggleBrace(); }
	else if (Do == TEXT("engineering_stock"))
	{
		for (ATWUnit* U : Select(GM, A))
		{
			U->RefillPracticeDynamite();
			const float Shortfall = 80.f - GM.GetSupplies(U->GetFaction());
			if (Shortfall > 0.f) { GM.AddSupplies(U->GetFaction(), Shortfall); }
		}
	}
	else if (Do == TEXT("medic_auto")) { for (ATWUnit* U : Select(GM, A)) U->SetMedicAuto(Bool(A, TEXT("on"), true)); }
	else if (Do == TEXT("grenades")) { for (ATWUnit* U : Select(GM, A)) U->GiveGrenades(static_cast<int32>(Num(A, TEXT("n"), 1))); }
	else if (Do == TEXT("flares")) { for (ATWUnit* U : Select(GM, A)) U->AddFlares(static_cast<int32>(Num(A, TEXT("n"), 1))); }
	else if (Do == TEXT("look"))
	{
		const FString Name = Str(A, TEXT("name"), TEXT("none"));
		for (ATWUnit* U : Select(GM, A)) { U->SetStoryLook(Name == TEXT("none") ? Name : TEXT("SK_Civ_") + Name); }
	}
	else if (Do == TEXT("attack"))
	{
		FJsonObject Sel;
		Sel.SetStringField(TEXT("tag"), Str(A, TEXT("at")));
		const TArray<ATWUnit*> Foes = Select(GM, Sel);
		const TArray<ATWUnit*> Who = Select(GM, A);
		for (int32 i = 0; i < Who.Num() && Foes.Num(); ++i)
		{
			Who[i]->SetStoryPassive(false);
			Who[i]->CommandAttack(Foes[i % Foes.Num()], Bool(A, TEXT("bayonet"), false));
		}
	}
	else if (Do == TEXT("shield_rescue"))
	{
		FJsonObject Target;
		Target.SetStringField(TEXT("tag"), Str(A, TEXT("at")));
		const TArray<ATWUnit*> Victims = Select(GM, Target);
		const TArray<ATWUnit*> Rescuers = Select(GM, A);
		ATWUnit* Witness = nullptr;
		if (A.HasField(TEXT("toward")))
		{
			Target.SetStringField(TEXT("tag"), Str(A, TEXT("toward")));
			const TArray<ATWUnit*> Witnesses = Select(GM, Target);
			if (!Witnesses.IsEmpty()) Witness = Witnesses[0];
		}
		if (Victims.Num() && Rescuers.Num() && Rescuers[0]->StartStoryShieldRescue(*Victims[0], Witness))
		{
			R.WaitingForActors.Add(Rescuers[0]);
		}
		else
		{
			UE_LOG(LogTemp, Warning, TEXT("TWStory: shield rescue could not start"));
			for (ATWUnit* Victim : Victims) { Victim->StoryPlaceCorpse(TEXT("Death")); }
		}
	}
	else if (Do == TEXT("shadow"))
	{
		const FString Tag = Str(A, TEXT("tag"));
		for (const FTagged& Actor : Tags)
		{
			if (Actor.Tag == Tag && Actor.Unit.IsValid()) { Actor.Unit->SetStoryShadow(Bool(A, TEXT("on"), true), false, Num(A, TEXT("dur"), 0)); }
		}
	}
	else if (Do == TEXT("grenade"))
	{
		bool bOk = false;
		const FVector P = PlaceWorld(GM, Str(A, TEXT("place")), bOk);
		if (bOk)
		{
			FJsonObject VictimSelector;
			VictimSelector.SetStringField(TEXT("tag"), Str(A, TEXT("at")));
			const TArray<ATWUnit*> Victims = Select(GM, VictimSelector);
			for (ATWUnit* U : Select(GM, A))
			{
				if (!Victims.IsEmpty())
				{
					U->CommandStoryGrenade(P, Victims);
					if (U->IsAwaitingStoryGrenadeRelease())
					{
						R.WaitingForActors.Add(U);
					}
				}
				else
				{
					U->GiveGrenades(1);
					U->CommandThrowGrenade(P);
				}
			}
		}
	}
	else if (Do == TEXT("sit") || Do == TEXT("step_to_seat"))
	{
		bool bOk = false;
		const FVector P = PlaceWorld(GM, Str(A, TEXT("place")), bOk);
		const TArray<ATWUnit*> Who = Select(GM, A);
		int32 Seat = static_cast<int32>(Num(A, TEXT("seat"), 0.0));
		for (ATWUnit* U : Who)
		{
			FVector SeatPos, Face, Exit;
			if (bOk && GM.EnsureGrid()->FindSeat(P, Seat++, SeatPos, Face, Exit))
			{
				if (Do == TEXT("step_to_seat"))
				{
					U->WalkAtStorySeat(SeatPos, 160.f, Face.Rotation().Yaw);
					R.WaitingForActors.Add(U);
				}
				else
				{
					U->StorySit(SeatPos, Face, Str(A, TEXT("anim"), TEXT("Sit")), Num(A, TEXT("blend"), 0.0));
					SeatExits.Add(U->GetUniqueID(), Exit);
				}
			}
			else
			{
				UE_LOG(LogTemp, Warning, TEXT("TWStory: sit — рядом с «%s» нет свободного сиденья"), *Str(A, TEXT("place")));
			}
		}
	}
	else if (Do == TEXT("approach"))
	{
		// подойти вплотную (на dist см) к тому, кому что-то передают
		FJsonObject Sel;
		Sel.SetStringField(TEXT("tag"), Str(A, TEXT("to")));
		const TArray<ATWUnit*> To = Select(GM, Sel);
		if (To.Num())
		{
			const FVector T = To[0]->GetActorLocation();
			const float Dist = static_cast<float>(Num(A, TEXT("dist"), 75.0));
			for (ATWUnit* U : Select(GM, A))
			{
				FVector Dir = (U->GetActorLocation() - T) * FVector(1, 1, 0);
				Dir = Dir.IsNearlyZero() ? FVector(1, 0, 0) : Dir.GetSafeNormal();
				U->CommandMoveToSpot(T + Dir * Dist, -Dir);
				if (Bool(A, TEXT("run"), false)) { U->SetRunOrder(true); }
			}
		}
	}
	else if (Do == TEXT("attire"))
	{
		for (ATWUnit* Unit : Select(GM, A)) { Unit->SetStoryAttire(Str(A, TEXT("style"))); }
	}
	else if (Do == TEXT("kit"))
	{
		const FString Mode = Str(A, TEXT("mode"));
		if (Mode == TEXT("place"))
		{
			FIntPoint Cell;
			if (Resolve(GM, Str(A, TEXT("place")), Cell, false))
			{
				ATWDigGrid* Grid = GM.EnsureGrid();
				const int32 Stride = FMath::RoundToInt(Num(A, TEXT("stride_x"), 0.0));
				for (ATWUnit* U : Select(GM, A))
				{
					for (const ATWDigGrid::FTWProp& Prop : Grid->GetProps())
					{
						const FVector At = Grid->GetActorLocation() + Prop.Pos;
						if (Prop.Type == ATWDigGrid::PropChest && Grid->WorldToCell(At) == Cell)
						{
							U->PlaceStoryKit(At + FVector(0, 0, 49), Prop.Yaw);
							break;
						}
					}
					Cell.X += Stride;
				}
			}
		}
		else for (ATWUnit* U : Select(GM, A))
		{
			if (Mode == TEXT("approach")) { U->ApproachStoryKit(); R.WaitingForActors.Add(U); }
			else { U->AttachStoryKit(Mode == TEXT("wear")); }
		}
	}
	else if (Do == TEXT("list_sheet"))
	{
		const FString Mode = Str(A, TEXT("mode"));
		if (Mode == TEXT("pass") || Mode == TEXT("prepare"))
		{
			FJsonObject Target;
			Target.SetStringField(TEXT("tag"), Str(A, TEXT("to")));
			const TArray<ATWUnit*> Recipients = Select(GM, Target);
			if (Recipients.Num())
			{
				for (ATWUnit* U : Select(GM, A))
				{
					if (Mode == TEXT("prepare")) { U->StageEvacuationList(Recipients[0]); }
					else { U->PassEvacuationList(Recipients[0]); }
				}
			}
		}
		else { for (ATWUnit* U : Select(GM, A)) { U->SetEvacuationList(Mode == TEXT("show")); } }
	}
	else if (Do == TEXT("handshake"))
	{
		FJsonObject Target;
		Target.SetStringField(TEXT("tag"), Str(A,TEXT("with"),Str(A,TEXT("other"))));
		const auto Leads=Select(GM,A), Partners=Select(GM,Target);
		if (Leads.Num() && Partners.Num() && Leads[0]->StartStoryHandshake(Partners[0]))
		{
			R.WaitingForActors.Add(Leads[0]);
		}
	}
	else if (Do == TEXT("hold"))
	{
		for (ATWUnit* U : Select(GM, A)) { U->SetHeldBook(Str(A, TEXT("what"), TEXT("book")) != TEXT("off")); }
	}
	else if (Do == TEXT("tend"))
	{
		// продавцы — каждый за свой (ближайший свободный) прилавок
		TArray<FVector> Spots, Faces;
		GM.EnsureGrid()->GetStallSpots(Spots, Faces);
		int32 N = 0;
		for (ATWUnit* U : Select(GM, A))
		{
			int32 Best = INDEX_NONE;
			float BestD = TNumericLimits<float>::Max();
			for (int32 i = 0; i < Spots.Num(); ++i)
			{
				const float D = FVector::DistSquared2D(Spots[i], U->GetActorLocation());
				if (D >= BestD)
				{
					continue;
				}
				const bool bOccupied = GM.GetUnits().ContainsByPredicate([&](const ATWUnit* Other)
				{
					return Other && Other != U && Other->IsAlive()
						&& FVector::DistSquared2D(Other->GetActorLocation(), Spots[i]) < FMath::Square(95.f);
				});
				if (!bOccupied)
				{
					BestD = D;
					Best = i;
				}
			}
			if (Best == INDEX_NONE)
			{
				continue;
			}
			U->StorySit(Spots[Best], Faces[Best], (N++ % 2) ? TEXT("Civ_Look") : TEXT("Civ_Talk"));
			SeatExits.Add(U->GetUniqueID(), Spots[Best] + Faces[Best] * 120.f);
		}
	}
	else if (Do == TEXT("stand"))
	{
		for (ATWUnit* U : Select(GM, A))
		{
			const FVector* Exit = SeatExits.Find(U->GetUniqueID());
			if (Exit && Bool(A, TEXT("walk"), false))
			{
				U->StoryStand(FVector::ZeroVector);
				U->WalkAtStorySeat(*Exit, 145.f);
				R.WaitingForActors.Add(U);
			}
			else
			{
				U->StoryStand(Exit ? *Exit : FVector::ZeroVector);
			}
			SeatExits.Remove(U->GetUniqueID());
		}
	}
	else if (Do == TEXT("hud"))
	{
		// hud none | all | top minimap selection reinforce commands bars (со знаком + или - — добавить/убрать)
		TArray<FString> Parts;
		Str(A, TEXT("parts")).ParseIntoArray(Parts, TEXT(" "));
		for (FString P : Parts)
		{
			int32 Sign = 0;
			if (P.StartsWith(TEXT("+"))) { Sign = 1; P.RightChopInline(1); }
			else if (P.StartsWith(TEXT("-"))) { Sign = -1; P.RightChopInline(1); }
			uint32 Bit = 0;
			if (P == TEXT("all")) Bit = HudAll;
			else if (P == TEXT("top")) Bit = HudTop;
			else if (P == TEXT("minimap")) Bit = HudMinimap;
			else if (P == TEXT("selection")) Bit = HudSelection;
			else if (P == TEXT("reinforce")) Bit = HudReinforce;
			else if (P == TEXT("commands")) Bit = HudCommands;
			else if (P == TEXT("bayonet")) Bit = HudBayonet;
			else if (P == TEXT("bars")) Bit = HudBars;
			else if (P == TEXT("none")) { HudMask = 0; continue; }
			if (Sign == 0 && P == Parts[0] && Parts[0] != TEXT("all")) { HudMask = 0; }   // список без знаков — «только эти»
			HudMask = Sign < 0 ? (HudMask & ~Bit) : (HudMask | Bit);
		}
	}
	else if (Do == TEXT("point"))
	{
		Pointer = FPointer();
		if (Bool(A, TEXT("on"), true))
		{
			bool bOk = false;
			if (A.HasField(TEXT("tag")))
			{
				const TArray<ATWUnit*> Who = Select(GM, A);
				if (Who.Num()) { Pointer.Unit = Who[0]; bOk = true; }
			}
			else
			{
				Pointer.Pos = PlaceWorld(GM, Str(A, TEXT("place")), bOk);
				if (bOk) { Pointer.Pos.Y += GM.EnsureGrid()->CellSize * Num(A, TEXT("dy"), 0.0); }
			}
			Pointer.bOn = bOk;
			Pointer.Text = Str(A, TEXT("text"));
			Pointer.ShotFlag = Str(A, TEXT("shot_flag"));
			Pointer.ShooterTag = Str(A, TEXT("shooter"));
			Pointer.InteractFlag = Str(A, TEXT("interact_flag"));
			Pointer.InteractorTag = Str(A, TEXT("interactor"), TEXT("ivan"));
			Pointer.Pos.Z += Num(A, TEXT("height"), 0.f);
		}
	}
	else if (Do == TEXT("journal_unlock"))
	{
		if (!bJournalUnlocked && !Bool(A, TEXT("quiet"), false))
		{
			bJournalNew = true;
			GM.PlaySfx2D(TEXT("S_BookOpen"), 0.6f);
		}
		bJournalUnlocked = true;
	}
	else if (Do == TEXT("journal_reset"))
	{
		IFileManager::Get().Delete(*JournalPath(), false, true, true);
		bJournalUnlocked = false;
	}
	else if (Do == TEXT("peace")) { bPeace = Bool(A, TEXT("on"), true); }

	else if (Do == TEXT("fade"))
	{
		const bool bOut = Str(A, TEXT("dir"), TEXT("out")) == TEXT("out");
		FadeTarget = bOut ? FMath::Clamp(static_cast<float>(Num(A, TEXT("opacity"), 1.0)), 0.f, 1.f) : 0.f;
		FadeSpeed = FMath::Abs(FadeTarget - FadeAlpha) / FMath::Max(0.05f, static_cast<float>(Num(A, TEXT("t"), 1.0)));
		if (bOut || A.HasField(TEXT("title")))
		{
			FadeTitle = Str(A, TEXT("title"));
			FadeSub = Str(A, TEXT("sub"));
		}
	}
	else if (Do == TEXT("cinema"))
	{
		const bool bWasCinema = bCinema;
		bCinema = Bool(A, TEXT("on"), true);
		if (FParse::Param(FCommandLine::Get(), TEXT("twstorycapture")))
		{
			UE_LOG(LogTemp, Log, TEXT("TWStory cinema %s %s t=%.3f"), *Id, bCinema ? TEXT("on") : TEXT("off"), GM.GetWorld()->GetTimeSeconds());
		}
		if (ATWPlayerController* PC = Cast<ATWPlayerController>(GM.GetWorld()->GetFirstPlayerController()))
		{
			const bool bKeepSelection = Id == TEXT("ch5a") || Id == TEXT("ch5b") || Id == TEXT("ch5c");
			if (bWasCinema && !bCinema && !InteriorBerth.IsSet())
			{
				if (ATWCameraPawn* Camera = Cast<ATWCameraPawn>(PC->GetPawn())) { Camera->SetStoryFraming(0.f); }
			}
			if (bCinema && (!bKeepSelection || !bWasCinema))
			{
				if (bKeepSelection) PreCinemaSelection = PC->GetSelection();
				PC->ClearSelectionPublic();
			}
			else if (bKeepSelection && bWasCinema && !bCinema)
			{
				PC->RestoreStorySelection(PreCinemaSelection);
				PreCinemaSelection.Reset();
			}
		}
	}
	else if (Do == TEXT("teleport") || Do == TEXT("face"))
	{
		bool bOk = false, bFaceOk = false;
		FVector P = Do == TEXT("teleport") ? PlaceWorld(GM, Str(A, TEXT("place")), bOk) : FVector::ZeroVector;
		if (bOk && (A.HasField(TEXT("dx")) || A.HasField(TEXT("dy"))))
		{
			const double CellSize = GM.EnsureGrid()->CellSize;
			P += FVector(Num(A, TEXT("dx"), 0.0) * CellSize, Num(A, TEXT("dy"), 0.0) * CellSize, 0.0);
		}
		FVector FaceTo = A.HasField(TEXT("face")) ? PlaceWorld(GM, Str(A, TEXT("face")), bFaceOk) : FVector::ZeroVector;
		if (A.HasField(TEXT("to")))
		{
			FJsonObject Sel;
			Sel.SetStringField(TEXT("tag"), Str(A, TEXT("to")));
			const TArray<ATWUnit*> Other = Select(GM, Sel);
			if (Other.Num()) { FaceTo = Other[0]->GetActorLocation(); bFaceOk = true; }
		}
		const TArray<ATWUnit*> Who = Select(GM, A);
		for (int32 i = 0; i < Who.Num(); ++i)
		{
			if (bOk)
			{
				const FVector Spot = P + FRotator(0.f, i * 137.5f, 0.f).Vector() * (i ? 70.f + 25.f * i : 0.f);
				Who[i]->StoryTeleport(Spot, bFaceOk ? FaceTo : Spot + Who[i]->GetActorForwardVector(), Bool(A, TEXT("floor"), false));
			}
			else if (bFaceOk && A.HasField(TEXT("anim")))
			{
				const FVector At = Who[i]->GetActorLocation();
				const float Turn = FMath::FindDeltaAngleDegrees(Who[i]->GetActorRotation().Yaw, (FaceTo - At).Rotation().Yaw);
				const bool bHalfTurn = FMath::IsNearlyEqual(FMath::Abs(Turn), 180.f, .05f);
				const FString Clip = Str(A, TEXT("anim")) + (Turn >= 0.f || bHalfTurn ? TEXT("R") : TEXT("L"));
				Who[i]->StartStoryTraverse(At, FaceTo, Num(A, TEXT("dur"), 1.0), Clip, false, 0.f, true);
				R.WaitingForActors.Add(Who[i]);
			}
			else if (bFaceOk)
			{
				Who[i]->FaceTowards(FaceTo);
			}
		}
	}
	else if (Do == TEXT("traverse"))
	{
		FIntPoint Cell;
		if (Resolve(GM, Str(A, TEXT("place")), Cell, false))
		{
			ATWDigGrid* Grid = GM.EnsureGrid();
			FVector Dest = Grid->CellToWorld(Cell);
			Dest.X += Grid->CellSize * Num(A, TEXT("dx"), 0.0);
			Dest.Y += Grid->CellSize * Num(A, TEXT("dy"), 0.0);
			Dest.Z += Num(A, TEXT("rise_cm"), 0.0);
			FIntPoint FaceCell;
			const bool bHasFace = A.HasField(TEXT("face")) && Resolve(GM, Str(A, TEXT("face")), FaceCell, false);
			TOptional<float> EndYaw;
			if (A.HasField(TEXT("end_yaw")))
			{
				EndYaw = static_cast<float>(Num(A, TEXT("end_yaw"), 0.0));
			}
			for (ATWUnit* U : Select(GM, A))
			{
				U->StartStoryTraverse(Dest, bHasFace ? Grid->CellToWorld(FaceCell) : Dest, static_cast<float>(Num(A, TEXT("dur"), 1.0)),
					Str(A, TEXT("anim")), Bool(A, TEXT("slide"), false), static_cast<float>(Num(A, TEXT("yaw"), 0.0)),
					Bool(A, TEXT("sync"), false), EndYaw);
				R.WaitingForActors.Add(U);
			}
		}
	}
	else if (Do == TEXT("train_interior") || Do == TEXT("train_spot") || Do == TEXT("train_walk") || Do == TEXT("train_point"))
	{
		if (!RunCoachAction(GM,A,R,Do))
		{
			UE_LOG(LogTemp, Error, TEXT("TWStory %s: %s failed for %s"), *Id,*Do,*Str(A,TEXT("tag")));
			End(GM,false,TEXT("Вагон не готов принять пассажиров."));
			return false;
		}
	}
	else if (Do == TEXT("train_arrive") || Do == TEXT("train_depart"))
	{
		ATWDigGrid* Grid = GM.EnsureGrid();
		FIntPoint Berth;
		const bool bDeparture = Do == TEXT("train_depart");
		bool bStarted = false;
		if (Grid && Resolve(GM, Str(A, TEXT("berth")), Berth, false))
		{
			if (bDeparture)
			{
				const ATWUnit* Passenger = FindTaggedUnit(Str(A, TEXT("tag")));
				bStarted = Passenger && Passenger->IsRidingStoryTrain(Grid->GetStoryTrainBody(Berth)) && Grid->StartStoryTrainDeparture(Berth);
			}
			else { bStarted = Grid->StartStoryTrainArrival(Berth); }
		}
		if (!bStarted)
		{
			UE_LOG(LogTemp, Error, TEXT("TWStory %s: %s failed at berth %s"), *Id, *Do, *Str(A, TEXT("berth")));
			End(GM, false, TEXT("Состав не готов к движению."));
			return false;
		}
		R.WaitingForTrain = Berth;
		R.bAwaitDeparture = bDeparture;
		FIntPoint Portal;
		const TCHAR* TrackField = bDeparture ? TEXT("track_to") : TEXT("track_from");
		if (Resolve(GM, Str(A, TrackField), Portal, false))
		{
			R.ApproachCameraLimit = Grid->CellToWorld(Portal);
		}
	}
	else if (Do == TEXT("train_pull"))
	{
		ATWDigGrid* Grid = GM.EnsureGrid();
		ATWUnit* Ivan = FindTaggedUnit(Str(A,TEXT("tag")));
		ATWUnit* Sofia = FindTaggedUnit(Str(A,TEXT("left")));
		ATWUnit* Roma = FindTaggedUnit(Str(A,TEXT("right")));
		FIntPoint Berth;
		FVector Sill;
		if (!Grid || !Ivan || !Resolve(GM,Str(A,TEXT("berth")),Berth,false) || !Grid->IsStoryTrainStopped(Berth)
			|| !Grid->GetStoryTrainDoor(Berth,Sill) || !Ivan->StartStoryPull(Sofia,Roma,Sill))
		{
			End(GM,false,TEXT("Некому помочь Ивану подняться."));
			return false;
		}
		R.WaitingForActors.Add(Ivan);
	}
	else if (Do == TEXT("disembark") || Do == TEXT("train_board"))
	{
		ATWDigGrid* Grid = GM.EnsureGrid();
		FIntPoint Berth, Landing;
		FVector Sill = FVector::ZeroVector;
		ATWUnit* Unit = FindTaggedUnit(Str(A, TEXT("tag")));
		const bool bWreckExit = Do == TEXT("disembark") && Bool(A, TEXT("from_wreck"), false);
		bool bOk = Grid && Unit && Resolve(GM, Str(A, TEXT("berth")), Berth, false)
			&& (bWreckExit ? Grid->HasStoryTrainDeparted(Berth) : Grid->IsStoryTrainStopped(Berth))
			&& Grid->GetStoryTrainDoor(Berth, Sill, static_cast<int32>(Num(A, TEXT("door"), 0)));
		if (bOk && bWreckExit)
		{
			const USceneComponent* Coach = Grid->GetStoryTrainBody(Berth);
			const FVector From = Unit->GetActorLocation();
			const FVector Side = Coach->GetRightVector().GetSafeNormal2D();
			FVector Floor = From + Side * 135.f;
			Landing = Grid->WorldToCell(Floor);
			Floor.Z = Grid->CellToWorld(Landing).Z;
			bOk = FVector::Dist2D(From,Sill) <= 35.f && Grid->IsOpen(Landing) && Unit->IsRidingStoryTrain(Coach);
			if (bOk)
			{
				Unit->StoryTeleport(From,Floor,true);
				Unit->StartDrop(From,Floor,.53f);
				R.WaitingForActors.Add(Unit);
			}
		}
		else if (bOk && Do == TEXT("disembark"))
		{
			bOk = Resolve(GM, Str(A, TEXT("place")), Landing, false) && Grid->IsOpen(Landing);
			if (bOk)
			{
				Sill.X += Num(A, TEXT("door_dx_cm"), 0);
				const FVector Floor = Grid->CellToWorld(Landing) +
					FVector(Num(A, TEXT("dx"), 0), Num(A, TEXT("dy"), 0), 0) * Grid->CellSize;
				if (Unit->IsRidingStoryTrain(Grid->GetStoryTrainBody(Berth)))
				{
					Unit->StoryStand(FVector::ZeroVector);
					Unit->StoryTeleport(Sill,Floor,true);
				}
				Unit->StartDrop(Sill, Floor, .5f);
			}
		}
		else if (bOk)
		{
			// Под открытой дверью ещё есть перрон. Одной близости к вагону для посадки мало
			const FVector Delta = Unit->GetActorLocation() - Sill;
			bOk = Delta.Size2D() <= 105.f && FMath::Abs(Delta.Z) <= 35.f && Unit->BoardStoryTrain(Grid->GetStoryTrainBody(Berth));
		}
		if (!bOk)
		{
			UE_LOG(LogTemp, Error, TEXT("TWStory %s: %s failed for %s at %s"), *Id, *Do, *Str(A, TEXT("tag")), *Str(A, TEXT("berth")));
			End(GM, false, TEXT("Не удалось пройти через дверь вагона."));
			return false;
		}
	}
	else if (Do == TEXT("coach_close"))
	{
		GM.EnsureGrid()->CloseEvacCoach();
	}
	else if (Do == TEXT("boarded"))
	{
		// A passenger leaves the playable scene only after walking into the covered car.
		for (ATWUnit* Passenger : Select(GM, A))
		{
			UE_LOG(LogTemp, Log, TEXT("TWStory boarded %s"), *Passenger->GetStoryName());
			Passenger->Destroy();
		}
	}
	else if (Do == TEXT("anim"))
	{
		for (ATWUnit* U : Select(GM, A))
		{
			U->PlayScriptAnim(Str(A, TEXT("name"), TEXT("none")), Bool(A, TEXT("loop"), true), static_cast<float>(Num(A, TEXT("blend"), 0.0)));
		}
	}
	else if (Do == TEXT("select"))
	{
		const TArray<ATWUnit*> Who = Select(GM, A);
		if (ATWPlayerController* PC = Cast<ATWPlayerController>(GM.GetWorld()->GetFirstPlayerController()))
		{
			if (Who.Num()) PC->SelectOnly(Who[0]); else PC->ClearSelectionPublic();
		}
	}
	else if (Do == TEXT("civ")) { for (ATWUnit* U : Select(GM, A)) U->SetCivilian(Bool(A, TEXT("on"), true)); }
	else if (Do == TEXT("noselect")) { for (ATWUnit* U : Select(GM, A)) U->SetNoSelect(Bool(A, TEXT("on"), true)); }
	else if (Do == TEXT("label")) { for (ATWUnit* U : Select(GM, A)) U->SetStoryName(Str(A, TEXT("name"))); }
	else if (Do == TEXT("scale")) { for (ATWUnit* U : Select(GM, A)) U->SetBodyScale(static_cast<float>(Num(A, TEXT("s"), 1.0))); }
	else if (Do == TEXT("wander"))
	{
		const bool bOn = Bool(A, TEXT("on"), true);
		for (ATWUnit* U : Select(GM, A))
		{
			Wanderers.RemoveAll([U](const FWanderer& W) { return W.Unit.Get() == U; });
			if (bOn)
			{
				Wanderers.Add({ U, GM.EnsureGrid()->WorldToCell(U->GetActorLocation()), static_cast<int32>(Num(A, TEXT("radius"), 4.0)), FMath::FRandRange(0.5f, 3.f) });
			}
		}
	}
	else if (Do == TEXT("stonetarget")) { for (ATWUnit* U : Select(GM, A)) U->SetStoneTarget(Bool(A, TEXT("on"), true)); }
	else if (Do == TEXT("stones"))
	{
		// авто-бросальщик: кидает в тег «at» каждые 2–3 с, пока не выключат
		const bool bOn = Bool(A, TEXT("on"), true);
		for (ATWUnit* U : Select(GM, A))
		{
			Throwers.RemoveAll([U](const FThrower& T) { return T.Who.Get() == U; });
			if (bOn)
			{
				Throwers.Add({ U, Str(A, TEXT("at")), 1.2f });
			}
		}
	}
	else if (Do == TEXT("lore"))
	{
		FIntPoint Cell;
		if (Resolve(GM, Str(A, TEXT("place")), Cell))
		{
			const FString Key = Str(A, TEXT("id"), Str(A, TEXT("place")));
			Lore.Add({GM.EnsureGrid()->PlaceReadingProp(Cell, Str(A, TEXT("model")), int32(Num(A, TEXT("page"), INDEX_NONE))),
				{Id + TEXT("_lore_") + Key, Str(A, TEXT("title")), Str(A, TEXT("text")), FString()}});
		}
	}
	else if (Do == TEXT("journal"))
	{
		SaveJournalEntry({ Str(A, TEXT("id")), Str(A, TEXT("title")), Str(A, TEXT("text")), Str(A, TEXT("sketch")) });
	}
	else if (Do == TEXT("journal_write"))
	{
		JournalWriteId = Str(A, TEXT("id"));
		R.bWaitJournal = true;
		return false;
	}
	else if (Do == TEXT("next"))
	{
		// глава пройдена: отметка в кампании и сразу следующая (её экран загрузки — страница блокнота)
		if (GConfig)
		{
			GConfig->SetBool(GStoryIni, *Id, true, GGameUserSettingsIni);
			GConfig->Flush(false, GGameUserSettingsIni);
		}
		if (ATWPlayerController* PC = Cast<ATWPlayerController>(GM.GetWorld()->GetFirstPlayerController()))
		{
			PC->StartMission(Str(A, TEXT("mission")));
		}
		bEnded = true;
	}
	else
	{
		UE_LOG(LogTemp, Warning, TEXT("TWStory: неизвестное действие «%s»"), *Do);
	}
	return true;
}

bool FTWStoryDirector::CanInteractAtPointer(const ATWUnit* Unit) const
{
	return IsActive() && !bCinema && Pointer.bOn && !Pointer.InteractFlag.IsEmpty() &&
		Unit && Unit->IsActive() && (Pointer.Coach.IsValid() ? Unit->IsRidingStoryTrain(Pointer.Coach.Get()) :
			FVector::DistSquared2D(Unit->GetActorLocation(), Pointer.Pos) <= FMath::Square(170.f)) &&
		Tags.ContainsByPredicate([&](const FTagged& T){ return T.Tag == Pointer.InteractorTag && T.Unit.Get() == Unit; });
}

bool FTWStoryDirector::InteractAtPointer(ATWUnit* Unit)
{
	if (!CanInteractAtPointer(Unit)) return false;
	Unit->CommandStop();
	Flags.Add(Pointer.InteractFlag);
	Pointer = FPointer();
	return true;
}

bool FTWStoryDirector::TryShootStoryTarget(ATWGameMode& GM, ATWUnit& Unit, const FVector& AimWorld)
{
	if (!bLoaded || bCinema || !Pointer.bOn || Pointer.ShotFlag.IsEmpty() || !Unit.IsActive() ||
		Unit.GetFaction() != GM.GetPlayerFaction() || FVector::Dist(AimWorld, Pointer.Pos) > 160.f)
		return false;
	if (!Tags.ContainsByPredicate([&](const FTagged& T){ return T.Tag == Pointer.ShooterTag && T.Unit.Get() == &Unit; }))
		return false;
	Unit.CommandStop();
	Unit.FaceTowards(Pointer.Pos);
	Unit.PlayScriptAnim(TEXT("Rifle_Shoot"), false, .08f);
	const FVector Origin = Unit.GetActorLocation() + Unit.GetActorForwardVector() * 65.f + FVector(0,0,105);
	GM.PlaySfx(TEXT("S_Rifle2_0"), Origin, 1.f, .02f);
	GM.AddTracer(Origin, Pointer.Pos, FLinearColor(1,.77f,.25f));
	Flags.Add(Pointer.ShotFlag);
	Pointer = FPointer();
	return true;
}

void FTWStoryDirector::ThrowStone(ATWGameMode& GM, ATWUnit* From, ATWUnit* To)
{
	if (!From || !To || !From->IsActive())
	{
		return;
	}
	From->CommandStop();
	From->FaceTowards(To->GetActorLocation());
	From->PlayScriptAnim(TEXT("Throw"), false);
	FStone S;
	S.From = From->GetActorLocation() + FVector(0.f, 0.f, 150.f * From->GetActorScale3D().Z);
	S.To = To->GetActorLocation() + FVector(0.f, 0.f, 120.f);
	S.Dur = FMath::Clamp(FVector::Dist2D(S.From, S.To) / 900.f, 0.35f, 0.9f);
	S.Delay = 0.38f;   // камень уходит из руки на середине замаха
	S.Target = To;
	// за прилавком/ящиком — камень стукнет в него (Cover — множитель попадания за реквизитом)
	if (ATWDigGrid* G = GM.EnsureGrid())
	{
		S.bBlocked = To->IsInCover() || To->IsOnCoverPost() || G->GetCoverAt(To->GetActorLocation(), From->GetActorLocation()) < 0.75f;
	}
	Stones.Add(S);
}

void FTWStoryDirector::TickStones(ATWGameMode& GM, float DeltaSeconds)
{
	for (FThrower& T : Throwers)
	{
		ATWUnit* U = T.Who.Get();
		if (!U || !U->IsActive())
		{
			continue;
		}
		T.Timer -= DeltaSeconds;
		if (T.Timer > 0.f)
		{
			continue;
		}
		T.Timer = FMath::FRandRange(2.2f, 3.4f);
		FJsonObject Sel;
		Sel.SetStringField(TEXT("tag"), T.At);
		const TArray<ATWUnit*> Targets = Select(GM, Sel);
		if (Targets.Num())
		{
			ThrowStone(GM, U, Targets[0]);
		}
	}
	for (int32 i = Stones.Num() - 1; i >= 0; --i)
	{
		FStone& S = Stones[i];
		if (S.Delay > 0.f)
		{
			S.Delay -= DeltaSeconds;
			continue;
		}
		S.T += DeltaSeconds / S.Dur;
		if (S.T < 1.f)
		{
			continue;
		}
		ATWUnit* To = S.Target.Get();
		if (To && !S.bBlocked)
		{
			GM.PlaySfx(TEXT("S_Punch0"), S.To, 0.35f, 0.15f);
			To->PlayScriptAnim(TEXT("HitFace"), false);
			for (const FTagged& T : Tags)
			{
				if (T.Unit.Get() == To)
				{
					Events.AddUnique(TEXT("hit:") + T.Tag);
				}
			}
		}
		else
		{
			GM.PlaySfx(TEXT("S_Blunt0"), FMath::Lerp(S.From, S.To, 0.85f), 0.5f, 0.12f);   // стук о прилавок
		}
		Stones.RemoveAt(i);
	}
}

FVector FTWStoryDirector::PlaceWorld(ATWGameMode& GM, const FString& Place, bool& bOk) const
{
	FIntPoint C;
	bOk = !Place.IsEmpty() && Resolve(GM, Place, C);
	return bOk ? GM.EnsureGrid()->CellToWorld(C) : FVector::ZeroVector;
}

void FTWStoryDirector::TickWanderers(ATWGameMode& GM, float DeltaSeconds)
{
	ATWDigGrid* G = GM.EnsureGrid();
	for (FWanderer& W : Wanderers)
	{
		ATWUnit* U = W.Unit.Get();
		if (!U || !U->IsActive() || !G)
		{
			continue;
		}
		W.Timer -= DeltaSeconds;
		if (W.Timer > 0.f || U->IsMovingNow() || !U->GetScriptAnim().IsEmpty())
		{
			continue;
		}
		W.Timer = FMath::FRandRange(3.f, 9.f);
		for (int32 Try = 0; Try < 8; ++Try)
		{
			const FIntPoint C = W.Home + FIntPoint(FMath::RandRange(-W.Radius, W.Radius), FMath::RandRange(-W.Radius, W.Radius));
			if (G->IsOpen(C) && !G->IsStoryInterior(C))
			{
				U->CommandMoveTo(C, true);
				break;
			}
		}
	}
}

TArray<FTWJournalEntry> FTWStoryDirector::LoadJournal()
{
	TArray<FTWJournalEntry> Out;
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *JournalPath()))
	{
		return Out;
	}
	TArray<TSharedPtr<FJsonValue>> Arr;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	if (!FJsonSerializer::Deserialize(Reader, Arr))
	{
		return Out;
	}
	for (const TSharedPtr<FJsonValue>& V : Arr)
	{
		if (const TSharedPtr<FJsonObject> O = V->AsObject())
		{
			Out.Add({ Str(*O, TEXT("id")), Str(*O, TEXT("title")), Str(*O, TEXT("text")), Str(*O, TEXT("sketch")) });
		}
	}
	return Out;
}

void FTWStoryDirector::SaveJournalEntry(const FTWJournalEntry& Entry)
{
	if (Entry.Id.IsEmpty())
	{
		return;
	}
	TArray<FTWJournalEntry> Entries = LoadJournal();
	const auto SameId = [&Entry](const FTWJournalEntry& Page)
	{
		return Page.Id == Entry.Id;
	};
	if (FTWJournalEntry* Existing = Entries.FindByPredicate(SameId))
	{
		*Existing = Entry;   // переигрывание главы — та же запись, без дублей
	}
	else
	{
		Entries.Add(Entry);
	}
	TArray<TSharedPtr<FJsonValue>> Pages;
	Pages.Reserve(Entries.Num());
	for (const FTWJournalEntry& Page : Entries)
	{
		const TSharedPtr<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("id"), Page.Id);
		Object->SetStringField(TEXT("title"), Page.Title);
		Object->SetStringField(TEXT("text"), Page.Text);
		Object->SetStringField(TEXT("sketch"), Page.Sketch);
		Pages.Add(MakeShared<FJsonValueObject>(Object));
	}
	FString Out;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
	FJsonSerializer::Serialize(Pages, Writer);
	FFileHelper::SaveStringToFile(Out, *JournalPath(), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

bool FTWStoryDirector::Check(ATWGameMode& GM, const FJsonObject& W) const
{
	const FString Type = Str(W, TEXT("type"));
	if (Type == TEXT("start")) return Events.Contains(TEXT("start"));
	if (Type == TEXT("beam_landed")) return GM.EnsureGrid()->HasStoryBeamLanded();
	if (Type == TEXT("time")) return Clock >= Num(W, TEXT("t"), 0.0);
	if (Type == TEXT("killed")) return Events.Contains(TEXT("killed:") + Str(W, TEXT("tag")));
	if (Type == TEXT("captured"))
	{
		ETWFaction F = ETWFaction::KingsLeave;
		if (!FactionOf(GM, Str(W, TEXT("by"), TEXT("player")), F)) return false;
		return Events.Contains(FString::Printf(TEXT("captured:%s:%d"), *Str(W, TEXT("point")), FactionIndex(F)));
	}
	if (Type == TEXT("holds"))
	{
		// точка сейчас у стороны (состояние, а не событие)
		ETWFaction F = ETWFaction::KingsLeave;
		if (!FactionOf(GM, Str(W, TEXT("by"), TEXT("player")), F)) return false;
		const FString P = Str(W, TEXT("point"));
		for (const ATWCapturePoint* CP : GM.GetCapturePoints())
		{
			if (CP && P.Len() == 1 && CP->GetIndex() == P[0] - TEXT('A')) return CP->IsOwnedBy(F);
		}
		return false;
	}
	if (Type == TEXT("dead"))
	{
		const FString Tag = Str(W, TEXT("tag"));
		if (!Tag.IsEmpty() && !EverTagged.Contains(Tag)) return false;
		return Select(GM, W).Num() == 0;
	}
	if (Type == TEXT("no_active"))
	{
		const FString Tag = Str(W, TEXT("tag"));
		if (!EverTagged.Contains(Tag)) return false;
		return !Select(GM, W).ContainsByPredicate([](const ATWUnit* Unit) { return Unit->IsActive(); });
	}
	if (Type == TEXT("fewer"))
	{
		return Select(GM, W).Num() < static_cast<int32>(Num(W, TEXT("n"), 1));
	}
	if (Type == TEXT("area"))
	{
		FIntPoint C;
		if (!Resolve(GM, Str(W, TEXT("place")), C)) return false;
		FVector P = GM.EnsureGrid()->CellToWorld(C);
		P.Y += GM.EnsureGrid()->CellSize * Num(W, TEXT("dy"), 0.0);
		const float R = static_cast<float>(Num(W, TEXT("radius"), 500.0));
		const int32 Need = static_cast<int32>(Num(W, TEXT("count"), 1));
		int32 N = 0;
		for (const ATWUnit* U : Select(GM, W))
		{
			if (FVector::Dist2D(U->GetActorLocation(), P) <= R) ++N;
		}
		return N >= Need;
	}
	if (Type == TEXT("needs_engineering_stock"))
	{
		for (const ATWUnit* U : Select(GM, W))
		{
			if (U->IsActive() && (U->GetDevices(4) == 0 || GM.GetSupplies(U->GetFaction()) < 80.f)) { return true; }
		}
		return false;
	}
	if (Type == TEXT("braced"))
	{
		for (const ATWUnit* Unit : Select(GM, W)) { if (Unit->IsBraced()) return true; }
		return false;
	}
	if (Type == TEXT("built_bags") || Type == TEXT("built_mg"))
	{
		FIntPoint Cell;
		if (!Resolve(GM, Str(W, TEXT("place")), Cell, false)) { return false; }
		const ATWDigGrid* Grid = GM.EnsureGrid();
		const FVector Center = Grid->CellToWorld(Cell);
		const float RadiusSquared = FMath::Square(Grid->CellSize * 1.5f);
		if (Type == TEXT("built_bags"))
		{
			for (const ATWDigGrid::FTWProp& Prop : Grid->GetProps())
			{
				if (Prop.bBuilt && Prop.Type == ATWDigGrid::PropSandbags &&
					FVector::DistSquared2D(Grid->GetActorLocation() + Prop.Pos, Center) <= RadiusSquared) { return true; }
			}
		}
		else
		{
			for (TActorIterator<ATWMachineGun> It(GM.GetWorld()); It; ++It)
			{
				if (It->GetFaction() == GM.GetPlayerFaction() && FVector::DistSquared2D(It->GetActorLocation(), Center) <= RadiusSquared) { return true; }
			}
		}
		return false;
	}
	if (Type == TEXT("excavated") || Type == TEXT("flare_lit"))
	{
		FIntPoint Cell;
		if (!Resolve(GM, Str(W, TEXT("place")), Cell, false)) return false;
		ATWDigGrid* Grid = GM.EnsureGrid();
		return Type == TEXT("excavated") ? Grid->IsExcavatedPlanCell(Cell) : GM.IsLitByFlare(Grid->CellToWorld(Cell));
	}
	if (Type == TEXT("visible"))
	{
		int32 Seen = 0;
		for (const ATWUnit* Unit : Select(GM, W))
		{
			if (GM.IsUnitVisibleToPlayer(Unit)) { ++Seen; }
		}
		return Seen >= Num(W, TEXT("count"), 1);
	}
	if (Type == TEXT("timer"))
	{
		const FString ObjId = Str(W, TEXT("objective"));
		const FTWStoryObjective* O = Objectives.FindByPredicate([&](const FTWStoryObjective& X) { return X.Id == ObjId; });
		return O && O->State == 0 && O->bTimerFired;
	}
	if (Type == TEXT("flag")) return Flags.Contains(Str(W, TEXT("flag")));
	if (Type == TEXT("noflag")) return !Flags.Contains(Str(W, TEXT("flag")));
	if (Type == TEXT("lines_done")) return Lines.Num() == 0;
	// обучение и сцены
	if (Type == TEXT("selected")) { for (const ATWUnit* U : Select(GM, W)) if (U->IsSelected()) return true; return false; }
	if (Type == TEXT("running")) { for (const ATWUnit* U : Select(GM, W)) if (U->IsRunning() && U->IsMovingNow()) return true; return false; }
	if (Type == TEXT("moving")) { for (const ATWUnit* U : Select(GM, W)) if (U->IsMovingNow()) return true; return false; }
	if (Type == TEXT("receiving_aid"))
	{
		const TArray<ATWUnit*> Units = Select(GM, W);
		return Units.ContainsByPredicate([](const ATWUnit* U) { return U->GetTreat01() > 0.f; });
	}
	if (Type == TEXT("standing"))
	{
		return Select(GM, W).ContainsByPredicate([](const ATWUnit* U) { return U->HasRegainedFooting(); });
	}
	if (Type == TEXT("active"))
	{
		const TArray<ATWUnit*> Units = Select(GM, W);
		return Units.ContainsByPredicate([](const ATWUnit* U) { return U->IsActive(); });
	}
	if (Type == TEXT("no_grenades") || Type == TEXT("no_flares"))
	{
		const TArray<ATWUnit*> Units = Select(GM, W);
		return Units.ContainsByPredicate([&Type](const ATWUnit* U) { return U->IsActive() && (Type == TEXT("no_flares") ? U->GetFlares() : U->GetGrenades()) <= 0; });
	}
	if (Type == TEXT("cover"))
	{
		const TArray<ATWUnit*> Units = Select(GM, W);
		if (W.HasField(TEXT("from")))
		{
			FJsonObject Other;
			Other.SetStringField(TEXT("tag"), Str(W, TEXT("from")));
			const TArray<ATWUnit*> Threats = Select(GM, Other);
			return !Threats.IsEmpty() && Units.ContainsByPredicate([&](const ATWUnit* Unit)
			{
				return GM.EnsureGrid()->GetCoverAt(Unit->GetActorLocation(), Threats[0]->GetActorLocation()) < 0.75f;
			});
		}
		return Units.ContainsByPredicate([](const ATWUnit* Unit) { return Unit->IsInCover() || Unit->IsOnCoverPost(); });
	}
	if (Type == TEXT("near"))
	{
		FJsonObject Other;
		Other.SetStringField(TEXT("tag"), Str(W, TEXT("to")));
		const float D = static_cast<float>(Num(W, TEXT("dist"), 250.0));
		for (const ATWUnit* U : Select(GM, W)) for (const ATWUnit* O : Select(GM, Other)) if (U != O && FVector::Dist2D(U->GetActorLocation(), O->GetActorLocation()) <= D) return true;
		return false;
	}
	if (Type == TEXT("journal_closed")) return Events.Contains(TEXT("journal_closed"));
	if (Type == TEXT("hit")) return Events.Contains(TEXT("hit:") + Str(W, TEXT("tag")));
	if (Type == TEXT("all") || Type == TEXT("any"))
	{
		const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
		if (!W.TryGetArrayField(TEXT("of"), Arr) || !Arr) return false;
		const bool bAll = Type == TEXT("all");
		for (const TSharedPtr<FJsonValue>& V : *Arr)
		{
			const TSharedPtr<FJsonObject> O = V->AsObject();
			const bool b = O.IsValid() && Check(GM, *O);
			if (bAll && !b) return false;
			if (!bAll && b) return true;
		}
		return bAll;
	}
	return false;
}

void FTWStoryDirector::Tick(ATWGameMode& GM, float DeltaSeconds)
{
	if (!bLoaded || !bBegun || bBriefing)
	{
		return;
	}
	if (bBriefingPending)
	{
		BriefingWait += DeltaSeconds;
		if (GM.IsLoadingDone() && BriefingWait > 2.2f)
		{
			bBriefingPending = false;
			bBriefing = true;
			if (APlayerController* PC = GM.GetWorld()->GetFirstPlayerController())
			{
				PC->SetPause(true);
			}
		}
		return;
	}
	if (bHoldLoading)
	{
		return;   // на экране загрузки ещё пишется страница блокнота
	}
	bOpeningView = false;
	if (FadeAlpha != FadeTarget)
	{
		FadeAlpha = FMath::FInterpConstantTo(FadeAlpha, FadeTarget, DeltaSeconds, FadeSpeed);
	}
	if (bJournalClosedEvent)
	{
		bJournalClosedEvent = false;
		Events.Add(TEXT("journal_closed"));
	}
	TickWanderers(GM, DeltaSeconds);
	TickStones(GM, DeltaSeconds);
	TickPeace(GM, DeltaSeconds);
	Clock += DeltaSeconds;
	if (HintTime > 0.f)
	{
		HintTime -= DeltaSeconds;
	}
	// реплики по очереди
	if (Lines.Num())
	{
		FTWStoryLine& L = Lines[0];
		if (!L.bStarted)
		{
			StartLine(GM, L);
		}
		L.TimeLeft -= DeltaSeconds;
		if (L.TimeLeft <= 0.f)
		{
			if (LineAudio.IsValid()) { LineAudio->Stop(); }
			LineAudio.Reset();
			Lines.RemoveAt(0);
		}
	}
	// задачи появляются «от руки», выполненные зачёркиваются и через пару секунд уходят
	for (int32 i = Objectives.Num() - 1; i >= 0; --i)
	{
		FTWStoryObjective& O = Objectives[i];
		O.Age += DeltaSeconds;
		if (O.DoneAge >= 0.f)
		{
			O.DoneAge += DeltaSeconds;
			if (O.DoneAge > 3.2f)
			{
				Objectives.RemoveAt(i);
			}
		}
	}
	if (Pointer.bOn)
	{
		Pointer.Age += DeltaSeconds;
		if (Pointer.Unit.IsStale() || (Pointer.Unit.IsValid() && !Pointer.Unit->IsAlive()))
		{
			Pointer.bOn = false;
		}
	}
	// таймеры задач
	for (FTWStoryObjective& O : Objectives)
	{
		if (O.State == 0 && O.TimeLeft > 0.f)
		{
			O.TimeLeft = FMath::Max(0.f, O.TimeLeft - DeltaSeconds);
			if (O.TimeLeft <= 0.f)
			{
				O.bTimerFired = true;
			}
		}
	}
	if (!bEnded)
	{
		for (FTrigger& T : Triggers)
		{
			if ((T.bOnce && T.bFired) || !Check(GM, *T.When))
			{
				continue;
			}
			T.bFired = true;
			Runners.Add({ T.Actions });
			UE_LOG(LogTemp, Log, TEXT("TWStory: сработал «%s» на %.1f с"), *T.Name, Clock);
		}
	}
	Events.Reset();
	// исполнители действий: идут по списку, «wait» и «wait_lines» ставят паузу
	for (int32 i = 0; i < Runners.Num(); ++i)
	{
		FRunner& R = Runners[i];
		if (R.Wait > 0.f)
		{
			R.Wait -= DeltaSeconds;
			if (R.Wait > 0.f) continue;
		}
		if (R.bWaitLines)
		{
			if (Lines.Num()) continue;
			R.bWaitLines = false;
		}
		if (R.bWaitJournal)
		{
			if (!JournalWriteId.IsEmpty()) continue;
			R.bWaitJournal = false;
		}
		if (R.WaitingForTrain.IsSet())
		{
			const ATWDigGrid* Grid = GM.EnsureGrid();
			const FIntPoint Berth = R.WaitingForTrain.GetValue();
			if (R.ApproachCameraLimit.IsSet() && Grid)
			{
				FVector Door;
				if (Grid->GetStoryTrainDoor(Berth, Door))
				{
					if (APlayerController* PC = GM.GetWorld()->GetFirstPlayerController())
					{
						if (ATWCameraPawn* Camera = Cast<ATWCameraPawn>(PC->GetPawn()))
						{
							const double Lead = R.bAwaitDeparture ? 590. : 255.;
							const double FocusX = Door.X + Lead;
							// The impact shot takes over once the departing train reaches the end of the tracking shot.
							if (!R.bAwaitDeparture || FocusX < R.ApproachCameraLimit->X)
							{
								Door.X = FMath::Min(FocusX, R.ApproachCameraLimit->X);
								Camera->FocusOn(Door);
							}
							else
							{
								R.ApproachCameraLimit.Reset();
							}
						}
					}
				}
			}
			if (!Grid || !(R.bAwaitDeparture ? Grid->HasStoryTrainDeparted(Berth) : Grid->IsStoryTrainStopped(Berth))) { continue; }
			R.WaitingForTrain.Reset();
			R.ApproachCameraLimit.Reset();
		}
		R.WaitingForActors.RemoveAll([](const TWeakObjectPtr<ATWUnit>& Unit)
		{
			return !Unit.IsValid() || (!Unit->IsStoryTraversing() && !Unit->IsDropping() && !Unit->IsStoryShieldRescuing() && !Unit->IsAwaitingStoryGrenadeRelease() && !Unit->IsShakingHands() && !Unit->IsStoryPullActive());
		});
		while (R.Next < R.Actions.Num() && R.Wait <= 0.f && !R.bWaitLines && !R.bWaitJournal && !R.WaitingForTrain.IsSet() && R.WaitingForActors.IsEmpty() && !bEnded)
		{
			const TSharedPtr<FJsonObject> A = R.Actions[R.Next++]->AsObject();
			if (A.IsValid())
			{
				RunAction(GM, *A, Runners[i]);
			}
		}
	}
	Runners.RemoveAll([](const FRunner& R) { return R.Next >= R.Actions.Num() && R.Wait <= 0.f && !R.bWaitLines && !R.bWaitJournal && !R.WaitingForTrain.IsSet() && R.WaitingForActors.IsEmpty(); });
}

void FTWStoryDirector::OnUnitKilled(ATWGameMode& GM, ATWUnit* Victim)
{
	for (const FTagged& T : Tags)
	{
		if (T.Unit.Get() == Victim)
		{
			Events.AddUnique(TEXT("killed:") + T.Tag);
		}
	}
}

void FTWStoryDirector::OnPointChanged(ATWGameMode& GM, ATWCapturePoint* Point)
{
	if (Point)
	{
		const TCHAR L = static_cast<TCHAR>(TEXT('A') + Point->GetIndex());
		Events.Add(FString::Printf(TEXT("captured:%c:%d"), L, FactionIndex(Point->GetOwnerFaction())));
	}
}

FString FTWStoryDirector::DebugState() const
{
	FString S = FString::Printf(TEXT("TWStory %s t=%.1f lines=%d runners=%d ended=%d\n"), *Id, Clock, Lines.Num(), Runners.Num(), bEnded ? 1 : 0);
	S += TEXT("flags:");
	for (const FString& F : Flags) S += TEXT(" ") + F;
	S += TEXT("\nobjectives:");
	for (const FTWStoryObjective& O : Objectives) S += FString::Printf(TEXT(" [%s %d %.0f]"), *O.Id, O.State, O.TimeLeft);
	S += TEXT("\nfired:");
	for (const FTrigger& T : Triggers) if (T.bFired) S += TEXT(" ") + T.Name;
	return S;
}

TArray<FTWStoryDirector::FEntry> FTWStoryDirector::ListCampaign()
{
	TArray<FEntry> Out;
	TArray<FString> Standalone;
	if (GConfig) GConfig->GetArray(TEXT("TunnelWar.Campaign"), TEXT("StandaloneChapters"), Standalone, GGameIni);
	FString Err;
	const TSharedPtr<FJsonObject> C = ReadJson(StoryDir() / TEXT("campaign.json"), Err);
	const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
	if (!C.IsValid() || !C->TryGetArrayField(TEXT("missions"), Arr) || !Arr)
	{
		return Out;
	}
	for (const TSharedPtr<FJsonValue>& V : *Arr)
	{
		if (const TSharedPtr<FJsonObject> O = V->AsObject())
		{
			FEntry E;
			E.Id = Str(*O, TEXT("id"));
			E.Title = Str(*O, TEXT("title"), E.Id);
			E.bStandalone = Standalone.Contains(E.Id);
			if (GConfig)
			{
				GConfig->GetBool(GStoryIni, *E.Id, E.bDone, GGameUserSettingsIni);
			}
			Out.Add(E);
		}
	}
	return Out;
}


// мирная жизнь — горожане переговариваются о быте (голоса V_civ_*)


namespace
{
	struct FTWCivLine { const TCHAR* Voice; const TCHAR* Text; };
	const FTWCivLine GTWCivMen[] = {
		{ TEXT("V_civ_m_01"), TEXT("Опять грибы подорожали. Скоро за корзину сапоги отдавать будем.") },
		{ TEXT("V_civ_m_02"), TEXT("Слыхал? На нижнем ярусе новую жилу нашли.") },
		{ TEXT("V_civ_m_03"), TEXT("Крышу бы подлатать, с потолка опять капает.") },
		{ TEXT("V_civ_m_04"), TEXT("Сосед обещал пилу вернуть ещё на прошлой неделе.") },
		{ TEXT("V_civ_m_05"), TEXT("Поезд с углём снова задерживают.") },
		{ TEXT("V_civ_m_06"), TEXT("Хлеб сегодня свежий, бери, пока горячий.") },
		{ TEXT("V_civ_m_07"), TEXT("Сапоги совсем прохудились, надо к сапожнику.") },
		{ TEXT("V_civ_m_08"), TEXT("Смена в шахте до полуночи, потом хоть высплюсь.") },
		{ TEXT("V_civ_m_09"), TEXT("Фонарь на углу опять погас. Кто масло менять будет?") },
		{ TEXT("V_civ_m_10"), TEXT("Говорят, в казармах снова набирают новеньких.") },
	};
	const FTWCivLine GTWCivWomen[] = {
		{ TEXT("V_civ_f_01"), TEXT("Опять бельё не сохнет, сырость кругом.") },
		{ TEXT("V_civ_f_02"), TEXT("Дети, не бегайте у колодца!") },
		{ TEXT("V_civ_f_03"), TEXT("Мука кончается, завтра пойду на рынок.") },
		{ TEXT("V_civ_f_04"), TEXT("Соседка обещала рецепт грибной похлёбки.") },
		{ TEXT("V_civ_f_05"), TEXT("Свечей бы купить, а то ночи всё длиннее.") },
		{ TEXT("V_civ_f_06"), TEXT("Вода в колодце сегодня мутная.") },
		{ TEXT("V_civ_f_07"), TEXT("Мой опять до ночи в мастерской.") },
		{ TEXT("V_civ_f_08"), TEXT("Платок совсем выцвел, надо новый сшить.") },
		{ TEXT("V_civ_f_09"), TEXT("Тише, малыш только уснул.") },
		{ TEXT("V_civ_f_10"), TEXT("Пирог в печи, не забыть бы вынуть.") },
	};
	const FTWCivLine GTWCivKids[] = {
		{ TEXT("V_civ_k_01"), TEXT("Догони! Не догонишь!") },
		{ TEXT("V_civ_k_02"), TEXT("А мне папа деревянный меч вырезал!") },
		{ TEXT("V_civ_k_03"), TEXT("Мам, можно ещё погулять?") },
		{ TEXT("V_civ_k_04"), TEXT("Спорим, я до колодца первым добегу?") },
		{ TEXT("V_civ_k_05"), TEXT("Смотри, светлячок в грибах!") },
		{ TEXT("V_civ_k_06"), TEXT("Чур, я командир!") },
	};
	// пары «вопрос — ответ»: кто спрашивает (0 мужчина, 1 женщина, 2 ребёнок), кто отвечает
	struct FTWCivPair { int32 KA; const TCHAR* VA; const TCHAR* TA; int32 KB; const TCHAR* VB; const TCHAR* TB; };
	const FTWCivPair GTWCivPairs[] = {
		{ 0, TEXT("V_civ_d01a"), TEXT("Как шахта сегодня?"), 0, TEXT("V_civ_d01b"), TEXT("Жила пошла, да крепь трещит. Опять подпирать.") },
		{ 1, TEXT("V_civ_d02a"), TEXT("Почём у тебя сегодня мука?"), 1, TEXT("V_civ_d02b"), TEXT("Как вчера. Только меньше её стало.") },
		{ 0, TEXT("V_civ_d03a"), TEXT("Ужин скоро?"), 1, TEXT("V_civ_d03b"), TEXT("Скоро. Руки сперва вымой, шахтёр.") },
		{ 1, TEXT("V_civ_d04a"), TEXT("Ты дров принёс?"), 0, TEXT("V_civ_d04b"), TEXT("Принёс, принёс. Вон, у стены сложил.") },
		{ 2, TEXT("V_civ_d05a"), TEXT("Пошли к колодцу, там светлячки!"), 2, TEXT("V_civ_d05b"), TEXT("Мама не пускает. Ладно, только быстро!") },
		{ 1, TEXT("V_civ_d06a"), TEXT("Ты где так извозился?"), 2, TEXT("V_civ_d06b"), TEXT("Мы в солдат играли, мам!") },
		{ 0, TEXT("V_civ_d07a"), TEXT("Слыхал, сменам опять часы прибавили?"), 0, TEXT("V_civ_d07b"), TEXT("Слыхал. Король велел — куда денешься.") },
		{ 0, TEXT("V_civ_d08a"), TEXT("Эй, малец, не путайся под ногами!"), 2, TEXT("V_civ_d08b"), TEXT("Простите, дядь!") },
		{ 1, TEXT("V_civ_d09a"), TEXT("Твой-то с фронта пишет?"), 1, TEXT("V_civ_d09b"), TEXT("Пишет. Редко только. Говорит, кормят хорошо — врёт, наверно.") },
		{ 0, TEXT("V_civ_d10a"), TEXT("Сапоги починил, забирай."), 1, TEXT("V_civ_d10b"), TEXT("Спасибо! А то совсем развалились.") },
	};

	int32 TWCivKind(const FString& Look)
	{
		// 0 — мужчина, 1 — женщина, 2 — ребёнок
		static const TCHAR* Kids[] = { TEXT("ivan"), TEXT("roma"), TEXT("kid_c"), TEXT("girl") };
		static const TCHAR* Women[] = { TEXT("mom"), TEXT("rmom"), TEXT("woman_c"), TEXT("woman_d") };
		for (const TCHAR* K : Kids) if (Look.EndsWith(FString(TEXT("_")) + K)) return 2;
		for (const TCHAR* K : Women) if (Look.EndsWith(FString(TEXT("_")) + K)) return 1;
		return 0;
	}

	void CollectCivilianVoices(TSet<FString>& Direct, const int32 (&Counts)[3])
	{
		if (Counts[0]) for (const auto& Line : GTWCivMen) Direct.Add(Line.Voice);
		if (Counts[1]) for (const auto& Line : GTWCivWomen) Direct.Add(Line.Voice);
		if (Counts[2]) for (const auto& Line : GTWCivKids) Direct.Add(Line.Voice);
		for (const auto& Pair : GTWCivPairs)
		{
			if (Counts[Pair.KA] && Counts[Pair.KB] > (Pair.KA == Pair.KB ? 1 : 0))
			{
				Direct.Add(Pair.VA);
				Direct.Add(Pair.VB);
			}
		}
	}
}

void FTWStoryDirector::DebugAction(ATWGameMode& GM, const FString& Json)
{
	TSharedPtr<FJsonObject> O;
	const TSharedRef<TJsonReader<>> Rd = TJsonReaderFactory<>::Create(Json);
	if (FJsonSerializer::Deserialize(Rd, O) && O.IsValid())
	{
		FRunner R;
		RunAction(GM, *O, R);
	}
}

void FTWStoryDirector::TickPeace(ATWGameMode& GM, float DeltaSeconds)
{
	if (Reply.Unit.IsValid())
	{
		Reply.Delay -= DeltaSeconds;
		if (Reply.Delay <= 0.f)
		{
			ATWUnit* B = Reply.Unit.Get();
			if (!B->IsStorySeated() && B->GetScriptAnim().IsEmpty()) B->PlayScriptAnim(TEXT("Civ_Talk"), false);
			GM.GetBarks().SayCivil(GM, B, Reply.Voice, Reply.Text);
			Reply = FReply();
		}
	}
	if (!bPeace || Lines.Num() > 0 || GetFade() > 0.3f)
	{
		return;
	}
	PeaceNext -= DeltaSeconds;
	if (PeaceNext > 0.f)
	{
		return;
	}
	PeaceNext = FMath::FRandRange(6.f, 12.f);
	if (GM.GetBarks().IsSpeaking())
	{
		return;
	}
	// слушатель — середина экрана (камера)
	FVector Focus = FVector::ZeroVector;
	if (APlayerController* PC = GM.GetWorld()->GetFirstPlayerController())
	{
		if (APawn* P = PC->GetPawn())
		{
			Focus = P->GetActorLocation();
		}
	}
	TArray<ATWUnit*> Cand;
	for (ATWUnit* U : GM.GetUnits())
	{
		if (U && U->IsAlive() && U->IsCivilian() && U->HasStoryLook() && !U->IsPlayerSelectable() && U->GetStoryName().IsEmpty()   // герои сюжета в болтовне не участвуют
			&& !U->IsStorySeated()
			&& FVector::DistSquared2D(U->GetActorLocation(), Focus) < 1700.f * 1700.f)
		{
			Cand.Add(U);
		}
	}
	if (Cand.Num() == 0)
	{
		return;
	}
	// чаще — разговор двоих: один спрашивает, другой (рядом) отвечает
	if (FMath::FRand() < 0.65f)
	{
		const int32 NP = static_cast<int32>(UE_ARRAY_COUNT(GTWCivPairs));
		const int32 Start = FMath::RandRange(0, NP - 1);
		for (int32 j = 0; j < NP; ++j)
		{
			const int32 Pi = (Start + j) % NP;
			if (Pi == PeaceLast[0] - 1000 || Pi == PeaceLast[1] - 1000)
			{
				continue;
			}
			const FTWCivPair& Pr = GTWCivPairs[Pi];
			for (ATWUnit* Ua : Cand)
			{
				if (TWCivKind(Ua->GetStoryLook()) != Pr.KA || Ua->IsMovingNow())
				{
					continue;
				}
				ATWUnit* Ub = nullptr;
				float BestD = 650.f * 650.f;
				for (ATWUnit* Uc : Cand)
				{
					const float D = FVector::DistSquared2D(Uc->GetActorLocation(), Ua->GetActorLocation());
					if (Uc != Ua && TWCivKind(Uc->GetStoryLook()) == Pr.KB && D < BestD)
					{
						BestD = D;
						Ub = Uc;
					}
				}
				if (!Ub)
				{
					continue;
				}
				Ua->CommandStop();
				Ub->CommandStop();
				Ua->FaceTowards(Ub->GetActorLocation());
				Ub->FaceTowards(Ua->GetActorLocation());
				if (!Ua->IsStorySeated()) Ua->PlayScriptAnim(TEXT("Civ_Talk"), false);
				GM.GetBarks().SayCivil(GM, Ua, Pr.VA, Pr.TA);
				float Dur = 2.2f;
				if (USoundBase* S = GM.GetSound(Pr.VA))
				{
					Dur = S->GetDuration();
				}
				Reply = FReply();
				Reply.Unit = Ub;
				Reply.Voice = Pr.VB;
				Reply.Text = Pr.TB;
				Reply.Delay = Dur + 0.5f;
				PeaceLast[1] = PeaceLast[0];
				PeaceLast[0] = 1000 + Pi;
				PeaceNext += Dur + 3.f;
				return;
			}
		}
	}
	ATWUnit* Who = Cand[FMath::RandRange(0, Cand.Num() - 1)];
	const int32 Kind = TWCivKind(Who->GetStoryLook());
	const FTWCivLine* Set = Kind == 0 ? GTWCivMen : (Kind == 1 ? GTWCivWomen : GTWCivKids);
	const int32 N = static_cast<int32>(Kind == 0 ? UE_ARRAY_COUNT(GTWCivMen) : (Kind == 1 ? UE_ARRAY_COUNT(GTWCivWomen) : UE_ARRAY_COUNT(GTWCivKids)));
	int32 Pick = FMath::RandRange(0, N - 1);
	for (int32 Try = 0; Try < 6 && (Pick + Kind * 100 == PeaceLast[0] || Pick + Kind * 100 == PeaceLast[1] || Pick + Kind * 100 == PeaceLast[2]); ++Try)
	{
		Pick = FMath::RandRange(0, N - 1);
	}
	PeaceLast[2] = PeaceLast[1];
	PeaceLast[1] = PeaceLast[0];
	PeaceLast[0] = Pick + Kind * 100;
	GM.GetBarks().SayCivil(GM, Who, Set[Pick].Voice, Set[Pick].Text);
}
