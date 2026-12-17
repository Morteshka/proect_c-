#include "TWBarks.h"
#include "TWPerf.h"
#include "TWSettings.h"
#include "TWGameMode.h"
#include "TWUnit.h"
#include "Components/AudioComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundAttenuation.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"

namespace
{
	bool IsAck(ETWBark S) { return S == ETWBark::Select || S == ETWBark::Move || S == ETWBark::Attack; }

	/** Пауза между репликами одной ситуации (для всей армии), с. */
	float SituationGap(ETWBark S)
	{
		switch (S)
		{
		case ETWBark::Spotted:    return 8.f;
		case ETWBark::Ghouls:     return 10.f;
		case ETWBark::Suppressed: return 7.f;
		case ETWBark::Comrade:    return 5.f;
		case ETWBark::Turning:    return 4.f;
		case ETWBark::Heal:       return 9.f;
		case ETWBark::Wounded:    return 3.f;
		case ETWBark::MedicGo:    return 6.f;
		case ETWBark::Finish:     return 6.f;
		case ETWBark::Eaten:      return 8.f;
		case ETWBark::Thanks:     return 4.f;
		case ETWBark::Gas:        return 5.f;
		case ETWBark::GasChoke:   return 6.f;
		case ETWBark::GrenadeOut: return 4.f;
		case ETWBark::GrenadeWarn: return 2.5f;
		case ETWBark::Build:      return 7.f;
		case ETWBark::Loot:       return 10.f;
		case ETWBark::Trap:       return 8.f;
		case ETWBark::MGReady:    return 10.f;
		case ETWBark::Spot:       return 6.f;
		case ETWBark::Reload:     return 5.f;
		case ETWBark::Insult:     return 9.f;
		case ETWBark::OfficerDown: return 6.f;
		case ETWBark::OfficerEaten: return 6.f;
		case ETWBark::Move:
		case ETWBark::Attack:     return 1.2f;   // частые приказы — без «болтовни» на каждый клик
		default:                  return 0.5f;
		}
	}

	const FTWBarkLine* FindLine(const TCHAR* Key)
	{
		for (const FTWBarkLine& L : GTWBarkLines)
		{
			if (FCString::Strcmp(L.Key, Key) == 0)
			{
				return &L;
			}
		}
		return nullptr;
	}

	bool FactionFits(const FTWBarkLine& L, ETWFaction F)
	{
		return L.Faction == 0 || L.Faction == static_cast<int32>(F) + 1;
	}

	/** У бойца один голос на всю жизнь: дмитрий или денис. */
	const TCHAR* const VoiceTags[] = { TEXT("d"), TEXT("n"), TEXT("r"), TEXT("e"), TEXT("m"), TEXT("s") };

	FString NamedVoiceKey(ETWFaction Side, TCHAR LineTag, int32 NameIndex, const TCHAR* Voice)
	{
		return FString::Printf(TEXT("V_nm%d%c%d_%s"), static_cast<int32>(Side) + 1, LineTag, NameIndex, Voice);
	}

	const TCHAR* VoiceOf(const ATWUnit* Unit)
	{
		// 6 голосов (Piper: dmitri / denis / ruslan и они же ниже-выше по тону) — голос закреплён за бойцом
		return VoiceTags[Unit->GetUniqueID() % UE_ARRAY_COUNT(VoiceTags)];
	}

	bool CanSpeak(const ATWUnit* Unit)
	{
		// горожане и дети боевых выкриков не кричат («мы вернёмся домой» — это бойцы)
		return Unit && Unit->IsAlive() && Unit->GetFaction() != ETWFaction::Infected && !Unit->IsTurning() && !Unit->IsCivilian();
	}
}

void FTWBarks::CollectNamedAudio(TSet<FString>& Out, ETWFaction Side)
{
	for (const FTWNamedLine& Line : GTWNamedLines)
		for (int32 NameIndex = 0; NameIndex < GTWNameCount; ++NameIndex)
			for (const TCHAR* Voice : VoiceTags)
				Out.Add(NamedVoiceKey(Side, Line.Tag, NameIndex, Voice));
}

void FTWBarks::CollectSituationalAudio(TSet<FString>& Out, ETWFaction Side, TConstArrayView<ETWBark> Situations)
{
	for (const FTWBarkLine& Line : GTWBarkLines)
	{
		if (!Situations.Contains(Line.Situation) || !FactionFits(Line, Side)) { continue; }
		for (const TCHAR* Voice : VoiceTags)
		{
			Out.Add(FString::Printf(TEXT("V_%s_%s"), Line.Key, Voice));
		}
	}
}

USoundAttenuation* FTWBarks::VoiceAtt(ATWGameMode& GM)
{
	if (!VoiceAttenuation.IsValid())
	{
		USoundAttenuation* A = NewObject<USoundAttenuation>(&GM);
		FSoundAttenuationSettings& S = A->Attenuation;
		S.bAttenuate = true;
		S.bSpatialize = true;
		S.AttenuationShape = EAttenuationShape::Sphere;
		// камера висит ~28 м над полем — зона полной громкости 36 м (раньше 26: бойцы на экране уже стихали);
		// голос почти без реверберации шахты (иначе слова тонут), глуше — только далеко за краем экрана
		S.AttenuationShapeExtents = FVector(3600.f, 0.f, 0.f);
		S.FalloffDistance = 5000.f;
		S.bAttenuateWithLPF = true;
		S.LPFRadiusMin = 4500.f;
		S.LPFRadiusMax = 8500.f;
		S.LPFFrequencyAtMin = 20000.f;
		S.LPFFrequencyAtMax = 2500.f;
		S.bEnableReverbSend = true;
		S.ReverbSendMethod = EReverbSendMethod::Linear;
		S.ReverbWetLevelMin = 0.04f;
		S.ReverbWetLevelMax = 0.22f;
		S.ReverbDistanceMin = 3000.f;
		S.ReverbDistanceMax = 8000.f;
		VoiceAttenuation = A;
		GM.KeepAlive(A);
	}
	return VoiceAttenuation.Get();
}

USoundAttenuation* FTWBarks::FarAtt(ATWGameMode& GM)
{
	if (!FarAttenuation.IsValid())
	{
		USoundAttenuation* A = NewObject<USoundAttenuation>(&GM);
		FSoundAttenuationSettings& S = A->Attenuation;
		S.bAttenuate = true;
		S.bSpatialize = true;
		S.AttenuationShape = EAttenuationShape::Sphere;
		S.AttenuationShapeExtents = FVector(1200.f, 0.f, 0.f);
		S.FalloffDistance = 6000.f;
		FarAttenuation = A;
		GM.KeepAlive(A);
	}
	return FarAttenuation.Get();
}

const FTWBarkLine* FTWBarks::PickLine(ETWBark Situation, ETWFaction Faction, bool bOfficer)
{
	TArray<int32, TInlineAllocator<8>> Options;
	for (int32 i = 0; i < static_cast<int32>(UE_ARRAY_COUNT(GTWBarkLines)); ++i)
	{
		const FTWBarkLine& L = GTWBarkLines[i];
		// офицер не спрашивает «Ты слышал?», не зовёт маму — у него командные реплики (Who: 1 — только офицер, 2 — не офицер)
		if (L.Situation == Situation && FactionFits(L, Faction) && (bOfficer ? L.Who != 2 : L.Who != 1))
		{
			Options.Add(i);
		}
	}
	if (Options.Num() == 0)
	{
		return nullptr;
	}
	int32& Last = LastLine[static_cast<int32>(Situation)];
	if (Options.Num() > 1)
	{
		Options.Remove(Last - 1);   // не повторять подряд (0 — «ещё не было»)
	}
	const int32 Pick = Options[FMath::RandRange(0, Options.Num() - 1)];
	Last = Pick + 1;
	return &GTWBarkLines[Pick];
}

bool FTWBarks::Say(ATWGameMode& GM, ATWUnit* Unit, ETWBark Situation)
{
	if (GM.IsMenuMode() || !CanSpeak(Unit))
	{
		return false;
	}
	if (Unit->IsDowned() != (Situation == ETWBark::Wounded))
	{
		return false;   // лежачий только стонет и зовёт на помощь, а стоящий не кричит «Санитар!»
	}
	UWorld* World = GM.GetWorld();
	const double Now = World->GetTimeSeconds();
	const bool bMine = Unit->GetFaction() == GM.GetPlayerFaction();
	const bool bAck = IsAck(Situation) && bMine;
	const int32 SitIdx = static_cast<int32>(Situation);

	if (!bMine && (IsAck(Situation) || !GM.IsUnitVisibleToPlayer(Unit)))
	{
		return false;   // врага слышно, только когда его видно, и он не отвечает на наши приказы
	}
	if (Now < SituationNext[SitIdx])
	{
		return false;
	}
	// «Граната!» — важнее всего: без пауз бойца и без ограничения числа криков
	// «Граната!», свисток офицера, рывок, фитиль — команды важнее всего
	const bool bCommand = Situation == ETWBark::WhistleHold || Situation == ETWBark::WhistleRun || Situation == ETWBark::WhistleAim
		|| Situation == ETWBark::Charge || Situation == ETWBark::Fuse || Situation == ETWBark::BannerUp || Situation == ETWBark::Rally;
	if (!bAck && Situation != ETWBark::GrenadeWarn && !bCommand)
	{
		if (const double* Next = UnitNext.Find(Unit->GetUniqueID()); Next && Now < *Next)
		{
			return false;
		}
		Combat.RemoveAll([](const TWeakObjectPtr<UAudioComponent>& C) { return !C.IsValid() || !C->IsPlaying(); });
		if (Combat.Num() >= 2)
		{
			return false;
		}
	}

	const FTWBarkLine* Line = PickLine(Situation, Unit->GetFaction(), Unit->GetUnitClass() == ETWUnitClass::Officer);
	if (!Line)
	{
		return false;
	}
	USoundBase* Sound = GM.GetSound(*FString::Printf(TEXT("V_%s_%s"), Line->Key, VoiceOf(Unit)));
	if (!Sound)
	{
		UE_LOG(LogTemp, Warning, TEXT("TWBarks: нет звука V_%s_%s"), Line->Key, VoiceOf(Unit));
		return false;
	}

	SituationNext[SitIdx] = Now + SituationGap(Situation);
	if (bAck)
	{
		// ответ на приказ слышен всегда, как в «В тылу врага»: новый ответ обрывает старый
		if (Ack.IsValid())
		{
			Ack->Stop();
		}
		Ack = UGameplayStatics::SpawnSound2D(&GM, Sound, 0.75f * TWSettings::VoiceGain(), FMath::FRandRange(0.98f, 1.02f));
	}
	else
	{
		UnitNext.Add(Unit->GetUniqueID(), Now + 5.0);
		UAudioComponent* C = UGameplayStatics::SpawnSoundAtLocation(&GM, Sound, Unit->GetActorLocation() + FVector(0, 0, 150),
			FRotator::ZeroRotator, (bMine ? 1.f : 0.8f) * TWSettings::VoiceGain(), FMath::FRandRange(0.97f, 1.03f), 0.f, VoiceAtt(GM));
		Combat.Add(C);
	}
	AddSubtitle(Unit, Line->Subtitle, Sound->GetDuration());
	return true;
}

void FTWBarks::FriendReacts(ATWGameMode& GM, const ATWUnit* Victim, ETWBark Situation, float Radius)
{
	if (!Victim || Victim->GetFaction() == ETWFaction::Infected)
	{
		return;
	}
	ATWUnit* Best = nullptr;
	float BestSq = Radius * Radius;
	for (ATWUnit* Other : GM.GetUnits())
	{
		if (Other != Victim && CanSpeak(Other) && Other->IsActive() && Other->GetFaction() == Victim->GetFaction())
		{
			const float D = FVector::DistSquared2D(Other->GetActorLocation(), Victim->GetActorLocation());
			if (D < BestSq)
			{
				BestSq = D;
				Best = Other;
			}
		}
	}
	if (Best)
	{
		Say(GM, Best, Situation);
	}
}

FString FTWBarks::SpeakerName(const ATWUnit* Unit)
{
	if (!Unit->GetStoryName().IsEmpty())
	{
		return Unit->GetStoryName();
	}
	if (Unit->HasStoryLook())
	{
		// горожане без имени: по модели
		const FString& L = Unit->GetStoryLook();
		if (L.EndsWith(TEXT("_ivan")) || L.EndsWith(TEXT("_roma")) || L.EndsWith(TEXT("_kid_c")))
		{
			return TEXT("Мальчишка");
		}
		if (L.EndsWith(TEXT("_girl")))
		{
			return TEXT("Девочка");
		}
		if (L.EndsWith(TEXT("_mom")) || L.EndsWith(TEXT("_rmom")) || L.EndsWith(TEXT("_woman_c")) || L.EndsWith(TEXT("_woman_d")))
		{
			return TEXT("Горожанка");
		}
		return TEXT("Горожанин");
	}
	FString N = TW::ClassName(Unit->GetUnitClass());
	const int32 Fi = static_cast<int32>(Unit->GetFaction());
	if (Unit->GetNameIdx() >= 0 && Unit->GetNameIdx() < GTWNameCount && Fi >= 0 && Fi < 2)
	{
		N += TEXT(" ");
		N += GTWNameNom[Fi][Unit->GetNameIdx()];
	}
	return N;
}

bool FTWBarks::FriendReactsNamed(ATWGameMode& GM, const ATWUnit* Victim, float Radius)
{
	const int32 Fi = Victim ? static_cast<int32>(Victim->GetFaction()) : -1;
	if (!Victim || Fi < 0 || Fi > 1 || Victim->GetNameIdx() < 0 || GM.IsMenuMode())
	{
		return false;
	}
	ATWUnit* Best = nullptr;
	float BestSq = Radius * Radius;
	for (ATWUnit* Other : GM.GetUnits())
	{
		if (Other != Victim && CanSpeak(Other) && Other->IsActive() && Other->GetFaction() == Victim->GetFaction())
		{
			const float D = FVector::DistSquared2D(Other->GetActorLocation(), Victim->GetActorLocation());
			if (D < BestSq)
			{
				BestSq = D;
				Best = Other;
			}
		}
	}
	if (!Best)
	{
		return false;
	}
	UWorld* World = GM.GetWorld();
	const double Now = World->GetTimeSeconds();
	const int32 SitIdx = static_cast<int32>(ETWBark::Comrade);
	const bool bMine = Best->GetFaction() == GM.GetPlayerFaction();
	if (Now < SituationNext[SitIdx] || (!bMine && !GM.IsUnitVisibleToPlayer(Best)))
	{
		return false;
	}
	if (const double* Next = UnitNext.Find(Best->GetUniqueID()); Next && Now < *Next)
	{
		return false;
	}
	Combat.RemoveAll([](const TWeakObjectPtr<UAudioComponent>& C) { return !C.IsValid() || !C->IsPlaying(); });
	if (Combat.Num() >= 2)
	{
		return false;
	}
	const FTWNamedLine& L = GTWNamedLines[FMath::RandRange(0, static_cast<int32>(UE_ARRAY_COUNT(GTWNamedLines)) - 1)];
	const FString Key = NamedVoiceKey(Victim->GetFaction(), L.Tag, Victim->GetNameIdx(), VoiceOf(Best));
	USoundBase* Sound = GM.GetSound(*Key);
	if (!Sound)
	{
		UE_LOG(LogTemp, Warning, TEXT("TWBarks: нет звука %s"), *Key);
		return false;
	}
	SituationNext[SitIdx] = Now + SituationGap(ETWBark::Comrade);
	UnitNext.Add(Best->GetUniqueID(), Now + 5.0);
	UAudioComponent* C = UGameplayStatics::SpawnSoundAtLocation(&GM, Sound, Best->GetActorLocation() + FVector(0, 0, 150),
		FRotator::ZeroRotator, (bMine ? 1.05f : 0.85f) * TWSettings::VoiceGain(), FMath::FRandRange(0.98f, 1.02f), 0.f, VoiceAtt(GM));
	Combat.Add(C);
	const FString Sub = FString(L.Format).Replace(TEXT("%s"), L.bAcc ? GTWNameAcc[Fi][Victim->GetNameIdx()] : GTWNameNom[Fi][Victim->GetNameIdx()]);
	AddSubtitle(Best, *Sub, Sound->GetDuration());
#if !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(), TEXT("twpumpnames")))
	{
		UE_LOG(LogTemp, Display, TEXT("TWNamedVoice play key=%s playing=%d speaker=%s victim=%s subtitle='%s' time=%.3f"),
			*Key, C && C->IsPlaying(), *SpeakerName(Best), GTWNameNom[Fi][Victim->GetNameIdx()], *Sub, Now);
	}
#endif
	return true;
}

void FTWBarks::AddSubtitle(const ATWUnit* Unit, const TCHAR* Text, float Duration)
{
	FTWSubtitle S;
	S.Speaker = SpeakerName(Unit);
	S.Text = Text;
	S.Color = Unit->GetFaction() == ETWFaction::KingsLeave ? FLinearColor(0.78f, 0.6f, 1.f) : FLinearColor(1.f, 0.86f, 0.42f);
	S.TimeLeft = FMath::Max(2.2f, Duration + 1.2f);
	Subtitles.Add(S);
	while (Subtitles.Num() > 3)
	{
		Subtitles.RemoveAt(0);
	}
}

bool FTWBarks::SayCivil(ATWGameMode& GM, const ATWUnit* Unit, const FString& Voice, const FString& Text)
{
	if (!Unit || !Unit->IsAlive())
	{
		return false;
	}
	float Dur = 2.5f;
	if (USoundBase* Sound = GM.GetSound(*Voice))
	{
		UGameplayStatics::SpawnSoundAtLocation(&GM, Sound, Unit->GetActorLocation() + FVector(0, 0, 150), FRotator::ZeroRotator,
			0.85f * TWSettings::VoiceGain(), 1.f, 0.f, VoiceAtt(GM));
		Dur = Sound->GetDuration();
	}
	FTWSubtitle S;
	S.Speaker = SpeakerName(Unit);
	S.Text = Text;
	S.Color = FLinearColor(0.85f, 0.78f, 0.62f);
	S.TimeLeft = FMath::Max(2.6f, Dur + 1.2f);
	Subtitles.Add(S);
	while (Subtitles.Num() > 3)
	{
		Subtitles.RemoveAt(0);
	}
	return true;
}

FVector FTWBarks::ListenerFocus(ATWGameMode& GM) const
{
	if (APlayerController* PC = GM.GetWorld()->GetFirstPlayerController())
	{
		if (APawn* P = PC->GetPawn())
		{
			return P->GetActorLocation();
		}
	}
	return FVector::ZeroVector;
}

void FTWBarks::Tick(ATWGameMode& GM, float DeltaSeconds)
{
	TW_PERF(Barks);
	for (int32 i = Subtitles.Num() - 1; i >= 0; --i)
	{
		Subtitles[i].TimeLeft -= DeltaSeconds;
		if (Subtitles[i].TimeLeft <= 0.f)
		{
			Subtitles.RemoveAt(i);
		}
	}
	const double Now = GM.GetWorld()->GetTimeSeconds();
	if (!GM.IsMenuMode() && !GM.IsMatchOver())
	{
		TickChatter(GM, Now);
	}
	TickHaunt(GM, Now);
}

void FTWBarks::TickChatter(ATWGameMode& GM, double Now)
{
	// ответ B на вопрос A
	if (ChatterBKey && Now >= ChatterBTime)
	{
		ATWUnit* B = ChatterB.Get();
		const FTWBarkLine* Line = FindLine(ChatterBKey);
		ChatterBKey = nullptr;
		if (CanSpeak(B) && B->IsIdle() && Line)
		{
			if (USoundBase* Sound = GM.GetSound(*FString::Printf(TEXT("V_%s_%s"), Line->Key, VoiceOf(B))))
			{
				UGameplayStatics::SpawnSoundAtLocation(&GM, Sound, B->GetActorLocation() + FVector(0, 0, 150),
					FRotator::ZeroRotator, 0.9f * TWSettings::VoiceGain(), 1.f, 0.f, VoiceAtt(GM));
				AddSubtitle(B, Line->Subtitle, Sound->GetDuration());
			}
		}
		return;
	}
	if (Now < ChatterNext)
	{
		return;
	}
	ChatterNext = Now + 12.0;   // не вышло — попробуем чуть позже
	if (Now - LastCombatTime < 25.0)
	{
		return;   // в бою не до разговоров
	}

	// двое скучающих бойцов рядом друг с другом и недалеко от камеры
	const FVector Focus = ListenerFocus(GM);
	const ETWFaction Mine = GM.GetPlayerFaction();
	TArray<ATWUnit*> Idle;
	for (ATWUnit* U : GM.GetUnits())
	{
		if (CanSpeak(U) && U->GetFaction() == Mine && U->IsIdle() && FVector::DistSquared2D(U->GetActorLocation(), Focus) < 3500.f * 3500.f)
		{
			Idle.Add(U);
		}
	}
	if (Idle.Num() < 2)
	{
		return;
	}
	// спрашивает («Мы вернёмся домой?») только рядовой — офицер такого вслух не скажет
	TArray<ATWUnit*, TInlineAllocator<16>> Askers;
	for (ATWUnit* U : Idle)
	{
		if (U->GetUnitClass() != ETWUnitClass::Officer)
		{
			Askers.Add(U);
		}
	}
	if (Askers.Num() == 0)
	{
		return;
	}
	ATWUnit* A = Askers[FMath::RandRange(0, Askers.Num() - 1)];
	ATWUnit* B = nullptr;
	for (ATWUnit* U : Idle)
	{
		if (U != A && FVector::DistSquared2D(U->GetActorLocation(), A->GetActorLocation()) < 800.f * 800.f && VoiceOf(U) != VoiceOf(A))
		{
			B = U;
			break;
		}
	}
	for (ATWUnit* U : Idle)
	{
		if (!B && U != A && FVector::DistSquared2D(U->GetActorLocation(), A->GetActorLocation()) < 800.f * 800.f)
		{
			B = U;
		}
	}
	if (!B)
	{
		return;
	}

	const FTWBarkPair& Pair = GTWBarkPairs[FMath::RandRange(0, static_cast<int32>(UE_ARRAY_COUNT(GTWBarkPairs)) - 1)];
	const FTWBarkLine* LineA = FindLine(Pair.A);
	TArray<const TCHAR*, TInlineAllocator<2>> Answers;
	for (const TCHAR* K : Pair.B)
	{
		const FTWBarkLine* L = K ? FindLine(K) : nullptr;
		if (L && FactionFits(*L, Mine) && (B->GetUnitClass() == ETWUnitClass::Officer ? L->Who != 2 : L->Who != 1))
		{
			Answers.Add(K);
		}
	}
	USoundBase* SoundA = LineA ? GM.GetSound(*FString::Printf(TEXT("V_%s_%s"), LineA->Key, VoiceOf(A))) : nullptr;
	if (!SoundA || Answers.Num() == 0)
	{
		return;
	}
	UGameplayStatics::SpawnSoundAtLocation(&GM, SoundA, A->GetActorLocation() + FVector(0, 0, 150), FRotator::ZeroRotator, 0.9f * TWSettings::VoiceGain(), 1.f, 0.f, VoiceAtt(GM));
	AddSubtitle(A, LineA->Subtitle, SoundA->GetDuration());
	ChatterB = B;
	ChatterBKey = Answers[FMath::RandRange(0, Answers.Num() - 1)];
	ChatterBTime = Now + SoundA->GetDuration() + FMath::FRandRange(0.5f, 1.1f);
	ChatterNext = Now + FMath::FRandRange(55.f, 110.f);
}

void FTWBarks::TickHaunt(ATWGameMode& GM, double Now)
{
	// отложенные далёкие выстрелы
	for (int32 i = FarShots.Num() - 1; i >= 0; --i)
	{
		if (Now >= FarShots[i].Time)
		{
			if (USoundBase* S = GM.GetSound(FarShots[i].Name))
			{
				UGameplayStatics::PlaySoundAtLocation(&GM, S, FarShots[i].Location, FRotator::ZeroRotator, FarShots[i].Volume, FarShots[i].Pitch, 0.f, FarAtt(GM));
			}
			FarShots.RemoveAtSwap(i);
		}
	}
	if (Now < HauntNext)
	{
		return;
	}
	HauntNext = Now + FMath::FRandRange(38.f, 80.f);
	if (GM.IsStory() && GM.GetStory().IsPeace())
	{
		return;   // в мирной цитадели голосов из темноты нет
	}

	const FVector Focus = ListenerFocus(GM);
	const FVector Dir = FVector(1.f, 0.f, 0.f).RotateAngleAxis(FMath::FRandRange(0.f, 360.f), FVector::UpVector);
	if (FMath::FRand() < 0.6f)
	{
		// голос из темноты: не тот же, что два последних раза
		int32 Pick = 0;
		for (int32 Try = 0; Try < 8; ++Try)
		{
			Pick = FMath::RandRange(0, GTWHauntCount - 1);
			if (Pick != HauntLast[0] && Pick != HauntLast[1])
			{
				break;
			}
		}
		HauntLast[1] = HauntLast[0];
		HauntLast[0] = Pick;
		if (USoundBase* S = GM.GetSound(*FString::Printf(TEXT("H_%d"), Pick)))
		{
			UGameplayStatics::PlaySoundAtLocation(&GM, S, Focus + Dir * FMath::FRandRange(2400.f, 3600.f), FRotator::ZeroRotator,
				0.6f, FMath::FRandRange(0.94f, 1.0f), 0.f, FarAtt(GM));
		}
	}
	else
	{
		// где-то в дальних штольнях идёт чужой бой: короткая перестрелка
		const FVector Far = Focus + Dir * FMath::FRandRange(3800.f, 5200.f);
		const int32 Count = FMath::RandRange(3, 7);
		double T = Now;
		for (int32 i = 0; i < Count; ++i)
		{
			T += FMath::FRandRange(0.12f, 0.7f);
			const float R = FMath::FRand();
			const TCHAR* Name = R < 0.45f ? TEXT("S_Rifle") : (R < 0.8f ? TEXT("S_Rifle2") : TEXT("S_Musket"));
			FarShots.Add({ T, Name, Far + FVector(FMath::FRandRange(-400.f, 400.f), FMath::FRandRange(-400.f, 400.f), 0.f),
				FMath::FRandRange(0.28f, 0.42f), FMath::FRandRange(0.82f, 0.94f) });
		}
	}
}
