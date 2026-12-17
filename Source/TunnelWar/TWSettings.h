#pragma once

#include "CoreMinimal.h"
#include "InputCoreTypes.h"

/**
 * Настройки хранятся в разделе TunnelWar файла GameUserSettings.ini
 * Отметки о пройденных миссиях читаются отдельно из TunnelWar.Story
 */
namespace TWSettings
{
	float& Master();
	float& Voice();
	float& Sfx();

	float& Ambient();
	float& Ui();
	bool& Subtitles();
	/** 0 — лёгкая, 1 — обычная, 2 — тяжёлая. */
	int32& Difficulty();
	/** 0..3 — качество графики (Scalability). */
	int32& Quality();
	/** Индекс в списке разрешений. */
	int32& Resolution();
	/** чёткость — 0 «Авто» (разрешение рендера само снижается до 67 %, чтобы держать 60 кадров), 1 «Полная» (всегда 100 %). */
	int32& Sharpness();
	TUNNELWAR_API void Load();
	TUNNELWAR_API void Save();
	/** Применить разрешение и качество (через GameUserSettings). */
	TUNNELWAR_API void ApplyVideo();
	inline float VoiceGain() { return Master() * Voice(); }
	inline float SfxGain() { return Master() * Sfx(); }
	inline float AmbientGain() { return Master() * Ambient(); }
	inline float UiGain() { return Master() * Ui(); }
	TUNNELWAR_API FIntPoint ResolutionAt(int32 Index);
	constexpr int32 NumResolutions = 4;

	// переназначаемые клавиши
	enum EKeyAction : int32 { KGrenade, KSandbags, KWire, KMask, KStance, KMedic, KRows, KStop, KBrace,
		KAbility1, KAbility2, KAbility3, KAbility4, KAbility5, NumKeys };
	/** Текущая клавиша действия (меняется в меню «Клавиши», хранится в GameUserSettings.ini). */
	TUNNELWAR_API FKey& Key(int32 Action);
	TUNNELWAR_API FKey DefaultKey(int32 Action);
	/** «Граната», «Способность 1»... */
	TUNNELWAR_API const TCHAR* KeyLabel(int32 Action);
	/** Подпись на кнопке: «G», «Tab», «[»... */
	TUNNELWAR_API FString KeyName(int32 Action);
	/** Клавиша закреплена за камерой, покупкой, паузой и т.п. — назначать нельзя. */
	TUNNELWAR_API bool IsReservedKey(const FKey& K);
	TUNNELWAR_API void ResetKeys();
	/** Клавиши, которые можно назначить (буквы, цифры 8-0, F1-F10, Tab, знаки). */
	TUNNELWAR_API const TArray<FKey>& AssignableKeys();
}
