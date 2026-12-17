#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "TWTypes.h"
#include "TWPlayerController.generated.h"

DECLARE_DELEGATE_OneParam(FTWIntInputDelegate, int32);

class ATWUnit;
class ATWDigGrid;
class ATWGameMode;
class USkeletalMeshComponent;
class UAnimSequence;
class UMaterialInstanceDynamic;

/**
 * Нажатие правой кнопки ещё не означает приказ на движение
 * Протяжка задаёт направление строя, а удержание на месте открывает меню
 * Подсказки HUD должны различать эти случаи так же, как обработчик мыши
 *   1..7 — вызвать класс за припасы, X — стоп, B — щитовик разворачивает щит.
 */
UCLASS()
class TUNNELWAR_API ATWPlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	ATWPlayerController();

	UPROPERTY(EditAnywhere, Category = "RTS")
	ETWFaction PlayerFaction = ETWFaction::KingsLeave;

	bool IsBoxSelecting() const;
	void GetSelectionBox(FVector2D& OutMin, FVector2D& OutMax) const;
	int32 GetSelectedCount() const;

	/** Короткое сообщение внизу экрана (например, "не хватает припасов"). */
	const FString& GetNotice() const { return Notice; }
	float GetNoticeTime() const { return NoticeTime; }

	virtual void PlayerTick(float DeltaTime) override;

	void ShowNotice(const FString& Text);

	// для интерфейса (кнопки HUD)
	const TArray<TWeakObjectPtr<ATWUnit>>& GetSelection() const { return SelectedUnits; }
	void UI_Buy(int32 ClassIndex) { OnBuy(ClassIndex); }
	void UI_Stop() { OnStop(); }
	void UI_Brace() { OnBrace(); }
	// гранаты и стройка: кнопка/клавиша -> ЛКМ по месту (ПКМ / Esc — отмена)
	enum class ETargetMode : uint8 { None, Grenade, Sandbags, Wire, Flare, Charge, Binoc, Supply, Device, MG, SbSpawn, SbProp, Bayonet };
	ETargetMode GetTargetMode() const { return TargetMode; }
	void UI_Grenade() { BeginTargetMode(ETargetMode::Grenade); }
	void UI_Bayonet() { BeginTargetMode(ETargetMode::Bayonet); }
	ATWUnit* BayonetTargetAt(const FVector2D& Screen) const;
	bool IssueBayonetAt(const FVector2D& Screen);
	bool TryShootStoryTargetAt(const FVector2D& Screen);
	void UI_Sandbags() { BeginTargetMode(ETargetMode::Sandbags); }
	void UI_Wire() { BeginTargetMode(ETargetMode::Wire); }
	/** M — противогазы выделенным: если кто-то без маски — надеть всем, иначе снять. */
	void UI_Mask();
	/** K — поведение по кругу: на усмотрение -> держать позицию -> держать дистанцию. */
	void UI_Stance();
	/** L — медики: лечить сами / стрелять со всеми. */
	void UI_Medic();
	/** Точка пола под курсором (false — курсор не на открытом полу). */
	bool GetMouseFloorPoint(FVector& Out) const;
	bool GetStoryDoorUnderMouse(FIntPoint& OutCell) const;
	/** С111: кого из выделенных посадить за этот пулемёт (ближайший подходящий; если его стрелок выделен — он сам). */
	ATWUnit* PickGunnerFor(const class ATWMachineGun* MG) const;
	/** С111: пулемёт под курсором (в 110 см от точки пола) или nullptr. */
	class ATWMachineGun* MachineGunUnderMouse() const;
	/** Кто из выделенных бросит гранату в точку (ближайший с гранатой). */
	ATWUnit* PickThrower(const FVector& Where) const;
	// приказ «идти» с протяжкой ПКМ: призраки мест и стрелка; метки приказов
	struct FOrderMarker { FVector Pos; FVector Dir; double Born; int32 Kind; TArray<FVector> Spots; TWeakObjectPtr<ATWUnit> Target; };
	const TArray<FOrderMarker>& GetOrderMarkers() const { return Markers; }
	bool IsCommandDragging() const { return bCmdHeld; }
	/** Ставит постройку/ловушку: колесо мыши поворачивает её. */
	bool IsPlacing() const { return TargetMode == ETargetMode::Sandbags || TargetMode == ETargetMode::Wire || TargetMode == ETargetMode::MG
		|| TargetMode == ETargetMode::Supply || TargetMode == ETargetMode::Device || TargetMode == ETargetMode::SbProp; }
	void RotatePlacement(float Deg);
	/** Куда смотрит постройка в точке P: выбранный колесом поворот или «от бойца к месту». */
	float GetPlaceYaw(const FVector& P) const;
	/** Полугабарит постройки текущего режима (вдоль поворота, поперёк). */
	FVector2D GetPlaceFootprint() const;
	void GetCommandPreview(FVector& OutStart, FVector& OutDir, bool& bOutDrag, TArray<FVector>& OutSpots, TArray<bool>& OutCover) const
	{ OutStart = CmdStart; OutDir = CmdDir; bOutDrag = bCmdDrag; OutSpots = PreviewSpots; OutCover = PreviewCover; }
	/** Кому какое место: индекс места для каждого выделенного (щитовики вперёд, медики/офицер назад). */
	void AssignSpots(const TArray<FVector>& Spots, const FVector& Dir, bool bRoles, TArray<int32>& OutSpotOfUnit) const;
	/** Ряды строя (1..4): Z по кругу, колесо мыши при протяжке ПКМ. */
	int32 GetFormationRows() const { return FormationRows; }
	void AdjustRows(int32 Delta);
	void OnRowsKey() { AdjustRows(FormationRows >= 4 ? -3 : 1); }
	// круговое меню (ПКМ зажата на месте ~0.3 с): строй и кто идёт впереди
	static constexpr int32 RadialCount = 8;
	bool IsRadialOpen() const { return bRadial; }
	FVector2D GetRadialCenter() const { return CmdStartScreen; }
	int32 GetRadialHover() const { return RadialHover; }
	/** Сектор: подпись, значок (I_Form* / класс), доступен ли (есть ли такой класс среди выделенных), выбран ли сейчас. */
	void GetRadialItem(int32 Index, FString& OutLabel, bool& bOutEnabled, bool& bOutActive, int32& OutRows, ETWUnitClass& OutClass) const;
	/** Кто впереди: 0 — как обычно (щитовики, знаменосцы...), 1 щитовики, 2 знаменосцы, 3 инженеры, 4 солдаты. */
	uint8 GetLead() const { return LeadPick; }
	static const TCHAR* LeadName(uint8 Lead);
	static bool IsLeadClass(ETWUnitClass Class, uint8 Lead);
	/** Строй по ролям (передние места — ведущим) — при протяжке, из меню или когда выбран «кто впереди». */
	bool UsesRoles() const { return bCmdDrag || bRadial || LeadPick != 0; }
	int32 RowsNow() const;
	uint8 LeadNow() const;
	// «призраки» бойцов у укрытий (наведение на укрытие / ПКМ зажата)
	struct FGhostSpot { FVector Pos; FVector Dir; bool bLow; };
	const TArray<FGhostSpot>& GetGhostSpots() const { return GhostSpots; }
	bool IsHoverCoverPreview() const { return bHoverGhosts; }
	/** Способности роли (офицер / знаменосец) — отдельная панель над командами; клавиши R T Y U I. */
	struct FAbilityBtn { const TCHAR* Icon; const TCHAR* Label; FString Tip; int32 Slot; bool bEnabled; bool bActive; float Cd01; };
	void GetAbilityButtons(TArray<FAbilityBtn>& Out) const;
	void UseAbility(int32 Slot);
	void OnAbility0() { UseAbility(0); }
	void OnAbility1() { UseAbility(1); }
	void OnAbility2() { UseAbility(2); }
	void OnAbility3() { UseAbility(3); }
	void OnAbility4() { UseAbility(4); }
	ATWUnit* FindSelected(ETWUnitClass Class, const FVector* Near = nullptr) const;
	uint8 GetPendingDevice() const { return PendingDevice; }
	static constexpr float SandbagsCost = 20.f;
	static constexpr float WireCost = 15.f;
	static constexpr float SupplyCost = 40.f;
	static constexpr float MGCost = 60.f;
	void SelectAllArmy();
	void ReturnSelectedToBase();
	void SelectOnly(ATWUnit* Unit);
	void RestoreStorySelection(const TArray<TWeakObjectPtr<ATWUnit>>& Previous);
	void MoveSelectedTo(const FIntPoint& Cell);
	void FocusCameraOn(const FVector& WorldLocation);

	// меню и пауза
	bool IsPauseMenuOpen() const { return bPauseMenu; }
	bool CanCommand() const;
	/** Esc / P: пауза с мини-меню (в главном меню — закрыть «Историю»). */
	void TogglePauseMenu();
	void OpenPauseMenu();
	void StartNewGame(int32 Side);
	/** переход на уровень через 2 кадра — сначала HUD рисует экран загрузки (он и висит на экране, пока грузится). */
	void RequestTravel(const FString& Options, int32 Kind);
	bool IsTravelPending() const { return PendingTravelFrames > 0; }
	int32 GetTravelKind() const { return PendingTravelKind; }
	const FString& GetTravelMission() const { return PendingTravelMission; }
	const FString& GetTravelTitle() const { return PendingTravelTitle; }
	/** Главное меню -> «Песочница»: карта для самостоятельных проверок (?sandbox). */
	void StartSandbox(int32 Side);

	// песочница: панель справа
	int32 SbFaction = 0;      // кого ставить: 0 — Отпуск короля, 1 — Декрет королевы, 2 — гули
	int32 SbClass = 0;        // класс бойца для SbSpawn
	int32 SbProp = 0;         // 0 пулемёт, 1 капкан, 2 растяжка, 3 яма, 4 динамит, 5 ракета, 6 взрыв, 7 газ, 8 мешки
	int32 SbCount = 1;        // сколько бойцов за клик
	int32 SbTimeIdx = 2;      // скорость времени: ×0.25 / ×0.5 / ×1 / ×2
	bool bSbPanel = true;     // панель развёрнута
	/** Кнопки панели песочницы: Kind — что за кнопка (см. ATWHUD::EAction), Param — её номер. */
	void SandboxUI(int32 Kind, int32 Param);
	FString GetSandboxHint() const;
	/** Можно ли выделять и вести этого бойца (свой; в песочнице с «Управлять всеми» — любой). */
	bool CanControl(const ATWUnit* Unit) const;
	void RestartMatch();
	void GoToMainMenu();
	void QuitToDesktop();
	/** F11 / Alt+Enter / кнопка меню: окно <-> весь экран (без рамки, разрешение рабочего стола). */
	void ToggleFullscreen();
	bool IsFullscreen() const;
	int32 MenuSide = 0;
	int32 PendingTravelFrames = 0;
	int32 PendingTravelKind = 0;     // 0 — главное меню, 1 — бой, 2 — песочница, 3 — сюжет
	FString PendingTravelTitle;
	FString PendingTravelMission;
	FString PendingTravelOptions;        // выбранная в главном меню сторона: 0 — Отпуск короля, 1 — Декрет королевы
	bool bShowAbout = false;   // панель «История» в главном меню
	bool bShowCampaign = false;   // список сюжетных миссий
	/** Запустить сюжетную миссию Story/<Id>.json. */
	void StartMission(const FString& Id);
	/** блокнот Ивана (J). */
	void ToggleJournal();
	bool bShowSettings = false;
	// переназначение клавиш
	bool bShowKeys = false;
	int32 RebindIndex = -1;               // ждём нажатия новой клавиши для этого действия
	void StartRebind(int32 Action) { RebindIndex = Action; }
	void ResetKeyBindings();
	/** (Пере)привязать переназначаемые клавиши — отдельный слой ввода. */
	void BindRemappable();
	/** Строка настроек: 0-2 громкость, 3 сложность, 4 качество, 5 разрешение, 6 экран. bWrap — по кругу. */
	void AdjustSetting(int32 Row, int32 Delta, bool bWrap = false);
	/** задать настройку точно (громкость 0..1, номер варианта, 0/1); bSave=false — пока тянут ползунок. */
	void SetSetting(int32 Row, float Value, bool bSave = true);

	// консольные команды (тест/отладка, консоль — клавиша ~)
	/** TWGo 0|1|2 — выделенные (или вся армия) идут на точку A/B/C. */
	UFUNCTION(Exec) void TWGo(int32 Point);
	/** TWWave — волна заражённых прямо сейчас. */
	UFUNCTION(Exec) void TWWave();
	/** TWStory m01 — запустить сюжетную миссию (Story/m01.json). */
	UFUNCTION(Exec) void TWStory(const FString& Id);
	/** TWStoryState — состояние сценария в лог и на экран (часы, флаги, задачи, сработавшие триггеры). */
	UFUNCTION(Exec) void TWStoryState();
	/** TWBoom — взрыв у первого выделенного бойца (проверка эффектов). */
	UFUNCTION(Exec) void TWBoom();
	/** TWProps — поставить у базы «Максим» и все ловушки/динамит (проверка моделей и текстур). */
	UFUNCTION(Exec) void TWProps();
	/** TWKill — убить первого выделенного бойца (проверка регдолла). */
	UFUNCTION(Exec) void TWKill();
	/** TWImpale [1=гуль] — знаменосец и враг в 3 м, рывок «насадил и сбросил» крупным планом. */
	UFUNCTION(Exec) void TWImpale(int32 bGhoul = 1, float RepeatEvery = 0.f);
	FTimerHandle ImpaleTestTimer;
	UPROPERTY(Transient) TObjectPtr<UInputComponent> RemapInput;
	/** TWFind <тип> [дистанция камеры] — камера на ближайший к базе реквизит типа (7 кости, 8 грибы, 9 фонарь...). */
	UFUNCTION(Exec) void TWFind(int32 PropType, float ArmLength = 420.f, int32 Skip = 0);
	/** TWFlare [повтор, с] — офицер у базы стреляет ракетницей на 8 м (проверка модели/анимации/звука). */
	UFUNCTION(Exec) void TWFlare(float RepeatEvery = 0.f);
	FTimerHandle FlareTestTimer;
	/** TWFinishTest <класс: 0 солдат, 1 офицер, 4 знаменосец, 5 трапер, 6 щитовик> [повтор, с] — раненый враг и боец, который его добивает. */
	UFUNCTION(Exec) void TWFinishTest(int32 ClassIndex = 0, float RepeatEvery = 0.f);
	FTimerHandle FinishTestTimer;
	/** TWStabTest <класс: 0 солдат, 1 офицер, 4 знаменосец, 6 щитовик> [повтор, с] [1 = враг-человек] — добивание стоящего вблизи. */
	UFUNCTION(Exec) void TWStabTest(int32 ClassIndex = 0, float RepeatEvery = 0.f, int32 bHuman = 0);
	FTimerHandle StabTestTimer;
	/** TWIdleTest — у базы солдат и офицер, сразу вариации покоя (фото, греет руки, часы); повтор каждые 7 с. */
	UFUNCTION(Exec) void TWIdleTest();
	FTimerHandle IdleTestTimer;
	TArray<TWeakObjectPtr<ATWUnit>> IdleTestUnits;
	int32 FinishTestRound = 0;
	/** Отладка: выделить своего бойца класса (0 солдат, 1 офицер, 2 медик...), камеру к нему крупно. Нет такого — вызвать. */
	UFUNCTION(Exec) void TWLook(int32 ClassIndex, float ArmLength = 420.f);
	/** Отладка: выделенные (или двое своих у камеры) — тяжело ранены. */
	UFUNCTION(Exec) void TWWound(int32 bLight = 0);
	void ClearSelectionPublic() { ClearSelection(); }

protected:
	virtual void BeginPlay() override;
	virtual void SetupInputComponent() override;

private:
	void OnSelectPressed();
	void OnSelectReleased();
	void OnCommand();
	void OnBuy(int32 ClassIndex);
	void OnStop();
	void OnBrace();
	void OnGrenadeKey() { BeginTargetMode(ETargetMode::Grenade); }
	void OnSandbagsKey() { BeginTargetMode(ETargetMode::Sandbags); }
	void OnWireKey() { BeginTargetMode(ETargetMode::Wire); }
	void BeginTargetMode(ETargetMode Mode, uint8 Device = 0);
	void ExecuteTargetMode();
	ETargetMode TargetMode = ETargetMode::None;
	float PlaceYaw = 0.f;
	bool bPlaceYawSet = false;
	void OnSelectAllKey() { if (CanCommand()) { SelectAllArmy(); } }
	void OnHomeKey() { if (CanCommand()) { ReturnSelectedToBase(); } }
	bool bPauseMenu = false;
	bool bPausedByMenu = false;
	void OnFocusAlert();
	void SelectSameClassOnScreen(ATWUnit* Like);
	double LastClickTime = 0.0;
	TWeakObjectPtr<ATWUnit> LastClickUnit;
	class ATWHUD* GetTWHUD() const;

	void ClearSelection();
	void AddToSelection(ATWUnit* Unit);
	void CleanupSelection();
	ATWGameMode* GetGM() const;
	/** Один из выделенных бойцов отвечает на выделение/приказ (0 — Select, 1 — Move, 2 — Attack). */
	void AckBark(int32 Kind);

	TArray<TWeakObjectPtr<ATWUnit>> SelectedUnits;
	void OnCommandReleased();
	void UpdateCommandPreview();
	/** Места строя для текущей точки и направления (без разбора протяжки мышью). */
	void RefreshSpots();
	bool CanUseCover() const;
	FVector DefaultDir(const FVector& To) const;
	bool bCmdHeld = false;
	bool bCmdDrag = false;
	FVector CmdStart = FVector::ZeroVector;
	FVector CmdDir = FVector::ForwardVector;
	FVector2D CmdStartScreen = FVector2D::ZeroVector;
	// двойной ПКМ — бегом
	double LastCmdPress = -10.0;
	FVector2D LastCmdScreen = FVector2D::ZeroVector;
	bool bCmdRun = false;
	int32 FormationRows = 1;
	uint8 PendingDevice = 0;
	TArray<FVector> PreviewSpots;
	TArray<bool> PreviewCover;
	TArray<FOrderMarker> Markers;
	// круговое меню
	bool bRadial = false;
	int32 RadialHover = -1;
	double CmdPressTime = 0.0;
	uint8 LeadPick = 0;
	void CloseRadial() { bRadial = false; RadialHover = -1; }
	/** Ведущие идут сразу, остальные — следом с задержкой (кто «идёт первым»). */
	struct FDelayedMove { TWeakObjectPtr<ATWUnit> Unit; FVector Spot; FVector Face; bool bRun; double At; bool bCover = false; bool bLow = false; FVector CoverDir = FVector::ZeroVector; };
	TArray<FDelayedMove> DelayedMoves;
	void CancelDelayedForSelection();
	// призраки у укрытий
	void UpdateGhosts(float DeltaTime);
#if !UE_BUILD_SHIPPING
	void TickCoverPreviewTest();
	void TickStoryDoorPlaytest();
#endif
	UPROPERTY(Transient) TObjectPtr<AActor> GhostHolder;
	UPROPERTY(Transient) TArray<TObjectPtr<USkeletalMeshComponent>> Ghosts;
	UPROPERTY(Transient) TArray<TObjectPtr<UAnimSequence>> GhostAnims;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> GhostMat;
	TArray<TWeakObjectPtr<ATWUnit>> GhostOwners;
	bool bGhostMatTried = false;
	float HoverTimer = 0.f;
	TArray<FVector> HoverSpots;
	TArray<bool> HoverCover;
	FVector HoverDir = FVector::ForwardVector;
	bool bHoverGhosts = false;
	TArray<FGhostSpot> GhostSpots;

	bool bSelectHeld = false;
	FVector2D SelectStart = FVector2D::ZeroVector;

	FString Notice;
	float NoticeTime = 0.f;

	static constexpr float DragThreshold = 8.f;
};
