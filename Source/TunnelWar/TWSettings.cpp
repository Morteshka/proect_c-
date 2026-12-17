#include "TWSettings.h"
#include "Misc/ConfigCacheIni.h"
#include "GameFramework/GameUserSettings.h"
#include "Engine/Engine.h"

namespace
{
	float GMaster = 1.f, GVoice = 1.f, GSfx = 1.f, GAmbient = 1.f, GUi = 1.f;
	bool GSubtitles = true;
	int32 GDifficulty = 1, GQuality = 1, GResolution = 1, GSharp = 0;
	bool bLoaded = false;
	const TCHAR* Section = TEXT("TunnelWar");

	const TCHAR* GDefaultKeyNames[TWSettings::NumKeys] = { TEXT("G"), TEXT("V"), TEXT("N"), TEXT("M"), TEXT("K"), TEXT("L"), TEXT("Z"),
		TEXT("X"), TEXT("B"), TEXT("R"), TEXT("T"), TEXT("Y"), TEXT("U"), TEXT("I") };
	const TCHAR* GKeyLabels[TWSettings::NumKeys] = { TEXT("Граната"), TEXT("Мешки с песком (инженер)"), TEXT("Колючая проволока (инженер)"),
		TEXT("Противогазы надеть / снять"), TEXT("Поведение (на усмотрение / держать / дистанция)"), TEXT("Медики: лечить сами / стрелять"),
		TEXT("Строй: число рядов"), TEXT("Стоп"), TEXT("Упереть щит"), TEXT("Способность 1"), TEXT("Способность 2"),
		TEXT("Способность 3"), TEXT("Способность 4"), TEXT("Способность 5") };
	FKey GKeys[TWSettings::NumKeys];
	bool bKeysInit = false;

	void InitKeys()
	{
		if (bKeysInit)
		{
			return;
		}
		bKeysInit = true;
		for (int32 i = 0; i < TWSettings::NumKeys; ++i)
		{
			GKeys[i] = FKey(FName(GDefaultKeyNames[i]));
		}
	}
}

namespace TWSettings
{
	FKey& Key(int32 Action)
	{
		InitKeys();
		return GKeys[FMath::Clamp(Action, 0, NumKeys - 1)];
	}

	FKey DefaultKey(int32 Action)
	{
		return FKey(FName(GDefaultKeyNames[FMath::Clamp(Action, 0, NumKeys - 1)]));
	}

	const TCHAR* KeyLabel(int32 Action)
	{
		return GKeyLabels[FMath::Clamp(Action, 0, NumKeys - 1)];
	}

	FString KeyName(int32 Action)
	{
		const FKey& K = Key(Action);
		const FString N = K.GetFName().ToString();
		if (N.Len() == 1)
		{
			return N;   // буква
		}
		static const TMap<FString, FString> Short = {
			{ TEXT("Zero"), TEXT("0") }, { TEXT("Eight"), TEXT("8") }, { TEXT("Nine"), TEXT("9") }, { TEXT("Tab"), TEXT("Tab") },
			{ TEXT("CapsLock"), TEXT("Caps") }, { TEXT("Comma"), TEXT(",") }, { TEXT("Period"), TEXT(".") }, { TEXT("Semicolon"), TEXT(";") },
			{ TEXT("Apostrophe"), TEXT("'") }, { TEXT("LeftBracket"), TEXT("[") }, { TEXT("RightBracket"), TEXT("]") }, { TEXT("Slash"), TEXT("/") },
			{ TEXT("Backslash"), TEXT("\\") }, { TEXT("Hyphen"), TEXT("-") }, { TEXT("Equals"), TEXT("=") } };
		if (const FString* S = Short.Find(N))
		{
			return *S;
		}
		return N;   // F1..F10
	}

	bool IsReservedKey(const FKey& K)
	{
		static const TSet<FName> Reserved = { TEXT("W"), TEXT("A"), TEXT("S"), TEXT("D"), TEXT("Q"), TEXT("E"), TEXT("F"), TEXT("H"), TEXT("P"),
			TEXT("J"), TEXT("One"), TEXT("Two"), TEXT("Three"), TEXT("Four"), TEXT("Five"), TEXT("Six"), TEXT("Seven"),
			TEXT("Escape"), TEXT("SpaceBar"), TEXT("Up"), TEXT("Down"), TEXT("Left"), TEXT("Right"), TEXT("F11"), TEXT("Tilde") };
		return Reserved.Contains(K.GetFName());
	}

	void ResetKeys()
	{
		bKeysInit = false;
		InitKeys();
	}

	const TArray<FKey>& AssignableKeys()
	{
		static TArray<FKey> Keys;
		if (Keys.Num() == 0)
		{
			for (TCHAR C = TEXT('A'); C <= TEXT('Z'); ++C)
			{
				const TCHAR Buf[2] = { C, 0 };
				Keys.Add(FKey(FName(Buf)));
			}
			for (const TCHAR* N : { TEXT("Eight"), TEXT("Nine"), TEXT("Zero"), TEXT("Tab"), TEXT("CapsLock"), TEXT("Comma"), TEXT("Period"),
				TEXT("Semicolon"), TEXT("Apostrophe"), TEXT("LeftBracket"), TEXT("RightBracket"), TEXT("Slash"), TEXT("Backslash"),
				TEXT("Hyphen"), TEXT("Equals"), TEXT("F1"), TEXT("F2"), TEXT("F3"), TEXT("F4"), TEXT("F5"), TEXT("F6"), TEXT("F7"),
				TEXT("F8"), TEXT("F9"), TEXT("F10") })
			{
				Keys.Add(FKey(FName(N)));
			}
		}
		return Keys;
	}

	float& Master() { return GMaster; }
	float& Voice() { return GVoice; }
	float& Sfx() { return GSfx; }
	float& Ambient() { return GAmbient; }
	float& Ui() { return GUi; }
	bool& Subtitles() { return GSubtitles; }
	int32& Difficulty() { return GDifficulty; }
	int32& Quality() { return GQuality; }
	int32& Resolution() { return GResolution; }
	int32& Sharpness() { return GSharp; }

	FIntPoint ResolutionAt(int32 Index)
	{
		static const FIntPoint R[NumResolutions] = { FIntPoint(1280, 720), FIntPoint(1600, 900), FIntPoint(1920, 1080), FIntPoint(2560, 1440) };
		return R[FMath::Clamp(Index, 0, NumResolutions - 1)];
	}

	void Load()
	{
		if (bLoaded || !GConfig)
		{
			return;
		}
		bLoaded = true;
		GConfig->GetFloat(Section, TEXT("Master"), GMaster, GGameUserSettingsIni);
		GConfig->GetFloat(Section, TEXT("Voice"), GVoice, GGameUserSettingsIni);
		GConfig->GetFloat(Section, TEXT("Sfx"), GSfx, GGameUserSettingsIni);
		GConfig->GetFloat(Section, TEXT("Ambient"), GAmbient, GGameUserSettingsIni);
		GConfig->GetFloat(Section, TEXT("Ui"), GUi, GGameUserSettingsIni);
		GConfig->GetBool(Section, TEXT("Subtitles"), GSubtitles, GGameUserSettingsIni);
		GAmbient = FMath::Clamp(GAmbient, 0.f, 1.f);
		GUi = FMath::Clamp(GUi, 0.f, 1.f);
		GConfig->GetInt(Section, TEXT("Difficulty"), GDifficulty, GGameUserSettingsIni);
		GConfig->GetInt(Section, TEXT("Quality"), GQuality, GGameUserSettingsIni);
		GConfig->GetInt(Section, TEXT("Resolution"), GResolution, GGameUserSettingsIni);
		GConfig->GetInt(Section, TEXT("Sharpness"), GSharp, GGameUserSettingsIni);
		GSharp = FMath::Clamp(GSharp, 0, 1);
		GMaster = FMath::Clamp(GMaster, 0.f, 1.f);
		GVoice = FMath::Clamp(GVoice, 0.f, 1.f);
		GSfx = FMath::Clamp(GSfx, 0.f, 1.f);
		GDifficulty = FMath::Clamp(GDifficulty, 0, 2);
		GQuality = FMath::Clamp(GQuality, 0, 3);
		GResolution = FMath::Clamp(GResolution, 0, NumResolutions - 1);
		InitKeys();
		for (int32 i = 0; i < NumKeys; ++i)
		{
			FString Name;
			if (GConfig->GetString(Section, *FString::Printf(TEXT("Key%d"), i), Name, GGameUserSettingsIni) && !Name.IsEmpty())
			{
				const FKey K{ FName(*Name) };
				if (K.IsValid() && !IsReservedKey(K))
				{
					// Keep the remaining defaults unique when loading older bindings,
					// including profiles that used J before it was reserved for the journal.
					for (int32 Other = 0; Other < NumKeys; ++Other)
					{
						if (Other != i && GKeys[Other] == K)
						{
							GKeys[Other] = GKeys[i];
							break;
						}
					}
					GKeys[i] = K;
				}
			}
		}
	}

	void Save()
	{
		if (!GConfig)
		{
			return;
		}
		GConfig->SetFloat(Section, TEXT("Master"), GMaster, GGameUserSettingsIni);
		GConfig->SetFloat(Section, TEXT("Voice"), GVoice, GGameUserSettingsIni);
		GConfig->SetFloat(Section, TEXT("Sfx"), GSfx, GGameUserSettingsIni);
		GConfig->SetFloat(Section, TEXT("Ambient"), GAmbient, GGameUserSettingsIni);
		GConfig->SetFloat(Section, TEXT("Ui"), GUi, GGameUserSettingsIni);
		GConfig->SetBool(Section, TEXT("Subtitles"), GSubtitles, GGameUserSettingsIni);
		GConfig->SetInt(Section, TEXT("Difficulty"), GDifficulty, GGameUserSettingsIni);
		GConfig->SetInt(Section, TEXT("Quality"), GQuality, GGameUserSettingsIni);
		GConfig->SetInt(Section, TEXT("Resolution"), GResolution, GGameUserSettingsIni);
		GConfig->SetInt(Section, TEXT("Sharpness"), GSharp, GGameUserSettingsIni);
		for (int32 i = 0; i < NumKeys; ++i)
		{
			GConfig->SetString(Section, *FString::Printf(TEXT("Key%d"), i), *Key(i).GetFName().ToString(), GGameUserSettingsIni);
		}
		GConfig->Flush(false, GGameUserSettingsIni);
	}

	void ApplyVideo()
	{
		if (UGameUserSettings* S = GEngine ? GEngine->GetGameUserSettings() : nullptr)
		{
			S->SetOverallScalabilityLevel(GQuality);
			// текстуры и дальность прорисовки не понижаем — на «Среднем» UE срезал мип текстур (MipBias 1)
			// и сдвигал LOD скелетных моделей (SkeletalMeshLODBias 1), из-за чего юниты вдали выглядели мыльно и угловато
			S->SetTextureQuality(3);
			S->SetViewDistanceQuality(FMath::Max(2, GQuality));
			if (S->GetFullscreenMode() == EWindowMode::Windowed)
			{
				S->SetScreenResolution(ResolutionAt(GResolution));
			}
			S->ApplySettings(false);
		}
	}
}
