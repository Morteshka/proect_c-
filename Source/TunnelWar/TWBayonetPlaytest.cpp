#include "TWHUD.h"

#if !UE_BUILD_SHIPPING
#include "TWGameMode.h"
#include "TWPlayerController.h"
#include "TWUnit.h"
#include "Engine/Canvas.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

void ATWHUD::TickBayonetPlaytest(ATWGameMode& GM, ATWPlayerController& PC)
{
	enum class EStep { Locked, Button, Target, Approach, Result, Done };
	static EStep Step = EStep::Locked;
	static const double Started = FPlatformTime::Seconds();
	static TWeakObjectPtr<ATWUnit> Ivan, Dummy;
	static FVector Initial, Target;
	static int32 Ammo;
	static float InitialHP, ContactGap;
	static bool bWalked, bSwung;
	if (Step == EStep::Done) { return; }
	auto Fail = [&](const TCHAR* Why)
	{
		UE_LOG(LogTemp, Error, TEXT("TWBayonetTest FAIL step=%d: %s"), int32(Step), Why);
		Step = EStep::Done;
		FPlatformMisc::RequestExitWithStatus(false, 1, TEXT("TWBayonetTest"));
	};
	if (FPlatformTime::Seconds() - Started > 110.) { Fail(TEXT("timed out")); return; }
	if (GM.GetStory().GetId() != TEXT("_qa_bayonet") || ButtonLayer != EInputLayer::Base) { return; }
	const FTWHudButton* Button = Buttons.FindByPredicate([](const FTWHudButton& B) { return B.Action == Bayonet; });
	auto Capture = [&](const TCHAR* Name)
	{
		const FString Folder = FPaths::ProjectSavedDir() / TEXT("TWShots/Bayonet");
		IFileManager::Get().MakeDirectory(*Folder, true);
		FScreenshotRequest::RequestScreenshot(Folder / (FString(Name) + TEXT(".png")), true, false);
	};
	switch (Step)
	{
	case EStep::Locked:
		if (!(GM.GetStory().GetHudMask() & FTWStoryDirector::HudCommands)) { return; }
		if (Button || (GM.GetStory().GetHudMask() & FTWStoryDirector::HudBayonet)) { Fail(TEXT("command revealed before exercise")); return; }
		Step = EStep::Button;
		break;
	case EStep::Button:
	{
		if (!Button || FScreenshotRequest::IsScreenshotRequested()) { return; }
		if (!Button->bEnabled || PC.GetSelection().Num() != 1) { Fail(TEXT("command disabled with Ivan selected")); return; }
		const FTWHudButton* StopButton = Buttons.FindByPredicate([](const FTWHudButton& B) { return B.Action == Stop; });
		if (!StopButton || !Button->Rect.GetSize().Equals(StopButton->Rect.GetSize(), 1.)
			|| FMath::Abs(Button->Rect.Min.Y - StopButton->Rect.Min.Y) > 1.
			|| Button->Rect.Min.X <= StopButton->Rect.Max.X)
		{ Fail(TEXT("bayonet is outside the command grid")); return; }
		for (const FTWHudButton& Other : Buttons)
		{
			if (Other.Action != Bayonet && Other.Rect.Intersect(Button->Rect)) { Fail(TEXT("button overlaps another control")); return; }
		}
		if (Button->Rect.Min.X < 0 || Button->Rect.Min.Y < 0 || Button->Rect.Max.X > Canvas->ClipX || Button->Rect.Max.Y > Canvas->ClipY)
		{ Fail(TEXT("button outside viewport")); return; }
		Ivan = PC.GetSelection()[0];
		for (ATWUnit* Unit : GM.GetUnits())
		{
			if (IsValid(Unit) && Unit->RequiresBayonetOrder()) { Dummy = Unit; break; }
		}
		if (!Ivan.IsValid() || !Dummy.IsValid()) { Fail(TEXT("exercise actors not found")); return; }
		Initial = Ivan->GetActorLocation(); Target = Dummy->GetActorLocation();
		InitialHP = Dummy->GetHealth01(); Ammo = Ivan->GetAmmo();
		if (FVector::Dist2D(Initial, Target) < 500.) { Fail(TEXT("exercise starts too close")); return; }
		Dummy->TakeHit(1000.f, Ivan.Get()); Dummy->TakeHit(1000.f, Ivan.Get(), true);
		if (!Dummy.IsValid() || Dummy->GetHealth01() != InitialHP) { Fail(TEXT("bullet or explosion completed bayonet exercise")); return; }
		Capture(TEXT("01_command"));
		if (!HandleClick(Button->Rect.GetCenter(), false, &PC) || PC.GetTargetMode() != ATWPlayerController::ETargetMode::Bayonet)
		{ Fail(TEXT("real HUD button did not arm targeting")); return; }
		Step = EStep::Target;
		break;
	}
	case EStep::Target:
	{
		if (FScreenshotRequest::IsScreenshotRequested()) { return; }
		FVector2D Screen;
		if (!PC.ProjectWorldLocationToScreen(Target + FVector(0, 0, 85), Screen) || Screen.X < 0 || Screen.X >= Canvas->ClipX ||
			Screen.Y < 0 || Screen.Y >= Canvas->ClipY || IsOverUI(Screen) || PC.BayonetTargetAt(Screen) != Dummy.Get()) { return; }
		if (!PC.IssueBayonetAt(Screen) || PC.GetTargetMode() != ATWPlayerController::ETargetMode::None)
		{ Fail(TEXT("world click did not issue the armed order")); return; }
		UE_LOG(LogTemp, Display, TEXT("TWBayonetTest order distance=%.1f reach=%.1f"), FVector::Dist2D(Initial, Target), Ivan->GetBayonetReach());
		Step = EStep::Approach;
		break;
	}
	case EStep::Approach:
	{
		const ATWUnit* Unit = Ivan.Get();
		if (!Unit) { Fail(TEXT("Ivan was destroyed before contact")); return; }
		const float Gap = FVector::Dist2D(Unit->GetActorLocation(), Target);
		if (Unit->GetAmmo() != Ammo) { Fail(TEXT("fired instead of closing")); return; }
		if (Gap > Unit->GetBayonetReach() + 1.f && (Unit->IsOrderedBayonetSwing() || !Dummy.IsValid() || Dummy->GetHealth01() != InitialHP))
		{ Fail(TEXT("strike or damage outside contact")); return; }
		if (!bWalked && Gap > Unit->GetBayonetReach() + 100.f && FVector::Dist2D(Initial, Unit->GetActorLocation()) > 140.f && Unit->IsMovingNow())
		{ bWalked = true; Capture(TEXT("02_approach")); }
		if (!bSwung && Unit->IsOrderedBayonetSwing() && Dummy.IsValid() && Dummy->GetHealth01() == InitialHP)
		{ bSwung = true; ContactGap = Gap; Capture(TEXT("03_swing")); }
		if (!Dummy.IsValid() || !Dummy->IsAlive())
		{
			if (!bWalked || !bSwung) { Fail(TEXT("missing observed approach or wind-up before impact")); return; }
			UE_LOG(LogTemp, Display, TEXT("TWBayonetTest contact swing=%.1f impact=%.1f reach=%.1f ammo=%d"), ContactGap, Gap, Unit->GetBayonetReach(), Ammo);
			Step = EStep::Result;
		}
		break;
	}
	case EStep::Result:
		if (!GM.GetStory().GetObjectives().ContainsByPredicate([](const FTWStoryObjective& O) { return O.Id == TEXT("engineering") && O.State == 0; })) { return; }
		UE_LOG(LogTemp, Display, TEXT("TWBayonetTest PASS exercise advanced to engineering after contact"));
		Step = EStep::Done;
		FPlatformMisc::RequestExitWithStatus(false, 0, TEXT("TWBayonetTest"));
		break;
	default: break;
	}
}
#endif
