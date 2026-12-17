#pragma once

#include "CoreMinimal.h"
#include "Components/AudioComponent.h"
#include "TWTypes.h"
#include "TWBarkLines.h"

class ATWGameMode;
class ATWUnit;
class UAudioComponent;
class USoundAttenuation;

/** Строка субтитров внизу экрана: «Медик: Держись, сейчас перевяжу.» */
struct FTWSubtitle
{
	FString Speaker;
	FString Text;
	FLinearColor Color = FLinearColor::White;
	float TimeLeft = 0.f;
};

/**
 * На один приказ может ответить целый отряд
 * Общая пауза для ситуации не даёт репликам перекрывать друг друга
 * Голос закреплён за бойцом, чтобы он не менялся от приказа к приказу
 * Две одинаковые записи подряд звучат как повтор одного и того же события
 */
class FTWBarks
{
public:
	/** Возвращает true только для прозвучавшей реплики */
	bool Say(ATWGameMode& GM, ATWUnit* Unit, ETWBark Situation);
	static void CollectSituationalAudio(TSet<FString>& Out, ETWFaction Side, TConstArrayView<ETWBark> Situations);
	static void CollectNamedAudio(TSet<FString>& Out, ETWFaction Side);
	/** Ближайший живой союзник Victim (в радиусе) реагирует репликой — «Его убили!», «Он обращается!». */
	void FriendReacts(ATWGameMode& GM, const ATWUnit* Victim, ETWBark Situation, float Radius = 900.f);
	/** Товарищ погибшего зовёт его по имени: «Они убили Ивана!», «Степан!.. Нет!..». true — прозвучало. */
	bool FriendReactsNamed(ATWGameMode& GM, const ATWUnit* Victim, float Radius = 900.f);
	/** «Солдат Иван» — для субтитров. */
	static FString SpeakerName(const ATWUnit* Unit);
	/** Идёт бой (выстрел) — болтовня откладывается. */
	void NoteCombat(double Now) { LastCombatTime = Now; }
	/** Отладка: болтовня и жуткий фон — через несколько секунд. */
	void DebugSoon(double Now) { ChatterNext = Now + 6.0; HauntNext = Now + 4.0; }

	void Tick(ATWGameMode& GM, float DeltaSeconds);
	const TArray<FTWSubtitle>& GetSubtitles() const { return Subtitles; }
	/** мирная реплика горожанина (быт), звучит от него, с субтитром. */
	bool SayCivil(ATWGameMode& GM, const ATWUnit* Unit, const FString& Voice, const FString& Text);
	/** кто-то сейчас говорит — музыка и фон уступают голосу. */
	bool IsSpeaking() const
	{
		if (Ack.IsValid() && Ack->IsPlaying()) { return true; }
		for (const TWeakObjectPtr<UAudioComponent>& C : Combat) { if (C.IsValid() && C->IsPlaying()) { return true; } }
		return false;
	}

private:
	const FTWBarkLine* PickLine(ETWBark Situation, ETWFaction Faction, bool bOfficer);
	void AddSubtitle(const ATWUnit* Unit, const TCHAR* Text, float Duration);
	void TickChatter(ATWGameMode& GM, double Now);
	void TickHaunt(ATWGameMode& GM, double Now);
	FVector ListenerFocus(ATWGameMode& GM) const;
	USoundAttenuation* VoiceAtt(ATWGameMode& GM);
	USoundAttenuation* FarAtt(ATWGameMode& GM);

	double SituationNext[static_cast<int32>(ETWBark::Num)] = {};
	int32 LastLine[static_cast<int32>(ETWBark::Num)] = {};
	TMap<uint32, double> UnitNext;                 // id бойца -> когда может снова кричать
	TArray<TWeakObjectPtr<UAudioComponent>> Combat; // боевые крики, что звучат сейчас
	TWeakObjectPtr<UAudioComponent> Ack;            // ответ на приказ (новый обрывает старый)
	TArray<FTWSubtitle> Subtitles;
	double LastCombatTime = -100.0;

	// болтовня: A спросил, B ответит после паузы
	double ChatterNext = 45.0;
	TWeakObjectPtr<ATWUnit> ChatterB;
	const TCHAR* ChatterBKey = nullptr;
	double ChatterBTime = 0.0;

	// жуткий фон
	double HauntNext = 30.0;
	int32 HauntLast[2] = { -1, -1 };
	struct FDelayedShot { double Time; const TCHAR* Name; FVector Location; float Volume; float Pitch; };
	TArray<FDelayedShot> FarShots;

	TWeakObjectPtr<USoundAttenuation> VoiceAttenuation;
	TWeakObjectPtr<USoundAttenuation> FarAttenuation;
};
