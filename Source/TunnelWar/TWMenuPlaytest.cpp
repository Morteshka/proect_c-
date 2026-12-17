#include "TWHUD.h"

#if !UE_BUILD_SHIPPING
#include "AssetCompilingManager.h"
#include "AudioDevice.h"
#include "IAssetCompilingManager.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "ProceduralMeshComponent.h"
#include "TWAnimInstance.h"
#include "TWBarks.h"
#include "TWDigGrid.h"
#include "TWTrainRoofPlaytest.h"
#include "TWGameMode.h"
#include "TWPlayerController.h"
#include "TWSettings.h"
#include "TWUnit.h"
#include "Engine/Canvas.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Sound/SoundSubmix.h"
#include "UnrealClient.h"

// Isolated -twmenutest runner. DrawHUD calls this after assembling the real buttons.
// The runner persists across travel; all waits use wall time, including paused frames.
void ATWHUD::TickMenuPlaytest(ATWGameMode& GM, ATWPlayerController& PC)
{
	enum class EStep { Home, Chapters, InspectChapters, World, InspectWorld, StartStory, FirstChapter,
		OpenPause, ShowPause, OpenSettings, ShowSettings, CloseSettings, Resume, Walk, NextChapter,
		Reading, FinishWriting, ShowWritten, Continue, Barracks, ThirdChapter, Dream, Exit, Done };
	static EStep Step = EStep::Home;
	static const double Started = FPlatformTime::Seconds();
	static double Ready = Started;
	static double PausedWorldTime = 0.;
	static bool bCapturedTravel = false;
	const double Now = FPlatformTime::Seconds();
	if (Step == EStep::Done) { return; }
	auto Fail = [&](const TCHAR* Why)
	{
		UE_LOG(LogTemp, Error, TEXT("TWMenuTest FAIL step=%d mission=%s layer=%d: %s"),
			int32(Step), *GM.GetStory().GetId(), int32(ButtonLayer), Why);
		Step = EStep::Done;
		FPlatformMisc::RequestExitWithStatus(false, 1, TEXT("TWMenuTest"));
	};
	if (Now - Started > 190.) { Fail(TEXT("timed out")); return; }
	if (Now < Ready) { return; }
	auto Next = [&](EStep NewStep, double Delay = 0.15) { Step = NewStep; Ready = Now + Delay; };
	auto FindButton = [&](int32 Id) -> const FTWHudButton*
	{
		return Buttons.FindByPredicate([&](const FTWHudButton& B) { return B.Action == Id && B.bEnabled; });
	};
	auto Click = [&](int32 Id) -> bool
	{
		const FTWHudButton* Button = FindButton(Id);
		if (!Button || !HandleClick(Button->Rect.GetCenter(), false, &PC))
		{
			Fail(TEXT("button missing or click not handled"));
			return false;
		}
		return true;
	};
	auto Capture = [&](const TCHAR* Name)
	{
		const FString Folder = FPaths::ProjectSavedDir() / TEXT("TWShots");
		IFileManager::Get().MakeDirectory(*Folder, true);
		FScreenshotRequest::RequestScreenshot(Folder / (FString(Name) + TEXT(".png")), true, false);
		UE_LOG(LogTemp, Display, TEXT("TWMenuTest shot %s step=%d mission=%s layer=%d"),
			Name, int32(Step), *GM.GetStory().GetId(), int32(ButtonLayer));
	};
	const FTWStoryDirector& Story = GM.GetStory();
	switch (Step)
	{
	case EStep::Home:
		if (!GM.IsMenuMode() || ButtonLayer != EInputLayer::Base || !FindButton(CampaignStart)) { return; }
		Capture(TEXT("menu_home")); Next(EStep::Chapters, .5); break;
	case EStep::Chapters:
		if (Click(MenuCampaign)) { Next(EStep::InspectChapters); } break;
	case EStep::InspectChapters:
		if (!PC.bShowCampaign || PC.bShowAbout) { Fail(TEXT("chapters did not open")); return; }
		if (!MenuChapters.IsSet() || MenuChapters->Num() != 4 || (*MenuChapters)[0].Id != TEXT("ch1a")
			|| (*MenuChapters)[1].Id != TEXT("ch2a") || (*MenuChapters)[2].Id != TEXT("ch3a")
			|| (*MenuChapters)[3].Id != TEXT("ch5a"))
		{
			Fail(TEXT("chapter selector does not contain the four chapter openings")); return;
		}
		Capture(TEXT("menu_chapters")); Next(EStep::World, .5); break;
	case EStep::World:
		if (Click(MenuAbout)) { Next(EStep::InspectWorld); } break;
	case EStep::InspectWorld:
		if (!PC.bShowAbout || PC.bShowCampaign) { Fail(TEXT("world tab did not replace chapters")); return; }
		Capture(TEXT("menu_world")); Next(EStep::StartStory, .5); break;
	case EStep::StartStory:
		if (Click(CampaignStart)) { Next(EStep::FirstChapter, 0.); } break;
	case EStep::FirstChapter:
		if (ButtonLayer == EInputLayer::Loading && !bCapturedTravel)
		{
			Capture(TEXT("menu_travel")); bCapturedTravel = true;
			return;
		}
		if (Story.GetId() != TEXT("ch1a") || !FindButton(StoryMenu) || Story.GetFade() > .15f) { return; }
		if ((Story.GetHudMask() & FTWStoryDirector::HudTop) != 0) { Fail(TEXT("expected hidden top HUD")); return; }
		Capture(TEXT("chapter_menu_button")); Next(EStep::OpenPause, .4); break;
	case EStep::OpenPause:
		if (Click(StoryMenu)) { Next(EStep::ShowPause); } break;
	case EStep::ShowPause:
		if (!PC.IsPaused() || !PC.IsPauseMenuOpen() || ButtonLayer != EInputLayer::Pause)
		{
			Fail(TEXT("story click did not pause the world")); return;
		}
		PausedWorldTime = GetWorld()->GetTimeSeconds();
		Capture(TEXT("chapter_pause")); Next(EStep::OpenSettings, .6); break;
	case EStep::OpenSettings:
		if (Click(SettingsToggle)) { Next(EStep::ShowSettings); } break;
	case EStep::ShowSettings:
		if (ButtonLayer != EInputLayer::Settings || !PC.IsPaused() || FindButton(PauseResume) || FindButton(StoryMenu)
			|| !BlocksWorldInput() || !FMath::IsNearlyEqual(PausedWorldTime, GetWorld()->GetTimeSeconds(), .01))
		{
			Fail(TEXT("settings did not isolate input and retain the world pause")); return;
		}
		Capture(TEXT("chapter_settings")); Next(EStep::CloseSettings, .45); break;
	case EStep::CloseSettings:
		if (Click(SettingsToggle)) { Next(EStep::Resume); } break;
	case EStep::Resume:
		if (ButtonLayer != EInputLayer::Pause || !PC.IsPaused()) { Fail(TEXT("did not return to pause")); return; }
		if (Click(PauseResume)) { Next(EStep::Walk); } break;
	case EStep::Walk:
		if (PC.IsPaused() || PC.IsPauseMenuOpen()) { Fail(TEXT("resume left world paused")); return; }
		if (ButtonLayer != EInputLayer::Base || !FindButton(StoryMenu) || GetWorld()->GetTimeSeconds() <= PausedWorldTime) { return; }
		Capture(TEXT("chapter_playing")); Next(EStep::NextChapter, .45); break;
	case EStep::NextChapter:
		PC.StartMission(TEXT("ch2a")); Next(EStep::Reading); break;
	case EStep::Reading:
		if (Story.GetId() != TEXT("ch2a") || !Story.IsHoldingForLoading() || !FindButton(LoadingGo) || LoadWriteClock < .65f) { return; }
		Capture(TEXT("notebook_writing")); Next(EStep::FinishWriting, .45); break;
	case EStep::FinishWriting:
	{
		const float Before = LoadWriteClock;
		if (!Click(LoadingGo)) { return; }
		if (!Story.IsHoldingForLoading() || LoadWriteClock <= Before)
		{
			Fail(TEXT("first click did not finish writing on the same page")); return;
		}
		Next(EStep::ShowWritten); break;
	}
	case EStep::ShowWritten:
		if (!GM.IsLoadingDone() || !FindButton(LoadingGo)) { return; }
		Capture(TEXT("notebook_ready")); Next(EStep::Continue, .55); break;
	case EStep::Continue:
		if (!Click(LoadingGo)) { return; }
		if (Story.IsHoldingForLoading()) { Fail(TEXT("second click left page open")); return; }
		Next(EStep::Barracks); break;
	case EStep::Barracks:
		if (Story.GetId() != TEXT("ch2a") || !GM.IsLoadingDone() || ButtonLayer == EInputLayer::Loading || Story.GetFade() > .1f || !FindButton(StoryMenu)) { return; }
		Capture(TEXT("chapter_two")); Next(EStep::ThirdChapter, .45); break;
	case EStep::ThirdChapter:
		PC.StartMission(TEXT("ch3a")); Next(EStep::Dream); break;
	case EStep::Dream:
		if (Story.GetId() != TEXT("ch3a") || ButtonLayer == EInputLayer::Loading || Story.GetFade() > .1f || !FindButton(StoryMenu)) { return; }
		if (!Tex(TEXT("T_UI_Chapter_ch3a"))) { Fail(TEXT("missing dream loading illustration")); return; }
		Capture(TEXT("chapter_three")); Next(EStep::Exit, .45); break;
	case EStep::Exit:
		UE_LOG(LogTemp, Display, TEXT("TWMenuTest PASS home, tabs, start, story pause, modal settings, resume, two notebook clicks, chapters two and three"));
		Step = EStep::Done;
		FPlatformMisc::RequestExitWithStatus(false, 0, TEXT("TWMenuTest"));
		break;
	default: break;
	}
}

namespace
{
struct FTrainMotionSamples
{
	FVector Origin = FVector::ZeroVector, Previous = FVector::ZeroVector;
	int32 Samples = 0;
	double Distance = 0.;
	void Observe(const FVector& Position)
	{
		if (!Samples) { Origin = Previous = Position; Samples = 1; return; }
		if (FVector::Dist2D(Position, Previous) < 6.) return;
		Previous = Position;
		Distance = FMath::Max(Distance, FVector::Dist2D(Position, Origin));
		++Samples;
	}
};

bool CoachPointInView(const ATWPlayerController& PC, const USceneComponent& Car, const FVector& Point);

struct FChapterFiveOpening
{
	int32 LoadingFrames=0, PeakPreparing=0, VisibleFrames=0, VisibleBusyFrames=0, UnstagedFrames=0, EstablishingFrames=0;
	bool bFirstWorld=false, bFirstControl=false, bDone=false;
	bool bBriefingClicked=false, bMotionAfterBriefing=false, bPrematureMotion=false;
	bool bControlSampled=false, bControlActorsClear=false;
	TOptional<FVector> WaitingDoor;
	double FirstControlSeconds=-1.;

	void Observe(const ATWGameMode& GM, const ATWPlayerController& PC, float LoadAlpha, bool bGameplayLayer,
		bool bControl, ATWDigGrid* Grid, bool bBottomHudDrawn, double WorldSeconds, TFunctionRef<bool(const FString&)> Capture)
	{
		if (bDone) return;
		const FTWStoryDirector& Story=GM.GetStory();
		const bool bStaged=Story.HasStoryFlag(TEXT("opening_shot_ready"));
		if (bStaged && Grid)
		{
			FVector Door;
			if (Grid->GetStoryTrainDoor(FIntPoint(12,4),Door))
			{
				if (!WaitingDoor.IsSet()) WaitingDoor=Door;
				const double Travel=FVector::Dist2D(Door,WaitingDoor.GetValue());
				if (!bBriefingClicked && Travel>3.) bPrematureMotion=true;
				if (bBriefingClicked && Travel>8. && Story.HasStoryFlag(TEXT("coach_arrival_started"))) bMotionAfterBriefing=true;
			}
		}
		int32 Pending=0;
		FString Categories;
		// This is the source of the editor's viewport "Preparing ... (N)" messages.
		// Async package/DDC reads can continue independently of these counters.
		for (const IAssetCompilingManager* Manager : FAssetCompilingManager::Get().GetRegisteredManagers())
		{
			const int32 N=Manager->GetNumRemainingAssets();
			if (N>0) { Pending+=N; Categories+=FString::Printf(TEXT(" %s=%d"),*Manager->GetAssetTypeName().ToString(),N); }
		}
		if (LoadAlpha >= 1.f || PC.IsTravelPending())
		{
			++LoadingFrames;
			PeakPreparing=FMath::Max(PeakPreparing,Pending);
			if (LoadingFrames==1 || (LoadingFrames==8 && LoadAlpha>=1.f))
				Capture(LoadingFrames==1 ? TEXT("opening_01_loading") : TEXT("opening_02_loading"));
			return;
		}
		++VisibleFrames;
		const bool bBusy=Pending>0 || GM.IsShaderBusy() || !GM.IsLoadingDone();
		if (bBusy)
		{
			++VisibleBusyFrames;
			if (VisibleBusyFrames==1)
				UE_LOG(LogTemp,Warning,TEXT("TWOpening exposed pending=%d categories=%s shaders=%d prepared=%d load_alpha=%.2f stream_progress=%.3f"),
					Pending,*Categories,GM.IsShaderBusy(),GM.IsLoadingDone(),LoadAlpha,GM.GetPreloadProgress());
			Capture(TEXT("opening_exposed_pending"));
		}
		if (!bGameplayLayer || LoadAlpha>0.f) return;
		if (!bBriefingClicked)
		{
			++EstablishingFrames;
			FVector Camera;
			FRotator View;
			PC.GetPlayerViewPoint(Camera,View);
			const FVector Focus=Grid ? Grid->CellToWorld(FIntPoint(19,4)) : FVector::ZeroVector;
			FVector2D Screen=FVector2D::ZeroVector;
			int32 W=0, H=0;
			PC.GetViewportSize(W,H);
			const bool bProjected=W>0 && H>0 && PC.ProjectWorldLocationToScreen(Focus,Screen);
			const bool bFramed=bProjected && FMath::Abs(Screen.X/W-.5)<.15 && FMath::Abs(Screen.Y/H-.5)<.15
				&& FMath::Abs(FMath::FindDeltaAngleDegrees(View.Yaw,-71.))<3. && FMath::Abs(View.Pitch+39.)<3.
				&& FMath::Abs(FVector::Dist(Camera,Focus)-2500.)<180.;
			if (!bStaged || !Story.IsCinema() || Story.GetHudMask()!=0 || bBottomHudDrawn || !bFramed) ++UnstagedFrames;
			if (EstablishingFrames==1 || (!bFramed && UnstagedFrames==1))
				UE_LOG(LogTemp,Display,TEXT("TWOpening first camera staged=%d cinema=%d hud_mask=%u bottom=%d yaw=%.1f pitch=%.1f distance=%.0f focus_px=%s viewport=%dx%d"),
					bStaged,Story.IsCinema(),Story.GetHudMask(),bBottomHudDrawn,View.Yaw,View.Pitch,FVector::Dist(Camera,Focus),*Screen.ToString(),W,H);
		}
		if (!bFirstWorld) bFirstWorld=Capture(TEXT("opening_03_world"));
		if (bControl && !bFirstControl)
		{
			if (!bControlSampled)
			{
				bControlSampled=true;
				const USceneComponent* Car=Story.GetPointer().Coach.Get();
				int32 Width=0, Height=0, Visible=0;
				PC.GetViewportSize(Width,Height);
				for (const TCHAR* Tag : {TEXT("ivan"),TEXT("vitya")})
				{
					const ATWUnit* Unit=Story.FindTaggedUnit(Tag);
					const auto* Mesh=Unit ? Unit->FindComponentByClass<USkeletalMeshComponent>() : nullptr;
					if (!Car || !Mesh || !Mesh->IsVisible() || Unit->IsHidden() || !Unit->IsRidingStoryTrain(Car) ||
						Mesh->GetBoneIndex(TEXT("head"))==INDEX_NONE || Mesh->GetBoneIndex(TEXT("spine"))==INDEX_NONE) continue;
					const FVector Head=Mesh->GetBoneLocation(TEXT("head")), Chest=Mesh->GetBoneLocation(TEXT("spine"));
					FVector2D Screen;
					if (PC.ProjectWorldLocationToScreen(Head,Screen) && Screen.X>=16 && Screen.X<Width-16 &&
						Screen.Y>=16 && Screen.Y<Height-16 && CoachPointInView(PC,*Car,Head) && CoachPointInView(PC,*Car,Chest)) ++Visible;
				}
				bControlActorsClear=Visible==2;
				UE_LOG(LogTemp,Display,TEXT("TWOpening first control coach occupants visible Ivan/Vitya=%d/2"),Visible);
			}
			bFirstControl=Capture(TEXT("opening_04_control"));
			if (bFirstControl) FirstControlSeconds=WorldSeconds;
		}
		if (bFirstControl && WorldSeconds-FirstControlSeconds>=1.)
		{
			bDone=true;
			UE_LOG(LogTemp,Display,TEXT("TWOpening readiness peak_queued=%d loading_frames=%d visible_frames=%d exposed_pending_frames=%d unstaged_frames=%d"),
				PeakPreparing,LoadingFrames,VisibleFrames,VisibleBusyFrames,UnstagedFrames);
		}
	}
};

struct FPumpNameSamples
{
	TMap<FString, float> PriorTimeLeft;
	FString FirstCaption;
	bool bEventShot = false, bCaptionShot = false, bReported = false;
	bool bRecordingAttempted = false;
	TWeakObjectPtr<USoundSubmix> RecordedOutput;
	double RecordingStart = 0., CaptureAfter = 0., RecordUntil = 0.;

	void Observe(ATWGameMode& GM, const ATWPlayerController& PC, bool bDefense, bool bFinished,
		const FString& Folder, TFunctionRef<bool(const FString&)> Capture)
	{
		if (bReported) return;
		if (!bRecordingAttempted)
		{
			bRecordingAttempted = true;
			const FAudioDeviceHandle Device = GM.GetWorld()->GetAudioDevice();
			if (Device.IsValid())
			{
				RecordedOutput = &Device->GetMainSubmixObject();
				RecordingStart = FPlatformTime::Seconds();
				RecordedOutput->StartRecordingOutput(&GM, 60.f);
				UE_LOG(LogTemp, Display, TEXT("TWPumpNames MIX_BEGIN world=%.3f"), GM.GetWorld()->GetTimeSeconds());
			}
			else UE_LOG(LogTemp, Warning, TEXT("TWPumpNames MIX_UNAVAILABLE no audio device"));
		}
		static const TSet<FString> NamedLines = []()
		{
			TSet<FString> Texts;
			for (const FTWNamedLine& Line : GTWNamedLines)
				for (int32 Side = 0; Side < UE_ARRAY_COUNT(GTWNameNom); ++Side)
					for (int32 Name = 0; Name < GTWNameCount; ++Name)
						Texts.Add(FString(Line.Format).Replace(TEXT("%s"), Line.bAcc ? GTWNameAcc[Side][Name] : GTWNameNom[Side][Name]));
			return Texts;
		}();
		const double Now = FPlatformTime::Seconds();
		TMap<FString, float> Current;
		for (const FTWSubtitle& Sub : GM.GetBarks().GetSubtitles())
		{
			if (!NamedLines.Contains(Sub.Text)) continue;
			const FString Id = Sub.Speaker + TEXT(" | ") + Sub.Text;
			Current.Add(Id, Sub.TimeLeft);
			// A line already on screen before entering the defense belongs to the preceding fight.
			const float* Earlier = PriorTimeLeft.Find(Id);
			if (bDefense && !bFinished && FirstCaption.IsEmpty() && (!Earlier || Sub.TimeLeft > *Earlier + .1f))
			{
				FirstCaption = Id;
				// A GPU screenshot readback on the first frame can delay the mixer's start.
				CaptureAfter = Now + .35;
				// The last casualty can trigger a line just as the objective changes.
				RecordUntil = Now + Sub.TimeLeft + .25;
				UE_LOG(LogTemp, Display, TEXT("TWPumpNames CAPTION mission=ch5a objective=s56 world=%.3f mix_wall_s=%.3f frame=%llu speaker='%s' text='%s'"),
					GM.GetWorld()->GetTimeSeconds(), RecordedOutput.IsValid() ? FPlatformTime::Seconds() - RecordingStart : -1.,
					uint64(GFrameCounter), *Sub.Speaker, *Sub.Text);
			}
			if (FirstCaption.IsEmpty() || Id != FirstCaption || Now < CaptureAfter) continue;
			const auto& Story = GM.GetStory();
			if (!bCaptionShot && TWSettings::Subtitles() && !Story.IsCinema() && !Story.GetLine()
				&& !(Story.GetHintTime() > 0.f && !Story.GetHint().IsEmpty()) && PC.GetNoticeTime() <= 0.f)
			{
				bCaptionShot = Capture(TEXT("pump_named_caption"));
				bEventShot |= bCaptionShot;
			}
			else if (!bEventShot) bEventShot = Capture(TEXT("pump_named_event"));
		}
		PriorTimeLeft = MoveTemp(Current);
		if (bFinished && Now >= RecordUntil)
		{
			bReported = true;
			if (RecordedOutput.IsValid())
			{
				RecordedOutput->StopRecordingOutput(&GM, EAudioRecordingExportType::WavFile, TEXT("pump_named_mix"), Folder);
				UE_LOG(LogTemp, Display, TEXT("TWPumpNames MIX_EXPORT wall_s=%.3f file=%s"),
					FPlatformTime::Seconds() - RecordingStart, *(Folder / TEXT("pump_named_mix.wav")));
			}
			UE_LOG(LogTemp, Display, TEXT("TWPumpNames %s mission=ch5a objective=s56 event_picture=%d caption_picture=%d"),
				FirstCaption.IsEmpty() ? TEXT("NOT_OBSERVED") : TEXT("CAPTION_OBSERVED"), bEventShot, bCaptionShot);
		}
	}
};

struct FPumpRouteSamples
{
	int32 CoverOrders=0;
	double StartGap=0., Closest=TNumericLimits<double>::Max();
	bool bReached=false, bObservedRelease=false, bFinished=false;
	double DefenseStart=0., ClearedAt=-1.;
	TArray<TWeakObjectPtr<ATWUnit>> Soldiers, Ghouls;
	FVector CoverPos=FVector::ZeroVector;
	TSet<FIntPoint> OrderedCells;

	void Observe(const FTWStoryDirector& Story, TFunctionRef<bool(const FString&)> Capture)
	{
		if (!CoverOrders || bFinished) return;
		const auto* Ivan=Story.FindTaggedUnit(TEXT("ivan"));
		if (!Ivan) return;
		const double D=FVector::Dist2D(Ivan->GetActorLocation(),CoverPos);
		Closest=FMath::Min(Closest,D);
		if (!bReached && Story.HasStoryFlag(TEXT("defense")))
		{
			bReached=Closest<=140. && StartGap-Closest>=100. && !Story.GetPointer().bOn;
			UE_LOG(LogTemp,Display,TEXT("TWPump defense entered=%d gap_cm=%.1f closest_cm=%.1f start_cm=%.1f pointer=%d orders=%d"),
				bReached,D,Closest,StartGap,Story.GetPointer().bOn,CoverOrders);
			if (bReached)
			{
				DefenseStart=Ivan->GetWorld()->GetTimeSeconds();
				Capture(TEXT("pump_02_arrival"));
			}
		}
		if (!bReached) return;
		if (Soldiers.Num()<2) Story.GetPlaytestTaggedActors(TEXT("decree"),Soldiers);
		if (Ghouls.Num()<2) Story.GetPlaytestTaggedActors(TEXT("infected"),Ghouls);
		if (Ghouls.Num() && !Story.GetPointer().bOn) Capture(TEXT("pump_03_hold"));
		int32 Active=0, Downed=0;
		auto Count = [&](const TArray<TWeakObjectPtr<ATWUnit>>& Wave)
		{
			for (const TWeakObjectPtr<ATWUnit>& Member : Wave)
				if (const auto* Unit=Member.Get())
				{
					if (Unit->IsActive()) ++Active;
					if (Unit->IsAlive() && Unit->IsDowned()) ++Downed;
				}
		};
		Count(Soldiers);
		Count(Ghouls);
		const double Now=Ivan->GetWorld()->GetTimeSeconds();
		const bool bCleared=Soldiers.Num()==2 && Ghouls.Num()==2 && Active==0;
		if (!bCleared) ClearedAt=-1.;
		else if (ClearedAt<0.)
		{
			ClearedAt=Now;
			UE_LOG(LogTemp,Display,TEXT("TWPump resistance ended world=%.3f soldiers=%d ghouls=%d active=%d living_downed=%d battle_s=%.2f"),
				Now,Soldiers.Num(),Ghouls.Num(),Active,Downed,Now-DefenseStart);
		}
		if (!bObservedRelease && Story.HasStoryFlag(TEXT("pump")) && Story.GetPointer().bOn)
		{
			bObservedRelease=true;
			const double ReleaseDelay=bCleared ? Now-ClearedAt : -1.;
			bFinished=bCleared && ReleaseDelay<=2.;
			UE_LOG(LogTemp,Display,TEXT("TWPump hold completed cover_orders=%d closest_cm=%.1f resistance_cleared=%d active=%d living_downed=%d release_delay_s=%.2f"),
				CoverOrders,Closest,bCleared,Active,Downed,ReleaseDelay);
			if (bCleared && Downed>0) Capture(TEXT("pump_04_wounded_remain"));
		}
	}
};

UProceduralMeshComponent* TrainMeshByTag(ATWDigGrid& Grid, FName Tag)
{
	for (UActorComponent* Part : Grid.GetComponentsByTag(UProceduralMeshComponent::StaticClass(),Tag))
		if (auto* Mesh = Cast<UProceduralMeshComponent>(Part)) return Mesh;
	return nullptr;
}

// The train and platform use rendered procedural sections with collision disabled.
bool TrainMeshBlocks(UProceduralMeshComponent& Mesh, const FVector& Camera, const FVector& Target)
{
	if (!Mesh.IsVisible()) return false;
	const FTransform Transform = Mesh.GetComponentTransform();
	const FVector From = Transform.InverseTransformPosition(Camera);
	const FVector To = Transform.InverseTransformPosition(Target);
	for (int32 S=0; S<Mesh.GetNumSections(); ++S)
	{
		const FProcMeshSection* Section = Mesh.GetProcMeshSection(S);
		if (!Section || !Section->bSectionVisible || !FMath::LineBoxIntersection(Section->SectionLocalBox,From,To,To-From)) continue;
		const auto& Indices = Section->ProcIndexBuffer;
		const auto& Vertices = Section->ProcVertexBuffer;
		for (int32 I=0; I+2<Indices.Num(); I+=3)
		{
			FVector Hit, Normal;
			if (FMath::SegmentTriangleIntersection(From,To,FVector(Vertices[Indices[I]].Position),
				FVector(Vertices[Indices[I+1]].Position),FVector(Vertices[Indices[I+2]].Position),Hit,Normal)) return true;
		}
	}
	return false;
}

// Sample the rendered underside of each doorway; the story train has no collision mesh.
FString CheckTrainDoorClear(ATWDigGrid& Grid, const FIntPoint& Berth, int32 DoorIndex)
{
	FVector Sill;
	const USceneComponent* Car = Grid.GetStoryTrainBody(Berth);
	if (!Car || !Grid.GetStoryTrainDoor(Berth,Sill,DoorIndex)) return TEXT("missing train doorway");
	TArray<USceneComponent*> Parts;
	Car->GetChildrenComponents(true,Parts);
	for (float Outward : {15.f,36.f,64.f})
	{
		const FVector Top = Sill + Car->GetRightVector()*Outward - FVector(0,0,6);
		for (USceneComponent* Part : Parts)
		{
			auto* Mesh = Cast<UProceduralMeshComponent>(Part);
			if (Mesh && TrainMeshBlocks(*Mesh,Top,Top-FVector(0,0,94)))
				return FString::Printf(TEXT("step below train door %d at %.0f cm outside the sill"),DoorIndex,Outward);
		}
	}
	UE_LOG(LogTemp,Display,TEXT("TWTrainTest unobstructed drop below sill berth=%s door=%d"),*Berth.ToString(),DoorIndex);
	return {};
}

struct FAssistedBoardingSamples
{
	float NextSample = 0.f;
	int32 ContactFrames = 0, ClearFrames = 0, LiftFrames = 0, ObscuredFrames = 0, LostGrips = 0;
	double LowestContact = TNumericLimits<double>::Max(), HighestContact = -TNumericLimits<double>::Max();
	bool bApproach = false, bLift = false, bThreshold = false, bBlockCaptured = false;

	void Observe(const FTWStoryDirector& Story, ATWDigGrid& Grid, const FIntPoint& Berth, const ATWUnit& Ivan,
		const ATWPlayerController& PC, TFunctionRef<bool(FVector)> InView, TFunctionRef<bool(const FString&)> Capture)
	{
		if (!Ivan.IsStoryPullActive()) return;
		const float T = Ivan.GetStoryPullTime();
		const bool bRising = T >= .86f && T <= 1.83f;
		if (!bRising && T < NextSample) return;
		NextSample = T+.065f;
		if (bRising) ++LiftFrames;
		const ATWUnit* Sofia = Story.FindTaggedUnit(TEXT("sofia"));
		const ATWUnit* Roma = Story.FindTaggedUnit(TEXT("roma"));
		if (!Sofia || !Roma || Ivan.IsHidden() || Sofia->IsHidden() || Roma->IsHidden())
		{
			if (bRising) { ++LostGrips; ++ObscuredFrames; }
			return;
		}
		const auto* IBody = Ivan.FindComponentByClass<USkeletalMeshComponent>();
		const auto* SBody = Sofia->FindComponentByClass<USkeletalMeshComponent>();
		const auto* RBody = Roma->FindComponentByClass<USkeletalMeshComponent>();
		static const FName Left(TEXT("hand_l")), Right(TEXT("hand_r")), Head(TEXT("head"));
		if (!IBody || !SBody || !RBody || IBody->GetBoneIndex(Left)==INDEX_NONE || IBody->GetBoneIndex(Right)==INDEX_NONE
			|| SBody->GetBoneIndex(Left)==INDEX_NONE || RBody->GetBoneIndex(Right)==INDEX_NONE
			|| SBody->GetBoneIndex(Head)==INDEX_NONE || RBody->GetBoneIndex(Head)==INDEX_NONE)
		{
			if (bRising) { ++LostGrips; ++ObscuredFrames; }
			return;
		}
		const FVector IL = IBody->GetBoneLocation(Left), IR = IBody->GetBoneLocation(Right);
		const FVector SL = SBody->GetBoneLocation(Left), RR = RBody->GetBoneLocation(Right);
		const double SG = FVector::Dist(IL,SL), RG = FVector::Dist(IR,RR);
		const bool bHands = InView(IL) && InView(IR) && InView(SL) && InView(RR);
		const FVector SF = SBody->GetBoneLocation(Head) + Sofia->GetActorForwardVector()*9. + FVector(0,0,9);
		const FVector RF = RBody->GetBoneLocation(Head) + Roma->GetActorForwardVector()*9. + FVector(0,0,9);
		FVector Camera;
		FRotator CameraRotation;
		PC.GetPlayerViewPoint(Camera, CameraRotation);
		bool bSofiaClear = InView(SF), bRomaClear = InView(RF);
		const UProceduralMeshComponent* SofiaBlock = nullptr;
		const UProceduralMeshComponent* RomaBlock = nullptr;
		TArray<USceneComponent*> Parts;
		if (const auto* Car = Grid.GetStoryTrainBody(Berth)) Car->GetChildrenComponents(true,Parts);
		Parts.Add(TrainMeshByTag(Grid,TEXT("StoryChainPlatformPost")));
		Parts.Add(TrainMeshByTag(Grid,TEXT("StoryHangingChain")));
		for (USceneComponent* Part : Parts)
		{
			if (auto* Mesh = Cast<UProceduralMeshComponent>(Part))
			{
				if (bSofiaClear && TrainMeshBlocks(*Mesh,Camera,SF)) { bSofiaClear=false; SofiaBlock=Mesh; }
				if (bRomaClear && TrainMeshBlocks(*Mesh,Camera,RF)) { bRomaClear=false; RomaBlock=Mesh; }
			}
		}
		const double Z = Ivan.GetActorLocation().Z;
		const bool bContact = bHands && SG<=8. && RG<=8.;
		if (bRising)
		{
			if (!bContact) ++LostGrips;
			if (!bSofiaClear || !bRomaClear)
			{
				++ObscuredFrames;
				if (!bBlockCaptured) bBlockCaptured=Capture(TEXT("train_help_obstruction"));
				auto Describe = [](const UProceduralMeshComponent* Mesh)
				{
					if (!Mesh) return FString(TEXT("none"));
					FString Id = Mesh->GetPathName();
					for (FName Tag : Mesh->ComponentTags) Id += TEXT(" ") + Tag.ToString();
					return Id;
				};
				UE_LOG(LogTemp,Display,TEXT("TWTrainTest assistant face obstructed at %.2f sofia=%s roma=%s"),T,*Describe(SofiaBlock),*Describe(RomaBlock));
			}
		}
		if (T>=.48f && T<=2.05f && bContact)
		{
			++ContactFrames;
			LowestContact=FMath::Min(LowestContact,Z);
			HighestContact=FMath::Max(HighestContact,Z);
			if (bSofiaClear && bRomaClear) ++ClearFrames;
		}
		UE_LOG(LogTemp,Display,TEXT("TWTrainTest assist t=%.2f z=%.1f sofia_left_cm=%.2f roma_right_cm=%.2f hands_in_frame=%d face_rays_clear=%d,%d"),
			T,Z,SG,RG,bHands,bSofiaClear,bRomaClear);
		if (T<.48f && bHands && !bApproach) bApproach = Capture(TEXT("train_help_01_reaching"));
		if (T>=1.05f && T<1.78f && bContact && bSofiaClear && bRomaClear && !bLift) bLift = Capture(TEXT("train_help_02_lifting"));
		if (T>=1.83f && T<=2.05f && bContact && bSofiaClear && bRomaClear && !bThreshold) bThreshold = Capture(TEXT("train_help_03_threshold"));
	}

	FString Verify() const
	{
		const double Rise = ContactFrames ? HighestContact-LowestContact : 0.;
		if (ContactFrames<5 || ClearFrames<5 || LiftFrames<5 || ObscuredFrames || LostGrips
			|| LowestContact>2. || Rise<85. || !bApproach || !bLift || !bThreshold)
			return FString::Printf(TEXT("assisted boarding incomplete: simultaneous=%d clear=%d lift_frames=%d blocked=%d lost=%d rise_cm=%.1f pictures=%d,%d,%d"),
				ContactFrames, ClearFrames, LiftFrames, ObscuredFrames, LostGrips, Rise, bApproach,bLift,bThreshold);
		UE_LOG(LogTemp,Display,TEXT("TWTrainTest assisted boarding simultaneous=%d clear=%d lift_frames=%d blocked=%d lost=%d rise_cm=%.1f"),
			ContactFrames,ClearFrames,LiftFrames,ObscuredFrames,LostGrips,Rise);
		return {};
	}
};

// All positions here are centimetres in the actual carriage, independent of track travel.
FString PassengerLocation(const FTWStoryDirector& Story, const USceneComponent& Car, const TCHAR* Tag, FVector& Local)
{
	const ATWUnit* Unit = Story.FindTaggedUnit(Tag);
	if (!Unit || !Unit->GetRootComponent() || Unit->GetRootComponent()->GetAttachParent()!=&Car || !Unit->IsRidingStoryTrain(&Car))
		return FString::Printf(TEXT("passenger %s is not attached to the coach"),Tag);
	Local = Car.GetComponentTransform().InverseTransformPositionNoScale(Unit->GetActorLocation());
	if (Local.ContainsNaN() || FMath::Abs(Local.X)>383. || FMath::Abs(Local.Y)>106. || FMath::Abs(Local.Z-90.09)>8.)
		return FString::Printf(TEXT("passenger %s outside coach at %s"),Tag,*Local.ToCompactString());
	return {};
}

bool CoachPointInView(const ATWPlayerController& PC, const USceneComponent& Car, const FVector& Point)
{
	FVector Eye;
	FRotator View;
	PC.GetPlayerViewPoint(Eye,View);
	TArray<USceneComponent*> Parts;
	Car.GetChildrenComponents(true,Parts);
	for (USceneComponent* Part : Parts)
	{
		auto* Mesh = Cast<UProceduralMeshComponent>(Part);
		if (Mesh && !Mesh->bHiddenInGame && TrainMeshBlocks(*Mesh,Eye,Point)) return false;
	}
	return true;
}

struct FCoachInteriorSamples
{
	TWeakObjectPtr<const USceneComponent> Body;
	TWeakObjectPtr<const ATWUnit> Leads[3];
	FVector Previous[3];
	double LastTime = -1.;
	int32 ContinuityFrames = 0, PeakVisible = 0;
	FTrainMotionSamples BagWalk, SeatWalk;
	bool bSaloon = false, bBag = false, bSitCapture = false, bSeated = false, bSeatedPose = false;

	FString CheckSeatedPose(const ATWPlayerController& PC, const USceneComponent& Car, TFunctionRef<bool(FVector)> InView)
	{
		const ATWUnit* Ivan=Leads[0].Get();
		const auto* Mesh=Ivan ? Ivan->FindComponentByClass<USkeletalMeshComponent>() : nullptr;
		if (!Ivan || !Ivan->IsStorySeated() || !Mesh) return TEXT("missing seated Ivan after sitting clip");
		for (const TCHAR* Name : {TEXT("head"),TEXT("pelvis"),TEXT("spine"),TEXT("thigh_l"),TEXT("calf_l"),
			TEXT("foot_l"),TEXT("thigh_r"),TEXT("calf_r"),TEXT("foot_r")})
			if (Mesh->GetBoneIndex(Name)==INDEX_NONE) return FString::Printf(TEXT("seated Ivan missing bone %s"),Name);
		auto Angle=[&](FName Thigh,FName Knee,FName Foot)
		{
			const FVector Joint=Mesh->GetBoneLocation(Knee);
			const FVector Upper=(Mesh->GetBoneLocation(Thigh)-Joint).GetSafeNormal();
			const FVector Lower=(Mesh->GetBoneLocation(Foot)-Joint).GetSafeNormal();
			return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(Upper,Lower),-1.,1.)));
		};
		const double LeftAngle=Angle(TEXT("thigh_l"),TEXT("calf_l"),TEXT("foot_l"));
		const double RightAngle=Angle(TEXT("thigh_r"),TEXT("calf_r"),TEXT("foot_r"));
		const FVector Head=Mesh->GetBoneLocation(TEXT("head")), Chest=Mesh->GetBoneLocation(TEXT("spine"));
		const double Floor=Ivan->GetActorLocation().Z;
		const double H=Head.Z-Floor, P=Mesh->GetBoneLocation(TEXT("pelvis")).Z-Floor;
		const double LF=Mesh->GetBoneLocation(TEXT("foot_l")).Z-Floor, RF=Mesh->GetBoneLocation(TEXT("foot_r")).Z-Floor;
		const bool bClear=InView(Head) && InView(Chest) && CoachPointInView(PC,Car,Head) && CoachPointInView(PC,Car,Chest);
		const FString Evidence=FString::Printf(TEXT("pelvis=%.1f head=%.1f feet=%.1f/%.1f knee_deg=%.1f/%.1f head_chest_clear=%d"),P,H,LF,RF,LeftAngle,RightAngle,bClear);
		UE_LOG(LogTemp,Display,TEXT("TWCoachTest settled seat %s"),*Evidence);
		if (!bClear || !FMath::IsWithinInclusive(P,44.,74.) || !FMath::IsWithinInclusive(H,98.,145.) ||
			!FMath::IsWithinInclusive(LF,-5.,23.) || !FMath::IsWithinInclusive(RF,-5.,23.) ||
			!FMath::IsWithinInclusive(LeftAngle,50.,145.) || !FMath::IsWithinInclusive(RightAngle,50.,145.))
			return TEXT("settled seat skeletal pose or framing failed: ")+Evidence;
		return {};
	}

	FString Observe(const FTWStoryDirector& Story, const USceneComponent& Car, const ATWPlayerController& PC,
		TFunctionRef<bool(FVector)> InView, TFunctionRef<bool(const FString&)> Capture)
	{
		static const TCHAR* const CastTags[] = { TEXT("ivan"),TEXT("sofia"),TEXT("roma"),TEXT("shield"),
			TEXT("petrovich"),TEXT("knit"),TEXT("sapper"),TEXT("photo"),TEXT("casualty"),TEXT("stranded"),
			TEXT("coach_weaver"),TEXT("coach_porter") };
		const double Now = PC.GetWorld()->GetTimeSeconds();
		if (!ContinuityFrames) Body = &Car;
		if (Body.Get()!=&Car) return TEXT("coach replaced between boarding and final dialogue");
		const bool bInterior = Story.HasStoryFlag(TEXT("coach"));
		const bool bInspectCast = bInterior && !bSaloon;
		const int32 Count = bInterior ? UE_ARRAY_COUNT(CastTags) : UE_ARRAY_COUNT(Leads);
		int32 Visible = 0, Seated = 0;
		TSet<const ATWUnit*> Occupants;
		for (int32 I=0; I<Count; ++I)
		{
			FVector Local;
			const FString Error = PassengerLocation(Story,Car,CastTags[I],Local);
			if (!Error.IsEmpty()) return Error;
			const ATWUnit* Unit = Story.FindTaggedUnit(CastTags[I]);
			if (Occupants.Contains(Unit)) return FString::Printf(TEXT("duplicate coach passenger %s"),CastTags[I]);
			Occupants.Add(Unit);
			if (I<UE_ARRAY_COUNT(Leads))
			{
				if (!ContinuityFrames) Leads[I] = Unit;
				if (Leads[I].Get()!=Unit) return FString::Printf(TEXT("coach passenger %s replaced"),CastTags[I]);
				const double Step = ContinuityFrames ? FVector::Dist(Local,Previous[I]) : 0.;
				if (Step>8.+360.*FMath::Max(0.,Now-LastTime))
					return FString::Printf(TEXT("discontinuous coach move %s step=%.1f dt=%.3f from=%s to=%s"),
						CastTags[I],Step,Now-LastTime,*Previous[I].ToCompactString(),*Local.ToCompactString());
				Previous[I]=Local;
			}
			if (bInspectCast)
			{
				if (FMath::Abs(Local.Y)>93.) return FString::Printf(TEXT("passenger %s remains in the doorway of the open saloon"),CastTags[I]);
				Seated += Unit->IsStorySeated() ? 1 : 0;
				const auto* Mesh = Unit->FindComponentByClass<USkeletalMeshComponent>();
				if (!Mesh || !Mesh->GetSkeletalMeshAsset() || Mesh->GetBoneIndex(TEXT("head"))==INDEX_NONE)
					return FString::Printf(TEXT("missing visible character model for %s"),CastTags[I]);
				const FVector Head = Mesh->GetBoneLocation(TEXT("head"));
				if (!Unit->IsHidden() && Mesh->IsVisible() && InView(Head) && CoachPointInView(PC,Car,Head)) ++Visible;
			}
		}
		LastTime=Now;
		++ContinuityFrames;
		if (!bInterior) return {};
		if (bInspectCast)
		{
			int32 Interiors=0, Cutaways=0, Lights=0;
			for (const USceneComponent* Part : Car.GetAttachChildren())
			{
				const bool bVisible=Part && Part->IsVisible() && !Part->bHiddenInGame;
				if (!Part) continue;
				if (Part->ComponentHasTag(TEXT("StoryCoachInterior")) && bVisible) ++Interiors;
				if (Part->ComponentHasTag(TEXT("StoryCoachCutaway")) && !bVisible) ++Cutaways;
				if (Part->ComponentHasTag(TEXT("StoryCoachInteriorLight")) && bVisible) ++Lights;
			}
			if (!Interiors || !Cutaways || Lights<2) return FString::Printf(TEXT("saloon visibility: interior=%d cutaway_hidden=%d lights=%d"),Interiors,Cutaways,Lights);
			PeakVisible=FMath::Max(PeakVisible,Visible);
			if (Visible>=5 && Seated>=5 && Capture(TEXT("coach_01_occupied")))
			{
				bSaloon=true;
				UE_LOG(LogTemp,Display,TEXT("TWCoachTest interior occupants=%d seated=%d unobscured_heads=%d same_car_frames=%d"),Occupants.Num(),Seated,Visible,ContinuityFrames);
			}
		}
		const FVector Ivan=Previous[0];
		if (!bBag)
		{
			BagWalk.Observe(Ivan);
			if (Story.HasStoryFlag(TEXT("ivan_at_bag")))
			{
				if (BagWalk.Samples<5 || BagWalk.Distance<270. || FVector::Dist2D(Ivan,FVector(-300,-26,0))>18.)
					return FString::Printf(TEXT("bag flag without deck walk: samples=%d distance=%.1f local=%s"),BagWalk.Samples,BagWalk.Distance,*Ivan.ToCompactString());
				if (InView(Leads[0]->GetActorLocation()+FVector(0,0,85))) bBag=Capture(TEXT("coach_02_at_bag"));
			}
		}
		if (bBag && !bSeated)
		{
			SeatWalk.Observe(Ivan);
			if (!bSitCapture && Story.HasStoryFlag(TEXT("ivan_seat")) && Ivan.Y < -53. &&
				InView(Leads[0]->GetActorLocation()+FVector(0,0,85))) bSitCapture=Capture(TEXT("coach_03_sitting"));
			if (Story.HasStoryFlag(TEXT("aisle")))
			{
				if (!Leads[0]->IsStorySeated() || SeatWalk.Samples<4 || SeatWalk.Distance<39. ||
					FVector::Dist2D(Ivan,FVector(-300,-70,0))>12.)
					return FString::Printf(TEXT("seat flag without physical sit: samples=%d distance=%.1f seated=%d local=%s"),
						SeatWalk.Samples,SeatWalk.Distance,Leads[0]->IsStorySeated(),*Ivan.ToCompactString());
				bSeated=true;
				UE_LOG(LogTemp,Display,TEXT("TWCoachTest deck bag=%.1f/%d samples seat=%.1f/%d samples local=%s"),
					BagWalk.Distance,BagWalk.Samples,SeatWalk.Distance,SeatWalk.Samples,*Ivan.ToCompactString());
			}
		}
		if (!bSeatedPose && Story.HasStoryFlag(TEXT("ivan_seated")) && Capture(TEXT("coach_04_seated")))
		{
			const FString Error=CheckSeatedPose(PC,Car,InView);
			if (!Error.IsEmpty()) return Error;
			bSeatedPose=true;
		}
		return {};
	}
};

struct FChapterFiveTrains
{
	struct FPassenger
	{
		FTrainMotionSamples Steps;
		bool bAtDoor = false, bSteppedOut = false, bFramed = false;
	};
	FPassenger Riders[4];
	FTrainMotionSamples Arrival, Departure;
	FTrainMotionSamples WindowWalk, IvanLanding;
	int32 OpeningCast = 0;
	bool bWindowReached = false, bPassedSill = false, bIvanLanded = false;
	FCoachInteriorSamples Interior;
	FIntPoint HeadBerth{-1,-1};
	bool bSawStop = false, bObservedPlatform = false, bSawBoarding = false;
	bool bRodeAway = false, bDepartedEnd = false, bGripCaptured = false;
	bool bTailAtTunnelCaptured = false;
	FVector ParkedDoor, BoardOffset, AtBoarding;
	FAssistedBoardingSamples Assistance;
	FVector ChainVertex, ParkedChain, SupportVertex, ParkedSupport;
	TWeakObjectPtr<UProceduralMeshComponent> PlatformPost;
	double MaxChainDrift = 0.;
	double ClosestBoarding = TNumericLimits<double>::Max();
	TWeakObjectPtr<UProceduralMeshComponent> Chain;
	double WristGap[2] = { TNumericLimits<double>::Max(), TNumericLimits<double>::Max() };
	int32 GripSamples = 0;

	void ObserveGrip(ATWDigGrid& Grid, const ATWUnit& Ivan, TFunctionRef<bool(FVector)> InView,
		TFunctionRef<bool(const FString&)> Capture)
	{
		const auto* Body = Ivan.FindComponentByClass<USkeletalMeshComponent>();
		const auto* Anim = Body ? Cast<UTWAnimInstance>(Body->GetAnimInstance()) : nullptr;
		if (!Anim || !Anim->GetCurrent() || !Anim->GetCurrent()->GetName().EndsWith(TEXT("Civ_Take"))) return;
		if (!Chain.IsValid()) Chain = TrainMeshByTag(Grid,TEXT("StoryHangingChain"));
		if (!Chain.IsValid() || !Chain->IsVisible()) return;
		const FProcMeshSection* Section = Chain->GetProcMeshSection(0);
		if (!Section || Section->ProcVertexBuffer.IsEmpty()) return;
		const FTransform Transform = Chain->GetComponentTransform();
		static const FName Bones[] = { TEXT("hand_l"),TEXT("hand_r") };
		for (int32 I=0; I<2; ++I)
		{
			if (Body->GetBoneIndex(Bones[I])==INDEX_NONE) continue;
			const FVector Wrist = Body->GetBoneLocation(Bones[I]);
			const FVector Local = Transform.InverseTransformPosition(Wrist);
			double Best = TNumericLimits<double>::Max();
			FVector Nearest = FVector::ZeroVector;
			for (const FProcMeshVertex& Vertex : Section->ProcVertexBuffer)
			{
				const FVector Point(Vertex.Position);
				const double D = FVector::DistSquared(Local,Point);
				if (D<Best) { Best=D; Nearest=Point; }
			}
			const FVector Link = Transform.TransformPosition(Nearest);
			const double Gap = FVector::Dist(Wrist,Link);
			WristGap[I] = FMath::Min(WristGap[I],Gap);
			if (I == 1 && !bGripCaptured && Gap <= 8. && InView(Link) && InView(Wrist) && !Ivan.IsHidden())
			{
				bGripCaptured = Capture(TEXT("train_04_grip_pose"));
				if (bGripCaptured)
					UE_LOG(LogTemp, Display, TEXT("TWTrainTest grip photographed bone=%s gap_cm=%.2f"), *Bones[I].ToString(), Gap);
			}
		}
		++GripSamples;
	}

	bool ArrivedWithPassengers() const
	{
		if (!bSawStop || Arrival.Samples < 4 || Arrival.Distance < 120. || !bIvanLanded || OpeningCast!=8) return false;
		for (const FPassenger& Rider : Riders)
			if (!Rider.bSteppedOut || !Rider.bFramed) return false;
		return true;
	}
	FString ObserveArrival(const FTWStoryDirector& Story, ATWDigGrid& Grid, TFunctionRef<bool(FVector)> InView,
		TFunctionRef<bool(const FString&)> Capture)
	{
		if (HeadBerth.X < 0)
		{
			const TArray<FString>& Rows = Story.GetPlan();
			for (int32 Y=0; Y<Rows.Num(); ++Y)
			{
				int32 X = INDEX_NONE;
				if (Rows[Y].FindChar(TEXT('@'), X)) { HeadBerth = FIntPoint(X+1,Y+1); break; }
			}
		}
		FVector Door=FVector::ZeroVector;
		if (!Story.HasStoryFlag(TEXT("coach_arrival_started")) || !Grid.GetStoryTrainDoor(HeadBerth,Door)) return {};
		const USceneComponent* Car = Grid.GetStoryTrainBody(HeadBerth);
		const ATWUnit* Ivan = Story.FindTaggedUnit(TEXT("ivan"));
		if (!Car || !Ivan) return TEXT("missing physical arrival coach or Ivan");
		if (!OpeningCast)
		{
			TSet<const ATWUnit*> Occupants;
			for (const TCHAR* Tag : {TEXT("ivan"),TEXT("vitya"),TEXT("roma"),TEXT("petrovich"),TEXT("coach_letter"),
				TEXT("coach_rest"),TEXT("coach_signal"),TEXT("coach_reserve")})
			{
				FVector Local;
				const FString Error = PassengerLocation(Story,*Car,Tag,Local);
				if (!Error.IsEmpty()) return Error;
				Occupants.Add(Story.FindTaggedUnit(Tag));
			}
			OpeningCast=Occupants.Num();
			if (OpeningCast!=8) return TEXT("arrival coach lacks eight distinct passengers");
		}
		if (!bIvanLanded)
		{
			const FVector Pos=Ivan->GetActorLocation();
			if (Ivan->IsRidingStoryTrain(Car))
			{
				FVector Local;
				const FString Error=PassengerLocation(Story,*Car,TEXT("ivan"),Local);
				if (!Error.IsEmpty()) return Error;
				if (!bWindowReached)
				{
					WindowWalk.Observe(Local);
					if (Story.HasStoryFlag(TEXT("window_reached")))
					{
						if (WindowWalk.Samples<8 || WindowWalk.Distance<340. || FVector::Dist2D(Local,FVector(180,0,0))>18.)
							return FString::Printf(TEXT("window reached without crossing arrival coach: distance=%.1f samples=%d local=%s"),
								WindowWalk.Distance,WindowWalk.Samples,*Local.ToCompactString());
						bWindowReached=true;
						UE_LOG(LogTemp,Display,TEXT("TWCoachTest arrival cast=%d window_walk=%.1f samples=%d local=%s"),OpeningCast,WindowWalk.Distance,WindowWalk.Samples,*Local.ToCompactString());
					}
				}
				else if (FVector::Dist(Pos,Door)<34.) bPassedSill=true;
			}
			else
			{
				if (!bWindowReached || !bPassedSill) return TEXT("Ivan left arrival coach without walking back to its doorway");
				IvanLanding.Observe(Pos);
				if (Story.HasStoryFlag(TEXT("left_arrival_coach")) && !Ivan->IsDropping() &&
					IvanLanding.Samples>=4 && IvanLanding.Distance>=65. && Pos.Z<Door.Z-65. && Pos.Y>Door.Y+50.)
				{
					bIvanLanded=true;
					UE_LOG(LogTemp,Display,TEXT("TWCoachTest Ivan left sill descent_cm=%.1f travel_cm=%.1f samples=%d"),
						Door.Z-Pos.Z,IvanLanding.Distance,IvanLanding.Samples);
				}
			}
		}
		const bool bStopped = Grid.IsStoryTrainStopped(HeadBerth);
		if (!bStopped)
		{
			Arrival.Observe(Door);
			if (Arrival.Distance > 80. && InView(Door)) Capture(TEXT("train_01_approach"));
		}
		else if (!bSawStop)
		{
			for (int32 DoorIndex : {0,1})
			{
				const FString Error = CheckTrainDoorClear(Grid,HeadBerth,DoorIndex);
				if (!Error.IsEmpty()) return Error;
			}
			Arrival.Observe(Door);
			bSawStop = true;
			UE_LOG(LogTemp, Display, TEXT("TWTrainTest arrival door=%s moved=%.1f cm samples=%d"), *Door.ToCompactString(), Arrival.Distance, Arrival.Samples);
		}
		static const TCHAR* Tags[] = { TEXT("coach_rifle_a"),TEXT("coach_rifle_b"),TEXT("coach_rifle_c"),TEXT("coach_rifle_d") };
		for (int32 I=0; I<UE_ARRAY_COUNT(Tags); ++I)
		{
			FPassenger& Rider = Riders[I];
			if (Rider.bSteppedOut && Rider.bFramed) continue;
			const ATWUnit* Unit = Story.FindTaggedUnit(Tags[I]);
			if (!Unit) continue;
			if (!bStopped) return FString::Printf(TEXT("%s disembarked before the train stopped"),Tags[I]);
			FVector Threshold;
			if (!Grid.GetStoryTrainDoor(HeadBerth,Threshold,I%2)) continue;
			const FVector Position = Unit->GetActorLocation();
			if (!Rider.bAtDoor && Unit->IsDropping() && FVector::Dist(Position,Threshold) <= 120.)
			{
				Rider.bAtDoor = true;
				UE_LOG(LogTemp, Display, TEXT("TWTrainTest threshold tag=%s door=%d gap_cm=%.1f pos=%s"), Tags[I], I%2, FVector::Dist(Position,Threshold), *Position.ToCompactString());
			}
			if (!Rider.bAtDoor) continue;
			Rider.Steps.Observe(Position);
			if (InView(Threshold) && InView(Position + FVector(0,0,85)) && !Unit->IsHidden())
			{
				Rider.bFramed = true;
				if (Unit->IsDropping()) Capture(FString::Printf(TEXT("train_02_exit_%d"),I+1));
			}
			if (!Rider.bSteppedOut && Rider.Steps.Samples>=4 && Position.Y-Threshold.Y >= 45.
				&& Position.Z < Threshold.Z-25. && !Unit->IsDropping())
			{
				Rider.bSteppedOut = true;
				UE_LOG(LogTemp, Display, TEXT("TWTrainTest landed tag=%s door=%d travelled_cm=%.1f samples=%d in_frame=%d pos=%s"),
					Tags[I], I%2, Rider.Steps.Distance, Rider.Steps.Samples, Rider.bFramed, *Position.ToCompactString());
				if (Rider.bFramed && InView(Position + FVector(0,0,85))) Capture(TEXT("train_03_platform"));
			}
		}
		return {};
	}
	FString CheckPlatformSupport(ATWDigGrid& Grid, const FVector& Ground)
	{
		PlatformPost = TrainMeshByTag(Grid,TEXT("StoryChainPlatformPost"));
		const FProcMeshSection* Links = Chain.IsValid() ? Chain->GetProcMeshSection(0) : nullptr;
		const FProcMeshSection* Steel = PlatformPost.IsValid() ? PlatformPost->GetProcMeshSection(0) : nullptr;
		if (!Links || !Steel || Links->ProcVertexBuffer.IsEmpty() || Steel->ProcVertexBuffer.IsEmpty()
			|| !PlatformPost->IsVisible()) return TEXT("missing physical chain or visible fixed platform post");
		const FTransform CT = Chain->GetComponentTransform(), ST = PlatformPost->GetComponentTransform();
		double Top = -TNumericLimits<double>::Max(), Foot = TNumericLimits<double>::Max();
		for (const auto& Vertex : Links->ProcVertexBuffer) Top=FMath::Max(Top,CT.TransformPosition(FVector(Vertex.Position)).Z);
		double Best = TNumericLimits<double>::Max();
		for (const auto& Vertex : Steel->ProcVertexBuffer)
		{
			const FVector Supported = ST.TransformPosition(FVector(Vertex.Position));
			Foot=FMath::Min(Foot,Supported.Z);
			if (FMath::Abs(Supported.Z-Top)>15.) continue;
			for (const auto& V : Links->ProcVertexBuffer)
			{
				const FVector Link = CT.TransformPosition(FVector(V.Position));
				if (Top-Link.Z>17.) continue;
				const double Gap=FVector::DistSquared(Link,Supported);
				if (Gap<Best)
				{
					Best=Gap; ChainVertex=FVector(V.Position); SupportVertex=FVector(Vertex.Position);
				}
			}
		}
		if (Best>FMath::Square(4.) || FMath::Abs(Foot-Ground.Z)>4.)
			return FString::Printf(TEXT("unsupported chain: upper link to post %.2f cm, post foot above ground %.2f cm"),
				FMath::Sqrt(Best), Foot-Ground.Z);
		ParkedChain=CT.TransformPosition(ChainVertex);
		ParkedSupport=ST.TransformPosition(SupportVertex);
		UE_LOG(LogTemp,Display,TEXT("TWTrainTest fixed chain top_to_support_cm=%.2f foot_above_platform_cm=%.2f"),
			FMath::Sqrt(Best), Foot-Ground.Z);
		return {};
	}

	FString ObserveDeparture(const FTWStoryDirector& Story, ATWDigGrid& Grid, const ATWPlayerController& PC, TFunctionRef<bool(FVector)> InView,
		TFunctionRef<bool(const FString&)> Capture)
	{
		const FIntPoint Mark = Grid.GetPlanMark(TEXT('N'));
		const FIntPoint Berth = Mark+FIntPoint(0,-1);
		const ATWUnit* Ivan = Story.FindTaggedUnit(TEXT("ivan"));
		FVector Door;
		if (!Ivan || Mark.X < 0 || !Grid.GetStoryTrainDoor(Berth,Door)) return {};
		const FVector Position = Ivan->GetActorLocation();
		const bool bOnScreen = !Ivan->IsHidden() && InView(Position+FVector(0,0,85)) && InView(Door);
		if (!bObservedPlatform)
		{
			const FString Error = CheckTrainDoorClear(Grid,Berth,0);
			if (!Error.IsEmpty()) return Error;
			ParkedDoor = Door;
			bObservedPlatform = true;
		}
		if (!Story.HasStoryFlag(TEXT("ivan_aboard")))
		{
			if (FVector::Dist(Door,ParkedDoor)>3. || Grid.HasStoryTrainDeparted(Berth)) return TEXT("last coach moved before Ivan was aboard");
			if (bOnScreen && !Story.HasStoryFlag(TEXT("chain_grip")) && Story.GetPointer().InteractFlag==TEXT("chain_grip"))
				Capture(TEXT("train_04_chain"));
			if (Story.HasStoryFlag(TEXT("chain_grip"))) ObserveGrip(Grid,*Ivan,InView,Capture);
			Assistance.Observe(Story,Grid,Berth,*Ivan,PC,InView,Capture);
			if (bOnScreen && Story.HasStoryFlag(TEXT("chain_grip")))
			{
				ClosestBoarding = FMath::Min(ClosestBoarding,FVector::Dist(Position,Door));
				if (ClosestBoarding <= 100.) Capture(TEXT("train_05_boarding"));
			}
			return {};
		}
		if (!bSawBoarding)
		{
			BoardOffset = Position-Door;
			if (BoardOffset.Size2D()>105. || FMath::Abs(BoardOffset.Z)>35. || !Ivan->IsRidingStoryTrain(Grid.GetStoryTrainBody(Berth)))
				return FString::Printf(TEXT("boarding marked outside doorway bounds or without a coach attachment: %s"), *BoardOffset.ToCompactString());
			bSawBoarding = true;
			AtBoarding = Position;
			Departure.Observe(Door);
			UE_LOG(LogTemp, Display, TEXT("TWTrainTest boarded gap_cm=%.1f approach_min_cm=%.1f offset=%s"), BoardOffset.Size(), ClosestBoarding, *BoardOffset.ToCompactString());
			UE_LOG(LogTemp, Display, TEXT("TWTrainTest chain grip mesh nearest_vertex_cm left=%.2f right=%.2f Civ_Take_samples=%d"),
				WristGap[0]<10000. ? WristGap[0] : -1., WristGap[1]<10000. ? WristGap[1] : -1., GripSamples);
			if (!bGripCaptured)
				return TEXT("no visible photographed right wrist within 8 cm of the chain during boarding");
			const FString HelpError = Assistance.Verify();
			if (!HelpError.IsEmpty()) return HelpError;
			const FString SupportError = CheckPlatformSupport(Grid,Grid.CellToWorld(Mark));
			if (!SupportError.IsEmpty()) return SupportError;
			if (bOnScreen) Capture(TEXT("train_05_boarding"));
		}
		if (!bDepartedEnd)
		{
			if (!Chain.IsValid() || !PlatformPost.IsValid()) return TEXT("chain or post disappeared before carriage departure finished");
			const double ChainMotion=FVector::Dist(Chain->GetComponentTransform().TransformPosition(ChainVertex),ParkedChain);
			const double SupportMotion=FVector::Dist(PlatformPost->GetComponentTransform().TransformPosition(SupportVertex),ParkedSupport);
			MaxChainDrift = FMath::Max3(MaxChainDrift,ChainMotion,SupportMotion);
			if (MaxChainDrift > 3.) return FString::Printf(TEXT("fixed platform chain or post moved %.1f cm during departure"),MaxChainDrift);
			// At this berth the barrel on the rear turret is the last part to disappear.
			// Capture the last visible stretch on the actual player camera, then the cleared entrance.
			const double Travel=FVector::Dist2D(Door,ParkedDoor);
			if (!bTailAtTunnelCaptured && Travel>=1170. && Travel<=1260.)
				bTailAtTunnelCaptured=Capture(TEXT("train_07_tail_at_tunnel"));
			if (Grid.HasStoryTrainDeparted(Berth))
			{
				if (!bTailAtTunnelCaptured) return TEXT("missing last visible stretch before the tunnel");
				bDepartedEnd = Capture(TEXT("train_08_entered_tunnel"));
				if (!bDepartedEnd) return {};
				UE_LOG(LogTemp, Display, TEXT("TWTrainTest chain stayed on platform door_cm=%.1f max_mesh_drift_cm=%.2f"),
					FVector::Dist2D(Door,ParkedDoor), MaxChainDrift);
			}
		}
		const FString InteriorError=Interior.Observe(Story,*Grid.GetStoryTrainBody(Berth),PC,InView,Capture);
		if (!InteriorError.IsEmpty()) return InteriorError;
		if (bRodeAway) return {};
		Departure.Observe(Door);
		const double Drift = FVector::Dist(Position-Door,BoardOffset);
		if (Departure.Samples>=4 && Departure.Distance>=140. && bOnScreen && Drift<=35. && Ivan->IsRidingStoryTrain(Grid.GetStoryTrainBody(Berth))
			&& FVector::Dist2D(Position,AtBoarding)>=120.)
		{
			bRodeAway = Capture(TEXT("train_06_departing"));
			UE_LOG(LogTemp, Display, TEXT("TWTrainTest rode with coach door_cm=%.1f actor_cm=%.1f relative_drift_cm=%.1f samples=%d"),
				Departure.Distance,FVector::Dist2D(Position,AtBoarding),Drift,Departure.Samples);
		}
		return {};
	}
};
}

// State survives map travel. The runner observes objectives; the campaign owns their transitions.
void ATWHUD::TickChapterFivePlaytest(ATWGameMode& GM, ATWPlayerController& PC)
{
	enum class EStage { Home, ChooseChapter, Playing, Victory, Done };
	static const bool bPartC = []()
	{
		FString Value;
		return FParse::Value(FCommandLine::Get(), TEXT("twchapter5part="), Value) && Value == TEXT("ch5c");
	}();
	static EStage Stage = EStage::Home;
	static double Deadline = FPlatformTime::Seconds() + 180.;
	static double NextInput = 0.;
	static int32 LastScene = bPartC ? 12 : 0;
	static bool bCompleted[18] = {};
	static bool bHandshake = false;
	static double ClosestWrists = TNumericLimits<double>::Max();
	static FString PreviousOrder;
	static TWeakObjectPtr<ATWUnit> PreviousActor;
	static bool bWalking = false;
	static FVector LastWalkPosition;
	static double LastWalkProgress = 0.;
	static double NextWalkRetry = 0.;
	static TSet<FString> Pictures;
	static TSet<FString> Interactions;
	static FChapterFiveTrains Trains;
	static FTWTrainRoofPlaytest Roof;
	static FChapterFiveOpening Opening;
	static FPumpRouteSamples Pump;
	static const TArray<FString> SceneIds = []()
	{
		TArray<FString> Ids;
		for (int32 N = 1; N <= 17; ++N) Ids.Add(FString::Printf(TEXT("s5%d"), N));
		return Ids;
	}();
	static const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("TWShots/Chapter5") / FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S")));
	if (Stage == EStage::Done) return;
	FTWStoryDirector& Story = GM.GetStory();
	const auto& Pointer = Story.GetPointer();
	const double Now = FPlatformTime::Seconds();
	auto Fail = [&](const FString& Reason)
	{
		UE_LOG(LogTemp, Error, TEXT("TWChapter5Test FAIL stage=%d last=s5%d mission=%s layer=%d selected=%d pointer='%s' order='%s' closest_wrists_cm=%.1f reason=%s\n%s"),
			int32(Stage), LastScene, *Story.GetId(), int32(ButtonLayer), PC.GetSelectedCount(), *Pointer.Text, *PreviousOrder,
			ClosestWrists < 10000. ? ClosestWrists : -1., *Reason, *Story.DebugState());
		Stage = EStage::Done;
		FPlatformMisc::RequestExitWithStatus(false, 1, TEXT("TWChapter5Test"));
	};
	if (Now > Deadline) { Fail(TEXT("timed out waiting for the next campaign event")); return; }
	auto Capture = [&](const FString& Name)
	{
		if (Pictures.Contains(Name)) return true;
		if (FScreenshotRequest::IsScreenshotRequested()) return false;
		IFileManager::Get().MakeDirectory(*Folder, true);
		FScreenshotRequest::RequestScreenshot(Folder / (Name + TEXT(".png")), true, false);
		Pictures.Add(Name);
		UE_LOG(LogTemp, Display, TEXT("TWChapter5Test shot=%s mission=%s"), *(Folder / Name), *Story.GetId());
		return true;
	};
	auto Click = [&](int32 Action, int32 Param = INDEX_NONE)
	{
		// In the selector the chapter row is drawn after the home-page shortcut.
		for (int32 I = Buttons.Num() - 1; I >= 0; --I)
		{
			const FTWHudButton& B = Buttons[I];
			if (B.Action == Action && B.bEnabled && (Param == INDEX_NONE || B.Param == Param))
				return HandleClick(B.Rect.GetCenter(), false, &PC);
		}
		return false;
	};
	if (Stage == EStage::Home)
	{
		if (bPartC)
		{
			if (GM.IsMenuMode())
			{
				if (ButtonLayer != EInputLayer::Base) return;
				PC.StartMission(TEXT("ch5c"));
			}
			else if (Story.GetId() != TEXT("ch5c")) { Fail(TEXT("partial run requires ch5c or the main menu")); return; }
			UE_LOG(LogTemp, Display, TEXT("TWChapter5Part BEGIN ch5c only; scenes 13-17"));
			Stage = EStage::Playing;
			return;
		}
		if (ButtonLayer == EInputLayer::Base && GM.IsMenuMode() && Click(MenuCampaign))
		{
			UE_LOG(LogTemp,Display,TEXT("TWOpening profile=%s existing_journal=%d previous_chapter_captures=%d"),
				*FPaths::ProjectSavedDir(),IFileManager::Get().FileExists(*(FPaths::ProjectSavedDir()/TEXT("TWJournal.json"))),
				IFileManager::Get().DirectoryExists(*(FPaths::ProjectSavedDir()/TEXT("TWShots/Chapter5"))));
			Stage = EStage::ChooseChapter;
			UE_LOG(LogTemp, Display, TEXT("TWChapter5Test opened chapter selector"));
		}
		return;
	}
	if (Stage == EStage::ChooseChapter)
	{
		if (!PC.bShowCampaign || !MenuChapters.IsSet()) return;
		if (!Pictures.Contains(TEXT("00_selector"))) { Capture(TEXT("00_selector")); return; }
		if (FScreenshotRequest::IsScreenshotRequested()) return;
		const int32 Row = MenuChapters->IndexOfByPredicate([](const FTWStoryDirector::FEntry& E) { return E.Id == TEXT("ch5a"); });
		if (!CampaignIds.IsValidIndex(Row) || CampaignIds[Row] != TEXT("ch5a") || !Click(CampaignStart, Row))
		{ Fail(TEXT("chapter five has no enabled row for ch5a")); return; }
		Stage = EStage::Playing;
		UE_LOG(LogTemp, Display, TEXT("TWChapter5Test clicked ch5a chapter row %d"), Row);
		return;
	}
	if (Stage == EStage::Victory)
	{
		if (FScreenshotRequest::IsScreenshotRequested()) return;
		if (!bPartC && (!Opening.bDone || Opening.VisibleBusyFrames || Opening.UnstagedFrames || !Opening.bFirstWorld || !Opening.bFirstControl || !Opening.bControlActorsClear
			|| Opening.EstablishingFrames==0 || !Opening.bBriefingClicked || !Opening.bMotionAfterBriefing || Opening.bPrematureMotion))
		{ Fail(FString::Printf(TEXT("opening incomplete: first_world=%d control=%d exposed_pending=%d unstaged=%d briefing_click=%d departed_after=%d premature=%d"),
			Opening.bFirstWorld,Opening.bFirstControl,Opening.VisibleBusyFrames,Opening.UnstagedFrames,Opening.bBriefingClicked,Opening.bMotionAfterBriefing,Opening.bPrematureMotion)); return; }
		if (!bPartC && (!Pump.bFinished || Pump.CoverOrders!=1 || Pump.OrderedCells.Num()!=4))
		{ Fail(FString::Printf(TEXT("pump route incomplete: approach_orders=%d destinations=%d defense=%d two_waves=%d"),Pump.CoverOrders,Pump.OrderedCells.Num(),Pump.bReached,Pump.bFinished)); return; }
		for (const FString& Name : Pictures)
		{
			if (IFileManager::Get().FileSize(*(Folder / (Name + TEXT(".png")))) <= 0)
			{ Fail(FString::Printf(TEXT("missing screenshot %s"), *Name)); return; }
		}
		if (bPartC)
		{
			UE_LOG(LogTemp, Display, TEXT("TWChapter5Part PASS ch5c only, scenes 13-17, handshake and victory; screenshots=%d path=%s"), Pictures.Num(), *Folder);
		}
		else
		{
			UE_LOG(LogTemp, Display, TEXT("TWChapter5Test PASS chapter selector, 17 completed scenes, handshake and victory; screenshots=%d path=%s"), Pictures.Num(), *Folder);
		}
		Stage = EStage::Done;
		FPlatformMisc::RequestExitWithStatus(false, 0, TEXT("TWChapter5Test"));
		return;
	}
	if (Story.GetId()==TEXT("ch5a"))
	{
		const bool bGameplay=(ButtonLayer==EInputLayer::Base || ButtonLayer==EInputLayer::Cinema) && Story.GetFade()<.2f;
		const auto* Ivan=Story.FindTaggedUnit(TEXT("ivan"));
		const bool bControl=bGameplay && !GM.IsStoryCinema() && PC.CanCommand() && Ivan && !PC.GetSelection().IsEmpty() && PC.GetSelection()[0].Get()==Ivan
			&& Pointer.bOn && !Story.GetObjectives().IsEmpty();
		const bool bBottom=MinimapRect.bIsValid || Buttons.ContainsByPredicate([](const FTWHudButton& B)
			{ return B.Action==Buy || B.Action==Stop || B.Action==SelectOne || B.Action==AbilityCmd; });
		Opening.Observe(GM,PC,LoadAlpha,bGameplay,bControl,Grid0.Get(),bBottom,GetWorld()->GetTimeSeconds(),Capture);
		Pump.Observe(Story,Capture);
		static const bool bObserveNames = FParse::Param(FCommandLine::Get(), TEXT("twpumpnames"));
		if (bObserveNames && Pump.CoverOrders > 0)
		{
			static FPumpNameSamples Names;
			Names.Observe(GM, PC, Pump.bReached, Pump.bFinished, Folder, Capture);
		}
	}
	if (ButtonLayer == EInputLayer::Loading || ButtonLayer == EInputLayer::Briefing)
	{
		if (ButtonLayer==EInputLayer::Briefing && Story.GetId()==TEXT("ch5a") && !Pictures.Contains(TEXT("opening_briefing")))
		{ Capture(TEXT("opening_briefing")); return; }
		if (Now >= NextInput && Click(ButtonLayer == EInputLayer::Briefing ? StoryGo : LoadingGo))
		{
			if (ButtonLayer==EInputLayer::Briefing && Story.GetId()==TEXT("ch5a"))
			{
				Opening.bBriefingClicked=true;
				UE_LOG(LogTemp,Display,TEXT("TWOpening clicked StoryGo parked=%d early_motion=%d"),Opening.WaitingDoor.IsSet(),Opening.bPrematureMotion);
			}
			NextInput=Now+.45;
		}
		return;
	}
	if (GM.IsMenuMode() || Story.GetId().IsEmpty()) return;
	const FString& Mission = Story.GetId();
	if (Mission != TEXT("ch5a") && Mission != TEXT("ch5b") && Mission != TEXT("ch5c"))
	{ Fail(TEXT("chapter selector or scene travel loaded the wrong mission")); return; }
	auto InView = [&](FVector World)
	{
		FVector2D Screen;
		return Story.GetFade()<.2f && PC.ProjectWorldLocationToScreen(World,Screen)
			&& Screen.X>=10 && Screen.Y>=10 && Screen.X<Canvas->ClipX-10 && Screen.Y<Canvas->ClipY-10;
	};
	if (Grid0.IsValid())
	{
		FString Error;
		if (Mission==TEXT("ch5a") && (LastScene<=1 || !Trains.bIvanLanded))
			Error = Trains.ObserveArrival(Story,*Grid0.Get(),InView,Capture);
		if (Mission==TEXT("ch5c"))
		{
			Error = Trains.ObserveDeparture(Story,*Grid0.Get(),PC,InView,Capture);
			if (Error.IsEmpty() && (LastScene >= 15 || Story.HasStoryFlag(TEXT("chain_grip"))))
				Error = Roof.Observe(*Grid0.Get(),Folder,TrainMeshBlocks);
		}
		if (!Error.IsEmpty()) { Fail(Error); return; }
	}
	int32 ActiveScene = 0;
	for (const FTWStoryObjective& Objective : Story.GetObjectives())
	{
		const int32 N = SceneIds.IndexOfByKey(Objective.Id) + 1;
		if (!N) continue;
		if (Mission != (N <= 6 ? TEXT("ch5a") : N <= 12 ? TEXT("ch5b") : TEXT("ch5c")))
		{ Fail(Objective.Id + TEXT(" belongs to the wrong mission")); return; }
		if (Objective.State == 2) { Fail(Objective.Id + TEXT(" failed")); return; }
		if (N > LastScene)
		{
			if (LastScene + 1 != N) { Fail(Objective.Id + TEXT(" appeared out of sequence")); return; }
			LastScene = N;
			Deadline = Now + 240.;
			UE_LOG(LogTemp, Display, TEXT("TWChapter5Test scene=%s mission=%s objective='%s'"), *Objective.Id, *Mission, *Objective.Text);
		}
		if (Objective.State == 0) ActiveScene = N;
		if (Objective.State == 1 && !bCompleted[N])
		{
			bCompleted[N] = true;
			UE_LOG(LogTemp, Display, TEXT("TWChapter5Test completed %s"), *Objective.Id);
		}
	}
	if (LastScene == 17 && !bHandshake && Story.HasStoryFlag(TEXT("handshake_contact")))
	{
		const ATWUnit* Roma = Story.FindTaggedUnit(TEXT("roma"));
		const ATWUnit* Shield = Story.FindTaggedUnit(TEXT("shield"));
		const USceneComponent* Coach = Trains.Interior.Body.Get();
		const auto* First = Roma ? Roma->FindComponentByClass<USkeletalMeshComponent>() : nullptr;
		const auto* Second = Shield ? Shield->FindComponentByClass<USkeletalMeshComponent>() : nullptr;
		const FName Wrist(TEXT("hand_r"));
		if (First && Second && First->GetBoneIndex(Wrist) != INDEX_NONE && Second->GetBoneIndex(Wrist) != INDEX_NONE)
		{
			const FVector RW=First->GetBoneLocation(Wrist), SW=Second->GetBoneLocation(Wrist);
			const double Gap = FVector::Dist(RW,SW);
			ClosestWrists = FMath::Min(ClosestWrists, Gap);
			if (Coach && Roma->IsRidingStoryTrain(Coach) && Shield->IsRidingStoryTrain(Coach) &&
				Gap<=8. && !Roma->IsHidden() && !Shield->IsHidden() && InView(RW) && InView(SW) &&
				CoachPointInView(PC,*Coach,RW) && CoachPointInView(PC,*Coach,SW))
			{
				Capture(TEXT("17_handshake"));
				if (Pictures.Contains(TEXT("17_handshake")))
				{
					bHandshake = true;
					UE_LOG(LogTemp, Display, TEXT("TWChapter5Test handshake_contact actors=%s/%s right_wrist_cm=%.2f"), *Roma->GetStoryName(), *Shield->GetStoryName(), Gap);
				}
			}
		}
	}
	if (ActiveScene && Story.GetFade() < .12f)
		Capture(FString::Printf(TEXT("scene_%02d"), ActiveScene));

	if (Story.IsEnded() || GM.IsMatchOver())
	{
		if (!Story.IsWon()) { Fail(TEXT("mission ended without a story victory")); return; }
		if (ButtonLayer != EInputLayer::Result || PC.PendingTravelFrames > 0) return;
		if (Mission != TEXT("ch5c"))
		{
			const int32 NextMission = CampaignIds.IndexOfByKey(Mission == TEXT("ch5a") ? TEXT("ch5b") : TEXT("ch5c"));
			if (NextMission == INDEX_NONE || !Click(CampaignStart, NextMission)) { Fail(TEXT("no playable next mission on results screen")); }
			return;
		}
		if (!bHandshake) { Fail(TEXT("victory preceded a verified handshake")); return; }
		if (!Roof.IsComplete()) { Fail(TEXT("missing open/closed coach roof evidence")); return; }
		if (!bPartC && (!Trains.ArrivedWithPassengers() || !Pictures.Contains(TEXT("train_01_approach"))
			|| !Pictures.Contains(TEXT("train_03_platform"))))
		{ Fail(TEXT("arrival displacement, four visible disembarkations or platform evidence missing")); return; }
		if (!Trains.bRodeAway || !Trains.bDepartedEnd || !Pictures.Contains(TEXT("train_04_chain")) || !Pictures.Contains(TEXT("train_05_boarding")))
		{ Fail(TEXT("missing visible chain, boarding at threshold, or Ivan travelling with the coach")); return; }
		if (!Interactions.Contains(TEXT("chain_grip")) || !Interactions.Contains(TEXT("bag_selected")) || !Interactions.Contains(TEXT("ivan_seat")) ||
			(!bPartC && !Interactions.Contains(TEXT("window_visit"))))
		{ Fail(TEXT("missing actual chain, bag, seat or arrival window HUD click")); return; }
		if (!Trains.Interior.bSaloon || !Trains.Interior.bBag || !Trains.Interior.bSitCapture || !Trains.Interior.bSeated || !Trains.Interior.bSeatedPose)
		{ Fail(FString::Printf(TEXT("coach interior incomplete: crowd=%d peak_visible=%d at_bag=%d sitting_frame=%d seated=%d"),
			Trains.Interior.bSaloon,Trains.Interior.PeakVisible,Trains.Interior.bBag,Trains.Interior.bSitCapture,Trains.Interior.bSeated)); return; }
		for (int32 N = bPartC ? 13 : 1; N <= 17; ++N)
			if (!bCompleted[N]) { Fail(FString::Printf(TEXT("did not observe completion of s5%d"), N)); return; }
		Capture(TEXT("18_victory"));
		if (Pictures.Contains(TEXT("18_victory"))) Stage = EStage::Victory;
		return;
	}
	if (!Pointer.bOn)
	{
		PreviousOrder.Reset();
		PreviousActor.Reset();
		bWalking = false;
		return;
	}
	if (!ActiveScene || ButtonLayer != EInputLayer::Base || !PC.CanCommand() || Now < NextInput || PC.GetSelection().IsEmpty()) return;
	ATWUnit* Selected = PC.GetSelection()[0].Get();
	if (!IsValid(Selected) || !Selected->IsAlive() || !PC.CanControl(Selected)) return;
	if (!Grid0.IsValid()) return;
	ATWUnit* Target = Pointer.Unit.Get();
	const FVector Destination = Target ? Target->GetActorLocation() : Pointer.Pos;
	const FIntPoint Cell = Grid0->WorldToCell(Destination);
	const FString Order = FString::Printf(TEXT("s5%d '%s' %s %s"), ActiveScene, *Pointer.Text,
		*Cell.ToString(), Target ? *Target->GetName() : TEXT("floor"));
	if (!Pointer.InteractFlag.IsEmpty())
	{
		const FString Flag = Pointer.InteractFlag;
		const double Gap = FVector::Dist2D(Selected->GetActorLocation(), Destination);
		const bool bDeckPoint=Flag==TEXT("window_visit") || Flag==TEXT("bag_selected") || Flag==TEXT("ivan_seat");
		if (bDeckPoint && (!Pointer.Coach.IsValid() || !Selected->IsRidingStoryTrain(Pointer.Coach.Get())))
		{ Fail(Flag+TEXT(": selected unit and pointer are not in the same coach")); return; }
		if (Click(StoryInteract))
		{
			if (!Story.HasStoryFlag(Flag)) { Fail(Flag + TEXT(": HUD click did not perform the interaction")); return; }
			Interactions.Add(Flag);
			UE_LOG(LogTemp, Display, TEXT("TWChapter5Test clicked StoryInteract flag=%s distance_cm=%.1f actor=%s"), *Flag, Gap, *Selected->GetStoryName());
			PreviousOrder.Reset();
			NextInput = Now + .2;
			return;
		}
		// A deck point is controlled by its visible HUD button, not navigation on the ground below the train.
		if (bDeckPoint) return;
	}
	if (PreviousOrder == Order && PreviousActor.Get() == Selected)
	{
		if (!bWalking) return;
		const FVector Position = Selected->GetActorLocation();
		const double Gap = FVector::Dist2D(Position, Destination);
		if (FVector::Dist2D(Position, LastWalkPosition) >= 12.)
		{
			LastWalkPosition = Position;
			LastWalkProgress = Now;
			NextWalkRetry = Now + 3.;
		}
		if (Gap <= 45. || Now < NextWalkRetry) return;
		const double StalledFor = Now - LastWalkProgress;
		if (ActiveScene==6)
		{
			// A repeated order can hide a blocked approach or reset the battle AI.
			// Give the original order time to resolve, and report a real stall.
			if (StalledFor<12.) return;
			Capture(TEXT("pump_stalled"));
			Fail(FString::Printf(TEXT("pump order stalled for %.1fs without a second click: %s pos=%s gap_cm=%.1f"),
				StalledFor,*Order,*Position.ToCompactString(),Gap));
			return;
		}
		UE_LOG(LogTemp, Warning, TEXT("TWChapter5Test walk stalled=%.1fs order=%s actor=%s pos=%s target=%s gap_cm=%.1f active=%d moving=%d seated=%d traversing=%d"),
			StalledFor, *Order, *Selected->GetStoryName(), *Position.ToCompactString(), *Destination.ToCompactString(), Gap,
			Selected->IsActive(), Selected->IsMovingNow(), Selected->IsStorySeated(), Selected->IsStoryTraversing());
		if (StalledFor >= 6.) Capture(FString::Printf(TEXT("stall_%02d_%d_%d"), ActiveScene, Cell.X, Cell.Y));
		if (Selected->IsActive() && !Selected->IsStoryTraversing() && !Selected->IsStorySeated())
			Selected->CommandMoveToSpot(Destination, FVector::ZeroVector);
		NextWalkRetry = Now + (StalledFor < 12. ? 3. : 12.);
		return;
	}
	bWalking = false;
	if (ActiveScene == 4 && Target && TW::AreEnemies(Selected->GetFaction(), Target->GetFaction()))
	{
		if (PC.GetTargetMode() != ATWPlayerController::ETargetMode::Bayonet && !Click(Bayonet))
		{ Fail(TEXT("bayonet HUD button missing or disabled for the duel")); return; }
		bool bIssued = false;
		for (float Height : { 85.f, 120.f, 50.f })
		{
			FVector2D Screen;
			if (PC.ProjectWorldLocationToScreen(Destination + FVector(0, 0, Height), Screen)
				&& Screen.X >= 0 && Screen.Y >= 0 && Screen.X < Canvas->ClipX && Screen.Y < Canvas->ClipY
				&& !IsOverUI(Screen) && PC.BayonetTargetAt(Screen) == Target && PC.IssueBayonetAt(Screen))
			{ bIssued = true; break; }
		}
		if (!bIssued) { NextInput = Now + .2; return; }
	}
	else if (ActiveScene == 5 && Pointer.Text == TEXT("Место закладки") && Selected->GetUnitClass() == ETWUnitClass::Engineer)
	{
		if (!Selected->CommandPlaceDevice(4, Destination)) { Fail(TEXT("selected engineer rejected dynamite placement")); return; }
	}
	else if (ActiveScene == 12 && !Pointer.ShotFlag.IsEmpty())
	{
		FVector2D Screen;
		if (!PC.ProjectWorldLocationToScreen(Pointer.Pos, Screen) || Screen.X < 0 || Screen.Y < 0
			|| Screen.X >= Canvas->ClipX || Screen.Y >= Canvas->ClipY || IsOverUI(Screen))
		{ Fail(TEXT("marked beam off screen or covered by UI")); return; }
		if (!PC.TryShootStoryTargetAt(Screen)) { Fail(TEXT("screen-space beam click rejected the selected shooter's order")); return; }
		UE_LOG(LogTemp, Display, TEXT("TWChapter5Test beam click screen=%s"), *Screen.ToString());
	}
	else
	{
		if (Selected == Target) return;
		if (ActiveScene==6)
		{
			if (Pump.OrderedCells.Contains(Cell)) { Fail(TEXT("repeated movement order on pump route: ")+Order); return; }
			Pump.OrderedCells.Add(Cell);
			if (Story.HasStoryFlag(TEXT("pump_cover_ready")) && !Story.HasStoryFlag(TEXT("defense")))
			{
				++Pump.CoverOrders;
				Pump.CoverPos=Destination;
				Pump.StartGap=FVector::Dist2D(Selected->GetActorLocation(),Destination);
				Capture(TEXT("pump_01_approach"));
			}
			UE_LOG(LogTemp,Display,TEXT("TWPump unique move=%d actor=%s cell=%s gap_cm=%.1f"),
				Pump.OrderedCells.Num(),*Selected->GetStoryName(),*Cell.ToString(),FVector::Dist2D(Selected->GetActorLocation(),Destination));
		}
		Selected->CommandMoveToSpot(Destination, FVector::ZeroVector);
		bWalking = true;
		LastWalkPosition = Selected->GetActorLocation();
		LastWalkProgress = Now;
		NextWalkRetry = Now + 3.;
	}
	PreviousOrder = Order;
	PreviousActor = Selected;
	NextInput = Now + .2;
	UE_LOG(LogTemp, Display, TEXT("TWChapter5Test order=%s actor=%s pos=%s target=%s"), *Order, *Selected->GetStoryName(), *Selected->GetActorLocation().ToCompactString(), *Destination.ToCompactString());
}
#endif
