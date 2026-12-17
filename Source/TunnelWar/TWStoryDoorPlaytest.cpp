#include "TWPlayerController.h"

#if !UE_BUILD_SHIPPING
#include "TWCameraPawn.h"
#include "TWDigGrid.h"
#include "TWGameMode.h"
#include "TWUnit.h"
#include "UnrealClient.h"

void ATWPlayerController::TickStoryDoorPlaytest()
{
	struct FTest
	{
		TWeakObjectPtr<ATWPlayerController> Owner;
		TWeakObjectPtr<ATWUnit> Hero;
		FIntPoint Door, Approach, Exit;
		FVector LeafPoint = FVector::ZeroVector;
		float Next = 0.f;
		int32 Stage = 0;
	};
	static FTest Test;
	if (Test.Owner.Get() != this)
	{
		Test = FTest();
		Test.Owner = this;
	}
	ATWGameMode* GM = GetGM();
	ATWCameraPawn* Camera = Cast<ATWCameraPawn>(GetPawn());
	ATWDigGrid* Grid = GM ? GM->EnsureGrid() : nullptr;
	const float Now = GetWorld()->GetTimeSeconds();
	const auto Finish = [&](bool bSuccess, const TCHAR* Reason)
	{
		UE_LOG(LogTemp, Display, TEXT("TWStoryDoor %s stage=%d %s"), bSuccess ? TEXT("PASS") : TEXT("FAIL"), Test.Stage, Reason);
		Test.Stage = -1;
		FPlatformMisc::RequestExitWithStatus(false, bSuccess ? 0 : 1, TEXT("TWStoryDoorPlaytest"));
	};
	if (Test.Stage < 0 || Now < Test.Next) { return; }
	if (Now > 120.f) { Finish(false, TEXT("timeout")); return; }
	if (!GM || !Camera || !Grid || GM->GetStory().GetId() != TEXT("ch3b") || !CanCommand()) { return; }
	const auto Capture = [](const TCHAR* Name)
	{
		const FString Folder = FPaths::ProjectSavedDir() / TEXT("TWShots/Doors");
		IFileManager::Get().MakeDirectory(*Folder, true);
		FScreenshotRequest::RequestScreenshot(Folder / (FString(Name) + TEXT(".png")), true, false);
	};
	const auto ClickLeaf = [&](const FVector& Target)
	{
		FVector2D Screen;
		if (!ProjectWorldLocationToScreen(Target, Screen)) { return false; }
		SetMouseLocation(FMath::RoundToInt(Screen.X), FMath::RoundToInt(Screen.Y));
		FIntPoint Picked;
		if (!GetStoryDoorUnderMouse(Picked) || Picked != Test.Door) { return false; }
		OnCommand();
		return true;
	};
	if (Test.Stage == 0)
	{
		for (ATWUnit* Unit : GM->GetUnits())
		{
			if (Unit && Unit->IsActive() && CanControl(Unit) && Unit->GetStoryName() == TEXT("Софья"))
			{
				Test.Hero = Unit;
				break;
			}
		}
		if (!Test.Hero.IsValid()) { return; }
		const FIntPoint HeroCell = Grid->WorldToCell(Test.Hero->GetActorLocation());
		int32 Best = TNumericLimits<int32>::Max();
		for (const ATWDigGrid::FTWProp& Prop : Grid->GetProps())
		{
			if (Prop.Type != ATWDigGrid::PropDoorway) { continue; }
			const FIntPoint Cell = Grid->WorldToCell(Grid->GetActorLocation() + Prop.Pos);
			const FRotator Rot(0.f, Prop.Yaw, 0.f);
			const FVector Direction = Rot.Vector();
			const FIntPoint D(FMath::RoundToInt(Direction.X), FMath::RoundToInt(Direction.Y));
			if (!Grid->IsOpen(Cell - D) || !Grid->IsOpen(Cell + D) || !Grid->HasLineOfSightCells(HeroCell, Cell - D)) { continue; }
			const int32 Distance = (HeroCell - Cell).SizeSquared();
			if (Distance < Best)
			{
				Best = Distance;
				Test.Door = Cell;
				Test.Approach = Cell - D;
				Test.Exit = Cell + D;
				Test.LeafPoint = Grid->CellToWorld(Cell) + FRotator(0.f, Prop.Yaw + 90.f, 0.f).Vector() * 75.f
					+ FRotator(0.f, Prop.Yaw + 88.f, 0.f).RotateVector(FVector(0, -78, 110));
			}
		}
		if (Best == TNumericLimits<int32>::Max()) { Finish(false, TEXT("no two-sided doorway near Sofia")); return; }
		SelectOnly(Test.Hero.Get());
		Test.Hero->CommandMoveToSpot(Grid->CellToWorld(Test.Approach), FVector::ZeroVector);
		Camera->SetActorRotation(FRotator(0.f, 30.f, 0.f));
		Camera->FocusOn(Grid->CellToWorld(Test.Door));
		Camera->DebugZoom(1000.f);
		Test.Next = Now + .8f;
		++Test.Stage;
		return;
	}
	ATWUnit* Hero = Test.Hero.Get();
	if (!Hero) { Finish(false, TEXT("Sofia disappeared")); return; }
	const FVector Center = Grid->CellToWorld(Test.Door);
	if (Test.Stage == 1)
	{
		// This check has to match the actual interaction radius. The approach
		// cell is 200 cm from the door, so accepting a 55 cm arrival margin
		// can click while Sofia is still outside the 225 cm use range.
		if (!Grid->CanReachStoryDoor(Test.Door, Hero->GetActorLocation())) { return; }
		if (!ClickLeaf(Test.LeafPoint)) { Finish(false, TEXT("cursor cannot hit open leaf")); return; }
		if (Grid->IsStoryDoorOpen(Test.Door))
		{
			UE_LOG(LogTemp, Display, TEXT("TWStoryDoor rejected close: distance=%.1f notice=%s"), FVector::Dist2D(Hero->GetActorLocation(), Center), *GetNotice());
			Finish(false, TEXT("right click did not request close"));
			return;
		}
		Test.Next = Now + .5f;
		++Test.Stage;
	}
	else if (Test.Stage == 2)
	{
		if (Grid->IsStoryDoorOpen(Test.Door) || Grid->HasLineOfSightCells(Test.Approach, Test.Exit))
		{
			Finish(false, TEXT("right click did not close door and block line of sight"));
			return;
		}
		Capture(TEXT("closed"));
		if (!ClickLeaf(Center + FVector(0, 0, 110))) { Finish(false, TEXT("cursor cannot hit closed leaf")); return; }
		Test.Next = Now + .5f;
		++Test.Stage;
	}
	else if (Test.Stage == 3)
	{
		if (!Grid->IsStoryDoorOpen(Test.Door) || !Grid->HasLineOfSightCells(Test.Approach, Test.Exit))
		{
			Finish(false, TEXT("right click did not reopen door and clear line of sight"));
			return;
		}
		Capture(TEXT("open"));
		if (!ClickLeaf(Test.LeafPoint) || Grid->IsStoryDoorOpen(Test.Door)) { Finish(false, TEXT("could not close again")); return; }
		Hero->CommandMoveToSpot(Grid->CellToWorld(Test.Exit), FVector::ZeroVector);
		Test.Next = Now + .6f;
		++Test.Stage;
	}
	else if (Grid->WorldToCell(Hero->GetActorLocation()) == Test.Exit)
	{
		if (!Grid->IsStoryDoorOpen(Test.Door)) { Finish(false, TEXT("crossed a closed leaf")); return; }
		Finish(true, TEXT("right-click closed/opened leaf, LOS changed, path opened leaf and crossed"));
	}
}
#endif
