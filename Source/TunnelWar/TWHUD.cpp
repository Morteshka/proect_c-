#include "TWHUD.h"
#include "TWPerf.h"
#include "TWStory.h"
#include "TWBarks.h"
#include "TWGasCloud.h"
#include "TWPlayerController.h"
#include "TWGameMode.h"
#include "TWUnit.h"
#include "TWCapturePoint.h"
#include "TWDigGrid.h"
#include "TWGrenade.h"
#include "TWFieldProps.h"
#include "TWCameraPawn.h"
#include "TWSettings.h"
#include "EngineUtils.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/Texture2D.h"
#include "GameFramework/Pawn.h"
#include "Camera/PlayerCameraManager.h"
#include "CanvasItem.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundBase.h"
#include "Styling/CoreStyle.h"
#include "Fonts/SlateFontInfo.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/CommandLine.h"
#include "Misc/ScopeExit.h"
#include "Misc/ConfigCacheIni.h"
#include "Engine/FontFace.h"
#include "UnrealClient.h"
#include "RenderUtils.h"
#include "HAL/PlatformMisc.h"

namespace
{
	const FLinearColor Parchment(0.95f, 0.88f, 0.70f);
	const FLinearColor Gold(1.0f, 0.78f, 0.32f);
	const FLinearColor Dim(0.62f, 0.58f, 0.52f);
	const FLinearColor Shadow(0.f, 0.f, 0.f, 0.85f);

	const TCHAR* ClassDescription(ETWUnitClass C)
	{
		switch (C)
		{
		case ETWUnitClass::Soldier:  return TEXT("Надёжный стрелок с винтовкой. Основа отряда.");
		case ETWUnitClass::Officer:  return TEXT("Пистолет и бинокль: видит дальше, рядом с ним бьют на 20% сильнее.");
		case ETWUnitClass::Medic:    return TEXT("Лечит раненых союзников поблизости.");
		case ETWUnitClass::Engineer: return TEXT("Копает туннели вдвое быстрее, при этом с винтовкой.");
		case ETWUnitClass::Banner:   return TEXT("Рыцарь с алебардой. Аура: союзники рядом получают на 15% меньше урона.");
		case ETWUnitClass::Trapper:  return TEXT("Дробовик: мощный веер дроби вблизи.");
		case ETWUnitClass::Shield:   return TEXT("Ростовой щит держит удары спереди. B — упереть щит (почти неуязвим).");
		default:                     return TEXT("Гуль: стреляет криво, вблизи кусает — укус заражает.");
		}
	}
}


// Основной цикл


void ATWHUD::DrawHUD()
{
	TW_PERF(Hud);
	Super::DrawHUD();

	ATWPlayerController* PC = Cast<ATWPlayerController>(GetOwningPlayerController());
	ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>();
	if (!PC || !GM || !Canvas)
	{
		return;
	}
	Grid0 = GM->EnsureGrid();
#if !UE_BUILD_SHIPPING
	static const bool bLoreRoute = FParse::Param(FCommandLine::Get(), TEXT("twloreroute"))
		&& !FPaths::IsSamePath(FPaths::ProjectUserDir(), FPaths::ProjectDir());
	ON_SCOPE_EXIT { if (bLoreRoute) { TickLoreRoute(*GM, *PC); } };
	static const bool bMenuTest = FParse::Param(FCommandLine::Get(), TEXT("twmenutest"))
		&& !FPaths::IsSamePath(FPaths::ProjectUserDir(), FPaths::ProjectDir());
	ON_SCOPE_EXIT { if (bMenuTest) { TickMenuPlaytest(*GM, *PC); } };
	static const bool bChapterFiveTest = FParse::Param(FCommandLine::Get(), TEXT("twchapter5test"))
		&& !FPaths::IsSamePath(FPaths::ProjectUserDir(), FPaths::ProjectDir());
	ON_SCOPE_EXIT { if (bChapterFiveTest) { TickChapterFivePlaytest(*GM, *PC); } };
	static const bool bBayonetTest = FParse::Param(FCommandLine::Get(), TEXT("twbayonettest"))
		&& !FPaths::IsSamePath(FPaths::ProjectUserDir(), FPaths::ProjectDir());
	ON_SCOPE_EXIT { if (bBayonetTest) { TickBayonetPlaytest(*GM, *PC); } };
	static const bool bLoreTest = FParse::Param(FCommandLine::Get(), TEXT("twsophiatest"))
		&& !FPaths::IsSamePath(FPaths::ProjectUserDir(), FPaths::ProjectDir());
	ON_SCOPE_EXIT
	{
		if (!bLoreTest || GM->GetStory().GetId() != TEXT("ch3c")) return;
		if (!bSofiaAtPoster || bSofiaLoreChecked) return;
		const auto& Finds=GM->GetStory().GetLore();
		const int32 Poster=Finds.IndexOfByPredicate([](const FTWStoryDirector::FLore& Find)
		{ return Find.Entry.Id==SofiaPosterId; });
		if (Poster==INDEX_NONE) return;
		if (ReadingLore != INDEX_NONE && ButtonLayer == EInputLayer::Journal)
		{
			if (ReadingLore!=Poster) return;
			if (SofiaPageFrame == 0 && !FScreenshotRequest::IsScreenshotRequested())
			{
				const auto& Entry = Finds[Poster].Entry;
				const bool bSaved = FTWStoryDirector::LoadJournal().ContainsByPredicate(
					[&](const FTWJournalEntry& Saved) { return Saved.Id==Entry.Id && Saved.Title==Entry.Title && Saved.Text==Entry.Text; });
				if (!bSaved || PC->CanCommand()) return;
				SofiaPageFrame = GFrameNumber;
				const FString Folder = FPaths::ProjectSavedDir() / TEXT("TWShots");
				IFileManager::Get().MakeDirectory(*Folder, true);
				FScreenshotRequest::RequestScreenshot(Folder / TEXT("lore_station.png"), true, false);
			}
			else if (SofiaPageFrame != 0 && GFrameNumber > SofiaPageFrame + 1)
			{
				ToggleJournal();
				bSofiaLoreChecked = ReadingLore == INDEX_NONE;
				if (bSofiaLoreChecked) UE_LOG(LogTemp, Display, TEXT("TWSofiaTest lore read, saved and closed"));
			}
			return;
		}
		if (ButtonLayer != EInputLayer::Base || GM->GetStory().GetLine()) return;
		const FTWHudButton* Button = Buttons.FindByPredicate([Poster](const FTWHudButton& B)
		{ return B.Action==ReadLore && B.Param==Poster && B.bEnabled; });
		if (Button && !SofiaPropFrame && !FScreenshotRequest::IsScreenshotRequested())
		{
			const FString Folder = FPaths::ProjectSavedDir() / TEXT("TWShots");
			IFileManager::Get().MakeDirectory(*Folder, true);
			FScreenshotRequest::RequestScreenshot(Folder / TEXT("lore_station_prop.png"), true, false);
			SofiaPropFrame = GFrameNumber;
		}
		else if (Button && SofiaPropFrame && GFrameNumber > SofiaPropFrame + 1)
			HandleClick(Button->Rect.GetCenter(), false, PC);
	};
#endif

	U = FMath::Clamp(Canvas->ClipY / 720.f, 0.75f, 2.0f);
	float MX = -1.f, MY = -1.f;
	Mouse = PC->GetMousePosition(MX, MY) ? FVector2D(MX, MY) : FVector2D(-1.f, -1.f);
	if (ShotMouse.X >= 0.f)
	{
		Mouse = ShotMouse;   // С108: снимок подсказки (-twshot)
	}
	Buttons.Reset();
	Blockers.Reset();
	MinimapRect = FBox2D(ForceInit);
	DrawLayer = EInputLayer::Base;

	LoadClock += GetWorld()->GetDeltaSeconds();
	TickShots(GM, PC);
#if !UE_BUILD_SHIPPING
	static const bool bChapterReview = FParse::Param(FCommandLine::Get(), TEXT("twchapterplaytest"))
		&& !FPaths::IsSamePath(FPaths::ProjectUserDir(), FPaths::ProjectDir());
	if (bChapterReview)
	{
		TickChapterPlaytest(*GM, *PC);
	}
#endif
	ButtonLayer = GetInputLayer(PC, GM);
	bFullscreenUI = GM->IsMenuMode() || ButtonLayer != EInputLayer::Base;
	if (ButtonLayer == EInputLayer::Loading && LoadAlpha >= 1.f && !GM->IsLoadingDone())
	{
		DrawLoading(GM, PC);
		return;
	}
	if (DragSlider >= 0 && ButtonLayer != EInputLayer::Settings)
	{
		TWSettings::Save();
		DragSlider = -1;
	}

	if (GM->IsMenuMode())
	{
		DrawEffects(GM, PC);
		DrawTracers(GM, PC);
		DrawMainMenu(GM, PC);
		DrawFontTest();
		DrawLoading(GM, PC);
		return;
	}

	DrawEffects(GM, PC);
	DrawTracers(GM, PC);
	if (!GM->IsStoryCinema())
	{
		const uint32 Mask = GM->GetStory().GetHudMask();
		if (Mask & FTWStoryDirector::HudTop)
		{
			DrawPointMarkers(GM, PC);
			DrawDogTags(GM);   // жетоны выезжают из-под верхней панели
		}
		if (Mask & FTWStoryDirector::HudBars)
		{
			DrawGrenades(GM, PC);
			DrawUnitBars(GM, PC);
			DrawPings(GM, PC);
		}
		DrawStoryLabels(GM);
		if (!bFullscreenUI)
		{
			DrawTargeting(GM, PC);
			DrawOrderMarkers(PC);
			DrawSelectionBox(PC);
		}
	}
	DrawTopBar(GM, PC);
	DrawBottomPanel(GM, PC);
	if (GM->IsSandbox())
	{
		DrawSandbox(GM, PC);
	}
	DrawStory(GM, PC);
	DrawStoryCinema(GM);
	DrawJournal(GM, PC);
	if (GM->IsStory()) { DrawLore(*GM, *PC); }
	DrawStoryMenuButton(*GM, *PC);
	DrawRadial(PC);
	if (!GM->IsStoryCinema())
	{
		DrawWorldHover(GM, PC);
		if (GM->GetStory().GetHudMask() & FTWStoryDirector::HudCommands)
		{
			DrawMGOrder(GM, PC);   // курсор «за пулемёт» и значки приказа
		}
	}
	DrawMatchResult(GM, PC);
	if (PC->IsPauseMenuOpen())
	{
		DrawPauseMenu(GM, PC);
	}
	FlushHoverTip(!bFullscreenUI && !PC->IsPauseMenuOpen() && !PC->IsRadialOpen());
	DrawFontTest();
	DrawLoading(GM, PC);
}

bool ATWHUD::IsOverUI(const FVector2D& P) const
{
	if (BlocksWorldInput())
	{
		return true;
	}
	for (const FBox2D& B : Blockers)
	{
		if (B.IsInside(P))
		{
			return true;
		}
	}
	return false;
}

ATWHUD::EInputLayer ATWHUD::GetInputLayer(const ATWPlayerController* PC, const ATWGameMode* GM) const
{
	const FTWStoryDirector* Story = GM && GM->IsStory() ? &GM->GetStory() : nullptr;
	if (LoadAlpha > 0.f || (PC && PC->IsTravelPending()) || (Story && Story->IsHoldingForLoading()))
	{
		return EInputLayer::Loading;
	}
	if (PC && PC->bShowSettings)
	{
		return PC->bShowKeys ? EInputLayer::Keys : EInputLayer::Settings;
	}
	if (PC && PC->IsPauseMenuOpen()) return EInputLayer::Pause;
	if (GM && GM->IsMatchOver()) return EInputLayer::Result;
	if (Story && (IsJournalOpen() || !Story->GetJournalWrite().IsEmpty())) return EInputLayer::Journal;
	if (Story && Story->IsBriefingOpen()) return EInputLayer::Briefing;
	if (Story && Story->IsCinema()) return EInputLayer::Cinema;
	return EInputLayer::Base;
}

bool ATWHUD::BlocksWorldInput() const
{
	const ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>();
	return (GM && GM->IsMenuMode()) || GetInputLayer(Cast<ATWPlayerController>(GetOwningPlayerController()), GM) != EInputLayer::Base;
}

bool ATWHUD::IsLoadingInputBlocked() const
{
	return GetInputLayer(Cast<ATWPlayerController>(GetOwningPlayerController()),
		GetWorld()->GetAuthGameMode<ATWGameMode>()) == EInputLayer::Loading;
}

bool ATWHUD::HandleClick(const FVector2D& P, bool bRight, ATWPlayerController* PC)
{
	if (!PC)
	{
		return false;
	}
	ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>();
	const EInputLayer Layer = GetInputLayer(PC, GM);
	// После открытия или закрытия окна старая разметка ещё может лежать в Buttons.
	if (Layer != ButtonLayer)
	{
		return true;
	}
	FIntPoint Cell;
	if (Layer == EInputLayer::Base && MinimapToCell(P, Cell))
	{
		if (bRight)
		{
			PC->MoveSelectedTo(Cell);
		}
		else if (GM)
		{
			if (ATWDigGrid* Grid = GM->EnsureGrid())
			{
				PC->FocusCameraOn(Grid->CellToWorld(Cell));
			}
		}
		return true;
	}
	if (bRight)
	{
		return IsOverUI(P);
	}
	for (const FTWHudButton& B : Buttons)
	{
		if (!B.Rect.IsInside(P))
		{
			continue;
		}
		if (!B.bEnabled)
		{
			return true;
		}
		if (GM)
		{
			GM->PlaySfx2D(TEXT("S_Click"), 0.6f);
		}
		switch (B.Action)
		{
		case Buy:       PC->UI_Buy(B.Param); break;
		case Stop:      PC->UI_Stop(); break;
		case Brace:     PC->UI_Brace(); break;
		case Grenade:   PC->UI_Grenade(); break;
		case Bayonet:   PC->UI_Bayonet(); break;
		case StoryInteract:
			if (GM && PC->CanCommand() && !PC->GetSelection().IsEmpty())
				GM->GetStory().InteractAtPointer(PC->GetSelection()[0].Get());
			break;
		case Sandbags:  PC->UI_Sandbags(); break;
		case Wire:      PC->UI_Wire(); break;
		case MaskCmd:   PC->UI_Mask(); break;
		case StanceCmd: PC->UI_Stance(); break;
		case MedicCmd:  PC->UI_Medic(); break;
		case AbilityCmd: PC->UseAbility(B.Param); break;
		case SelectAll: PC->SelectAllArmy(); break;
		case Home:      PC->ReturnSelectedToBase(); break;
		case MenuNew:       PC->StartNewGame(PC->MenuSide); break;
		case MenuSide:      PC->MenuSide = 1 - PC->MenuSide; break;
		case MenuAbout:     PC->bShowAbout = !PC->bShowAbout; PC->bShowCampaign = false; break;
		case MenuQuit:
		case PauseQuit:     PC->QuitToDesktop(); break;
		case PauseResume:   PC->TogglePauseMenu(); break;
		case StoryMenu:     PC->OpenPauseMenu(); break;
		case PauseRestart:  PC->RestartMatch(); break;
		case MenuCampaign:  PC->bShowCampaign = !PC->bShowCampaign; PC->bShowAbout = false; break;
		case CampaignStart: if (CampaignIds.IsValidIndex(B.Param)) { PC->StartMission(CampaignIds[B.Param]); } break;
		case StoryGo:       if (GM) { GM->GetStory().CloseBriefing(*GM); } break;
		case StorySkip:     if (GM) { GM->GetStory().SkipLine(); } break;
		case ReadLore:
			if (GM && GM->GetStory().GetLore().IsValidIndex(B.Param))
			{
				ReadingLore = B.Param;
				FTWStoryDirector::SaveJournalEntry(GM->GetStory().GetLore()[B.Param].Entry);
			}
			break;
		case JournalToggle:
		case JournalClose: ToggleJournal(); break;
		case JournalPage:   JournalIndex = B.Param; JournalClock = 100.f; UiSound(TEXT("S_BookFlip"), 3, 0.5f); break;
		case LoadingGo:     if (GM) { AdvanceNotebookLoading(*GM); } break;
		case PauseMainMenu: PC->GoToMainMenu(); break;
		case SettingsToggle: PC->bShowSettings = !PC->bShowSettings; break;
		case SettingDec:    PC->AdjustSetting(B.Param, -1); break;
		case SettingSet:    PC->SetSetting(B.Param / 100, static_cast<float>(B.Param % 100)); break;
		case SettingSlider:
			PC->SetSetting(B.Param, FMath::Clamp((P.X - B.Rect.Min.X) / FMath::Max(1.f, B.Rect.Max.X - B.Rect.Min.X), 0.f, 1.f), false);
			DragSlider = B.Param;   // дальше тянется, пока ЛКМ зажата (DrawSettings)
			break;
		case SettingInc:    PC->AdjustSetting(B.Param, +1); break;
		case KeysToggle:    PC->bShowKeys = !PC->bShowKeys; PC->RebindIndex = -1; break;
		case KeyRebind:     PC->StartRebind(B.Param); break;
		case KeysReset:     PC->ResetKeyBindings(); break;
		case MenuDifficulty: PC->AdjustSetting(3, +1, true); break;
		case MenuSandbox:   PC->StartSandbox(PC->MenuSide); break;
		case SbFaction: case SbSpawn: case SbProp: case SbCount: case SbSel: case SbToggle: case SbClear: case SbTime: case SbPanel:
			PC->SandboxUI(B.Action, B.Param);
			break;
		case SelectOne:
			if (ShownSelection.IsValidIndex(B.Param) && ShownSelection[B.Param].IsValid())
			{
				PC->SelectOnly(ShownSelection[B.Param].Get());
			}
			break;
		default: break;
		}
		return true;
	}
	return IsOverUI(P);
}


// Примитивы


UTexture2D* ATWHUD::Tex(const FString& Name)
{
	if (TObjectPtr<UTexture2D>* Found = TexCache.Find(Name))
	{
		return Found->Get();
	}
	const FString Path = Name.StartsWith(TEXT("/")) ? Name : FString::Printf(TEXT("/Game/TunnelWar/UI/%s.%s"), *Name, *Name);
	UTexture2D* T = LoadObject<UTexture2D>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
	TexCache.Add(Name, T);
	return T;
}

UTexture2D* ATWHUD::Portrait(ETWFaction Faction, ETWUnitClass Class)
{
	const FString Mesh = TW::MeshAssetName(Faction, Class);
	return Tex(FString::Printf(TEXT("/Game/TunnelWar/UI/Portraits/P_%s.P_%s"), *Mesh, *Mesh));
}

FLinearColor ATWHUD::HealthColor(float H01, bool bInfected)
{
	// приглушённые «пастельные» цвета — не режут глаз (красная глина -> охра -> шалфей)
	if (bInfected)
	{
		return FLinearColor::FromSRGBColor(FColor(150, 74, 62));
	}
	const FLinearColor Lo = FLinearColor::FromSRGBColor(FColor(176, 88, 74));
	const FLinearColor Mid = FLinearColor::FromSRGBColor(FColor(196, 168, 100));
	const FLinearColor Hi = FLinearColor::FromSRGBColor(FColor(126, 164, 108));
	const float H = FMath::Clamp(H01, 0.f, 1.f);
	return H < 0.5f ? FMath::Lerp(Lo, Mid, H * 2.f) : FMath::Lerp(Mid, Hi, (H - 0.5f) * 2.f);
}

void ATWHUD::DrawClassBadge(ETWUnitClass Class, float X, float Y, float S, const FLinearColor& Tint)
{
	static const TCHAR* Names[] = { TEXT("soldier"), TEXT("officer"), TEXT("medic"), TEXT("engineer"), TEXT("banner"), TEXT("trapper"), TEXT("shield") };
	FString N;
	switch (Class)
	{
	case ETWUnitClass::Soldier: N = Names[0]; break;
	case ETWUnitClass::Officer: N = Names[1]; break;
	case ETWUnitClass::Medic: N = Names[2]; break;
	case ETWUnitClass::Engineer: N = Names[3]; break;
	case ETWUnitClass::Banner: N = Names[4]; break;
	case ETWUnitClass::Trapper: N = Names[5]; break;
	case ETWUnitClass::Shield: N = Names[6]; break;
	default: return;
	}
	if (UTexture2D* T = Tex(FString(TEXT("I_Cls_")) + N))
	{
		DrawTex(T, X, Y, S, S, Tint);
	}
}

void ATWHUD::DrawBar(float X, float Y, float W, float H, float Value01, const FLinearColor& Fill)
{
	const float V = FMath::Clamp(Value01, 0.f, 1.f);
	if (H < 8.f * U)
	{
		// маленькие полоски над головами: тихие — полупрозрачная тёмная подложка, приглушённая заливка
		DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.45f), X - 1.f, Y - 1.f, W + 2.f, H + 2.f);
		DrawRect(FLinearColor(Fill.R * 0.25f, Fill.G * 0.25f, Fill.B * 0.25f, 0.55f), X, Y, W, H);
		DrawRect(FLinearColor(Fill.R, Fill.G, Fill.B, 0.88f), X, Y, W * V, H);
		DrawRect(FLinearColor(1.f, 1.f, 1.f, 0.08f), X, Y, W * V, FMath::Max(1.f, H * 0.4f));
		return;
	}
	// стеклянная трубка-шкала с латунными колпачками, внутри — жидкость цвета шкалы
	if (UTexture2D* Liquid = Tex(TEXT("T_UI_TubeFill")))
	{
		if (Tex(TEXT("T_UI_Tube")))
		{
			DrawRect(FLinearColor(0.015f, 0.013f, 0.011f, 0.92f), X, Y, W, H);
			DrawRect(FLinearColor(Fill.R * 0.12f, Fill.G * 0.12f, Fill.B * 0.12f, 0.9f), X, Y, W, H);
			DrawTexture(Liquid, X, Y + 1.f, W * V, H - 2.f, 0.f, 0.f, 1.f, 1.f, FLinearColor(Fill.R, Fill.G, Fill.B, 1.f), BLEND_Translucent);
			if (V > 0.f && V < 1.f)
			{
				DrawRect(FLinearColor(1.f, 0.96f, 0.85f, 0.45f), X + W * V - 1.5f, Y + 1.f, 1.5f, H - 2.f);   // мениск
			}
			Panel(TEXT("T_UI_Tube"), X - 7.f * U, Y - 3.f * U, W + 14.f * U, H + 6.f * U, FMath::Min(7.f * U, (H + 6.f * U) * 0.5f));
			return;
		}
	}
	// латунная трубка-шкала: тёмный жёлоб, заливка с бликом, оправа поверх
	DrawRect(FLinearColor(0.02f, 0.018f, 0.015f, 0.9f), X, Y, W, H);
	DrawRect(Fill * 0.18f + FLinearColor(0, 0, 0, 0.8f), X, Y, W, H);
	DrawRect(FLinearColor(Fill.R * 0.62f, Fill.G * 0.62f, Fill.B * 0.62f, 1.f), X, Y, W * V, H);
	DrawRect(FLinearColor(Fill.R, Fill.G, Fill.B, 0.95f), X, Y, W * V, H * 0.55f);
	DrawRect(FLinearColor(1.f, 1.f, 1.f, 0.22f), X, Y + 1.f, W * V, FMath::Max(1.f, H * 0.16f));
	if (V > 0.f && V < 1.f)
	{
		DrawRect(FLinearColor(1.f, 0.95f, 0.8f, 0.55f), X + W * V - 1.f, Y, 2.f, H);
	}
	if (!Panel(TEXT("T_UI_BarFrame"), X - 3.f * U, Y - 3.f * U, W + 6.f * U, H + 6.f * U, 5.f * U))
	{
		DrawFrame(X - 1.f, Y - 1.f, W + 2.f, H + 2.f, Gold * 0.6f, 1.f);
	}
}

void ATWHUD::DrawTex(UTexture2D* Texture, float X, float Y, float W, float H, const FLinearColor& Tint)
{
	if (Texture)
	{
		DrawTexture(Texture, X, Y, W, H, 0.f, 0.f, 1.f, 1.f, Tint, BLEND_Translucent);
	}
}

void ATWHUD::DrawTexRot(UTexture2D* Texture, float X, float Y, float W, float H, float AngleDeg, const FLinearColor& Tint)
{
	if (!Texture || !Canvas)
	{
		return;
	}
	FCanvasTileItem It(FVector2D(X, Y), Texture->GetResource(), FVector2D(W, H), Tint);
	It.Rotation = FRotator(0.f, AngleDeg, 0.f);
	It.PivotPoint = FVector2D(0.5f, 0.5f);
	It.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(It);
}

void ATWHUD::DrawPocketWatch(float X, float Y, float Wd, float HourDeg, float MinDeg, float SecDeg, float Alpha)
{
	UTexture2D* Case = Tex(TEXT("T_UI_Watch"));
	if (!Case)
	{
		return;
	}
	const FLinearColor T(1.f, 1.f, 1.f, Alpha);
	DrawTex(Case, X, Y, Wd, Wd * 1.25f, T);
	// стрелки нарисованы в квадрате 512×512 вокруг оси; ось циферблата — 384/640 высоты корпуса
	const float HY = Y + Wd * 0.25f;
	DrawTexRot(Tex(TEXT("T_UI_WatchHandH")), X, HY, Wd, Wd, HourDeg, T);
	DrawTexRot(Tex(TEXT("T_UI_WatchHandM")), X, HY, Wd, Wd, MinDeg, T);
	DrawTexRot(Tex(TEXT("T_UI_WatchHandS")), X, HY, Wd, Wd, SecDeg, T);
	DrawTex(Tex(TEXT("T_UI_WatchGlass")), X, Y, Wd, Wd * 1.25f, T);
}


// телеграмма с фронта, сейсмограф, магазин бойца

void ATWHUD::DrawTelegram(float X, float Y, float TWd)
{
	UTexture2D* Form = Tex(TEXT("T_UI_Telegram"));
	if (!Form)
	{
		return;
	}
	static const TCHAR* Msgs[] = {
		TEXT("ШТОЛЬНЯ 4 ОБВАЛ ТЧК ЖИВЫХ НЕ СЛЫШНО ТЧК ПРОДОЛЖАЙТЕ ПРОХОДКУ"),
		TEXT("ГАЗ У ТРЕТЬЕЙ КРЕПИ ТЧК МАСОК НЕ ХВАТАЕТ ТЧК ЖДИТЕ"),
		TEXT("КОРОЛЬ В ОТПУСКЕ ТЧК КОМАНДУЕТЕ ВЫ ТЧК"),
		TEXT("ДЕКРЕТ КОРОЛЕВЫ ОГЛАШЁН ТЧК ОТСТУПЛЕНИЕ ЗАПРЕЩЕНО ТЧК"),
		TEXT("СНИЗУ СЛЫШЕН СТУК ТЧК ЭТО НЕ НАШИ ТЧК"),
		TEXT("ПОЧТА НЕ ПРИДЁТ ТЧК ПИШИТЕ ДОМОЙ ПОСЛЕ ВОЙНЫ ТЧК"),
		TEXT("КЕРОСИН НА ИСХОДЕ ТЧК ФОНАРИ БЕРЕЧЬ ТЧК"),
		TEXT("РОТА ПЕТРОВА НЕ ВЫШЛА НА СВЯЗЬ ТЧК ПРОВОД ПЕРЕБИТ ИЛИ ПЕРЕГРЫЗЕН"),
		TEXT("ПРИКАЗ ПРЕЖНИЙ ТЧК ДЕРЖАТЬСЯ ТЧК"),
		TEXT("ПРИСЛАТЬ МЕДИКОВ ЗПТ БИНТЫ И СВЕЧИ ТЧК КРЕСТОВ НЕ НАДО"),
		TEXT("В ЗАБОЕ ПОЮТ ТЧК СЛОВ НЕ РАЗОБРАТЬ ТЧК ПЕСНЯ НЕ НАША"),
		TEXT("ПОДКРЕПЛЕНИЕ ВЫШЛО ТЧК ПОЕЗД ГУДИТ НО НЕ ПРИХОДИТ ТЧК"),
	};
	const int32 N = UE_ARRAY_COUNT(Msgs);
	const double Now = FPlatformTime::Seconds();
	const float CPS = 15.f, Hold = 7.f, Fade = 0.7f;
	if (TeleIdx < 0)
	{
		TeleIdx = FMath::RandRange(0, N - 1);
		TeleStart = Now + 0.8;
	}
	FString Msg = Msgs[TeleIdx];
	double Age = Now - TeleStart;
	if (Age > Msg.Len() / CPS + Hold + Fade)
	{
		TeleIdx = (TeleIdx + 1 + FMath::RandRange(0, N - 2)) % N;
		TeleStart = Now + 0.6;
		Msg = Msgs[TeleIdx];
		Age = Now - TeleStart;
	}
	const float TypeEnd = Msg.Len() / CPS;
	const float TA = Age > TypeEnd + Hold ? FMath::Clamp(1.f - static_cast<float>(Age - TypeEnd - Hold) / Fade, 0.f, 1.f) : 1.f;
	const float TH = TWd * 420.f / 660.f, K = TWd / 660.f;
	auto PX = [&](float V) { return X + (10.f + V) * K; };
	auto PY = [&](float V) { return Y + (10.f + V) * K; };
	DrawTex(Form, X, Y, TWd, TH);
	const float FS = K / U;   // масштаб шрифта относительно базового
	// графы бланка — синими чернилами
	const FLinearColor Blue(0.012f, 0.02f, 0.06f, 0.92f * TA), Ink(0.018f, 0.014f, 0.011f, TA);
	// С107: щелчки аппарата, пока печатается
	{
		const int32 TypedNow = FMath::Clamp(FMath::FloorToInt(static_cast<float>(Age) * CPS), 0, Msg.Len());
		if (TypedNow < TeleTyped)
		{
			TeleTyped = 0;
		}
		if (TypedNow > TeleTyped)
		{
			TeleTick(0.1f, Msg[TypedNow - 1] == TEXT(' '));
			if (TypedNow == Msg.Len())
			{
				UiSound(TEXT("S_TypeBell"), 1, 0.08f);   // депеша допечатана — звонок каретки
			}
			TeleTyped = TypedNow;
		}
	}
	const FDateTime Clock = FDateTime::Now();
	int32 Words = 1;
	for (TCHAR C : Msg) { if (C == TEXT(' ')) { ++Words; } }
	DrawTextF(TEXT("Гл. шахта"), PX(104), PY(94), EFont::Title, 14.f * FS, Blue, 0, false);
	DrawTextF(FString::Printf(TEXT("%d"), 40 + TeleIdx * 7), PX(322), PY(94), EFont::Title, 14.f * FS, Blue, 0, false);
	DrawTextF(FString::Printf(TEXT("%d"), Words), PX(424), PY(94), EFont::Title, 14.f * FS, Blue, 0, false);
	DrawTextF(FString::Printf(TEXT("%02d ч %02d м"), Clock.GetHour(), FMath::Max(0, Clock.GetMinute() - 3)), PX(522), PY(94), EFont::Title, 13.f * FS, Blue, 0, false);
	DrawTextF(TEXT("Командиру роты"), PX(92), PY(124), EFont::Title, 14.f * FS, Blue, 0, false);
	DrawTextF(FString::Printf(TEXT("%02d ч %02d м"), Clock.GetHour(), Clock.GetMinute()), PX(528), PY(124), EFont::Title, 13.f * FS, Blue, 0, false);
	// текст — на наклеенных полосках ленты, печатается буква за буквой
	TArray<FString> Lines;
	{
		TArray<FString> W;
		Msg.ParseIntoArray(W, TEXT(" "));
		FString Cur;
		for (const FString& Wd : W)
		{
			if (Cur.Len() + 1 + Wd.Len() > 26 && !Cur.IsEmpty())
			{
				Lines.Add(Cur);
				Cur.Reset();
			}
			Cur += Cur.IsEmpty() ? Wd : TEXT(" ") + Wd;
		}
		if (!Cur.IsEmpty())
		{
			Lines.Add(Cur);
		}
	}
	int32 Left = FMath::Max(0, FMath::FloorToInt(static_cast<float>(Age) * CPS));
	UTexture2D* Tape = Tex(TEXT("T_UI_Tape"));
	const float LineH = 38.f * K, TapeH = 30.f * K;
	for (int32 i = 0; i < Lines.Num() && Left > 0; ++i)
	{
		const int32 Vis = FMath::Min(Left, Lines[i].Len());
		Left -= Lines[i].Len() + 1;
		const FString Part = Lines[i].Left(Vis);
		const FVector2D TS = TextSizeF(Part, EFont::Label, 17.f * FS);
		const float LX = PX(56 + i * 5), LY = PY(176) + i * LineH;
		if (Tape)
		{
			DrawTex(Tape, LX - 8.f * K, LY - 3.f * K, TS.X + 18.f * K, TapeH, FLinearColor(1.f, 1.f, 1.f, TA));
		}
		DrawTextF(Part, LX, LY, EFont::Label, 17.f * FS, Ink, 0, false);
		if (Vis < Lines[i].Len() && FMath::Frac(static_cast<float>(Now) * 3.f) < 0.6f)
		{
			DrawRect(Ink, LX + TS.X + 2.f * K, LY + 4.f * K, 8.f * K, 16.f * K);   // каретка
		}
	}
}

void ATWHUD::DrawSeismograph(float X, float Y, float SW, float SH, float Danger)
{
	UTexture2D* Paper = Tex(TEXT("T_UI_SeismoPaper"));
	if (!Paper)
	{
		return;
	}
	const float T = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.f;
	const float Speed = 0.10f + 0.12f * Danger;
	// бумажная лента ползёт влево (текстура повторяется)
	DrawTexture(Paper, X, Y, SW, SH, T * Speed, 0.f, (SW / SH) * 0.25f, 1.f, FLinearColor(1.f, 1.f, 1.f, 1.f), BLEND_Translucent);
	// запись: тихий фон, чем ближе волна — тем размашистее; в последние секунды — толчки
	const float D2 = Danger * Danger;
	const float Amp = SH * (0.05f + 0.40f * D2);
	auto Hash = [](float V) { return FMath::Frac(FMath::Sin(V * 12.9898f) * 43758.5453f) * 2.f - 1.f; };
	const int32 NP = 46;
	const float Rate = 22.f;
	FVector2D Prev = FVector2D::ZeroVector;
	for (int32 k = 0; k <= NP; ++k)
	{
		const float Ts = T * Rate - (NP - k) * 0.9f;
		const float Base = 0.55f * FMath::Sin(Ts * 1.7f) + 0.45f * Hash(FMath::FloorToFloat(Ts));
		float Spike = 0.f;
		if (Danger > 0.85f && Hash(FMath::FloorToFloat(Ts * 0.25f) + 7.f) > 0.55f)
		{
			Spike = Hash(FMath::FloorToFloat(Ts) + 3.f) * 1.6f;
		}
		const float V = FMath::Clamp(Base + Spike, -2.2f, 2.2f);
		const FVector2D P(X + SW * k / NP, FMath::Clamp(Y + SH * 0.5f + V * Amp, Y + 1.f, Y + SH - 1.f));
		if (k > 0)
		{
			DrawLine(Prev.X, Prev.Y, P.X, P.Y, FLinearColor(0.05f, 0.03f, 0.08f, 0.9f), FMath::Max(1.f, 1.1f * U));
		}
		Prev = P;
	}
	// перо на латунном рычажке
	DrawLine(X + SW + 5.f * U, Y + SH * 0.18f, Prev.X, Prev.Y, FLinearColor(0.78f, 0.58f, 0.28f, 1.f), FMath::Max(1.f, 1.6f * U));
	DrawRect(FLinearColor(0.85f, 0.65f, 0.32f, 1.f), X + SW + 3.f * U, Y + SH * 0.18f - 2.f * U, 4.f * U, 4.f * U);
	DrawRect(FLinearColor(0.04f, 0.02f, 0.06f, 1.f), Prev.X - 1.5f * U, Prev.Y - 1.5f * U, 3.f * U, 3.f * U);
	// красная волна-предупреждение на ленте в последние секунды
	if (Danger > 0.88f)
	{
		const float P = 0.5f + 0.5f * FMath::Sin(T * 8.f);
		DrawRect(FLinearColor(0.6f, 0.05f, 0.02f, 0.18f * P), X, Y, SW, SH);
	}
	Panel(TEXT("T_UI_BarFrame"), X - 3.f * U, Y - 3.f * U, SW + 6.f * U, SH + 6.f * U, 5.f * U);
}

void ATWHUD::DrawMagazine(ATWUnit* Unit, float AX, float AY, float StepPx)
{
	if (!Unit)
	{
		return;
	}
	const ETWUnitClass C = Unit->GetUnitClass();
	const bool bShell = C == ETWUnitClass::Trapper;
	const bool bPistol = C == ETWUnitClass::Officer || C == ETWUnitClass::Shield;
	UTexture2D* RT = Tex(bShell ? TEXT("T_UI_RoundShell") : (bPistol ? TEXT("T_UI_RoundPistol") : TEXT("T_UI_RoundRifle")));
	if (!RT)
	{
		return;
	}
	const int32 Mag = Unit->GetMagSize();
	const int32 Shown = FMath::Min(Mag, 10);
	const int32 Ammo = FMath::Clamp(Unit->GetAmmo(), 0, Mag);
	const double Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	if (AmmoUnit.Get() != Unit)
	{
		AmmoUnit = Unit;
		AmmoLast = Ammo;
	}
	if (Ammo < AmmoLast)
	{
		AmmoEjectT = Now;
		EjectSlot = FMath::Clamp(AmmoLast - 1, 0, Shown - 1);
	}
	AmmoLast = Ammo;
	const float Step = StepPx, RH = FMath::Min(36.f * U, Step * 2.9f), RW = RH * 0.25f;   // текстуры патронов 24×96
	const bool bRel = Unit->IsReloading();
	const float Fill = bRel ? Ammo + (Mag - Ammo) * FMath::Clamp(Unit->GetReload01(), 0.f, 1.f) : static_cast<float>(Ammo);
	const int32 Full = FMath::FloorToInt(Fill);
	// гнёзда магазина
	Panel(TEXT("T_UI_Well"), AX - 5.f * U, AY + RH * 0.42f, Shown * Step + 7.f * U, RH * 0.58f + 5.f * U, 5.f * U);
	// С105: винтовка заряжается из обоймы — ещё не вдавленные патроны стоят в обойме над своими гнёздами,
	// очередной съезжает вниз; револьвер и ружьё — по одному патрону, проявляясь
	const bool bClip = bRel && !bShell && !bPistol;
	const float Raise = RH * 0.5f;
	for (int32 k = 0; k < Shown; ++k)
	{
		const float RX = AX + k * Step;
		if (k < Full)
		{
			DrawTex(RT, RX, AY, RW, RH);
			continue;
		}
		DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.55f), RX + RW * 0.2f, AY + RH * 0.62f, RW * 0.6f, RH * 0.3f);   // пустое гнездо
		if (k == Full && bRel)
		{
			// патрон вдавливается сверху вниз
			const float F = Fill - Full;
			DrawTex(RT, RX, AY - (1.f - F) * (bClip ? Raise : RH * 0.55f), RW, RH, FLinearColor(1.f, 1.f, 1.f, bClip ? 1.f : 0.35f + 0.65f * F));
		}
		else if (bClip)
		{
			DrawTex(RT, RX, AY - Raise, RW, RH, FLinearColor(0.85f, 0.85f, 0.85f, 1.f));
		}
	}
	// обойма держит невдавленные патроны за донца
	if (bClip && Full + 1 < Shown)
	{
		const float CX = AX + (Full + 1) * Step - 2.f * U;
		DrawTex(Tex(TEXT("T_UI_Clip")), CX, AY - Raise + RH - 4.f * U, AX + Shown * Step - CX, 5.f * U);
	}
	// выстрел: стреляная гильза вылетает вверх-вправо, кувыркаясь
	const float ET = static_cast<float>(Now - AmmoEjectT);
	if (ET >= 0.f && ET < 0.4f)
	{
		const float T = ET / 0.4f;
		DrawTexRot(RT, AX + EjectSlot * Step + T * 22.f * U, AY - T * 26.f * U + T * T * 18.f * U, RW, RH * 0.7f, T * 260.f, FLinearColor(1.f, 0.9f, 0.7f, 1.f - T));
	}
}


// телеграфная лента сообщений, механический счётчик, компас, жетоны павших


namespace
{
	// С108: FString::ToUpper не трогает кириллицу — свои заглавные (а–я, ё)
	FString TWUpper(const FString& In)
	{
		FString Out = In;
		for (TCHAR& C : Out.GetCharArray())
		{
			if (C >= 0x0430 && C <= 0x044F)
			{
				C = static_cast<TCHAR>(C - 0x20);
			}
			else if (C == 0x0451)
			{
				C = static_cast<TCHAR>(0x0401);
			}
			else
			{
				C = FChar::ToUpper(C);
			}
		}
		return Out;
	}
}

void ATWHUD::Draw3H(UTexture2D* T, float X, float Y, float W, float H, float TexMargin, float ScreenMargin, const FLinearColor& Tint)
{
	if (!T || W <= 1.f || H <= 1.f)
	{
		return;
	}
	const float TW = FMath::Max(1, T->GetSizeX());
	const float M = FMath::Min(ScreenMargin, W * 0.5f);
	const float MU = TexMargin / TW;
	DrawTexture(T, X, Y, M, H, 0.f, 0.f, MU, 1.f, Tint, BLEND_Translucent);
	DrawTexture(T, X + M, Y, W - 2.f * M, H, MU, 0.f, 1.f - 2.f * MU, 1.f, Tint, BLEND_Translucent);
	DrawTexture(T, X + W - M, Y, M, H, 1.f - MU, 0.f, MU, 1.f, Tint, BLEND_Translucent);
}

void ATWHUD::TeleTick(float Volume, bool bSpace)
{
	// С111: настоящая печатная машинка (записи BigSoundBank, CC0): удар литеры или пробел
	const double Now = FPlatformTime::Seconds();
	if (Now - LastTeleTick < 0.03)
	{
		return;
	}
	LastTeleTick = Now;
	UiSound(bSpace ? TEXT("S_TypeSpace") : TEXT("S_Type"), bSpace ? 2 : 8, Volume);
}

void ATWHUD::DrawNoticeTape(const FString& Notice, float NoticeTime, float CX, float Y)
{
	UTexture2D* T = Tex(TEXT("T_UI_NoticeTape"));
	const float Alpha = FMath::Clamp(NoticeTime, 0.f, 1.f);
	if (!T)
	{
		const float NW = TextSizeF(Notice, EFont::Title, 15.f).X;
		DrawTex(Tex(TEXT("T_UI_Rule")), CX - NW * 0.5f - 40.f * U, Y + 24.f * U, NW + 80.f * U, 12.f * U, FLinearColor(1.f, 1.f, 1.f, Alpha));
		DrawTextF(Notice, CX, Y, EFont::Title, 15.f, FLinearColor(1.f, 0.86f, 0.45f, Alpha), 1, true);
		return;
	}
	const double Now = FPlatformTime::Seconds();
	if (Notice != NoticeText)
	{
		NoticeText = Notice;
		NoticeStart = Now;
		NoticeTyped = 0;
	}
	// весть — телеграфом: заглавными, «ТЧК» и «ЗПТ»; подсказка «[Пробел — показать]» — отдельно, мелко
	FString Main = Notice, Hint;
	const int32 B = Notice.Find(TEXT("["));
	if (B != INDEX_NONE)
	{
		Main = Notice.Left(B).TrimEnd();
		Hint = Notice.Mid(B);
	}
	Main = TWUpper(Main);
	Main.ReplaceInline(TEXT("!"), TEXT(" ТЧК"));
	Main.ReplaceInline(TEXT("."), TEXT(" ТЧК"));
	Main.ReplaceInline(TEXT(","), TEXT(" ЗПТ"));
	Main.ReplaceInline(TEXT("…"), TEXT(""));
	while (Main.ReplaceInline(TEXT("  "), TEXT(" ")) > 0) {}
	Main.TrimStartAndEndInline();
	if (!Main.EndsWith(TEXT("ТЧК")))
	{
		Main += TEXT(" ТЧК");
	}
	const float Age = static_cast<float>(Now - NoticeStart);
	const int32 Typed = FMath::Clamp(FMath::FloorToInt(Age * 70.f), 0, Main.Len());
	if (Typed > NoticeTyped)
	{
		TeleTick(0.17f, Main[Typed - 1] == TEXT(' '));
		NoticeTyped = Typed;
	}
	const float Pt = 13.5f;
	const float FullW = TextSizeF(Main, EFont::Label, Pt).X;
	const FString Part = Main.Left(Typed);
	const float PartW = Typed > 0 ? TextSizeF(Part, EFont::Label, Pt).X : 0.f;
	const float H = 40.f * U, Pad = 22.f * U;
	const float X0 = CX - (FullW + 2.f * Pad) * 0.5f;
	const float Slide = (1.f - FMath::Clamp(Age / 0.12f, 0.f, 1.f)) * 10.f * U;
	const float TY = Y + Slide;
	// лента вылезает из аппарата по мере печати
	const float StripW = FMath::Max(48.f * U, PartW + 2.f * Pad);
	Draw3H(T, X0, TY, StripW, H, 28.f, 22.f * U, FLinearColor(1.f, 1.f, 1.f, Alpha));
	const FLinearColor Ink(0.018f, 0.014f, 0.011f, Alpha);
	const float TextY = TY + H * 23.f / 48.f - 9.f * U;
	DrawTextF(Part, X0 + Pad, TextY, EFont::Label, Pt, Ink, 0, false);
	if (Typed < Main.Len())
	{
		DrawRect(Ink, X0 + Pad + PartW + 2.f * U, TextY + 3.f * U, 6.f * U, 12.f * U);   // каретка
	}
	if (!Hint.IsEmpty() && Typed >= Main.Len())
	{
		DrawTextF(Hint, X0 + StripW + 8.f * U, TY + H * 23.f / 48.f - 6.f * U, EFont::Label, 8.5f, FLinearColor(Gold.R, Gold.G, Gold.B, Alpha), 0, true);
	}
}

void ATWHUD::DrawOdometer(float X, float Y, float CellW, float CellH, float Value, int32 Digits)
{
	// барабаны цифр: младший крутится сам, старший — только пока младшие проходят 9 -> 0
	UTexture2D* Dig = Tex(TEXT("T_UI_OdoDigits"));
	if (!Dig)
	{
		return;
	}
	UTexture2D* Shade = Tex(TEXT("T_UI_OdoShade"));
	Value = FMath::Max(0.f, Value);
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.92f), X - 1.5f * U, Y - 1.5f * U, Digits * CellW + 2.f * U, CellH + 3.f * U);
	float Pow = 1.f;
	for (int32 i = 0; i < Digits; ++i)
	{
		float P;
		if (i == 0)
		{
			P = FMath::Fmod(Value, 10.f);
		}
		else
		{
			const float Lower = FMath::Fmod(Value, Pow);
			const float Carry = FMath::Clamp(Lower - (Pow - 1.f), 0.f, 1.f);
			P = FMath::Fmod(FMath::FloorToFloat(Value / Pow), 10.f) + Carry;
		}
		const float DX = X + (Digits - 1 - i) * CellW;
		const float CW = CellW - 1.f * U;
		DrawTexture(Dig, DX, Y, CW, CellH, 0.f, P / 11.f, 1.f, 1.f / 11.f, FLinearColor(1.f, 0.97f, 0.9f, 1.f), BLEND_Translucent);
		if (Shade)
		{
			DrawTexture(Shade, DX, Y, CW, CellH, 0.f, 0.f, 1.f, 1.f, FLinearColor::White, BLEND_Translucent);
		}
		Pow *= 10.f;
	}
	// латунные риски над и под окошком
	DrawRect(FLinearColor(0.55f, 0.4f, 0.2f, 0.9f), X - 1.5f * U, Y - 1.5f * U, Digits * CellW + 2.f * U, 1.f * U);
	DrawRect(FLinearColor(0.3f, 0.2f, 0.1f, 0.9f), X - 1.5f * U, Y + CellH + 0.5f * U, Digits * CellW + 2.f * U, 1.f * U);
}

void ATWHUD::DrawCompass(APlayerController* PC, float CX, float CY, float D)
{
	UTexture2D* Card = Tex(TEXT("T_UI_CompassCard"));
	UTexture2D* Bezel = Tex(TEXT("T_UI_CompassBezel"));
	if (!Card || !Bezel)
	{
		return;
	}
	// «С» картушки смотрит туда, где на экране верх миникарты (+X мира); картушка догоняет с лёгким раскачиванием
	const float Yaw = PC && PC->PlayerCameraManager ? static_cast<float>(PC->PlayerCameraManager->GetCameraRotation().Yaw) : 0.f;
	const float Target = -Yaw;
	const float Dt = FMath::Min(0.05f, GetWorld()->GetDeltaSeconds());
	if (!bCompassInit)
	{
		CompassAngle = Target;
		CompassVel = 0.f;
		bCompassInit = true;
	}
	const float Diff = FMath::FindDeltaAngleDegrees(CompassAngle, Target);
	CompassVel += (Diff * 70.f - CompassVel * 7.5f) * Dt;
	CompassAngle = FMath::UnwindDegrees(CompassAngle + CompassVel * Dt);
	DrawTexRot(Card, CX - D * 0.5f, CY - D * 0.5f, D, D, CompassAngle);
	DrawTex(Bezel, CX - D * 0.5f, CY - D * 0.5f, D, D);
	const FBox2D R(FVector2D(CX - D * 0.5f, CY - D * 0.5f), FVector2D(CX + D * 0.5f, CY + D * 0.5f));
	Blockers.Add(R);
	HoverTip(R, TEXT("Компас"), TEXT("«С» показывает, где верх миникарты. Поворот камеры — Q / E."));
}

void ATWHUD::DrawDogTags(ATWGameMode* GM)
{
	// павшие бойцы: жетон опускается на шариковой цепочке из-под верхней панели (звякнув), висит,
	// потом цепочку дёргают — жетон чуть приседает и уезжает вверх под панель, соседи плавно сдвигаются на его место (С109)
	UTexture2D* Tag = Tex(TEXT("T_UI_DogTag"));
	if (!Tag || !GM)
	{
		return;
	}
	UTexture2D* Chain = Tex(TEXT("T_UI_BallChain"));
	const TArray<FTWFallen>& L = GM->GetFallen();
	const double Now = GetWorld()->GetTimeSeconds();
	const double Prev = (TagPrevNow > 0.0 && TagPrevNow <= Now) ? TagPrevNow : Now;
	TagPrevNow = Now;
	const float Life = 9.f, ExitDur = 0.85f, Land = 0.24f;
	const int32 MaxTags = 5;
	struct FTagView { int32 Idx; float Age; float Exit; };
	TArray<FTagView, TInlineAllocator<12>> Vis;
	// уход: по времени или когда пришёл шестой жетон (тогда старший уезжает сразу, без рывка соседей)
	TArray<double, TInlineAllocator<16>> ExitAt;
	for (int32 i = 0; i < L.Num(); ++i)
	{
		double E0 = L[i].Time + (Life - ExitDur);
		if (i + MaxTags < L.Num())
		{
			E0 = FMath::Min(E0, L[i + MaxTags].Time);
		}
		ExitAt.Add(E0);
	}
	// сколько места занимает жетон i в момент T (уезжая — уступает постепенно)
	auto SlotWeight = [&](int32 i, double T) -> float
	{
		if (T < L[i].Time || T >= ExitAt[i] + ExitDur)
		{
			return 0.f;
		}
		return T < ExitAt[i] ? 1.f : 1.f - FMath::SmoothStep(0.3f, 1.f, static_cast<float>((T - ExitAt[i]) / ExitDur));
	};
	for (int32 i = 0; i < L.Num(); ++i)
	{
		const double ES = ExitAt[i];
		if (Now < L[i].Time || Now >= ES + ExitDur)
		{
			continue;
		}
		FTagView V;
		V.Idx = i;
		V.Age = static_cast<float>(Now - L[i].Time);
		V.Exit = Now >= ES ? static_cast<float>((Now - ES) / ExitDur) : -1.f;
		Vis.Add(V);
		if (Prev < L[i].Time + 0.02 && Now >= L[i].Time + 0.02)
		{
			UiSound(TEXT("S_TagChain"), 1, 0.12f);          // цепочка разматывается
		}
		if (Prev < L[i].Time + Land && Now >= L[i].Time + Land)
		{
			UiSound(TEXT("S_TagClink"), 3, 0.2f);           // жетон звякнул, повиснув
		}
		if (Prev < ES && Now >= ES)
		{
			UiSound(TEXT("S_TagChain"), 1, 0.16f);          // цепочку выбирают
		}
	}
	if (Vis.Num() == 0)
	{
		return;
	}
	static const TCHAR* Roman[12] = { TEXT("I"), TEXT("II"), TEXT("III"), TEXT("IV"), TEXT("V"), TEXT("VI"), TEXT("VII"), TEXT("VIII"), TEXT("IX"), TEXT("X"), TEXT("XI"), TEXT("XII") };
	const FDateTime Today = FDateTime::Now();
	const FString Date = FString::Printf(TEXT("† %d.%s.1916"), Today.GetDay(), Roman[FMath::Clamp(Today.GetMonth() - 1, 0, 11)]);
	const float TagW = 84.f * U, TH = TagW * 112.f / 160.f, Gap = 8.f * U;
	const float Y0 = 52.f * U;
	const float X0 = GM->IsStory() ? Canvas->ClipX * 0.5f + 230.f * U : 314.f * U;
	for (const FTagView& V : Vis)
	{
		// место — по старшим жетонам; уезжающий замирает там, где стоял в начале ухода (уходящие вместе не наезжают друг на друга)
		const double TEval = V.Exit >= 0.f ? ExitAt[V.Idx] : Now;
		float Slot = 0.f;
		for (int32 i = 0; i < V.Idx; ++i)
		{
			Slot += SlotWeight(i, TEval);
		}
		const FTWFallen& F = L[V.Idx];
		const float Age = V.Age;
		const float ChainL = (14.f + 8.f * (V.Idx % 2)) * U;
		const float P = 1.f - FMath::Exp(-6.f * Age) * FMath::Cos(11.f * Age);
		float TopY = Y0 - TH + (TH * 0.82f + ChainL) * P;
		float Sway = FMath::Sin(Age * 3.1f + V.Idx) * 1.6f * U * FMath::Exp(-Age * 0.7f);
		if (V.Exit >= 0.f)
		{
			const float E = FMath::Clamp(V.Exit, 0.f, 1.f);
			const float Dip = 5.f * U;
			const float Hidden = Y0 - TH - 10.f * U;
			if (E < 0.16f)
			{
				TopY += Dip * FMath::Sin(E / 0.16f * PI * 0.5f);                    // присел перед рывком
			}
			else
			{
				const float K = (E - 0.16f) / 0.84f;
				TopY = FMath::Lerp(TopY + Dip, Hidden, FMath::Pow(K, 1.7f));       // уезжает вверх с разгоном
			}
			Sway += FMath::Sin(E * 24.f) * 1.4f * U * (1.f - E);
		}
		const float TX = X0 + Slot * (TagW + Gap) + Sway;
		const float HoleY = TopY + TH * 0.18f;
		const float CXc = TX + TagW * 0.49f;
		if (HoleY + TH < Y0 - 2.f * U)
		{
			continue;   // целиком под панелью
		}
		if (Chain && HoleY > Y0 - 6.f * U)
		{
			const float Lc = HoleY - (Y0 - 6.f * U);
			// цепочка «едет» вместе с жетоном: шарики не стоят на месте, когда её выбирают
			const float V0 = -Lc / (32.f * U);
			DrawTexture(Chain, CXc - 4.f * U, Y0 - 6.f * U, 8.f * U, Lc, 0.f, V0, 1.f, Lc / (32.f * U), FLinearColor::White, BLEND_Translucent);
		}
		DrawTex(Tag, TX, TopY, TagW, TH);
		// выбитые буквы: тёмная впадина и светлая кромка снизу
		const FString Name = TWUpper(F.Name.IsEmpty() ? FString(TW::ClassName(F.Class)) : F.Name);
		const FString Cls = F.Name.IsEmpty() ? FString() : TWUpper(FString(TW::ClassName(F.Class)));
		const FLinearColor Deep(0.015f, 0.015f, 0.016f, 0.92f), Edge(0.55f, 0.56f, 0.55f, 0.55f);
		auto Stamp = [&](const FString& S, float Yr, float Pt)
		{
			if (!S.IsEmpty())
			{
				DrawTextF(S, CXc, TopY + TH * Yr + 1.f, EFont::Label, Pt, Edge, 1, false);
				DrawTextF(S, CXc, TopY + TH * Yr, EFont::Label, Pt, Deep, 1, false);
			}
		};
		Stamp(Name, 0.27f, 8.5f);
		Stamp(Cls, 0.47f, 5.8f);
		Stamp(Date, Cls.IsEmpty() ? 0.50f : 0.60f, 5.8f);
	}
}

void ATWHUD::UiSound(const TCHAR* Base, int32 Variants, float Volume)
{
	// короткий звук интерфейса из /Game/TunnelWar/Audio (Base или Base_0..N-1); ассеты держим ссылкой, чтобы не выгрузились
	const int32 K = Variants > 1 ? FMath::RandRange(0, Variants - 1) : 0;
	const FString N = Variants > 1 ? FString::Printf(TEXT("%s_%d"), Base, K) : FString(Base);
	TObjectPtr<USoundBase>* Found = UiSounds.Find(N);
	USoundBase* S = Found ? Found->Get() : nullptr;
	if (!S && !UiSoundsMissing.Contains(N))
	{
		S = LoadObject<USoundBase>(nullptr, *FString::Printf(TEXT("/Game/TunnelWar/Audio/%s.%s"), *N, *N), nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (S)
		{
			UiSounds.Add(N, S);
		}
		else
		{
			UiSoundsMissing.Add(N);
		}
	}
	if (S)
	{
		UGameplayStatics::PlaySound2D(this, S, Volume * TWSettings::UiGain(), FMath::FRandRange(0.95f, 1.05f));
	}
}

void ATWHUD::DrawMGOrder(ATWGameMode* GM, ATWPlayerController* PC)
{
	// С111: приказ «за пулемёт» — как в «В тылу врага»: значок у курсора над пулемётом, кольцо вокруг,
	// а пока стрелок идёт — пульсирующий значок над пулемётом и пунктир от бойца к нему
	if (bFullscreenUI || !PC || !GM)
	{
		return;
	}
	UTexture2D* Ico = Tex(TEXT("I_MG"));
	const float Tm = GetWorld()->GetRealTimeSeconds();
	const FLinearColor Gold2(1.f, 0.82f, 0.4f, 1.f);
	for (TActorIterator<ATWMachineGun> It(GetWorld()); It; ++It)
	{
		ATWUnit* G = It->GetGunner();
		if (!G || G->IsSeatedAtGun() || G->GetGunPost() != *It || (It->GetFaction() != PC->PlayerFaction && !GM->IsSandbox()))
		{
			continue;
		}
		FVector2D S, A2, B2;
		if (Ico && PC->ProjectWorldLocationToScreen(It->GetActorLocation() + FVector(0, 0, 95), S))
		{
			const float P = 0.5f + 0.5f * FMath::Sin(Tm * 6.f);
			const float Sz = (26.f + 5.f * P) * U;
			DrawTex(Ico, S.X - Sz * 0.5f, S.Y - Sz * 0.5f, Sz, Sz, FLinearColor(Gold2.R, Gold2.G, Gold2.B, 0.7f + 0.3f * P));
		}
		if (PC->ProjectWorldLocationToScreen(G->GetActorLocation() + FVector(0, 0, 15), A2) && PC->ProjectWorldLocationToScreen(It->GetActorLocation() + FVector(0, 0, 15), B2))
		{
			const int32 N = FMath::Clamp(FMath::RoundToInt(FVector2D::Distance(A2, B2) / (9.f * U)), 2, 80);
			const float Run = FMath::Fmod(Tm * 2.f, 1.f);   // штрихи бегут к пулемёту
			for (int32 k = 0; k < N; k += 2)
			{
				const float T0 = FMath::Clamp((k + Run) / N, 0.f, 1.f), T1 = FMath::Clamp((k + 1 + Run) / N, 0.f, 1.f);
				const FVector2D P0 = FMath::Lerp(A2, B2, T0), P1 = FMath::Lerp(A2, B2, T1);
				DrawLine(P0.X, P0.Y, P1.X, P1.Y, FLinearColor(Gold2.R, Gold2.G, Gold2.B, 0.7f), FMath::Max(1.f, 1.6f * U));
			}
		}
	}
	if (PC->GetTargetMode() != ATWPlayerController::ETargetMode::None || Mouse.X < 0.f || IsOverUI(Mouse))
	{
		return;
	}
	// пулемёт под курсором HUD (тот же поиск, что у ПКМ; курсор HUD — ещё и подставной для снимков)
	ATWMachineGun* MG = nullptr;
	{
		FVector O, Dir;
		if (PC->DeprojectScreenPositionToWorld(Mouse.X, Mouse.Y, O, Dir) && Dir.Z < -0.05f)
		{
			float BestD = 110.f * 110.f;
			for (TActorIterator<ATWMachineGun> It(GetWorld()); It; ++It)
			{
				const FVector Fl = O + Dir * ((It->GetActorLocation().Z - O.Z) / Dir.Z);
				const float D = FVector::DistSquared2D(It->GetActorLocation(), Fl);
				if (D < BestD)
				{
					BestD = D;
					MG = *It;
				}
			}
		}
	}
	ATWUnit* Who = MG ? PC->PickGunnerFor(MG) : nullptr;
	if (!MG || !Who)
	{
		return;
	}
	// кольцо пунктиром на полу вокруг пулемёта, медленно вращается
	const FVector C = MG->GetActorLocation() + FVector(0, 0, 4);
	FVector2D Prev = FVector2D::ZeroVector;
	bool bPrev = false;
	for (int32 k = 0; k <= 28; ++k)
	{
		const float A = k * 2.f * PI / 28.f + Tm * 0.7f;
		FVector2D Sk;
		const bool bOk = PC->ProjectWorldLocationToScreen(C + FVector(FMath::Cos(A) * 90.f, FMath::Sin(A) * 90.f, 0.f), Sk);
		if (bOk && bPrev && (k % 2) == 0)
		{
			DrawLine(Prev.X, Prev.Y, Sk.X, Sk.Y, Gold2, FMath::Max(1.f, 2.f * U));
		}
		Prev = Sk;
		bPrev = bOk;
	}
	// значок у курсора на клочке бумаги
	const FString Lbl = MG->GetGunner() == Who ? FString(TEXT("Уже за пулемётом")) : FString(TEXT("ПКМ — за пулемёт"));
	const float Sz = 28.f * U;
	const float X = Mouse.X + 18.f * U, Y = Mouse.Y + 16.f * U;
	const float LW = TextSizeF(Lbl, EFont::Label, 10.f).X;
	const FLinearColor Ink(0.03f, 0.024f, 0.018f, 1.f);
	if (!Panel(TEXT("T_UI_TipPaper"), X - 5.f * U, Y - 5.f * U, Sz + LW + 26.f * U, Sz + 12.f * U, 10.f * U))
	{
		DrawRect(FLinearColor(0.05f, 0.04f, 0.04f, 0.9f), X - 5.f * U, Y - 5.f * U, Sz + LW + 22.f * U, Sz + 10.f * U);
	}
	if (Ico)
	{
		DrawTex(Ico, X, Y, Sz, Sz, Ink);
	}
	DrawTextF(Lbl, X + Sz + 7.f * U, Y + Sz * 0.5f - 8.f * U, EFont::Label, 10.f, Ink, 0, false);
}

void ATWHUD::DrawFrame(float X, float Y, float W, float H, const FLinearColor& Color, float T)
{
	DrawRect(Color, X, Y, W, T);
	DrawRect(Color, X, Y + H - T, W, T);
	DrawRect(Color, X, Y, T, H);
	DrawRect(Color, X + W - T, Y, T, H);
}

void ATWHUD::DrawSlot(UTexture2D* Content, float X, float Y, float S, bool bHover, bool bEnabled, bool bSelected)
{
	UTexture2D* BG = Tex(TEXT("T_UI_SlotBG2"));
	DrawTex(BG ? BG : Tex(TEXT("T_UI_SlotBG")), X, Y, S, S);
	if (Content)
	{
		const float P = S * 0.09f;
		DrawTex(Content, X + P, Y + P, S - 2.f * P, S - 2.f * P, bEnabled ? FLinearColor::White : FLinearColor(0.32f, 0.32f, 0.32f, 1.f));
	}
	if (!bEnabled)
	{
		DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.45f), X, Y, S, S);
	}
	const TCHAR* FrameName = bSelected ? TEXT("T_UI_FrameSel") : (bHover && bEnabled ? TEXT("T_UI_FrameHover") : TEXT("T_UI_Frame"));
	if (Panel(FrameName, X, Y, S, S, FMath::Clamp(S * 0.2f, 7.f, 20.f * U)))
	{
		return;
	}
	UTexture2D* Frame = Tex(bSelected ? TEXT("T_UI_SlotSel") : (bHover && bEnabled ? TEXT("T_UI_SlotHover") : TEXT("T_UI_Slot")));
	if (Frame)
	{
		DrawTex(Frame, X, Y, S, S);
	}
	else
	{
		DrawFrame(X, Y, S, S, bHover ? Gold : FLinearColor(0.45f, 0.36f, 0.22f), 2.f);
	}
}

namespace
{
	// Чёткий текст: Roboto движка (runtime-кэш Slate) растеризуется сразу в нужном размере,
	// а не растягивается из мелкого — буквы не «мылятся» на крупных надписях и высоком разрешении.
	// как рисовать текст.
	// 0 — простой: шрифт движка через AHUD::DrawText (работает всегда);
	// 1 — книжный: свои шрифты (Old Standard / PT Sans) из ассетов FontFace (/Game/TunnelWar/UI/Fonts) в UFont с runtime-кэшем;
	// 2 — свои TTF прямо по пути (как в С62; в UE 5.8 текст не появлялся); 3 — Roboto движка через FSlateFontInfo.
	// Порядок выбора: -twfont=N в командной строке > выбор игрока в настройках (ini FontMode) > <проект>/Fonts/font_mode.txt
	// (его пишет установщик по снимку экрана: если книжный шрифт виден) > 0.
	int32 GTWFontMode = -1;
	UFont* GTWFonts[5] = { nullptr, nullptr, nullptr, nullptr, nullptr };
	bool GTWFontsTried[5] = { false, false, false, false, false };

	int32 TWFontModeNow()
	{
		if (GTWFontMode < 0)
		{
			int32 M = 0;
			FString Txt;
			if (FFileHelper::LoadFileToString(Txt, *(FPaths::ProjectDir() / TEXT("Fonts") / TEXT("font_mode.txt"))))
			{
				M = FCString::Atoi(*Txt.TrimStartAndEnd());
			}
			int32 Ini = -1;
			if (GConfig && GConfig->GetInt(TEXT("TunnelWar"), TEXT("FontMode"), Ini, GGameUserSettingsIni) && Ini >= 0)
			{
				M = Ini;
			}
			FParse::Value(FCommandLine::Get(), TEXT("twfont="), M);
			GTWFontMode = FMath::Clamp(M, 0, 3);
		}
		return GTWFontMode;
	}

	/** В UE 5.8 одного пути к TTF для отрисовки недостаточно.
	 * Если FontFace не импортирован, читаем файл из Fonts и создаём шрифт в памяти
	 * Так загрузка не зависит от фабрики импорта, которой нужен Slate */
	UFont* TWAssetFont(int32 I)
	{
		static const TCHAR* Faces[5] = { TEXT("FF_OldStandard_Bold"), TEXT("FF_OldStandard_Regular"), TEXT("FF_PTSansNarrow_Bold"), TEXT("FF_PTSans_Regular"), TEXT("FF_MarckScript") };
		static const TCHAR* Files[5] = { TEXT("OldStandard-Bold.ttf"), TEXT("OldStandard-Regular.ttf"), TEXT("PTSansNarrow-Bold.ttf"), TEXT("PTSans-Regular.ttf"), TEXT("MarckScript-Regular.ttf") };
		I = FMath::Clamp(I, 0, 4);
		if (I == 4 && !GTWFontsTried[4])
		{
			// рукописного шрифта может не быть — тогда блокнот пишется наклонным «старым» шрифтом
			const FString HandFile = FPaths::ProjectDir() / TEXT("Fonts") / Files[4];
			if (!FPaths::FileExists(HandFile))
			{
				GTWFontsTried[4] = true;
				GTWFonts[4] = TWAssetFont(1);
				return GTWFonts[4];
			}
		}
		if (!GTWFontsTried[I])
		{
			GTWFontsTried[I] = true;
			const FString Path = FString::Printf(TEXT("/Game/TunnelWar/UI/Fonts/%s.%s"), Faces[I], Faces[I]);
			UFontFace* Face = LoadObject<UFontFace>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
			if (!Face)
			{
				const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Fonts") / Files[I]);
				TArray<uint8> Bytes;
				if (FFileHelper::LoadFileToArray(Bytes, *File) && Bytes.Num() > 1024)
				{
					Face = NewObject<UFontFace>(GetTransientPackage(), NAME_None, RF_Transient);
					Face->InitializeFromBulkData(File, EFontHinting::Default, Bytes.GetData(), Bytes.Num());
					Face->LoadingPolicy = EFontLoadingPolicy::Inline;
					Face->AddToRoot();
				}
			}
			if (Face)
			{
				UFont* F = NewObject<UFont>(GetTransientPackage(), NAME_None, RF_Transient);
				F->FontCacheType = EFontCacheType::Runtime;
				F->LegacyFontSize = 12;
				FTypefaceEntry& E = F->GetMutableInternalCompositeFont().DefaultTypeface.Fonts.AddDefaulted_GetRef();   // С115: прямой доступ к CompositeFont устарел
				E.Name = FName(TEXT("Regular"));
				E.Font = FFontData(Face);
				F->AddToRoot();   // живёт до конца игры
				GTWFonts[I] = F;
				UE_LOG(LogTemp, Display, TEXT("TWFONT: %s готов"), Files[I]);
			}
			else
			{
				UE_LOG(LogTemp, Warning, TEXT("TWFONT: нет ни ассета %s, ни файла %s — текст шрифтом движка"), *Path, Files[I]);
			}
		}
		return GTWFonts[I];
	}

	bool TWCrispFont(float Mul, bool bBold, FSlateFontInfo& Out)
	{
		if (TWFontModeNow() != 3)
		{
			return false;
		}
		const UFont* F = GEngine ? GEngine->GetMediumFont() : nullptr;
		if (!F || F->FontCacheType != EFontCacheType::Runtime || !FSlateApplication::IsInitialized())
		{
			return false;
		}
		Out = F->GetLegacySlateFontInfo();
		Out.Size = FMath::Max(4.f, static_cast<float>(Out.Size) * Mul);
		if (bBold)
		{
			Out.TypefaceFontName = FName(TEXT("Bold"));
		}
		return true;
	}

	float TWCrispWidth(const FString& Text, const FSlateFontInfo& Info)
	{
		return static_cast<float>(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Text, Info, 1.f).X);
	}

	void TWCrispDraw(UCanvas* C, const FString& Text, float X, float Y, const FLinearColor& Color, const FSlateFontInfo& Info)
	{
		FCanvasTextItem Item(FVector2D(X, Y), FText::FromString(Text), Info, Color);
		Item.Scale = FVector2D(1.f, 1.f);
		C->DrawItem(Item);
	}
}

void ATWHUD::DrawLabel(const FString& Text, float X, float Y, const FLinearColor& Color, float Scale, bool bCenter, bool bShadow)
{
	// обычный текст — PT Sans (если есть), кегль как у прежнего Roboto
	UFont* Font = GEngine ? GEngine->GetMediumFont() : nullptr;
	const float Base = Font ? FMath::Max(6.f, static_cast<float>(Font->GetLegacySlateFontInfo().Size)) : 12.f;
	FSlateFontInfo Info;
	if (Canvas && FontInfo(EFont::Body, Base * Scale, Info))
	{
		DrawTextF(Text, X, Y, EFont::Body, Base * Scale, Color, bCenter ? 1 : 0, bShadow);
		return;
	}
	const float S = Scale * U;
	if (bCenter)
	{
		float W = 0.f, H = 0.f;
		GetTextSize(Text, W, H, Font, S);
		X -= W * 0.5f;
	}
	if (bShadow)
	{
		DrawText(Text, Shadow, X + 1.5f * U, Y + 1.5f * U, Font, S);
	}
	DrawText(Text, Color, X, Y, Font, S);
}

bool ATWHUD::FontInfo(EFont F, float Pt, FSlateFontInfo& Out) const
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}
	const int32 Mode = TWFontModeNow();
	if (Mode == 0)
	{
		return false;   // простой текст: AHUD::DrawText
	}
	if (Mode == 1)
	{
		if (UFont* Own = TWAssetFont(static_cast<int32>(F)))
		{
			Out = FSlateFontInfo(Own, FMath::Max(4.f, Pt * U));
			return true;
		}
		return false;
	}
	// С115: режим 2 (свой .ttf по пути) убран — в UE 5.8 он рисовал пустоту, а конструктор FSlateFontInfo(путь) устарел;
	// режимы 2 и 3 — Roboto движка
	const float Size = FMath::Max(4.f, Pt * U);
	// запасной путь — Roboto движка (жирный для заголовков и подписей)
	const UFont* Medium = GEngine ? GEngine->GetMediumFont() : nullptr;
	if (!Medium || Medium->FontCacheType != EFontCacheType::Runtime)
	{
		return false;
	}
	Out = Medium->GetLegacySlateFontInfo();
	Out.Size = Size;
	if (F == EFont::Title || F == EFont::Label)
	{
		Out.TypefaceFontName = FName(TEXT("Bold"));
	}
	return true;
}

FVector2D ATWHUD::TextSizeF(const FString& Text, EFont F, float Pt) const
{
	FSlateFontInfo Info;
	if (!FontInfo(F, Pt, Info))
	{
		float TW0 = 0.f, TH0 = 0.f;
		GetTextSize(Text, TW0, TH0, GEngine ? GEngine->GetMediumFont() : nullptr, Pt / 12.f * U);
		return FVector2D(TW0, TH0);
	}
	return FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Text, Info, 1.f);
}

float ATWHUD::DrawTextF(const FString& Text, float X, float Y, EFont F, float Pt, const FLinearColor& Color, int32 Align, bool bShadow)
{
	FSlateFontInfo Info;
	if (!Canvas || !FontInfo(F, Pt, Info))
	{
		UFont* MF = GEngine ? GEngine->GetMediumFont() : nullptr;
		const float S = Pt / 12.f * U;
		float TW0 = 0.f, TH0 = 0.f;
		GetTextSize(Text, TW0, TH0, MF, S);
		if (Align == 1)
		{
			X -= TW0 * 0.5f;
		}
		else if (Align == 2)
		{
			X -= TW0;
		}
		if (bShadow)
		{
			DrawText(Text, FLinearColor(0.f, 0.f, 0.f, 0.85f * Color.A), X + 1.5f * U, Y + 1.5f * U, MF, S);
		}
		DrawText(Text, Color, X, Y, MF, S);
		return TW0;
	}
	const float W = TWCrispWidth(Text, Info);
	if (Align == 1)
	{
		X -= W * 0.5f;
	}
	else if (Align == 2)
	{
		X -= W;
	}
	X = FMath::RoundToFloat(X);
	Y = FMath::RoundToFloat(Y);
	if (bShadow)
	{
		const float Off = FMath::Max(1.f, FMath::RoundToFloat(1.5f * U));
		TWCrispDraw(Canvas, Text, X + Off, Y + Off, FLinearColor(0.f, 0.f, 0.f, 0.85f * Color.A), Info);
	}
	TWCrispDraw(Canvas, Text, X, Y, Color, Info);
	return W;
}

void ATWHUD::Draw9(UTexture2D* T, float X, float Y, float W, float H, float TexMargin, float ScreenMargin, const FLinearColor& Tint)
{
	if (!T || W <= 1.f || H <= 1.f)
	{
		return;
	}
	const float TW = FMath::Max(1, T->GetSizeX()), TH = FMath::Max(1, T->GetSizeY());
	const float M = FMath::Min(ScreenMargin, FMath::Min(W, H) * 0.5f);
	const float MU = TexMargin / TW, MV = TexMargin / TH;
	const float Xs[4] = { X, X + M, X + W - M, X + W };
	const float Ys[4] = { Y, Y + M, Y + H - M, Y + H };
	const float Us[4] = { 0.f, MU, 1.f - MU, 1.f };
	const float Vs[4] = { 0.f, MV, 1.f - MV, 1.f };
	for (int32 j = 0; j < 3; ++j)
	{
		for (int32 i = 0; i < 3; ++i)
		{
			const float PW = Xs[i + 1] - Xs[i], PH = Ys[j + 1] - Ys[j];
			if (PW > 0.01f && PH > 0.01f)
			{
				DrawTexture(T, Xs[i], Ys[j], PW, PH, Us[i], Vs[j], Us[i + 1] - Us[i], Vs[j + 1] - Vs[j], Tint, BLEND_Translucent);
			}
		}
	}
}

bool ATWHUD::Panel(const TCHAR* Name, float X, float Y, float W, float H, float ScreenMargin, const FLinearColor& Tint)
{
	UTexture2D* T = Tex(Name);
	if (!T)
	{
		return false;
	}
	// поля текстур — как в s62/ui2.py (MARGINS)
	struct FMarginDef { const TCHAR* N; float M; };
	static const FMarginDef Margins[] = {
		{ TEXT("T_UI_Plate"), 34.f }, { TEXT("T_UI_Well"), 20.f }, { TEXT("T_UI_Btn"), 22.f }, { TEXT("T_UI_BtnHover"), 22.f },
		{ TEXT("T_UI_BtnDown"), 22.f }, { TEXT("T_UI_Tip"), 16.f }, { TEXT("T_UI_Paper"), 70.f }, { TEXT("T_UI_Frame"), 26.f },
		{ TEXT("T_UI_FrameHover"), 26.f }, { TEXT("T_UI_FrameSel"), 26.f }, { TEXT("T_UI_BarFrame"), 12.f },
		// s101/ui_s101.py
		{ TEXT("T_UI_Rail"), 18.f }, { TEXT("T_UI_Seg"), 12.f }, { TEXT("T_UI_SegHover"), 12.f }, { TEXT("T_UI_SegOn"), 12.f }, { TEXT("T_UI_Tube"), 14.f },
		// s107/ui_s107.py
		{ TEXT("T_UI_TipPaper"), 24.f } };
	float M = 16.f;
	for (const FMarginDef& D : Margins)
	{
		if (FCString::Strcmp(D.N, Name) == 0)
		{
			M = D.M;
			break;
		}
	}
	Draw9(T, X, Y, W, H, M, ScreenMargin, Tint);
	return true;
}

UTexture2D* ATWHUD::Emblem(ETWFaction F)
{
	return Tex(F == ETWFaction::KingsLeave ? TEXT("T_UI_EmblemKL") : (F == ETWFaction::QueensDecree ? TEXT("T_UI_EmblemQD") : TEXT("T_UI_EmblemInf")));
}

void ATWHUD::DrawWindow(float X, float Y, float W, float H, const FString& Title)
{
	if (!Panel(TEXT("T_UI_Plate"), X, Y, W, H, 18.f * U))
	{
		DrawRect(FLinearColor(0.08f, 0.07f, 0.06f, 0.97f), X, Y, W, H);
		DrawFrame(X, Y, W, H, FLinearColor(0.45f, 0.35f, 0.2f), 2.f);
	}
	DrawTextF(Title, X + W * 0.5f, Y + 16.f * U, EFont::Title, 22.f, Gold, 1, true);
	const float RW = FMath::Min(W - 60.f * U, 360.f * U);
	DrawTex(Tex(TEXT("T_UI_Rule")), X + (W - RW) * 0.5f, Y + 52.f * U, RW, 14.f * U);
}

void ATWHUD::SmallButton(const FString& Text, const FBox2D& R, int32 Action, int32 Param)
{
	const bool bHover = IsHover(R);
	const FVector2D Sz = R.GetSize();
	if (!Panel(bHover ? TEXT("T_UI_BtnHover") : TEXT("T_UI_Btn"), R.Min.X, R.Min.Y, Sz.X, Sz.Y, 7.f * U))
	{
		DrawRect(bHover ? FLinearColor(0.55f, 0.42f, 0.2f, 0.9f) : FLinearColor(0.25f, 0.2f, 0.14f, 0.9f), R.Min.X, R.Min.Y, Sz.X, Sz.Y);
	}
	const FVector2D TS = TextSizeF(Text, EFont::Title, 15.f);
	DrawTextF(Text, R.Min.X + Sz.X * 0.5f, R.Min.Y + (Sz.Y - TS.Y) * 0.5f, EFont::Title, 15.f, bHover ? FLinearColor(1.f, 0.92f, 0.7f) : Parchment, 1, true);
	AddButton(R, Action, Param, true);
}

void ATWHUD::AddButton(const FBox2D& R, int32 Action, int32 Param, bool bEnabled)
{
	if (DrawLayer != ButtonLayer)
	{
		return;   // под открытым окном
	}
	FTWHudButton B;
	B.Rect = R; B.Action = Action; B.Param = Param; B.bEnabled = bEnabled;
	Buttons.Add(B);
}


// Мир: трассеры, полоски здоровья, маркеры точек, рамка выделения


void ATWHUD::DrawTracers(ATWGameMode* GM, APlayerController* PC)
{
	const ATWDigGrid* Grid = Grid0.Get();
	for (const FTWTracer& T : GM->GetTracers())
	{
		// короткий штрих ~1.4 м летит от ствола к цели (как в «В тылу врага»)
		const float P = 1.f - T.TimeLeft / FMath::Max(0.01f, T.Duration);
		const float Streak = FMath::Min(1.f, 110.f / FMath::Max(1.f, FVector::Dist(T.Start, T.End)));
		const FVector Head = FMath::Lerp(T.Start, T.End, FMath::Clamp(P + Streak * 0.5f, 0.f, 1.f));
		const FVector Tail = FMath::Lerp(T.Start, T.End, FMath::Clamp(P - Streak * 0.5f, 0.f, 1.f));
		if (Grid && !GM->IsCellVisibleToPlayer(Grid->WorldToCell(Head)) && !GM->IsCellVisibleToPlayer(Grid->WorldToCell(T.Start)))
		{
			continue;
		}
		FVector2D A, B;
		if (PC->ProjectWorldLocationToScreen(Tail, A) && PC->ProjectWorldLocationToScreen(Head, B))
		{
			// тоньше и спокойнее — узкое свечение и тонкая сердцевина
			DrawLine(A.X, A.Y, B.X, B.Y, FLinearColor(T.Color.R, T.Color.G * 0.85f, T.Color.B * 0.6f, 0.16f), 2.4f * U);
			DrawLine(A.X, A.Y, B.X, B.Y, FLinearColor(1.f, 0.94f, 0.8f, 0.8f), 0.9f * U);
		}
	}
}

void ATWHUD::DrawEffects(ATWGameMode* GM, APlayerController* PC)
{
	const ATWDigGrid* Grid = Grid0.Get();
	const FVector CamRight = PC->PlayerCameraManager ? PC->PlayerCameraManager->GetCameraRotation().Quaternion().GetRightVector() : FVector::RightVector;
	// два прохода: сначала дым/пыль/кровь, поверх — аддитивные вспышки (иначе дым гасит огонь взрыва)
	for (int32 Pass = 0; Pass < 2; ++Pass)
	for (const FTWEffect& E : GM->GetEffects())
	{
		const bool bAdditive = E.Type == ETWFx::Flash || E.Type == ETWFx::Explosion;
		if (bAdditive != (Pass == 1))
		{
			continue;
		}
		if (Grid && !GM->IsCellVisibleToPlayer(Grid->WorldToCell(E.Location)))
		{
			continue;
		}
		FVector2D C, R;
		if (!PC->ProjectWorldLocationToScreen(E.Location, C) || !PC->ProjectWorldLocationToScreen(E.Location + CamRight * E.Size, R))
		{
			continue;
		}
		const float Px = FMath::Max(2.f, FVector2D::Distance(C, R));
		const float K = 1.f - E.TimeLeft / FMath::Max(0.01f, E.Duration);   // 0 -> 1
		UTexture2D* T = nullptr;
		FLinearColor Tint = FLinearColor::White;
		EBlendMode Blend = BLEND_Translucent;
		float S = Px;
		switch (E.Type)
		{
		case ETWFx::Flash:      T = Tex(TEXT("T_FX_Flash")); Blend = BLEND_Additive; S = Px * (1.f + 0.4f * K); Tint.A = 1.f - K; break;
		case ETWFx::Blood:      T = Tex(TEXT("T_FX_Blood")); S = Px * (0.6f + 0.8f * K); Tint.A = 1.f - K * K; break;
		case ETWFx::GhoulBlood: T = Tex(TEXT("T_FX_GhoulBlood")); S = Px * (0.6f + 0.8f * K); Tint.A = 1.f - K * K; break;
		case ETWFx::Dust:       T = Tex(TEXT("T_FX_Dust")); S = Px * (0.5f + 1.2f * K); Tint.A = 0.8f * (1.f - K); break;
		case ETWFx::Smoke:      T = Tex(TEXT("T_FX_Smoke")); S = Px * (0.6f + 1.0f * K); Tint.A = 0.85f * FMath::Sin(PI * FMath::Min(1.f, K * 1.2f)); break;
		case ETWFx::Explosion:  T = Tex(TEXT("T_FX_Glow")); Blend = BLEND_Additive; S = Px * (0.4f + 1.3f * K); Tint = FLinearColor(2.2f, 1.45f, 0.7f, 1.f - K * K); break;
		}
		if (T)
		{
			DrawTexture(T, C.X - S, C.Y - S, 2.f * S, 2.f * S, 0.f, 0.f, 1.f, 1.f, Tint, Blend, 1.f, false, E.Rotation, FVector2D(0.5f, 0.5f));
			if (E.Type == ETWFx::Explosion)
			{
				DrawTexture(Tex(TEXT("T_FX_Flash")), C.X - S * 0.7f, C.Y - S * 0.7f, 1.4f * S, 1.4f * S, 0.f, 0.f, 1.f, 1.f,
					FLinearColor(1.f, 0.9f, 0.6f, FMath::Max(0.f, 1.f - 2.f * K)), BLEND_Additive, 1.f, false, E.Rotation + 30.f, FVector2D(0.5f, 0.5f));
			}
		}
	}
}

namespace
{
	// Состояние бойца значком: что значит — подписано в панели выделения; шкала — сколько осталось/набрано
	struct FTWStatus
	{
		const TCHAR* Icon;
		const TCHAR* Label;
		FLinearColor Tint;
		float Progress;
		FLinearColor Bar;
	};

	void GatherStatus(const ATWUnit* Unit, TArray<FTWStatus, TInlineAllocator<10>>& Out)
	{
		const FLinearColor W = FLinearColor::White;
		if (Unit->IsTurning())
		{
			Out.Add({ TEXT("I_StTurn"), TEXT("Обращается в гуля"), W, FMath::Clamp(Unit->GetTurnTimeLeft() / 10.f, 0.f, 1.f), FLinearColor(0.5f, 1.f, 0.3f) });
		}
		else if (Unit->GetInfection01() > 0.f)
		{
			Out.Add({ TEXT("I_StInfect"), TEXT("Заражён газом/укусом"), W, Unit->GetInfection01(), FLinearColor(0.45f, 0.9f, 0.2f) });
		}
		if (Unit->GetTreat01() > 0.f)
		{
			Out.Add({ TEXT("I_StBandage"), TEXT("Медик перевязывает"), W, Unit->GetTreat01(), FLinearColor(0.9f, 0.95f, 1.f) });
		}
		if (Unit->IsReloading())
		{
			Out.Add({ TEXT("I_StReload"), TEXT("Перезаряжается"), W, Unit->GetReload01(), FLinearColor(1.f, 0.8f, 0.25f) });
		}
		else if (Unit->GetMagSize() > 0 && Unit->GetAmmo() <= 0 && Unit->GetFaction() != ETWFaction::Infected)
		{
			Out.Add({ TEXT("I_StNoAmmo"), TEXT("Пусто в магазине"), W, -1.f, W });
		}
		if (Unit->GetSuppression01() > 0.5f && Unit->GetFaction() != ETWFaction::Infected)
		{
			Out.Add({ TEXT("I_StSuppressed"), TEXT("Прижат огнём (хуже целится)"), W, Unit->GetSuppression01(), FLinearColor(1.f, 0.6f, 0.2f) });
		}
		else if (Unit->IsInCover())
		{
			Out.Add({ TEXT("I_StCover"), TEXT("В укрытии (по нему труднее попасть)"), W, -1.f, W });
		}
		if (Unit->IsMasked())
		{
			const float F = Unit->GetFilter01();
			Out.Add({ TEXT("I_Mask"), TEXT("В противогазе (шкала — фильтр)"), W, F, F < 0.25f ? FLinearColor(1.f, 0.35f, 0.15f) : FLinearColor(0.45f, 0.8f, 1.f) });
		}
		if (Unit->GetArmor01() > 0.005f)
		{
			Out.Add({ TEXT("I_StArmor"), TEXT("Броня от знамени"), W, FMath::Clamp(Unit->GetArmor01() * 3.f, 0.f, 1.f), FLinearColor(0.75f, 0.82f, 0.95f) });
		}
		if (Unit->IsMarked())
		{
			Out.Add({ TEXT("I_StMarked"), TEXT("Помечен в бинокль (+меткость по нему)"), W, -1.f, W });
		}
		if (Unit->IsDigging())
		{
			Out.Add({ TEXT("I_Dig"), TEXT("Копает туннель"), W, -1.f, W });
		}
		if (Unit->IsBuilding())
		{
			Out.Add({ TEXT("I_StBuild"), TEXT("Строит"), W, Unit->GetBuild01(), FLinearColor(0.9f, 0.8f, 0.5f) });
		}
		if (const ATWMachineGun* MG = Unit->GetGunPost())
		{
			// С111: за пулемётом — шкала показывает ленту; идёт к нему — значок приказа золотом
			if (Unit->IsSeatedAtGun())
			{
				if (MG->IsChangingBelt())
				{
					Out.Add({ TEXT("I_MG"), TEXT("Меняет пулемётную ленту"), W, MG->GetBeltChange01(), FLinearColor(1.f, 0.8f, 0.25f) });
				}
				else
				{
					Out.Add({ TEXT("I_MG"), TEXT("За пулемётом (шкала — лента)"), W, MG->GetAmmo() / static_cast<float>(ATWMachineGun::BeltCap), FLinearColor(0.95f, 0.75f, 0.35f) });
				}
			}
			else
			{
				Out.Add({ TEXT("I_MG"), TEXT("Приказ: за пулемёт — идёт к нему"), FLinearColor(1.f, 0.82f, 0.4f), -1.f, W });
			}
		}
		if (Unit->IsLooting())
		{
			Out.Add({ TEXT("I_Supplies"), TEXT("Вскрывает ящик"), W, -1.f, W });
		}
	}
}

void ATWHUD::DrawStatusIcon(const TCHAR* Icon, float X, float Y, float S, const FLinearColor& Tint, float Progress, const FLinearColor& BarColor)
{
	// без чёрной «коробки» вокруг значка — мягкая тень по форме значка, цвет чуть приглушён
	UTexture2D* T = Tex(Icon);
	DrawTex(T, X + 1.f, Y + 1.f, S, S, FLinearColor(0.f, 0.f, 0.f, 0.55f * Tint.A));
	DrawTex(T, X, Y, S, S, FLinearColor(Tint.R * 0.92f, Tint.G * 0.92f, Tint.B * 0.9f, Tint.A));
	if (Progress >= 0.f)
	{
		DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.45f), X, Y + S + 1.f, S, 2.f * U);
		DrawRect(FLinearColor(BarColor.R, BarColor.G, BarColor.B, 0.85f), X, Y + S + 1.f, S * FMath::Clamp(Progress, 0.f, 1.f), 2.f * U);
	}
}

void ATWHUD::DrawUnitBars(ATWGameMode* GM, APlayerController* PC)
{
	if (GM->IsStory() && (GM->GetStory().IsCinema() || !(GM->GetStory().GetHudMask() & FTWStoryDirector::HudBars)))
	{
		return;   // в мирных сценах полосок здоровья над людьми нет
	}
	for (const ATWUnit* Unit : GM->GetUnits())
	{
		if (!Unit || !Unit->IsAlive() || Unit->IsHidden())
		{
			continue;
		}
		if (Unit->IsDowned())
		{
			DrawDownedMarker(Unit, PC);
			continue;
		}
		TArray<FTWStatus, TInlineAllocator<10>> Status;
		GatherStatus(Unit, Status);
		const float Health01 = Unit->GetHealth01();
		if (Health01 >= 0.999f && !Unit->IsSelected() && Status.Num() == 0)
		{
			continue;
		}
		const float Height = Unit->GetFaction() == ETWFaction::Infected ? 240.f : 215.f;
		FVector2D Screen;
		if (!PC->ProjectWorldLocationToScreen(Unit->GetActorLocation() + FVector(0, 0, Height), Screen))
		{
			continue;
		}
		const float W = 34.f * U;
		const FLinearColor Fill = HealthColor(Health01, Unit->GetFaction() == ETWFaction::Infected);
		DrawBar(Screen.X - W * 0.5f, Screen.Y, W, 3.5f * U, Health01, Fill);
		if (Unit->GetMagSize() > 0 && Unit->IsSelected() && !Unit->IsReloading() && Unit->GetFaction() != ETWFaction::Infected)
		{
			// патроны: насечки под здоровьем (только у выделенных)
			const float PY = Screen.Y + 5.f * U;
			const int32 M = Unit->GetMagSize();
			const float Gap = 1.f * U, PW = (W - Gap * (M - 1)) / M;
			for (int32 a = 0; a < M; ++a)
			{
				DrawRect(a < Unit->GetAmmo() ? FLinearColor(0.82f, 0.74f, 0.52f, 0.8f) : FLinearColor(0.f, 0.f, 0.f, 0.4f),
					Screen.X - W * 0.5f + a * (PW + Gap), PY, PW, 2.f * U);
			}
		}
		// значки состояний строкой над здоровьем: понятно, ЧТО за шкала (подписи — в панели выделения)
		const int32 N = FMath::Min(Status.Num(), 5);
		const float S = 13.f * U, G = 2.f * U;
		float X = Screen.X - (N * S + (N - 1) * G) * 0.5f;
		const float Y = Screen.Y - S - 4.f * U;
		const float Pulse = 0.65f + 0.35f * FMath::Sin(GetWorld()->GetTimeSeconds() * 8.f);
		for (int32 i = 0; i < N; ++i)
		{
			const FTWStatus& St = Status[i];
			const bool bUrgent = St.Icon == FString(TEXT("I_StTurn")) || St.Icon == FString(TEXT("I_StNoAmmo"));
			DrawStatusIcon(St.Icon, X, Y, S, bUrgent ? FLinearColor(1.f, 1.f, 1.f, Pulse) : St.Tint, St.Progress, St.Bar);
			X += S + G;
		}
		if (Unit->IsTurning())
		{
			DrawLabel(FString::Printf(TEXT("%d"), FMath::CeilToInt(Unit->GetTurnTimeLeft())), Screen.X + W * 0.5f + 6.f * U, Screen.Y - 6.f * U,
				FLinearColor(0.6f, 1.f, 0.3f), 0.8f, true);
		}
	}
}

void ATWHUD::DrawPings(ATWGameMode* GM, APlayerController* PC)
{
	const ATWPlayerController* TPC = Cast<ATWPlayerController>(PC);
	const ETWFaction Me = TPC ? TPC->PlayerFaction : ETWFaction::KingsLeave;
	for (const FTWPing& P : GM->GetPings())
	{
		if (P.Faction != Me)
		{
			continue;
		}
		FVector2D S;
		if (!PC->ProjectWorldLocationToScreen(P.At, S))
		{
			continue;
		}
		const float Age = FMath::Max(0.f, 3.f - P.TimeLeft);
		const float A = FMath::Clamp(P.TimeLeft / 0.8f, 0.f, 1.f) * FMath::Clamp(Age / 0.15f, 0.f, 1.f);
		const float Sz = (26.f + 8.f * FMath::Max(0.f, 1.f - Age * 3.f)) * U;   // «выпрыгивает», потом спокойно висит
		const float Y = S.Y - Sz - Age * 8.f * U;
		DrawTex(Tex(*P.Icon), S.X - Sz * 0.5f, Y, Sz, Sz, FLinearColor(P.Tint.R, P.Tint.G, P.Tint.B, A));
	}
}

void ATWHUD::DrawDownedMarker(const ATWUnit* Unit, APlayerController* PC)
{
	// раненый: красный крест на белом, под ним — сколько ещё протянет; при перевязке — белая шкала
	FVector2D S;
	// The medic works across the chest. Keep this marker by the boots on the scene's supine patients.
	const FVector Offset = Unit->IsWaitingForFieldMedic() ? Unit->GetActorForwardVector() * 98.f : FVector::ZeroVector;
	if (!PC->ProjectWorldLocationToScreen(Unit->GetActorLocation() + Offset + FVector(0, 0, 70), S))
	{
		return;
	}
	const float B = 13.f * U, T = 3.6f * U, L = 9.f * U;
	const float Pulse = Unit->IsBeingEaten() ? 0.5f + 0.5f * FMath::Sin(GetWorld()->GetTimeSeconds() * 12.f) : 1.f;
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.6f), S.X - B * 0.5f - 1.f * U, S.Y - B - 1.f * U, B + 2.f * U, B + 2.f * U);
	DrawRect(FLinearColor(0.92f, 0.9f, 0.86f, 0.95f), S.X - B * 0.5f, S.Y - B, B, B);
	const FLinearColor Red(0.78f * Pulse + 0.1f, 0.06f, 0.05f, 1.f);
	DrawRect(Red, S.X - T * 0.5f, S.Y - B * 0.5f - L * 0.5f, T, L);
	DrawRect(Red, S.X - L * 0.5f, S.Y - B * 0.5f - T * 0.5f, L, T);
	const float W = 34.f * U;
	DrawBar(S.X - W * 0.5f, S.Y + 3.f * U, W, 3.f * U, Unit->GetBleed01(), FLinearColor(0.7f, 0.07f, 0.05f));
	const float Treat = Unit->GetTreat01();
	if (Treat > 0.f)
	{
		DrawBar(S.X - W * 0.5f, S.Y + 8.f * U, W, 3.f * U, Treat, FLinearColor(0.85f, 0.95f, 1.f));
	}
}

void ATWHUD::DrawPointMarkers(ATWGameMode* GM, APlayerController* PC)
{
	static const TCHAR* Letters[3] = { TEXT("A"), TEXT("B"), TEXT("C") };
	for (const ATWCapturePoint* Point : GM->GetCapturePoints())
	{
		FVector2D Screen;
		if (!Point || !PC->ProjectWorldLocationToScreen(Point->GetActorLocation() + FVector(0, 0, 360), Screen))
		{
			continue;
		}
		const int32 Index = FMath::Clamp(Point->GetIndex(), 0, 2);
		const FLinearColor OwnerColor = TW::FactionColor(Point->GetOwnerFaction());
		const float S = 26.f * U;
		DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.6f), Screen.X - S * 0.5f, Screen.Y - S - 6.f * U, S, S);
		DrawFrame(Screen.X - S * 0.5f, Screen.Y - S - 6.f * U, S, S, OwnerColor, 2.f);
		DrawLabel(Letters[Index], Screen.X, Screen.Y - S - 4.f * U, OwnerColor, 1.0f, true);

		const float W = 90.f * U;
		const float X = Screen.X - W * 0.5f;
		DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.65f), X - 1.f, Screen.Y + 2.f, W + 2.f, 8.f * U);
		const float Control = Point->GetControl();
		const float Half = W * 0.5f;
		if (Control > 0.f)
		{
			DrawRect(TW::FactionColor(ETWFaction::KingsLeave), X + Half, Screen.Y + 3.f, Half * Control, 6.f * U);
		}
		else if (Control < 0.f)
		{
			DrawRect(TW::FactionColor(ETWFaction::QueensDecree), X + Half + Half * Control, Screen.Y + 3.f, -Half * Control, 6.f * U);
		}
		DrawRect(FLinearColor::White, X + Half - 1.f, Screen.Y + 1.f, 2.f, 10.f * U);
		if (Point->HasOrcs())
		{
			DrawTex(Tex(TEXT("I_Orc")), Screen.X - 10.f * U, Screen.Y + 12.f * U, 20.f * U, 20.f * U);
		}
		else if (Point->IsContested())
		{
			DrawLabel(TEXT("бой!"), Screen.X, Screen.Y + 12.f * U, FLinearColor(1.f, 0.3f, 0.2f), 0.8f, true);
		}
	}
}

void ATWHUD::DrawSelectionBox(ATWPlayerController* PC)
{
	if (!PC->IsBoxSelecting())
	{
		return;
	}
	FVector2D Min, Max;
	PC->GetSelectionBox(Min, Max);
	const FVector2D Size = Max - Min;
	const FLinearColor Line(0.3f, 1.f, 0.3f, 1.f);
	DrawRect(FLinearColor(0.2f, 1.f, 0.2f, 0.12f), Min.X, Min.Y, Size.X, Size.Y);
	DrawFrame(Min.X, Min.Y, Size.X, Size.Y, Line, 1.f);
}


// Верхняя панель


void ATWHUD::DrawTopBar(ATWGameMode* GM, ATWPlayerController* PC)
{
	const ETWFaction Me = PC->PlayerFaction;
	const ETWFaction Enemy = Me == ETWFaction::KingsLeave ? ETWFaction::QueensDecree : ETWFaction::KingsLeave;
	const float W = Canvas->ClipX;
	const float H = 52.f * U;
	if (GM->IsStory() && (GM->GetStory().IsCinema() || !(GM->GetStory().GetHudMask() & FTWStoryDirector::HudTop)))
	{
		return;   // в сюжете верхняя панель — только когда нужна
	}
	// клёпаная стальная полоса; верхний край с заклёпками уходит за экран
	if (!Panel(TEXT("T_UI_Plate"), -6.f * U, -14.f * U, W + 12.f * U, H + 14.f * U, 16.f * U))
	{
		DrawRect(FLinearColor(0.08f, 0.07f, 0.06f, 0.9f), 0.f, 0.f, W, H);
	}
	Blockers.Add(FBox2D(FVector2D(0, 0), FVector2D(W, H)));
	const FLinearColor Label(0.66f, 0.58f, 0.44f);

	// фракция: эмблема и имя
	float X = 12.f * U;
	DrawTex(Emblem(Me), X, 5.f * U, 40.f * U, 40.f * U);
	DrawTextF(TW::FactionName(Me), X + 46.f * U, 8.f * U, EFont::Title, 14.f, TW::FactionColor(Me) * 0.35f + Parchment * 0.65f);
	DrawTextF(TEXT("ВАША СТОРОНА"), X + 47.f * U, 29.f * U, EFont::Label, 8.f, Label, 0, false);
	X = 206.f * U;

	// припасы
	const float Income = GM->BaseIncome + GM->IncomePerPoint * GM->CountOwnedPoints(Me);
	Panel(TEXT("T_UI_Well"), X, 8.f * U, 94.f * U, 36.f * U, 8.f * U);
	DrawTex(Tex(TEXT("I_Supplies")), X + 5.f * U, 12.f * U, 28.f * U, 28.f * U);
	{
		// С107: механический счётчик — барабаны докручиваются до нового числа
		const float Sup = FMath::FloorToFloat(GM->GetSupplies(Me));
		if (OdoShown < 0.f || FMath::Abs(Sup - OdoShown) > 3000.f)
		{
			OdoShown = Sup;
		}
		else
		{
			OdoShown = FMath::FInterpTo(OdoShown, Sup, GetWorld()->GetDeltaSeconds(), 7.f);
			if (FMath::Abs(Sup - OdoShown) < 0.004f)
			{
				OdoShown = Sup;
			}
		}
		if (Tex(TEXT("T_UI_OdoDigits")))
		{
			const int32 ND = FMath::Max(4, FString::FromInt(FMath::FloorToInt(Sup)).Len());
			const float CellW = FMath::Min(12.5f * U, 52.f * U / ND);
			DrawOdometer(X + 38.f * U, 9.5f * U, CellW, 16.5f * U, OdoShown, ND);
		}
		else
		{
			DrawTextF(FString::Printf(TEXT("%d"), FMath::FloorToInt(Sup)), X + 38.f * U, 9.f * U, EFont::Title, 13.5f, Gold);
		}
	}
	DrawTextF(FString::Printf(TEXT("+%.0f / с"), Income), X + 38.f * U, 28.f * U, EFont::Label, 8.f, Label, 0, false);
	HoverTip(FBox2D(FVector2D(X, 8.f * U), FVector2D(X + 94.f * U, 44.f * U)), TEXT("Припасы"),
		FString::Printf(TEXT("На них вызываете бойцов (клавиши 1–7, их привозит бронепоезд) и строите: мешки, колючку, ящик снабжения, пулемёт.\nДоход +%.0f/с: база +%.0f, каждая своя точка +%.0f."),
			Income, GM->BaseIncome, GM->IncomePerPoint));
	X += 100.f * U;

	// отряд и бронепоезд
	const int32 Count = GM->CountUnits(Me);
	Panel(TEXT("T_UI_Well"), X, 8.f * U, 146.f * U, 36.f * U, 8.f * U);
	DrawTex(Tex(TEXT("I_Units")), X + 5.f * U, 12.f * U, 28.f * U, 28.f * U);
	DrawTextF(FString::Printf(TEXT("%d / %d"), Count, GM->MaxUnitsPerFaction), X + 38.f * U, 9.f * U, EFont::Title, 13.5f,
		Count >= GM->MaxUnitsPerFaction ? FLinearColor(1.f, 0.4f, 0.3f) : Parchment);
	{
		const float Eta = GM->GetTrainEta(Me);
		const int32 Q = GM->GetQueuedOrders(Me);
		FString Train = TEXT("ОТРЯД");
		if (Eta >= 0.f)
		{
			Train = FString::Printf(TEXT("ПОЕЗД ЧЕРЕЗ %d С  (+%d)"), FMath::CeilToInt(Eta), Q);
		}
		else if (GM->IsTrainOut(Me))
		{
			Train = Q > 0 ? FString::Printf(TEXT("ПОЕЗД В ПУТИ · ЖДУТ %d"), Q) : FString(TEXT("ПОЕЗД В ПУТИ"));
		}
		DrawTextF(Train, X + 38.f * U, 27.f * U, EFont::Label, 8.f, Eta >= 0.f || GM->IsTrainOut(Me) ? Gold : Label, 0, false);
	}
	HoverTip(FBox2D(FVector2D(X, 8.f * U), FVector2D(X + 146.f * U, 44.f * U)), TEXT("Отряд и бронепоезд"),
		FString::Printf(TEXT("Бойцов %d из %d. Вызванные бойцы (1–7) ждут бронепоезд: он привозит всех из очереди на станцию у базы.\nПока поезд стоит, сквозь состав не пройти — бойцы ждут."),
			Count, GM->MaxUnitsPerFaction));

	// по центру: боевой дух (свой слева, вражеский справа) и точки A/B/C
	const float CX = W * 0.5f;
	const float LeftEnd = X + 154.f * U;   // конец блока «отряд»
	const float BarW = FMath::Clamp(CX - 96.f * U - LeftEnd, 60.f * U, 150.f * U);
	DrawTex(Emblem(Me), CX - BarW - 92.f * U, 10.f * U, 26.f * U, 26.f * U);
	DrawBar(CX - BarW - 62.f * U, 15.f * U, BarW, 12.f * U, GM->GetMorale(Me) / GM->GetMaxMorale(), TW::FactionColor(Me));
	DrawBar(CX + 62.f * U, 15.f * U, BarW, 12.f * U, GM->GetMorale(Enemy) / GM->GetMaxMorale(), TW::FactionColor(Enemy));
	DrawTex(Emblem(Enemy), CX + BarW + 66.f * U, 10.f * U, 26.f * U, 26.f * U);
	DrawTextF(TEXT("БОЕВОЙ ДУХ"), CX - 62.f * U, 31.f * U, EFont::Label, 7.5f, Label, 2, false);
	DrawTextF(TEXT("ПРОТИВНИК"), CX + 62.f * U, 31.f * U, EFont::Label, 7.5f, Label, 0, false);
	{
		const FString MoraleTip = TEXT("Тает, пока у противника больше точек, чем у вас, и когда ваш боец обращается в гуля.\nЧей боевой дух упадёт до нуля — тот проиграл.");
		HoverTip(FBox2D(FVector2D(CX - BarW - 92.f * U, 8.f * U), FVector2D(CX - 58.f * U, 44.f * U)), TEXT("Ваш боевой дух"), MoraleTip);
		HoverTip(FBox2D(FVector2D(CX + 58.f * U, 8.f * U), FVector2D(CX + BarW + 92.f * U, 44.f * U)), TEXT("Боевой дух противника"), MoraleTip);
	}

	static const TCHAR* Letters[3] = { TEXT("A"), TEXT("B"), TEXT("C") };
	float PX = CX - 51.f * U;
	for (const ATWCapturePoint* Point : GM->GetCapturePoints())
	{
		if (!Point)
		{
			continue;
		}
		const FLinearColor C = TW::FactionColor(Point->GetOwnerFaction());
		const float S = 30.f * U;
		DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.7f), PX, 8.f * U, S, S);
		DrawRect(C * 0.7f, PX + 3.f * U, 11.f * U, S - 6.f * U, S - 6.f * U);
		DrawRect(FLinearColor(1.f, 1.f, 1.f, 0.12f), PX + 3.f * U, 11.f * U, S - 6.f * U, (S - 6.f * U) * 0.45f);
		if (!Panel(TEXT("T_UI_Frame"), PX, 8.f * U, S, S, 7.f * U))
		{
			DrawFrame(PX, 8.f * U, S, S, Gold * 0.7f, 1.f);
		}
		DrawTextF(Letters[FMath::Clamp(Point->GetIndex(), 0, 2)], PX + S * 0.5f, 11.f * U, EFont::Title, 13.f, FLinearColor::White, 1);
		{
			const ETWFaction PO = Point->GetOwnerFaction();
			const FString Whose = PO == Me ? FString(TEXT("наша")) : (PO == Enemy ? FString(TEXT("у противника")) : FString(TEXT("ничья")));
			HoverTip(FBox2D(FVector2D(PX, 8.f * U), FVector2D(PX + S, 8.f * U + S)),
				FString::Printf(TEXT("Точка %s — %s%s"), Letters[FMath::Clamp(Point->GetIndex(), 0, 2)], *Whose, Point->IsContested() ? TEXT(", идёт бой") : TEXT("")),
				FString::Printf(TEXT("Встаньте рядом, пока там нет врагов, — точка перейдёт к вам (быстрее, если бойцов больше, до трёх).\nКаждая своя точка: +%.0f припасов/с; у кого точек больше, у того тает дух противника."), GM->IncomePerPoint));
		}
		PX += 36.f * U;
	}

	// волна заражённых
	const int32 Wave = FMath::CeilToInt(GM->GetTimeToNextOrcWave());
	// сейсмограф — гули поднимаются из глубины, земля дрожит тем сильнее, чем ближе волна
	const bool bSeismo = Tex(TEXT("T_UI_SeismoPaper")) != nullptr;
	const float WellX = bSeismo ? W - 262.f * U : W - 200.f * U;
	Panel(TEXT("T_UI_Well"), WellX, 8.f * U, W - 10.f * U - WellX, 36.f * U, 8.f * U);
	if (bSeismo)
	{
		DrawSeismograph(WellX + 6.f * U, 12.f * U, 90.f * U, 28.f * U, FMath::Clamp(1.f - Wave / 90.f, 0.f, 1.f));
	}
	else
	{
		DrawTex(Emblem(ETWFaction::Infected), W - 196.f * U, 10.f * U, 32.f * U, 32.f * U);
	}
	const float WaveTX = bSeismo ? W - 152.f * U : W - 158.f * U;   // С103: правее пера сейсмографа
	DrawTextF(TEXT("ВОЛНА ЗАРАЖЁННЫХ"), WaveTX, 11.f * U, EFont::Label, 8.f, TW::FactionColor(ETWFaction::Infected) * 0.5f + Label * 0.5f, 0, false);
	const float Pulse = Wave <= 10 ? 0.6f + 0.4f * FMath::Abs(FMath::Sin(GetWorld()->GetTimeSeconds() * 4.f)) : 1.f;
	DrawTextF(FString::Printf(TEXT("%d:%02d"), Wave / 60, Wave % 60), WaveTX, 23.f * U, EFont::Title, 13.5f,
		Wave <= 10 ? FLinearColor(1.f, 0.3f, 0.2f, Pulse) : Parchment);
	HoverTip(FBox2D(FVector2D(WellX, 8.f * U), FVector2D(W - 10.f * U, 44.f * U)), TEXT("Волна заражённых"),
		TEXT("Гули выходят из глубины шахты и бросаются на ближайших бойцов — и ваших, и вражеских.\nУкус и газ заражают: при полном заражении боец обращается в гуля. Встречайте их у мешков, колючки и пулемёта."));
}


// Нижняя панель


void ATWHUD::DrawBottomPanel(ATWGameMode* GM, ATWPlayerController* PC)
{
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	const float PH = 136.f * U;
	const float Y0 = H - PH;
	// в сюжете панель появляется по мере надобности (сценарий: hud +minimap / +selection / +commands / +reinforce)
	const uint32 HM = GM->IsStory() ? GM->GetStory().GetHudMask() : static_cast<uint32>(FTWStoryDirector::HudAll);
	const bool bStoryCine = GM->IsStory() && GM->GetStory().IsCinema();
	const uint32 Panels = HM & (FTWStoryDirector::HudMinimap | FTWStoryDirector::HudSelection | FTWStoryDirector::HudCommands | FTWStoryDirector::HudReinforce);
	StoryTextBottom = H - 12.f * U;
	auto DrawFeedback = [&](float NoticeY, float BarkY)
	{
		const FTWStoryDirector& Story = GM->GetStory();
		const bool bStory = GM->IsStory();
		if (bStory && (Story.IsCinema() || Story.GetLine() || (Story.GetHintTime() > 0.f && !Story.GetHint().IsEmpty()))) { return; }
		if (PC->GetNoticeTime() > 0.f)
		{
			DrawNoticeTape(PC->GetNotice(), PC->GetNoticeTime(), W * 0.5f, bStory ? StoryTextBottom - 56.f * U : NoticeY);
			if (bStory) { return; }
		}
		else { NoticeText.Reset(); }
		DrawSubtitles(GM, W * 0.5f, bStory ? StoryTextBottom - 25.f * U : BarkY);
	};
	if (bStoryCine || Panels == 0 || Panels == FTWStoryDirector::HudSelection)
	{
		if (!bStoryCine && Panels == FTWStoryDirector::HudSelection && PC->GetSelectedCount() > 0)
		{
			const auto& Selected = PC->GetSelection();
			const bool bPortraitOnly = Selected.Num() == 1 && Selected[0].IsValid() && Selected[0]->HasStoryLook();
			const float CardWidth = (bPortraitOnly ? 410.f : 480.f) * U;
			const float CardHeight = (bPortraitOnly ? 82.f : 138.f) * U;
			const FBox2D Card(FVector2D(16.f * U, H - 14.f * U - CardHeight), FVector2D(FMath::Min(CardWidth, W - 16.f * U), H - 14.f * U));
			StoryTextBottom = Card.Min.Y - 8.f * U;
			Panel(TEXT("T_UI_Well"), Card.Min.X, Card.Min.Y, Card.GetSize().X, Card.GetSize().Y, 10.f * U);
			Blockers.Add(Card);
			DrawSelectionInfo(GM, PC, Card.ExpandBy(-8.f * U));
		}
		DrawFeedback(H - 120.f * U, H - 34.f * U);
		return;
	}
	StoryTextBottom = Y0 - 14.f * U;
	if (!Panel(TEXT("T_UI_Plate"), -6.f * U, Y0 - 6.f * U, W + 12.f * U, PH + 20.f * U, 16.f * U))
	{
		DrawRect(FLinearColor(0.08f, 0.07f, 0.06f, 0.92f), 0.f, Y0, W, PH);
	}
	Blockers.Add(FBox2D(FVector2D(0, Y0 - 6.f * U), FVector2D(W, H)));

	// миникарта
	const float MS = 120.f * U;
	MinimapRect = FBox2D(FVector2D(12.f * U, Y0 + 8.f * U), FVector2D(12.f * U + MS, Y0 + 8.f * U + MS));
	if (!(HM & FTWStoryDirector::HudMinimap))
	{
		MinimapRect = FBox2D(ForceInit);
	}
	else
	{
	DrawMinimap(GM, PC, MinimapRect);
	}
	if (MinimapRect.bIsValid)
	HoverTip(MinimapRect, TEXT("Миникарта"), TEXT("ЛКМ — камера туда, ПКМ — выделенные идут туда.\nЗначки — события: раненые и убитые, поезд, вскрытые ящики, гули."));
	// С107: латунный компас на краю панели над миникартой
	if (MinimapRect.bIsValid)
	{
		DrawCompass(PC, MinimapRect.Min.X + 26.f * U, Y0 - 18.f * U, 54.f * U);
	}

	// команды (справа), хотбар (слева от команд), выделение — между миникартой и хотбаром; под каждым — утопленный «колодец»
	const float Cmd = 46.f * U, CmdGap = 6.f * U;
	const int32 Columns = (HM & FTWStoryDirector::HudBayonet) ? 6 : 5;
	const float CmdW = Columns * Cmd + (Columns - 1) * CmdGap;
	const float CmdX = W - CmdW - 14.f * U;
	if (HM & FTWStoryDirector::HudCommands)
	{
		Panel(TEXT("T_UI_Well"), CmdX - 8.f * U, Y0 + 6.f * U, CmdW + 16.f * U, PH - 10.f * U, 10.f * U);
		DrawCommands(GM, PC, CmdX, Y0 + 14.f * U);
		DrawAbilities(PC, CmdX, Y0);
	}

	const float Slot = 60.f * U, Gap = 6.f * U;
	const float HotW = TW::NumBuyableClasses * (Slot + Gap) - Gap;
	const float HotX = CmdX - HotW - 26.f * U;
	if (HM & FTWStoryDirector::HudReinforce)
	{
		Panel(TEXT("T_UI_Well"), HotX - 8.f * U, Y0 + 6.f * U, HotW + 16.f * U, PH - 10.f * U, 10.f * U);
		DrawHotbar(GM, PC, HotX, Y0 + 32.f * U);
	}

	const FBox2D SelRect(FVector2D(MinimapRect.Max.X + 18.f * U, Y0 + 12.f * U), FVector2D(((HM & FTWStoryDirector::HudReinforce) ? HotX : CmdX) - 20.f * U, H - 10.f * U));
	if (HM & FTWStoryDirector::HudSelection)
	{
		Panel(TEXT("T_UI_Well"), SelRect.Min.X - 6.f * U, Y0 + 6.f * U, SelRect.GetSize().X + 12.f * U, PH - 10.f * U, 10.f * U);
		DrawSelectionInfo(GM, PC, SelRect);
	}

	DrawFeedback(Y0 - 52.f * U, Y0 - 70.f * U);
}

void ATWHUD::DrawSubtitles(ATWGameMode* GM, float CX, float BottomY)
{
	// реплики бойцов: «Медик: Держись, сейчас перевяжу.» — новые снизу, старые поднимаются и тают
	if (!TWSettings::Subtitles() || (GM->IsStoryCinema() && GM->GetStory().GetLine()))
	{
		return;   // субтитры реплик выключены в настройках
	}
	const TArray<FTWSubtitle>& Subs = GM->GetBarks().GetSubtitles();
	UFont* Font = GEngine ? GEngine->GetMediumFont() : nullptr;
	const float Base = Font ? FMath::Max(6.f, static_cast<float>(Font->GetLegacySlateFontInfo().Size)) : 12.f;
	const float LineH = 25.f * U;
	for (int32 i = Subs.Num() - 1, Row = 0; i >= 0; --i, ++Row)
	{
		const FTWSubtitle& Sub = Subs[i];
		const float A = FMath::Clamp(Sub.TimeLeft / 0.6f, 0.f, 1.f) * (Row == 0 ? 1.f : 0.75f);
		const FString Who = Sub.Speaker.ToUpper() + TEXT("   ");
		const float WW = TextSizeF(Who, EFont::Label, Base * 0.95f).X;
		const float TxtW = TextSizeF(Sub.Text, EFont::Body, Base).X;
		const float X = CX - (WW + TxtW) * 0.5f;
		const float Y = BottomY - Row * LineH;
		if (!Panel(TEXT("T_UI_Tip"), X - 14.f * U, Y - 3.f * U, WW + TxtW + 28.f * U, LineH - 2.f * U, 5.f * U, FLinearColor(1.f, 1.f, 1.f, 0.82f * A)))
		{
			DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.45f * A), X - 10.f * U, Y - 2.f * U, WW + TxtW + 20.f * U, LineH - 3.f * U);
		}
		DrawTextF(Who, X, Y + 1.f * U, EFont::Label, Base * 0.95f, FLinearColor(Sub.Color.R, Sub.Color.G, Sub.Color.B, A), 0, false);
		DrawTextF(Sub.Text, X + WW, Y, EFont::Body, Base, FLinearColor(0.92f, 0.89f, 0.82f, A), 0, false);
	}
}

void ATWHUD::UpdateMinimapTexture(ATWGameMode* GM)
{
	ATWDigGrid* Grid = GM->EnsureGrid();
	if (!Grid)
	{
		return;
	}
	GridSize = Grid->GetSize();
	if (!MinimapTex || MinimapTex->GetSizeX() != GridSize.Y || MinimapTex->GetSizeY() != GridSize.X)
	{
		MinimapTex = UTexture2D::CreateTransient(GridSize.Y, GridSize.X, PF_B8G8R8A8);
		if (!MinimapTex)
		{
			return;
		}
		MinimapTex->Filter = TF_Nearest;
		MinimapTex->SRGB = true;
		MinimapTex->UpdateResource();
	}
	TArray<FColor> Pixels;
	Pixels.SetNumUninitialized(GridSize.X * GridSize.Y);
	for (int32 Row = 0; Row < GridSize.X; ++Row)
	{
		const int32 CX = GridSize.X - 1 - Row;          // вверх по миникарте — +X мира
		for (int32 Col = 0; Col < GridSize.Y; ++Col)
		{
			const FIntPoint CellP(CX, Col);
			const ETWCell C = Grid->GetCell(CellP);
			FColor P = C == ETWCell::Open ? FColor(132, 110, 82) : (C == ETWCell::Rock ? FColor(54, 46, 40) : FColor(16, 14, 18));
			if (!GM->IsCellExploredByPlayer(CellP))
			{
				P = FColor(6, 6, 8);
			}
			else if (!GM->IsCellVisibleToPlayer(CellP))
			{
				P = FColor(P.R / 2, P.G / 2, P.B / 2);
			}
			Pixels[Row * GridSize.Y + Col] = P;
		}
	}
	FTexture2DMipMap& Mip = MinimapTex->GetPlatformData()->Mips[0];
	void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE);
	FMemory::Memcpy(Data, Pixels.GetData(), Pixels.Num() * sizeof(FColor));
	Mip.BulkData.Unlock();
	MinimapTex->UpdateResource();
}

bool ATWHUD::MinimapToCell(const FVector2D& P, FIntPoint& OutCell) const
{
	if (!MinimapRect.bIsValid || !MinimapRect.IsInside(P))
	{
		return false;
	}
	const FVector2D L = (P - MinimapRect.Min) / MinimapRect.GetSize();
	const int32 Col = FMath::Clamp(FMath::FloorToInt(L.X * GridSize.Y), 0, GridSize.Y - 1);
	const int32 Row = FMath::Clamp(FMath::FloorToInt(L.Y * GridSize.X), 0, GridSize.X - 1);
	OutCell = FIntPoint(GridSize.X - 1 - Row, Col);
	return true;
}

void ATWHUD::DrawMinimap(ATWGameMode* GM, ATWPlayerController* PC, const FBox2D& R)
{
	MinimapTimer -= GetWorld()->GetDeltaSeconds();
	if (MinimapTimer <= 0.f || !MinimapTex)
	{
		UpdateMinimapTexture(GM);
		MinimapTimer = 0.25f;
	}
	const FVector2D S = R.GetSize();
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.85f), R.Min.X - 3.f, R.Min.Y - 3.f, S.X + 6.f, S.Y + 6.f);
	if (MinimapTex)
	{
		DrawTexture(MinimapTex, R.Min.X, R.Min.Y, S.X, S.Y, 0.f, 0.f, 1.f, 1.f, FLinearColor::White, BLEND_Opaque);
	}
	ATWDigGrid* Grid = GM->EnsureGrid();
	if (!Grid)
	{
		return;
	}
	auto ToMini = [&](const FVector& World) -> FVector2D
	{
		const FIntPoint C = Grid->WorldToCell(World);
		return FVector2D(R.Min.X + (C.Y + 0.5f) / GridSize.Y * S.X, R.Min.Y + (GridSize.X - 1 - C.X + 0.5f) / GridSize.X * S.Y);
	};
	// точки
	for (const ATWCapturePoint* Point : GM->GetCapturePoints())
	{
		if (Point)
		{
			const FVector2D M = ToMini(Point->GetActorLocation());
			const float D = 7.f * U;
			DrawRect(FLinearColor::Black, M.X - D * 0.5f - 1.f, M.Y - D * 0.5f - 1.f, D + 2.f, D + 2.f);
			DrawRect(TW::FactionColor(Point->GetOwnerFaction()), M.X - D * 0.5f, M.Y - D * 0.5f, D, D);
		}
	}
	// газ: жёлто-зелёные пятна
	for (const ATWGasCloud* Gas : GM->GetGasClouds())
	{
		if (Gas && Gas->GetStrength() > 0.05f)
		{
			const FVector2D M = ToMini(Gas->GetActorLocation());
			const float D = FMath::Max(6.f, Gas->GetRadius() / (Grid->CellSize * FMath::Max(1, GridSize.X)) * S.X * 2.f);
			if (UTexture2D* T = Tex(TEXT("T_FX_Smoke")))
			{
				DrawTexture(T, M.X - D * 0.5f, M.Y - D * 0.5f, D, D, 0.f, 0.f, 1.f, 1.f, FLinearColor(0.55f, 0.85f, 0.15f, 0.8f * Gas->GetStrength()), BLEND_Translucent);
			}
		}
	}
	// юниты
	for (const ATWUnit* Unit : GM->GetUnits())
	{
		if (Unit && Unit->IsAlive() && !Unit->IsHidden())
		{
			const FVector2D M = ToMini(Unit->GetActorLocation());
			const float D = (Unit->IsSelected() ? 4.f : 3.f) * U;
			DrawRect(Unit->IsSelected() ? FLinearColor::White : TW::FactionColor(Unit->GetFaction()), M.X - D * 0.5f, M.Y - D * 0.5f, D, D);
		}
	}
	// камера: С107 — что видно на экране (углы кадра на полу, трапеция с поворотом), иначе — рамка
	{
		bool bQuad = true;
		FVector2D Q[4];
		const float VW = Canvas->ClipX, VH = Canvas->ClipY;
		const FVector2D Sc[4] = { FVector2D(0.f, 52.f * U), FVector2D(VW, 52.f * U), FVector2D(VW, VH - 136.f * U), FVector2D(0.f, VH - 136.f * U) };
		const FVector C00 = Grid->CellToWorld(FIntPoint(0, 0));
		for (int32 k = 0; k < 4; ++k)
		{
			FVector O, D;
			if (!PC->DeprojectScreenPositionToWorld(Sc[k].X, Sc[k].Y, O, D) || D.Z > -0.05f)
			{
				bQuad = false;
				break;
			}
			const FVector Wp = O + D * FMath::Min((C00.Z - O.Z) / D.Z, 30000.f);
			const float CXf = (Wp.X - C00.X) / Grid->CellSize, CYf = (Wp.Y - C00.Y) / Grid->CellSize;
			Q[k] = FVector2D(FMath::Clamp(R.Min.X + (CYf + 0.5f) / GridSize.Y * S.X, R.Min.X, R.Max.X),
				FMath::Clamp(R.Min.Y + (GridSize.X - 1 - CXf + 0.5f) / GridSize.X * S.Y, R.Min.Y, R.Max.Y));
		}
		if (bQuad)
		{
			for (int32 k = 0; k < 4; ++k)
			{
				const FVector2D& A2 = Q[k];
				const FVector2D& B2 = Q[(k + 1) % 4];
				DrawLine(A2.X, A2.Y, B2.X, B2.Y, FLinearColor(1.f, 1.f, 1.f, 0.85f), FMath::Max(1.f, 1.2f * U));
			}
		}
		else if (APawn* Cam = PC->GetPawn())
		{
			const FVector2D M = ToMini(Cam->GetActorLocation());
			const float CW = 26.f * U, CH = 18.f * U;
			DrawFrame(M.X - CW * 0.5f, M.Y - CH * 0.5f, CW, CH, FLinearColor(1.f, 1.f, 1.f, 0.8f), 1.f);
		}
	}
	// события на миникарте: значок мигает, пока свежий
	for (const FTWPing& Pg : GM->GetPings())
	{
		if (Pg.Faction != PC->PlayerFaction)
		{
			continue;
		}
		const FVector2D M = ToMini(Pg.At);
		const float Sz = 14.f * U * (1.f + 0.3f * FMath::Abs(FMath::Sin(Pg.TimeLeft * 6.f)));
		DrawTex(Tex(*Pg.Icon), M.X - Sz * 0.5f, M.Y - Sz * 0.5f, Sz, Sz, FLinearColor(1.f, 1.f, 1.f, FMath::Clamp(Pg.TimeLeft, 0.f, 1.f)));
	}
	if (!Panel(TEXT("T_UI_Frame"), R.Min.X - 6.f * U, R.Min.Y - 6.f * U, S.X + 12.f * U, S.Y + 12.f * U, 12.f * U))
	{
		DrawFrame(R.Min.X - 3.f, R.Min.Y - 3.f, S.X + 6.f, S.Y + 6.f, Gold * 0.6f, 2.f);
	}
}

void ATWHUD::DrawSelectionInfo(ATWGameMode* GM, ATWPlayerController* PC, const FBox2D& R)
{
	ShownSelection.Reset();
	for (const TWeakObjectPtr<ATWUnit>& U0 : PC->GetSelection())
	{
		if (U0.IsValid() && U0->IsAlive())
		{
			ShownSelection.Add(U0);
		}
	}
	const float X = R.Min.X, Y = R.Min.Y;
	const float AvailW = R.GetSize().X;

	if (ShownSelection.Num() == 0)
	{
		DrawLabel(TEXT("Никто не выделен"), X + 6.f * U, Y + 8.f * U, Parchment, 1.0f);
		DrawLabel(TEXT("ЛКМ — выделить, рамка, Shift — добавить, 2×ЛКМ — весь класс"), X + 6.f * U, Y + 36.f * U, Dim, 0.75f, false, false);
		DrawLabel(TEXT("ПКМ — идти (тяни — направление, держи — строй, 2×ПКМ — бегом)"), X + 6.f * U, Y + 54.f * U, Dim, 0.75f, false, false);
		DrawLabel(TEXT("1–7 — вызвать бойца,  F — вся армия,  H — на базу"), X + 6.f * U, Y + 72.f * U, Dim, 0.75f, false, false);
		DrawLabel(TEXT("WASD, Q/E, колесо — камера,  Пробел — к тревоге"), X + 6.f * U, Y + 90.f * U, Dim, 0.75f, false, false);
		return;
	}

	if (ShownSelection.Num() == 1 && ShownSelection[0]->HasStoryLook())
	{
		// герой сюжета или горожанин — свой портрет и имя, без класса, характеристик и патронов
		ATWUnit* Unit = ShownSelection[0].Get();
		const float S = FMath::Min(100.f * U, R.GetSize().Y - 8.f * U);
		UTexture2D* StoryPortrait = nullptr;
		if (Unit->WearsSisterHabit() || !Unit->GetStoryLook().IsEmpty())
		{
			const FString Name = Unit->WearsSisterHabit() ? TEXT("P_MercySister") : TEXT("P_") + Unit->GetStoryLook();
			StoryPortrait = Tex(FString::Printf(TEXT("/Game/TunnelWar/UI/Portraits/%s.%s"), *Name, *Name));
		}
		// A soldier can use story animations while still wearing the standard uniform.
		DrawSlot(StoryPortrait ? StoryPortrait : Portrait(Unit->GetFaction(), Unit->GetUnitClass()), X, Y + 4.f * U, S, false, true, true);
		const float TX = X + S + 12.f * U;
		DrawTextF(FTWBarks::SpeakerName(Unit), TX, Y + 1.f * U, EFont::Title, 15.f, Gold);
		if (GM->GetStory().GetHudMask() & FTWStoryDirector::HudBars)
		{
			const float H01 = Unit->GetHealth01();
			DrawBar(TX, Y + 32.f * U, FMath::Min(200.f * U, AvailW - S - 20.f * U), 12.f * U, H01, HealthColor(H01, false));
		}
		return;
	}

	if (ShownSelection.Num() == 1)
	{
		ATWUnit* Unit = ShownSelection[0].Get();
		const float S = 100.f * U;
		DrawSlot(Portrait(Unit->GetFaction(), Unit->GetUnitClass()), X, Y + 4.f * U, S, false, true, true);
		DrawClassBadge(Unit->GetUnitClass(), X + 2.f * U, Y + 6.f * U, S * 0.32f);
		const float TX = X + S + 12.f * U;
		const FTWUnitStats& St = Unit->GetStats();
		const FString& Name = Unit->GetStoryName();
		const TCHAR* Class = TW::ClassName(Unit->GetUnitClass());
		DrawTextF(Name.IsEmpty() ? FString(Class) : Name, TX, Y + 1.f * U, EFont::Title, 15.f, Gold);
		const FString Affiliation = Name.IsEmpty() ? FString(TW::FactionName(Unit->GetFaction())) :
			FString::Printf(TEXT("%s · %s"), Class, TW::FactionName(Unit->GetFaction()));
		DrawLabel(Affiliation, TX, Y + 26.f * U, TW::FactionColor(Unit->GetFaction()) * 0.6f + Parchment * 0.4f, 0.75f);
		const float H01 = Unit->GetHealth01();
		// С105: есть место под патроны (не уже 8U на патрон) — шкала здоровья короче
		const bool bMagHere = Unit->GetMagSize() > 0 && Tex(TEXT("T_UI_RoundRifle")) != nullptr
			&& (R.Max.X - 8.f * U - (TX + 156.f * U)) / FMath::Min(Unit->GetMagSize(), 10) >= 8.f * U;
		const float BW = FMath::Min(bMagHere ? 140.f * U : 200.f * U, AvailW - S - 20.f * U);
		DrawBar(TX, Y + 46.f * U, BW, 12.f * U, H01, HealthColor(H01, Unit->GetFaction() == ETWFaction::Infected));
		DrawLabel(FString::Printf(TEXT("%d / %d"), FMath::RoundToInt(H01 * St.MaxHealth), FMath::RoundToInt(St.MaxHealth)),
			TX + BW * 0.5f, Y + 44.f * U, FLinearColor::White, 0.7f, true);
		DrawLabel(FString::Printf(TEXT("Урон %d   Дальность %d м   Скорость %.1f"), FMath::RoundToInt(St.Damage),
			FMath::RoundToInt(St.AttackRange / 100.f), St.MoveSpeed / 100.f), TX, Y + 64.f * U, Parchment, 0.75f, false, false);
		FString Status = Unit->IsDigging() ? TEXT("Копает туннель") : (Unit->IsBraced() ? TEXT("Щит упёрт") : TEXT("Готов к приказу"));
		if (Unit->IsBuilding())
		{
			Status = FString::Printf(TEXT("Строит укрытие… %d%%"), FMath::RoundToInt(Unit->GetBuild01() * 100.f));
		}
		else if (Unit->IsThrowing())
		{
			Status = TEXT("Бросает гранату");
		}
		if (Unit->GetMaxGrenades() > 0)
		{
			Status += FString::Printf(TEXT("    Гранаты: %d / %d"), Unit->GetGrenades(), Unit->GetMaxGrenades());
		}
		// магазин — ряд настоящих патронов справа от шкалы здоровья (выстрел — гильза вылетает, перезарядка — патроны вдавливаются из обоймы)
		// С105: шкала здоровья короче, патроны между ней и краем панели, выше строки характеристик
		if (bMagHere)
		{
			const int32 Shown = FMath::Min(Unit->GetMagSize(), 10);
			const float AX = TX + BW + 16.f * U;
			const float StepPx = FMath::Min(13.f * U, (R.Max.X - 8.f * U - AX) / Shown);
			DrawMagazine(Unit, AX, Y + 20.f * U, StepPx);
		}
		if (Unit->IsReloading() && Status.StartsWith(TEXT("Готов")))
		{
			Status = Status.RightChop(15).TrimStart();   // «перезаряжается» уже в значках ниже — не «готов к приказу»
		}
		if (Unit->GetMagSize() > 0)
		{
			Status += FString::Printf(TEXT("%sПатроны: %d / %d"), Status.IsEmpty() ? TEXT("") : TEXT("    "), Unit->GetAmmo(), Unit->GetMagSize());
		}
		DrawLabel(Status, TX, Y + 84.f * U, Dim, 0.75f, false, false);
		// значки состояний с подписями — то же, что над головой бойца
		TArray<FTWStatus, TInlineAllocator<10>> Icons;
		GatherStatus(Unit, Icons);
		float IX = TX;
		const float IS = 16.f * U, IY = Y + 104.f * U;
		for (const FTWStatus& Ic : Icons)
		{
			float LabelW = 0.f, TH = 0.f;
			FSlateFontInfo LInfo;
			if (TWCrispFont(0.7f * U, false, LInfo))
			{
				LabelW = TWCrispWidth(Ic.Label, LInfo);
			}
			else
			{
				GetTextSize(Ic.Label, LabelW, TH, GEngine ? GEngine->GetMediumFont() : nullptr, 0.7f * U);
			}
			if (IX + IS + 6.f * U + LabelW > R.Max.X)
			{
				break;
			}
			DrawStatusIcon(Ic.Icon, IX, IY, IS, Ic.Tint, Ic.Progress, Ic.Bar);
			DrawLabel(Ic.Label, IX + IS + 4.f * U, IY, Parchment, 0.7f, false, false);
			IX += IS + 14.f * U + LabelW;
		}
		return;
	}

	// группа: маленькие портреты с полосками здоровья
	const float S = 44.f * U, G = 4.f * U;
	const int32 PerRow = FMath::Max(1, FMath::FloorToInt((AvailW + G) / (S + G)));
	const int32 MaxShown = PerRow * 2;
	for (int32 i = 0; i < ShownSelection.Num() && i < MaxShown; ++i)
	{
		ATWUnit* Unit = ShownSelection[i].Get();
		const float SX = X + (i % PerRow) * (S + G);
		const float SY = Y + (i / PerRow) * (S + 14.f * U);
		const FBox2D Box(FVector2D(SX, SY), FVector2D(SX + S, SY + S));
		DrawSlot(Portrait(Unit->GetFaction(), Unit->GetUnitClass()), SX, SY, S, IsHover(Box), true);
		DrawClassBadge(Unit->GetUnitClass(), SX + 1.f * U, SY + 1.f * U, S * 0.4f);   // значок класса — найти щитовика/знаменосца глазами
		const float H01 = Unit->GetHealth01();
		DrawBar(SX + 2.f, SY + S + 2.f * U, S - 4.f, 5.f * U, H01, HealthColor(H01, Unit->GetFaction() == ETWFaction::Infected));
		AddButton(Box, SelectOne, i, true);
		if (IsHover(Box))
		{
			TArray<FTWStatus, TInlineAllocator<10>> St;
			GatherStatus(Unit, St);
			FString Body = FString::Printf(TEXT("Здоровье %d%%"), FMath::RoundToInt(H01 * 100.f));
			if (Unit->GetMagSize() > 0)
			{
				Body += FString::Printf(TEXT(", патроны %d/%d"), Unit->GetAmmo(), Unit->GetMagSize());
			}
			if (Unit->GetMaxGrenades() > 0)
			{
				Body += FString::Printf(TEXT(", гранаты %d"), Unit->GetGrenades());
			}
			for (const FTWStatus& Si : St)
			{
				Body += FString(TEXT("\n· ")) + Si.Label;
			}
			Body += TEXT("\nЛКМ — выделить только его");
			HoverTip(Box, TW::ClassName(Unit->GetUnitClass()), Body);
		}
	}
	if (ShownSelection.Num() > MaxShown)
	{
		DrawLabel(FString::Printf(TEXT("+%d"), ShownSelection.Num() - MaxShown), R.Max.X - 30.f * U, Y + 2.f * U, Gold, 0.9f);
	}
}

void ATWHUD::DrawHotbar(ATWGameMode* GM, ATWPlayerController* PC, float X, float Y)
{
	const ETWFaction Me = PC->PlayerFaction;
	const float S = 60.f * U, G = 6.f * U;
	const float Supplies = GM->GetSupplies(Me);
	const bool bLimit = GM->CountUnits(Me) >= GM->MaxUnitsPerFaction;
	DrawTextF(TEXT("ВЫЗВАТЬ ПОДКРЕПЛЕНИЕ"), X, Y - 22.f * U, EFont::Label, 8.5f, FLinearColor(0.66f, 0.58f, 0.44f), 0, false);
	int32 Hovered = -1;
	for (int32 i = 0; i < TW::NumBuyableClasses; ++i)
	{
		const ETWUnitClass Class = TW::BuyableClass(i);
		const FTWUnitStats St = TW::GetStats(Class);
		const bool bCan = !bLimit && Supplies >= St.Cost;
		const float SX = X + i * (S + G);
		const FBox2D Box(FVector2D(SX, Y), FVector2D(SX + S, Y + S));
		const bool bHover = IsHover(Box);
		DrawSlot(Portrait(Me, Class), SX, Y, S, bHover, bCan);
		DrawLabel(FString::Printf(TEXT("%d"), i + 1), SX + 6.f * U, Y + 3.f * U, FLinearColor::White, 0.8f);
		// цена
		DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.6f), SX + 4.f * U, Y + S - 17.f * U, S - 8.f * U, 13.f * U);
		DrawTex(Tex(TEXT("I_Supplies")), SX + 6.f * U, Y + S - 17.f * U, 13.f * U, 13.f * U);
		DrawLabel(FString::Printf(TEXT("%d"), St.Cost), SX + S * 0.5f + 6.f * U, Y + S - 18.f * U,
			bCan ? Gold : FLinearColor(1.f, 0.35f, 0.25f), 0.7f, true);
		AddButton(Box, Buy, i, bCan);
		if (bHover)
		{
			Hovered = i;
		}
	}
	if (Hovered >= 0)
	{
		const ETWUnitClass Class = TW::BuyableClass(Hovered);
		const FTWUnitStats St = TW::GetStats(Class);
		TArray<FString> Lines;
		Lines.Add(FString::Printf(TEXT("%s   [%d]"), TW::ClassName(Class), Hovered + 1));
		Lines.Add(FString::Printf(TEXT("Цена: %d припасов"), St.Cost));
		Lines.Add(FString::Printf(TEXT("Здоровье %d   Урон %d   Дальность %d м"), FMath::RoundToInt(St.MaxHealth), FMath::RoundToInt(St.Damage),
			FMath::RoundToInt(St.AttackRange / 100.f)));
		Lines.Add(ClassDescription(Class));
		if (bLimit)
		{
			Lines.Add(TEXT("Отряд полон!"));
		}
		else if (Supplies < St.Cost)
		{
			Lines.Add(FString::Printf(TEXT("Не хватает %d припасов"), FMath::CeilToInt(St.Cost - Supplies)));
		}
		DrawTooltip(Lines, Gold, X + Hovered * (S + G), Y - 26.f * U);
	}
}

void ATWHUD::DrawOrderSlot(const TCHAR* Icon, const TCHAR* Caption, const FString& Key, const FBox2D& Box,
	bool bHover, bool bEnabled, bool bActive, float Cooldown)
{
	const float X = Box.Min.X, Y = Box.Min.Y, S = Box.GetSize().X;
	DrawSlot(nullptr, X, Y, S, bHover, bEnabled, bActive);
	const float Side = S * 0.72f;
	DrawTex(Tex(Icon), X + (S - Side) * .5f, Y + U, Side, Side,
		bEnabled ? FLinearColor::White : FLinearColor(.44f, .43f, .40f, 1.f));
	if (Cooldown > 0.f)
	{
		DrawRect(FLinearColor(0,0,0,.60f), X+3*U, Y+3*U, S-6*U, Side*FMath::Clamp(Cooldown,0.f,1.f));
	}
	const float LabelY = Y + S - 15.f*U;
	DrawRect(FLinearColor(.055f,.043f,.029f,.96f), X+3*U, LabelY, S-6*U, 12.f*U);
	const float CaptionWidth = TextSizeF(Caption, EFont::Label, 9.5f).X;
	const float CaptionPt = 9.5f * FMath::Min(1.f, (S-7.f*U) / FMath::Max(1.f,CaptionWidth));
	DrawTextF(Caption, X+S*.5f, LabelY-U, EFont::Label, CaptionPt, bEnabled ? Parchment : Dim, 1, false);
	if (!Key.IsEmpty())
	{
		DrawTextF(Key, X+S-4*U, Y+2*U, EFont::Label, 8.f, bEnabled ? Gold : Dim, 2);
	}
}

void ATWHUD::DrawCommands(ATWGameMode* GM, ATWPlayerController* PC, float X, float Y)
{
	bool bAny = false, bShield = false, bEng = false, bMaskable = false, bMedic = false, bMedicAuto = true;
	bool bHasBayonet = false;
	int32 Nades = 0;
	uint8 Stance = 0;
	for (const TWeakObjectPtr<ATWUnit>& U0 : PC->GetSelection())
	{
		if (U0.IsValid() && U0->IsAlive())
		{
			bAny = true;
			bShield |= U0->GetUnitClass() == ETWUnitClass::Shield;
			bEng |= U0->GetUnitClass() == ETWUnitClass::Engineer;
			bHasBayonet |= U0->CanOrderBayonet();
			Nades += U0->GetGrenades();
			bMaskable |= !U0->HasNativeMask();
			Stance = U0->GetStance();
			if (U0->GetUnitClass() == ETWUnitClass::Medic)
			{
				bMedic = true;
				bMedicAuto = U0->IsMedicAuto();
			}
		}
	}
	using EM = ATWPlayerController::ETargetMode;
	const EM Mode = PC->GetTargetMode();
	struct FCmd { const TCHAR* Icon; const TCHAR* Label; FString Key; FString Tip; int32 Action; bool bEnabled; bool bActive; };
	static const TCHAR* StanceIcons[3] = { TEXT("I_StanceAuto"), TEXT("I_StanceHold"), TEXT("I_StanceDist") };
	static const TCHAR* StanceLabels[3] = { TEXT("Свободно"), TEXT("Держать"), TEXT("Дистанция") };
	static const TCHAR* StanceTips[3] = { TEXT("Поведение: на усмотрение (нажми — держать позицию)"),
		TEXT("Поведение: держать позицию — не уходят из укрытия (нажми — держать дистанцию)"),
		TEXT("Поведение: держать дистанцию — отходят от близкого врага (нажми — на усмотрение)") };
	const FCmd Cmds[] = {
		{ TEXT("I_Stop"),     TEXT("Стоп"), TWSettings::KeyName(TWSettings::KStop), TEXT("Стоп — прекратить приказ"), Stop, bAny, false },
		{ TEXT("I_Bayonet"),  TEXT("Штык"), TEXT(""), TEXT("Заколоть — выберите противника левой кнопкой. Боец подойдёт и ударит штыком."), Bayonet, bHasBayonet, Mode == EM::Bayonet },
		{ TEXT("I_Brace"),    TEXT("Упор"), TWSettings::KeyName(TWSettings::KBrace), TEXT("Упереть щит (только щитовики)"), Brace, bShield, false },
		{ TEXT("I_Grenade"),  TEXT("Граната"), TWSettings::KeyName(TWSettings::KGrenade), FString::Printf(TEXT("Граната — ЛКМ по месту, бросит ближайший (у выделенных: %d)"), Nades), Grenade, Nades > 0, Mode == EM::Grenade },
		{ TEXT("I_Sandbags"), TEXT("Мешки"), TWSettings::KeyName(TWSettings::KSandbags), FString::Printf(TEXT("Инженер: мешки с песком — укрытие (%d припасов)"), FMath::RoundToInt(ATWPlayerController::SandbagsCost)), Sandbags, bEng, Mode == EM::Sandbags },
		{ TEXT("I_Wire"),     TEXT("Проволока"), TWSettings::KeyName(TWSettings::KWire), FString::Printf(TEXT("Инженер: колючая проволока — тормозит, рвёт гулей (%d припасов)"), FMath::RoundToInt(ATWPlayerController::WireCost)), Wire, bEng, Mode == EM::Wire },
		{ TEXT("I_Army"),     TEXT("Все"), TEXT("F"), TEXT("Выделить всю армию"), SelectAll, true, false },
		{ TEXT("I_Home"),     TEXT("Отход"), TEXT("H"), TEXT("Отступить на базу"), Home, bAny, false },
		{ TEXT("I_Mask"),     TEXT("Маска"), TWSettings::KeyName(TWSettings::KMask), TEXT("Противогазы: надеть / снять (в маске меткость и обзор хуже; сами снимать не будут)"), MaskCmd, bMaskable, false },
		{ StanceIcons[Stance % 3], StanceLabels[Stance % 3], TWSettings::KeyName(TWSettings::KStance), StanceTips[Stance % 3], StanceCmd, bAny, Stance != 0 },
		{ TEXT("I_MedicAuto"), TEXT("Медик"), TWSettings::KeyName(TWSettings::KMedic), bMedicAuto ? TEXT("Медики лечат сами (нажми — стреляют со всеми)") : TEXT("Медики стреляют со всеми (нажми — лечат сами)"), MedicCmd, bMedic, bMedic && !bMedicAuto },
	};
	const float S = 46.f * U, G = 6.f * U;
	DrawTextF(TEXT("КОМАНДЫ"), X, Y - 6.f * U, EFont::Label, 8.5f, FLinearColor(0.66f, 0.58f, 0.44f), 0, false);
	const bool bShowBayonet = (GM->GetStory().GetHudMask() & FTWStoryDirector::HudBayonet) != 0;
	const int32 Columns = bShowBayonet ? 6 : 5;
	int32 SlotIndex = 0;
	for (const FCmd& Cmd : Cmds)
	{
		if (Cmd.Action == Bayonet && !bShowBayonet) { continue; }
		const float SX = X + (SlotIndex % Columns) * (S + G);
		const float SY = Y + 14.f * U + (SlotIndex / Columns) * (S + G);
		++SlotIndex;
		const FBox2D Box(FVector2D(SX, SY), FVector2D(SX + S, SY + S));
		const bool bHover = IsHover(Box);
		DrawOrderSlot(Cmd.Icon, Cmd.Label, Cmd.Key, Box, bHover, Cmd.bEnabled, Cmd.bActive, 0.f);
		if (Cmd.Action == Grenade && Nades > 0)
		{
			DrawLabel(FString::Printf(TEXT("%d"), Nades), SX + 5.f * U, SY + 2.f * U, Gold, 0.8f);
		}
		AddButton(Box, Cmd.Action, 0, Cmd.bEnabled);
		if (bHover)
		{
			HoverTip(Box, Cmd.Key.IsEmpty() ? FString(Cmd.Label) : FString::Printf(TEXT("%s   [%s]"), Cmd.Label, *Cmd.Key), Cmd.Tip);
		}
	}
}

void ATWHUD::DrawAbilities(ATWPlayerController* PC, float X, float PanelTop)
{
	TArray<ATWPlayerController::FAbilityBtn> Btns;
	PC->GetAbilityButtons(Btns);
	if (Btns.Num() == 0)
	{
		return;
	}
	const float S = 46.f * U, G = 6.f * U;
	const float W = Btns.Num() * (S + G) - G + 16.f * U;
	const float Y = PanelTop - S - 30.f * U;
	if (!Panel(TEXT("T_UI_Plate"), X - 10.f * U, Y - 24.f * U, W + 4.f * U, S + 36.f * U, 12.f * U))
	{
		DrawRect(FLinearColor(0.06f, 0.05f, 0.04f, 0.9f), X - 8.f * U, Y - 20.f * U, W, S + 30.f * U);
	}
	Blockers.Add(FBox2D(FVector2D(X - 8.f * U, Y - 20.f * U), FVector2D(X - 8.f * U + W, Y + S + 10.f * U)));
	DrawTextF(TEXT("СПОСОБНОСТИ"), X, Y - 18.f * U, EFont::Label, 8.5f, FLinearColor(0.66f, 0.58f, 0.44f), 0, false);
	for (int32 i = 0; i < Btns.Num(); ++i)
	{
		const ATWPlayerController::FAbilityBtn& A = Btns[i];
		const float SX = X + i * (S + G);
		const FBox2D Box(FVector2D(SX, Y), FVector2D(SX + S, Y + S));
		const bool bHover = IsHover(Box);
		const FString AKey = TWSettings::KeyName(TWSettings::KAbility1 + FMath::Clamp(A.Slot, 0, 4));
		DrawOrderSlot(A.Icon, A.Label, AKey, Box, bHover, A.bEnabled, A.bActive, A.Cd01);
		AddButton(Box, AbilityCmd, A.Slot, A.bEnabled);
		if (bHover)
		{
			HoverTip(Box, FString::Printf(TEXT("%s   [%s]"), A.Label, *AKey), A.Tip);
		}
	}
}

void ATWHUD::DrawFloorArrow(APlayerController* PC, const FVector& At, const FVector& Dir, float Len, float Width, const FLinearColor& Color, float Thick)
{
	const FVector D = Dir.GetSafeNormal2D();
	const FVector S(-D.Y, D.X, 0.f);
	const FVector Z(0, 0, 5.f);
	// контур стрелки: хвост — древко — наконечник
	const FVector P[7] = {
		At - D * Len * 0.5f + S * Width * 0.22f, At + D * Len * 0.1f + S * Width * 0.22f, At + D * Len * 0.1f + S * Width * 0.5f,
		At + D * Len * 0.5f, At + D * Len * 0.1f - S * Width * 0.5f, At + D * Len * 0.1f - S * Width * 0.22f,
		At - D * Len * 0.5f - S * Width * 0.22f };
	FVector2D Q[7];
	for (int32 i = 0; i < 7; ++i)
	{
		if (!PC->ProjectWorldLocationToScreen(P[i] + Z, Q[i]))
		{
			return;
		}
	}
	for (int32 i = 0; i < 7; ++i)
	{
		const FVector2D& A = Q[i];
		const FVector2D& B = Q[(i + 1) % 7];
		DrawLine(A.X, A.Y, B.X, B.Y, Color, Thick);
	}
	// заливка — несколько поперечных штрихов
	for (int32 k = 1; k < 6; ++k)
	{
		const float T = k / 6.f;
		const FVector M = At - D * Len * 0.5f + D * Len * 0.6f * T;
		FVector2D A, B;
		if (PC->ProjectWorldLocationToScreen(M + S * Width * 0.2f + Z, A) && PC->ProjectWorldLocationToScreen(M - S * Width * 0.2f + Z, B))
		{
			DrawLine(A.X, A.Y, B.X, B.Y, Color * FLinearColor(1, 1, 1, 0.45f), Thick);
		}
	}
}

void ATWHUD::DrawOrderMarkers(ATWPlayerController* PC)
{
	const double Now = GetWorld()->GetRealTimeSeconds();
	for (const ATWPlayerController::FOrderMarker& M : PC->GetOrderMarkers())
	{
		const float K = FMath::Clamp(float(Now - M.Born) / 1.1f, 0.f, 1.f);
		const float A = 1.f - K * K;
		const float Pop = 1.f + 0.6f * FMath::Pow(1.f - FMath::Min(1.f, K * 4.f), 2.f);   // выскакивает и садится
		if (M.Kind == 1)
		{
			// атака: красное кольцо-прицел на враге
			const FVector P = M.Target.IsValid() ? M.Target->GetActorLocation() : M.Pos;
			const FLinearColor Red(1.f, 0.2f, 0.12f, A);
			DrawFloorRing(PC, P, 70.f * Pop, Red, 3.f * U, 24);
			DrawFloorRing(PC, P, 40.f * Pop, Red, 2.f * U, 16);
			continue;
		}
		const FLinearColor Green = M.Kind == 3 ? FLinearColor(1.f, 0.85f, 0.25f, A) : FLinearColor(0.3f, 1.f, 0.35f, A);   // бегом — жёлтая двойная стрелка
		DrawFloorArrow(PC, M.Pos - M.Dir * 20.f * (1.f - K), M.Dir, 150.f * Pop, 90.f * Pop, Green, 3.f * U);
		if (M.Kind == 3)
		{
			DrawFloorArrow(PC, M.Pos - M.Dir * (90.f + 20.f * (1.f - K)), M.Dir, 120.f * Pop, 80.f * Pop, Green, 2.f * U);
		}
		for (const FVector& S : M.Spots)
		{
			DrawFloorRing(PC, S, 30.f * Pop, FLinearColor(0.3f, 1.f, 0.35f, A * 0.8f), 2.f * U, 14);
		}
	}
	// куда идут выделенные бойцы: пунктир от бойца до его места и кольцо с «взглядом» — видно, как встанут
	{
		const float Pulse = 0.75f + 0.25f * FMath::Sin(float(Now) * 5.f);
		for (const TWeakObjectPtr<ATWUnit>& Un : PC->GetSelection())
		{
			FVector Spot, Face;
			if (!Un.IsValid() || PC->IsCommandDragging() || !Un->GetOrderSpot(Spot, Face))
			{
				continue;
			}
			const FLinearColor C(0.35f, 1.f, 0.4f, 0.75f * Pulse);
			DrawFloorRing(PC, Spot, 30.f, C, 2.f * U, 14);
			DrawFloorDashes(PC, Un->GetActorLocation() * FVector(1, 1, 0), Spot, FLinearColor(0.35f, 1.f, 0.4f, 0.45f), 1.5f * U);
			if (!Face.IsNearlyZero())
			{
				FVector2D A, B;
				if (PC->ProjectWorldLocationToScreen(Spot + FVector(0, 0, 5), A) && PC->ProjectWorldLocationToScreen(Spot + Face * 55.f + FVector(0, 0, 5), B))
				{
					DrawLine(A.X, A.Y, B.X, B.Y, C, 2.f * U);
				}
			}
		}
	}
	if (PC->IsCommandDragging())
	{
		FVector Start, Dir;
		bool bDrag = false;
		TArray<FVector> Spots;
		TArray<bool> Cover;
		PC->GetCommandPreview(Start, Dir, bDrag, Spots, Cover);
		DrawFloorArrow(PC, Start + Dir * 40.f, Dir, bDrag ? 190.f : 130.f, 100.f, FLinearColor(0.75f, 1.f, 0.4f, 0.9f), 3.f * U);
		{
			TArray<int32> SpotOf;
			PC->AssignSpots(Spots, Dir, PC->UsesRoles(), SpotOf);
			const TArray<TWeakObjectPtr<ATWUnit>>& Sel = PC->GetSelection();
			for (int32 i = 0; i < Sel.Num(); ++i)
			{
				if (Sel[i].IsValid() && SpotOf.IsValidIndex(i) && Spots.IsValidIndex(SpotOf[i]))
				{
					DrawFloorDashes(PC, Sel[i]->GetActorLocation() * FVector(1, 1, 0), Spots[SpotOf[i]], FLinearColor(0.85f, 1.f, 0.6f, 0.4f), 1.5f * U);
				}
			}
		}
		for (int32 i = 0; i < Spots.Num(); ++i)
		{
			const bool bC = Cover.IsValidIndex(i) && Cover[i];
			// призрак бойца: кольцо и «взгляд» по стрелке; в укрытии — ярче и с двойным кольцом
			const FLinearColor C = bC ? FLinearColor(0.35f, 1.f, 0.4f, 0.95f) : FLinearColor(0.85f, 0.95f, 0.75f, 0.6f);
			DrawFloorRing(PC, Spots[i], 32.f, C, 3.f * U, 16);
			DrawFloorRing(PC, Spots[i], 8.f, C, 3.f * U, 6);
			if (bC)
			{
				DrawFloorRing(PC, Spots[i], 22.f, C, 2.f * U, 12);
			}
			FVector2D A, B;
			if (PC->ProjectWorldLocationToScreen(Spots[i] + FVector(0, 0, 5), A) && PC->ProjectWorldLocationToScreen(Spots[i] + Dir * 55.f + FVector(0, 0, 5), B))
			{
				DrawLine(A.X, A.Y, B.X, B.Y, C, 2.f * U);
			}
		}
		if (Mouse.X >= 0.f && !PC->IsRadialOpen())
		{
			const FString Lead = PC->GetLead() ? FString::Printf(TEXT("впереди — %s"), ATWPlayerController::LeadName(PC->GetLead())) : FString(TEXT("щитовики впереди"));
			DrawLabel(bDrag ? FString::Printf(TEXT("Отпусти — займут места по стрелке, %s. Рядов: %d (колесо / Z)"), *Lead, PC->RowsNow())
				: FString(TEXT("Тяни ПКМ — направление; держи на месте — строй и кто впереди")), FMath::Min(Mouse.X + 18.f * U, Canvas->ClipX - 470.f * U), Mouse.Y + 18.f * U, FLinearColor(0.85f, 1.f, 0.7f), 0.72f);
		}
	}
	// призраки у укрытий — перед каждым сектор, куда он будет стрелять
	const TArray<ATWPlayerController::FGhostSpot>& Ghosts = PC->GetGhostSpots();
	if (PC->IsHoverCoverPreview() && !Ghosts.IsEmpty() && !IsOverUI(Mouse))
	{
		const float Pulse = .5f+.5f*FMath::Sin(GetWorld()->GetRealTimeSeconds()*5.f);
		const FLinearColor Mint(.66f,1.f,.73f,.90f);
		auto CursorStroke = [&](const FVector2D& A, const FVector2D& B, float Width)
		{
			DrawLine(A.X,A.Y,B.X,B.Y,FLinearColor(.019f,.027f,.028f,.98f),(Width+2.6f)*U);
			DrawLine(A.X,A.Y,B.X,B.Y,Mint,Width*U);
		};
		FVector2D Previous;
		const FVector2D Center = Mouse;
		for (int32 I=0; I<=20; ++I)
		{
			const float Angle = 2.f*PI*I/20.f;
			const FVector2D Next = Center + FVector2D(FMath::Cos(Angle),FMath::Sin(Angle))*(8.f*U);
			if (I) CursorStroke(Previous,Next,1.6f);
			Previous = Next;
		}
		const FVector2D Tip = Center + FVector2D(0,2.f-4.f*Pulse)*U;
		CursorStroke(Tip-FVector2D(0,12)*U,Tip,2.f);
		CursorStroke(Tip-FVector2D(4,4)*U,Tip,2.f);
		CursorStroke(Tip+FVector2D(4,-4)*U,Tip,2.f);
	}
	for (const ATWPlayerController::FGhostSpot& G : Ghosts)
	{
		const FLinearColor C(0.72f, 0.95f, 0.55f, PC->IsCommandDragging() ? 0.5f : 0.35f);
		const FVector P0 = FVector(G.Pos.X, G.Pos.Y, 0.f) + G.Dir * 45.f;
		for (const float A : { -22.f, 22.f })
		{
			DrawFloorDashes(PC, P0, P0 + G.Dir.RotateAngleAxis(A, FVector::UpVector) * 620.f, C, 1.2f * U);
		}
	}
	// Число мест и приказ объединены с карточкой укрытия в FlushHoverTip:
	// строка у курсора раньше проходила по голове и оружию призрака.
}

void ATWHUD::DrawFloorDashes(APlayerController* PC, const FVector& From, const FVector& To, const FLinearColor& Color, float Thick)
{
	const float Len = FVector::Dist2D(From, To);
	const int32 N = FMath::Clamp(FMath::FloorToInt(Len / 40.f), 1, 60);
	for (int32 k = 0; k < N; ++k)
	{
		const FVector A = FMath::Lerp(From, To, (k + 0.15f) / N) + FVector(0, 0, 4.f);
		const FVector B = FMath::Lerp(From, To, (k + 0.6f) / N) + FVector(0, 0, 4.f);
		FVector2D SA, SB;
		if (PC->ProjectWorldLocationToScreen(A, SA) && PC->ProjectWorldLocationToScreen(B, SB))
		{
			DrawLine(SA.X, SA.Y, SB.X, SB.Y, Color, Thick);
		}
	}
}

void ATWHUD::DrawFloorRing(APlayerController* PC, const FVector& Center, float Radius, const FLinearColor& Color, float Thick, int32 Segments)
{
	FVector2D Prev = FVector2D::ZeroVector;
	bool bPrev = false;
	for (int32 k = 0; k <= Segments; ++k)
	{
		const float A = 2.f * PI * k / Segments;
		const FVector P = Center + FVector(FMath::Cos(A) * Radius, FMath::Sin(A) * Radius, 4.f);
		FVector2D Sc;
		const bool bOk = PC->ProjectWorldLocationToScreen(P, Sc);
		if (bOk && bPrev)
		{
			DrawLine(Prev.X, Prev.Y, Sc.X, Sc.Y, Color, Thick);
		}
		Prev = Sc;
		bPrev = bOk;
	}
}

void ATWHUD::DrawGrenades(ATWGameMode* GM, APlayerController* PC)
{
	const ATWDigGrid* Grid = Grid0.Get();
	const float T = GetWorld()->GetTimeSeconds();
	for (TActorIterator<ATWGrenade> It(GetWorld()); It; ++It)
	{
		const ATWGrenade* Gr = *It;
		if (!Gr || !Grid || !GM->IsCellVisibleToPlayer(Grid->WorldToCell(Gr->GetActorLocation())))
		{
			continue;
		}
		// без кругов зоны поражения (десяток гранат = каша из колец) — мигающий значок над гранатой,
		// чем ближе взрыв, тем чаще мигает и тем он краснее
		const float Fuse = Gr->GetFuseLeft();
		const float Blink = 0.5f + 0.5f * FMath::Sin(T * (6.f + 10.f / FMath::Max(0.3f, Fuse)));
		FVector2D Sc;
		if (PC->ProjectWorldLocationToScreen(Gr->GetActorLocation() + FVector(0, 0, 40), Sc))
		{
			const float Ic = (22.f + 4.f * Blink) * U;
			const float Hot = FMath::Clamp(1.f - Fuse / 3.f, 0.f, 1.f);
			const FLinearColor Tint(1.f, 1.f - 0.45f * Hot * Blink, 1.f - 0.6f * Hot * Blink, 0.6f + 0.4f * Blink);
			DrawTex(Tex(TEXT("I_Grenade")), Sc.X - Ic * 0.5f + 1.f, Sc.Y - Ic - 8.f * U + 1.f, Ic, Ic, FLinearColor(0.f, 0.f, 0.f, 0.5f));
			DrawTex(Tex(TEXT("I_Grenade")), Sc.X - Ic * 0.5f, Sc.Y - Ic - 8.f * U, Ic, Ic, Tint);
		}
	}
}

void ATWHUD::DrawTargeting(ATWGameMode* GM, ATWPlayerController* PC)
{
	const ATWDigGrid* Grid = Grid0.Get();
	using EM = ATWPlayerController::ETargetMode;
	const EM Mode = PC->GetTargetMode();
	if (Mode == EM::None || !Grid)
	{
		return;
	}
	FVector P;
	const bool bFloor = PC->GetMouseFloorPoint(P);
	FString Hint;
	if (Mode == EM::SbSpawn || Mode == EM::SbProp)
	{
		if (bFloor)
		{
			FVector2D S;
			if (PC->ProjectWorldLocationToScreen(P + FVector(0, 0, 4), S))
			{
				const FLinearColor Col(0.4f, 1.f, 0.5f, 0.9f);
				DrawLine(S.X - 14.f * U, S.Y, S.X + 14.f * U, S.Y, Col, 2.f * U);
				DrawLine(S.X, S.Y - 9.f * U, S.X, S.Y + 9.f * U, Col, 2.f * U);
			}
		}
		if (Mouse.X >= 0.f)
		{
			DrawLabel(PC->GetSandboxHint(), Mouse.X + 18.f * U, Mouse.Y + 18.f * U, FLinearColor(0.7f, 1.f, 0.75f), 0.75f);
		}
		return;
	}
	if (Mode == EM::Bayonet)
	{
		if (ATWUnit* Enemy = PC->BayonetTargetAt(Mouse))
		{
			DrawFloorRing(PC, Enemy->GetActorLocation(), 54.f, Gold, 2.f * U, 16);
		}
		return;
	}
	if (Mode == EM::Grenade)
	{
		Hint = TEXT("Граната: ЛКМ — куда бросить (Shift — ещё),  ПКМ / Esc — отмена");
		if (bFloor)
		{
			ATWUnit* Thrower = PC->PickThrower(P);
			const bool bReach = Thrower && FVector::Dist2D(Thrower->GetActorLocation(), P) <= 1500.f;
			const FLinearColor C = bReach ? FLinearColor(1.f, 0.55f, 0.15f, 0.9f) : FLinearColor(1.f, 0.85f, 0.3f, 0.6f);
			DrawFloorRing(PC, P, ATWGrenade::BlastRadius, C, 2.f * U);
			DrawFloorRing(PC, P, 30.f, C, 2.f * U, 12);
			FVector2D A, B;
			if (Thrower && PC->ProjectWorldLocationToScreen(Thrower->GetActorLocation() + FVector(0, 0, 120), A) && PC->ProjectWorldLocationToScreen(P, B))
			{
				// пунктир дуги броска
				for (int32 k = 0; k < 12; k += 2)
				{
					const float T0 = k / 12.f, T1 = (k + 1) / 12.f;
					const FVector W0 = FMath::Lerp(Thrower->GetActorLocation() + FVector(0, 0, 150), P, T0) + FVector(0, 0, 160.f * 4.f * T0 * (1 - T0));
					const FVector W1 = FMath::Lerp(Thrower->GetActorLocation() + FVector(0, 0, 150), P, T1) + FVector(0, 0, 160.f * 4.f * T1 * (1 - T1));
					FVector2D S0, S1;
					if (PC->ProjectWorldLocationToScreen(W0, S0) && PC->ProjectWorldLocationToScreen(W1, S1))
					{
						DrawLine(S0.X, S0.Y, S1.X, S1.Y, C, 2.f * U);
					}
				}
				if (!bReach)
				{
					Hint = TEXT("Далеко — боец подойдёт ближе и бросит.  ПКМ / Esc — отмена");
				}
			}
		}
	}
	else if (Mode == EM::Device)
	{
		static const TCHAR* Names[5] = { TEXT(""), TEXT("Капкан"), TEXT("Растяжка"), TEXT("Яма с кольями"), TEXT("Динамит") };
		const uint8 K = FMath::Clamp<uint8>(PC->GetPendingDevice(), 1, 4);
		Hint = FString::Printf(TEXT("%s: ЛКМ — куда поставить, колесо — повернуть (Shift — ещё),  ПКМ / Esc — отмена"), Names[K]);
		if (bFloor)
		{
			const FLinearColor C = K == 4 ? FLinearColor(1.f, 0.4f, 0.2f, 0.9f) : FLinearColor(0.9f, 0.85f, 0.4f, 0.9f);
			DrawFloorRing(PC, P, K == 4 ? 3.f * Grid->CellSize : 60.f, C, 2.f * U);
			DrawFloorRing(PC, P, 20.f, C, 2.f * U, 10);
			const float Yaw = PC->GetPlaceYaw(P);
			const FVector Dir = FRotator(0.f, Yaw, 0.f).Vector(), Side = FRotator(0.f, Yaw + 90.f, 0.f).Vector();
			if (K == 2)
			{
				DrawFloorDashes(PC, P - Side * 120.f, P + Side * 120.f, C, 3.f * U);   // где пройдёт проволока растяжки
			}
			DrawFloorArrow(PC, P + Dir * 45.f, Dir, 60.f, 30.f, C, 2.f * U);
		}
	}
	else if (Mode == EM::Flare || Mode == EM::Binoc || Mode == EM::Charge)
	{
		Hint = Mode == EM::Flare ? TEXT("Ракета: ЛКМ — куда пустить (до 18 м),  ПКМ / Esc — отмена")
			: Mode == EM::Binoc ? TEXT("Бинокль: ЛКМ — куда смотреть,  ПКМ / Esc — отмена")
			: TEXT("Рывок: ЛКМ — куда бежать,  ПКМ / Esc — отмена");
		const ETWUnitClass Who = Mode == EM::Charge ? ETWUnitClass::Banner : ETWUnitClass::Officer;
		const ATWUnit* Src = PC->FindSelected(Who);
		if (bFloor && Src)
		{
			const FVector From = Src->GetActorLocation() * FVector(1, 1, 0);
			const FLinearColor C = Mode == EM::Flare ? FLinearColor(1.f, 0.3f, 0.2f, 0.9f) : FLinearColor(1.f, 0.85f, 0.3f, 0.9f);
			if (Mode == EM::Flare)
			{
				DrawFloorRing(PC, P, ATWFlare::Radius, C, 2.f * U);
				DrawFloorDashes(PC, From, P, C, 2.f * U);
			}
			else if (Mode == EM::Binoc)
			{
				const FVector D = (P - From).GetSafeNormal2D();
				for (const float Ang : { -25.f, 25.f })
				{
					DrawFloorDashes(PC, From, From + D.RotateAngleAxis(Ang, FVector::UpVector) * 3200.f, C, 2.f * U);
				}
			}
			else
			{
				const FVector D = (P - From).GetSafeNormal2D();
				const float L = FMath::Min(FVector::Dist2D(From, P), Src->GetStats().MoveSpeed * 3.2f * 1.2f);
				DrawFloorArrow(PC, From + D * L * 0.5f, D, L, 70.f, C, 3.f * U);
			}
		}
	}
	else
	{
		const bool bBags = Mode == EM::Sandbags;
		const bool bSup = Mode == EM::Supply;
		const bool bMG = Mode == EM::MG;
		const float Cost = bMG ? ATWPlayerController::MGCost : (bSup ? ATWPlayerController::SupplyCost : (bBags ? ATWPlayerController::SandbagsCost : ATWPlayerController::WireCost));
		Hint = FString::Printf(TEXT("%s: ЛКМ — где строить (%d припасов), колесо — повернуть, Shift — ещё,  ПКМ / Esc — отмена"),
			bMG ? TEXT("Пулемёт (ствол — от инженера к месту)") : bSup ? TEXT("Ящик снабжения") : (bBags ? TEXT("Мешки с песком") : TEXT("Колючая проволока")), FMath::RoundToInt(Cost));
		if (bFloor)
		{
			// габарит постройки там, где курсор, и как повёрнута: зелёный — встанет, красный — нет
			const float Yaw = PC->GetPlaceYaw(P);
			const FVector2D FP = PC->GetPlaceFootprint();
			const bool bOk = Grid->CanPlaceFootprint(P, Yaw, FP.X, FP.Y) && GM->GetSupplies(PC->PlayerFaction) >= Cost;
			const FVector Fw = FRotator(0.f, Yaw, 0.f).Vector() * FP.X, Sd = FRotator(0.f, Yaw + 90.f, 0.f).Vector() * FP.Y;
			const FVector C(P.X, P.Y, Grid->CellToWorld(Grid->WorldToCell(P)).Z);
			const FLinearColor Col = bOk ? FLinearColor(0.3f, 1.f, 0.35f, 0.9f) : FLinearColor(1.f, 0.25f, 0.2f, 0.9f);
			const FVector Corners[4] = { C - Fw - Sd + FVector(0, 0, 4), C + Fw - Sd + FVector(0, 0, 4), C + Fw + Sd + FVector(0, 0, 4), C - Fw + Sd + FVector(0, 0, 4) };
			DrawFloorArrow(PC, C + Fw + Fw.GetSafeNormal() * 40.f, Fw.GetSafeNormal(), 50.f, 28.f, Col, 2.f * U);   // куда «смотрит» (стрелок за мешками — сзади)
			for (int32 k = 0; k < 4; ++k)
			{
				FVector2D S0, S1;
				if (PC->ProjectWorldLocationToScreen(Corners[k], S0) && PC->ProjectWorldLocationToScreen(Corners[(k + 1) % 4], S1))
				{
					DrawLine(S0.X, S0.Y, S1.X, S1.Y, Col, 2.f * U);
				}
			}
		}
	}
	if (Mouse.X >= 0.f)
	{
		DrawLabel(Hint, Mouse.X + 18.f * U, Mouse.Y + 18.f * U, FLinearColor(1.f, 0.9f, 0.6f), 0.75f);
	}
}

FVector2D ATWHUD::TooltipSize(const TArray<FString>& Lines) const
{
	UFont* Font = GEngine ? GEngine->GetMediumFont() : nullptr;
	const float Base = Font ? FMath::Max(6.f, static_cast<float>(Font->GetLegacySlateFontInfo().Size)) : 12.f;
	float MaxW = 0.f;
	for (int32 i = 0; i < Lines.Num(); ++i)
	{
		MaxW = FMath::Max(MaxW, i == 0 ? TextSizeF(Lines[i], EFont::Title, 13.f).X : TextSizeF(Lines[i], EFont::Body, Base * 0.78f).X);
	}
	return FVector2D(MaxW + 26.f * U, Lines.Num() * 19.f * U + 18.f * U);
}

FVector2D ATWHUD::PlaceCoverTooltip(ATWPlayerController* PC, const FVector2D& Size) const
{
	// Резервируем курсор, мешки и объём позы с оружием. Даже при развороте
	// камеры карточка выбирает сторону за пределами этой проекции.
	FBox2D Avoid(Mouse - FVector2D(28.f * U), Mouse + FVector2D(28.f * U));
	for (const ATWPlayerController::FGhostSpot& G : PC->GetGhostSpots())
	{
		const FVector Side(-G.Dir.Y, G.Dir.X, 0.f);
		for (const float Forward : { -90.f, 180.f })
		{
			for (const float Across : { -75.f, 75.f })
			{
				for (const float Height : { 0.f, 185.f })
				{
					FVector2D Point;
					if (PC->ProjectWorldLocationToScreen(G.Pos + G.Dir * Forward + Side * Across + FVector(0, 0, Height), Point))
					{
						Avoid += Point;
					}
				}
			}
		}
	}
	const float Gap = 14.f * U, Edge = 8.f * U;
	const FVector2D Candidates[] = {
		FVector2D(Avoid.Min.X - Gap - Size.X, Mouse.Y - Size.Y * 0.5f),
		FVector2D(Mouse.X - Size.X * 0.5f, Avoid.Min.Y - Gap - Size.Y),
		FVector2D(Mouse.X - Size.X * 0.5f, Avoid.Max.Y + Gap),
		FVector2D(Avoid.Max.X + Gap, Mouse.Y - Size.Y * 0.5f)
	};
	auto OverlapArea = [](const FBox2D& A, const FBox2D& B)
	{
		const double Width = FMath::Max(0.0, FMath::Min(A.Max.X, B.Max.X) - FMath::Max(A.Min.X, B.Min.X));
		const double Height = FMath::Max(0.0, FMath::Min(A.Max.Y, B.Max.Y) - FMath::Max(A.Min.Y, B.Min.Y));
		return Width * Height;
	};
	FVector2D Best = Candidates[0];
	double BestScore = TNumericLimits<double>::Max();
	for (FVector2D At : Candidates)
	{
		At.X = FMath::Clamp(At.X, double(Edge), FMath::Max(double(Edge), Canvas->ClipX - Size.X - Edge));
		At.Y = FMath::Clamp(At.Y, double(Edge), FMath::Max(double(Edge), Canvas->ClipY - Size.Y - Edge));
		const FBox2D Card(At - FVector2D(4.f * U), At + Size + FVector2D(6.f * U));
		double Score = OverlapArea(Card, Avoid) * 8.0;
		for (const FBox2D& Blocker : Blockers)
		{
			Score += OverlapArea(Card, Blocker) * 4.0;
		}
		if (Score < BestScore)
		{
			Best = At;
			BestScore = Score;
		}
	}
	return Best;
}

void ATWHUD::DrawTooltip(const TArray<FString>& Lines, const FLinearColor& TitleColor, float X, float BottomY)
{
	UFont* Font = GEngine ? GEngine->GetMediumFont() : nullptr;
	const float Base = Font ? FMath::Max(6.f, static_cast<float>(Font->GetLegacySlateFontInfo().Size)) : 12.f;
	const FVector2D Size = TooltipSize(Lines);
	const float LineH = 19.f * U, BW = Size.X, BH = Size.Y, Edge = 8.f * U;
	X = FMath::Clamp(X, Edge, FMath::Max(Edge, Canvas->ClipX - BW - Edge));
	const float Y = FMath::Clamp(BottomY - BH, Edge, FMath::Max(Edge, Canvas->ClipY - BH - Edge));
	// С107: подсказка — на листке полевой бумаги, чернилами (заголовок — красными, как на бланке телеграммы)
	const bool bPaper = Panel(TEXT("T_UI_TipPaper"), X - 3.f * U, Y - 3.f * U, BW + 9.f * U, BH + 9.f * U, 12.f * U);
	if (!bPaper && !Panel(TEXT("T_UI_Tip"), X, Y, BW, BH, 6.f * U))
	{
		DrawRect(FLinearColor(0.05f, 0.04f, 0.04f, 0.95f), X, Y, BW, BH);
		DrawFrame(X, Y, BW, BH, Gold * 0.6f, 1.f);
	}
	const FLinearColor RedInk(0.2f, 0.02f, 0.014f), Ink(0.02f, 0.015f, 0.011f);
	for (int32 i = 0; i < Lines.Num(); ++i)
	{
		if (i == 0)
		{
			DrawTextF(Lines[i], X + 13.f * U, Y + 8.f * U, EFont::Title, 13.f, bPaper ? RedInk : TitleColor, 0, !bPaper);
		}
		else
		{
			DrawTextF(Lines[i], X + 13.f * U, Y + 10.f * U + i * LineH, EFont::Body, Base * 0.78f, bPaper ? Ink : Parchment, 0, false);
		}
	}
	Blockers.Add(FBox2D(FVector2D(X, Y), FVector2D(X + BW, Y + BH)));
}

void ATWHUD::DrawMatchResult(ATWGameMode* GM, ATWPlayerController* PC)
{
	if (!GM->IsMatchOver())
	{
		return;
	}
	DrawLayer = EInputLayer::Result;
	const bool bWon = GM->GetWinner() == PC->PlayerFaction;
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.4f), 0.f, 0.f, W, H);
	DrawTex(Tex(TEXT("T_UI_Vignette")), 0.f, 0.f, W, H, FLinearColor(1.f, 1.f, 1.f, 0.9f));
	const float PW = FMath::Min(W * 0.5f, 620.f * U), PH = 236.f * U;
	const float PX = (W - PW) * 0.5f, PY = H * 0.30f;
	if (!Panel(TEXT("T_UI_Plate"), PX, PY, PW, PH, 18.f * U))
	{
		DrawRect(FLinearColor(0.08f, 0.07f, 0.06f, 0.95f), PX, PY, PW, PH);
	}
	DrawTex(Emblem(bWon ? PC->PlayerFaction : GM->GetWinner()), W * 0.5f - 34.f * U, PY - 40.f * U, 68.f * U, 68.f * U);
	DrawTextF(bWon ? TEXT("ПОБЕДА") : TEXT("ПОРАЖЕНИЕ"), W * 0.5f, PY + 34.f * U, EFont::Title, 34.f,
		bWon ? Gold : FLinearColor(0.9f, 0.22f, 0.16f), 1, true);
	DrawTex(Tex(TEXT("T_UI_Rule")), W * 0.5f - 180.f * U, PY + 92.f * U, 360.f * U, 14.f * U);
	const bool bStoryEnd = GM->IsStory() && !GM->GetStory().GetEndText().IsEmpty();
	DrawTextF(bStoryEnd ? GM->GetStory().GetEndText() : (bWon ? FString(TEXT("Шахты наши. Но цена — каждый второй.")) : FString(TEXT("Боевой дух сломлен. Отходим к выходу."))),
		W * 0.5f, PY + 112.f * U, EFont::TitleReg, 14.f, Parchment, 1, true);
	if (!PC->IsPauseMenuOpen())
	{
		const float BH = 42.f * U, Gap = 16.f * U;
		const float BW = (PW - 32.f * U - Gap) * .5f;
		const float BX = W * 0.5f - BW - Gap * 0.5f, BY = PY + PH - BH - 26.f * U;
		int32 Next = INDEX_NONE;
		if (bStoryEnd && bWon)
		{
			// сюжет: следующая миссия кампании
			const TArray<FTWStoryDirector::FEntry> List = FTWStoryDirector::ListCampaign();
			CampaignIds.Reset();
			for (int32 i = 0; i < List.Num(); ++i)
			{
				CampaignIds.Add(List[i].Id);
				if (List[i].Id == GM->GetStory().GetId() && i + 1 < List.Num())
				{
					Next = i + 1;
				}
			}
		}
		if (Next != INDEX_NONE)
		{
			MenuButton(TEXT("ДАЛЕЕ"), BX, BY, BW, BH, CampaignStart, FLinearColor(0.55f, 0.42f, 0.2f), Next);
		}
		else
		{
			MenuButton(TEXT("ЗАНОВО"), BX, BY, BW, BH, PauseRestart, FLinearColor(0.55f, 0.42f, 0.2f));
		}
		MenuButton(TEXT("В МЕНЮ"), BX + BW + Gap, BY, BW, BH, PauseMainMenu, FLinearColor(0.55f, 0.42f, 0.2f));
	}
}

void ATWHUD::DrawBigText(const FString& Text, float X, float Y, const FLinearColor& Color, float SizePx, bool bCenter, bool bBold)
{
	UFont* Medium = GEngine ? GEngine->GetMediumFont() : nullptr;
	float W0 = 0.f, H0 = 0.f;
	GetTextSize(TEXT("ЖW"), W0, H0, Medium, 1.f);
	const float SM = SizePx * U / FMath::Max(8.f, H0);
	FSlateFontInfo Info;
	{
		// заголовки — Old Standard (книжный шрифт XIX века); размер подобран как у прежнего Roboto
		UFont* MF = GEngine ? GEngine->GetMediumFont() : nullptr;
		const float Base = MF ? FMath::Max(6.f, static_cast<float>(MF->GetLegacySlateFontInfo().Size)) : 12.f;
		if (Canvas && FontInfo(bBold ? EFont::Title : EFont::TitleReg, Base * SM / FMath::Max(0.01f, U), Info))
		{
			DrawTextF(Text, X, Y, bBold ? EFont::Title : EFont::TitleReg, Base * SM / FMath::Max(0.01f, U), Color, bCenter ? 1 : 0, true);
			return;
		}
	}
	if (Canvas && TWCrispFont(SM, bBold, Info))
	{
		// заголовки и кнопки меню — жирный Roboto нужного кегля, без растягивания (и кириллица, и латиница)
		if (bCenter)
		{
			X -= TWCrispWidth(Text, Info) * 0.5f;
		}
		X = FMath::RoundToFloat(X);
		Y = FMath::RoundToFloat(Y);
		const float Off = FMath::Max(1.f, FMath::RoundToFloat(2.f * U));
		TWCrispDraw(Canvas, Text, X + Off, Y + Off, FLinearColor(0.f, 0.f, 0.f, 0.85f * Color.A), Info);
		TWCrispDraw(Canvas, Text, X, Y, Color, Info);
		return;
	}
	// запасной путь: крупный латинский текст — встроенный крупный шрифт; кириллица — средний шрифт
	bool bAscii = true;
	for (const TCHAR C : Text)
	{
		if (C > 127)
		{
			bAscii = false;
			break;
		}
	}
	UFont* Font = GEngine ? ((bAscii && SizePx >= 26.f) ? GEngine->GetLargeFont() : Medium) : nullptr;
	GetTextSize(TEXT("ЖW"), W0, H0, Font, 1.f);
	const float S = SizePx * U / FMath::Max(8.f, H0);
	if (bCenter)
	{
		float TW0 = 0.f, TH0 = 0.f;
		GetTextSize(Text, TW0, TH0, Font, S);
		X -= TW0 * 0.5f;
	}
	DrawText(Text, FLinearColor(0.f, 0.f, 0.f, 0.85f * Color.A), X + 2.f * U, Y + 2.f * U, Font, S);
	DrawText(Text, Color, X, Y, Font, S);
}

void ATWHUD::MenuButton(const FString& Text, float X, float Y, float W, float H, int32 Action, const FLinearColor& Accent, int32 Param)
{
	const FBox2D R(FVector2D(X, Y), FVector2D(X + W, Y + H));
	const bool bHover = IsHover(R);
	if (!Panel(bHover ? TEXT("T_UI_BtnHover") : TEXT("T_UI_Btn"), X, Y, W, H, 10.f * U))
	{
		DrawRect(FLinearColor(0.045f, 0.04f, 0.035f, bHover ? 0.92f : 0.72f), X, Y, W, H);
		DrawFrame(X, Y, W, H, bHover ? Gold : FLinearColor(0.34f, 0.27f, 0.17f, 0.95f), bHover ? 2.f : 1.f);
	}
	// латунная заклёпка с эмалевой вставкой цвета действия (сторона, выход и т.п.)
	const float D = 9.f * U, CX = X + 20.f * U, CY = Y + H * 0.5f;
	if (UTexture2D* Gem = Tex(TEXT("T_UI_StudGem")))
	{
		const float SD = (bHover ? 22.f : 20.f) * U;
		DrawTex(Gem, CX - SD * 0.5f, CY - SD * 0.5f, SD, SD, FLinearColor(Accent.R * 1.15f, Accent.G * 1.15f, Accent.B * 1.15f, 1.f));
		DrawTex(Tex(TEXT("T_UI_StudRing")), CX - SD * 0.5f, CY - SD * 0.5f, SD, SD);
	}
	else
	{
		DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.8f), CX - D * 0.5f - 1.f, CY - D * 0.5f - 1.f, D + 2.f, D + 2.f);
		DrawRect(FLinearColor(Accent.R, Accent.G, Accent.B, 1.f), CX - D * 0.5f, CY - D * 0.5f, D, D);
		DrawRect(FLinearColor(1.f, 1.f, 1.f, 0.25f), CX - D * 0.5f, CY - D * 0.5f, D, D * 0.4f);
	}
	const FVector2D TS = TextSizeF(Text, EFont::Title, 15.5f);
	DrawTextF(Text, X + 36.f * U + (bHover ? 4.f * U : 0.f), Y + (H - TS.Y) * 0.5f, EFont::Title, 15.5f,
		bHover ? FLinearColor(1.f, 0.92f, 0.7f) : Parchment, 0, true);
	AddButton(R, Action, Param, true);
}

void ATWHUD::DrawMainMenu(ATWGameMode* GM, ATWPlayerController* PC)
{
	MenuClock += GetWorld()->GetDeltaSeconds();
	const float W = Canvas->ClipX, H = Canvas->ClipY;

	// затемнение: плотнее слева (под текст) и по краям — виньетка
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.22f), 0.f, 0.f, W, H);
	const int32 Steps = 28;
	for (int32 i = 0; i < Steps; ++i)
	{
		const float K = 1.f - static_cast<float>(i) / Steps;
		DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.62f * K * K), W * 0.6f * i / Steps, 0.f, W * 0.6f / Steps + 1.f, H);
	}
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.5f), 0.f, 0.f, W, 26.f * U);
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.5f), 0.f, H - 26.f * U, W, 26.f * U);

	DrawTex(Tex(TEXT("T_UI_Vignette")), 0.f, 0.f, W, H, FLinearColor(1.f, 1.f, 1.f, 0.85f));
	// справа — телеграмма с фронта, текст печатается буква за буквой, сводки сменяются
	if (W > 1100.f * U && !PC->bShowCampaign && !PC->bShowAbout && !PC->bShowSettings)
	{
		const float TWd = FMath::Min(470.f * U, W * 0.31f);
		DrawTelegram(W - TWd - 70.f * U, H * 0.5f - TWd * 0.42f, TWd);
	}
	// заголовок: латунный логотип, без текстуры — крупный текст
	const float X = FMath::Min(70.f * U, W * 0.055f);
	const float BW = FMath::Min(400.f * U, W * 0.42f);
	float Y = 36.f * U;
	if (UTexture2D* Logo = Tex(TEXT("T_UI_Logo")))
	{
		const float LW = FMath::Min(BW + 22.f * U, 440.f * U);
		const float LH = LW * Logo->GetSizeY() / FMath::Max(1, Logo->GetSizeX());
		DrawTex(Logo, X - 14.f * U, Y, LW, LH);
		Y += LH + 6.f * U;
	}
	else
	{
		DrawBigText(TEXT("TUNNEL WAR"), X, Y + 18.f * U, FLinearColor(0.86f, 0.78f, 0.62f), 62.f, false);
		Y += 100.f * U;
		DrawLabel(TEXT("ОТПУСК КОРОЛЯ   ·   ДЕКРЕТ КОРОЛЕВЫ"), X + 4.f * U, Y, FLinearColor(0.64f, 0.58f, 0.49f), 1.05f, false, true);
		Y += 28.f * U;
	}
	DrawTextF(TEXT("Здесь, внизу, бог не слышит."), X + 4.f * U, Y, EFont::TitleReg, 14.f, FLinearColor(0.82f, 0.57f, 0.4f), 0, true);
	DrawTex(Tex(TEXT("T_UI_Rule")), X, Y + 28.f * U, BW, 11.f * U);

	// A menu HUD lasts until travel. Read chapter completion once on entering it.
	if (!MenuChapters.IsSet())
	{
		MenuChapters.Emplace();
		CampaignIds.Reset();
		FString CurrentChapter;
		for (const FTWStoryDirector::FEntry& Scene : FTWStoryDirector::ListCampaign())
		{
			// ch1a, ch1b, ... are consecutive scenes of a single chapter.
			const FString ChapterId = Scene.Id.LeftChop(1);
			if (ChapterId != CurrentChapter || MenuChapters->IsEmpty())
			{
				CurrentChapter = ChapterId;
				MenuChapters->Add(Scene);
				CampaignIds.Add(Scene.Id);
				continue;
			}
			auto& Chapter = MenuChapters->Last();
			if (Chapter.bDone && !Scene.bDone) { CampaignIds.Last() = Scene.Id; }
			Chapter.bDone &= Scene.bDone;
		}
	}
	const TArray<FTWStoryDirector::FEntry>& Chapters = MenuChapters.GetValue();
	const int32 NextChapter = Chapters.IndexOfByPredicate([](const FTWStoryDirector::FEntry& Chapter) { return !Chapter.bDone; });
	const bool bStart = Chapters.IsValidIndex(NextChapter);
	const float BH = 44.f * U, Gap = 8.f * U, Half = (BW - Gap) * 0.5f;
	const float PrimaryH = 76.f * U;
	Y = FMath::Min(FMath::Max(Y + 50.f * U, H * 0.32f), H - 58.f * U - PrimaryH - 5.f * BH - 8.f * Gap);
	const FBox2D Primary(FVector2D(X, Y), FVector2D(X + BW, Y + PrimaryH));
	const bool bPrimaryHover = IsHover(Primary);
	const bool bPaper = Panel(TEXT("T_UI_Paper"), X, Y, BW, PrimaryH, 13.f * U);
	if (!bPaper) { DrawRect(FLinearColor(0.68f, 0.57f, 0.38f), X, Y, BW, PrimaryH); }
	DrawRect(bPrimaryHover ? FLinearColor(0.73f, 0.3f, 0.12f) : FLinearColor(0.43f, 0.15f, 0.06f), X + 8.f * U, Y + 12.f * U, 3.f * U, PrimaryH - 24.f * U);
	const TCHAR* PrimaryText = bStart ? (NextChapter == 0 && CampaignIds[0] == Chapters[0].Id ? TEXT("Начать сюжет") : TEXT("Продолжить сюжет")) : TEXT("Выбрать главу");
	DrawTextF(PrimaryText, X + 23.f * U, Y + 9.f * U, EFont::Title, 21.f, FLinearColor(0.13f, 0.065f, 0.035f), 0, false);
	if (bStart)
	{
		DrawTextF(Chapters[NextChapter].Title, X + 24.f * U, Y + 47.f * U, EFont::Body, 12.f, FLinearColor(0.17f, 0.13f, 0.09f), 0, false);
	}
	if (bPrimaryHover) { DrawFrame(X + U, Y + U, BW - 2.f * U, PrimaryH - 2.f * U, Gold, 1.f); }
	AddButton(Primary, bStart ? CampaignStart : MenuCampaign, NextChapter, true);
	Y += PrimaryH + Gap;
	auto HalfButton = [&](const TCHAR* Label, float BX, int32 Action, bool bSelected = false)
	{
		SmallButton(Label, FBox2D(FVector2D(BX, Y), FVector2D(BX + Half, Y + BH)), Action, 0);
		if (bSelected) { DrawRect(Gold, BX + 8.f * U, Y + BH - 4.f * U, Half - 16.f * U, 2.f * U); }
	};
	HalfButton(TEXT("Главы"), X, MenuCampaign, PC->bShowCampaign);
	HalfButton(TEXT("Мир игры"), X + Half + Gap, MenuAbout, PC->bShowAbout);
	Y += BH + 2.f * Gap;
	const FLinearColor Brass(0.55f, 0.42f, 0.2f);
	HalfButton(TEXT("Сражение"), X, MenuNew);
	HalfButton(TEXT("Песочница"), X + Half + Gap, MenuSandbox);
	Y += BH + Gap;
	const bool bQD = PC->MenuSide == 1;
	MenuButton(FString::Printf(TEXT("Сторона: %s"), bQD ? TEXT("Декрет королевы") : TEXT("Отпуск короля")), X, Y, BW, BH, MenuSide,
		TW::FactionColor(bQD ? ETWFaction::QueensDecree : ETWFaction::KingsLeave));
	Y += BH + Gap;
	static const TCHAR* Diffs[3] = { TEXT("лёгкая"), TEXT("обычная"), TEXT("тяжёлая") };
	MenuButton(FString::Printf(TEXT("Сложность: %s"), Diffs[FMath::Clamp(TWSettings::Difficulty(), 0, 2)]), X, Y, BW, BH, MenuDifficulty, Brass);
	Y += BH + 2.f * Gap;
	HalfButton(TEXT("Настройки"), X, SettingsToggle);
	HalfButton(TEXT("Выход"), X + Half + Gap, MenuQuit);
	if (PC->bShowSettings)
	{
		DrawSettings(PC);
		return;   // под настройками кампания/история не рисуются и не нажимаются
	}

	DrawTextF(TEXT("F11 / Alt+Enter — полный экран"), X, H - 21.f * U, EFont::Label, 9.f, Dim, 0, false);

	if (PC->bShowCampaign)
	{
		DrawCampaign(Chapters, NextChapter);
		return;
	}
	if (!PC->bShowAbout)
	{
		return;
	}
	// панель «История»
	const float PX = W * 0.50f, PY = H * 0.075f, PW = W * 0.46f, PH = H * 0.85f;
	const bool bLorePaper = Panel(TEXT("T_UI_Paper"), PX, PY, PW, PH, 40.f * U);
	if (!bLorePaper)
	{
		DrawRect(FLinearColor(0.03f, 0.027f, 0.025f, 0.88f), PX, PY, PW, PH);
		DrawFrame(PX, PY, PW, PH, FLinearColor(0.45f, 0.35f, 0.2f), 2.f);
	}
	const FLinearColor Ink(0.13f, 0.09f, 0.05f), InkRed(0.45f, 0.07f, 0.04f);
	const float Inset = FMath::Min(36.f * U, PW * 0.075f);
	DrawTextF(TEXT("Мир игры"), PX + Inset, PY + 27.f * U, EFont::Title, 22.f, bLorePaper ? Ink : Gold, 0, !bLorePaper);
	static const TCHAR* Lore[] =
	{
		TEXT("Король ушёл в отпуск — и не вернулся."),
		TEXT("Королева издала Декрет: все шахты отныне принадлежат ей."),
		TEXT("Верные королю полки Декрета не признали, и война ушла под землю — туда, где добывали чёрную руду."),
		TEXT(""),
		TEXT("В глубине проснулось то, что спало веками: газ, от которого люди теряют душу и становятся гулями."),
		TEXT("Мёртвые встают. Живые завидуют мёртвым."),
		TEXT(""),
		TEXT("Наверху о вас давно забыли."),
		TEXT("Здесь, внизу, бог не слышит."),
		TEXT(""),
		TEXT("КАК ВОЕВАТЬ"),
		TEXT("Захватывайте точки A, B и C — они дают припасы на подкрепления."),
		TEXT("Пока у вас больше точек, боевой дух врага тает."),
		TEXT("Прячьтесь за ящиками, вагонетками и мешками — по вам труднее попасть."),
		TEXT("Укус гуля заражает: медик может вылечить, пока не поздно."),
	};
	float LY = PY + 70.f * U;
	for (const TCHAR* Line : Lore)
	{
		if (!Line[0]) { LY += 9.f * U; continue; }
		const bool bHead = FCString::Strcmp(Line, TEXT("КАК ВОЕВАТЬ")) == 0;
		const EFont Face = bHead ? EFont::Title : EFont::Body;
		const float Size = bHead ? 13.f : 11.f;
		const FLinearColor Color = bLorePaper ? (bHead ? InkRed : Ink) : (bHead ? Gold : Parchment);
		for (const FString& Row : WrapText(Line, Face, Size, PW - 2.f * Inset))
		{
			DrawTextF(Row, PX + Inset, LY, Face, Size, Color, 0, !bLorePaper);
			LY += 18.f * U;
		}
	}
}

void ATWHUD::DrawPauseMenu(ATWGameMode* GM, ATWPlayerController* PC)
{
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	DrawLayer = EInputLayer::Pause;
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.62f), 0.f, 0.f, W, H);
	DrawTex(Tex(TEXT("T_UI_Vignette")), 0.f, 0.f, W, H);
	const float PW = 400.f * U, PH = 400.f * U, PX = (W - PW) * 0.5f, PY = (H - PH) * 0.5f;
	DrawWindow(PX, PY, PW, PH, TEXT("ПАУЗА"));
	const FLinearColor Brass(0.55f, 0.42f, 0.2f);
	const float BW = PW - 60.f * U, BH = 42.f * U, Gap = 10.f * U, X = PX + 30.f * U;
	float Y = PY + 82.f * U;
	MenuButton(TEXT("ПРОДОЛЖИТЬ"), X, Y, BW, BH, PauseResume, Brass);       Y += BH + Gap;
	MenuButton(TEXT("НАЧАТЬ ЗАНОВО"), X, Y, BW, BH, PauseRestart, Brass);   Y += BH + Gap;
	MenuButton(TEXT("ГЛАВНОЕ МЕНЮ"), X, Y, BW, BH, PauseMainMenu, Brass);   Y += BH + Gap;
	MenuButton(TEXT("НАСТРОЙКИ"), X, Y, BW, BH, SettingsToggle, Brass);   Y += BH + Gap;
	MenuButton(TEXT("ВЫЙТИ ИЗ ИГРЫ"), X, Y, BW, BH, PauseQuit, FLinearColor(0.5f, 0.12f, 0.1f));
	DrawTextF(TEXT("ESC — ПРОДОЛЖИТЬ"), W * 0.5f, PY + PH - 30.f * U, EFont::Label, 8.5f, FLinearColor(0.6f, 0.53f, 0.44f), 1, false);
	if (PC->bShowSettings)
	{
		DrawSettings(PC);
	}
}

void ATWHUD::DrawSettings(ATWPlayerController* PC)
{
	// у каждой настройки свой вид — громкость ползунком с процентами, вкл/выкл переключателем,
	// выбор из нескольких — кнопками-сегментами, разрешение — стрелками. Два столбца: «Звук» и «Игра и экран».
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	const float PW = FMath::Min(940.f * U, W - 40.f), PH = FMath::Min(570.f * U, H - 16.f), PX = (W - PW) * 0.5f, PY = (H - PH) * 0.5f;
	DrawLayer = EInputLayer::Settings;
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.5f), 0.f, 0.f, W, H);
	DrawWindow(PX, PY, PW, PH, TEXT("НАСТРОЙКИ"));
	const float ColGap = 30.f * U, ColW = (PW - 52.f * U - ColGap) * 0.5f;
	const float X1 = PX + 26.f * U, X2 = X1 + ColW + ColGap;
	const float RowH = 58.f * U, Y0 = PY + 100.f * U;
	const FLinearColor Head(0.78f, 0.62f, 0.36f), Cap(0.74f, 0.68f, 0.58f), Line(0.32f, 0.26f, 0.17f, 0.9f);
	UTexture2D* Knob = Tex(TEXT("T_UI_Knob"));
	SliderRects.Reset();

	auto Caption = [&](const FString& Name, float X, float Y)
	{
		DrawTextF(Name, X + 1.f * U, Y, EFont::Label, 8.5f, Cap, 0, false);
	};
	auto DrawKnob = [&](float CX, float CY, float S, bool bHot)
	{
		if (Knob)
		{
			DrawTex(Knob, CX - S * 0.5f, CY - S * 0.5f, S, S, bHot ? FLinearColor(1.f, 0.95f, 0.85f) : FLinearColor::White);
		}
		else
		{
			DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.5f), CX - S * 0.5f + 1.5f * U, CY - S * 0.5f + 1.5f * U, S, S);
			DrawRect(bHot ? FLinearColor(0.98f, 0.82f, 0.5f) : FLinearColor(0.82f, 0.64f, 0.32f), CX - S * 0.5f, CY - S * 0.5f, S, S);
			DrawFrame(CX - S * 0.5f, CY - S * 0.5f, S, S, FLinearColor(0.2f, 0.14f, 0.07f), 1.5f * U);
		}
	};
	// громкость: ползунок (клик — сразу туда, можно тянуть), справа проценты
	auto Slider = [&](int32 Id, const TCHAR* Name, float V, float X, float Y)
	{
		Caption(Name, X, Y);
		V = FMath::Clamp(V, 0.f, 1.f);
		const float TW = ColW - 78.f * U, TH = 6.f * U, TY = Y + 31.f * U, Pad = 8.f * U;
		const FBox2D Hit(FVector2D(X, TY - 11.f * U), FVector2D(X + TW, TY + TH + 11.f * U));
		const bool bHot = IsHover(Hit) || DragSlider == Id;
		// латунный рычаг в гравированном пазу на клёпаной пластине; насечки шкалы через 10 %
		const float GC = TY + TH * 0.5f;
		if (Tex(TEXT("T_UI_Rail")) && Tex(TEXT("T_UI_Lever")))
		{
			const float RH = 30.f * U, RY = GC - RH * 0.5f, M = RH * 18.f / 40.f, In = M * 10.f / 18.f;
			Panel(TEXT("T_UI_Rail"), X - In, RY, TW + 2.f * In, RH, M);
			const float GY = RY + RH * 14.f / 40.f, GH = RH * 12.f / 40.f;
			DrawTex(Tex(TEXT("T_UI_RailFill")), X, GY, TW * V, GH, bHot ? FLinearColor(1.08f, 1.04f, 0.98f) : FLinearColor::White);
			for (int32 k = 0; k <= 10; ++k)
			{
				const float NX = X + TW * k * 0.1f, NH = (k % 5 == 0 ? 7.f : 4.f) * U;
				DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.7f), NX - 0.5f * U, RY + RH + 2.f * U, FMath::Max(1.f, U), NH);
				DrawRect(FLinearColor(0.85f, 0.66f, 0.36f, 0.55f), NX + 0.5f * U, RY + RH + 2.f * U, FMath::Max(1.f, U), NH);
			}
			UTexture2D* Lv = Tex(TEXT("T_UI_Lever"));
			const float LH = (bHot ? 46.f : 43.f) * U, LW = LH * 56.f / 88.f;
			DrawTex(Lv, X + TW * V - LW * 0.5f, GC - LH * 0.76f, LW, LH, bHot ? FLinearColor(1.1f, 1.05f, 0.95f) : FLinearColor::White);
		}
		else
		{
			DrawRect(FLinearColor(0.02f, 0.018f, 0.015f, 0.95f), X, TY, TW, TH);
			DrawRect(FLinearColor(0.72f, 0.53f, 0.24f, 1.f), X, TY, TW * V, TH);
			DrawKnob(X + TW * V, TY + TH * 0.5f, (bHot ? 20.f : 18.f) * U, bHot);
		}
		DrawTextF(FString::Printf(TEXT("%d %%"), FMath::RoundToInt(V * 100.f)), X + ColW - 2.f * U, TY - 10.f * U, EFont::Title, 12.f, V > 0.f ? Gold : Dim, 2, false);
		AddButton(FBox2D(Hit.Min - FVector2D(Pad, 0.f), Hit.Max + FVector2D(Pad, 0.f)), SettingSlider, Id, true);
		SliderRects.Add(Id, Hit);
	};
	// вкл/выкл: переключатель-«тумблер» и подпись состояния
	auto Toggle = [&](int32 Id, const TCHAR* Name, bool bOn, const TCHAR* OnTxt, const TCHAR* OffTxt, float X, float Y)
	{
		Caption(Name, X, Y);
		const float SW = 54.f * U, SH = 24.f * U, SY = Y + 20.f * U;
		const FBox2D Hit(FVector2D(X, SY), FVector2D(X + ColW, SY + SH));
		const bool bHot = IsHover(Hit);
		// тумблер на клёпаной пластине, лампа горит, когда включено
		float TxtX = X + SW + 12.f * U;
		if (UTexture2D* TT = Tex(bOn ? TEXT("T_UI_ToggleOn") : TEXT("T_UI_ToggleOff")))
		{
			const float TWd = 82.f * U, THt = TWd * 56.f / 128.f;
			DrawTex(TT, X, SY + SH * 0.5f - THt * 0.5f, TWd, THt, bHot ? FLinearColor(1.12f, 1.07f, 0.98f) : FLinearColor::White);
			TxtX = X + TWd + 12.f * U;
		}
		else
		{
			DrawRect(bOn ? FLinearColor(0.33f, 0.43f, 0.24f, 0.97f) : FLinearColor(0.05f, 0.045f, 0.04f, 0.95f), X, SY, SW, SH);
			DrawFrame(X, SY, SW, SH, bHot ? Gold : FLinearColor(0.45f, 0.36f, 0.22f, 0.95f), FMath::Max(1.f, 1.2f * U));
			DrawKnob(bOn ? X + SW - SH * 0.5f : X + SH * 0.5f, SY + SH * 0.5f, SH - 2.f * U, bHot);
		}
		DrawTextF(bOn ? OnTxt : OffTxt, TxtX, SY + 3.f * U, EFont::Title, 11.f, bOn ? FLinearColor(1.f, 0.82f, 0.48f) : Cap, 0, false);
		AddButton(Hit, SettingSet, Id * 100 + (bOn ? 0 : 1), true);
	};
	// выбор из нескольких: кнопки-сегменты, выбранная — латунная
	auto Segments = [&](int32 Id, const FString& Name, const TCHAR* const* Items, int32 N, int32 Cur, float X, float Y)
	{
		Caption(Name, X, Y);
		const float SY = Y + 20.f * U, SH = 28.f * U, CW = ColW / N;
		for (int32 k = 0; k < N; ++k)
		{
			const FBox2D R(FVector2D(X + k * CW, SY), FVector2D(X + (k + 1) * CW - 3.f * U, SY + SH));
			const bool bSel = k == Cur, bHot = !bSel && IsHover(R);
			const float RW = R.Max.X - R.Min.X;
			// клёпаные стальные пластины; выбранная — начищенная латунь с гравированной надписью
			if (Panel(bSel ? TEXT("T_UI_SegOn") : (bHot ? TEXT("T_UI_SegHover") : TEXT("T_UI_Seg")), R.Min.X, SY, RW, SH, 8.f * U))
			{
				if (bSel)
				{
					// гравировка: светлая кромка снизу + тёмная надпись (цвета линейные — тёмный берём совсем тёмным, иначе сливается с латунью)
					DrawTextF(Items[k], R.Min.X + RW * 0.5f, SY + 6.f * U + 1.f, EFont::Label, 9.f, FLinearColor(1.f, 0.9f, 0.6f, 0.22f), 1, false);
					DrawTextF(Items[k], R.Min.X + RW * 0.5f, SY + 6.f * U, EFont::Label, 9.f, FLinearColor(0.012f, 0.007f, 0.002f), 1, false);
				}
				else
				{
					DrawTextF(Items[k], R.Min.X + RW * 0.5f, SY + 6.f * U, EFont::Label, 9.f, bHot ? FLinearColor(1.f, 0.9f, 0.65f) : FLinearColor(0.74f, 0.67f, 0.56f), 1, true);
				}
			}
			else
			{
				DrawRect(bSel ? FLinearColor(0.36f, 0.26f, 0.1f, 0.97f) : (bHot ? FLinearColor(0.2f, 0.16f, 0.11f, 0.95f) : FLinearColor(0.06f, 0.05f, 0.045f, 0.92f)), R.Min.X, SY, RW, SH);
				DrawFrame(R.Min.X, SY, RW, SH, bSel ? FLinearColor(0.95f, 0.78f, 0.42f) : (bHot ? Gold : Line), FMath::Max(1.f, (bSel ? 1.6f : 1.f) * U));
				DrawTextF(Items[k], R.Min.X + RW * 0.5f, SY + 6.f * U, EFont::Label, 9.f, bSel ? FLinearColor(1.f, 0.9f, 0.62f) : (bHot ? FLinearColor(1.f, 0.9f, 0.65f) : FLinearColor(0.7f, 0.64f, 0.54f)), 1, !bSel);
			}
			if (!bSel)
			{
				AddButton(R, SettingSet, Id * 100 + k, true);
			}
		}
	};
	// длинный список (разрешение): ‹ значение ›
	auto Selector = [&](int32 Id, const TCHAR* Name, const FString& Value, float X, float Y)
	{
		Caption(Name, X, Y);
		const float SY = Y + 20.f * U, SH = 28.f * U, BW = 34.f * U;
		if (!Panel(TEXT("T_UI_Well"), X + BW + 3.f * U, SY, ColW - 2.f * BW - 6.f * U, SH, 7.f * U))
		{
			DrawRect(FLinearColor(0.04f, 0.035f, 0.03f, 0.92f), X + BW + 3.f * U, SY, ColW - 2.f * BW - 6.f * U, SH);
			DrawFrame(X + BW + 3.f * U, SY, ColW - 2.f * BW - 6.f * U, SH, Line, FMath::Max(1.f, U));
		}
		DrawTextF(Value, X + ColW * 0.5f, SY + 5.f * U, EFont::Title, 12.f, Gold, 1, false);
		for (int32 k = 0; k < 2; ++k)
		{
			const FBox2D R(FVector2D(k == 0 ? X : X + ColW - BW, SY), FVector2D(k == 0 ? X + BW : X + ColW, SY + SH));
			const bool bHot = IsHover(R);
			if (!Panel(bHot ? TEXT("T_UI_SegHover") : TEXT("T_UI_Seg"), R.Min.X, SY, BW, SH, 8.f * U))
			{
				DrawRect(bHot ? FLinearColor(0.36f, 0.26f, 0.1f, 0.97f) : FLinearColor(0.08f, 0.065f, 0.05f, 0.95f), R.Min.X, SY, BW, SH);
				DrawFrame(R.Min.X, SY, BW, SH, bHot ? Gold : FLinearColor(0.5f, 0.4f, 0.24f), FMath::Max(1.f, U));
			}
			DrawTextF(k == 0 ? TEXT("«") : TEXT("»"), R.Min.X + BW * 0.5f, SY + 2.f * U, EFont::Label, 13.f, bHot ? FLinearColor(1.f, 0.9f, 0.62f) : Gold, 1, false);
			AddButton(R, k == 0 ? SettingDec : SettingInc, Id, true);
		}
	};

	// ЗВУК
	DrawTextF(TEXT("ЗВУК"), X1, PY + 72.f * U, EFont::Label, 9.5f, Head, 0, false);
	DrawRect(Line, X1, PY + 90.f * U, ColW, FMath::Max(1.f, U));
	float Y = Y0;
	Slider(0, TEXT("Общая громкость"), TWSettings::Master(), X1, Y);       Y += RowH;
	Slider(2, TEXT("Выстрелы и взрывы"), TWSettings::Sfx(), X1, Y);        Y += RowH;
	Slider(1, TEXT("Голоса бойцов"), TWSettings::Voice(), X1, Y);          Y += RowH;
	Slider(7, TEXT("Окружение шахты"), TWSettings::Ambient(), X1, Y);      Y += RowH;
	Slider(8, TEXT("Звуки интерфейса"), TWSettings::Ui(), X1, Y);          Y += RowH;
	Toggle(9, TEXT("Субтитры реплик"), TWSettings::Subtitles(), TEXT("Показывать"), TEXT("Не показывать"), X1, Y);

	// ИГРА И ЭКРАН
	static const TCHAR* Diffs[3] = { TEXT("Лёгкая"), TEXT("Обычная"), TEXT("Тяжёлая") };
	static const TCHAR* Quals[4] = { TEXT("Низкое"), TEXT("Среднее"), TEXT("Высокое"), TEXT("Ультра") };
	static const TCHAR* Screens[2] = { TEXT("В окне"), TEXT("Весь экран") };
	static const TCHAR* FontsN[2] = { TEXT("Книжный"), TEXT("Простой") };
	static const TCHAR* Sharps[2] = { TEXT("Авто"), TEXT("Полная") };
	DrawTextF(TEXT("ИГРА И ЭКРАН"), X2, PY + 72.f * U, EFont::Label, 9.5f, Head, 0, false);
	DrawRect(Line, X2, PY + 90.f * U, ColW, FMath::Max(1.f, U));
	Y = Y0;
	Segments(3, TEXT("Сложность (со следующей игры)"), Diffs, 3, FMath::Clamp(TWSettings::Difficulty(), 0, 2), X2, Y);   Y += RowH;
	Segments(4, TEXT("Качество графики"), Quals, 4, FMath::Clamp(TWSettings::Quality(), 0, 3), X2, Y);                  Y += RowH;
	const FIntPoint Res = TWSettings::ResolutionAt(TWSettings::Resolution());
	Selector(5, TEXT("Размер окна"), FString::Printf(TEXT("%d × %d"), Res.X, Res.Y), X2, Y);                             Y += RowH;
	Segments(6, TEXT("Режим экрана"), Screens, 2, PC->IsFullscreen() ? 1 : 0, X2, Y);                                    Y += RowH;
	Segments(10, TEXT("Шрифт интерфейса"), FontsN, 2, GetFontMode() == 1 ? 0 : 1, X2, Y);                                 Y += RowH;
	Segments(11, TEXT("Чёткость картинки"), Sharps, 2, FMath::Clamp(TWSettings::Sharpness(), 0, 1), X2, Y); Y += RowH;
	MenuButton(TEXT("КЛАВИШИ"), X2, Y + 6.f * U, ColW, 40.f * U, KeysToggle, FLinearColor(0.4f, 0.32f, 0.18f));

	// ползунок тянется, пока ЛКМ зажата; отпустили — сохранить
	if (DragSlider >= 0)
	{
		const FBox2D* R = SliderRects.Find(DragSlider);
		if (R && Mouse.X >= 0.f && PC->IsInputKeyDown(EKeys::LeftMouseButton))
		{
			PC->SetSetting(DragSlider, FMath::Clamp((Mouse.X - R->Min.X) / FMath::Max(1.f, R->Max.X - R->Min.X), 0.f, 1.f), false);
		}
		else
		{
			TWSettings::Save();
			DragSlider = -1;
		}
	}
	MenuButton(TEXT("ГОТОВО"), PX + PW * 0.5f - 120.f * U, PY + PH - 60.f * U, 240.f * U, 42.f * U, SettingsToggle, FLinearColor(0.55f, 0.42f, 0.2f));
	Blockers.Add(FBox2D(FVector2D(0, 0), FVector2D(W, H)));
	if (PC->bShowKeys)
	{
		DrawKeys(PC);
	}
}

int32 ATWHUD::GetFontMode()
{
	return TWFontModeNow();
}

void ATWHUD::SetFontMode(int32 Mode)
{
	GTWFontMode = FMath::Clamp(Mode, 0, 3);
	if (GConfig)
	{
		GConfig->SetInt(TEXT("TunnelWar"), TEXT("FontMode"), GTWFontMode, GGameUserSettingsIni);
		GConfig->Flush(false, GGameUserSettingsIni);
	}
}


// проверка шрифтов и снимки экрана для проверки без человека (-twshot)


void ATWHUD::DrawFontTest()
{
	// Чёрное поле и 4 строки — по строке на каждый способ рисовать текст. Установщик считает светлые точки в полосах
	// по снимку 03_fonts.png: полоса k — от 0.30 + 0.12 k до 0.36 + 0.12 k высоты экрана, по ширине 0.08..0.92.
	if (!bFontTest || !Canvas)
	{
		return;
	}
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	DrawRect(FLinearColor::Black, 0.f, 0.f, W, H);
	const int32 Saved = GTWFontMode;
	for (int32 m = 0; m < 4; ++m)
	{
		GTWFontMode = m;
		FSlateFontInfo Info;
		const bool bHave = m == 0 || FontInfo(EFont::Body, 15.f, Info);
		if (bHave)
		{
			DrawTextF(FString::Printf(TEXT("%d  Съешь же ещё этих мягких французских булок, да выпей чаю 1920×1080"), m), W * 0.1f, H * (0.30f + 0.12f * m), EFont::Body, 15.f, FLinearColor::White, 0, false);
		}
		UE_LOG(LogTemp, Display, TEXT("TWFONTTEST mode %d font %s"), m, bHave ? TEXT("yes") : TEXT("no"));
	}
	GTWFontMode = Saved;
}

void ATWHUD::TickShots(ATWGameMode* GM, ATWPlayerController* PC)
{
	// -twshot: меню → настройки → проверка шрифтов → песочница (бой, выделение, пауза) → выход.
	// Снимки — <проект>/Saved/TWShots/*.png. Запускает установщик после сборки и Tools/TWShots.cmd.
	static int32 Mode = -1;          // -1 — не прочитано, 0 — выключено, 1 — работаем
	static int32 Step = 0;
	static double Next = 0.0;
	static bool bLoadShot = false;
	static double ShotT0 = 0.0;
	static TWeakObjectPtr<ATWUnit> MagUnit;
	static TWeakObjectPtr<ATWMachineGun> ShotMG;
	static FVector ShotCamLoc = FVector::ZeroVector;
	if (Mode < 0)
	{
		ShotT0 = FPlatformTime::Seconds();
		Mode = FParse::Param(FCommandLine::Get(), TEXT("twshot")) ? 1 : (FParse::Param(FCommandLine::Get(), TEXT("twbench")) ? 2 : 0);
		if (FParse::Param(FCommandLine::Get(), TEXT("twstoryshot")))
		{
			Mode = 3;   // снимки сюжета (глава 1 и экран загрузки главы 2)
		}
		Next = FPlatformTime::Seconds() + (Mode == 2 ? 140.0 : 6.0);
	}
	if (Mode == 2)
	{
		// -twbench — замер скорости: 2.5 минуты фонового боя ИИ против ИИ (ступени настроек) в главном меню
		// (сводки TWPerf: summary раз в 30 с пишет ATWGameMode::Tick), потом выход
		if (FPlatformTime::Seconds() >= Next)
		{
			UE_LOG(LogTemp, Display, TEXT("TWBENCH done"));
			Mode = 0;
			FPlatformMisc::RequestExit(false, TEXT("TWBench"));
		}
		return;
	}
	if (Mode == 3)
	{
		const double T = FPlatformTime::Seconds();
		if (T < Next)
		{
			return;
		}
		const FString SDir = FPaths::ProjectSavedDir() / TEXT("TWShots");
		auto SShot = [&](const TCHAR* Name) { FScreenshotRequest::RequestScreenshot(SDir / FString(Name) + TEXT(".png"), true, false); UE_LOG(LogTemp, Display, TEXT("TWSHOT %s"), Name); };
		auto SWait = [&](double S) { Next = T + S; };
		ATWCameraPawn* Cam = Cast<ATWCameraPawn>(PC->GetPawn());
		auto Look = [&](TCHAR Mark, float Zoom)
		{
			ATWDigGrid* G = GM->EnsureGrid();
			if (Cam && G && G->GetPlanMark(Mark).X >= 0)
			{
				Cam->FocusOn(G->CellToWorld(G->GetPlanMark(Mark)));
				Cam->DebugZoom(Zoom);
			}
		};
		// глава 1 (обе части) и начало главы 2; сцены, до которых игрок дошёл бы сам, ставятся отладочными действиями
		auto Dbg = [&](const TCHAR* Json) { GM->GetStory().DebugAction(*GM, Json); };
		switch (Step)
		{
		case 0: if (GM->IsMenuMode()) { PC->StartMission(TEXT("ch1a")); } Step = 1; SWait(11.0); break;
		case 1: SShot(TEXT("s01_ch1_start")); Step = 2; SWait(6.0); break;
		case 2: Look(TEXT('A'), 1400.f); Step = 3; SWait(2.0); break;
		case 3: SShot(TEXT("s02_street_pointer")); Look(TEXT('M'), 2400.f); Step = 4; SWait(2.5); break;
		case 4: SShot(TEXT("s03_market")); Look(TEXT('G'), 1100.f); Step = 5; SWait(2.0); break;
		case 5: SShot(TEXT("s04_stall")); Look(TEXT('V'), 2600.f); Step = 6; SWait(2.0); break;
		case 6: SShot(TEXT("s05_roofs")); Look(TEXT('F'), 1700.f); Step = 7; SWait(2.0); break;
		case 7:
			SShot(TEXT("s06_home_street"));
			Dbg(TEXT("{\"a\":\"sit\",\"tag\":\"ivan\",\"place\":\"T\",\"seat\":0,\"anim\":\"Civ_SitEat\"}"));
			Dbg(TEXT("{\"a\":\"sit\",\"tag\":\"mom\",\"place\":\"T\",\"seat\":3,\"anim\":\"Civ_SitPray\"}"));
			Dbg(TEXT("{\"a\":\"sit\",\"tag\":\"roma\",\"place\":\"T\",\"seat\":2,\"anim\":\"Civ_SitTalk\"}"));
			Dbg(TEXT("{\"a\":\"hold\",\"tag\":\"mom\",\"what\":\"book\"}"));
			Look(TEXT('T'), 950.f); Step = 8; SWait(2.5); break;
		case 8:
			SShot(TEXT("s07_house_table"));
			Dbg(TEXT("{\"a\":\"stand\",\"tag\":\"ivan\"}"));
			Dbg(TEXT("{\"a\":\"sit\",\"tag\":\"ivan\",\"place\":\"Q\",\"anim\":\"Civ_SitWrite\"}"));
			Dbg(TEXT("{\"a\":\"journal_unlock\"}"));
			Dbg(TEXT("{\"a\":\"complete\",\"id\":\"o1\"}"));
			Dbg(TEXT("{\"a\":\"objective\",\"id\":\"o9\",\"text\":\"Проводить отца\"}"));
			Dbg(TEXT("{\"a\":\"point\",\"on\":true,\"place\":\"F\",\"text\":\"Проводить\"}"));
			Look(TEXT('Q'), 900.f); Step = 9; SWait(1.2); break;
		case 9: SShot(TEXT("s08_write_objdone")); ToggleJournal(); Step = 10; SWait(2.5); break;
		case 10: SShot(TEXT("s09_journal")); ToggleJournal(); PC->StartMission(TEXT("ch1b")); Step = 11; SWait(17.0); break;
		case 11: SShot(TEXT("s10_ch1b_alley")); Look(TEXT('E'), 1000.f); Step = 12; SWait(2.0); break;
		case 12: SShot(TEXT("s11_ch1b_ghoul")); Look(TEXT('M'), 2600.f); Step = 13; SWait(3.0); break;
		case 13: SShot(TEXT("s12_ch1b_fires")); PC->StartMission(TEXT("ch2a")); Step = 14; SWait(12.0); break;
		case 14: SShot(TEXT("s13_ch2_loading")); Step = 15; SWait(10.0); break;
		case 15: SShot(TEXT("s14_ch2_loading_done")); GM->GetStory().ReleaseLoading(); Step = 16; SWait(8.0); break;
		case 16: SShot(TEXT("s15_ch2_bed_write")); Step = 17; SWait(9.0); break;
		case 17: SShot(TEXT("s16_ch2_officer")); Step = 18; SWait(3.0); break;
		default: Mode = 0; FPlatformMisc::RequestExit(false, TEXT("TWStoryShot")); break;
		}
		return;
	}
	if (Mode != 1)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	if (Now < Next)
	{
		return;
	}
	const FString Dir = FPaths::ProjectSavedDir() / TEXT("TWShots");
	auto Shot = [&](const TCHAR* Name)
	{
		FScreenshotRequest::RequestScreenshot(Dir / FString(Name) + TEXT(".png"), true, false);
		UE_LOG(LogTemp, Display, TEXT("TWSHOT %s"), Name);
	};
	auto Wait = [&](double S) { Next = Now + S; };
	const bool bMenu = GM->IsMenuMode();
	switch (Step)
	{
	case 0:
		// С103: снимок меню — после экрана загрузки (раньше ловился первый кадр загрузки), телеграмма успевает напечататься
		if (bMenu && (!GM->IsLoadingDone() || LoadAlpha > 0.05f) && Now - ShotT0 < 40.0)
		{
			Wait(1.0);
			break;
		}
		Step = 40; Wait(bMenu ? 4.0 : 0.1); break;
	case 40: if (bMenu) { Shot(TEXT("01_menu")); } Step = 1; Wait(1.0); break;
	case 1: PC->bShowSettings = true; Step = 2; Wait(1.5); break;
	case 2: Shot(TEXT("02_settings")); Step = 3; Wait(1.0); break;
	case 3: PC->bShowSettings = false; bFontTest = true; Step = 4; Wait(1.5); break;
	case 4: Shot(TEXT("03_fonts")); Step = 5; Wait(1.0); break;
	case 5: bFontTest = false; Step = 6; Wait(0.5); break;
	case 6: if (bMenu) { PC->StartSandbox(0); } Step = 7; Wait(1.0); break;
	case 7:
		// снимок экрана загрузки (С71), потом ждём конец загрузки уровня
		if (!bMenu && !bLoadShot && LoadAlpha > 0.9f)
		{
			bLoadShot = true;
			Shot(TEXT("03b_loading"));
			Wait(0.5);
			break;
		}
		if (bMenu || !GM->IsLoadingDone() || LoadAlpha > 0.05f)
		{
			Wait(1.0);
			break;
		}
		Step = 8; Wait(4.0); break;
	case 8: Shot(TEXT("04_hud")); Step = 9; Wait(0.5); break;
	case 9: PC->SelectAllArmy(); Step = 10; Wait(1.5); break;
	case 10: Shot(TEXT("05_select")); Step = 30; Wait(0.5); break;
	case 30:
	{
		// С103: один стрелок — видно магазин с патронами
		ATWUnit* One = nullptr;
		for (const TWeakObjectPtr<ATWUnit>& Wk : PC->GetSelection())
		{
			if (ATWUnit* Un = Wk.Get())
			{
				if (!One || (Un->GetUnitClass() == ETWUnitClass::Soldier && One->GetUnitClass() != ETWUnitClass::Soldier))
				{
					One = Un;
				}
			}
		}
		if (One)
		{
			PC->SelectOnly(One);
		}
		MagUnit = One;
		Step = 31; Wait(1.0); break;
	}
	case 31: Shot(TEXT("05b_mag")); Step = 32; Wait(0.4); break;
	// С105: выстрел (гильза вылетает) и перезарядка (обойма, патроны вдавливаются) — на снимках
	case 32: if (MagUnit.IsValid()) { MagUnit->ShotSetAmmo(2, false); } Step = 33; Wait(0.05); break;
	case 33: Shot(TEXT("05c_eject")); Step = 34; Wait(0.6); break;
	case 34: if (MagUnit.IsValid()) { MagUnit->ShotSetAmmo(0, true); } Step = 35; Wait(1.2); break;
	case 35: Shot(TEXT("05d_reload")); Step = 36; Wait(2.0); break;
	// С107: павшие (жетоны) и сообщение телеграфной лентой
	case 36:
	{
		TArray<ATWUnit*> Doomed;
		for (ATWUnit* Un : GM->GetUnits())
		{
			// С112: стрелков (солдат, инженеров) не трогаем — они нужны для снимков пулемёта дальше
			if (Un && Un->IsAlive() && Un->GetFaction() == GM->GetPlayerFaction() && Doomed.Num() < 2
				&& Un->GetUnitClass() != ETWUnitClass::Soldier && Un->GetUnitClass() != ETWUnitClass::Engineer)
			{
				Doomed.Add(Un);
			}
		}
		for (ATWUnit* Un : Doomed)
		{
			Un->TakeHit(100000.f, nullptr);
		}
		GM->PushNotice(GM->GetPlayerFaction(), TEXT("Из туннелей лезут заражённые!   [Пробел — показать]"));
		Step = 37; Wait(1.1); break;
	}
	case 37: Shot(TEXT("04b_tags")); Step = 38; Wait(0.3); break;
	// С108: подсказка на полевой бумаге — «курсор» над припасами
	case 38: ShotMouse = FVector2D(240.f * U, 26.f * U); Step = 39; Wait(0.9); break;
	case 39: Shot(TEXT("04c_tip")); Step = 41; Wait(0.3); break;
	case 41: ShotMouse = FVector2D(-1.f, -1.f); Step = 42; Wait(0.2); break;
	// С109: жетоны уезжают (уход начинается через 8.15 с после гибели)
	case 42: Step = 43; Wait(5.55); break;
	case 43: Shot(TEXT("04d_tagsout1")); Step = 44; Wait(0.3); break;
	case 44: Shot(TEXT("04e_tagsout2")); Step = 45; Wait(0.3); break;
	// С111: пулемёт — курсор «за пулемёт», приказ (значок и пунктир), стрелок сел, лента 37, смена ленты
	case 45:
	{
		ATWUnit* Gnr = nullptr;
		for (ATWUnit* Un : GM->GetUnits())
		{
			const ETWUnitClass Cl = Un ? Un->GetUnitClass() : ETWUnitClass::Ghoul;
			if (Un && Un->IsActive() && Un->GetFaction() == GM->GetPlayerFaction()
				&& (Cl == ETWUnitClass::Soldier || Cl == ETWUnitClass::Engineer || Cl == ETWUnitClass::Trapper || Cl == ETWUnitClass::Officer))
			{
				Gnr = Un;
				if (Cl == ETWUnitClass::Soldier)
				{
					break;
				}
			}
		}
		ATWDigGrid* G = GM->EnsureGrid();
		if (Gnr && G)
		{
			// С112: затишье для снимков ленты — заражённых рядом убираем (иначе стрелок в борьбе, лента не видна)
			TArray<ATWUnit*> Foes;
			for (ATWUnit* Un : GM->GetUnits())
			{
				if (Un && Un->IsAlive() && Un->GetFaction() != GM->GetPlayerFaction()
					&& FVector::Dist2D(Un->GetActorLocation(), Gnr->GetActorLocation()) < 2500.f)
				{
					Foes.Add(Un);
				}
			}
			for (ATWUnit* Un : Foes)
			{
				Un->TakeHit(100000.f, nullptr);
			}
			TArray<FIntPoint> Cells;
			G->CollectOpenCellsNear(G->WorldToCell(Gnr->GetActorLocation() + FVector(360.f, 180.f, 0.f)), 1, Cells);   // С113: подальше — видно, как идёт
			const FVector C = Cells.Num() ? G->CellToWorld(Cells[0]) : G->CellToWorld(G->WorldToCell(Gnr->GetActorLocation()));
			FActorSpawnParameters Sp;
			Sp.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			if (ATWMachineGun* MG = GetWorld()->SpawnActor<ATWMachineGun>(ATWMachineGun::StaticClass(), C, FRotator::ZeroRotator, Sp))
			{
				MG->Init(GM->GetPlayerFaction(), 25.f);
				ShotMG = MG;
			}
			PC->SelectOnly(Gnr);
			MagUnit = Gnr;
			// камера поближе (как игрок приблизит колесом до упора), потом вернём
			if (ATWCameraPawn* Cam = Cast<ATWCameraPawn>(PC->GetPawn()))
			{
				ShotCamLoc = Cam->GetActorLocation();
				Cam->FocusOn((C + Gnr->GetActorLocation()) * 0.5f);   // в кадре и боец, и пулемёт
				Cam->DebugZoom(1150.f);
			}
		}
		Step = 51; Wait(1.4); break;
	}
	case 51:
	{
		FVector2D S;
		if (ShotMG.IsValid() && PC->ProjectWorldLocationToScreen(ShotMG->GetActorLocation() + FVector(0.f, 0.f, 30.f), S))
		{
			ShotMouse = S;
		}
		Step = 46; Wait(0.5); break;
	}
	// С112: снимок запрашивается на кадр вперёд — действие после снимка делаем отдельным шагом, иначе на снимок попадает уже следующее
	case 46: Shot(TEXT("09_mg_hover")); Step = 52; Wait(0.25); break;
	case 52:
		ShotMouse = FVector2D(-1.f, -1.f);
		if (MagUnit.IsValid() && ShotMG.IsValid())
		{
			MagUnit->CommandManGun(ShotMG.Get());
		}
		Step = 47; Wait(0.9); break;
	case 47: Shot(TEXT("09a_mg_order")); Step = 57; Wait(0.25); break;
	case 57:
		if (ATWCameraPawn* Cam = Cast<ATWCameraPawn>(PC->GetPawn()))
		{
			if (ShotMG.IsValid())
			{
				Cam->FocusOn(ShotMG->GetActorLocation() + FVector(-40.f, 20.f, 0.f));
			}
			Cam->DebugZoom(900.f);
		}
		Step = 48; Wait(4.2); break;
	case 48: Shot(TEXT("09b_mg_manned")); Step = 53; Wait(0.25); break;
	case 53: if (ShotMG.IsValid()) { ShotMG->ShotSetAmmo(37); } Step = 49; Wait(0.4); break;
	case 49: Shot(TEXT("09c_mg_belt37")); Step = 54; Wait(0.25); break;
	case 54: if (ShotMG.IsValid()) { ShotMG->ShotSetAmmo(0); } Step = 50; Wait(1.0); break;     // пустая — сразу меняет ленту
	case 50: Shot(TEXT("09d_mg_beltchange")); Step = 55; Wait(1.0); break;                         // ~1.0 с: новая лента брошена
	case 55: Shot(TEXT("09e_mg_beltfeed")); Step = 56; Wait(2.6); break;                           // ~2.0 с: заправляет в приёмник
	case 56:
		Shot(TEXT("09f_mg_beltdone"));
		if (ATWCameraPawn* Cam = Cast<ATWCameraPawn>(PC->GetPawn()))
		{
			if (!ShotCamLoc.IsZero())
			{
				Cam->FocusOn(ShotCamLoc);
			}
			Cam->DebugZoom(2800.f);
		}
		Step = 11; Wait(1.2); break;
	// взрыв рядом с отрядом — серия снимков (поиск «артефакта на секунду»); второй взрыв — в ту же точку (воронка уже есть)
	case 11: PC->TWBoom(); Step = 12; Wait(0.05); break;
	case 12: Shot(TEXT("07_boom_a1")); Step = 13; Wait(0.08); break;   // С80: a2 ~0.13 с — первый кадр копоти
	case 13: Shot(TEXT("07_boom_a2")); Step = 14; Wait(0.35); break;
	case 14: Shot(TEXT("07_boom_a3")); Step = 15; Wait(0.5); break;
	case 15: Shot(TEXT("07_boom_a4")); Step = 16; Wait(1.4); break;
	case 16: Shot(TEXT("07_boom_a5")); Step = 17; Wait(2.5); break;
	case 17: PC->TWBoom(); Step = 18; Wait(0.05); break;
	case 18: Shot(TEXT("08_boom_b1")); Step = 19; Wait(0.22); break;
	case 19: Shot(TEXT("08_boom_b2")); Step = 20; Wait(0.35); break;
	case 20: Shot(TEXT("08_boom_b3")); Step = 21; Wait(0.5); break;
	case 21: Shot(TEXT("08_boom_b4")); Step = 22; Wait(1.5); break;
	case 22: PC->TogglePauseMenu(); PC->bShowSettings = true; Step = 23; Wait(1.5); break;
	case 23: Shot(TEXT("06_settings_game")); Step = 24; Wait(2.0); break;
	default:
		UE_LOG(LogTemp, Display, TEXT("TWSHOT done"));
		Mode = 0;
		FPlatformMisc::RequestExit(false, TEXT("TWShot"));
		break;
	}
}

void ATWHUD::DrawKeys(ATWPlayerController* PC)
{
	// переназначение клавиш: клик по строке — «нажмите клавишу», Esc — отмена; занятая другим действием — меняются местами
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	DrawLayer = EInputLayer::Keys;
	const int32 N = TWSettings::NumKeys;
	Buttons.Reset();   // окно модальное: кнопки меню и настроек под ним не должны ловить клики
	const float RowH = 31.f * U;
	const float PW = 620.f * U, PH = 150.f * U + RowH * N, PX = (W - PW) * 0.5f, PY = FMath::Max(10.f * U, (H - PH) * 0.5f);
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.55f), 0.f, 0.f, W, H);
	DrawWindow(PX, PY, PW, PH, TEXT("КЛАВИШИ"));
	float Y = PY + 72.f * U;
	for (int32 i = 0; i < N; ++i)
	{
		const FBox2D Row(FVector2D(PX + 20.f * U, Y), FVector2D(PX + PW - 20.f * U, Y + RowH - 4.f * U));
		const bool bHover = IsHover(Row);
		const bool bWait = PC->RebindIndex == i;
		DrawRect(bWait ? FLinearColor(0.5f, 0.36f, 0.12f, 0.8f) : (bHover ? FLinearColor(0.3f, 0.24f, 0.15f, 0.7f) : FLinearColor(0.f, 0.f, 0.f, 0.25f)),
			Row.Min.X, Row.Min.Y, Row.Max.X - Row.Min.X, Row.Max.Y - Row.Min.Y);
		DrawLabel(TWSettings::KeyLabel(i), Row.Min.X + 12.f * U, Y + 5.f * U, Parchment, 0.85f, false, false);
		const FString KeyText = bWait ? FString(TEXT("нажмите клавишу…")) : FString::Printf(TEXT("[ %s ]"), *TWSettings::KeyName(i));
		DrawLabel(KeyText, Row.Max.X - 110.f * U, Y + 5.f * U, bWait ? FLinearColor(1.f, 0.85f, 0.4f) : FLinearColor::White, 0.9f, true, false);
		AddButton(Row, KeyRebind, i, true);
		Y += RowH;
	}
	MenuButton(TEXT("ПО УМОЛЧАНИЮ"), PX + PW * 0.5f - 230.f * U, PY + PH - 62.f * U, 220.f * U, 42.f * U, KeysReset, FLinearColor(0.4f, 0.32f, 0.18f));
	MenuButton(TEXT("НАЗАД"), PX + PW * 0.5f + 10.f * U, PY + PH - 62.f * U, 220.f * U, 42.f * U, KeysToggle, FLinearColor(0.55f, 0.42f, 0.2f));
	DrawLabel(TEXT("камера WASD/QE, покупка 1-7, F, H, пробел, Esc/P — закреплены"), W * 0.5f, PY + PH - 14.f * U, FLinearColor(0.55f, 0.5f, 0.44f), 0.7f, true, false);
	Blockers.Add(FBox2D(FVector2D(0, 0), FVector2D(W, H)));
}


// Песочница


void ATWHUD::SbButton(const FString& Text, float X, float Y, float W, float H, int32 Action, int32 Param, bool bActive, const FLinearColor& Accent)
{
	const FBox2D R(FVector2D(X, Y), FVector2D(X + W, Y + H));
	const bool bHover = IsHover(R);
	// те же клёпаные пластины, что в настройках; включённое — латунь, с эмалевой меткой цвета слева
	if (Panel(bActive ? TEXT("T_UI_SegOn") : (bHover ? TEXT("T_UI_SegHover") : TEXT("T_UI_Seg")), X, Y, W, H, FMath::Min(6.f * U, H * 0.45f)))
	{
		if (bActive)
		{
			DrawRect(FLinearColor(Accent.R, Accent.G, Accent.B, 0.9f), X + 4.f * U, Y + 4.f * U, 3.f * U, H - 8.f * U);
			DrawLabel(Text, X + W * 0.5f, Y + H * 0.5f - 7.5f * U, FLinearColor(0.012f, 0.007f, 0.002f), 0.6f, true, false);
		}
		else
		{
			DrawLabel(Text, X + W * 0.5f, Y + H * 0.5f - 7.5f * U, bHover ? FLinearColor(1.f, 0.9f, 0.65f) : Parchment, 0.6f, true, true);
		}
	}
	else
	{
		DrawRect(bActive ? FLinearColor(Accent.R * 0.35f, Accent.G * 0.35f, Accent.B * 0.35f, 0.95f) : FLinearColor(0.05f, 0.045f, 0.04f, bHover ? 0.95f : 0.82f), X, Y, W, H);
		DrawFrame(X, Y, W, H, bActive ? Accent : (bHover ? Gold : FLinearColor(0.32f, 0.26f, 0.17f, 0.9f)), bActive ? 2.f : 1.f);
		DrawLabel(Text, X + W * 0.5f, Y + H * 0.5f - 7.5f * U, bActive ? FLinearColor(1.f, 0.95f, 0.8f) : (bHover ? FLinearColor(1.f, 0.9f, 0.65f) : Parchment), 0.6f, true, true);
	}
	AddButton(R, Action, Param, true);
}

void ATWHUD::DrawSandbox(ATWGameMode* GM, ATWPlayerController* PC)
{
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	const float PW = 300.f * U, Pad = 6.f * U, RowH = 20.f * U, Gap = 3.f * U;
	const float X0 = W - PW - 8.f * U, Y0 = 66.f * U;
	const FLinearColor Green(0.35f, 0.8f, 0.4f), Red(0.85f, 0.3f, 0.25f), Brass(0.75f, 0.58f, 0.28f);
	if (!PC->bSbPanel)
	{
		SbButton(TEXT("ПЕСОЧНИЦА  +"), W - 130.f * U, Y0, 122.f * U, RowH + 4.f * U, SbPanel, 0, false, Green);
		Blockers.Add(FBox2D(FVector2D(W - 130.f * U, Y0), FVector2D(W, Y0 + RowH + 4.f * U)));
		return;
	}
	const float BottomLimit = H - 140.f * U;
	float Y = Y0 + Pad;
	const float IX = X0 + Pad, IW = PW - 2.f * Pad;
	const float C3 = (IW - 2.f * Gap) / 3.f, C2 = (IW - Gap) * 0.5f;
	// фон рисуем по итоговой высоте: сначала считаем раскладку
	const float Rows = 20.f;
	const float PH = FMath::Min(Pad * 2.f + Rows * (RowH + Gap) + 4.f * 12.f * U, BottomLimit - Y0);
	if (!Panel(TEXT("T_UI_Plate"), X0 - 6.f * U, Y0 - 6.f * U, PW + 12.f * U, PH + 12.f * U, 14.f * U, FLinearColor(1.f, 1.f, 1.f, 0.96f)))
	{
		DrawRect(FLinearColor(0.02f, 0.02f, 0.018f, 0.78f), X0, Y0, PW, PH);
		DrawFrame(X0, Y0, PW, PH, FLinearColor(0.35f, 0.6f, 0.38f, 0.9f), 1.5f);
	}
	Blockers.Add(FBox2D(FVector2D(X0, Y0), FVector2D(X0 + PW, Y0 + PH)));

	auto Label = [&](const TCHAR* T)
	{
		DrawLabel(T, IX, Y, FLinearColor(0.86f, 0.72f, 0.46f), 0.62f, false, true);   // С101: латунь вместо «отладочного» зелёного
		Y += 15.f * U;
	};
	DrawLabel(TEXT("ПЕСОЧНИЦА"), IX, Y, FLinearColor(0.98f, 0.84f, 0.55f), 0.85f, false, true);
	SbButton(TEXT("—"), X0 + PW - Pad - 26.f * U, Y, 26.f * U, RowH, SbPanel, 0, false, Green);
	Y += RowH + Gap + 2.f * U;

	// создать
	Label(TEXT("Создать (ЛКМ по карте, ПКМ — хватит):"));
	static const TCHAR* Sides[3] = { TEXT("Отпуск короля"), TEXT("Декрет королевы"), TEXT("Гули") };
	for (int32 i = 0; i < 3; ++i)
	{
		const FLinearColor Acc = i == 2 ? FLinearColor(0.5f, 0.85f, 0.3f) : TW::FactionColor(i == 1 ? ETWFaction::QueensDecree : ETWFaction::KingsLeave);
		SbButton(Sides[i], IX + i * (C3 + Gap), Y, C3, RowH, SbFaction, i, PC->SbFaction == i, Acc);
	}
	Y += RowH + Gap;
	using EM = ATWPlayerController::ETargetMode;
	const bool bSpawnMode = PC->GetTargetMode() == EM::SbSpawn;
	if (PC->SbFaction == 2)
	{
		SbButton(TEXT("Гуль"), IX, Y, C3, RowH, SbSpawn, 0, bSpawnMode, Green);
		SbButton(FString::Printf(TEXT("по %d"), PC->SbCount), IX + C3 + Gap, Y, C3, RowH, SbCount, 0, PC->SbCount > 1, Brass);
		Y += 3.f * (RowH + Gap);
	}
	else
	{
		static const TCHAR* Classes[7] = { TEXT("Солдат"), TEXT("Офицер"), TEXT("Медик"), TEXT("Инженер"), TEXT("Знаменосец"), TEXT("Трапер"), TEXT("Щитовик") };
		for (int32 i = 0; i < 8; ++i)
		{
			const float BX = IX + (i % 3) * (C3 + Gap), BY = Y + (i / 3) * (RowH + Gap);
			if (i < 7)
			{
				SbButton(Classes[i], BX, BY, C3, RowH, SbSpawn, i, bSpawnMode && PC->SbClass == i, Green);
			}
			else
			{
				SbButton(FString::Printf(TEXT("по %d"), PC->SbCount), BX, BY, C3, RowH, SbCount, 0, PC->SbCount > 1, Brass);
			}
		}
		Y += 3.f * (RowH + Gap);
	}

	// предметы
	Label(TEXT("Поставить:"));
	static const TCHAR* Props[9] = { TEXT("Пулемёт"), TEXT("Капкан"), TEXT("Растяжка"), TEXT("Волчья яма"), TEXT("Динамит"), TEXT("Ракета"), TEXT("Взрыв"), TEXT("Газ"), TEXT("Мешки") };
	const bool bPropMode = PC->GetTargetMode() == EM::SbProp;
	for (int32 i = 0; i < 9; ++i)
	{
		SbButton(Props[i], IX + (i % 3) * (C3 + Gap), Y + (i / 3) * (RowH + Gap), C3, RowH, SbProp, i, bPropMode && PC->SbProp == i, Brass);
	}
	Y += 3.f * (RowH + Gap);

	// выделенные
	Label(TEXT("Выделенным бойцам:"));
	static const TCHAR* Ops[7] = { TEXT("Тяжело ранить"), TEXT("Легко ранить"), TEXT("Убить"), TEXT("Вылечить"), TEXT("Заразить"), TEXT("Оглушить"), TEXT("Удалить") };
	for (int32 i = 0; i < 7; ++i)
	{
		SbButton(Ops[i], IX + (i % 3) * (C3 + Gap), Y + (i / 3) * (RowH + Gap), C3, RowH, SbSel, i, false, i == 3 ? Green : Red);
	}
	Y += 3.f * (RowH + Gap);

	// правила
	Label(TEXT("Правила:"));
	const ATWGameMode::FSandboxRules& R = GM->Sb;
	const bool Flags[7] = { R.bHumansFight, R.bGhoulsFight, R.bEnemyAI, R.bWaves, R.bFog, R.bControlAll, R.bInfinite };
	static const TCHAR* Names[7] = { TEXT("Люди воюют"), TEXT("Гули нападают"), TEXT("ИИ противника"), TEXT("Волны гулей"), TEXT("Туман войны"), TEXT("Управлять всеми"), TEXT("Беск. припасы") };
	for (int32 i = 0; i < 7; ++i)
	{
		SbButton(FString::Printf(TEXT("%s: %s"), Names[i], Flags[i] ? TEXT("ВКЛ") : TEXT("выкл")),
			IX + (i % 2) * (C2 + Gap), Y + (i / 2) * (RowH + Gap), C2, RowH, SbToggle, i, Flags[i], Green);
	}
	Y += 4.f * (RowH + Gap);
	static const TCHAR* Speeds[4] = { TEXT("Время ×0.25"), TEXT("Время ×0.5"), TEXT("Время ×1"), TEXT("Время ×2") };
	SbButton(Speeds[FMath::Clamp(PC->SbTimeIdx, 0, 3)], IX, Y, C2, RowH, SbTime, 0, PC->SbTimeIdx != 2, Brass);
	SbButton(TEXT("Очистить карту"), IX + C2 + Gap, Y, C2, RowH, SbClear, 0, false, Red);
}


// экран загрузки


namespace
{
	struct FChapterPlate
	{
		const TCHAR* Mission;
		const TCHAR* Place;
		const TCHAR* Entry;
		const TCHAR* Illustration = nullptr;
	};

	const FChapterPlate* ChapterPlate(const FString& Id)
	{
		static const FChapterPlate Plates[] = {
			{ TEXT("ch1a"), TEXT("Шахтёрский квартал"), TEXT("До обеда Иван успеет сбегать на рынок. Сегодня отец возвращается со смены.") },
			{ TEXT("ch1b"), TEXT("Улицы цитадели"), TEXT("Дом остался за спиной. Среди обвалов Иван ищет дорогу к своим.") },
			{ TEXT("ch2a"), TEXT("Учебный полигон"), TEXT("Три года спустя. Сегодня Иван впервые отвечает за действия целого отделения.") },
			{ TEXT("ch2b"), TEXT("Столовая гарнизона"), TEXT("За вечерней похлёбкой говорят о станции Март. До отбоя ещё есть время записать день.") },
			{ TEXT("ch3a"), TEXT("Цитадель королевы"), TEXT("Пятнадцать лет спустя Софья всё ещё помнит, как мать звала её с улицы домой.") },
			{ TEXT("ch3b"), TEXT("Церковь Розы II"), TEXT("Сёстры уже спят. В дальнем конце коридора под дверью видна полоска света.") },
			{ TEXT("ch3c"), TEXT("Станция Март"), TEXT("В лазарете готовят койки. С путей уже несут первых раненых.") },
			{ TEXT("ch5a"), TEXT("Стена Марии Первой"), TEXT("Передние вагоны идут на прорыв. Витя оставил место у окна."), TEXT("T_UI_StationLoading") },
			{ TEXT("ch5b"), TEXT("Под стеной Марии"), TEXT("За насосной ещё горит свет. По ту сторону двери слышны шаги."), TEXT("T_UI_Load1") },
			{ TEXT("ch5c"), TEXT("Запасной путь"), TEXT("У разбитых ворот остался хвост состава. В двери ещё ждут людей."), TEXT("T_UI_StationLoading") }
		};
		for (const auto& Plate : Plates) { if (Id == Plate.Mission) { return &Plate; } }
		return nullptr;
	}
}

void ATWHUD::DrawLoading(ATWGameMode* GM, ATWPlayerController* PC)
{
	const bool bTravel = PC->IsTravelPending();
	const bool bReading = !bTravel && GM->IsStory() && GM->GetStory().IsHoldingForLoading();
	const bool bShowArrival = GM->IsStory() && ChapterPlate(GM->GetStory().GetId()) && LoadIllustrationTime < .85f && LoadClock < 4.f;
	const bool bReady = !bShowArrival && GM->IsLoadingDone() && (GM->IsMenuMode() || LoadWriteClock > 0.f || !GM->IsShaderBusy() || LoadClock >= 15.f);
	// Drawing the newly staged scene can enqueue a shader on the following render frame.
	bool bWaitingForOpening = false;
	if (LoadAlpha > 0.f && !bTravel && GM->GetStory().HasStoryFlag(TEXT("opening_shot_ready")))
	{
		constexpr uint8 SettledFrames = 4;
		if (!GM->IsLoadingDone() || GM->IsShaderBusy()) OpeningReadyFrames = 0;
		else if (OpeningReadyFrames < SettledFrames) ++OpeningReadyFrames;
		bWaitingForOpening = OpeningReadyFrames < SettledFrames;
	}
	if (bTravel || bReading || bWaitingForOpening) { LoadAlpha = 1.f; }
	else if (bReady) { LoadAlpha = FMath::Max(0.f, LoadAlpha - GetWorld()->GetDeltaSeconds() / 0.45f); }
	if (LoadAlpha <= 0.f) { return; }
	DrawLayer = EInputLayer::Loading;

	// When the reader closes the chapter introduction, dissolve that same page into the scene.
	if (!bTravel && ((bReading && GM->IsLoadingDone() && !bShowArrival) || LoadWriteClock > 0.f))
	{
		DrawNotebookLoading(GM, PC);
		return;
	}

	const int32 Kind = bTravel ? PC->GetTravelKind() : (GM->IsMenuMode() ? 0 : GM->IsStory() ? 3 : GM->IsSandbox() ? 2 : 1);
	const bool bStation = Kind == 0 || Kind == 3;
	const FString Mission = Kind == 3 ? (bTravel ? PC->GetTravelMission() : GM->GetStory().GetId()) : FString();
	const FChapterPlate* Plate = ChapterPlate(Mission);
	if (LoadArt < 0) { LoadArt = FMath::RandRange(0, 3); }
	const float W = Canvas->ClipX, H = Canvas->ClipY, A = LoadAlpha;
	DrawRect(FLinearColor(0.027f, 0.022f, 0.018f, A), 0, 0, W, H);
	UTexture2D* Art = Plate ? Tex(Plate->Illustration ? FString(Plate->Illustration) : TEXT("T_UI_Chapter_") + Mission)
		: Tex(bStation ? FString(TEXT("T_UI_StationLoading")) : FString::Printf(TEXT("T_UI_Load%d"), LoadArt));
	if (Art && !Art->IsFullyStreamedIn())
	{
		Art->SetForceMipLevelsToBeResident(5.f);
		Art = nullptr;
	}
#if WITH_EDITOR
	if (Art && Art->IsDefaultTexture()) { Art = nullptr; }
#endif
	if (Art)
	{
		if (!bTravel && Plate) { LoadIllustrationTime += GetWorld()->GetDeltaSeconds(); }
		const float TextureAspect = float(Art->GetSizeX()) / FMath::Max(1, Art->GetSizeY());
		const float Aspect = W / FMath::Max(1.f, H);
		const float Zoom = 1.f / (1.f + 0.003f * FMath::Min(LoadClock, 7.f));
		const float UW = Zoom * FMath::Min(1.f, Aspect / TextureAspect);
		const float VH = Zoom * FMath::Min(1.f, TextureAspect / Aspect);
		DrawTexture(Art, 0, 0, W, H, (1.f - UW) * .5f, (1.f - VH) * .5f, UW, VH,
			FLinearColor(1.f, 1.f, 1.f, A), BLEND_Translucent);
	}

	

	const float Pad = FMath::Min(W * 0.055f, 56.f * U);
	const float Footer = H - 116.f * U;
	for (int32 i = 0; i < 24; ++i)
	{
		const float K = (i + 1.f) / 24.f;
		DrawRect(FLinearColor(.025f,.019f,.014f,.94f * K * K * A), 0.f,
			Footer - (24-i) * 3.f * U, W, 3.f * U + 1.f);
	}
	DrawRect(FLinearColor(.025f,.019f,.014f,.94f * A), 0, Footer, W, H - Footer);
	UTexture2D* Logo = Tex(TEXT("T_UI_Logo"));
	if (Logo && !Plate)
	{
		const float LW = FMath::Min(265.f * U, W * 0.33f);
		DrawTex(Logo, Pad, 28.f * U, LW, LW * Logo->GetSizeY() / FMath::Max(1,Logo->GetSizeX()), FLinearColor(1.f,1.f,1.f,A));
	}

	const float WatchW = 60.f * U;
	const float TextX = Pad + WatchW + 18.f * U;
	DrawPocketWatch(Pad, Footer + 8.f * U, WatchW, 310.f, 46.f, LoadClock * 6.f, A);
	const TCHAR* const ModeTitles[] = { TEXT("Главное меню"), TEXT("Сражение"), TEXT("Песочница") };
	const FString Title = Kind == 3 ? (bTravel ? PC->GetTravelTitle() : GM->GetStory().GetTitle())
		: FString(ModeTitles[FMath::Clamp(Kind, 0, 2)]);
	const FLinearColor Brass(.79f,.61f,.36f,A), Paper(.95f,.90f,.78f,A);
	const bool bWide = W >= 810.f * U;
	const float RightX = W * .56f;
	const float LabelW = (bWide ? RightX - 22.f * U : W - Pad) - TextX;
	const FString Heading = Plate ? FString(Plate->Place) : Title;
	const float TitleSize = 22.f * FMath::Min(1.f, LabelW / FMath::Max(1.f, TextSizeF(Heading,EFont::Title,22.f).X));
	DrawTextF(Plate ? Title : FString(TEXT("ЗАГРУЗКА")), TextX, Footer + 11.f * U, EFont::Label, 9.5f, Brass, 0, false);
	DrawTextF(Heading, TextX, Footer + 32.f * U, EFont::Title, TitleSize, Paper, 0, false);

	if (bWide)
	{
		const TCHAR* Hint = Plate ? Plate->Entry : Kind == 3 ? TEXT("Во время главы можно открыть меню клавишей Esc.")
			: Kind == 2 ? TEXT("Выбирайте бойцов и предметы на панели песочницы.")
			: Kind == 1 ? TEXT("Колесо мыши приближает и отдаляет камеру.") : TEXT("");
		const auto Lines = WrapText(Hint, EFont::TitleReg, 12.f, W - Pad - RightX);
		for (int32 i = 0; i < Lines.Num(); ++i)
		{
			DrawTextF(Lines[i], RightX, Footer + (33.f + 22.f * i) * U, EFont::TitleReg, 12.f, Paper, 0, false);
		}
	}
	const float BX = Pad, BW = W - 2.f * Pad, BY = H - 22.f * U, BH = FMath::Max(1.f, 2.f * U);
	DrawRect(FLinearColor(.29f,.23f,.16f,A), BX,BY,BW,BH);
	const float Progress = bTravel ? -1.f : GM->GetPreloadProgress();
	if (Progress >= 0.f)
	{
		DrawRect(Brass, BX,BY,BW * Progress,BH);
	}
	else
	{
		const float Phase = 0.5f - 0.5f * FMath::Cos(LoadClock * 1.8f);
		DrawRect(Brass, BX + BW * .88f * Phase, BY,BW * .12f,BH);
	}
#if !UE_BUILD_SHIPPING
	// Travel may show only a few frames. Capture the actual rendered plate before the world changes.
	static const bool bCaptureLoading = FParse::Param(FCommandLine::Get(), TEXT("twloadingcapture"))
		&& !FPaths::IsSamePath(FPaths::ProjectUserDir(), FPaths::ProjectDir());
	if (bCaptureLoading && A > .80f && Art && !FScreenshotRequest::IsScreenshotRequested())
	{
		const uint8 PhaseBit = bTravel ? 2 : 1;
		if ((CapturedLoadingPhases & PhaseBit) == 0)
		{
			const FString Dir = FPaths::ProjectSavedDir() / TEXT("TWShots");
			IFileManager::Get().MakeDirectory(*Dir, true);
			const FString Destination = Plate ? Mission : FString::FromInt(Kind);
			const FString Name = FString::Printf(TEXT("loading_%s_%s.png"), bTravel ? TEXT("depart") : TEXT("arrive"), *Destination);
			FScreenshotRequest::RequestScreenshot(Dir / Name, true, false);
			CapturedLoadingPhases |= PhaseBit;
		}
	}
#endif
}


// сюжет

TArray<FString> ATWHUD::WrapText(const FString& Text, EFont F, float Pt, float MaxW) const
{
	TArray<FString> Out;
	TArray<FString> Paras;
	Text.ParseIntoArray(Paras, TEXT("\n"), false);
	for (const FString& Para : Paras)
	{
		TArray<FString> Words;
		Para.ParseIntoArrayWS(Words);
		FString Line;
		for (const FString& Wd : Words)
		{
			const FString Try = Line.IsEmpty() ? Wd : Line + TEXT(" ") + Wd;
			if (!Line.IsEmpty() && TextSizeF(Try, F, Pt).X > MaxW)
			{
				Out.Add(Line);
				Line = Wd;
			}
			else
			{
				Line = Try;
			}
		}
		Out.Add(Line);
	}
	return Out;
}

void ATWHUD::DrawCampaign(const TArray<FTWStoryDirector::FEntry>& Chapters, int32 NextChapter)
{
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	const float PX = W * 0.50f, PW = W * 0.46f;
	const float RowH = FMath::Min(66.f * U, (H * 0.78f - 110.f * U) / FMath::Max(1, Chapters.Num()));
	const float PH = 110.f * U + FMath::Max(1, Chapters.Num()) * RowH, PY = (H - PH) * 0.5f;
	const bool bPaper = Panel(TEXT("T_UI_Paper"), PX, PY, PW, PH, 40.f * U);
	if (!bPaper)
	{
		DrawRect(FLinearColor(0.03f, 0.027f, 0.025f, 0.88f), PX, PY, PW, PH);
	}
	const FLinearColor Ink(0.13f, 0.09f, 0.05f), InkRed(0.45f, 0.07f, 0.04f);
	const float Inset = FMath::Min(32.f * U, PW * 0.075f);
	DrawTextF(TEXT("Главы"), PX + Inset, PY + 25.f * U, EFont::Title, 22.f, bPaper ? Ink : Gold, 0, !bPaper);
	float Y = PY + 78.f * U;
	DrawRect(bPaper ? InkRed : Gold, PX + Inset, Y - 9.f * U, PW - 2.f * Inset, U);
	if (Chapters.IsEmpty())
	{
		DrawTextF(TEXT("Главы кампании недоступны."), PX + Inset, Y, EFont::Body, 12.f, bPaper ? Ink : Parchment, 0, false);
		return;
	}
	for (int32 i = 0; i < Chapters.Num(); ++i)
	{
		const FTWStoryDirector::FEntry& Chapter = Chapters[i];
		const bool bOpen = Chapter.bStandalone || i == 0 || Chapters[i - 1].bDone;
		const FBox2D Row(FVector2D(PX + Inset, Y), FVector2D(PX + PW - Inset, Y + RowH - 3.f * U));
		if (bOpen && (IsHover(Row) || i == NextChapter))
		{
			const bool bOver = IsHover(Row);
			DrawRect(FLinearColor(0.42f, 0.25f, 0.1f, bOver ? 0.27f : 0.13f), Row.Min.X, Row.Min.Y, Row.GetSize().X, Row.GetSize().Y);
			DrawRect(bPaper ? InkRed : Gold, Row.Min.X, Row.Min.Y + 4.f * U, 2.f * U, Row.GetSize().Y - 8.f * U);
		}
		const float TX = Row.Min.X + 12.f * U;
		const FLinearColor TitleColor = bPaper ? (bOpen ? Ink : FLinearColor(0.30f, 0.25f, 0.19f)) : Parchment;
		const float TitleWidth = TextSizeF(Chapter.Title, EFont::Title, 15.5f).X;
		const float TitlePt = 15.5f * FMath::Min(1.f, static_cast<float>((Row.GetSize().X - 24.f * U) / FMath::Max(1.f, TitleWidth)));
		DrawTextF(Chapter.Title, TX, Y + 5.f * U, EFont::Title, TitlePt, TitleColor, 0, !bPaper);
		const TCHAR* Status = !bOpen ? TEXT("Закрыта") : (Chapter.bDone ? TEXT("Пройдена · сыграть снова") : (CampaignIds[i] == Chapter.Id ? TEXT("Начать главу") : TEXT("Продолжить главу")));
		DrawTextF(Status, TX, Y + RowH * 0.53f, EFont::Body, 11.f, bPaper ? (bOpen ? InkRed : TitleColor) : Dim, 0, false);
		DrawRect(FLinearColor(0.32f, 0.23f, 0.15f, 0.45f), Row.Min.X, Y + RowH - U, Row.GetSize().X, U);
		AddButton(Row, CampaignStart, i, bOpen);
		Y += RowH;
	}
}

void ATWHUD::DrawStory(ATWGameMode* GM, ATWPlayerController* PC)
{
	if (!GM || !GM->IsStory())
	{
		return;
	}
	FTWStoryDirector& St = GM->GetStory();
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	// задачи — записка от руки слева сверху; новая появляется, выполненная зачёркивается и уходит
	if (!St.IsCinema() && St.GetObjectives().Num() > 0)
	{
		const float Top = (St.GetHudMask() & FTWStoryDirector::HudTop) ? 64.f * U : 14.f * U;
		const float X = 18.f * U, PadX = 22.f * U, LineH = 30.f * U, Pt = 15.5f;
		float NoteW = 250.f * U;
		for (const FTWStoryObjective& O : St.GetObjectives())
		{
			NoteW = FMath::Max(NoteW, TextSizeF(O.Text, EFont::Hand, Pt).X + PadX * 2.f + 34.f * U);
		}
		NoteW = FMath::Min(NoteW, W * 0.42f);
		float Rows = 0.f;
		for (const FTWStoryObjective& O : St.GetObjectives())
		{
			const float Out = O.DoneAge > 2.4f ? FMath::Clamp(1.f - (O.DoneAge - 2.4f) / 0.8f, 0.f, 1.f) : 1.f;
			Rows += FMath::Clamp(O.Age / 0.35f, 0.f, 1.f) * Out;
		}
		const float NoteH = 46.f * U + Rows * LineH + 10.f * U;
		const FLinearColor Ink(0.16f, 0.1f, 0.06f), InkDone(0.22f, 0.32f, 0.14f), InkFail(0.5f, 0.1f, 0.06f);
		const bool bPaper = Panel(TEXT("T_UI_Paper"), X, Top, NoteW, NoteH, 22.f * U);
		if (!bPaper)
		{
			DrawRect(FLinearColor(0.82f, 0.76f, 0.62f, 0.95f), X, Top, NoteW, NoteH);
		}
		DrawTextF(TEXT("Что делать"), X + PadX, Top + 10.f * U, EFont::Hand, 13.f, FLinearColor(0.45f, 0.1f, 0.05f), 0, false);
		float Y = Top + 38.f * U;
		for (const FTWStoryObjective& O : St.GetObjectives())
		{
			const float In = FMath::Clamp(O.Age / 0.6f, 0.f, 1.f);
			const float Out = O.DoneAge > 2.4f ? FMath::Clamp(1.f - (O.DoneAge - 2.4f) / 0.8f, 0.f, 1.f) : 1.f;
			const float A = In * Out;
			if (A <= 0.01f)
			{
				continue;
			}
			FString T = O.Text;
			if (O.State == 0 && O.TimeLeft >= 0.f)
			{
				const int32 Sec = FMath::CeilToInt(O.TimeLeft);
				T += FString::Printf(TEXT("  %d:%02d"), Sec / 60, Sec % 60);
			}
			// «пишется»: буквы появляются слева направо
			const int32 NChars = FMath::Clamp(FMath::CeilToInt(T.Len() * FMath::Clamp(O.Age / 0.9f, 0.f, 1.f)), 0, T.Len());
			const FString Shown = T.Left(NChars);
			const FLinearColor C = O.State == 1 ? InkDone : (O.State == 2 ? InkFail : Ink);
			const float BX = X + PadX, BY = Y + 7.f * U, BS = 13.f * U;
			// квадратик-галочка
			DrawRect(FLinearColor(C.R, C.G, C.B, 0.85f * A), BX, BY, BS, 1.6f * U);
			DrawRect(FLinearColor(C.R, C.G, C.B, 0.85f * A), BX, BY + BS, BS, 1.6f * U);
			DrawRect(FLinearColor(C.R, C.G, C.B, 0.85f * A), BX, BY, 1.6f * U, BS);
			DrawRect(FLinearColor(C.R, C.G, C.B, 0.85f * A), BX + BS, BY, 1.6f * U, BS + 1.6f * U);
			if (O.State == 1)
			{
				const float K = FMath::Clamp(O.DoneAge / 0.35f, 0.f, 1.f);
				const FVector2D P0(BX + 2.f * U, BY + BS * 0.55f), P1(BX + BS * 0.45f, BY + BS - 1.f * U), P2(BX + BS + 5.f * U, BY - 5.f * U);
				const FVector2D Mid = FMath::Lerp(P0, P1, FMath::Min(1.f, K * 2.f));
				DrawLine(P0.X, P0.Y, Mid.X, Mid.Y, FLinearColor(InkDone.R, InkDone.G, InkDone.B, A), 2.4f * U);
				if (K > 0.5f)
				{
					const FVector2D End = FMath::Lerp(P1, P2, (K - 0.5f) * 2.f);
					DrawLine(P1.X, P1.Y, End.X, End.Y, FLinearColor(InkDone.R, InkDone.G, InkDone.B, A), 2.4f * U);
				}
			}
			else if (O.State == 2)
			{
				DrawLine(BX + 2.f * U, BY + 2.f * U, BX + BS - 1.f * U, BY + BS - 1.f * U, FLinearColor(InkFail.R, InkFail.G, InkFail.B, A), 2.2f * U);
				DrawLine(BX + BS - 1.f * U, BY + 2.f * U, BX + 2.f * U, BY + BS - 1.f * U, FLinearColor(InkFail.R, InkFail.G, InkFail.B, A), 2.2f * U);
			}
			const float TX = BX + BS + 12.f * U;
			DrawTextF(Shown, TX, Y, EFont::Hand, Pt, FLinearColor(C.R, C.G, C.B, A), 0, false);
			if (O.State != 0)
			{
				// зачёркивание чернилами, слева направо
				const float TWd = TextSizeF(T, EFont::Hand, Pt).X;
				const float K = FMath::Clamp((O.DoneAge - 0.25f) / 0.5f, 0.f, 1.f);
				const float LY = Y + 15.f * U;
				DrawLine(TX - 3.f * U, LY + 1.f * U, TX - 3.f * U + (TWd + 6.f * U) * K, LY - 1.f * U, FLinearColor(C.R, C.G, C.B, 0.9f * A), 2.f * U);
			}
			else if (O.Age < 1.6f)
			{
				// новая задача: тёплая подсветка
				const float G = 1.f - O.Age / 1.6f;
				DrawRect(FLinearColor(1.f, 0.85f, 0.35f, 0.22f * G), X + 6.f * U, Y - 2.f * U, NoteW - 12.f * U, LineH);
			}
			Y += LineH * FMath::Clamp(O.Age / 0.35f, 0.f, 1.f) * Out;
		}
		Blockers.Add(FBox2D(FVector2D(X, Top), FVector2D(X + NoteW, Top + NoteH)));
	}
	const FTWHudButton* Ability = Buttons.FindByPredicate([](const FTWHudButton& B) { return B.Action == AbilityCmd; });
	const float Left = MinimapRect.bIsValid ? MinimapRect.Min.X + 64.f * U : 12.f * U;
	const float Right = Ability ? Ability->Rect.Min.X - 18.f * U : W - 12.f * U;
	const float MessageWidth = FMath::Min3(W * .78f, 820.f * U, Right - Left);
	const float MessageCenter = FMath::Clamp(W * .5f, Left + MessageWidth * .5f, Right - MessageWidth * .5f);
	const FTWStoryLine* Line = St.GetLine();
	const TArray<FString> DialogueRows = Line ? WrapText(Line->Text, EFont::Body, 13.f, MessageWidth - 91.f * U) : TArray<FString>();
	const float DialogueHeight = Line ? FMath::Max(68.f, 37.f + DialogueRows.Num() * 19.f) * U : 0.f;
	const float HintBottom = StoryTextBottom - (Line ? DialogueHeight + 5.f * U : 0.f);
	const bool bHasHint = St.GetHintTime() > 0.f && !St.GetHint().IsEmpty();
	const TArray<FString> HintRows = bHasHint ? WrapText(St.GetHint(), EFont::Body, 12.f, MessageWidth - 36.f * U) : TArray<FString>();
	const float HintH = bHasHint ? (14.f + 19.f * HintRows.Num()) * U : 0.f;
	// указатель — мигающая стрелка над тем, куда идти / на кого нажать; цель за краем — стрелка у края экрана
	{
		const FTWStoryDirector::FPointer& Pt = St.GetPointer();
		if (Pt.bOn && !St.IsCinema() && St.GetFade() < 0.5f)
		{
			ATWUnit* Selected = PC->GetSelection().IsEmpty() ? nullptr : PC->GetSelection()[0].Get();
			if (St.CanInteractAtPointer(Selected) && PC->CanCommand())
			{
				const float X = W * .5f, Y = H * .64f;
				const FBox2D Rect(FVector2D(X - 136.f * U, Y), FVector2D(X + 136.f * U, Y + 34.f * U));
				SmallButton(Pt.Text + TEXT("  [Enter]"), Rect, StoryInteract, 0);
				if (PC->WasInputKeyJustPressed(EKeys::Enter) && !PC->IsInputKeyDown(EKeys::LeftAlt) && !PC->IsInputKeyDown(EKeys::RightAlt))
				{
					St.InteractAtPointer(Selected);
					return;
				}
			}
			FVector WP = Pt.Pos;
			if (const ATWUnit* Un = Pt.Unit.Get())
			{
				WP = Un->GetActorLocation() + FVector(0.f, 0.f, 230.f);
			}
			else
			{
				WP.Z += 40.f;
			}
			const FVector S = Project(WP);
			const float Bob = FMath::Abs(FMath::Sin(Pt.Age * 4.2f)) * 16.f * U;
			const float Pulse = 0.65f + 0.35f * FMath::Sin(Pt.Age * 8.f);
			const FLinearColor Col(1.f, 0.82f, 0.3f, Pulse);
			const float M = 70.f * U;
			const float Bottom = FMath::Min3(H - M, HintBottom - HintH - 18.f * U, Ability ? float(Ability->Rect.Min.Y) - 38.f * U : H);
			const bool bOn = S.Z > 0.f && S.X > M && S.X < W - M && S.Y > M && S.Y < Bottom;
			auto Arrow = [&](const FVector2D& Tip, const FVector2D& Dir, float Size)
			{
				const FVector2D D = Dir.GetSafeNormal(), N(-D.Y, D.X);
				const FVector2D Base = Tip - D * Size;
				FCanvasTriangleItem Tri(FVector2D(Tip), FVector2D(Base + N * Size * 0.62f), FVector2D(Base - N * Size * 0.62f), GWhiteTexture);
				Tri.SetColor(FLinearColor(0.08f, 0.05f, 0.02f, 0.8f * Pulse));
				Canvas->DrawItem(Tri);
				const FVector2D T2 = Tip - D * (Size * 0.14f);
				const FVector2D B2 = T2 - D * (Size * 0.72f);
				FCanvasTriangleItem Tri2(T2, B2 + N * Size * 0.45f, B2 - N * Size * 0.45f, GWhiteTexture);
				Tri2.SetColor(Col);
				Canvas->DrawItem(Tri2);
				// хвост стрелки
				DrawLine(Base.X, Base.Y, (Base - D * Size * 0.7f).X, (Base - D * Size * 0.7f).Y, FLinearColor(0.08f, 0.05f, 0.02f, 0.8f * Pulse), Size * 0.42f);
				DrawLine(Base.X, Base.Y, (Base - D * Size * 0.62f).X, (Base - D * Size * 0.62f).Y, Col, Size * 0.26f);
			};
			if (bOn)
			{
				const FVector2D Tip(S.X, S.Y - Bob);
				Arrow(Tip, FVector2D(0.f, 1.f), 34.f * U);
				// кольцо на полу (место) или под ногами (юнит)
				const FVector G = Project(Pt.Unit.IsValid() ? Pt.Unit->GetActorLocation() : Pt.Pos);
				if (G.Z > 0.f && G.Y + 20.f * U < Bottom)
				{
					const float R = (26.f + 8.f * FMath::Frac(Pt.Age * 0.8f)) * U;
					const FLinearColor RC(1.f, 0.82f, 0.3f, 0.7f * (1.f - FMath::Frac(Pt.Age * 0.8f)));
					FVector2D Prev(G.X + R, G.Y);
					for (int32 k = 1; k <= 24; ++k)
					{
						const float Ang = k / 24.f * 2.f * PI;
						const FVector2D Q(G.X + FMath::Cos(Ang) * R, G.Y + FMath::Sin(Ang) * R * 0.55f);
						DrawLine(Prev.X, Prev.Y, Q.X, Q.Y, RC, 2.5f * U);
						Prev = Q;
					}
				}
				if (!Pt.Text.IsEmpty())
				{
					DrawTextF(Pt.Text, Tip.X, Tip.Y - 66.f * U, EFont::Hand, 14.f, FLinearColor(1.f, 0.93f, 0.7f, 0.95f), 1, true);
				}
			}
			else
			{
				// у края экрана, в сторону цели
				const FVector2D C(W * .5f, (M + Bottom) * .5f);
				FVector2D D(S.X - C.X, S.Y - C.Y);
				if (S.Z <= 0.f)
				{
					D = -D;
				}
				if (D.IsNearlyZero())
				{
					D = FVector2D(0.f, 1.f);
				}
				D.Normalize();
				const float KX = D.X != 0.f ? (W * .5f - M) / FMath::Abs(D.X) : 1e9f, KY = D.Y != 0.f ? (Bottom - M) * .5f / FMath::Abs(D.Y) : 1e9f;
				const FVector2D Tip = C + D * (FMath::Min(KX, KY) + Bob * 0.5f);
				Arrow(Tip, D, 38.f * U);
				if (!Pt.Text.IsEmpty())
				{
					DrawTextF(Pt.Text, Tip.X - D.X * 80.f * U, Tip.Y - D.Y * 60.f * U, EFont::Hand, 13.f, FLinearColor(1.f, 0.93f, 0.7f, 0.95f), 1, true);
				}
			}
		}
	}
	// Keep the speaker card at the same bottom edge throughout a conversation.
	if (const FTWStoryLine* L = Line)
	{
		const float BW = MessageWidth, Pic = 52.f * U;
		const float BH = DialogueHeight;
		const float BX = MessageCenter - BW * .5f, BY = StoryTextBottom - BH;
		const float A = FMath::Clamp(FMath::Min(L->Duration - L->TimeLeft, L->TimeLeft) / 0.25f, 0.f, 1.f);
		if (!Panel(TEXT("T_UI_Tip"), BX, BY, BW, BH, 8.f * U))
		{
			DrawRect(FLinearColor(0.04f, 0.035f, 0.03f, 0.9f * A), BX, BY, BW, BH);
		}
		UTexture2D* Pc = nullptr;
		const FString PortraitName = L->SpeakerUnit.IsValid() && L->SpeakerUnit->WearsSisterHabit() ? TEXT("P_MercySister") : L->Portrait;
		if (!PortraitName.IsEmpty())
		{
			Pc = Tex(FString::Printf(TEXT("/Game/TunnelWar/UI/Portraits/%s.%s"), *PortraitName, *PortraitName));
		}
		DrawSlot(Pc ? Pc : Portrait(L->Faction, L->Class), BX + 10.f * U, BY + (BH - Pic) * .5f, Pic, false, true, false);
		DrawTextF(L->Speaker, BX + Pic + 23.f * U, BY + 7.f * U, EFont::Title, 13.f, TW::FactionColor(L->Faction) * 0.6f + Gold * 0.4f, 0, true);
		const FString SkipLabel = TEXT("ЛКМ · Пропустить");
		const float SkipWidth = TextSizeF(SkipLabel, EFont::Label, 9.f).X;
		if (BW > Pic + TextSizeF(L->Speaker, EFont::Title, 13.f).X + SkipWidth + 51.f * U)
		{
			DrawTextF(SkipLabel, BX + BW - SkipWidth - 15.f*U, BY + 9.f*U, EFont::Label, 9.f, FLinearColor(.86f,.77f,.59f,A), 0, false);
		}
		float Y = BY + 30.f * U;
		for (const FString& R : DialogueRows)
		{
			DrawTextF(R, BX + Pic + 23.f * U, Y, EFont::Body, 13.f, FLinearColor(Parchment.R, Parchment.G, Parchment.B, A), 0, true);
			Y += 19.f * U;
		}
		DrawLayer = St.IsCinema() ? EInputLayer::Cinema : EInputLayer::Base;
		AddButton(FBox2D(FVector2D(BX, BY), FVector2D(BX + BW, BY + BH)), StorySkip, 0, true);
		DrawLayer = EInputLayer::Base;
		Blockers.Add(FBox2D(FVector2D(BX, BY), FVector2D(BX + BW, BY + BH)));
	}
	// подсказка
	if (bHasHint)
	{
		const float A = FMath::Clamp(St.GetHintTime() / 0.6f, 0.f, 1.f);
		float HintW = 0.f;
		for (const FString& Row : HintRows) { HintW = FMath::Max(HintW, float(TextSizeF(Row, EFont::Body, 12.f).X)); }
		HintW += 36.f * U;
		const float X = MessageCenter - HintW * .5f, Y = HintBottom - HintH;
		if (!Panel(TEXT("T_UI_Tip"), X, Y, HintW, HintH, 6.f * U, FLinearColor(1.f, 1.f, 1.f, 0.9f * A)))
		{
			DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.75f * A), X, Y, HintW, HintH);
		}
		DrawRect(FLinearColor(Gold.R, Gold.G, Gold.B, .75f * A), X + 6.f * U, Y + 6.f * U, 2.f * U, HintH - 12.f * U);
		for (int32 Row = 0; Row < HintRows.Num(); ++Row)
		{
			DrawTextF(HintRows[Row], X + 18.f * U, Y + (6.f + Row * 19.f) * U, EFont::Body, 12.f, FLinearColor(1.f, .90f, .68f, A), 0, false);
		}
	}
	// брифинг перед боем (игра на паузе)
	if (St.IsBriefingOpen())
	{
		DrawLayer = EInputLayer::Briefing;
		DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.55f), 0.f, 0.f, W, H);
		const float PW = FMath::Min(W * 0.5f, 720.f * U), PX = (W - PW) * 0.5f;
		const TArray<FString> Rows = WrapText(St.GetBriefing(), EFont::Body, 13.5f, PW - 100.f * U);
		const float PH = 150.f * U + Rows.Num() * 22.f * U, PY = (H - PH) * 0.45f;
		const bool bPaper = Panel(TEXT("T_UI_Paper"), PX, PY, PW, PH, 40.f * U);
		if (!bPaper)
		{
			DrawRect(FLinearColor(0.05f, 0.045f, 0.04f, 0.95f), PX, PY, PW, PH);
		}
		const FLinearColor Ink = bPaper ? FLinearColor(0.13f, 0.09f, 0.05f) : Parchment;
		DrawTextF(St.GetTitle(), W * 0.5f, PY + 32.f * U, EFont::Title, 20.f, bPaper ? FLinearColor(0.45f, 0.07f, 0.04f) : Gold, 1, !bPaper);
		float Y = PY + 76.f * U;
		for (const FString& R : Rows)
		{
			DrawTextF(R, PX + 50.f * U, Y, EFont::Body, 13.5f, Ink, 0, false);
			Y += 22.f * U;
		}
		const float BW = 220.f * U, BH = 42.f * U;
		MenuButton(TEXT("В БОЙ"), W * 0.5f - BW * 0.5f, PY + PH - BH - 22.f * U, BW, BH, StoryGo, FLinearColor(0.55f, 0.42f, 0.2f));
		Blockers.Add(FBox2D(FVector2D(0.f, 0.f), FVector2D(W, H)));
		DrawLayer = EInputLayer::Base;
	}
}


// круговое меню строя, подсказки при наведении


void ATWHUD::DrawRadial(ATWPlayerController* PC)
{
	if (!PC->IsRadialOpen())
	{
		return;
	}
	static const TCHAR* Short[ATWPlayerController::RadialCount] = { TEXT("Шеренга"), TEXT("2 ряда"), TEXT("3 ряда"), TEXT("Колонна"),
		TEXT("Щитовики"), TEXT("Знаменосцы"), TEXT("Инженеры"), TEXT("Стрелки") };
	static const TCHAR* Desc[ATWPlayerController::RadialCount] = {
		TEXT("Строй: все в одну линию поперёк хода"),
		TEXT("Строй: два ряда — компактнее шеренги"),
		TEXT("Строй: три ряда — для узких проходов"),
		TEXT("Строй: колонна в 4 ряда — узко, для туннелей"),
		TEXT("Первыми идут щитовики, остальные — следом за щитами"),
		TEXT("Первыми идут знаменосцы, остальные — следом"),
		TEXT("Первыми идут инженеры, остальные — следом"),
		TEXT("Первыми идут стрелки (солдаты и траперы), остальные — следом") };
	const FVector2D C = PC->GetRadialCenter();
	const float R = 120.f * U;                 // кольцо в текстуре: снаружи 0.94 R, внутри 0.33 R
	const float RItem = 0.635f * R;
	if (UTexture2D* Ring = Tex(TEXT("T_UI_Radial")))
	{
		DrawTex(Ring, C.X - R, C.Y - R, 2.f * R, 2.f * R);
	}
	else
	{
		DrawRect(FLinearColor(0.05f, 0.045f, 0.04f, 0.85f), C.X - R * 0.94f, C.Y - R * 0.94f, R * 1.88f, R * 1.88f);
	}
	const int32 Hov = PC->GetRadialHover();
	if (Hov >= 0)
	{
		if (UTexture2D* Sel = Tex(TEXT("T_UI_RadialSel")))
		{
			DrawTexture(Sel, C.X - R, C.Y - R, 2.f * R, 2.f * R, 0.f, 0.f, 1.f, 1.f, FLinearColor::White, BLEND_Translucent, 1.f, false, Hov * 45.f, FVector2D(0.5f, 0.5f));
		}
	}
	for (int32 i = 0; i < ATWPlayerController::RadialCount; ++i)
	{
		FString Label;
		bool bEn = true, bAct = false;
		int32 Rows = 0;
		ETWUnitClass Cls = ETWUnitClass::Soldier;
		PC->GetRadialItem(i, Label, bEn, bAct, Rows, Cls);
		const float A = FMath::DegreesToRadians(-90.f + 45.f * i);
		const FVector2D P = C + FVector2D(FMath::Cos(A), FMath::Sin(A)) * RItem;
		const float S = (i == Hov ? 34.f : 30.f) * U;
		const FLinearColor Tint = bEn ? FLinearColor::White : FLinearColor(0.45f, 0.45f, 0.45f, 0.6f);
		if (Rows > 0)
		{
			DrawTex(Tex(FString::Printf(TEXT("I_Form%d"), Rows)), P.X - S * 0.5f, P.Y - S * 0.62f, S, S, Tint);
		}
		else
		{
			DrawClassBadge(Cls, P.X - S * 0.5f, P.Y - S * 0.62f, S, Tint);
		}
		const FLinearColor TC = !bEn ? FLinearColor(0.5f, 0.48f, 0.44f) : (bAct ? Gold : (i == Hov ? FLinearColor::White : Parchment));
		DrawTextF(Short[i], P.X, P.Y + S * 0.42f, EFont::Label, 7.f, TC, 1, true);
		if (bAct)
		{
			DrawRect(Gold, P.X - 9.f * U, P.Y + S * 0.42f + 12.f * U, 18.f * U, 1.5f * U);   // выбранное — латунная черта
		}
	}
	// внизу — что значит наведённый сектор
	FString Line1 = Hov >= 0 ? FString(Desc[Hov]) : FString(TEXT("Наведи на сектор и отпусти ПКМ"));
	FString Line2 = TEXT("ЛКМ или Esc — отмена,  в центре — просто идти");
	if (Hov >= 4)
	{
		FString L; bool bEn = true, bAct = false; int32 Rw = 0; ETWUnitClass Cl = ETWUnitClass::Soldier;
		PC->GetRadialItem(Hov, L, bEn, bAct, Rw, Cl);
		if (!bEn)
		{
			Line2 = TEXT("Среди выделенных таких нет");
		}
		else if (bAct)
		{
			Line2 = TEXT("Уже выбрано — отпусти, чтобы снять (впереди — как обычно)");
		}
		else
		{
			Line2 = TEXT("Запомнится для следующих приказов");
		}
	}
	else if (Hov >= 0)
	{
		Line2 = TEXT("Запомнится для следующих приказов (колесо / Z — тоже ряды)");
	}
	DrawTextF(Line1, C.X, C.Y + R * 0.98f, EFont::Title, 11.f, FLinearColor(1.f, 0.9f, 0.62f), 1, true);
	DrawTextF(Line2, C.X, C.Y + R * 0.98f + 20.f * U, EFont::Label, 7.5f, Dim, 1, true);
	// в центре — текущий строй и кто впереди
	DrawTextF(FString::Printf(TEXT("%d"), PC->RowsNow()), C.X, C.Y - 15.f * U, EFont::Title, 13.f, Parchment, 1, true);
	DrawTextF(PC->RowsNow() == 1 ? TEXT("РЯД") : TEXT("РЯДА"), C.X, C.Y + 3.f * U, EFont::Label, 6.5f, Dim, 1, false);
	Blockers.Add(FBox2D(C - FVector2D(R, R), C + FVector2D(R, R)));
}

void ATWHUD::HoverTip(const FBox2D& R, const FString& Title, const FString& Body)
{
	if (Mouse.X >= 0.f && R.IsInside(Mouse))
	{
		TipTitle = Title;
		TipBody = Body;
	}
}

void ATWHUD::FlushHoverTip(bool bAllow)
{
	const FString Key = bAllow ? TipTitle : FString();
	const double Now = GetWorld()->GetRealTimeSeconds();
	if (Key.IsEmpty() || Key != TipShown)
	{
		TipShown = Key;
		TipSince = Now;
	}
	if (!Key.IsEmpty() && Now - TipSince > 0.35)
	{
		UFont* Font = GEngine ? GEngine->GetMediumFont() : nullptr;
		const float Base = Font ? FMath::Max(6.f, static_cast<float>(Font->GetLegacySlateFontInfo().Size)) : 12.f;
		TArray<FString> Lines;
		Lines.Add(TipTitle);
		TArray<FString> Paras;
		TipBody.ParseIntoArray(Paras, TEXT("\n"), true);
		for (const FString& Para : Paras)
		{
			Lines.Append(WrapText(Para, EFont::Body, Base * 0.78f, 360.f * U));
		}
		ATWPlayerController* PC = Cast<ATWPlayerController>(GetOwningPlayerController());
		const bool bCoverPreview = PC && PC->IsHoverCoverPreview() && !PC->GetGhostSpots().IsEmpty() && !IsOverUI(Mouse);
		if (bCoverPreview)
		{
			int32 Low = 0;
			for (const ATWPlayerController::FGhostSpot& G : PC->GetGhostSpots()) { Low += G.bLow ? 1 : 0; }
			Lines.Add(FString::Printf(TEXT("Места: на колене — %d, у стены — %d. ПКМ — занять."), Low, PC->GetGhostSpots().Num() - Low));
		}
		const FVector2D Size = TooltipSize(Lines);
		const float BH = Size.Y;
		float X = Mouse.X + 18.f * U;
		float Bottom = Mouse.Y - 12.f * U;
		if (Bottom - BH < 56.f * U)
		{
			Bottom = Mouse.Y + 30.f * U + BH;   // у верхнего края — под курсором
		}
		Bottom = FMath::Min(Bottom, Canvas->ClipY - 4.f);
		if (bCoverPreview)
		{
			const FVector2D At = PlaceCoverTooltip(PC, Size);
			X = At.X;
			Bottom = At.Y + BH;
		}
		const int32 NB = Blockers.Num();
		DrawTooltip(Lines, Gold, X, Bottom);
		Blockers.SetNum(NB);   // подсказка не мешает кликам
	}
	TipTitle.Reset();
	TipBody.Reset();
}

void ATWHUD::DrawWorldHover(ATWGameMode* GM, ATWPlayerController* PC)
{
	const ATWDigGrid* Grid = Grid0.Get();
	if (bFullscreenUI || Mouse.X < 0.f || IsOverUI(Mouse) || PC->GetTargetMode() != ATWPlayerController::ETargetMode::None
		|| PC->IsCommandDragging() || PC->IsBoxSelecting() || !Grid)
	{
		return;
	}
	// 1) боец под курсором
	const ATWUnit* Best = nullptr;
	float BestD = TNumericLimits<float>::Max();
	for (const ATWUnit* Un : GM->GetUnits())
	{
		if (!Un || !Un->IsAlive() || Un->IsHidden())
		{
			continue;
		}
		FVector2D A, B;
		const FVector L = Un->GetActorLocation();
		if (!PC->ProjectWorldLocationToScreen(L + FVector(0, 0, 15), A) || !PC->ProjectWorldLocationToScreen(L + FVector(0, 0, 185), B))
		{
			continue;
		}
		const float H = FMath::Max(14.f * U, FVector2D::Distance(A, B));
		const FVector2D D = Mouse - (A + B) * 0.5f;
		if (FMath::Abs(D.X) < H * 0.32f && FMath::Abs(D.Y) < H * 0.62f && D.SizeSquared() < BestD)
		{
			BestD = D.SizeSquared();
			Best = Un;
		}
	}
	if (Best)
	{
		const bool bMine = PC->CanControl(Best);
		const bool bInf = Best->GetFaction() == ETWFaction::Infected;
		const FString Title = bInf ? FString(TEXT("Гуль"))
			: (Best->HasStoryLook() || Best->IsCivilian()) ? FTWBarks::SpeakerName(Best)   // У горожанина показываем имя, иначе здесь появится «Офицер»
			: FString::Printf(TEXT("%s · %s"), TW::ClassName(Best->GetUnitClass()), TW::FactionName(Best->GetFaction()));
		FString Body = FString::Printf(TEXT("Здоровье %d%%"), FMath::RoundToInt(Best->GetHealth01() * 100.f));
		if (Best->IsDowned())
		{
			Body += bMine ? TEXT(" — тяжело ранен: медик оттащит из-под огня и перевяжет, свободный боец вынесет к медику") : TEXT(" — тяжело ранен");
		}
		TArray<FTWStatus, TInlineAllocator<10>> St;
		GatherStatus(Best, St);
		for (const FTWStatus& Si : St)
		{
			Body += FString(TEXT("\n· ")) + Si.Label;
		}
		Body += FString(TEXT("\n")) + (Best->IsCivilian() ? TEXT("Гражданский")
			: ClassDescription(bInf ? ETWUnitClass::Ghoul : Best->GetUnitClass()));
		if (bMine)
		{
			Body += TEXT("\nЛКМ — выделить, 2×ЛКМ — всех таких на экране");
		}
		else if (PC->GetSelection().Num() > 0)
		{
			Body += TEXT("\nПКМ — атаковать");
		}
		TipTitle = Title;
		TipBody = Body;
		return;
	}
	FIntPoint DoorCell;
	if (PC->GetStoryDoorUnderMouse(DoorCell))
	{
		TipTitle = TEXT("Дверь");
		TipBody = PC->GetSelection().IsEmpty()
			? TEXT("Выберите героя")
			: (Grid->IsStoryDoorOpen(DoorCell) ? TEXT("ПКМ рядом с дверью — закрыть") : TEXT("ПКМ рядом с дверью — открыть"));
		return;
	}
	FVector Floor;
	if (!PC->GetMouseFloorPoint(Floor))
	{
		return;
	}
	// 2) пулемёт и свои ловушки
	for (TActorIterator<ATWMachineGun> It(GetWorld()); It; ++It)
	{
		if (FVector::Dist2D(It->GetActorLocation(), Floor) < 110.f)
		{
			TipTitle = TEXT("Станковый пулемёт");
			const FString Belt = It->IsChangingBelt() ? FString(TEXT("Меняют ленту."))
				: FString::Printf(TEXT("Лента: %d из %d патронов."), It->GetAmmo(), ATWMachineGun::BeltCap);
			TipBody = It->GetGunner() ? FString(TEXT("Стрелок бьёт очередями в секторе 70° на 22 м и прижимает врага к земле.\n")) + Belt
				: FString(TEXT("Пустой. Выделите стрелка и ПКМ по пулемёту — сядет за него.\n")) + Belt;
			return;
		}
	}
	for (TActorIterator<ATWDevice> It(GetWorld()); It; ++It)
	{
		if (It->IsHidden() || It->GetFaction() != PC->PlayerFaction || FVector::Dist2D(It->GetActorLocation(), Floor) > 70.f)
		{
			continue;
		}
		switch (It->GetKind())
		{
		case ETWDevice::BearTrap: TipTitle = TEXT("Капкан (свой)"); TipBody = TEXT("Держит наступившего врага 4 с и ранит. Враг его не видит."); break;
		case ETWDevice::Tripwire: TipTitle = TEXT("Растяжка (своя)"); TipBody = TEXT("Граната на проволоке поперёк прохода — рвётся, когда враг задевает проволоку."); break;
		case ETWDevice::Spear:    TipTitle = TEXT("Яма с кольями (своя)"); TipBody = TEXT("Тяжёлое ранение тому, кто наступит. Враг её не видит."); break;
		default:                  TipTitle = TEXT("Динамит"); TipBody = TEXT("Фитиль 5 с: рушит породу на 3 клетки и бьёт всех рядом — отойдите!"); break;
		}
		return;
	}
	// 3) реквизит: укрытия, ящики, колючка, бочки
	const FVector Org = Grid->GetActorLocation() * FVector(1, 1, 0);
	const TArray<ATWDigGrid::FTWProp>& Props = Grid->GetProps();
	int32 BestP = INDEX_NONE;
	float BestPD = TNumericLimits<float>::Max();
	for (int32 i = 0; i < Props.Num(); ++i)
	{
		const ATWDigGrid::FTWProp& P = Props[i];
		switch (P.Type)
		{
		case ATWDigGrid::PropCrates: case ATWDigGrid::PropCart: case ATWDigGrid::PropBarrel: case ATWDigGrid::PropExplosiveBarrel:
		case ATWDigGrid::PropSandbags: case ATWDigGrid::PropWire: case ATWDigGrid::PropLoot: case ATWDigGrid::PropSupply:
			break;
		default:
			continue;
		}
		const float D = FVector::Dist2D(Org + P.Pos, Floor);
		if (D < P.Radius + 25.f && D < BestPD)
		{
			BestPD = D;
			BestP = i;
		}
	}
	if (BestP != INDEX_NONE)
	{
		const ATWDigGrid::FTWProp& P = Props[BestP];
		const FString Cover = P.Cover < 0.99f && P.Type != ATWDigGrid::PropWire
			? FString::Printf(TEXT("Укрытие: по бойцу за ним попадают на %d%% реже."), FMath::RoundToInt((1.f - P.Cover) * 100.f)) : FString();
		const FString Take = PC->GetSelection().Num() > 0 ? FString(TEXT("\nНаведите с выделенными — видно, как встанут; ПКМ — занять."))
			: FString(TEXT("\nВыделите бойцов и наведите сюда — покажет, как они встанут."));
		switch (P.Type)
		{
		case ATWDigGrid::PropCrates:   TipTitle = TEXT("Ящики"); TipBody = Cover + Take; break;
		case ATWDigGrid::PropCart:     TipTitle = TEXT("Вагонетка"); TipBody = Cover + Take; break;
		case ATWDigGrid::PropBarrel:   TipTitle = TEXT("Бочки"); TipBody = Cover + Take; break;
		case ATWDigGrid::PropSandbags: TipTitle = TEXT("Мешки с песком"); TipBody = Cover + TEXT(" За ними садятся на колено и стреляют поверх; перегородили проход — через них перелезают, медленно.") + Take; break;
		case ATWDigGrid::PropExplosiveBarrel:
			TipTitle = TEXT("Бочка с горючим");
			TipBody = TEXT("Взрывается от взрыва рядом (граната, динамит) — не прячьтесь за ней. Можно подорвать гранатой у врагов.");
			break;
		case ATWDigGrid::PropWire:
			TipTitle = TEXT("Колючая проволока");
			TipBody = TEXT("Сквозь неё идут в 2,5 раза медленнее; гулей она ещё и рвёт.");
			break;
		case ATWDigGrid::PropLoot:
			TipTitle = P.Charges > 0 ? TEXT("Ящик с добычей") : TEXT("Пустой ящик");
			TipBody = P.Charges > 0 ? FString(TEXT("ПКМ — ближайший выделенный вскроет его ломиком (около 6 с) и заберёт добычу.\n")) + Cover : Cover;
			break;
		case ATWDigGrid::PropSupply:
			TipTitle = TEXT("Ящик снабжения");
			TipBody = FString::Printf(TEXT("Свои рядом сами пополняют гранаты, фильтры противогазов и ракеты. Осталось пополнений: %d.\n"), P.Charges) + Cover;
			break;
		default: break;
		}
		TipBody.TrimStartAndEndInline();
		if (TipBody.IsEmpty())
		{
			TipBody = TEXT("—");
		}
		return;
	}
	// 4) точка захвата
	static const TCHAR* Letters[3] = { TEXT("A"), TEXT("B"), TEXT("C") };
	for (const ATWCapturePoint* Point : GM->GetCapturePoints())
	{
		if (Point && FVector::Dist2D(Point->GetActorLocation(), Floor) < 260.f)
		{
			const ETWFaction PO = Point->GetOwnerFaction();
			const FString Whose = PO == PC->PlayerFaction ? FString(TEXT("наша")) : (PO == ETWFaction::Infected ? FString(TEXT("ничья")) : FString(TEXT("у противника")));
			TipTitle = FString::Printf(TEXT("Точка %s — %s"), Letters[FMath::Clamp(Point->GetIndex(), 0, 2)], *Whose);
			TipBody = FString::Printf(TEXT("Встаньте в круге, пока там нет врагов, — точка перейдёт к вам (быстрее, если бойцов больше, до трёх).\nКаждая своя точка: +%.0f припасов/с."), GM->IncomePerPoint);
			return;
		}
	}
}


// сюжет — имена, кино-полосы, затемнение, блокнот Ивана


void ATWHUD::DrawStoryLabels(ATWGameMode* GM)
{
	if (!GM->IsStory())
	{
		return;
	}
	// камешки по дуге (игра «в кого попали»)
	for (const FTWStoryDirector::FStone& S : GM->GetStory().GetStones())
	{
		if (S.Delay > 0.f)
		{
			continue;
		}
		const float K = FMath::Clamp(S.T, 0.f, 1.f);
		const FVector P = FMath::Lerp(S.From, S.To, K) + FVector(0.f, 0.f, 4.f * 70.f * K * (1.f - K));
		const FVector Sc = Project(P);
		if (Sc.Z > 0.f)
		{
			const float R = 3.2f * U;
			DrawRect(FLinearColor(0.08f, 0.07f, 0.06f, 0.95f), Sc.X - R, Sc.Y - R, R * 2.f, R * 2.f);
			DrawRect(FLinearColor(0.55f, 0.5f, 0.42f, 0.9f), Sc.X - R * 0.5f, Sc.Y - R * 0.7f, R * 0.8f, R * 0.6f);
		}
	}
	const bool bInsideCoach = GM->GetStory().GetInteriorBerth().IsSet();
	const FTWStoryLine* Line = GM->GetStory().GetLine();
	for (const ATWUnit* Un : GM->GetUnits())
	{
		if (!Un || !Un->IsAlive() || Un->GetStoryName().IsEmpty() || !GM->IsUnitVisibleToPlayer(Un))
		{
			continue;
		}
		if (bInsideCoach && !Un->IsSelected() && (!Line || Line->SpeakerUnit.Get() != Un))
		{
			continue;
		}
		const FVector S = Project(Un->GetActorLocation() + FVector(0.f, 0.f, 215.f));
		if (S.Z <= 0.f || S.X < 0.f || S.Y < 0.f || S.X > Canvas->ClipX || S.Y > Canvas->ClipY)
		{
			continue;
		}
		const FLinearColor C = Un->IsSelected() ? FLinearColor(1.f, 0.86f, 0.5f) : FLinearColor(0.92f, 0.86f, 0.74f, 0.9f);
		DrawTextF(Un->GetStoryName(), S.X, S.Y - 14.f * U, EFont::Hand, 11.f, C, 1, true);
	}
}

void ATWHUD::DrawStoryCinema(ATWGameMode* GM)
{
	if (!GM->IsStory())
	{
		return;
	}
	const FTWStoryDirector& St = GM->GetStory();
	const float Dt = GetWorld()->GetDeltaSeconds();
	CinemaK = FMath::FInterpConstantTo(CinemaK, St.IsCinema() ? 1.f : 0.f, Dt, 1.6f);
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	if (CinemaK > 0.f)
	{
		// без чёрных полос — мягкое затемнение краёв кадра (интерфейс в сцене и так спрятан)
		const float K = FMath::SmoothStep(0.f, 1.f, CinemaK);
		if (UTexture2D* Vg = Tex(TEXT("T_UI_Vignette")))
		{
			DrawTex(Vg, 0.f, 0.f, W, H, FLinearColor(1.f, 1.f, 1.f, 0.55f * K));
		}
	}
	const float F = St.GetFade();
	if (F > 0.f)
	{
		DrawRect(FLinearColor(0.f, 0.f, 0.f, F), 0.f, 0.f, W, H);
		if (!St.GetFadeTitle().IsEmpty() && F > 0.5f)
		{
			const float TA = FMath::Clamp((F - 0.5f) * 2.f, 0.f, 1.f);
			DrawTextF(St.GetFadeTitle(), W * 0.5f, H * 0.44f, EFont::Title, 30.f, FLinearColor(0.93f, 0.84f, 0.62f, TA), 1, false);
			if (!St.GetFadeSub().IsEmpty())
			{
				DrawTextF(St.GetFadeSub(), W * 0.5f, H * 0.44f + 52.f * U, EFont::Hand, 16.f, FLinearColor(0.8f, 0.74f, 0.62f, TA), 1, false);
			}
		}
	}
}

void ATWHUD::ToggleJournal()
{
	ATWGameMode* GM = GetWorld()->GetAuthGameMode<ATWGameMode>();
	const EInputLayer Layer = GetInputLayer(Cast<ATWPlayerController>(GetOwningPlayerController()), GM);
	if (!GM || !GM->IsStory() || (Layer != EInputLayer::Base && Layer != EInputLayer::Journal))
	{
		return;
	}
	FTWStoryDirector& Story = GM->GetStory();
	if (ReadingLore != INDEX_NONE)
	{
		ReadingLore = INDEX_NONE;
		return;
	}
	if (!bJournalOpen && (!Story.IsJournalUnlocked() || Story.IsCinema()))
	{
		return;   // блокнота у героя ещё нет
	}
	bJournalOpen = !bJournalOpen;
	if (bJournalOpen)
	{
		JournalCache = FTWStoryDirector::LoadJournal();
		JournalIndex = JournalCache.Num() - 1;
		JournalClock = 100.f;   // уже написанные страницы — сразу целиком
		UiSound(TEXT("S_BookOpen"), 1, 0.5f);
	}
	else
	{
		UiSound(TEXT("S_BookClose"), 1, 0.5f);
		if (!PresentedJournalWriteId.IsEmpty() && PresentedJournalWriteId == Story.GetJournalWrite())
		{
			Story.JournalClosed();
		}
		PresentedJournalWriteId.Reset();
	}
}

void ATWHUD::DrawLore(ATWGameMode& GM, ATWPlayerController& PC)
{
	const auto& Finds = GM.GetStory().GetLore();
	if (ButtonLayer == EInputLayer::Journal && Finds.IsValidIndex(ReadingLore))
	{
		const FTWJournalEntry& Entry = Finds[ReadingLore].Entry;
		TGuardValue<EInputLayer> Layer(DrawLayer, EInputLayer::Journal);
		const float W = Canvas->ClipX, H = Canvas->ClipY;
		DrawRect(FLinearColor(0.f, 0.f, 0.f, .66f), 0, 0, W, H);
		const float Width = FMath::Min(W * .8f, 630.f * U);
		const float Left = (W - Width) * .5f;
		const float Pad = 28.f * U;
		const auto Lines = WrapText(Entry.Text, EFont::TitleReg, 17.f, Width - 2.f * Pad);
		const float Height = (128.f + 25.f * Lines.Num()) * U;
		const float Top = FMath::Max(45.f * U, (H - Height) * .5f);
		DrawRect(FLinearColor(.10f, .077f, .050f, .98f), Left, Top, Width, Height);
		DrawFrame(Left, Top, Width, Height, Gold, U);
		DrawTextF(Entry.Title, Left + Pad, Top + Pad, EFont::Title, 24.f, Gold, 0, false);
		for (int32 I = 0; I < Lines.Num(); ++I)
			DrawTextF(Lines[I], Left + Pad, Top + (69.f + 25.f * I) * U, EFont::TitleReg, 17.f, Parchment, 0, false);
		const FBox2D Close(FVector2D(Left + Pad, Top + Height - 41.f * U), FVector2D(Left + Width - Pad, Top + Height - 10.f * U));
		DrawTextF(TEXT("Закрыть · Esc"), W * .5f, Close.Min.Y, EFont::TitleReg, 15.f, IsHover(Close) ? Gold : Parchment, 1, false);
		AddButton(Close, JournalClose, 0, true);
		return;
	}
	if (ButtonLayer != EInputLayer::Base || !PC.CanCommand() || PC.IsRadialOpen() || Finds.IsEmpty()) return;

	const ATWDigGrid* Grid = GM.EnsureGrid();
	const auto* Reader = PC.GetSelection().IsEmpty() ? nullptr : PC.GetSelection()[0].Get();
	if (!Grid || !Reader || !Reader->IsActive()) return;
	for (int32 I = 0; I < Finds.Num(); ++I)
	{
		const auto& Find = Finds[I];
		const float Distance = FVector::Dist2D(Find.Position, Reader->GetActorLocation());
		const FIntPoint Cell = Grid->WorldToCell(Find.Position);
		if (Distance > 480.f || !GM.IsCellVisibleToPlayer(Cell)
			|| !Grid->HasLineOfSightCells(Grid->WorldToCell(Reader->GetActorLocation()), Cell)) continue;
		FVector2D P;
		if (!PC.ProjectWorldLocationToScreen(Find.Position + FVector(0, 0, 36), P)
			|| P.X < 74.f * U || P.Y < 55.f * U || P.X > Canvas->ClipX - 74.f * U
			|| P.Y > Canvas->ClipY - 140.f * U || IsOverUI(P)) continue;
		const bool bInReach = Distance <= 250.f;
		const FVector2D Half(bInReach ? 68.f * U : 52.f * U, 13.f * U);
		const FBox2D Rect(P - Half, P + Half);
		DrawRect(FLinearColor(.08f, .055f, .037f, .9f), Rect.Min.X, Rect.Min.Y, 2 * Half.X, 2 * Half.Y);
		DrawTextF(bInReach ? TEXT("ЛКМ · Читать") : TEXT("Надпись"), P.X, Rect.Min.Y + 3.f * U,
			EFont::TitleReg, 12.f, IsHover(Rect) ? Gold : Parchment, 1, false);
		if (bInReach)
		{
			AddButton(Rect, ReadLore, I, true);
			Blockers.Add(Rect);
		}
	}
}

void ATWHUD::DrawNotebook(float X, float Y, float W, float H, const FString& Title, const FString& Text, int32 Chars, const FString& Sketch, float A, float SketchProgress)
{
	// разворот: кожаная обложка, две страницы в клетку/линейку, корешок; без текстуры — рисуем прямоугольниками
	if (UTexture2D* NB = Tex(TEXT("T_UI_Notebook")))
	{
		DrawTex(NB, X, Y, W, H, FLinearColor(1.f, 1.f, 1.f, A));
	}
	else
	{
		DrawRect(FLinearColor(0.12f, 0.07f, 0.04f, A), X, Y, W, H);
		DrawRect(FLinearColor(0.82f, 0.76f, 0.62f, A), X + W * 0.03f, Y + H * 0.04f, W * 0.455f, H * 0.92f);
		DrawRect(FLinearColor(0.82f, 0.76f, 0.62f, A), X + W * 0.515f, Y + H * 0.04f, W * 0.455f, H * 0.92f);
	}
	// строки — точно по линейке текстуры (2048x1280: первая строка 222 px, шаг 46 px, поле страницы 0.095 / 0.565 ширины)
	const FLinearColor Graphite(0.16f, 0.16f, 0.16f, A * 0.95f);
	const float LineH = H * 46.f / 1280.f;
	const float Pt = FMath::Max(6.f, LineH * 0.6f / FMath::Max(0.1f, U));
	auto LineY = [&](int32 K) { return Y + H * (222.f + 46.f * K) / 1280.f - LineH * 0.92f; };
	const float PageX[2] = { X + W * 0.1f, X + W * 0.57f };
	const float PageW = W * 0.36f;
	const int32 LinesPerPage = 20;
	DrawTextF(Title, PageX[0], LineY(0), EFont::Hand, Pt * 1.15f, Graphite, 0, false);
	const bool bTwoPages = Sketch.IsEmpty();
	int32 Page = 0, K = 1, Left = Chars;
	TArray<FString> Paras;
	Text.ParseIntoArray(Paras, TEXT("\n"), false);
	for (const FString& Para : Paras)
	{
		for (const FString& L : WrapText(Para, EFont::Hand, Pt, PageW))
		{
			if (Left <= 0)
			{
				break;
			}
			if (K > LinesPerPage)
			{
				if (!bTwoPages || Page == 1)
				{
					break;
				}
				Page = 1;
				K = 0;
			}
			DrawTextF(L.Left(Left), PageX[Page], LineY(K), EFont::Hand, Pt, Graphite, 0, false);
			Left -= L.Len() + 1;
			++K;
		}
	}
	// правая страница: набросок карандашом (если есть), иначе дата-штамп и пустые строки
	if (!Sketch.IsEmpty())
	{
		const bool bFamily = Sketch == TEXT("T_Sketch_Family") || Sketch == TEXT("T_Sketch_FamilyGraphite") || Sketch == TEXT("T_Sketch_FamilyDinner");
		const FString SketchAsset = bFamily ? TEXT("T_Sketch_SoupAtHome") : Sketch;
		if (UTexture2D* Sk = Tex(SketchAsset))
		{
			const float Aspect = static_cast<float>(Sk->GetSizeX()) / FMath::Max(1, Sk->GetSizeY());
			const float SW = FMath::Min(W * 0.36f, H * 0.7f * Aspect);
			const float SH = SW / Aspect;
			const float LeftEdge = X + W * 0.75f - SW * 0.5f, Top = Y + (H - SH) * 0.46f;
			const FLinearColor Ink(1.f, 1.f, 1.f, A);
			if (SketchProgress >= 1.f)
			{
				DrawTexture(Sk, LeftEdge, Top, SW, SH, 0, 0, 1, 1, Ink, BLEND_Translucent);
			}
			else if (SketchProgress > 0.f)
			{
				// Neighbouring pencil strokes lead and follow the hand across the page.
				constexpr int32 Bands = 80;
				for (int32 Row = 0; Row < Bands; ++Row)
				{
					const float V = float(Row) / Bands;
					const float Stroke = 0.055f * FMath::Sin(V * 16.f)
						+ 0.022f * FMath::Sin(V * 83.f) + 0.012f * FMath::Sin(V * 207.f);
					const float Reveal = FMath::Clamp(SketchProgress + Stroke * FMath::Sin(PI * SketchProgress), 0.f, 1.f);
					const float Y0 = FMath::RoundToFloat(Top + SH * V);
					const float Y1 = FMath::RoundToFloat(Top + SH * (Row + 1) / Bands);
					if (Reveal > 0.f && Y1 > Y0)
					{
						const float Feather = 0.072f * FMath::Sin(PI * SketchProgress);
						const float Solid = FMath::Max(0.f, Reveal - Feather);
						if (Solid > 0.f)
						{
							DrawTexture(Sk, LeftEdge, Y0, SW * Solid, Y1 - Y0, 0, V, Solid, 1.f / Bands, Ink, BLEND_Translucent);
						}
						for (int32 Pass = 0; Pass < 4; ++Pass)
						{
							const float Span = (Reveal - Solid) * 0.25f;
							const float Start = Solid + Span * Pass;
							DrawTexture(Sk, LeftEdge + SW * Start, Y0, SW * Span, Y1 - Y0, Start, V, Span, 1.f / Bands,
								FLinearColor(1.f, 1.f, 1.f, A * (0.875f - 0.25f * Pass)), BLEND_Translucent);
						}
					}
				}
			}
		}
	}
}

namespace
{
	constexpr float NotebookStartDelay = 0.45f;
	constexpr float NotebookCharsPerSecond = 32.f;
}

void ATWHUD::AdvanceNotebookLoading(ATWGameMode& GM)
{
	FTWStoryDirector& Story = GM.GetStory();
	if (!Story.IsHoldingForLoading()) { return; }
	const float FinishTime = NotebookStartDelay + Story.GetLoadingText().Len() / NotebookCharsPerSecond;
	if (LoadWriteClock < FinishTime)
	{
		LoadWriteClock = FinishTime + 0.01f;
	}
	else if (GM.IsLoadingDone())
	{
		Story.ReleaseLoading();
		UiSound(TEXT("S_BookClose"), 1, 0.5f);
	}
}

void ATWHUD::DrawNotebookLoading(ATWGameMode* GM, ATWPlayerController* PC)
{
	const FTWStoryDirector& Story = GM->GetStory();
	const float W = Canvas->ClipX, H = Canvas->ClipY, A = LoadAlpha;
	if (LoadWriteClock == 0.f) { UiSound(TEXT("S_BookOpen"), 1, 0.5f); }
	LoadWriteClock += GetWorld()->GetDeltaSeconds();
	DrawRect(FLinearColor(.025f, .019f, .015f, A), 0, 0, W, H);
	DrawTex(Tex(TEXT("T_UI_Vignette")), 0, 0, W, H, FLinearColor(1.f, 1.f, 1.f, A));
	const float NW = FMath::Min(W * .86f, H * 1.38f), NH = NW / 1.6f;
	const float NX = (W - NW) * .5f, NY = (H - NH) * .43f;
	const int32 Count = FMath::FloorToInt(FMath::Max(0.f, LoadWriteClock - NotebookStartDelay) * NotebookCharsPerSecond);
	DrawNotebook(NX, NY, NW, NH, Story.GetLoadingTitle(), Story.GetLoadingText(), Count, FString(), A);
	if (!Story.IsHoldingForLoading()) { return; }

	const bool bWritten = Count >= Story.GetLoadingText().Len();
	const TCHAR* Prompt = !bWritten ? TEXT("Дописать запись") : GM->IsLoadingDone() ? TEXT("Продолжить") : TEXT("Готовим главу…");
	const float PromptY = NY + NH + 10.f * U;
	const FLinearColor Paper(.95f,.85f,.67f,A);
	DrawTextF(Prompt, W * .5f, PromptY, EFont::TitleReg, 13.f, Paper, 1, false);
	if (!bWritten || GM->IsLoadingDone())
	{
		DrawTextF(TEXT("Пробел / щелчок мыши"), W * .5f, PromptY + 22.f * U, EFont::Label, 9.f, Paper, 1, false);
		AddButton(FBox2D(FVector2D(0,0), FVector2D(W,H)), LoadingGo, 0, true);
		if (PC->WasInputKeyJustPressed(EKeys::SpaceBar) || PC->WasInputKeyJustPressed(EKeys::Enter))
		{
			AdvanceNotebookLoading(*GM);
		}
	}
}

void ATWHUD::DrawStoryMenuButton(const ATWGameMode& GM, const ATWPlayerController& PC)
{
	if (!GM.IsStory() || PC.IsRadialOpen()) { return; }
	switch (ButtonLayer)
	{
	case EInputLayer::Base:
	case EInputLayer::Cinema:
	case EInputLayer::Briefing:
	case EInputLayer::Journal:
		break;
	default:
		return;
	}

	const bool bBelowTopBar = ButtonLayer == EInputLayer::Base && (GM.GetStory().GetHudMask() & FTWStoryDirector::HudTop);
	const float Top = (bBelowTopBar ? 52.f : 12.f) * U;
	const float Right = Canvas->ClipX - 16.f * U;
	const FBox2D Rect(FVector2D(Right - 112.f * U, Top), FVector2D(Right, Top + 34.f * U));
	const TGuardValue<EInputLayer> Layer(DrawLayer, ButtonLayer);
	const bool bHover = IsHover(Rect);
	if (!Panel(bHover ? TEXT("T_UI_BtnHover") : TEXT("T_UI_Seg"), Rect.Min.X, Top, Rect.GetSize().X, Rect.GetSize().Y, 6.f * U))
	{
		DrawRect(FLinearColor(0.13f, 0.10f, 0.075f, 0.96f), Rect.Min.X, Top, Rect.GetSize().X, Rect.GetSize().Y);
	}
	const FLinearColor Color = bHover ? Gold : Parchment;
	for (int32 Row = 0; Row < 3; ++Row)
	{
		DrawRect(Color, Rect.Min.X + 14.f * U, Top + (10.f + 5.f * Row) * U, 15.f * U, 2.f * U);
	}
	const FString Label = TEXT("Меню");
	const float Height = TextSizeF(Label, EFont::Title, 13.f).Y;
	DrawTextF(Label, Rect.Min.X + 40.f * U, Rect.GetCenter().Y - Height * 0.5f, EFont::Title, 13.f, Color, 0, true);
	AddButton(Rect, StoryMenu, 0, true);
	Blockers.Add(Rect);
}

void ATWHUD::DrawJournal(ATWGameMode* GM, ATWPlayerController* PC)
{
	if (!GM->IsStory())
	{
		return;
	}
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	FTWStoryDirector& St = GM->GetStory();
	// До подарка отца у Ивана ещё нет блокнота
	if (St.IsJournalUnlocked() && ButtonLayer == EInputLayer::Base && !bJournalOpen)
	{
		const float Top = (St.GetHudMask() & FTWStoryDirector::HudTop) ? 52.f * U : 12.f * U;
		const float Right = W - (16.f + 112.f + 8.f) * U; // beside the menu button
		const FBox2D R(FVector2D(Right - 152.f * U, Top), FVector2D(Right, Top + 34.f * U));
		const bool bHover = IsHover(R);
		const float Blink = St.IsJournalNew() ? 0.5f + 0.5f * FMath::Sin(GetWorld()->GetRealTimeSeconds() * 6.f) : 0.f;
		if (UTexture2D* Ic = Tex(TEXT("T_UI_Notebook")))
		{
			DrawTex(Ic, R.Min.X - 2.f * U, R.Min.Y, 44.f * U, 34.f * U);
		}
		Panel(TEXT("T_UI_Seg"), R.Min.X + 40.f * U, R.Min.Y + 3.f * U, R.GetSize().X - 40.f * U, 28.f * U, 6.f * U, FLinearColor(1.f, 1.f, 1.f, bHover ? 1.f : 0.85f));
		DrawTextF(TEXT("Блокнот (J)"), R.Min.X + 40.f * U + (R.GetSize().X - 40.f * U) * 0.5f, R.Min.Y + 8.f * U, EFont::Label, 9.f,
			FMath::Lerp(FLinearColor(0.9f, 0.82f, 0.62f), FLinearColor(1.f, 0.95f, 0.5f), Blink), 1, false);
		if (Blink > 0.f)
		{
			DrawRect(FLinearColor(1.f, 0.85f, 0.4f, 0.18f * Blink), R.Min.X - 4.f * U, R.Min.Y - 2.f * U, R.GetSize().X + 8.f * U, R.GetSize().Y + 4.f * U);
		}
		AddButton(R, JournalToggle, 0, true);
		Blockers.Add(R);
	}
	const FString& WriteId = St.GetJournalWrite();
	if (!WriteId.IsEmpty() && WriteId != PresentedJournalWriteId)
	{
		// Иван может начать запись, пока игрок уже читает прошлую страницу.
		if (bJournalOpen) { UiSound(TEXT("S_BookFlip"), 3, 0.5f); }
		else { UiSound(TEXT("S_BookOpen"), 1, 0.5f); }
		JournalCache = FTWStoryDirector::LoadJournal();
		JournalIndex = JournalCache.IndexOfByPredicate([&](const FTWJournalEntry& E) { return E.Id == WriteId; });
		JournalClock = 0.f;
		PresentedJournalWriteId = WriteId;
		bJournalOpen = true;
	}
	if (!bJournalOpen)
	{
		return;
	}
	if (ButtonLayer == EInputLayer::Journal) { JournalClock += GetWorld()->GetDeltaSeconds(); }
	DrawLayer = EInputLayer::Journal;
	GM->GetStory().ClearJournalNew();
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.6f), 0.f, 0.f, W, H);
	const float NW = FMath::Min(W * 0.8f, H * 1.45f), NH = NW / 1.6f;
	const float NX = (W - NW) * 0.5f, NY = (H - NH) * 0.42f;
	Blockers.Add(FBox2D(FVector2D(0.f, 0.f), FVector2D(W, H)));
	if (!JournalCache.IsValidIndex(JournalIndex))
	{
		DrawNotebook(NX, NY, NW, NH, TEXT("Блокнот"), TEXT("Пока пусто."), 100, FString(), 1.f);
	}
	else
	{
		const FTWJournalEntry& E = JournalCache[JournalIndex];
		const bool bWriting = !WriteId.IsEmpty() && WriteId == E.Id;
		const int32 Chars = bWriting ? FMath::FloorToInt(FMath::Max(0.f, JournalClock - 0.5f) * 24.f) : E.Text.Len();
		const float SketchProgress = bWriting ? FMath::Clamp((JournalClock - 1.25f) / 7.f, 0.f, 1.f) : 1.f;
		DrawNotebook(NX, NY, NW, NH, E.Title, E.Text, Chars, E.Sketch, 1.f, SketchProgress);
		if (ButtonLayer == EInputLayer::Journal && PC->WasInputKeyJustPressed(EKeys::SpaceBar))
		{
			JournalClock = 100.f;
		}
	}
	// листать и закрыть
	const float BY = NY + NH + 10.f * U, BH = 28.f * U;
	auto Btn = [&](float X0, float BW, const TCHAR* Label, int32 Action, int32 Param, bool bOn)
	{
		const FBox2D R(FVector2D(X0, BY), FVector2D(X0 + BW, BY + BH));
		Panel(TEXT("T_UI_Seg"), R.Min.X, R.Min.Y, BW, BH, 6.f * U, FLinearColor(1.f, 1.f, 1.f, bOn ? 1.f : 0.35f));
		DrawTextF(Label, R.GetCenter().X, BY + 6.f * U, EFont::Label, 9.f, FLinearColor(0.9f, 0.82f, 0.62f, bOn ? 1.f : 0.4f), 1, false);
		AddButton(R, Action, Param, bOn);
	};
	const bool bWriting = !WriteId.IsEmpty();
	Btn(NX, 120.f * U, TEXT("‹ Назад"), JournalPage, JournalIndex - 1, !bWriting && JournalIndex > 0);
	Btn(NX + NW - 120.f * U, 120.f * U, TEXT("Вперёд ›"), JournalPage, JournalIndex + 1, !bWriting && JournalIndex < JournalCache.Num() - 1);
	Btn(NX + NW * 0.5f - 90.f * U, 180.f * U, bWriting ? TEXT("Закрыть блокнот") : TEXT("Закрыть (J)"), JournalClose, 0, true);
}
