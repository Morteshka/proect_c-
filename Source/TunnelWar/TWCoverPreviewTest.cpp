#include "TWPlayerController.h"

#if !UE_BUILD_SHIPPING
#include "TWCameraPawn.h"
#include "TWDigGrid.h"
#include "TWGameMode.h"
#include "TWHUD.h"
#include "TWUnit.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "UnrealClient.h"

// Opt-in regression fixture. Uses real mouse projection, hover, placement,
// cancellation and press/release command handlers in an isolated sandbox.
void ATWPlayerController::TickCoverPreviewTest()
{
	struct FTest
	{
		TWeakObjectPtr<ATWPlayerController> Controller;
		TWeakObjectPtr<ATWUnit> Medic;
		FVector Cover = FVector::ZeroVector;
		FVector Arrival = FVector::ZeroVector;
		TWeakObjectPtr<ATWUnit> Passer;
		FVector PasserStart = FVector::ZeroVector;
		int32 Stage = 0;
		float Next = 0.f;
	};
	static FTest Test;
	if (Test.Controller.Get() != this)
	{
		Test = FTest();
		Test.Controller = this;
	}
	const float Now = GetWorld()->GetTimeSeconds();
	auto Fail = [&](const TCHAR* Reason)
	{
		UE_LOG(LogTemp, Error, TEXT("TWCoverPreview FAIL stage=%d %s"), Test.Stage, Reason);
		Test.Stage = 7;
		FPlatformMisc::RequestExitWithStatus(false, 1, TEXT("TWCoverPreviewTest"));
	};
	if (Test.Stage == 7 || Now < Test.Next) { return; }
	ATWGameMode* GM = GetGM();
	ATWDigGrid* Grid = GM ? GM->EnsureGrid() : nullptr;
	ATWCameraPawn* Camera = Cast<ATWCameraPawn>(GetPawn());
	if (Now > 90.f) { Fail(TEXT("timeout")); return; }
	if (!GM || !GM->IsSandbox() || !Grid || !Camera || !CanCommand() || Now < 4.f) { return; }
	auto AimAtCover = [&]()
	{
		FVector2D Screen;
		if (!ProjectWorldLocationToScreen(Test.Cover, Screen)) { return false; }
		SetMouseLocation(FMath::RoundToInt(Screen.X), FMath::RoundToInt(Screen.Y));
		HoverTimer = 0.f;
		return true;
	};
	auto Capture = [&](const TCHAR* Name)
	{
		const FString Dir = FPaths::ProjectSavedDir() / TEXT("TWShots");
		IFileManager::Get().MakeDirectory(*Dir, true);
		FScreenshotRequest::RequestScreenshot(Dir / (FString(Name) + TEXT(".png")), true, false);
	};
	if (Test.Stage == 0)
	{
		const FIntPoint Size = Grid->GetSize();
		int32 ValidSides = 0;
		for (const FIntPoint Side : { FIntPoint(1,0),FIntPoint(-1,0),FIntPoint(0,1),FIntPoint(0,-1) })
		{
			bool bVerified = false;
			for (int32 Y=1; !bVerified && Y<Size.Y-1; ++Y) for (int32 X=1; !bVerified && X<Size.X-1; ++X)
			{
				const FIntPoint Cell(X,Y);
				if (!Grid->IsOpen(Cell) || Grid->IsOpen(Cell+Side)) continue;
				const FVector Normal(Side.X,Side.Y,0);
				const FVector Floor = Grid->CellToWorld(Cell) + Normal * Grid->CellSize*.3f;
				FVector Facing = -Normal;
				if (!Grid->PointAtCover(Floor,Facing) || FVector::DotProduct(Facing,Normal) < .99) continue;
				TArray<FVector> Spots;
				TArray<bool> Cover;
				Grid->CollectFormationSpots(Floor,Facing,1,Spots,Cover,1,true);
				bVerified = !Cover.IsEmpty() && Cover[0] && Grid->WorldToCell(Spots[0])==Cell;
			}
			if (bVerified) ++ValidSides;
		}
		if (ValidSides != 4) { Fail(TEXT("missing wall orientation")); return; }
		UE_LOG(LogTemp,Display,TEXT("TWCoverPreview placed at 4 wall orientations"));
		for (ATWUnit* Unit : GM->GetUnits())
		{
			if (Unit && CanControl(Unit) && Unit->GetUnitClass() == ETWUnitClass::Medic)
			{
				Test.Medic = Unit;
				break;
			}
		}
		if (!Test.Medic.IsValid()) { Fail(TEXT("sandbox needs a medic")); return; }
		TArray<FIntPoint> Cells;
		Grid->CollectOpenCellsNear(Grid->WorldToCell(Test.Medic->GetActorLocation()) + FIntPoint(4, 0), 80, Cells);
		bool bFound = false;
		for (const FIntPoint& Cell : Cells)
		{
			const FVector Pos = Grid->CellToWorld(Cell);
			const bool bOccupied = GM->GetUnits().ContainsByPredicate([&](const ATWUnit* Unit)
			{
				return Unit && Unit->IsActive() && FVector::Dist2D(Pos, Unit->GetActorLocation()) < 400.f;
			});
			if (!bOccupied && Grid->CanPlaceFootprint(Pos, 0.f, 25.f, 104.f))
			{
				Test.Cover = FVector(Pos.X, Pos.Y, 0.f);
				bFound = true;
				break;
			}
		}
		if (!bFound) { Fail(TEXT("no free sandbag footprint")); return; }
		SelectAllArmy();
		if (SelectedUnits.Num() < 2) { Fail(TEXT("sandbox needs a group")); return; }
		AdjustRows(1 - FormationRows);
		OnRowsKey();
		Camera->FocusOn(Test.Cover);
		Camera->DebugZoom(1600.f);
		Test.Stage = 1;
		Test.Next = Now + 1.f;
		return;
	}
	if (Test.Stage == 1)
	{
		if (!AimAtCover()) { Fail(TEXT("cover is outside viewport")); return; }
		const int32 Before = Grid->GetProps().Num();
		SandboxUI(ATWHUD::SbProp, 8);
		ExecuteTargetMode();
		if (Grid->GetProps().Num() != Before + 1) { Fail(TEXT("sandbag placement failed")); return; }
		TogglePauseMenu();
		SelectOnly(Test.Medic.Get());
		Camera->FocusOn(Test.Cover);
		Test.Stage = 2;
		Test.Next = Now + 1.f;
		return;
	}
	if (Test.Stage == 2)
	{
		if (!AimAtCover()) { Fail(TEXT("cannot aim after selecting medic")); return; }
		Test.Stage = 3;
		Test.Next = Now + 0.4f;
		return;
	}
	if (Test.Stage == 3)
	{
		if (FormationRows != 2 || RowsNow() != 1 || !bHoverGhosts || GhostSpots.Num() != 1
			|| CurrentMouseCursor != EMouseCursor::None || !GhostMat || Ghosts.IsEmpty() || !Ghosts[0]->IsVisible() || GhostAnims.IsEmpty() || !GhostAnims[0])
		{
			Fail(TEXT("single medic hover did not show a posed cover silhouette"));
			return;
		}
		UE_LOG(LogTemp, Display, TEXT("TWCoverPreview hover rows=%d effective_rows=%d ghosts=%d pose=%s"),
			FormationRows, RowsNow(), GhostSpots.Num(), *GhostAnims[0]->GetName());
		Capture(TEXT("cover_hover"));
		// Screenshot requests are flushed after this tick. Keep this frame
		// in the hover state before issuing an order and drawing its markers.
		Test.Stage = 4;
		Test.Next = Now + 0.35f;
		return;
	}
	if (Test.Stage == 4)
	{
		OnCommand();
		OnCommandReleased();
		Test.Stage = 5;
		return;
	}
	if (Test.Stage == 5 && Test.Medic->IsOnCoverPost())
	{
		Capture(TEXT("cover_arrival"));
		Test.Arrival = Test.Medic->GetActorLocation();
		const FVector Facing = (Test.Cover-Test.Arrival).GetSafeNormal2D();
		const FVector Across(-Facing.Y,Facing.X,0);
		for (ATWUnit* Unit : GM->GetUnits())
		{
			if (!Unit || !CanControl(Unit) || Unit == Test.Medic.Get()) continue;
			const FVector Start = Test.Arrival + Across*64.f - Facing*18.f;
			const FVector End = Test.Arrival - Across*100.f - Facing*18.f;
			if (!Grid->IsOpen(Grid->WorldToCell(Start)) || !Grid->IsOpen(Grid->WorldToCell(End))) continue;
			Unit->CommandStop();
			Unit->SetActorLocation(Start);
			Unit->CommandMoveToSpot(End,FVector::ZeroVector);
			Test.Passer = Unit;
			Test.PasserStart = Start;
			break;
		}
		if (!Test.Passer.IsValid()) { Fail(TEXT("missing passing ally")); return; }
		Test.Stage = 6;
		Test.Next = Now + 2.6f;
		return;
	}
	if (Test.Stage == 6)
	{
		const float Drift = FVector::Dist2D(Test.Medic->GetActorLocation(),Test.Arrival);
		if (!Test.Medic->IsOnCoverPost() || Drift > 3.f) { Fail(TEXT("passing ally moved the cover post")); return; }
		const float Travel = FVector::Dist2D(Test.Passer->GetActorLocation(),Test.PasserStart);
		if (Travel < 80.f) { Fail(TEXT("ally did not pass")); return; }
		UE_LOG(LogTemp,Display,TEXT("TWCoverPreview passing ally drift=%.2f cm travel=%.2f cm"),Drift,Travel);
		SelectAllArmy();
		if (SelectedUnits.Num() < 2 || FormationRows != 2 || RowsNow() != 2)
		{
			Fail(TEXT("group did not retain its two-row formation"));
			return;
		}
		Capture(TEXT("cover_group_rows"));
		UE_LOG(LogTemp, Display, TEXT("TWCoverPreview PASS hovered silhouette, medic reached cover post, group retained two rows"));
		Test.Stage = 7;
		GetWorldTimerManager().SetTimerForNextTick([]()
		{
			FPlatformMisc::RequestExit(false, TEXT("TWCoverPreviewTest"));
		});
	}
}
#endif
