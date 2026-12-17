#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "TWTypes.h"
#include "TWStory.h"
#include "TWHUD.generated.h"

class ATWGameMode;
class ATWPlayerController;
class ATWUnit;
class UTexture2D;
class USoundBase;
struct FSlateFontInfo;

/** Кнопка интерфейса (прямоугольник на экране + действие). */
struct FTWHudButton
{
	FBox2D Rect;
	int32 Action = 0;
	int32 Param = 0;
	bool bEnabled = true;
};

/**
 * Интерфейс в стиле классических RTS:
 *   верхняя панель — фракция, припасы, отряд, боевой дух, точки A/B/C, таймер волны орков;
 *   нижняя панель — миникарта (клик — камера, ПКМ — приказ), выделенные юниты с портретами,
 *   хотбар вызова классов с портретами/ценой/подсказкой, кнопки команд.
 * Всё рисуется через Canvas, клики обрабатывает HandleClick (вызывает контроллер).
 */
UCLASS()
class TUNNELWAR_API ATWHUD : public AHUD
{
	GENERATED_BODY()

public:
	virtual void DrawHUD() override;

	/** Курсор над интерфейсом? (тогда клик не уходит в мир) */
	bool IsOverUI(const FVector2D& ScreenPos) const;
	bool BlocksWorldInput() const;
	bool IsLoadingInputBlocked() const;
	bool IsJournalOpen() const { return bJournalOpen || ReadingLore != INDEX_NONE; }
	/** приглушённый цвет здоровья (глина -> охра -> шалфей). */
	static FLinearColor HealthColor(float H01, bool bInfected);
	/** Обработать клик по интерфейсу. bRight — правая кнопка. */
	bool HandleClick(const FVector2D& ScreenPos, bool bRight, ATWPlayerController* PC);

	enum EAction : int32 { None = 0, Buy, Stop, Brace, SelectAll, Home, SelectOne,
		MenuNew, MenuSide, MenuAbout, MenuQuit, PauseResume, PauseRestart, PauseMainMenu, PauseQuit, SettingsToggle, SettingDec, SettingInc, MenuDifficulty, KeysToggle, KeyRebind, KeysReset,
		Grenade, Sandbags, Wire, MaskCmd, StanceCmd, MedicCmd, AbilityCmd,
		MenuSandbox, SbFaction, SbSpawn, SbProp, SbCount, SbSel, SbToggle, SbClear, SbTime, SbPanel,
		MenuCampaign, CampaignStart, StoryGo, StorySkip, SettingSet, SettingSlider,
		JournalToggle, JournalClose, JournalPage, LoadingGo, StoryMenu, Bayonet, ReadLore, StoryInteract };

	/** как рисовать текст (0 — простой, 1 — книжный: свои шрифты из ассетов; см. TWHUD.cpp). */
	static int32 GetFontMode();
	static void SetFontMode(int32 Mode);

private:
	// части интерфейса
	void DrawTracers(ATWGameMode* GM, APlayerController* PC);
	void DrawEffects(ATWGameMode* GM, APlayerController* PC);
	void DrawUnitBars(ATWGameMode* GM, APlayerController* PC);
	/** Значки событий над местом и на миникарте. */
	void DrawPings(ATWGameMode* GM, APlayerController* PC);
	/** Значок с подложкой и шкалой под ним (Progress < 0 — без шкалы). */
	void DrawClassBadge(ETWUnitClass Class, float X, float Y, float S, const FLinearColor& Tint = FLinearColor::White);
	void DrawStatusIcon(const TCHAR* Icon, float X, float Y, float S, const FLinearColor& Tint, float Progress, const FLinearColor& BarColor);
	void DrawPointMarkers(ATWGameMode* GM, APlayerController* PC);
	void DrawSelectionBox(ATWPlayerController* PC);
	void DrawTopBar(ATWGameMode* GM, ATWPlayerController* PC);
	void DrawBottomPanel(ATWGameMode* GM, ATWPlayerController* PC);
	void DrawSubtitles(ATWGameMode* GM, float CenterX, float BottomY);
	void DrawDownedMarker(const class ATWUnit* Unit, APlayerController* PC);
	/** Летящие/лежащие гранаты: красный круг поражения на полу (видно, куда не стоять). */
	void DrawGrenades(ATWGameMode* GM, APlayerController* PC);
	/** Режим прицела гранаты/стройки: круг под курсором, подсказка. */
	void DrawTargeting(ATWGameMode* GM, ATWPlayerController* PC);
	/** Песочница: панель инструментов справа (создать бойцов/гулей, поставить предметы, ранить/убить выделенных, правила). */
	void DrawSandbox(ATWGameMode* GM, ATWPlayerController* PC);
	void SbButton(const FString& Text, float X, float Y, float W, float H, int32 Action, int32 Param, bool bActive, const FLinearColor& Accent);
	/** Метки приказов (зелёная стрелка, кольца мест, красная метка цели) и призраки строя при протяжке ПКМ. */
	void DrawOrderMarkers(ATWPlayerController* PC);
	/** Способности роли (офицер/знаменосец) — панель над командами. */
	void DrawAbilities(ATWPlayerController* PC, float X, float Y);
	void DrawFloorArrow(APlayerController* PC, const FVector& At, const FVector& Dir, float Len, float Width, const FLinearColor& Color, float Thick);
	void DrawFloorDashes(APlayerController* PC, const FVector& From, const FVector& To, const FLinearColor& Color, float Thick);
	void DrawFloorRing(APlayerController* PC, const FVector& Center, float Radius, const FLinearColor& Color, float Thick, int32 Segments = 40);
	void DrawMinimap(ATWGameMode* GM, ATWPlayerController* PC, const FBox2D& Rect);
	void DrawSelectionInfo(ATWGameMode* GM, ATWPlayerController* PC, const FBox2D& Rect);
	void DrawHotbar(ATWGameMode* GM, ATWPlayerController* PC, float X, float Y);
	void DrawCommands(ATWGameMode* GM, ATWPlayerController* PC, float X, float Y);
	FVector2D TooltipSize(const TArray<FString>& Lines) const;
	FVector2D PlaceCoverTooltip(ATWPlayerController* PC, const FVector2D& Size) const;
	void DrawTooltip(const TArray<FString>& Lines, const FLinearColor& TitleColor, float X, float BottomY);
	void DrawMatchResult(ATWGameMode* GM, ATWPlayerController* PC);
	/** сюжет — задачи (слева сверху), реплика с портретом (внизу), подсказка, брифинг перед боем. */
	void DrawStory(ATWGameMode* GM, ATWPlayerController* PC);
	float StoryTextBottom = 0.f; // bottom of free space above the lower HUD this frame
	// сюжет — имена над героями, кино-полосы, затемнение с титром главы, блокнот Ивана
	void DrawStoryLabels(ATWGameMode* GM);
	void DrawStoryCinema(ATWGameMode* GM);
	void DrawJournal(ATWGameMode* GM, ATWPlayerController* PC);
	void DrawStoryMenuButton(const ATWGameMode& GM, const ATWPlayerController& PC);
	/** Разворот блокнота: страница с заголовком и текстом (Chars — сколько букв уже написано), справа — набросок. */
	void DrawNotebook(float X, float Y, float W, float H, const FString& Title, const FString& Text, int32 Chars, const FString& Sketch, float A, float SketchProgress = 1.f);
	void DrawNotebookLoading(ATWGameMode* GM, ATWPlayerController* PC);
	void AdvanceNotebookLoading(ATWGameMode& GM);
public:
	void ToggleJournal();
private:
	float CinemaK = 0.f;
	bool bJournalOpen = false;
	int32 ReadingLore = INDEX_NONE;
#if !UE_BUILD_SHIPPING
	static constexpr const TCHAR* SofiaPosterId=TEXT("ch3c_lore_cell:17,3");
	bool bSofiaAtPoster = false;
	bool bSofiaLoreChecked = false;
	uint32 SofiaPageFrame = 0, SofiaPropFrame = 0;
#endif
	void DrawLore(ATWGameMode& GM, ATWPlayerController& PC);
	FString PresentedJournalWriteId;
	int32 JournalIndex = -1;
	float JournalClock = 0.f;
	TArray<FTWJournalEntry> JournalCache;
	float LoadWriteClock = 0.f;
	// ползунки настроек, проверка шрифтов и снимки экрана (-twshot)
	int32 DragSlider = -1;
	TMap<int32, FBox2D> SliderRects;
	bool bFontTest = false;
	void DrawFontTest();
	void TickShots(ATWGameMode* GM, ATWPlayerController* PC);
#if !UE_BUILD_SHIPPING
	void TickChapterPlaytest(ATWGameMode& GM, ATWPlayerController& PC);
	void TickMenuPlaytest(ATWGameMode& GM, ATWPlayerController& PC);
	void TickChapterFivePlaytest(ATWGameMode& GM, ATWPlayerController& PC);
	void TickLoreRoute(ATWGameMode& GM, ATWPlayerController& PC);
	void TickBayonetPlaytest(ATWGameMode& GM, ATWPlayerController& PC);
#endif
	// круговое меню строя (ПКМ зажата на месте); подсказки при наведении на интерфейс и на мир
	void DrawRadial(ATWPlayerController* PC);
	/** Подсказка, если курсор в R: копится за кадр (последняя побеждает), рисуется поверх всего через ~0.35 с. */
	void HoverTip(const FBox2D& R, const FString& Title, const FString& Body);
	/** Что под курсором в мире: боец, пулемёт, ящик, мешки, колючка, точка — подсказка. */
	void DrawWorldHover(ATWGameMode* GM, ATWPlayerController* PC);
	void FlushHoverTip(bool bAllow);
	FString TipTitle, TipBody, TipShown;
	double TipSince = 0.0;
	/** Список миссий кампании в главном меню. */
	void DrawCampaign(const TArray<FTWStoryDirector::FEntry>& Chapters, int32 NextChapter);
	TOptional<TArray<FTWStoryDirector::FEntry>> MenuChapters;
	TArray<FString> CampaignIds;
	void DrawMainMenu(ATWGameMode* GM, ATWPlayerController* PC);
	void DrawPauseMenu(ATWGameMode* GM, ATWPlayerController* PC);
	void MenuButton(const FString& Text, float X, float Y, float W, float H, int32 Action, const FLinearColor& Accent, int32 Param = 0);
	/** Окно «Настройки»: громкость, сложность, качество, разрешение, экран. */
	void DrawSettings(ATWPlayerController* PC);
	void DrawKeys(ATWPlayerController* PC);
	/** Чёткий крупный текст (шрифт Slate нужного размера, а не растянутый мелкий). SizePx — высота в пикселях при 720p. */
	void DrawBigText(const FString& Text, float X, float Y, const FLinearColor& Color, float SizePx, bool bCenter, bool bBold = true);

	// оформление («окопная хроника»: клёпаная сталь, латунь, бумага донесений)
	enum class EFont : uint8 { Title, TitleReg, Label, Body, Hand };   // Hand — рукописный (блокнот Ивана, С116)
	/** Перенос текста по словам под ширину MaxW. */
	TArray<FString> WrapText(const FString& Text, EFont F, float Pt, float MaxW) const;
	/** Шрифт нужного кегля (Pt — размер Slate при 720p; умножается на масштаб U). Свои TTF из <проект>/Fonts, иначе Roboto. */
	bool FontInfo(EFont F, float Pt, FSlateFontInfo& Out) const;
	FVector2D TextSizeF(const FString& Text, EFont F, float Pt) const;
	/** Текст своим шрифтом; Align: 0 — слева, 1 — по центру, 2 — справа. Возвращает ширину. */
	float DrawTextF(const FString& Text, float X, float Y, EFont F, float Pt, const FLinearColor& Color, int32 Align = 0, bool bShadow = true);
	/** 9-кусочная текстура: углы не растягиваются (TexMargin — поле в пикселях текстуры, ScreenMargin — на экране). */
	void Draw9(UTexture2D* T, float X, float Y, float W, float H, float TexMargin, float ScreenMargin, const FLinearColor& Tint = FLinearColor::White);
	/** Панель из набора T_UI_* (поля текстур известны); false — текстуры нет. */
	bool Panel(const TCHAR* Name, float X, float Y, float W, float H, float ScreenMargin, const FLinearColor& Tint = FLinearColor::White);
	/** Окно: сталь, заголовок, латунный разделитель. */
	void DrawWindow(float X, float Y, float W, float H, const FString& Title);
	void SmallButton(const FString& Text, const FBox2D& R, int32 Action, int32 Param);
	UTexture2D* Emblem(ETWFaction F);
	/** Экран загрузки: при старте уровня (пока грузится содержимое) и перед переходом на другой уровень. */
	void DrawLoading(ATWGameMode* GM, ATWPlayerController* PC);
	float LoadClock = 0.f;
	uint8 OpeningReadyFrames = 0;
	float LoadAlpha = 1.f;
	float LoadIllustrationTime = 0.f;
	int32 LoadArt = -1;
#if !UE_BUILD_SHIPPING
	uint8 CapturedLoadingPhases = 0;
#endif

	// примитивы
	void DrawBar(float X, float Y, float W, float H, float Value01, const FLinearColor& Fill);
	void DrawTex(UTexture2D* Texture, float X, float Y, float W, float H, const FLinearColor& Tint = FLinearColor::White);
	/** текстура с поворотом вокруг центра (стрелки часов). */
	void DrawTexRot(UTexture2D* Texture, float X, float Y, float W, float H, float AngleDeg, const FLinearColor& Tint = FLinearColor::White);
	/** офицерские карманные часы (латунь, чёрная эмаль). X, Y — левый верх, Wd — ширина (высота = 1.25 Wd); углы стрелок от 12 часов по часовой. */
	void DrawPocketWatch(float X, float Y, float Wd, float HourDeg, float MinDeg, float SecDeg, float Alpha = 1.f);
	// телеграмма с фронта (меню), сейсмограф (волна), магазин бойца
	void DrawTelegram(float X, float Y, float TW);
	void DrawSeismograph(float X, float Y, float SW, float SH, float Danger);
	void DrawMagazine(class ATWUnit* Unit, float AX, float AY, float StepPx);
	int32 TeleIdx = -1;
	double TeleStart = 0.0;
	TWeakObjectPtr<class ATWUnit> AmmoUnit;
	int32 AmmoLast = -1;
	int32 EjectSlot = 0;
	double AmmoEjectT = -10.0;
	// телеграфная лента сообщений, счётчик припасов, компас, жетоны павших, щелчки аппарата
	void DrawNoticeTape(const FString& Notice, float NoticeTime, float CX, float Y);
	void DrawOdometer(float X, float Y, float CellW, float CellH, float Value, int32 Digits);
	void DrawCompass(APlayerController* PC, float CX, float CY, float D);
	void DrawDogTags(ATWGameMode* GM);
	/** Текстура из трёх кусков по ширине (концы не растягиваются). */
	void Draw3H(UTexture2D* T, float X, float Y, float W, float H, float TexMargin, float ScreenMargin, const FLinearColor& Tint = FLinearColor::White);
	void TeleTick(float Volume, bool bSpace = false);
	FString NoticeText;
	double NoticeStart = 0.0;
	int32 NoticeTyped = 0;
	int32 TeleTyped = 0;
	double LastTeleTick = 0.0;
	float OdoShown = -1.f;
	float CompassAngle = 0.f;
	float CompassVel = 0.f;
	bool bCompassInit = false;
	/** С108: самопроверка (-twshot) — «курсор» для снимка подсказки. */
	FVector2D ShotMouse = FVector2D(-1.f, -1.f);
	// С109: жетоны уходят с анимацией, звуки интерфейса держатся ссылкой
	double TagPrevNow = 0.0;
	void DrawMGOrder(class ATWGameMode* GM, class ATWPlayerController* PC);
	void UiSound(const TCHAR* Base, int32 Variants, float Volume);
	UPROPERTY(Transient)
	TMap<FString, TObjectPtr<USoundBase>> UiSounds;
	TSet<FString> UiSoundsMissing;
	void DrawOrderSlot(const TCHAR* Icon, const TCHAR* Caption, const FString& Key, const FBox2D& Box,
		bool bHover, bool bEnabled, bool bActive, float Cooldown);
	void DrawSlot(UTexture2D* Content, float X, float Y, float S, bool bHover, bool bEnabled, bool bSelected = false);
	void DrawLabel(const FString& Text, float X, float Y, const FLinearColor& Color, float Scale, bool bCenter = false, bool bShadow = true);
	void DrawFrame(float X, float Y, float W, float H, const FLinearColor& Color, float T = 1.f);
	UTexture2D* Tex(const FString& Name);
	UTexture2D* Portrait(ETWFaction Faction, ETWUnitClass Class);
	void AddButton(const FBox2D& R, int32 Action, int32 Param, bool bEnabled);
	enum class EInputLayer : uint8 { Base, Cinema, Briefing, Journal, Result, Pause, Settings, Keys, Loading };
	EInputLayer GetInputLayer(const ATWPlayerController* PC, const ATWGameMode* GM) const;
	bool IsHover(const FBox2D& R) const { return DrawLayer == ButtonLayer && R.IsInside(Mouse); }
	EInputLayer DrawLayer = EInputLayer::Base;
	EInputLayer ButtonLayer = EInputLayer::Base;
	void UpdateMinimapTexture(ATWGameMode* GM);
	bool MinimapToCell(const FVector2D& P, FIntPoint& OutCell) const;

	UPROPERTY(Transient)
	TMap<FString, TObjectPtr<UTexture2D>> TexCache;

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> MinimapTex;

	TArray<FTWHudButton> Buttons;
	TArray<FBox2D> Blockers;
	FBox2D MinimapRect = FBox2D(ForceInit);
	FIntPoint GridSize = FIntPoint(64, 64);
	FVector2D Mouse = FVector2D(-1.f, -1.f);
	float U = 1.f;          // масштаб интерфейса (720p = 1)
	float MinimapTimer = 0.f;
	TArray<TWeakObjectPtr<ATWUnit>> ShownSelection;
	TWeakObjectPtr<class ATWDigGrid> Grid0;
	bool bFullscreenUI = false;   // главное меню / пауза / итог боя: все клики — в интерфейс
	float MenuClock = 0.f;
};
