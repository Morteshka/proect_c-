#include "TWHUD.h"

#if !UE_BUILD_SHIPPING
#include "TWCameraPawn.h"
#include "TWDigGrid.h"
#include "TWGameMode.h"
#include "TWPlayerController.h"
#include "TWUnit.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

namespace
{
struct FLoreWalk
{
	TWeakObjectPtr<ATWHUD> HUD;
	FString Mission;
	int32 Index = 0;
	int32 Only = INDEX_NONE;
	int32 Attempt = 0;
	int32 Failures = 0;
	enum { Walk, ShowProp, ShowPage, ClosePage, CheckClosed } Phase = Walk;
	float Next = 0.f;
	float LastMove = 0.f;
	FVector Origin = FVector::ZeroVector;
	FVector LastPos = FVector::ZeroVector;
	TArray<FVector> Tried;
	bool bOrdered = false;
	bool bFinished = false;
	int32 Visit = 0;
	TSet<FString> SeenObjectives;
};

struct FLoreVisit { int32 Index; const TCHAR* Objective; };
const TArray<FLoreVisit>& CampaignVisits(const FString& Mission)
{
	static const TMap<FString,TArray<FLoreVisit>> Plans = {
		{TEXT("ch1a"), {{0,TEXT("o1")},{1,TEXT("o1")},{2,TEXT("o5")}}},
		{TEXT("ch1b"), {{0,TEXT("o1")},{1,TEXT("o3")}}},
		{TEXT("ch2a"), {{0,TEXT("kit")},{1,TEXT("sprint")},{2,TEXT("sprint")}}},
		{TEXT("ch2b"), {{0,TEXT("bed")},{1,TEXT("bed")}}},
		{TEXT("ch3a"), {{0,TEXT("cup")},{1,TEXT("cup")},{2,TEXT("home")}}},
		{TEXT("ch3b"), {{3,TEXT("water")},{0,TEXT("water")},{4,TEXT("water")},{5,TEXT("linen")},{2,TEXT("wardbook")},{1,TEXT("wardbook")},{6,TEXT("return_cell")}}},
		{TEXT("ch3c"), {{0,TEXT("aid")},{1,TEXT("aid")},{3,TEXT("cloth")},{2,TEXT("escape")},{4,TEXT("passage")}}}
	};
	static const TArray<FLoreVisit> Empty;
	const auto* Visits = Plans.Find(Mission);
	return Visits ? *Visits : Empty;
}
FLoreWalk Route;

// Test the actual navigation graph and physical clearance at each possible reading position.
// A civilian route must not rely on the pathfinder's option to dig new tunnels.
bool ChooseReadingPosition(const ATWDigGrid& Grid, FVector From, FVector Prop, const TArray<FVector>& Tried, FVector& Best)
{
	double BestScore = TNumericLimits<double>::Max();
	const FIntPoint Start = Grid.WorldToCell(From);
	for (float Radius : {130.f, 205.f})
	{
		for (int32 I = 0; I < 12; ++I)
		{
			const float Angle = 2.f * PI * I / 12.f;
			const FVector Site(Prop.X + Radius * FMath::Cos(Angle), Prop.Y + Radius * FMath::Sin(Angle), From.Z);
			const FIntPoint Cell = Grid.WorldToCell(Site);
			if (!Grid.IsOpen(Cell) || !Grid.HasLineOfSightCells(Cell, Grid.WorldToCell(Prop)) ||
				!Grid.PropPushOut(Site, 28.f).IsNearlyZero() || !Grid.WallPushOut(Site, 32.f).IsNearlyZero() ||
				FVector::Dist2D(Site, From) < 55.f ||
				Tried.ContainsByPredicate([&](const FVector& Old) { return FVector::Dist2D(Old, Site) < 45.f; })) continue;
			TArray<FIntPoint> Path;
			if (Start != Cell && (!Grid.FindPath(Start, Cell, Path, &From, &Site) ||
				Path.ContainsByPredicate([&](const FIntPoint& Step) { return !Grid.IsOpen(Step); }))) continue;
			const double Score = Path.Num() * 225.0 + FVector::Dist2D(From, Site) * .1 + Radius * .05;
			if (Score < BestScore) { Best = Site; BestScore = Score; }
		}
	}
	return BestScore < TNumericLimits<double>::Max();
}
}

// The story and reading drivers share the real selection. Only one issues orders per frame.
bool TWCampaignReading(const FTWStoryDirector& Story)
{
	const auto& Visits = CampaignVisits(Story.GetId());
	if (Route.Mission != Story.GetId() || Route.bFinished || !Visits.IsValidIndex(Route.Visit)) return false;
	const FString Required = Visits[Route.Visit].Objective;
	return Route.SeenObjectives.Contains(Required) || Story.GetObjectives().ContainsByPredicate(
		[&](const FTWStoryObjective& Objective) { return Objective.Id == Required; });
}

void ATWHUD::TickLoreRoute(ATWGameMode& GM, ATWPlayerController& PC)
{
	static const bool bCampaign = FParse::Param(FCommandLine::Get(), TEXT("twcampaignwalk"));
	FTWStoryDirector& Story = GM.GetStory();
	if (Route.HUD.Get() != this)
	{
		Route = {};
		Route.HUD = this;
		FParse::Value(FCommandLine::Get(), TEXT("twloremission="), Route.Mission);
		FParse::Value(FCommandLine::Get(), TEXT("twloreonly="), Route.Only);
		Route.Index = FMath::Max(0, Route.Only);
		if (bCampaign) Route.Mission = Story.GetId();
	}
	if (bCampaign && Route.Mission.IsEmpty()) Route.Mission = Story.GetId();
	if (Route.bFinished) return;
	auto Finish = [&](bool bSuccess)
	{
		Route.bFinished = true;
		UE_LOG(LogTemp, Display, TEXT("TWLoreRoute end %s result=%s"), *Route.Mission, bSuccess ? TEXT("pass") : TEXT("fail"));
		if (!bCampaign || !bSuccess) FPlatformMisc::RequestExitWithStatus(false, bSuccess ? 0 : 1, TEXT("TWLoreRoute"));
	};
	if (!Story.GetId().IsEmpty() && Story.GetId() != Route.Mission) { Finish(false); return; }
	auto Button = [&](EAction Action, int32 Param = INDEX_NONE) -> const FTWHudButton*
	{
		return Buttons.FindByPredicate([&](const FTWHudButton& B) { return B.bEnabled && B.Action == Action && (Param < 0 || B.Param == Param); });
	};
	auto Click = [&](const FTWHudButton* B) { if (B) HandleClick(B->Rect.GetCenter(), false, &PC); };
	if (ButtonLayer == EInputLayer::Loading) { Click(Button(LoadingGo)); return; }
	if (Story.IsBriefingOpen()) { Click(Button(StoryGo)); return; }
	if (bCampaign)
	{
		for (const auto& Objective : Story.GetObjectives()) Route.SeenObjectives.Add(Objective.Id);
		if (!TWCampaignReading(Story)) return;
		Route.Index = CampaignVisits(Story.GetId())[Route.Visit].Index;
		if (Route.Phase == FLoreWalk::Walk && (Story.GetLine() || ButtonLayer == EInputLayer::Journal)) return;
	}
	else
	{
		if (Story.GetLine()) Story.SkipLine();
		if (Route.Phase == FLoreWalk::Walk && ButtonLayer == EInputLayer::Journal) { Click(Button(JournalClose)); return; }
	}
	const auto& Finds = Story.GetLore();
	if (Finds.IsEmpty()) return;
	if (!Finds.IsValidIndex(Route.Index)) { Finish(false); return; }
	const auto& Find = Finds[Route.Index];
	const float Now = GetWorld()->GetTimeSeconds();
	const FString Folder = FPaths::ProjectSavedDir() / TEXT("TWShots/Lore");
	const FString Stem = FString::Printf(TEXT("%s_%02d_"), *Route.Mission, Route.Index + 1);
	auto Shot = [&](const TCHAR* Suffix)
	{
		IFileManager::Get().MakeDirectory(*Folder, true);
		FScreenshotRequest::RequestScreenshot(Folder / (Stem + Suffix + TEXT(".png")), true, false);
	};
	auto Advance = [&](bool bPassed)
	{
		if (!bPassed) ++Route.Failures;
		const bool bLast = bCampaign ? ++Route.Visit >= CampaignVisits(Route.Mission).Num()
			: Route.Only >= 0 || Route.Index + 1 >= Finds.Num();
		if (bLast) { Finish(Route.Failures == 0); return; }
		++Route.Index;
		Route.bOrdered = false;
		Route.Attempt = 0;
		Route.Tried.Reset();
		Route.Phase = FLoreWalk::Walk;
		Route.Next = Now + .3f;
	};
	if (Now < Route.Next || FScreenshotRequest::IsScreenshotRequested()) return;
	const FString Key = Find.Entry.Id;
	if (Route.Phase == FLoreWalk::ShowPage)
	{
		if (ReadingLore != Route.Index || ButtonLayer != EInputLayer::Journal || PC.CanCommand() || !Button(JournalClose) ||
			!FTWStoryDirector::LoadJournal().ContainsByPredicate([&](const FTWJournalEntry& E)
			{ return E.Id == Key && E.Title == Find.Entry.Title && E.Text == Find.Entry.Text; }))
		{
			UE_LOG(LogTemp, Error, TEXT("TWLoreRoute failed modal/save %s"), *Key);
			Finish(false); return;
		}
		Shot(TEXT("page"));
		Route.Next = Now + .3f;
		Route.Phase = FLoreWalk::ClosePage;
		return;
	}
	if (Route.Phase == FLoreWalk::ClosePage)
	{
		Click(Button(JournalClose));
		Route.Phase = FLoreWalk::CheckClosed;
		return;
	}
	if (Route.Phase == FLoreWalk::CheckClosed)
	{
		if (ReadingLore != INDEX_NONE || ButtonLayer != EInputLayer::Base || !PC.CanCommand())
		{ UE_LOG(LogTemp, Error, TEXT("TWLoreRoute failed close %s"), *Key); Finish(false); return; }
		UE_LOG(LogTemp, Display, TEXT("TWLoreRoute verified %s title=%s"), *Key, *Find.Entry.Title);
		Advance(true);
		return;
	}
	// Leave every mission trigger and its navigation changes running. Wait for actual player control.
	if (!PC.CanCommand() || !Story.GetPointer().bOn)
	{
		Route.bOrdered = false;
		return;
	}
	const FString Name = Route.Mission.StartsWith(TEXT("ch3")) ? TEXT("Софья") : TEXT("Иван");
	ATWUnit* Reader = nullptr;
	for (ATWUnit* Unit : GM.GetUnits())
	{
		if (IsValid(Unit) && Unit->IsActive() && Unit->GetStoryName() == Name) { Reader = Unit; break; }
	}
	if (!Reader) return;
	if (PC.GetSelection().IsEmpty() || PC.GetSelection()[0].Get() != Reader) PC.SelectOnly(Reader);
	const FVector Here = Reader->GetActorLocation();
	auto* Camera = Cast<ATWCameraPawn>(PC.GetPawn());
	if (Camera) Camera->FocusOn(Here);
	const FTWHudButton* Read = Button(ReadLore, Route.Index);
	if (Route.Phase == FLoreWalk::ShowProp)
	{
		if (!Read) { Route.Phase = FLoreWalk::Walk; Route.bOrdered = false; return; }
		Click(Read);
		Route.Phase = FLoreWalk::ShowPage;
		Route.Next = Now + .25f;
		return;
	}
	if (Route.bOrdered && Read && FVector::Dist2D(Here, Route.Origin) > 30.f)
	{
		Reader->CommandStop();
		Shot(TEXT("object"));
		Route.Next = Now + .35f;
		Route.Phase = FLoreWalk::ShowProp;
		UE_LOG(LogTemp, Display, TEXT("TWLoreRoute reached %s distance=%.0f pos=%s pointer=%s"), *Key,
			FVector::Dist2D(Here, Find.Position), *Here.ToString(), *Story.GetPointer().Text);
		return;
	}
	if (Route.bOrdered && FVector::Dist2D(Here, Route.LastPos) > 20.f)
	{
		Route.LastPos = Here;
		Route.LastMove = Now;
	}
	if (Route.bOrdered && Now - Route.LastMove < 4.f) return;
	FVector Goal;
	if (++Route.Attempt > 6 || !ChooseReadingPosition(*GM.EnsureGrid(), Here, Find.Position, Route.Tried, Goal))
	{
		UE_LOG(LogTemp, Error, TEXT("TWLoreRoute unreachable %s here=%s prop=%s pointer=%s"), *Key,
			*Here.ToString(), *Find.Position.ToString(), *Story.GetPointer().Text);
		Shot(TEXT("blocked"));
		Advance(false);
		return;
	}
	if (!Route.bOrdered) Route.Origin = Here;
	Route.Tried.Add(Goal);
	Route.bOrdered = true;
	Route.LastMove = Now;
	Route.LastPos = Here;
	Reader->CommandMoveToSpot(Goal, FVector::ZeroVector);
	Reader->SetRunOrder(true);
	UE_LOG(LogTemp, Display, TEXT("TWLoreRoute order %s from=%s to=%s attempt=%d pointer=%s"), *Key,
		*Here.ToString(), *Goal.ToString(), Route.Attempt, *Story.GetPointer().Text);
}
#endif
