#include "TWPlayerController.h"
#include "TWPerf.h"
#include "TWUnit.h"
#include "TWDigGrid.h"
#include "TWSettings.h"
#include "TWGameMode.h"
#include "Components/InputComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "InputCoreTypes.h"
#include "TWHUD.h"
#include "TWCameraPawn.h"
#include "TWCapturePoint.h"
#include "TWFieldProps.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "GameFramework/GameUserSettings.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Engine.h"
#include "TimerManager.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/AnimSequence.h"
#include "Materials/MaterialInstanceDynamic.h"

ATWPlayerController::ATWPlayerController()
{
	bShowMouseCursor = true;
	DefaultMouseCursor = EMouseCursor::Default;
}

void ATWPlayerController::BeginPlay()
{
	Super::BeginPlay();
	BindRemappable();

	FInputModeGameAndUI InputMode;
	InputMode.SetHideCursorDuringCapture(false);
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	SetInputMode(InputMode);
}

void ATWPlayerController::SetupInputComponent()
{
	Super::SetupInputComponent();

	// клики и пауза работают и когда игра на паузе (кнопки меню)
	InputComponent->BindAction(TEXT("Select"), IE_Pressed, this, &ATWPlayerController::OnSelectPressed).bExecuteWhenPaused = true;
	InputComponent->BindAction(TEXT("Select"), IE_Released, this, &ATWPlayerController::OnSelectReleased).bExecuteWhenPaused = true;
	InputComponent->BindAction(TEXT("Pause"), IE_Pressed, this, &ATWPlayerController::TogglePauseMenu).bExecuteWhenPaused = true;
	InputComponent->BindAction(TEXT("Fullscreen"), IE_Pressed, this, &ATWPlayerController::ToggleFullscreen).bExecuteWhenPaused = true;
	InputComponent->BindAction(TEXT("Command"), IE_Pressed, this, &ATWPlayerController::OnCommand);
	InputComponent->BindAction(TEXT("Command"), IE_Released, this, &ATWPlayerController::OnCommandReleased);
	// Стоп/щит, граната, мешки, проволока, маска, поведение, медики, строй, способности — переназначаемые: BindRemappable()
	InputComponent->BindAction(TEXT("SelectAll"), IE_Pressed, this, &ATWPlayerController::OnSelectAllKey);
	InputComponent->BindAction(TEXT("Home"), IE_Pressed, this, &ATWPlayerController::OnHomeKey);
	InputComponent->BindAction(TEXT("FocusAlert"), IE_Pressed, this, &ATWPlayerController::OnFocusAlert);
	InputComponent->BindKey(EKeys::J, IE_Pressed, this, &ATWPlayerController::ToggleJournal);
	for (int32 i = 0; i < TW::NumBuyableClasses; ++i)
	{
		InputComponent->BindAction<FTWIntInputDelegate>(FName(*FString::Printf(TEXT("Buy%d"), i + 1)), IE_Pressed, this, &ATWPlayerController::OnBuy, i);
	}
}

void ATWPlayerController::BindRemappable()
{
	TWSettings::Load();
	if (!RemapInput)
	{
		RemapInput = NewObject<UInputComponent>(this, TEXT("TWRemapInput"));
		RemapInput->RegisterComponent();
		PushInputComponent(RemapInput);
	}
	RemapInput->KeyBindings.Reset();
	RemapInput->BindKey(TWSettings::Key(TWSettings::KGrenade), IE_Pressed, this, &ATWPlayerController::OnGrenadeKey);
	RemapInput->BindKey(TWSettings::Key(TWSettings::KSandbags), IE_Pressed, this, &ATWPlayerController::OnSandbagsKey);
	RemapInput->BindKey(TWSettings::Key(TWSettings::KWire), IE_Pressed, this, &ATWPlayerController::OnWireKey);
	RemapInput->BindKey(TWSettings::Key(TWSettings::KMask), IE_Pressed, this, &ATWPlayerController::UI_Mask);
	RemapInput->BindKey(TWSettings::Key(TWSettings::KStance), IE_Pressed, this, &ATWPlayerController::UI_Stance);
	RemapInput->BindKey(TWSettings::Key(TWSettings::KMedic), IE_Pressed, this, &ATWPlayerController::UI_Medic);
	RemapInput->BindKey(TWSettings::Key(TWSettings::KRows), IE_Pressed, this, &ATWPlayerController::OnRowsKey);
	RemapInput->BindKey(TWSettings::Key(TWSettings::KStop), IE_Pressed, this, &ATWPlayerController::OnStop);
	RemapInput->BindKey(TWSettings::Key(TWSettings::KBrace), IE_Pressed, this, &ATWPlayerController::OnBrace);
	RemapInput->BindKey(TWSettings::Key(TWSettings::KAbility1), IE_Pressed, this, &ATWPlayerController::OnAbility0);
	RemapInput->BindKey(TWSettings::Key(TWSettings::KAbility2), IE_Pressed, this, &ATWPlayerController::OnAbility1);
	RemapInput->BindKey(TWSettings::Key(TWSettings::KAbility3), IE_Pressed, this, &ATWPlayerController::OnAbility2);
	RemapInput->BindKey(TWSettings::Key(TWSettings::KAbility4), IE_Pressed, this, &ATWPlayerController::OnAbility3);
	RemapInput->BindKey(TWSettings::Key(TWSettings::KAbility5), IE_Pressed, this, &ATWPlayerController::OnAbility4);
}

void ATWPlayerController::ResetKeyBindings()
{
	TWSettings::ResetKeys();
	TWSettings::Save();
	RebindIndex = -1;
	BindRemappable();
}

void ATWPlayerController::PlayerTick(float DeltaTime)
{
	TW_PERF(Controller);
	Super::PlayerTick(DeltaTime);
	if (PendingTravelFrames > 0 && --PendingTravelFrames == 0)
	{
		if (const ATWGameMode* GMt = GetGM())
		{
			UGameplayStatics::OpenLevel(this, FName(*GMt->GetMapPath()), true, PendingTravelOptions);
		}
		return;
	}
	// меню «Клавиши»: ждём новую клавишу для действия; Esc — отмена; занятую другим действием — меняем местами
	if (RebindIndex >= 0)
	{
		if (WasInputKeyJustPressed(EKeys::Escape))
		{
			RebindIndex = -1;
		}
		else
		{
			for (const FKey& K : TWSettings::AssignableKeys())
			{
				if (!WasInputKeyJustPressed(K))
				{
					continue;
				}
				if (TWSettings::IsReservedKey(K))
				{
					ShowNotice(TEXT("Эта клавиша занята камерой, покупкой или меню"));
					break;
				}
				const FKey Old = TWSettings::Key(RebindIndex);
				for (int32 i = 0; i < TWSettings::NumKeys; ++i)
				{
					if (i != RebindIndex && TWSettings::Key(i) == K)
					{
						TWSettings::Key(i) = Old;   // было у другого действия — отдаём ему прежнюю
					}
				}
				TWSettings::Key(RebindIndex) = K;
				TWSettings::Save();
				RebindIndex = -1;
				BindRemappable();
				break;
			}
		}
	}
	NoticeTime = FMath::Max(0.f, NoticeTime - DeltaTime);
	if ((bSelectHeld || bCmdHeld) && !CanCommand())
	{
		bSelectHeld = false;
		bCmdHeld = false;
		CloseRadial();
	}
	CleanupSelection();   // павшие и раненые выпадают из выделения
	// ПКМ держат на месте ~0.3 с (не тянут) — круговое меню строя и «кто впереди»
	if (bCmdHeld && !bRadial && !bCmdDrag && SelectedUnits.Num() >= 2 && GetWorld()->GetRealTimeSeconds() - CmdPressTime > 0.3)
	{
		bRadial = true;
		RadialHover = -1;
	}
	if (bCmdHeld)
	{
		UpdateCommandPreview();
	}
	// ведущие уже идут, остальные трогаются следом
	if (DelayedMoves.Num() > 0)
	{
		const double NowD = GetWorld()->GetTimeSeconds();
		for (int32 i = DelayedMoves.Num() - 1; i >= 0; --i)
		{
			FDelayedMove& D = DelayedMoves[i];
			if (!D.Unit.IsValid() || !D.Unit->IsActive())
			{
				DelayedMoves.RemoveAt(i);
				continue;
			}
			if (NowD >= D.At)
			{
				D.Unit->CommandMoveToSpot(D.Spot, D.Face);
				D.Unit->SetRunOrder(D.bRun);
				if (D.bCover)
				{
					D.Unit->SetCoverPost(D.CoverDir, D.bLow);
				}
				DelayedMoves.RemoveAt(i);
			}
		}
	}
	UpdateGhosts(DeltaTime);
#if !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(), TEXT("twdoorplaytest"))
		&& !FPaths::IsSamePath(FPaths::ProjectUserDir(), FPaths::ProjectDir()))
	{
		TickStoryDoorPlaytest();
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("twcoverpreviewtest"))
		&& !FPaths::IsSamePath(FPaths::ProjectUserDir(), FPaths::ProjectDir()))
	{
		TickCoverPreviewTest();
	}
#endif
	const double NowM = GetWorld()->GetRealTimeSeconds();
	Markers.RemoveAll([NowM](const FOrderMarker& M) { return NowM - M.Born > 1.3; });
	// режимы песочницы (поставить бойца/предмет) работают без выделенных
	if (TargetMode != ETargetMode::None && TargetMode != ETargetMode::SbSpawn && TargetMode != ETargetMode::SbProp && SelectedUnits.Num() == 0)
	{
		TargetMode = ETargetMode::None;
	}
}

ATWGameMode* ATWPlayerController::GetGM() const
{
	return GetWorld() ? GetWorld()->GetAuthGameMode<ATWGameMode>() : nullptr;
}

void ATWPlayerController::ShowNotice(const FString& Text)
{
	Notice = Text;
	NoticeTime = 3.5f;   // С107: сообщение печатается телеграфной лентой — чуть дольше на экране
}


// Выделение


bool ATWPlayerController::IsBoxSelecting() const
{
	if (!bSelectHeld)
	{
		return false;
	}
	float X = 0.f, Y = 0.f;
	if (!GetMousePosition(X, Y))
	{
		return false;
	}
	return FVector2D::Distance(SelectStart, FVector2D(X, Y)) > DragThreshold;
}

void ATWPlayerController::GetSelectionBox(FVector2D& OutMin, FVector2D& OutMax) const
{
	float X = SelectStart.X, Y = SelectStart.Y;
	GetMousePosition(X, Y);
	OutMin = FVector2D(FMath::Min(SelectStart.X, X), FMath::Min(SelectStart.Y, Y));
	OutMax = FVector2D(FMath::Max(SelectStart.X, X), FMath::Max(SelectStart.Y, Y));
}

int32 ATWPlayerController::GetSelectedCount() const
{
	int32 Count = 0;
	for (const TWeakObjectPtr<ATWUnit>& Unit : SelectedUnits)
	{
		if (Unit.IsValid() && Unit->IsActive())
		{
			++Count;
		}
	}
	return Count;
}

ATWHUD* ATWPlayerController::GetTWHUD() const
{
	return Cast<ATWHUD>(GetHUD());
}

void ATWPlayerController::OnSelectPressed()
{
	if (bCmdHeld && bRadial)
	{
		CloseRadial();   // ЛКМ при открытом круговом меню — отмена приказа
		bCmdHeld = false;
		ShowNotice(TEXT("Приказ отменён"));
		return;
	}
	float X = 0.f, Y = 0.f;
	if (GetMousePosition(X, Y))
	{
		// клик по интерфейсу — не выделение в мире
		if (ATWHUD* HUD = GetTWHUD())
		{
			if (HUD->HandleClick(FVector2D(X, Y), false, this))
			{
				bSelectHeld = false;
				return;
			}
		}
		if (!CanCommand())
		{
			return;
		}
		if (TargetMode != ETargetMode::None)
		{
			ExecuteTargetMode();   // ЛКМ в режиме прицела — бросок / стройка, а не выделение
			bSelectHeld = false;
			return;
		}
		bSelectHeld = true;
		SelectStart = FVector2D(X, Y);
	}
}

void ATWPlayerController::OnSelectReleased()
{
	if (!bSelectHeld || !CanCommand())
	{
		bSelectHeld = false;
		return;
	}

	const bool bBox = IsBoxSelecting();
	FVector2D BoxMin, BoxMax;
	GetSelectionBox(BoxMin, BoxMax);
	bSelectHeld = false;

	const bool bAdditive = IsInputKeyDown(EKeys::LeftShift) || IsInputKeyDown(EKeys::RightShift);
	if (!bAdditive)
	{
		ClearSelection();
	}

	if (bBox)
	{
		for (TActorIterator<ATWUnit> It(GetWorld()); It; ++It)
		{
			ATWUnit* Unit = *It;
			if (!Unit->IsActive() || !CanControl(Unit))
			{
				continue;
			}

			FVector2D ScreenPos;
			if (ProjectWorldLocationToScreen(Unit->GetActorLocation() + FVector(0, 0, 80), ScreenPos)
				&& ScreenPos.X >= BoxMin.X && ScreenPos.X <= BoxMax.X
				&& ScreenPos.Y >= BoxMin.Y && ScreenPos.Y <= BoxMax.Y)
			{
				AddToSelection(Unit);
			}
		}
	}
	else
	{
		FHitResult Hit;
		if (GetHitResultUnderCursor(ECC_Visibility, false, Hit))
		{
			ATWUnit* Unit = Cast<ATWUnit>(Hit.GetActor());
			if (Unit && Unit->IsActive() && CanControl(Unit))
			{
				// двойной клик — все бойцы этого класса на экране
				const double Now = GetWorld()->GetTimeSeconds();
				if (LastClickUnit.Get() == Unit && Now - LastClickTime < 0.4)
				{
					SelectSameClassOnScreen(Unit);
				}
				else
				{
					AddToSelection(Unit);
				}
				LastClickTime = Now;
				LastClickUnit = Unit;
			}
		}
	}
	AckBark(0);
}

void ATWPlayerController::AckBark(int32 Kind)
{
	CleanupSelection();
	ATWGameMode* GM = GetGM();
	if (!GM || SelectedUnits.Num() == 0)
	{
		return;
	}
	ATWUnit* Speaker = SelectedUnits[FMath::RandRange(0, SelectedUnits.Num() - 1)].Get();
	const ETWBark S = Kind == 1 ? ETWBark::Move : (Kind == 2 ? ETWBark::Attack : ETWBark::Select);
	GM->GetBarks().Say(*GM, Speaker, S);
}

void ATWPlayerController::ClearSelection()
{
	for (const TWeakObjectPtr<ATWUnit>& Unit : SelectedUnits)
	{
		if (Unit.IsValid())
		{
			Unit->SetSelected(false);
		}
	}
	SelectedUnits.Reset();
}

void ATWPlayerController::AddToSelection(ATWUnit* Unit)
{
	if (Unit && !SelectedUnits.Contains(Unit))
	{
		SelectedUnits.Add(Unit);
		Unit->SetSelected(true);
	}
}

void ATWPlayerController::CleanupSelection()
{
	SelectedUnits.RemoveAll([](const TWeakObjectPtr<ATWUnit>& Unit) { return !Unit.IsValid() || !Unit->IsActive(); });
}

bool ATWPlayerController::GetStoryDoorUnderMouse(FIntPoint& OutCell) const
{
	ATWGameMode* GM = GetGM();
	ATWDigGrid* Grid = GM && GM->IsStory() ? GM->EnsureGrid() : nullptr;
	FVector Origin, Direction;
	return Grid && DeprojectMousePositionToWorld(Origin, Direction)
		&& Grid->TraceStoryDoor(Origin, Direction, OutCell) && GM->IsCellVisibleToPlayer(OutCell);
}


// Приказы


void ATWPlayerController::OnCommand()
{
	if (!CanCommand())
	{
		return;
	}
	if (TargetMode != ETargetMode::None)
	{
		TargetMode = ETargetMode::None;   // ПКМ — отмена прицела
		return;
	}
	CleanupSelection();
	{
		float MX = 0.f, MY = 0.f;
		ATWHUD* HUD = GetTWHUD();
		if (HUD && GetMousePosition(MX, MY) && HUD->HandleClick(FVector2D(MX, MY), true, this))
		{
			return;
		}
	}
	if (SelectedUnits.Num() == 0)
	{
		return;
	}
	CancelDelayedForSelection();   // новый приказ — отложенные «следом» больше не нужны

	ATWGameMode* GM = GetGM();
	ATWDigGrid* Grid = GM ? GM->EnsureGrid() : nullptr;
	if (!Grid)
	{
		return;
	}

	if (GM->IsStory() && !GM->GetStory().GetPointer().ShotFlag.IsEmpty())
	{
		float MX, MY;
		if (GetMousePosition(MX, MY) && TryShootStoryTargetAt(FVector2D(MX, MY))) return;
	}
	if (GM->IsStory() && !GM->GetStory().GetPointer().InteractFlag.IsEmpty())
	{
		const auto& Pointer = GM->GetStory().GetPointer();
		if (Pointer.Coach.IsValid() && SelectedUnits[0]->IsRidingStoryTrain(Pointer.Coach.Get()))
		{
			FVector Eye, Ray;
			if (DeprojectMousePositionToWorld(Eye,Ray) && Ray.Z < -UE_SMALL_NUMBER)
			{
				const FVector DeckHit = Eye + Ray * ((Pointer.Pos.Z-Eye.Z)/Ray.Z);
				if (FVector::DistSquared2D(DeckHit,Pointer.Pos) <= FMath::Square(90.f))
					GM->GetStory().InteractAtPointer(SelectedUnits[0].Get());
			}
			return;
		}
		FVector Aim;
		if (GetMouseFloorPoint(Aim) && FVector::DistSquared2D(Aim, GM->GetStory().GetPointer().Pos) <= FMath::Square(110.f) &&
			GM->GetStory().InteractAtPointer(SelectedUnits[0].Get())) return;
	}

	// ПКМ по врагу — атака (кликабельны только юниты)
	FHitResult Hit;
	if (GetHitResultUnderCursor(ECC_Visibility, false, Hit))
	{
		if (ATWUnit* Enemy = Cast<ATWUnit>(Hit.GetActor()))
		{
			if (Enemy->IsAlive() && TW::AreEnemies(PlayerFaction, Enemy->GetFaction()))
			{
				if (Enemy->RequiresBayonetOrder())
				{
					ShowNotice(TEXT("Для этой мишени выберите «Заколоть» на панели команд"));
					return;
				}
				for (const TWeakObjectPtr<ATWUnit>& Unit : SelectedUnits)
				{
					Unit->CommandAttack(Enemy);
				}
				Markers.Add({ Enemy->GetActorLocation(), FVector::ForwardVector, GetWorld()->GetRealTimeSeconds(), 1, {}, Enemy });
				AckBark(2);
				return;
			}
		}
	}

	FIntPoint DoorCell;
	if (GetStoryDoorUnderMouse(DoorCell))
	{
		const auto InReach = [&](const TWeakObjectPtr<ATWUnit>& Ref)
		{
			const ATWUnit* Unit = Ref.Get();
			return Unit && !Unit->IsStorySeated() && !Unit->IsStoryTraversing()
				&& Grid->CanReachStoryDoor(DoorCell, Unit->GetActorLocation());
		};
		const TWeakObjectPtr<ATWUnit>* Actor = SelectedUnits.FindByPredicate(InReach);
		if (!Actor)
		{
			ShowNotice(TEXT("Подойдите к двери"));
		}
		else if (!Grid->ToggleStoryDoor(DoorCell))
		{
			ShowNotice(TEXT("Освободите проход, чтобы закрыть дверь"));
		}
		else if (ATWUnit* Unit = Actor->Get())
		{
			// Replacing the actor's move order prevents it from immediately
			// reopening the door it has just closed.
			Unit->CommandStop();
		}
		return;
	}

	// Иначе — движение: клетка под лучом мыши (стена — прокопать к ней путь)
	FVector RayOrigin, RayDir;
	FIntPoint TargetCell;
	if (!DeprojectMousePositionToWorld(RayOrigin, RayDir) || !Grid->TraceCellUnderRay(RayOrigin, RayDir, TargetCell))
	{
		return;
	}
	FVector Floor;
	float MX = 0.f, MY = 0.f;
	const bool bFloor = GetMouseFloorPoint(Floor);
	FVector SurfaceDir = bFloor ? DefaultDir(Floor) : FVector::ZeroVector;
	const bool bWallPost = bFloor && CanUseCover() && Grid->PointAtCover(Floor, SurfaceDir)
		&& Grid->WorldToCell(Floor + SurfaceDir * Grid->CellSize*.45f) == TargetCell;
	if (bFloor && (Grid->IsOpen(TargetCell) || bWallPost || (GM->IsStory() && Grid->GetCell(TargetCell) == ETWCell::Bedrock))
		&& GetMousePosition(MX, MY))
	{
		// игра в камешки — ПКМ по «мишени» сюжета выделенным подростком: бросок камня
		if (ATWGameMode* SGM = GetWorld()->GetAuthGameMode<ATWGameMode>(); SGM && SGM->IsStory())
		{
			for (TActorIterator<ATWUnit> It(GetWorld()); It; ++It)
			{
				if (!It->IsStoneTarget() || FVector::Dist2D(It->GetActorLocation(), Floor) > 95.f)
				{
					continue;
				}
				for (const TWeakObjectPtr<ATWUnit>& Wk : SelectedUnits)
				{
					if (Wk.IsValid() && Wk->IsCivilian() && Wk.Get() != *It)
					{
						SGM->GetStory().ThrowStone(*SGM, Wk.Get(), *It);
						return;
					}
				}
			}
		}
		// С111: ПКМ по пулемёту — ближайший подходящий выделенный садится за него (сами свои не садятся)
		if (ATWMachineGun* MG = MachineGunUnderMouse())
		{
			if (ATWUnit* G = PickGunnerFor(MG))
			{
				G->CommandManGun(MG);
				Markers.Add({ MG->GetActorLocation(), DefaultDir(MG->GetActorLocation()), GetWorld()->GetRealTimeSeconds(), 0, { MG->GetActorLocation() }, nullptr });
				ShowNotice(TEXT("За пулемёт"));
				AckBark(1);
				return;
			}
		}
		// ПКМ по ящику с добычей — ближайший выделенный вскрывает его ломиком
		FVector CratePos;
		const int32 Crate = Grid->FindChargedProp(Floor, ATWDigGrid::PropLoot, 110.f, &CratePos);
		if (Crate != INDEX_NONE)
		{
			ATWUnit* Best = nullptr;
			float BestD = TNumericLimits<float>::Max();
			for (const TWeakObjectPtr<ATWUnit>& U : SelectedUnits)
			{
				if (U.IsValid() && U->IsActive())
				{
					const float D = FVector::DistSquared2D(U->GetActorLocation(), CratePos);
					if (D < BestD)
					{
						BestD = D;
						Best = U.Get();
					}
				}
			}
			if (Best)
			{
				Best->CommandOpenCrate(Crate);
				Markers.Add({ CratePos, DefaultDir(CratePos), GetWorld()->GetRealTimeSeconds(), 0, { CratePos }, nullptr });
				ShowNotice(TEXT("Вскрыть ящик ломиком"));
				AckBark(1);
				return;
			}
		}
		// по полу — ждём отпускания: протяжка задаёт направление строя
		const double NowP = GetWorld()->GetRealTimeSeconds();
		bCmdRun = NowP - LastCmdPress < 0.5 && FVector2D::Distance(LastCmdScreen, FVector2D(MX, MY)) < 50.f;
		LastCmdPress = bCmdRun ? -10.0 : NowP;
		LastCmdScreen = FVector2D(MX, MY);
		bCmdHeld = true;
		bCmdDrag = false;
		CloseRadial();
		CmdPressTime = NowP;
		CmdStart = Floor;
		CmdStartScreen = FVector2D(MX, MY);
		CmdDir = DefaultDir(Floor);
		UpdateCommandPreview();
		return;
	}

	TArray<FIntPoint> Targets;
	if (Grid->GetCell(TargetCell) == ETWCell::Bedrock) return;
	Grid->CollectOpenCellsNear(TargetCell, SelectedUnits.Num(), Targets);
	for (int32 i = 0; i < SelectedUnits.Num(); ++i)
	{
		SelectedUnits[i]->CommandMoveTo(Targets[i], true);
	}
	Markers.Add({ Grid->CellToWorld(TargetCell), DefaultDir(Grid->CellToWorld(TargetCell)), GetWorld()->GetRealTimeSeconds(), 0, {}, nullptr });
	AckBark(1);
}

ATWMachineGun* ATWPlayerController::MachineGunUnderMouse() const
{
	FVector Floor;
	if (!GetMouseFloorPoint(Floor))
	{
		return nullptr;
	}
	ATWMachineGun* Best = nullptr;
	float BestD = 110.f * 110.f;
	for (TActorIterator<ATWMachineGun> It(GetWorld()); It; ++It)
	{
		const float D = FVector::DistSquared2D(It->GetActorLocation(), Floor);
		if (D < BestD)
		{
			BestD = D;
			Best = *It;
		}
	}
	return Best;
}

ATWUnit* ATWPlayerController::PickGunnerFor(const ATWMachineGun* MG) const
{
	if (!MG)
	{
		return nullptr;
	}
	ATWUnit* Best = nullptr;
	float BestD = TNumericLimits<float>::Max();
	for (const TWeakObjectPtr<ATWUnit>& W : SelectedUnits)
	{
		ATWUnit* U = W.Get();
		if (!U || !U->IsActive() || U->GetFaction() != MG->GetFaction())
		{
			continue;
		}
		const ETWUnitClass C = U->GetUnitClass();
		if (C != ETWUnitClass::Soldier && C != ETWUnitClass::Engineer && C != ETWUnitClass::Trapper && C != ETWUnitClass::Officer)
		{
			continue;
		}
		if (MG->GetGunner() == U)
		{
			return U;   // уже за ним
		}
		const float D = FVector::DistSquared2D(U->GetActorLocation(), MG->GetActorLocation());
		if (D < BestD)
		{
			BestD = D;
			Best = U;
		}
	}
	return Best;
}

void ATWPlayerController::UI_Mask()
{
	if (!CanCommand())
	{
		return;
	}
	CleanupSelection();
	bool bAnyOff = false, bAny = false;
	for (const TWeakObjectPtr<ATWUnit>& U : SelectedUnits)
	{
		if (U.IsValid() && !U->HasNativeMask())
		{
			bAny = true;
			bAnyOff |= !U->IsMasked();
		}
	}
	if (!bAny)
	{
		ShowNotice(TEXT("У выделенных противогаз и так всегда на лице"));
		return;
	}
	for (const TWeakObjectPtr<ATWUnit>& U : SelectedUnits)
	{
		if (U.IsValid())
		{
			U->RequestMask(bAnyOff);
		}
	}
	ShowNotice(bAnyOff ? TEXT("Противогазы — надеть!") : TEXT("Противогазы — снять (меткость вернётся)"));
}

void ATWPlayerController::UI_Stance()
{
	if (!CanCommand())
	{
		return;
	}
	CleanupSelection();
	if (SelectedUnits.Num() == 0)
	{
		return;
	}
	const uint8 Next = (SelectedUnits[0]->GetStance() + 1) % 3;
	for (const TWeakObjectPtr<ATWUnit>& U : SelectedUnits)
	{
		if (U.IsValid())
		{
			U->SetStance(Next);
		}
	}
	static const TCHAR* Names[3] = { TEXT("Поведение: на усмотрение"), TEXT("Поведение: держать позицию (не уходят из укрытия)"),
		TEXT("Поведение: держать дистанцию (отходят от близкого врага)") };
	ShowNotice(Names[Next]);
}

void ATWPlayerController::UI_Medic()
{
	if (!CanCommand())
	{
		return;
	}
	CleanupSelection();
	int32 N = 0;
	bool bNew = true;
	for (const TWeakObjectPtr<ATWUnit>& U : SelectedUnits)
	{
		if (U.IsValid() && U->GetUnitClass() == ETWUnitClass::Medic)
		{
			if (N == 0)
			{
				bNew = !U->IsMedicAuto();
			}
			U->SetMedicAuto(bNew);
			++N;
		}
	}
	ShowNotice(N == 0 ? TEXT("Выдели медика") : (bNew ? TEXT("Медики: лечат сами") : TEXT("Медики: стреляют со всеми")));
}

FVector ATWPlayerController::DefaultDir(const FVector& To) const
{
	FVector Sum = FVector::ZeroVector;
	int32 N = 0;
	for (const TWeakObjectPtr<ATWUnit>& U : SelectedUnits)
	{
		if (U.IsValid())
		{
			Sum += U->GetActorLocation();
			++N;
		}
	}
	const FVector D = N > 0 ? (To - Sum / N).GetSafeNormal2D() : FVector::ZeroVector;
	return D.IsNearlyZero() ? FVector::ForwardVector : D;
}

void ATWPlayerController::UpdateCommandPreview()
{
	ATWGameMode* GM = GetGM();
	ATWDigGrid* Grid = GM ? GM->EnsureGrid() : nullptr;
	float MX = 0.f, MY = 0.f;
	FVector Cur;
	if (bRadial && GetMousePosition(MX, MY))
	{
		// круговое меню: сектор по углу от точки нажатия; увёл мышь за кольцо — обычная протяжка направления
		int32 VX = 0, VY = 0;
		GetViewportSize(VX, VY);
		const float UiScale = FMath::Clamp(VY / 720.f, 0.75f, 2.f);
		const FVector2D D = FVector2D(MX, MY) - CmdStartScreen;
		const float Len = D.Size();
		if (Len > 150.f * UiScale)
		{
			CloseRadial();
		}
		else
		{
			if (Len < 30.f * UiScale)
			{
				RadialHover = -1;
			}
			else
			{
				float Ang = FMath::RadiansToDegrees(FMath::Atan2(D.X, -D.Y));   // 0 — вверх, по часовой
				Ang = FMath::Fmod(Ang + 360.f + 22.5f, 360.f);
				RadialHover = FMath::Clamp(FMath::FloorToInt(Ang / 45.f), 0, RadialCount - 1);
			}
			CmdDir = DefaultDir(CmdStart);
			RefreshSpots();
			return;
		}
	}
	if (Grid && GetMousePosition(MX, MY) && FVector2D::Distance(FVector2D(MX, MY), CmdStartScreen) > 14.f)
	{
		FVector O, D;
		if (DeprojectMousePositionToWorld(O, D) && D.Z < -0.02f)
		{
			Cur = O + D * (-O.Z / D.Z);
			const FVector Dir = (Cur - CmdStart).GetSafeNormal2D();
			if (!Dir.IsNearlyZero())
			{
				CmdDir = Dir;
				bCmdDrag = true;
			}
		}
	}
	RefreshSpots();
}

bool ATWPlayerController::CanUseCover() const
{
	return SelectedUnits.ContainsByPredicate([](const TWeakObjectPtr<ATWUnit>& Unit) {
		return Unit.IsValid() && Unit->IsActive() && !Unit->IsCivilian() && Unit->GetFaction() != ETWFaction::Infected;
	});
}

void ATWPlayerController::RefreshSpots()
{
	ATWGameMode* GM = GetGM();
	if (ATWDigGrid* Grid = GM ? GM->EnsureGrid() : nullptr)
	{
		FVector SurfaceDir = DefaultDir(CmdStart);
		const bool bCover = CanUseCover() && Grid->PointAtCover(CmdStart, SurfaceDir);
		if (bCover && !bCmdDrag) CmdDir = SurfaceDir;
		Grid->CollectFormationSpots(CmdStart, CmdDir, FMath::Max(1, SelectedUnits.Num()), PreviewSpots, PreviewCover, RowsNow(), bCover);
	}
}

void ATWPlayerController::OnCommandReleased()
{
	if (!bCmdHeld)
	{
		return;
	}
	bCmdHeld = false;
	if (!CanCommand())
	{
		CloseRadial();
		return;
	}
	CleanupSelection();
	const bool bWasRadial = bRadial;
	if (bRadial)
	{
		// выбранный сектор меню — строй или «кто впереди» (запоминается для следующих приказов)
		if (RadialHover >= 0)
		{
			FString Label;
			bool bEn = false, bAct = false;
			int32 Rows = 0;
			ETWUnitClass Cls = ETWUnitClass::Soldier;
			GetRadialItem(RadialHover, Label, bEn, bAct, Rows, Cls);
			if (Rows > 0)
			{
				FormationRows = Rows;
				ShowNotice(FString::Printf(TEXT("Строй: %s"), *Label));
			}
			else if (bEn)
			{
				const uint8 Code = uint8(RadialHover - 3);
				LeadPick = uint8(LeadPick == Code ? 0 : Code);
				ShowNotice(LeadPick ? FString::Printf(TEXT("Впереди идут: %s"), LeadName(LeadPick)) : FString(TEXT("Впереди — как обычно (щитовики, знаменосцы)")));
			}
			else
			{
				ShowNotice(FString::Printf(TEXT("Среди выделенных нет: %s"), LeadName(uint8(RadialHover - 3))));
			}
		}
		CloseRadial();
		CmdDir = DefaultDir(CmdStart);
		RefreshSpots();
	}
	else
	{
		UpdateCommandPreview();
	}
	if (SelectedUnits.Num() == 0 || PreviewSpots.Num() < SelectedUnits.Num())
	{
		return;
	}
	const bool bFace = bCmdDrag || bWasRadial;
	// места раздаём по ролям и «ближайший — ближайшему», чтобы бойцы не перебегали друг через друга
	TArray<int32> SpotOf;
	AssignSpots(PreviewSpots, CmdDir, bFace || LeadPick != 0, SpotOf);
	// кто впереди: ведущие трогаются сразу, остальные — следом, по одному, от передних мест к задним
	FVector Center = FVector::ZeroVector;
	for (const FVector& Sp : PreviewSpots)
	{
		Center += Sp;
	}
	Center /= FMath::Max(1, PreviewSpots.Num());
	TArray<TPair<float, int32>> Followers;
	const double Now = GetWorld()->GetTimeSeconds();
	ATWGameMode* PostGM = GetWorld()->GetAuthGameMode<ATWGameMode>();
	ATWDigGrid* PostGrid = PostGM ? PostGM->EnsureGrid() : nullptr;
	for (int32 i = 0; i < SelectedUnits.Num(); ++i)
	{
		if (!SelectedUnits[i].IsValid() || !SpotOf.IsValidIndex(i) || !PreviewSpots.IsValidIndex(SpotOf[i]))
		{
			continue;
		}
		const FVector& Sp = PreviewSpots[SpotOf[i]];
		if (LeadPick != 0 && !IsLeadClass(SelectedUnits[i]->GetUnitClass(), LeadPick) && SelectedUnits.Num() > 1)
		{
			Followers.Add(TPair<float, int32>(float(FVector::DotProduct(Sp - Center, CmdDir)), i));
			continue;
		}
		SelectedUnits[i]->CommandMoveToSpot(Sp, bFace ? CmdDir : FVector::ZeroVector);
		SelectedUnits[i]->SetRunOrder(bCmdRun);
		// место с укрытием — боец встаёт на пост в показанной позе и держит его до нового приказа
		if (PostGrid && PreviewCover.IsValidIndex(SpotOf[i]) && PreviewCover[SpotOf[i]])
		{
			const FVector Dn = CmdDir.GetSafeNormal2D();
			SelectedUnits[i]->SetCoverPost(Dn, PostGrid->IsOpen(PostGrid->WorldToCell(Sp + Dn * PostGrid->CellSize * 0.6f)));
		}
	}
	Followers.Sort([](const TPair<float, int32>& A, const TPair<float, int32>& B) { return A.Key > B.Key; });
	for (int32 k = 0; k < Followers.Num(); ++k)
	{
		const int32 i = Followers[k].Value;
		FDelayedMove DM;
		DM.Unit = SelectedUnits[i];
		DM.Spot = PreviewSpots[SpotOf[i]];
		DM.Face = bFace ? CmdDir : FVector::ZeroVector;
		DM.bRun = bCmdRun;
		DM.At = Now + FMath::Min(1.6, 0.55 + 0.12 * k);
		if (PostGrid && PreviewCover.IsValidIndex(SpotOf[i]) && PreviewCover[SpotOf[i]])
		{
			DM.bCover = true;
			DM.CoverDir = CmdDir.GetSafeNormal2D();
			DM.bLow = PostGrid->IsOpen(PostGrid->WorldToCell(DM.Spot + DM.CoverDir * PostGrid->CellSize * 0.6f));
		}
		DelayedMoves.Add(DM);
	}
	if (bCmdRun)
	{
		ShowNotice(TEXT("Бегом!"));
	}
	Markers.Add({ CmdStart, CmdDir, GetWorld()->GetRealTimeSeconds(), bCmdRun ? 3 : (bFace ? 2 : 0), PreviewSpots, nullptr });
	AckBark(1);
}

bool ATWPlayerController::IsLeadClass(ETWUnitClass C, uint8 Lead)
{
	switch (Lead)
	{
	case 1: return C == ETWUnitClass::Shield;
	case 2: return C == ETWUnitClass::Banner;
	case 3: return C == ETWUnitClass::Engineer;
	case 4: return C == ETWUnitClass::Soldier || C == ETWUnitClass::Trapper;
	default: return false;
	}
}

const TCHAR* ATWPlayerController::LeadName(uint8 Lead)
{
	switch (Lead)
	{
	case 1: return TEXT("щитовики");
	case 2: return TEXT("знаменосцы");
	case 3: return TEXT("инженеры");
	case 4: return TEXT("стрелки");
	default: return TEXT("как обычно");
	}
}

int32 ATWPlayerController::RowsNow() const
{
	const int32 Requested = bRadial && RadialHover >= 0 && RadialHover < 4 ? RadialHover + 1 : FormationRows;
	// Keep the chosen formation for the next group, while a single selected unit
	// can still use cover candidates shared by hover and actual movement orders.
	return FMath::Min(Requested, FMath::Max(1, SelectedUnits.Num()));
}

uint8 ATWPlayerController::LeadNow() const
{
	if (bRadial && RadialHover >= 4)
	{
		const uint8 Code = uint8(RadialHover - 3);
		for (const TWeakObjectPtr<ATWUnit>& U : SelectedUnits)
		{
			if (U.IsValid() && IsLeadClass(U->GetUnitClass(), Code))
			{
				return uint8(LeadPick == Code ? 0 : Code);   // наведён на уже выбранный — отпустишь, и он снимется
			}
		}
	}
	return LeadPick;
}

void ATWPlayerController::GetRadialItem(int32 Index, FString& OutLabel, bool& bOutEnabled, bool& bOutActive, int32& OutRows, ETWUnitClass& OutClass) const
{
	static const TCHAR* RowNames[4] = { TEXT("Шеренга"), TEXT("Два ряда"), TEXT("Три ряда"), TEXT("Колонна") };
	static const ETWUnitClass LeadCls[4] = { ETWUnitClass::Shield, ETWUnitClass::Banner, ETWUnitClass::Engineer, ETWUnitClass::Soldier };
	OutRows = 0;
	OutClass = ETWUnitClass::Soldier;
	bOutEnabled = true;
	bOutActive = false;
	if (Index >= 0 && Index < 4)
	{
		OutLabel = RowNames[Index];
		OutRows = Index + 1;
		bOutActive = FormationRows == OutRows;
		return;
	}
	const uint8 Code = uint8(FMath::Clamp(Index - 3, 1, 4));
	OutClass = LeadCls[Code - 1];
	OutLabel = FString(TEXT("Впереди: ")) + LeadName(Code);
	bOutActive = LeadPick == Code;
	bOutEnabled = false;
	for (const TWeakObjectPtr<ATWUnit>& U : SelectedUnits)
	{
		if (U.IsValid() && IsLeadClass(U->GetUnitClass(), Code))
		{
			bOutEnabled = true;
			break;
		}
	}
}

void ATWPlayerController::CancelDelayedForSelection()
{
	DelayedMoves.RemoveAll([this](const FDelayedMove& D)
	{
		return !D.Unit.IsValid() || SelectedUnits.Contains(D.Unit);
	});
}

ATWUnit* ATWPlayerController::FindSelected(ETWUnitClass Class, const FVector* Near) const
{
	ATWUnit* Best = nullptr;
	for (const TWeakObjectPtr<ATWUnit>& U : SelectedUnits)
	{
		if (U.IsValid() && U->IsActive() && U->GetUnitClass() == Class)
		{
			if (!Best)
			{
				Best = U.Get();
			}
		}
	}
	return Best;
}

void ATWPlayerController::GetAbilityButtons(TArray<FAbilityBtn>& Out) const
{
	Out.Reset();
	using EM = ETargetMode;
	if (const ATWUnit* O = FindSelected(ETWUnitClass::Officer))
	{
		const float W = O->GetWhistleCd();
		const bool bW = W <= 0.f;
		const float WCd = W / 45.f;
		Out.Add({ TEXT("I_Binoc"), TEXT("Бинокль"), TEXT("Бинокль: ЛКМ — куда смотреть. Враги в конусе помечены на 15 с (+25% меткости всем по ним). Кд 20 с"),
			0, O->GetBinocCd() <= 0.f, TargetMode == EM::Binoc, O->GetBinocCd() / 20.f });
		Out.Add({ TEXT("I_Flare"), TEXT("Ракета"), FString::Printf(TEXT("Сигнальная ракета: ЛКМ — куда. Свет 12 с, видно сквозь туман, +15%% меткости там (осталось: %d)"), O->GetFlares()),
			1, O->GetFlares() > 0, TargetMode == EM::Flare, 0.f });
		Out.Add({ TEXT("I_WhistleHold"), TEXT("Стойко"), TEXT("Свисток «Стойко!»: свои рядом получают на 25% меньше урона 12 с (кд 45 с на все свистки)"), 2, bW, false, WCd });
		Out.Add({ TEXT("I_WhistleRun"), TEXT("Бегом"), TEXT("Свисток «Бегом!»: свои рядом на 25% быстрее 12 с"), 3, bW, false, WCd });
		Out.Add({ TEXT("I_WhistleAim"), TEXT("Меткость"), TEXT("Свисток «Прицельно!»: свои рядом +20% меткости и чаще в голову 12 с"), 4, bW, false, WCd });
		return;
	}
	if (const ATWUnit* Tr = FindSelected(ETWUnitClass::Trapper))
	{
		const bool bDev = TargetMode == EM::Device;
		Out.Add({ TEXT("I_Trap"), TEXT("Капкан"), FString::Printf(TEXT("Капкан: держит врага 4 с и ранит (осталось %d). Свои его видят, враг — нет"), Tr->GetDevices(1)),
			0, Tr->GetDevices(1) > 0, bDev && PendingDevice == 1, 0.f });
		Out.Add({ TEXT("I_Tripwire"), TEXT("Растяжка"), FString::Printf(TEXT("Растяжка: граната на проволоке поперёк прохода (осталось %d)"), Tr->GetDevices(2)),
			1, Tr->GetDevices(2) > 0, bDev && PendingDevice == 2, 0.f });
		Out.Add({ TEXT("I_Spear"), TEXT("Колья"), FString::Printf(TEXT("Яма с кольями: тяжёлое ранение тому, кто наступит (осталось %d)"), Tr->GetDevices(3)),
			2, Tr->GetDevices(3) > 0, bDev && PendingDevice == 3, 0.f });
		return;
	}
	if (const ATWUnit* En = FindSelected(ETWUnitClass::Engineer))
	{
		if (!FindSelected(ETWUnitClass::Banner))
		{
			Out.Add({ TEXT("I_Supply"), TEXT("Ящик"), FString::Printf(TEXT("Ящик снабжения (%d припасов): свои рядом сами пополняют гранаты, фильтры, ракеты. 6 раз"), FMath::RoundToInt(SupplyCost)),
				0, true, TargetMode == EM::Supply, 0.f });
			Out.Add({ TEXT("I_Dynamite"), TEXT("Динамит"), FString::Printf(TEXT("Динамит: фитиль 5 с, рушит породу на 3 клетки и бьёт всех рядом (осталось %d)"), En->GetDevices(4)),
				1, En->GetDevices(4) > 0, TargetMode == EM::Device && PendingDevice == 4, 0.f });
			Out.Add({ TEXT("I_MG"), TEXT("Пулемёт"), FString::Printf(TEXT("Станковый пулемёт (%d припасов, 8 с): за него садится свободный стрелок, бьёт очередями в секторе 70°"), FMath::RoundToInt(MGCost)),
				2, true, TargetMode == EM::MG, 0.f });
			return;
		}
	}
	if (const ATWUnit* B = FindSelected(ETWUnitClass::Banner))
	{
		Out.Add({ TEXT("I_BannerPlant"), TEXT("Знамя"), B->HasPlantedBanner() ? FString(TEXT("Забрать знамя (знаменосец подойдёт к нему)"))
			: FString(TEXT("Воткнуть знамя: свои в 6 м получают броню до 1/3 здоровья (тратится первой)")), 0, true, B->HasPlantedBanner(), 0.f });
		Out.Add({ TEXT("I_Charge"), TEXT("Рывок"), TEXT("Рывок: ЛКМ — куда. Разгон с алебардой, первого врага на пути насмерть. Кд 20 с"),
			1, B->GetChargeCd() <= 0.f, TargetMode == EM::Charge, B->GetChargeCd() / 20.f });
	}
}

void ATWPlayerController::UseAbility(int32 Slot)
{
	if (!CanCommand())
	{
		return;
	}
	CleanupSelection();
	if (ATWUnit* O = FindSelected(ETWUnitClass::Officer))
	{
		switch (Slot)
		{
		case 0: BeginTargetMode(ETargetMode::Binoc); return;
		case 1: BeginTargetMode(ETargetMode::Flare); return;
		case 2: case 3: case 4:
		{
			static const TCHAR* Names[3] = { TEXT("Свисток: «Стойко! Держать строй!»"), TEXT("Свисток: «Бегом, бегом!»"), TEXT("Свисток: «Прицельно! Бить в голову!»") };
			if (O->AbilityWhistle(uint8(Slot - 1)))
			{
				ShowNotice(Names[Slot - 2]);
			}
			else
			{
				ShowNotice(FString::Printf(TEXT("Свисток будет готов через %d с"), FMath::CeilToInt(O->GetWhistleCd())));
			}
			return;
		}
		default: return;
		}
	}
	if (FindSelected(ETWUnitClass::Trapper))
	{
		if (Slot >= 0 && Slot <= 2)
		{
			BeginTargetMode(ETargetMode::Device, uint8(Slot + 1));
		}
		return;
	}
	if (FindSelected(ETWUnitClass::Engineer) && !FindSelected(ETWUnitClass::Banner))
	{
		if (Slot == 0)
		{
			BeginTargetMode(ETargetMode::Supply);
		}
		else if (Slot == 1)
		{
			BeginTargetMode(ETargetMode::Device, 4);
		}
		else if (Slot == 2)
		{
			BeginTargetMode(ETargetMode::MG);
		}
		return;
	}
	if (ATWUnit* B = FindSelected(ETWUnitClass::Banner))
	{
		if (Slot == 0)
		{
			const bool bHad = B->HasPlantedBanner();
			B->AbilityBanner();
			ShowNotice(bHad ? TEXT("Знаменосец идёт за знаменем") : TEXT("Знамя воткнуто — под ним свои крепче"));
		}
		else if (Slot == 1)
		{
			BeginTargetMode(ETargetMode::Charge);
		}
	}
}

void ATWPlayerController::AdjustSetting(int32 Row, int32 Delta, bool bWrap)
{
	TWSettings::Load();
	auto Step = [&](float& V) { V = FMath::Clamp(FMath::RoundToFloat((V + 0.1f * Delta) * 10.f) / 10.f, 0.f, 1.f); };
	auto Cycle = [&](int32& V, int32 N) { V = bWrap ? (V + Delta + N) % N : FMath::Clamp(V + Delta, 0, N - 1); };
	switch (Row)
	{
	case 0: Step(TWSettings::Master()); break;
	case 1: Step(TWSettings::Voice()); break;
	case 2: Step(TWSettings::Sfx()); break;
	case 3: Cycle(TWSettings::Difficulty(), 3); break;
	case 4: Cycle(TWSettings::Quality(), 4); TWSettings::ApplyVideo(); break;
	case 5: Cycle(TWSettings::Resolution(), TWSettings::NumResolutions); TWSettings::ApplyVideo(); break;
	case 6: ToggleFullscreen(); break;
	case 7: Step(TWSettings::Ambient()); break;
	case 8: Step(TWSettings::Ui()); break;
	case 9: TWSettings::Subtitles() = !TWSettings::Subtitles(); break;
	case 11: Cycle(TWSettings::Sharpness(), 2); break;
	default: break;
	}
	TWSettings::Save();
}

void ATWPlayerController::SetSetting(int32 Row, float Value, bool bSave)
{
	TWSettings::Load();
	auto Vol = [Value](float& V) { V = FMath::Clamp(FMath::RoundToFloat(Value * 20.f) / 20.f, 0.f, 1.f); };   // шаг 5 %
	const int32 I = FMath::RoundToInt(Value);
	switch (Row)
	{
	case 0: Vol(TWSettings::Master()); break;
	case 1: Vol(TWSettings::Voice()); break;
	case 2: Vol(TWSettings::Sfx()); break;
	case 7: Vol(TWSettings::Ambient()); break;
	case 8: Vol(TWSettings::Ui()); break;
	case 3: TWSettings::Difficulty() = FMath::Clamp(I, 0, 2); break;
	case 4: TWSettings::Quality() = FMath::Clamp(I, 0, 3); TWSettings::ApplyVideo(); break;
	case 5: TWSettings::Resolution() = FMath::Clamp(I, 0, TWSettings::NumResolutions - 1); TWSettings::ApplyVideo(); break;
	case 6:
		if ((I == 1) != IsFullscreen())
		{
			ToggleFullscreen();
		}
		break;
	case 9: TWSettings::Subtitles() = I != 0; break;
	case 10: ATWHUD::SetFontMode(I == 0 ? 1 : 0); break;
	case 11: TWSettings::Sharpness() = FMath::Clamp(I, 0, 1); break;   // 0 — «Книжный», 1 — «Простой»
	default: break;
	}
	if (bSave)
	{
		TWSettings::Save();
	}
}

void ATWPlayerController::AdjustRows(int32 Delta)
{
	FormationRows = FMath::Clamp(FormationRows + Delta, 1, 4);
	static const TCHAR* Names[4] = { TEXT("Строй: шеренга (1 ряд)"), TEXT("Строй: 2 ряда"), TEXT("Строй: 3 ряда"), TEXT("Строй: колонна (4 ряда)") };
	ShowNotice(Names[FormationRows - 1]);
	if (bCmdHeld)
	{
		RefreshSpots();
	}
}

void ATWPlayerController::AssignSpots(const TArray<FVector>& Spots, const FVector& Dir, bool bRoles, TArray<int32>& OutSpotOfUnit) const
{
	OutSpotOfUnit.Init(INDEX_NONE, SelectedUnits.Num());
	if (Spots.Num() == 0)
	{
		return;
	}
	// приоритет: кто встаёт первым рядом (по стрелке)
	const uint8 Lead = LeadNow();
	auto Prio = [Lead](const ATWUnit* U)
	{
		if (Lead != 0 && IsLeadClass(U->GetUnitClass(), Lead))
		{
			return -1;   // выбранные «впереди» — первыми и на передние места
		}
		switch (U->GetUnitClass())
		{
		case ETWUnitClass::Shield:  return 0;
		case ETWUnitClass::Banner:  return 1;
		case ETWUnitClass::Medic:   return 3;
		case ETWUnitClass::Officer: return 4;
		default:                    return 2;
		}
	};
	FVector Center = FVector::ZeroVector;
	for (const FVector& S : Spots)
	{
		Center += S;
	}
	Center /= Spots.Num();
	const FVector D = Dir.GetSafeNormal2D();
	TArray<int32> Order;
	for (int32 i = 0; i < SelectedUnits.Num(); ++i)
	{
		if (SelectedUnits[i].IsValid())
		{
			Order.Add(i);
		}
	}
	// сначала дальние от точки (они дольше идут), при строе с направлением — по ролям
	Order.Sort([&](int32 A, int32 B)
	{
		const ATWUnit* UA = SelectedUnits[A].Get();
		const ATWUnit* UB = SelectedUnits[B].Get();
		if (bRoles && Prio(UA) != Prio(UB))
		{
			return Prio(UA) < Prio(UB);
		}
		return FVector::DistSquared2D(UA->GetActorLocation(), Center) > FVector::DistSquared2D(UB->GetActorLocation(), Center);
	});
	TArray<int32> Free;
	for (int32 i = 0; i < Spots.Num(); ++i)
	{
		Free.Add(i);
	}
	for (const int32 Ui : Order)
	{
		if (Free.Num() == 0)
		{
			break;
		}
		const ATWUnit* U = SelectedUnits[Ui].Get();
		const int32 P = Prio(U);
		int32 Best = 0;
		float BestScore = TNumericLimits<float>::Max();
		for (int32 k = 0; k < Free.Num(); ++k)
		{
			const FVector& S = Spots[Free[k]];
			float Score = FVector::Dist2D(U->GetActorLocation(), S);
			if (bRoles)
			{
				// передние места — щитовикам/знаменосцам, задние — медикам и офицеру
				const float Front = FVector::DotProduct(S - Center, D);
				Score -= (P < 0 ? 12.f : (P <= 1 ? 6.f : (P >= 3 ? -6.f : 0.f))) * Front;
			}
			if (Score < BestScore)
			{
				BestScore = Score;
				Best = k;
			}
		}
		OutSpotOfUnit[Ui] = Free[Best];
		Free.RemoveAt(Best);
	}
}

void ATWPlayerController::OnStop()
{
	if (!CanCommand())
	{
		return;
	}
	CleanupSelection();
	CancelDelayedForSelection();
	for (const TWeakObjectPtr<ATWUnit>& Unit : SelectedUnits)
	{
		Unit->CommandStop();
	}
}

void ATWPlayerController::OnBrace()
{
	if (!CanCommand())
	{
		return;
	}
	CleanupSelection();
	for (const TWeakObjectPtr<ATWUnit>& Unit : SelectedUnits)
	{
		Unit->ToggleBrace();
	}
}

bool ATWPlayerController::GetMouseFloorPoint(FVector& Out) const
{
	ATWGameMode* GM = GetGM();
	ATWDigGrid* Grid = GM ? GM->EnsureGrid() : nullptr;
	FVector O, D;
	if (!Grid || !DeprojectMousePositionToWorld(O, D) || D.Z > -0.02f)
	{
		return false;
	}
	const float T = -O.Z / D.Z;
	Out = O + D * T;
	Out.Z = 0.f;
	return Grid->IsOpen(Grid->WorldToCell(Out));
}

ATWUnit* ATWPlayerController::PickThrower(const FVector& Where) const
{
	ATWUnit* Best = nullptr;
	float BestD = TNumericLimits<float>::Max();
	for (const TWeakObjectPtr<ATWUnit>& U : SelectedUnits)
	{
		if (U.IsValid() && U->CanThrowGrenade() && !U->IsThrowing() && !U->IsBraced())
		{
			const float D = FVector::DistSquared2D(U->GetActorLocation(), Where);
			if (D < BestD)
			{
				BestD = D;
				Best = U.Get();
			}
		}
	}
	return Best;
}

void ATWPlayerController::RotatePlacement(float Deg)
{
	FVector P;
	if (!bPlaceYawSet)
	{
		PlaceYaw = GetMouseFloorPoint(P) ? GetPlaceYaw(P) : 0.f;
		bPlaceYawSet = true;
	}
	PlaceYaw = FRotator::NormalizeAxis(PlaceYaw + Deg);
}

float ATWPlayerController::GetPlaceYaw(const FVector& P) const
{
	if (bPlaceYawSet)
	{
		return PlaceYaw;
	}
	// по умолчанию — «лицом» от ближайшего выделенного бойца к месту (как раньше)
	float Best = TNumericLimits<float>::Max();
	FVector From = GetPawn() ? GetPawn()->GetActorLocation() : P - FVector(100, 0, 0);
	for (const TWeakObjectPtr<ATWUnit>& U : SelectedUnits)
	{
		if (U.IsValid() && U->IsActive())
		{
			const float D = FVector::DistSquared2D(U->GetActorLocation(), P);
			if (D < Best)
			{
				Best = D;
				From = U->GetActorLocation();
			}
		}
	}
	const FVector Dir = (P - From).GetSafeNormal2D();
	return Dir.IsNearlyZero() ? 0.f : Dir.Rotation().Yaw;
}

FVector2D ATWPlayerController::GetPlaceFootprint() const
{
	switch (TargetMode)
	{
	case ETargetMode::Sandbags: return FVector2D(25.f, 104.f);
	case ETargetMode::Wire:     return FVector2D(22.f, 92.f);
	case ETargetMode::MG:       return FVector2D(72.f, 36.f);
	case ETargetMode::Supply:   return FVector2D(30.f, 36.f);
	default:                    return FVector2D(20.f, 20.f);
	}
}

void ATWPlayerController::BeginTargetMode(ETargetMode Mode, uint8 Device)
{
	if (!CanCommand())
	{
		return;
	}
	CleanupSelection();
	if (TargetMode == Mode && (Mode != ETargetMode::Device || PendingDevice == Device))
	{
		TargetMode = ETargetMode::None;   // повторное нажатие — отмена
		return;
	}
	bool bOk = false;
	for (const TWeakObjectPtr<ATWUnit>& U : SelectedUnits)
	{
		if (!U.IsValid())
		{
			continue;
		}
		switch (Mode)
		{
		case ETargetMode::Grenade:  bOk |= U->CanThrowGrenade(); break;
		case ETargetMode::Bayonet:  bOk |= U->CanOrderBayonet(); break;
		case ETargetMode::Flare:    bOk |= U->GetUnitClass() == ETWUnitClass::Officer && U->GetFlares() > 0; break;
		case ETargetMode::Binoc:    bOk |= U->GetUnitClass() == ETWUnitClass::Officer && U->GetBinocCd() <= 0.f; break;
		case ETargetMode::Charge:   bOk |= U->GetUnitClass() == ETWUnitClass::Banner && U->GetChargeCd() <= 0.f; break;
		case ETargetMode::Device:   bOk |= U->GetDevices(Device) > 0; break;
		default:                    bOk |= U->GetUnitClass() == ETWUnitClass::Engineer; break;
		}
	}
	if (!bOk)
	{
		ShowNotice(Mode == ETargetMode::Grenade ? TEXT("У выделенных нет гранат (пополняются на базе)")
			: Mode == ETargetMode::Bayonet ? TEXT("Выберите бойца с винтовкой")
			: Mode == ETargetMode::Flare ? TEXT("Ракет больше нет")
			: Mode == ETargetMode::Device ? TEXT("У выбранных бойцов нет такого устройства")
			: (Mode == ETargetMode::Binoc || Mode == ETargetMode::Charge) ? TEXT("Ещё не готово")
			: TEXT("Строит только инженер — выдели инженера"));
		return;
	}
	bPlaceYawSet = false;
	PendingDevice = Device;
	TargetMode = Mode;
}

ATWUnit* ATWPlayerController::BayonetTargetAt(const FVector2D& Screen) const
{
	FHitResult Hit;
	if (!GetHitResultAtScreenPosition(Screen, ECC_Visibility, false, Hit)) { return nullptr; }
	ATWUnit* Enemy = Cast<ATWUnit>(Hit.GetActor());
	return Enemy && !Enemy->IsHidden() && Enemy->CanBeBayonetTarget(PlayerFaction) ? Enemy : nullptr;
}

bool ATWPlayerController::TryShootStoryTargetAt(const FVector2D& Screen)
{
	ATWGameMode* GM = GetGM();
	if (!GM || !GM->IsStory() || !CanCommand() || TargetMode != ETargetMode::None) return false;
	FTWStoryDirector& Story = GM->GetStory();
	const auto& Pointer = Story.GetPointer();
	if (!Pointer.bOn || Pointer.ShotFlag.IsEmpty()) return false;
	FVector Origin, Direction;
	if (!DeprojectScreenPositionToWorld(Screen.X, Screen.Y, Origin, Direction) || Direction.Z >= -KINDA_SMALL_NUMBER) return false;
	const double Distance = (Pointer.Pos.Z - Origin.Z) / Direction.Z;
	if (Distance < 0.) return false;
	const FVector Aim = Origin + Distance * Direction;
	for (const auto& Ref : SelectedUnits)
	{
		if (Ref.IsValid() && Story.TryShootStoryTarget(*GM, *Ref.Get(), Aim)) return true;
	}
	return false;
}

bool ATWPlayerController::IssueBayonetAt(const FVector2D& Screen)
{
	if (TargetMode != ETargetMode::Bayonet || !CanCommand()) { return false; }
	ATWUnit* Enemy = BayonetTargetAt(Screen);
	if (!Enemy) { ShowNotice(TEXT("Укажите противника или штыковую мишень")); return false; }
	bool bIssued = false;
	CancelDelayedForSelection();
	for (const TWeakObjectPtr<ATWUnit>& Unit : SelectedUnits)
	{
		if (Unit.IsValid() && Unit->CanOrderBayonet() && Enemy->CanBeBayonetTarget(Unit->GetFaction()))
		{
			Unit->CommandAttack(Enemy, true);
			bIssued = true;
		}
	}
	if (bIssued)
	{
		Markers.Add({ Enemy->GetActorLocation(), FVector::ForwardVector, GetWorld()->GetRealTimeSeconds(), 1, {}, Enemy });
		AckBark(2);
		TargetMode = ETargetMode::None;
	}
	return bIssued;
}

void ATWPlayerController::ExecuteTargetMode()
{
	if (TargetMode == ETargetMode::Bayonet)
	{
		float X, Y;
		if (GetMousePosition(X, Y)) { IssueBayonetAt(FVector2D(X, Y)); }
		return;
	}
	ATWGameMode* GM = GetGM();
	ATWDigGrid* Grid = GM ? GM->EnsureGrid() : nullptr;
	FVector P;
	if (!Grid || !GetMouseFloorPoint(P))
	{
		ShowNotice(TEXT("Сюда нельзя"));
		return;
	}
	const bool bKeep = IsInputKeyDown(EKeys::LeftShift) || IsInputKeyDown(EKeys::RightShift);   // Shift — ещё раз
	if (TargetMode == ETargetMode::SbSpawn)
	{
		// песочница: бойцы/гули прямо под курсор (режим остаётся до ПКМ)
		const FIntPoint Cell = Grid->WorldToCell(P);
		TArray<FIntPoint> Cells;
		Grid->CollectOpenCellsNear(Cell, SbCount, Cells);
		const ETWFaction F = SbFaction == 2 ? ETWFaction::Infected : (SbFaction == 1 ? ETWFaction::QueensDecree : ETWFaction::KingsLeave);
		const ETWUnitClass C = SbFaction == 2 ? ETWUnitClass::Ghoul : TW::BuyableClass(SbClass);
		int32 Made = 0;
		for (int32 i = 0; i < Cells.Num() && Made < SbCount; ++i)
		{
			if (ATWUnit* U = GM->SpawnUnit(F, C, Cells[i]))
			{
				if (i == 0)
				{
					U->SetActorLocation(FVector(P.X, P.Y, U->GetActorLocation().Z));
				}
				++Made;
			}
		}
		if (Made == 0)
		{
			ShowNotice(TEXT("Сюда нельзя — нужен открытый пол"));
		}
		return;
	}
	if (TargetMode == ETargetMode::SbProp)
	{
		FActorSpawnParameters Sp;
		Sp.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		const ETWFaction F = SbFaction == 1 ? ETWFaction::QueensDecree : (SbFaction == 0 ? ETWFaction::KingsLeave : PlayerFaction);
		const FVector Ground(P.X, P.Y, Grid->CellToWorld(Grid->WorldToCell(P)).Z);
		const float Yaw = GetPlaceYaw(Ground);   // колесо — повернуть
		switch (SbProp)
		{
		case 0:
			if (ATWMachineGun* MG = GetWorld()->SpawnActor<ATWMachineGun>(ATWMachineGun::StaticClass(), Ground, FRotator::ZeroRotator, Sp))
			{
				MG->Init(F, Yaw);
			}
			break;
		case 1: case 2: case 3: case 4:
			if (ATWDevice* Dev = GetWorld()->SpawnActor<ATWDevice>(ATWDevice::StaticClass(), Ground, FRotator::ZeroRotator, Sp))
			{
				Dev->Init(static_cast<ETWDevice>(SbProp), F, nullptr, Yaw + 90.f);
			}
			break;
		case 5:
			if (ATWFlare* Fl = GetWorld()->SpawnActor<ATWFlare>(ATWFlare::StaticClass(), Ground + FVector(0, 0, 170), FRotator::ZeroRotator, Sp))
			{
				Fl->Launch(F, Ground + FVector(-150.f, 0.f, 170.f), Ground);
				GM->RegisterFlare(Fl);
			}
			break;
		case 6: GM->ExplodeAt(Ground, 320.f, 60.f, nullptr); break;
		case 7: GM->SpawnGasCloud(Ground, true); break;
		case 8:
			if (!Grid->CanPlaceFootprint(P, Yaw, 25.f, 104.f) || !Grid->AddBuiltProp(FVector(P.X, P.Y, 0.f), ATWDigGrid::PropSandbags, Yaw))
			{
				ShowNotice(TEXT("Мешки сюда не поставить"));
			}
			break;
		default: break;
		}
		return;
	}
	if (TargetMode == ETargetMode::Grenade)
	{
		ATWUnit* Thrower = PickThrower(P);
		if (!Thrower)
		{
			ShowNotice(TEXT("Гранат больше нет"));
			TargetMode = ETargetMode::None;
			return;
		}
		Thrower->CommandThrowGrenade(P);
		if (!bKeep || !PickThrower(P))
		{
			TargetMode = ETargetMode::None;
		}
		return;
	}
	if (TargetMode == ETargetMode::Device)
	{
		ATWUnit* Best = nullptr;
		float BestD = TNumericLimits<float>::Max();
		for (const TWeakObjectPtr<ATWUnit>& U : SelectedUnits)
		{
			if (U.IsValid() && U->IsActive() && U->GetDevices(PendingDevice) > 0)
			{
				const float D = FVector::DistSquared2D(U->GetActorLocation(), P);
				if (D < BestD)
				{
					BestD = D;
					Best = U.Get();
				}
			}
		}
		if (!Best || !Best->CommandPlaceDevice(PendingDevice, P, bPlaceYawSet ? PlaceYaw : -1000.f))
		{
			ShowNotice(TEXT("Сюда не поставить"));
		}
		if (!bKeep || !Best || Best->GetDevices(PendingDevice) <= 1)
		{
			TargetMode = ETargetMode::None;
		}
		return;
	}
	if (TargetMode == ETargetMode::Flare || TargetMode == ETargetMode::Binoc || TargetMode == ETargetMode::Charge)
	{
		const ETWUnitClass Need = TargetMode == ETargetMode::Charge ? ETWUnitClass::Banner : ETWUnitClass::Officer;
		bool bDone = false;
		for (const TWeakObjectPtr<ATWUnit>& U : SelectedUnits)
		{
			if (!U.IsValid() || U->GetUnitClass() != Need)
			{
				continue;
			}
			bDone = TargetMode == ETargetMode::Flare ? U->AbilityFlare(P)
				: TargetMode == ETargetMode::Binoc ? U->AbilityBinoculars(P) : U->AbilityCharge(P);
			if (bDone)
			{
				break;
			}
		}
		if (!bDone)
		{
			ShowNotice(TEXT("Ещё не готово"));
		}
		TargetMode = ETargetMode::None;
		return;
	}
	const bool bBags = TargetMode == ETargetMode::Sandbags;
	const bool bSupply = TargetMode == ETargetMode::Supply;
	const bool bMG = TargetMode == ETargetMode::MG;
	const float Cost = bMG ? MGCost : (bSupply ? SupplyCost : (bBags ? SandbagsCost : WireCost));
	const FIntPoint Cell = Grid->WorldToCell(P);
	const float BuildYawSel = GetPlaceYaw(P);
	const FVector2D FP = GetPlaceFootprint();
	if (!Grid->CanPlaceFootprint(P, BuildYawSel, FP.X, FP.Y))
	{
		ShowNotice(TEXT("Не помещается: упирается в стену или другой предмет (колесо — повернуть)"));
		return;
	}
	if (GM->GetSupplies(PlayerFaction) < Cost)
	{
		ShowNotice(FString::Printf(TEXT("Не хватает припасов: нужно %d"), FMath::RoundToInt(Cost)));
		return;
	}
	ATWUnit* Best = nullptr;
	float BestD = TNumericLimits<float>::Max();
	for (const TWeakObjectPtr<ATWUnit>& U : SelectedUnits)
	{
		if (U.IsValid() && U->GetUnitClass() == ETWUnitClass::Engineer && U->IsActive())
		{
			// свободные инженеры — первыми
			const float D = FVector::DistSquared2D(U->GetActorLocation(), P) + (U->IsBuilding() ? 1.0e8f : 0.f);
			if (D < BestD)
			{
				BestD = D;
				Best = U.Get();
			}
		}
	}
	if (!Best)
	{
		TargetMode = ETargetMode::None;
		return;
	}
	// ставит ровно туда, куда показали, и так, как повернули (не по центру клетки)
	Best->CommandBuild(FVector(P.X, P.Y, Grid->CellToWorld(Cell).Z), bMG ? ATWUnit::BuildMG : (bSupply ? ATWDigGrid::PropSupply : (bBags ? ATWDigGrid::PropSandbags : ATWDigGrid::PropWire)), BuildYawSel);
	if (ATWGameMode* GMb = GetGM())
	{
		GMb->GetBarks().Say(*GMb, Best, ETWBark::Move);
	}
	if (!bKeep)
	{
		TargetMode = ETargetMode::None;
	}
}

void ATWPlayerController::OnBuy(int32 ClassIndex)
{
	if (!CanCommand())
	{
		return;
	}
	ATWGameMode* GM = GetGM();
	if (!GM)
	{
		return;
	}

	const ETWUnitClass Class = TW::BuyableClass(ClassIndex);
	if (GM->TryBuyUnit(PlayerFaction, Class))
	{
		GM->PlaySfx2D(TEXT("S_Buy"), 0.6f);
		ShowNotice(FString::Printf(TEXT("%s прибыл на базу"), TW::ClassName(Class)));
	}
	else if (GM->CountUnits(PlayerFaction) >= GM->MaxUnitsPerFaction)
	{
		ShowNotice(TEXT("Достигнут лимит отряда"));
	}
	else
	{
		ShowNotice(FString::Printf(TEXT("Не хватает припасов: %s стоит %d"), TW::ClassName(Class), TW::GetStats(Class).Cost));
	}
}


// Команды для интерфейса


void ATWPlayerController::SelectAllArmy()
{
	ClearSelection();
	for (TActorIterator<ATWUnit> It(GetWorld()); It; ++It)
	{
		if (It->IsActive() && It->GetFaction() == PlayerFaction && It->IsPlayerSelectable())
		{
			AddToSelection(*It);
		}
	}
	ShowNotice(FString::Printf(TEXT("Выделена вся армия: %d"), SelectedUnits.Num()));
}

void ATWPlayerController::SelectOnly(ATWUnit* Unit)
{
	if (!Unit || !Unit->IsActive())
	{
		return;
	}
	ClearSelection();
	AddToSelection(Unit);
	FocusCameraOn(Unit->GetActorLocation());
	AckBark(0);
}

void ATWPlayerController::RestoreStorySelection(const TArray<TWeakObjectPtr<ATWUnit>>& Previous)
{
	CleanupSelection();
	if (!SelectedUnits.IsEmpty()) return;
	// Keep the camera and dialogue audio at the cutscene's authored exit.
	for (const auto& Ref : Previous)
	{
		ATWUnit* Unit = Ref.Get();
		if (Unit && Unit->IsActive() && CanControl(Unit)) AddToSelection(Unit);
	}
}

void ATWPlayerController::MoveSelectedTo(const FIntPoint& Cell)
{
	CleanupSelection();
	ATWGameMode* GM = GetGM();
	ATWDigGrid* Grid = GM ? GM->EnsureGrid() : nullptr;
	if (!Grid || SelectedUnits.Num() == 0 || Grid->GetCell(Cell) == ETWCell::Bedrock)
	{
		return;
	}
	TArray<FIntPoint> Targets;
	Grid->CollectOpenCellsNear(Cell, SelectedUnits.Num(), Targets);
	for (int32 i = 0; i < SelectedUnits.Num() && i < Targets.Num(); ++i)
	{
		SelectedUnits[i]->CommandMoveTo(Targets[i], true);
	}
	AckBark(1);
}

void ATWPlayerController::ReturnSelectedToBase()
{
	ATWGameMode* GM = GetGM();
	ATWDigGrid* Grid = GM ? GM->EnsureGrid() : nullptr;
	if (Grid)
	{
		MoveSelectedTo(Grid->GetBaseCell(PlayerFaction));
		if (SelectedUnits.Num() > 0)
		{
			ShowNotice(TEXT("Отступаем на базу!"));
		}
	}
}

void ATWPlayerController::FocusCameraOn(const FVector& WorldLocation)
{
	if (ATWCameraPawn* Cam = Cast<ATWCameraPawn>(GetPawn()))
	{
		Cam->FocusOn(WorldLocation);
	}
}

void ATWPlayerController::OnFocusAlert()
{
	if (!CanCommand())
	{
		return;
	}
	FVector Loc;
	if (ATWGameMode* GM = GetGM())
	{
		if (GM->GetLastAlert(Loc))
		{
			FocusCameraOn(Loc);
		}
	}
}

void ATWPlayerController::SelectSameClassOnScreen(ATWUnit* Like)
{
	if (!Like)
	{
		return;
	}
	int32 VX = 0, VY = 0;
	GetViewportSize(VX, VY);
	ClearSelection();
	for (TActorIterator<ATWUnit> It(GetWorld()); It; ++It)
	{
		if (!It->IsActive() || It->GetFaction() != Like->GetFaction() || !CanControl(*It) || It->GetUnitClass() != Like->GetUnitClass())
		{
			continue;
		}
		FVector2D S;
		if (ProjectWorldLocationToScreen(It->GetActorLocation(), S) && S.X >= 0 && S.Y >= 0 && S.X <= VX && S.Y <= VY)
		{
			AddToSelection(*It);
		}
	}
	ShowNotice(FString::Printf(TEXT("Выделены все: %s (%d)"), TW::ClassName(Like->GetUnitClass()), SelectedUnits.Num()));
	AckBark(0);
}


// Консольные команды для проверки (Exec)


void ATWPlayerController::TWGo(int32 Point)
{
	ATWGameMode* GM = GetGM();
	if (!GM || !GM->GetCapturePoints().IsValidIndex(Point) || !GM->GetCapturePoints()[Point])
	{
		return;
	}
	CleanupSelection();
	if (SelectedUnits.Num() == 0)
	{
		SelectAllArmy();
	}
	const FIntPoint Cell = GM->GetCapturePoints()[Point]->GetCell();
	MoveSelectedTo(Cell);
	if (ATWDigGrid* Grid = GM->EnsureGrid())
	{
		FocusCameraOn(Grid->CellToWorld(Cell));
	}
}

void ATWPlayerController::TWWave()
{
	if (ATWGameMode* GM = GetGM())
	{
		GM->DebugTriggerWave();
	}
}

void ATWPlayerController::TWBoom()
{
	CleanupSelection();
	ATWGameMode* GM = GetGM();
	if (GM && SelectedUnits.Num() > 0)
	{
		GM->ExplodeAt(SelectedUnits[0]->GetActorLocation() + FVector(260.f, 0.f, 0.f), 320.f, 5.f, nullptr);
	}
}

void ATWPlayerController::TWProps()
{
	ATWGameMode* GM = GetGM();
	ATWDigGrid* Grid = GM ? GM->EnsureGrid() : nullptr;
	if (!Grid)
	{
		return;
	}
	const FVector C = Grid->CellToWorld(Grid->GetBaseCell(PlayerFaction)) + FVector(0.f, 250.f, 0.f);
	FActorSpawnParameters Sp;
	Sp.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (ATWMachineGun* MG = GetWorld()->SpawnActor<ATWMachineGun>(ATWMachineGun::StaticClass(), C, FRotator::ZeroRotator, Sp))
	{
		MG->Init(PlayerFaction, 35.f);
	}
	int32 K = 0;
	for (const ETWDevice D : { ETWDevice::BearTrap, ETWDevice::Tripwire, ETWDevice::Spear, ETWDevice::Dynamite })
	{
		const FVector P = C + FVector(-210.f + K * 140.f, -170.f, 0.f);
		if (ATWDevice* Dev = GetWorld()->SpawnActor<ATWDevice>(ATWDevice::StaticClass(), P, FRotator::ZeroRotator, Sp))
		{
			Dev->Init(D, PlayerFaction, nullptr, D == ETWDevice::Tripwire ? 90.f : 20.f);
		}
		++K;
	}
	FocusCameraOn(C - FVector(0.f, 80.f, 0.f));
	if (ATWCameraPawn* Cam = Cast<ATWCameraPawn>(GetPawn()))
	{
		Cam->DebugZoom(650.f);
	}
}


// Меню и пауза


bool ATWPlayerController::CanCommand() const
{
	const ATWGameMode* GM = GetGM();
	const ATWHUD* HUD = GetTWHUD();
	return !bPauseMenu && !IsTravelPending() && !(GM && (GM->IsMenuMode() || GM->IsStoryCinema()))
		&& !(HUD && HUD->BlocksWorldInput());
}

void ATWPlayerController::TogglePauseMenu()
{
	if (const ATWHUD* HUD = GetTWHUD(); IsTravelPending() || (HUD && HUD->IsLoadingInputBlocked()))
	{
		return;
	}
	if (bRadial)
	{
		CloseRadial();   // Esc сперва закрывает круговое меню
		bCmdHeld = false;
		return;
	}
	if (bShowSettings)
	{
		if (RebindIndex >= 0)
		{
			RebindIndex = -1;
		}
		else if (bShowKeys)
		{
			bShowKeys = false;
		}
		else
		{
			bShowSettings = false;
		}
		return;
	}
	if (ATWHUD* HUD = GetTWHUD(); !bPauseMenu && HUD && HUD->IsJournalOpen())
	{
		HUD->ToggleJournal();
		return;
	}
	if (TargetMode != ETargetMode::None && !bPauseMenu)
	{
		TargetMode = ETargetMode::None;   // Esc сперва отменяет прицел гранаты/стройки
		return;
	}
	ATWGameMode* GM = GetGM();
	if (GM && GM->IsMenuMode())
	{
		bShowAbout = false;
		bShowCampaign = false;
		return;
	}
	if (!bPauseMenu)
	{
		OpenPauseMenu();
		return;
	}
	if (bPausedByMenu)
	{
		SetPause(false);
	}
	bPausedByMenu = false;
	bPauseMenu = false;
}

void ATWPlayerController::OpenPauseMenu()
{
	if (bPauseMenu) { return; }
	// A briefing can already own the world's pause. Returning to it must keep that pause.
	bPausedByMenu = !IsPaused();
	if (bPausedByMenu && !SetPause(true)) { bPausedByMenu = false; return; }
	bPauseMenu = true;
	bSelectHeld = false;
	bCmdHeld = false;
	bCmdDrag = false;
	CloseRadial();
}

void ATWPlayerController::StartNewGame(int32 Side)
{
	ATWGameMode* GM = GetGM();
	if (!GM)
	{
		return;
	}
	RequestTravel(FString::Printf(TEXT("play?side=%d?diff=%d"), Side == 1 ? 1 : 0, TWSettings::Difficulty()), 1);
}

void ATWPlayerController::RequestTravel(const FString& Options, int32 Kind)
{
	if (PendingTravelFrames > 0)
	{
		return;
	}
	SetPause(false);
	bPauseMenu = false;
	bPausedByMenu = false;
	bShowSettings = false;
	bShowKeys = false;
	PendingTravelOptions = Options;
	PendingTravelKind = Kind;
	PendingTravelFrames = 3;
}

void ATWPlayerController::StartMission(const FString& Id)
{
	if (IsTravelPending()) { return; }
	const auto Chapters = FTWStoryDirector::ListCampaign();
	const auto* Chapter = Chapters.FindByPredicate([&Id](const auto& Entry) { return Entry.Id == Id; });
	PendingTravelMission = Id;
	PendingTravelTitle = Chapter ? Chapter->Title : TEXT("Сюжетная кампания");
	RequestTravel(FString::Printf(TEXT("play?mission=%s?diff=%d"), *Id, TWSettings::Difficulty()), 3);
}

void ATWPlayerController::TWStory(const FString& Id)
{
	StartMission(Id);
}

void ATWPlayerController::TWStoryState()
{
	const ATWGameMode* GM = GetGM();
	FString S = GM && GM->IsStory() ? GM->GetStory().DebugState() : FString(TEXT("TWStory: сюжетная миссия не запущена"));
	// опорные клетки карты — для мест @cell:x,y в сценарии
	if (ATWGameMode* G = GetGM())
	{
		if (ATWDigGrid* Grid = G->EnsureGrid())
		{
			const FIntPoint Sz = Grid->GetSize();
			const FIntPoint B0 = Grid->GetBaseCell(ETWFaction::KingsLeave), B1 = Grid->GetBaseCell(ETWFaction::QueensDecree);
			S += FString::Printf(TEXT("\nmap seed=%d size=%dx%d base KL=%d,%d QD=%d,%d points:"), Grid->Seed, Sz.X, Sz.Y, B0.X, B0.Y, B1.X, B1.Y);
			for (int32 i = 0; i < Grid->GetPointCells().Num(); ++i)
			{
				S += FString::Printf(TEXT(" %c=%d,%d"), TCHAR('A' + i), Grid->GetPointCells()[i].X, Grid->GetPointCells()[i].Y);
			}
		}
	}
	UE_LOG(LogTemp, Log, TEXT("%s"), *S);
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(-1, 12.f, FColor::Yellow, S);
	}
}

void ATWPlayerController::RestartMatch()
{
	const ATWGameMode* GM = GetGM();
	if (GM && GM->IsStory())
	{
		StartMission(GM->GetStory().GetId());
		return;
	}
	if (GM && GM->IsSandbox())
	{
		StartSandbox(PlayerFaction == ETWFaction::QueensDecree ? 1 : 0);
		return;
	}
	StartNewGame(PlayerFaction == ETWFaction::QueensDecree ? 1 : 0);
}

void ATWPlayerController::StartSandbox(int32 Side)
{
	ATWGameMode* GM = GetGM();
	if (!GM)
	{
		return;
	}
	RequestTravel(FString::Printf(TEXT("play?side=%d?sandbox"), Side == 1 ? 1 : 0), 2);
}

bool ATWPlayerController::CanControl(const ATWUnit* Unit) const
{
	if (!Unit || !Unit->IsPlayerSelectable())
	{
		return false;
	}
	if (const ATWGameMode* G = GetGM(); G && G->IsStoryCinema())
	{
		return false;   // во время ролика не выделить
	}
	if (Unit->GetFaction() == PlayerFaction)
	{
		return true;
	}
	const ATWGameMode* GM = GetGM();
	return GM && GM->IsSandbox() && GM->Sb.bControlAll;
}

FString ATWPlayerController::GetSandboxHint() const
{
	static const TCHAR* Classes[] = { TEXT("Солдат"), TEXT("Офицер"), TEXT("Медик"), TEXT("Инженер"), TEXT("Знаменосец"), TEXT("Трапер"), TEXT("Щитовик") };
	static const TCHAR* Props[] = { TEXT("Пулемёт"), TEXT("Капкан"), TEXT("Растяжка"), TEXT("Волчья яма"), TEXT("Динамит"), TEXT("Ракета"), TEXT("Взрыв"), TEXT("Газ"), TEXT("Мешки с песком") };
	if (TargetMode == ETargetMode::SbSpawn)
	{
		const FString Who = SbFaction == 2 ? FString(TEXT("Гуль")) : FString(Classes[FMath::Clamp(SbClass, 0, 6)]);
		return FString::Printf(TEXT("%s (%s) ×%d: ЛКМ — поставить,  ПКМ / Esc — хватит"), *Who,
			SbFaction == 0 ? TEXT("Отпуск короля") : SbFaction == 1 ? TEXT("Декрет королевы") : TEXT("заражённые"), SbCount);
	}
	return FString::Printf(TEXT("%s: ЛКМ — поставить,  ПКМ / Esc — хватит"), Props[FMath::Clamp(SbProp, 0, 8)]);
}

void ATWPlayerController::SandboxUI(int32 Kind, int32 Param)
{
	ATWGameMode* GM = GetGM();
	if (!GM || !GM->IsSandbox())
	{
		return;
	}
	using EA = ATWHUD::EAction;
	switch (Kind)
	{
	case EA::SbFaction:
		SbFaction = FMath::Clamp(Param, 0, 2);
		if (TargetMode == ETargetMode::SbSpawn && SbFaction == 2)
		{
			SbClass = 0;
		}
		break;
	case EA::SbSpawn:
		SbClass = Param;
		TargetMode = ETargetMode::SbSpawn;
		break;
	case EA::SbProp:
		SbProp = Param;
		TargetMode = ETargetMode::SbProp;
		break;
	case EA::SbCount:
		SbCount = SbCount == 1 ? 5 : 1;
		break;
	case EA::SbSel:
	{
		CleanupSelection();
		int32 N = 0;
		TArray<ATWUnit*> List;
		for (const TWeakObjectPtr<ATWUnit>& W : SelectedUnits)
		{
			if (W.IsValid())
			{
				List.Add(W.Get());
			}
		}
		for (ATWUnit* U : List)
		{
			switch (Param)
			{
			case 0: U->DebugDown(); break;
			case 1: U->DebugHurt(); break;
			case 2: U->SetHitImpulse(-U->GetActorForwardVector() * 260.f + FVector(0.f, 0.f, 50.f)); U->TakeHit(100000.f, nullptr); break;
			case 3: U->SandboxRestore(); break;
			case 4: U->SandboxTurn(); break;
			case 5: U->Stun(3.f); break;
			case 6: U->Destroy(); break;
			default: break;
			}
			++N;
		}
		if (N == 0)
		{
			ShowNotice(TEXT("Сначала выдели бойцов (ЛКМ / рамка)"));
		}
		CleanupSelection();
		break;
	}
	case EA::SbToggle:
	{
		ATWGameMode::FSandboxRules& R = GM->Sb;
		bool* Flags[] = { &R.bHumansFight, &R.bGhoulsFight, &R.bEnemyAI, &R.bWaves, &R.bFog, &R.bControlAll, &R.bInfinite };
		if (Param >= 0 && Param < static_cast<int32>(UE_ARRAY_COUNT(Flags)))
		{
			*Flags[Param] = !*Flags[Param];
		}
		if (Param == 5 && !R.bControlAll)
		{
			SelectedUnits.RemoveAll([this](const TWeakObjectPtr<ATWUnit>& W) { return !W.IsValid() || W->GetFaction() != PlayerFaction; });
		}
		GM->ApplySandboxRules();
		break;
	}
	case EA::SbClear:
	{
		TArray<ATWUnit*> All;
		for (ATWUnit* U : GM->GetUnits())
		{
			if (U)
			{
				All.Add(U);
			}
		}
		for (ATWUnit* U : All)
		{
			U->Destroy();
		}
		for (TActorIterator<ATWDevice> It(GetWorld()); It; ++It)
		{
			It->Destroy();
		}
		for (TActorIterator<ATWMachineGun> It(GetWorld()); It; ++It)
		{
			It->Destroy();
		}
		ClearSelection();
		ShowNotice(TEXT("Карта очищена"));
		break;
	}
	case EA::SbTime:
	{
		static const float Speeds[] = { 0.25f, 0.5f, 1.f, 2.f };
		SbTimeIdx = (SbTimeIdx + 1) % static_cast<int32>(UE_ARRAY_COUNT(Speeds));
		UGameplayStatics::SetGlobalTimeDilation(GetWorld(), Speeds[SbTimeIdx]);
		break;
	}
	case EA::SbPanel:
		bSbPanel = !bSbPanel;
		break;
	default:
		break;
	}
}

void ATWPlayerController::GoToMainMenu()
{
	ATWGameMode* GM = GetGM();
	if (!GM)
	{
		return;
	}
	RequestTravel(FString(), 0);
}

void ATWPlayerController::QuitToDesktop()
{
	UKismetSystemLibrary::QuitGame(GetWorld(), this, EQuitPreference::Quit, false);
}

void ATWPlayerController::TWLook(int32 ClassIndex, float ArmLength)
{
	ATWGameMode* GM = GetGM();
	ATWDigGrid* Grid = GM ? GM->EnsureGrid() : nullptr;
	if (!Grid)
	{
		return;
	}
	const ETWUnitClass Class = static_cast<ETWUnitClass>(FMath::Clamp(ClassIndex, 0, 6));
	ATWUnit* Found = nullptr;
	for (ATWUnit* U : GM->GetUnits())
	{
		if (U && U->IsActive() && U->GetFaction() == PlayerFaction && U->GetUnitClass() == Class && U->IsPlayerSelectable())
		{
			Found = U;
			break;
		}
	}
	if (!Found)
	{
		Found = GM->SpawnUnit(PlayerFaction, Class, Grid->GetBaseCell(PlayerFaction), PlayerFaction);
	}
	if (Found)
	{
		SelectOnly(Found);
		if (ATWCameraPawn* Cam = Cast<ATWCameraPawn>(GetPawn()))
		{
			Cam->DebugZoom(ArmLength);
		}
	}
}

void ATWPlayerController::TWWound(int32 bLight)
{
	ATWGameMode* GM = GetGM();
	if (!GM)
	{
		return;
	}
	CleanupSelection();
	TArray<ATWUnit*> Victims;
	for (const TWeakObjectPtr<ATWUnit>& U : SelectedUnits)
	{
		if (U.IsValid() && U->GetUnitClass() != ETWUnitClass::Medic)
		{
			Victims.Add(U.Get());
		}
	}
	if (Victims.Num() == 0)
	{
		const FVector Focus = GetPawn() ? GetPawn()->GetActorLocation() : FVector::ZeroVector;
		TArray<ATWUnit*> Mine;
		for (ATWUnit* U : GM->GetUnits())
		{
			if (U && U->IsActive() && U->GetFaction() == PlayerFaction && U->GetUnitClass() != ETWUnitClass::Medic)
			{
				Mine.Add(U);
			}
		}
		Mine.Sort([&Focus](const ATWUnit& A, const ATWUnit& B) { return FVector::DistSquared2D(A.GetActorLocation(), Focus) < FVector::DistSquared2D(B.GetActorLocation(), Focus); });
		for (int32 i = 0; i < Mine.Num() && i < 2; ++i)
		{
			Victims.Add(Mine[i]);
		}
	}
	for (ATWUnit* V : Victims)
	{
		bLight ? V->DebugHurt() : V->DebugDown();
	}
}

void ATWPlayerController::TWFind(int32 PropType, float ArmLength, int32 Skip)
{
	ATWGameMode* GM = GetGM();
	ATWDigGrid* Grid = GM ? GM->EnsureGrid() : nullptr;
	if (!Grid)
	{
		return;
	}
	const FVector Base = Grid->CellToWorld(Grid->GetBaseCell(PlayerFaction));
	TArray<FVector> Found;
	for (const ATWDigGrid::FTWProp& P : Grid->GetProps())
	{
		if (P.Type == PropType)
		{
			Found.Add(P.Pos);
		}
	}
	Found.Sort([&Base](const FVector& A, const FVector& B) { return FVector::DistSquared2D(A, Base) < FVector::DistSquared2D(B, Base); });
	if (Found.Num() == 0)
	{
		return;
	}
	if (ATWCameraPawn* Cam = Cast<ATWCameraPawn>(GetPawn()))
	{
		Cam->FocusOn(Found[FMath::Clamp(Skip, 0, Found.Num() - 1)]);
		Cam->DebugZoom(ArmLength);
	}
}

void ATWPlayerController::TWIdleTest()
{
	ATWGameMode* GM = GetGM();
	ATWDigGrid* Grid = GM ? GM->EnsureGrid() : nullptr;
	if (!Grid)
	{
		return;
	}
	const FIntPoint BaseC = Grid->GetBaseCell(PlayerFaction);
	for (const ETWUnitClass C : { ETWUnitClass::Soldier, ETWUnitClass::Officer, ETWUnitClass::Soldier })
	{
		if (ATWUnit* U = GM->SpawnUnit(PlayerFaction, C, BaseC, PlayerFaction))
		{
			IdleTestUnits.Add(U);
		}
	}
	ClearSelection();
	if (ATWCameraPawn* Cam = Cast<ATWCameraPawn>(GetPawn()))
	{
		Cam->FocusOn(Grid->CellToWorld(BaseC));
		Cam->DebugZoom(600.f);
	}
	GetWorldTimerManager().SetTimer(IdleTestTimer, FTimerDelegate::CreateWeakLambda(this, [this]()
	{
		for (const TWeakObjectPtr<ATWUnit>& U : IdleTestUnits)
		{
			if (U.IsValid() && U->IsIdle())
			{
				U->ForceIdleVariation();
			}
		}
	}), 7.f, true, 1.f);
}

void ATWPlayerController::TWStabTest(int32 ClassIndex, float RepeatEvery, int32 bHuman)
{
	if (RepeatEvery > 0.f)
	{
		GetWorldTimerManager().SetTimer(StabTestTimer, FTimerDelegate::CreateWeakLambda(this, [this, ClassIndex, bHuman]() { TWStabTest(ClassIndex, 0.f, bHuman); }), RepeatEvery, true);
		return;
	}
	ATWGameMode* GM = GetGM();
	ATWDigGrid* Grid = GM ? GM->EnsureGrid() : nullptr;
	if (!Grid)
	{
		return;
	}
	ATWUnit* F = GM->SpawnUnit(PlayerFaction, static_cast<ETWUnitClass>(FMath::Clamp(ClassIndex, 0, 6)), Grid->GetBaseCell(PlayerFaction), PlayerFaction);
	if (!F)
	{
		return;
	}
	FVector Spot = FVector::ZeroVector;
	for (int32 I = 0; I < 16 && Spot.IsZero(); ++I)
	{
		const FVector Dir = FRotator(0.f, I * 22.5f, 0.f).Vector();
		if (Grid->IsOpen(Grid->WorldToCell(F->GetActorLocation() + Dir * 220.f)))
		{
			Spot = F->GetActorLocation() + Dir * 130.f;
		}
	}
	if (Spot.IsZero())
	{
		return;
	}
	const ETWFaction Enemy = bHuman ? (PlayerFaction == ETWFaction::KingsLeave ? ETWFaction::QueensDecree : ETWFaction::KingsLeave) : ETWFaction::Infected;
	ATWUnit* V = GM->SpawnUnit(Enemy, bHuman ? ETWUnitClass::Soldier : ETWUnitClass::Ghoul, Grid->WorldToCell(Spot), Enemy);
	if (!V)
	{
		return;
	}
	V->SetActorLocation(FVector(Spot.X, Spot.Y, V->GetActorLocation().Z));
	F->SetActorRotation((Spot - F->GetActorLocation()).GetSafeNormal2D().Rotation());
	F->TryMeleeKill(V, true);
	SelectOnly(F);
	if (ATWCameraPawn* Cam = Cast<ATWCameraPawn>(GetPawn()))
	{
		Cam->FocusOn((F->GetActorLocation() + Spot) * 0.5f);
		Cam->DebugZoom(600.f);
	}
}

void ATWPlayerController::TWFinishTest(int32 ClassIndex, float RepeatEvery)
{
	if (RepeatEvery > 0.f)
	{
		GetWorldTimerManager().SetTimer(FinishTestTimer, FTimerDelegate::CreateWeakLambda(this, [this, ClassIndex]() { TWFinishTest(ClassIndex, 0.f); }), RepeatEvery, true);
		return;
	}
	ATWGameMode* GM = GetGM();
	ATWDigGrid* Grid = GM ? GM->EnsureGrid() : nullptr;
	if (!Grid)
	{
		return;
	}
	const FVector Base = Grid->CellToWorld(Grid->GetBaseCell(PlayerFaction));
	const ETWFaction Enemy = PlayerFaction == ETWFaction::KingsLeave ? ETWFaction::QueensDecree : ETWFaction::KingsLeave;
	FVector Spot = FVector::ZeroVector;
	for (int32 I = 0; I < 16 && Spot.IsZero(); ++I)
	{
		const FVector P = Base + FRotator(0.f, (I + FinishTestRound * 5) * 22.5f, 0.f).Vector() * 420.f;
		if (Grid->IsOpen(Grid->WorldToCell(P)))
		{
			Spot = P;
		}
	}
	++FinishTestRound;
	if (Spot.IsZero())
	{
		return;
	}
	ATWUnit* V = GM->SpawnUnit(Enemy, ETWUnitClass::Soldier, Grid->WorldToCell(Spot), Enemy);
	ATWUnit* F = GM->SpawnUnit(PlayerFaction, static_cast<ETWUnitClass>(FMath::Clamp(ClassIndex, 0, 6)), Grid->GetBaseCell(PlayerFaction), PlayerFaction);
	if (!V || !F)
	{
		return;
	}
	V->SetActorLocation(FVector(Spot.X, Spot.Y, V->GetActorLocation().Z));
	V->DebugDown();
	SelectOnly(F);
	if (ATWCameraPawn* Cam = Cast<ATWCameraPawn>(GetPawn()))
	{
		Cam->FocusOn(Spot * 0.75f + F->GetActorLocation() * 0.25f);
		Cam->DebugZoom(650.f);
	}
}

void ATWPlayerController::TWFlare(float RepeatEvery)
{
	if (RepeatEvery > 0.f)
	{
		GetWorldTimerManager().SetTimer(FlareTestTimer, FTimerDelegate::CreateWeakLambda(this, [this]() { TWFlare(0.f); }), RepeatEvery, true);
		return;
	}
	ATWGameMode* GM = GetGM();
	ATWDigGrid* Grid = GM ? GM->EnsureGrid() : nullptr;
	if (!Grid)
	{
		return;
	}
	ATWUnit* O = GM->SpawnUnit(PlayerFaction, ETWUnitClass::Officer, Grid->GetBaseCell(PlayerFaction), PlayerFaction);
	if (!O)
	{
		return;
	}
	FVector To = FVector::ZeroVector;
	for (int32 I = 0; I < 16 && To.IsZero(); ++I)
	{
		const FVector P = O->GetActorLocation() + FRotator(0.f, I * 22.5f, 0.f).Vector() * 800.f;
		if (Grid->IsOpen(Grid->WorldToCell(P)))
		{
			To = P;
		}
	}
	if (To.IsZero())
	{
		To = O->GetActorLocation() + O->GetActorForwardVector() * 400.f;
	}
	O->AddFlares(1);
	O->AbilityFlare(To);
	SelectOnly(O);
	if (ATWCameraPawn* Cam = Cast<ATWCameraPawn>(GetPawn()))
	{
		Cam->FocusOn(O->GetActorLocation() + (To - O->GetActorLocation()) * 0.25f);
		Cam->DebugZoom(700.f);
	}
}

void ATWPlayerController::TWImpale(int32 bGhoul, float RepeatEvery)
{
	if (RepeatEvery > 0.f)
	{
		// для теста со скриншотами: повторять сцену, пока игра не закрыта
		GetWorldTimerManager().SetTimer(ImpaleTestTimer, FTimerDelegate::CreateWeakLambda(this, [this, bGhoul]() { TWImpale(bGhoul, 0.f); }), RepeatEvery, true);
		return;
	}
	ATWGameMode* GM = GetGM();
	ATWDigGrid* Grid = GM ? GM->EnsureGrid() : nullptr;
	if (!Grid)
	{
		return;
	}
	ATWUnit* B = GM->SpawnUnit(PlayerFaction, ETWUnitClass::Banner, Grid->GetBaseCell(PlayerFaction), PlayerFaction);
	if (!B)
	{
		return;
	}
	// свободное место в 3 м от знаменосца
	FVector Spot = FVector::ZeroVector;
	for (int32 I = 0; I < 16 && Spot.IsZero(); ++I)
	{
		const FVector Dir = FRotator(0.f, I * 22.5f, 0.f).Vector();
		const FVector P = B->GetActorLocation() + Dir * 300.f;
		if (Grid->IsOpen(Grid->WorldToCell(P)) && Grid->IsOpen(Grid->WorldToCell(B->GetActorLocation() + Dir * 150.f)))
		{
			Spot = P;
		}
	}
	if (Spot.IsZero())
	{
		return;
	}
	const ETWFaction Enemy = bGhoul ? ETWFaction::Infected : (PlayerFaction == ETWFaction::KingsLeave ? ETWFaction::QueensDecree : ETWFaction::KingsLeave);
	ATWUnit* V = GM->SpawnUnit(Enemy, bGhoul ? ETWUnitClass::Ghoul : ETWUnitClass::Soldier, Grid->WorldToCell(Spot), Enemy);
	if (!V)
	{
		return;
	}
	V->SetActorLocation(FVector(Spot.X, Spot.Y, V->GetActorLocation().Z));
	B->SetActorRotation((Spot - B->GetActorLocation()).GetSafeNormal2D().Rotation());
	B->AbilityCharge(Spot);
	SelectOnly(B);
	if (ATWCameraPawn* Cam = Cast<ATWCameraPawn>(GetPawn()))
	{
		Cam->FocusOn((B->GetActorLocation() + Spot) * 0.5f);
		Cam->DebugZoom(900.f);
	}
}

void ATWPlayerController::TWKill()
{
	CleanupSelection();
	if (SelectedUnits.Num() > 0)
	{
		ATWUnit* U = SelectedUnits[0].Get();
		U->SetHitImpulse(-U->GetActorForwardVector() * 260.f + FVector(0.f, 0.f, 50.f));
		U->TakeHit(100000.f, nullptr);
	}
}

bool ATWPlayerController::IsFullscreen() const
{
	if (GEngine && GEngine->GameViewport)
	{
		return GEngine->GameViewport->IsFullScreenViewport();
	}
	return false;
}

void ATWPlayerController::ToggleFullscreen()
{
	UGameUserSettings* S = GEngine ? GEngine->GetGameUserSettings() : nullptr;
	if (!S)
	{
		return;
	}
	if (!IsFullscreen())
	{
		S->SetFullscreenMode(EWindowMode::WindowedFullscreen);
		S->SetScreenResolution(S->GetDesktopResolution());
	}
	else
	{
		S->SetFullscreenMode(EWindowMode::Windowed);
		const FIntPoint Desk = S->GetDesktopResolution();
		S->SetScreenResolution(FIntPoint(FMath::Min(1600, Desk.X - 80), FMath::Min(900, Desk.Y - 120)));
	}
	S->ApplySettings(false);
}


// «призраки» бойцов у укрытий — как встанет и откуда будет стрелять (как в «В тылу врага»)


void ATWPlayerController::UpdateGhosts(float DeltaTime)
{
	GhostSpots.Reset();
	bHoverGhosts = false;
	TArray<ATWUnit*, TInlineAllocator<16>> Who;
	ATWGameMode* GM = GetGM();
	ATWDigGrid* Grid = GM ? GM->EnsureGrid() : nullptr;
	const bool bAllowed = Grid && !GM->IsMenuMode() && CanCommand() && CanUseCover() && TargetMode == ETargetMode::None && !bSelectHeld;
	if (bAllowed)
	{
		const TArray<FVector>* Spots = &PreviewSpots;
		const TArray<bool>* Cover = &PreviewCover;
		FVector Dir = CmdDir;
		bool bRoles = UsesRoles();
		if (!bCmdHeld)
		{
			// наведение без нажатия: показываем, только если укрытие прямо под курсором
			HoverTimer -= DeltaTime;
			if (HoverTimer <= 0.f)
			{
				HoverTimer = 0.12f;
				HoverSpots.Reset();
				HoverCover.Reset();
				FVector Floor;
				float MX = 0.f, MY = 0.f;
				const ATWHUD* Hud = GetTWHUD();
				if (GetMouseFloorPoint(Floor) && GetMousePosition(MX, MY) && !(Hud && Hud->IsOverUI(FVector2D(MX, MY)))
					&& Grid->FindChargedProp(Floor, ATWDigGrid::PropLoot, 110.f) == INDEX_NONE)
				{
					bool bEnemy = false;
					for (const ATWUnit* E : GM->GetUnits())
					{
						if (E && E->IsAlive() && !E->IsHidden() && !CanControl(E) && FVector::Dist2D(E->GetActorLocation(), Floor) < 110.f)
						{
							bEnemy = true;   // под курсором враг — ПКМ будет атакой, а не «занять укрытие»
							break;
						}
					}
					if (!bEnemy)
					{
						HoverDir = DefaultDir(Floor);
						if (Grid->PointAtCover(Floor, HoverDir))
							Grid->CollectFormationSpots(Floor, HoverDir, FMath::Max(1, SelectedUnits.Num()), HoverSpots, HoverCover, RowsNow());
						bool bNear = false;
						for (int32 k = 0; k < HoverSpots.Num(); ++k)
						{
							bNear |= HoverCover.IsValidIndex(k) && HoverCover[k] && FVector::Dist2D(HoverSpots[k], Floor) < 170.f;
						}
						if (!bNear)
						{
							HoverSpots.Reset();
							HoverCover.Reset();
						}
					}
				}
			}
			Spots = &HoverSpots;
			Cover = &HoverCover;
			Dir = HoverDir;
			bRoles = LeadPick != 0;
			bHoverGhosts = HoverSpots.Num() > 0;
		}
		if (Spots->Num() > 0)
		{
			TArray<int32> SpotOf;
			AssignSpots(*Spots, Dir, bRoles, SpotOf);
			for (int32 i = 0; i < SelectedUnits.Num() && Who.Num() < 16; ++i)
			{
				ATWUnit* Un = SelectedUnits[i].Get();
				if (!Un || !Un->IsActive() || Un->GetFaction() == ETWFaction::Infected || !SpotOf.IsValidIndex(i) || !Spots->IsValidIndex(SpotOf[i])
					|| !Cover->IsValidIndex(SpotOf[i]) || !(*Cover)[SpotOf[i]])
				{
					continue;
				}
				const FVector S = (*Spots)[SpotOf[i]];
				if (FVector::Dist2D(Un->GetActorLocation(), S) < 50.f)
				{
					continue;   // уже стоит там
				}
				// стена прямо впереди — стоит у неё; иначе впереди низкое укрытие (мешки, ящики) — на колене
				const bool bLow = Grid->IsOpen(Grid->WorldToCell(S + Dir.GetSafeNormal2D() * Grid->CellSize * 0.6f));
				GhostSpots.Add({ FVector(S.X, S.Y, Un->GetActorLocation().Z), Dir.GetSafeNormal2D(), bLow });
				Who.Add(Un);
			}
		}
	}

	CurrentMouseCursor = bHoverGhosts && !Who.IsEmpty() ? EMouseCursor::None : DefaultMouseCursor.GetValue();
	if (Who.Num() > 0 && !bGhostMatTried)
	{
		bGhostMatTried = true;
		if (UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/TunnelWar/Materials/M_TWGhost.M_TWGhost"), nullptr, LOAD_NoWarn | LOAD_Quiet))
		{
			GhostMat = UMaterialInstanceDynamic::Create(Base, this);
		}
	}
	if (!GhostMat)
	{
		return;   // материала нет (не импортирован) — остаются кольца на полу
	}
	const float GhostPulse = FMath::Sin(GetWorld()->GetRealTimeSeconds() * 4.f);
	GhostMat->SetScalarParameterValue(TEXT("Opacity"), bCmdHeld ? 0.36f + 0.08f * GhostPulse : 0.54f + 0.04f * GhostPulse);
	GhostMat->SetVectorParameterValue(TEXT("Color"), bCmdHeld ? FLinearColor(0.62f, 0.92f, 0.5f) : FLinearColor(0.12f, 0.52f, 0.95f));

	if (Who.Num() > 0 && !GhostHolder)
	{
		FActorSpawnParameters P;
		P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		P.ObjectFlags |= RF_Transient;
		GhostHolder = GetWorld()->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, P);
		if (GhostHolder)
		{
			USceneComponent* R = NewObject<USceneComponent>(GhostHolder, TEXT("GhostRoot"));
			GhostHolder->SetRootComponent(R);
			R->RegisterComponent();
		}
	}
	if (!GhostHolder)
	{
		return;
	}
	while (Ghosts.Num() < Who.Num())
	{
		USkeletalMeshComponent* C = NewObject<USkeletalMeshComponent>(GhostHolder);
		C->SetupAttachment(GhostHolder->GetRootComponent());
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetGenerateOverlapEvents(false);
		C->SetCastShadow(false);
		C->SetReceivesDecals(false);
		C->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
		C->SetAnimationMode(EAnimationMode::AnimationSingleNode);
		C->RegisterComponent();
		C->SetVisibility(false);
		Ghosts.Add(C);
		GhostAnims.AddDefaulted();
		GhostOwners.AddDefaulted();
	}
	for (int32 i = 0; i < Ghosts.Num(); ++i)
	{
		USkeletalMeshComponent* C = Ghosts[i];
		if (!C)
		{
			continue;
		}
		if (i >= Who.Num())
		{
			if (C->IsVisible())
			{
				C->SetVisibility(false);
			}
			continue;
		}
		ATWUnit* Un = Who[i];
		const FGhostSpot& G = GhostSpots[i];
		USkeletalMesh* M = Un->GetGhostMesh();
		if (!M)
		{
			C->SetVisibility(false);
			continue;
		}
		if (C->GetSkeletalMeshAsset() != M)
		{
			C->SetSkeletalMeshAsset(M);
			for (int32 m = 0; m < C->GetNumMaterials(); ++m)
			{
				C->SetMaterial(m, GhostMat);
			}
			C->SetAnimationMode(EAnimationMode::AnimationSingleNode);
			GhostAnims[i] = nullptr;
			GhostOwners[i].Reset();
		}
		if (GhostOwners[i].Get() != Un)
		{
			GhostOwners[i] = Un;
			Un->CopyHiddenBones(C);   // инструмент за спиной и т.п. — как у самого бойца
		}
		UAnimSequence* A = Un->GetGhostPose(G.bLow);
		if (A && GhostAnims[i] != A)
		{
			C->PlayAnimation(A, true);
			C->SetPlayRate(0.f);
			C->SetPosition(A->GetPlayLength() * 0.3f, false);
			GhostAnims[i] = A;
		}
		const FTransform At(FRotator(0.f, G.Dir.Rotation().Yaw, 0.f), G.Pos);
		C->SetWorldTransform(Un->GetBodyRelative() * At);
		if (!C->IsVisible())
		{
			C->SetVisibility(true);
		}
	}
}

void ATWPlayerController::ToggleJournal()
{
	const ATWGameMode* GM = GetGM();
	if (GM && GM->IsStory())
	{
		if (ATWHUD* H = Cast<ATWHUD>(GetHUD()))
		{
			H->ToggleJournal();
		}
	}
}
