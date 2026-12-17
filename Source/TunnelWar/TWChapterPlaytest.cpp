#include "TWHUD.h"

#if !UE_BUILD_SHIPPING
#include "Components/SkeletalMeshComponent.h"
#include "Animation/AnimSequence.h"
#include "TWAnimInstance.h"
#include "EngineUtils.h"
#include "Sound/AudioSettings.h"
#include "Sound/SoundSubmix.h"
#include "TWDigGrid.h"
#include "TWCameraPawn.h"
#include "TWExplosionFX.h"
#include "TWGameMode.h"
#include "TWPlayerController.h"
#include "TWUnit.h"
#include "UnrealClient.h"

bool TWCampaignReading(const FTWStoryDirector& Story);

namespace
{
struct FFieldAidReview
{
	bool bStarted = false;
	TSet<FString> Saved;

	void Tick(ATWGameMode& GM)
	{
		const FTWStoryLine* Line = GM.GetStory().GetLine();
		if (Line && Line->Voice == TEXT("V_ch1b_19")) bStarted = true;
		if (!bStarted || Saved.Num() >= 10 || FScreenshotRequest::IsScreenshotRequested()) return;
		ATWUnit* Medic = nullptr;
		ATWUnit* Ivan = nullptr;
		for (ATWUnit* U : GM.GetUnits())
		{
			if (!IsValid(U)) continue;
			if (U->GetStoryName() == TEXT("Медик")) Medic = U;
			if (U->GetStoryName() == TEXT("Иван")) Ivan = U;
		}
		if (!Ivan || !Medic) return;
		for (ATWUnit* U : GM.GetUnits())
		{
			if (!IsValid(U)) continue;
			const bool bTim = U->GetStoryName() == TEXT("Тимофей");
			if (!bTim && U->GetStoryName() != TEXT("Раненый солдат")) continue;
			const FString Prefix = bTim ? TEXT("aid_tim_") : TEXT("aid_rescued_");
			const auto* Mesh = U->FindComponentByClass<USkeletalMeshComponent>();
			const auto* Anim = Mesh ? Cast<UTWAnimInstance>(Mesh->GetAnimInstance()) : nullptr;
			if (!Anim || !Anim->GetCurrent()) continue;
			const float Phase = Anim->GetPhase();
			const FString Clip = Anim->GetCurrent()->GetName();
			FString Stage;
			if (U->IsDowned()) Stage = U->GetTreat01() > 0.4f ? TEXT("bandage") : TEXT("ground");
			else if (Clip.EndsWith(TEXT("GetUp")) && Phase >= 0.25f) Stage = Phase >= 0.73f ? TEXT("rising_late") : TEXT("rising");
			else if (U->HasRegainedFooting() && Saved.Contains(Prefix + TEXT("rising"))) Stage = TEXT("standing");
			const FString Name = Prefix + Stage;
			if (Stage.IsEmpty() || Saved.Contains(Name)) continue;
			const FString Dir = FPaths::ProjectSavedDir() / TEXT("TWShots/Chapter1");
			IFileManager::Get().MakeDirectory(*Dir, true);
			FScreenshotRequest::RequestScreenshot(Dir / (Name + TEXT(".png")), true, false);
			UE_LOG(LogTemp, Display, TEXT("TWFieldAid frame=%s clip=%s phase=%.3f head_z=%.1f distance=%.1f patient_hp=%.3f ivan_hp=%.3f t=%.3f"),
				*Name, *Clip, Phase, Mesh->GetBoneLocation(TEXT("head")).Z - U->GetActorLocation().Z,
				FVector::Dist2D(Medic->GetActorLocation(), U->GetActorLocation()), U->GetHealth01(), Ivan->GetHealth01(), GM.GetWorld()->GetTimeSeconds());
			if (Stage == TEXT("bandage"))
			{
				const USkeletalMeshComponent* MedicMesh = Medic->FindComponentByClass<USkeletalMeshComponent>();
				const auto* MedicAnim = MedicMesh ? Cast<UTWAnimInstance>(MedicMesh->GetAnimInstance()) : nullptr;
				if (MedicAnim && MedicAnim->GetCurrent() && Mesh->GetBoneIndex(TEXT("chest")) != INDEX_NONE)
				{
					const FVector Chest = Mesh->GetBoneLocation(TEXT("chest"));
					for (const FName Hand : { FName(TEXT("hand_l")), FName(TEXT("hand_r")) })
					{
						if (MedicMesh->GetBoneIndex(Hand) == INDEX_NONE) continue;
						const FVector Offset = U->GetActorQuat().UnrotateVector(MedicMesh->GetBoneLocation(Hand) - Chest);
						UE_LOG(LogTemp, Display, TEXT("TWFieldAid contact %s hand=%s clip=%s phase=%.3f along=%.1f side=%.1f above=%.1f"),
							*Name, *Hand.ToString(), *MedicAnim->GetCurrent()->GetName(), MedicAnim->GetPhase(), Offset.X, Offset.Y, Offset.Z);
					}
				}
			}
			Saved.Add(Name);
			return;
		}
	}
};

// Render the chapter's own HUD and master mix against the same fixed-step clock.
struct FChapterReel
{
	TWeakObjectPtr<USoundSubmix> Mix;
	FString Directory;
	uint64 FirstFrame = 0;
	uint64 LastFrame = MAX_uint64;
	int32 Shots = 0;
	bool bDone = false;
	bool bHeardStreetCall = false;

	bool Tick(const FTWStoryDirector& Story, UWorld* World, bool bFieldAid)
	{
		if (bDone) return false;
		const FTWStoryLine* Line = Story.GetLine();
		if (!Mix.IsValid())
		{
			if (!Line || Line->Voice != (bFieldAid ? TEXT("V_ch1b_19") : TEXT("V_ch1b_16_take2"))) return false;
			Mix = Cast<USoundSubmix>(GetDefault<UAudioSettings>()->MasterSubmix.TryLoad());
			if (!Mix.IsValid()) { bDone = true; return false; }
			Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / (bFieldAid ? TEXT("TWShots/FieldAidReel") : TEXT("TWShots/CornerReel")));
			IFileManager::Get().MakeDirectory(*Directory, true);
			FirstFrame = GFrameCounter;
			Mix->StartRecordingOutput(World, 12.f);
		}
		const bool bStreetCall = Line && Line->Voice == TEXT("V_ch1b_22");
		bHeardStreetCall |= bStreetCall;
		if (bFieldAid ? (bHeardStreetCall && !bStreetCall) : !Story.IsCinema())
		{
			Mix->StopRecordingOutput(World, EAudioRecordingExportType::WavFile, bFieldAid ? TEXT("aid_mix") : TEXT("corner_mix"), Directory);
			UE_LOG(LogTemp, Display, TEXT("TW%sReel saved %d frames over %llu ticks at t=%.3f"), bFieldAid ? TEXT("FieldAid") : TEXT("Corner"), Shots, GFrameCounter - FirstFrame, World->GetTimeSeconds());
			bDone = true;
			return true;
		}
		if ((GFrameCounter - FirstFrame) % 2 == 0 && LastFrame != GFrameCounter)
		{
			LastFrame = GFrameCounter;
			FScreenshotRequest::RequestScreenshot(Directory / FString::Printf(TEXT("frame_%04d.png"), Shots++), true, false);
		}
		return true;
	}
};

// Arm on dialogue, then use the effect's creation time so edits to the cut or fade do not move the samples.
struct FDreamFireCapture
{
	int32 Fire = 0;
	int32 Frames = 0;
	float ArmedAt = 0.f;
	float StartedAt = -1.f;

	void Tick(const FTWStoryLine* Line, UWorld* World)
	{
		const float Now = World->GetTimeSeconds();
		int32 Cue = 0;
		if (Line && Line->Voice == TEXT("V_ch3a_07")) Cue = 1;
		if (Line && Line->Voice == TEXT("V_ch3a_08")) Cue = 2;
		if (Cue > Fire)
		{
			Fire = Cue;
			Frames = 0;
			ArmedAt = Now;
			StartedAt = -1.f;
		}
		if (Fire == 0 || Cue == Fire || Frames >= 4) return;
		if (StartedAt < 0.f)
		{
			for (TActorIterator<ATWExplosionFX> It(World); It; ++It)
			{
				const float CreatedAt = Now - It->GetGameTimeSinceCreation();
				if (CreatedAt < ArmedAt) continue;
				StartedAt = CreatedAt;
				break;
			}
			if (StartedAt < 0.f) return;
		}
		const float Elapsed = Now - StartedAt;
		if (Elapsed < 0.40f + Frames * 0.60f || FScreenshotRequest::IsScreenshotRequested()) return;

		const FString Name = FString::Printf(TEXT("fire_%d_%d"), Fire, ++Frames);
		const FString Dir = FPaths::ProjectSavedDir() / TEXT("TWShots/Sofia");
		IFileManager::Get().MakeDirectory(*Dir, true);
		FScreenshotRequest::RequestScreenshot(Dir / (Name + TEXT(".png")), true, false);
		UE_LOG(LogTemp, Display, TEXT("TWSofiaTest %s after ignition %.2fs"), *Name, Elapsed);
	}
};
}

// Follow the chapter's own markers. Use the same unit commands as the controller
// and let every story trigger, dialogue, fight and scene transition run normally.
void ATWHUD::TickChapterPlaytest(ATWGameMode& GM, ATWPlayerController& PC)
{
	static TWeakObjectPtr<ATWHUD> ActiveHUD;
	static FString ReviewMarker, ReviewShot;
	static float ReviewNextInput, ReviewNextReport;
	static float GrenadeShotAt;
	static int32 GrenadeShotIndex;
	enum class EJournalTest { OpenSaved, AwaitWriting, ReadToEnd, Done };
	static EJournalTest JournalTest;
	static float LastJournalDrawDelta;
	static FDreamFireCapture DreamFire;
	static FChapterReel Reel;
	static FFieldAidReview FieldAid;
	static int32 StationDoorLeg;
	static bool bStationDoorCrossed;
	static bool bCrackExitCaptured;
	static int32 YardWalkLeg;
	static float YardWalkDeadline;
	if (ActiveHUD.Get() != this)
	{
		ActiveHUD = this;
		ReviewMarker.Reset();
		ReviewShot.Reset();
		ReviewNextInput = ReviewNextReport = 0.f;
		GrenadeShotAt = 0.f;
		GrenadeShotIndex = 0;
		JournalTest = EJournalTest::OpenSaved;
		LastJournalDrawDelta = 0.f;
		DreamFire = {};
		Reel = {};
		FieldAid = {};
		StationDoorLeg=0;
		bStationDoorCrossed=false;
		bCrackExitCaptured=false;
		YardWalkLeg=0;
		YardWalkDeadline=0.f;
	}
	FTWStoryDirector& Story = GM.GetStory();
	if (Story.GetId() == TEXT("_qa_field_orders"))
	{
		if (Story.IsHoldingForLoading() && GM.IsLoadingDone()) Story.ReleaseLoading();
		if (Story.IsBriefingOpen()) Story.CloseBriefing(GM);
		using EMode = ATWPlayerController::ETargetMode;
		static bool bChecked = false;
		if (!bChecked && PC.CanCommand() && PC.GetSelection().Num() == 1 && PC.GetSelection()[0].IsValid()
			&& PC.GetSelection()[0]->GetUnitClass() == ETWUnitClass::Trapper)
		{
			PC.UseAbility(0);
			const bool bTrap = PC.GetTargetMode() == EMode::Device && PC.GetPendingDevice() == 1;
			PC.UseAbility(1);
			const bool bWire = PC.GetTargetMode() == EMode::Device && PC.GetPendingDevice() == 2;
			PC.UseAbility(1);
			bChecked = bTrap && bWire && PC.GetTargetMode() == EMode::None;
			if (!bChecked) FPlatformMisc::RequestExitWithStatus(false, 1, TEXT("Device selection regression"));
		}
		if (GM.IsMatchOver())
		{
			UE_LOG(LogTemp, Display, TEXT("TWFieldOrders trap, switch, cancel: %s"), bChecked ? TEXT("PASS") : TEXT("FAIL"));
			FPlatformMisc::RequestExitWithStatus(false, bChecked ? 0 : 1, TEXT("TWFieldOrders"));
		}
		return;
	}
	static const bool bCampaign = FParse::Param(FCommandLine::Get(), TEXT("twcampaignwalk"));
	if (bCampaign && !bJournalOpen && TWCampaignReading(Story))
	{
		ReviewMarker.Reset();
		return;
	}
	if ((bCampaign || FParse::Param(FCommandLine::Get(), TEXT("twsophiatest"))) && Story.GetId().StartsWith(TEXT("ch3")))
	{
		static const bool bFastDialogue = FParse::Param(FCommandLine::Get(), TEXT("twsofiafast"));
		if (Story.IsHoldingForLoading() && GM.IsLoadingDone()) Story.ReleaseLoading();
		if (Story.IsBriefingOpen()) Story.CloseBriefing(GM);
		if (GM.IsMatchOver())
		{
			const bool bFinal = Story.GetId() == TEXT("ch3c") && GM.GetWinner() == ETWFaction::QueensDecree;
			UE_LOG(LogTemp, Display, TEXT("TWSofiaTest dialogue pace %s"), bFastDialogue ? TEXT("fast") : TEXT("natural"));
			UE_LOG(LogTemp, Display, TEXT("TWSofiaTest end %s %s"), *Story.GetId(), *Story.DebugState());
			FPlatformMisc::RequestExitWithStatus(false, bFinal ? 0 : 1, TEXT("TWSofiaTest"));
			return;
		}
		static const bool bCaptureFire = FParse::Param(FCommandLine::Get(), TEXT("twsofiafireframes"));
		const FTWStoryLine* Line = Story.GetLine();
		if (bCaptureFire && Story.GetId() == TEXT("ch3a")) DreamFire.Tick(Line, GetWorld());
		if (Line && Line->Duration-Line->TimeLeft > .65f)
		{
			if (!Line->Voice.IsEmpty() && ReviewShot != Line->Voice)
			{
				if (FScreenshotRequest::IsScreenshotRequested()) return;
				ReviewShot = Line->Voice;
				if (ReviewShot == TEXT("V_ch3b_10") || ReviewShot == TEXT("V_ch3b_11")
					|| ReviewShot == TEXT("V_ch3b_12") || ReviewShot == TEXT("V_ch3b_13"))
				{
					int32 Width, Height;
					PC.GetViewportSize(Width, Height);
					int32 Framed = 0;
					for (const ATWUnit* Sister : GM.GetUnits())
					{
						if (!IsValid(Sister) || !Sister->WearsSisterHabit() || !Sister->IsStorySeated()) continue;
						const USkeletalMeshComponent* Rig = Sister->FindComponentByClass<USkeletalMeshComponent>();
						FVector2D Screen;
						if (Rig && PC.ProjectWorldLocationToScreen(Rig->GetSocketLocation(TEXT("head")) + FVector(0, 0, 23), Screen)
							&& Screen.X > .04f * Width && Screen.X < .96f * Width
							&& Screen.Y > .04f * Height && Screen.Y < .8f * Height)
						{
							++Framed;
						}
					}
					UE_LOG(LogTemp, Display, TEXT("TWSofiaTest breakfast %s framed=%d"), *ReviewShot, Framed);
				}
				const FString Dir = FPaths::ProjectSavedDir() / TEXT("TWShots/Sofia");
				IFileManager::Get().MakeDirectory(*Dir, true);
				FScreenshotRequest::RequestScreenshot(Dir / (Line->Voice + TEXT(".png")), true, false);
				return; // Let the renderer capture the full subtitle before skipping.
			}
			if (bFastDialogue) Story.SkipLine();
		}
		const auto& Pointer = Story.GetPointer();
		if (!Pointer.bOn || Story.IsCinema()) { ReviewMarker.Reset(); return; }
		if (!bCampaign && Story.GetId() == TEXT("ch3c") && !bSofiaLoreChecked)
		{
			const auto* Poster=Story.GetLore().FindByPredicate([](const FTWStoryDirector::FLore& Find)
			{ return Find.Entry.Id==SofiaPosterId && Find.Entry.Title==TEXT("Плакат западного перрона"); });
			ATWUnit* Sofia=Story.FindTaggedUnit(TEXT("sofia"));
			const float Now=GetWorld()->GetTimeSeconds();
			if (!Poster || !Sofia || (ReviewMarker==SofiaPosterId && Now>ReviewNextReport))
			{
				UE_LOG(LogTemp, Error, TEXT("TWSofiaTest could not read the station poster"));
				FPlatformMisc::RequestExitWithStatus(false, 1, TEXT("TWSofiaTest"));
				return;
			}
			ATWDigGrid* Grid=GM.EnsureGrid();
			const FVector Approach=Grid->CellToWorld(Grid->WorldToCell(Poster->Position))-FVector(0,40,0);
			if (ReviewMarker!=SofiaPosterId && PC.CanCommand())
			{
				PC.SelectOnly(Sofia);
				Sofia->CommandMoveToSpot(Approach,FVector::ZeroVector);
				Sofia->SetRunOrder(true);
				ReviewMarker=SofiaPosterId;
				ReviewNextReport=Now+30.f;
				UE_LOG(LogTemp,Display,TEXT("TWSofiaTest approach %s from %s to %s"),SofiaPosterId,
					*Sofia->GetActorLocation().ToCompactString(),*Approach.ToCompactString());
			}
			if (!bSofiaAtPoster && ReviewMarker==SofiaPosterId && FVector::Dist2D(Sofia->GetActorLocation(),Approach)<45.f)
			{
				bSofiaAtPoster=true;
				if (auto* Camera=Cast<ATWCameraPawn>(PC.GetPawn())) Camera->FocusOn(Poster->Position);
			}
			return;
		}
		if (!bCampaign && Story.GetId()==TEXT("ch3c") && bSofiaLoreChecked)
		{
			ATWDigGrid* Grid=GM.EnsureGrid();
			ATWUnit* Sofia=Story.FindTaggedUnit(TEXT("sofia"));
			if (!Sofia) return;
			const FVector Here=Sofia->GetActorLocation();
			const float Now=GetWorld()->GetTimeSeconds();
			if (ReviewMarker==SofiaPosterId || ReviewMarker==TEXT("station_poster_return"))
			{
				const FVector Start=Grid->CellToWorld(Grid->GetPlanMark(TEXT('A')));
				if (ReviewMarker==SofiaPosterId)
				{
					Sofia->CommandMoveToSpot(Start,FVector::ZeroVector);
					Sofia->SetRunOrder(true);
					ReviewMarker=TEXT("station_poster_return");
					ReviewNextReport=Now+16.f;
				}
				if (FVector::Dist2D(Here,Start)>40.f)
				{
					if (Now>ReviewNextReport) FPlatformMisc::RequestExitWithStatus(false,1,TEXT("TWSofiaTest station return"));
					return;
				}
				UE_LOG(LogTemp,Display,TEXT("TWSofiaTest walked back to west platform after reading %s"),SofiaPosterId);
				ReviewMarker.Reset();
			}
			if (Story.HasStoryFlag(TEXT("find_family")) && StationDoorLeg<3)
			{
				const FIntPoint Door=Grid->GetPlanMark(TEXT('G'))+FIntPoint(1,3);
				const FVector Gate=Grid->CellToWorld(Door);
				auto OrderLeg=[&](int32 Direction)
				{
					Sofia->CommandMoveToSpot(Gate+FVector(4,Direction*2.f*Grid->CellSize,0),FVector::ZeroVector);
					Sofia->SetRunOrder(true);
					bStationDoorCrossed=false;
					ReviewNextReport=Now+20.f;
				};
				if (StationDoorLeg==0)
				{
					for (int32 Y=-300;Y<=300;Y+=5)
					{
						if (!Grid->PropPushOut(Gate+FVector(4,Y,0),60.f).IsNearlyZero(.01))
						{
							UE_LOG(LogTemp,Error,TEXT("TWSofiaTest 120 cm furniture clearance failed y=%d"),Y);
							FPlatformMisc::RequestExitWithStatus(false,1,TEXT("TWSofiaTest station clearance"));
							return;
						}
					}
					StationDoorLeg=1;
					OrderLeg(1);
					if (auto* Camera=Cast<ATWCameraPawn>(PC.GetPawn())) Camera->FocusOn(Gate);
				}
				if (Grid->WorldToCell(Here)==Door && !bStationDoorCrossed && !FScreenshotRequest::IsScreenshotRequested())
				{
					const FString Dir=FPaths::ProjectSavedDir()/TEXT("TWShots/Sofia");
					IFileManager::Get().MakeDirectory(*Dir,true);
					FScreenshotRequest::RequestScreenshot(Dir/(StationDoorLeg==1?TEXT("station_door_out.png"):TEXT("station_door_back.png")),true,false);
					bStationDoorCrossed=true;
				}
				const int32 Direction=StationDoorLeg==1?1:-1;
				if (FVector::Dist2D(Here,Gate+FVector(4,Direction*2.f*Grid->CellSize,0))<45.f)
				{
					if (!bStationDoorCrossed)
					{
						FPlatformMisc::RequestExitWithStatus(false,1,TEXT("TWSofiaTest missed station door"));
						return;
					}
					if (++StationDoorLeg==2) OrderLeg(-1);
					else UE_LOG(LogTemp,Display,TEXT("TWSofiaTest station doorway crossed both directions; 120 cm furniture clearance passed"));
				}
				if (Now>ReviewNextReport) FPlatformMisc::RequestExitWithStatus(false,1,TEXT("TWSofiaTest blocked at station door"));
				return;
			}
		}
		if (Pointer.Text == ReviewMarker)
		{
			const float Time = GetWorld()->GetTimeSeconds();
			if (Story.GetId() == TEXT("ch3c") && Time > ReviewNextReport)
			{
				ReviewNextReport = Time + 20.f;
				for (const ATWUnit* Actor : GM.GetUnits())
				{
					if (IsValid(Actor) && !Actor->GetStoryName().IsEmpty())
						UE_LOG(LogTemp, Display, TEXT("TWSofiaTest waiting [%s] %s %s active=%d"),
							*Pointer.Text, *Actor->GetStoryName(), *Actor->GetActorLocation().ToCompactString(), Actor->IsActive());
				}
			}
			return;
		}
		for (ATWUnit* Unit : GM.GetUnits())
		{
			if (!IsValid(Unit) || Unit->GetStoryName() != TEXT("Софья") || !Unit->IsActive()) continue;
			PC.SelectOnly(Unit);
			const FVector Goal = Pointer.Unit.IsValid() ? Pointer.Unit->GetActorLocation() : Pointer.Pos;
			Unit->CommandMoveToSpot(Goal, FVector::ZeroVector);
			Unit->SetRunOrder(true);
			ReviewMarker = Pointer.Text;
			ReviewNextReport = GetWorld()->GetTimeSeconds() + 20.f;
			UE_LOG(LogTemp, Display, TEXT("TWSofiaTest order %s %s"), *Story.GetId(), *Pointer.Text);
			break;
		}
		return;
	}
	// Exercise the playable specialist lessons, including their transition through the mess hall.
	if ((bCampaign && (Story.GetId() == TEXT("ch2a") || Story.GetId() == TEXT("ch2b"))) || FParse::Param(FCommandLine::Get(), TEXT("twrangeclass")))
	{
		if (Story.GetId() == TEXT("ch3a"))
		{
			UE_LOG(LogTemp, Display, TEXT("TWRangeClass PASS reached Sophia after closing Ivan's diary"));
			FPlatformMisc::RequestExit(false, TEXT("TWRangeClass"));
			return;
		}
		if (Story.IsHoldingForLoading() && GM.IsLoadingDone()) { Story.ReleaseLoading(); }
		if (Story.IsBriefingOpen()) { Story.CloseBriefing(GM); }
		const float Time = GetWorld()->GetTimeSeconds();
		if (Time < ReviewNextInput) { return; }
		ReviewNextInput = Time + .3f;
		auto CaptureStage = [&](const FString& Stage)
		{
			if (Stage == ReviewShot || FScreenshotRequest::IsScreenshotRequested()) { return; }
			ReviewShot = Stage;
			const FString Folder = FPaths::ProjectSavedDir() / TEXT("TWShots/RangeClass");
			IFileManager::Get().MakeDirectory(*Folder, true);
			FScreenshotRequest::RequestScreenshot(Folder / (Stage + TEXT(".png")), true, false);
		};
		static bool bInspectedBarracks = false;
		const FTWStoryLine* CurrentLine = Story.GetLine();
		if (!bInspectedBarracks && Story.GetId() == TEXT("ch2a") && CurrentLine && CurrentLine->Voice == TEXT("V_ch2a_05"))
		{
			for (const TCHAR* Tag : { TEXT("ivan"), TEXT("rec"), TEXT("bunkmate"), TEXT("squad") })
			{
				const ATWUnit* Soldier = Story.FindTaggedUnit(Tag);
				const USkeletalMeshComponent* Body = Soldier ? Soldier->FindComponentByClass<USkeletalMeshComponent>() : nullptr;
				const UTWAnimInstance* Anim = Body ? Cast<UTWAnimInstance>(Body->GetAnimInstance()) : nullptr;
				const UAnimSequence* Clip = Anim ? Anim->GetCurrent() : nullptr;
				const FString ClipName = GetNameSafe(Clip);
				if (!Clip || Soldier->IsStorySeated() || Soldier->IsStoryTraversing()
					|| ClipName.Contains(TEXT("_Walk")) || ClipName.Contains(TEXT("_Run")))
				{
					UE_LOG(LogTemp, Error, TEXT("TWBarracks FAIL after standing: %s clip=%s"), Tag, *ClipName);
					FPlatformMisc::RequestExitWithStatus(false, 1, TEXT("TWBarracks"));
					return;
				}
				UE_LOG(LogTemp, Display, TEXT("TWBarracks settled %s clip=%s"), Tag, *ClipName);
			}
			CaptureStage(TEXT("after_standing"));
			bInspectedBarracks = true;
		}
		if (Story.GetId() == TEXT("ch2b") && CurrentLine) { CaptureStage(TEXT("mess")); }
		if (bJournalOpen)
		{
			if (JournalClock > 9.f) { CaptureStage(TEXT("diary")); }
			if (JournalClock > 19.f) { ToggleJournal(); }
			return;
		}
		const auto& Pointer = Story.GetPointer();
		if (bCampaign && !Story.IsCinema() && PC.CanCommand() && Story.GetId() == TEXT("ch2a"))
		{
			ATWUnit* Ivan = PC.GetSelection().IsEmpty() ? nullptr : PC.GetSelection()[0].Get();
			if (Ivan && Ivan->GetStoryName() == TEXT("Иван") && Story.GetObjectives().ContainsByPredicate(
				[](const FTWStoryObjective& Objective) { return Objective.State == 0 && Objective.Id == TEXT("rifle"); }))
			{
				for (ATWUnit* Dummy : GM.GetUnits())
				{
					if (!IsValid(Dummy) || !Dummy->IsActive() || Dummy->GetStoryName() != TEXT("Учебная мишень")) continue;
					if (Ivan->GetTargetUnit() != Dummy) Ivan->CommandAttack(Dummy);
					return;
				}
			}
			if (Ivan && Pointer.bOn && Pointer.Unit.IsValid() && Pointer.Unit->RequiresBayonetOrder())
			{
				ATWUnit* Dummy = Pointer.Unit.Get();
				if (ReviewMarker != TEXT("bayonet"))
				{
					PC.UI_Bayonet();
					FVector2D Screen;
					if (PC.ProjectWorldLocationToScreen(Dummy->GetActorLocation() + FVector(0,0,85), Screen) && PC.IssueBayonetAt(Screen))
					{ ReviewMarker = TEXT("bayonet"); UE_LOG(LogTemp, Display, TEXT("TWCampaign issued bayonet order")); }
				}
				return;
			}
		}
		if (!Pointer.bOn || Story.IsCinema()) { return; }
		ATWUnit* Target = Pointer.Unit.Get();
		if (Target && Target->IsPlayerSelectable() && !Target->IsSelected())
		{
			PC.SelectOnly(Target);
			return;
		}
		ATWUnit* Selected = PC.GetSelection().IsEmpty() ? nullptr : PC.GetSelection()[0].Get();
		if (!Selected) { return; }
		const FVector Destination = Target ? Target->GetActorLocation() : Pointer.Pos;
		if (Pointer.Text == TEXT("Рубеж щитовика") && FVector::Dist2D(Selected->GetActorLocation(), Destination) < 140.f)
		{
			if (!Selected->IsBraced()) { PC.UI_Brace(); }
			return;
		}
		if (Pointer.Text == ReviewMarker || Target == Selected) { return; }
		ReviewMarker = Pointer.Text;
		CaptureStage(Pointer.Text);
		UE_LOG(LogTemp, Display, TEXT("TWRangeClass %s %s"), *Selected->GetStoryName(), *Pointer.Text);
		if (bCampaign && Pointer.Text == TEXT("Между мишенями")) { Selected->CommandThrowGrenade(Destination); }
		else if (Pointer.Text == TEXT("Сигнальный рубеж")) { Selected->AbilityFlare(Destination); }
		else if (Pointer.Text == TEXT("Место закладки"))
		{
			Selected->CommandPlaceDevice(4, Destination);
		}
		else if (Pointer.Text == TEXT("Позиция для мешков") || Pointer.Text == TEXT("Пулемётная позиция"))
		{
			const bool bBags = Pointer.Text == TEXT("Позиция для мешков");
			if (bBags) { PC.UI_Sandbags(); } else { PC.UseAbility(2); }
			const FVector2D Footprint = PC.GetPlaceFootprint();
			if (!GM.EnsureGrid()->CanPlaceFootprint(Destination, -90.f, Footprint.X, Footprint.Y))
			{
				UE_LOG(LogTemp, Error, TEXT("TWRangeClass blocked placement: %s"), *Pointer.Text);
				FPlatformMisc::RequestExitWithStatus(false, 1, TEXT("TWRangeClass"));
				return;
			}
			Selected->CommandBuild(Destination, bBags ? uint8(ATWDigGrid::PropSandbags) : ATWUnit::BuildMG, -90.f);
		}
		else if (Pointer.Text == TEXT("Рыхлый грунт")) { Selected->CommandMoveTo(GM.EnsureGrid()->WorldToCell(Destination)); }
		else
		{
			Selected->CommandMoveToSpot(Destination, FVector::ZeroVector);
			if (bCampaign && Pointer.Text == TEXT("Марш-бросок")) Selected->SetRunOrder(true);
		}
		return;
	}
	if (Story.GetId() == TEXT("_qa_journal_takeover"))
	{
		if (JournalTest == EJournalTest::Done) { return; }
		auto FailJournal = [&](const TCHAR* Reason)
		{
			UE_LOG(LogTemp, Error, TEXT("TWJournalTakeover FAIL: %s"), Reason);
			JournalTest = EJournalTest::Done;
			FPlatformMisc::RequestExitWithStatus(false, 1, TEXT("TWJournalTakeover"));
		};
		if (GetWorld()->GetTimeSeconds() > 80.f) { FailJournal(TEXT("timeout")); return; }
		if (Story.IsHoldingForLoading() && GM.IsLoadingDone()) { Story.ReleaseLoading(); }
		if (Story.IsBriefingOpen()) { Story.CloseBriefing(GM); }
		if (JournalTest == EJournalTest::OpenSaved && Story.IsJournalUnlocked() && GetInputLayer(&PC, &GM) == EInputLayer::Base)
		{
			if (!Story.GetJournalWrite().IsEmpty()) { FailJournal(TEXT("script began before manual open")); return; }
			ToggleJournal();
			if (!bJournalOpen || !JournalCache.IsValidIndex(JournalIndex) || JournalCache[JournalIndex].Id != TEXT("old_page"))
			{
				FailJournal(TEXT("expected old_page from normal journal open"));
				return;
			}
			UE_LOG(LogTemp, Display, TEXT("TWJournalTakeover opened old_page, clock=%.3f"), JournalClock);
			JournalTest = EJournalTest::AwaitWriting;
		}
		else if (JournalTest == EJournalTest::AwaitWriting && !PresentedJournalWriteId.IsEmpty())
		{
			if (!bJournalOpen || PresentedJournalWriteId != TEXT("ch1_day") || Story.GetJournalWrite() != PresentedJournalWriteId
				|| !JournalCache.IsValidIndex(JournalIndex) || JournalCache[JournalIndex].Id != PresentedJournalWriteId
				|| !FMath::IsNearlyEqual(JournalClock, LastJournalDrawDelta))
			{
				FailJournal(TEXT("new entry or initial writing clock incorrect"));
				return;
			}
			UE_LOG(LogTemp, Display, TEXT("TWJournalTakeover presented %s index=%d initial_clock=%.4f first_draw_delta=%.4f"),
				*PresentedJournalWriteId, JournalIndex, JournalClock, LastJournalDrawDelta);
			JournalTest = EJournalTest::ReadToEnd;
		}
		else if (JournalTest == EJournalTest::ReadToEnd && JournalClock >= 18.5f)
		{
			ToggleJournal();
			if (bJournalOpen || !Story.GetJournalWrite().IsEmpty()) { FailJournal(TEXT("journal wait still active on close")); return; }
			UE_LOG(LogTemp, Display, TEXT("TWJournalTakeover PASS closed new entry and released journal wait"));
			JournalTest = EJournalTest::Done;
		}
		// DrawJournal follows this hook. Its first animated frame adds exactly this delta to the reset clock.
		LastJournalDrawDelta = GetWorld()->GetDeltaSeconds();
		return;
	}
	if (Story.GetId() == TEXT("ch2a"))
	{
		UE_LOG(LogTemp, Display, TEXT("TWChapterReview arrived ch2a"));
		FPlatformMisc::RequestExit(false, TEXT("TWChapterPlaytest"));
		return;
	}
	if (Story.GetId() != TEXT("ch1a") && Story.GetId() != TEXT("ch1b")
		&& Story.GetId() != TEXT("_qa_route_market") && Story.GetId() != TEXT("_qa_route_east")
		&& Story.GetId() != TEXT("_qa_family_report") && Story.GetId() != TEXT("_qa_recruit_kit")) { return; }
	if (Story.IsHoldingForLoading() && GM.IsLoadingDone()) { Story.ReleaseLoading(); }
	if (Story.IsBriefingOpen()) { Story.CloseBriefing(GM); }
	const float Now = GetWorld()->GetTimeSeconds();
	static const bool bRecordCorner = FParse::Param(FCommandLine::Get(), TEXT("twcornerreel"));
	static const bool bRecordAid = FParse::Param(FCommandLine::Get(), TEXT("twaidreel"));
	const bool bRecording = (bRecordCorner || bRecordAid) && Story.GetId() == TEXT("ch1b") && Reel.Tick(Story, GetWorld(), bRecordAid);
	if (const FTWStoryLine* Line = Story.GetLine(); !bRecording && Line && Line->Duration - Line->TimeLeft > 0.45f
		&& !Line->Voice.IsEmpty() && Line->Voice != ReviewShot)
	{
		ReviewShot = Line->Voice;
		const FString Dir = FPaths::ProjectSavedDir() / TEXT("TWShots/Chapter1");
		IFileManager::Get().MakeDirectory(*Dir, true);
		FScreenshotRequest::RequestScreenshot(Dir / (ReviewShot + TEXT(".png")), true, false);
		if (ReviewShot == TEXT("V_ch1b_17"))
		{
			GrenadeShotAt = Now + 0.5f;
			GrenadeShotIndex = 1;
		}
	}
	if (!bRecording && GrenadeShotIndex > 0 && GrenadeShotIndex <= 6 && Now >= GrenadeShotAt)
	{
		const FString Shot = FPaths::ProjectSavedDir() / TEXT("TWShots/Chapter1")
			/ FString::Printf(TEXT("grenade_%02d.png"), GrenadeShotIndex++);
		FScreenshotRequest::RequestScreenshot(Shot, true, false);
		GrenadeShotAt = Now + 0.5f;
	}
	static const bool bReviewAid = FParse::Param(FCommandLine::Get(), TEXT("twfieldaidtest"));
	if (bReviewAid && Story.GetId() == TEXT("ch1b")) FieldAid.Tick(GM);
	if (bJournalOpen)
	{
		if (JournalClock >= 19.f) { ToggleJournal(); }
		return;
	}
	const auto& Marker = Story.GetPointer();
	if (Now < ReviewNextInput) { return; }
	ReviewNextInput = Now + 0.5f;
	ATWUnit* Ivan = nullptr;
	for (ATWUnit* Unit : GM.GetUnits())
	{
		if (IsValid(Unit) && Unit->IsActive() && Unit->GetStoryName() == TEXT("Иван"))
		{
			Ivan = Unit;
			break;
		}
	}
	if (!Ivan) { return; }
	if (Story.GetId()==TEXT("ch1a") || Story.GetId()==TEXT("ch1b"))
	{
		ATWDigGrid* Grid=GM.EnsureGrid();
		const FIntPoint Lip=Grid->GetPlanMark(TEXT('Y'))+FIntPoint(1,2), Yard=Grid->GetPlanMark(TEXT('Z'));
		const FVector LipPos=Grid->CellToWorld(Lip), YardPos=Grid->CellToWorld(Yard), Here=Ivan->GetActorLocation();
		const bool bFirst=Story.GetId()==TEXT("ch1a");
		const bool bOutside=bFirst && !bCrackExitCaptured && Story.HasStoryFlag(TEXT("heading_to_wardrobe"))
			&& FMath::Abs(Here.X-LipPos.X)<55. && Here.Y>=LipPos.Y-70. && Here.Y<LipPos.Y+90.;
		const bool bYardWalk=!bFirst && YardWalkLeg<3 && Marker.bOn && !Story.IsCinema() && PC.CanCommand();
		if (bOutside || (bYardWalk && YardWalkLeg==0))
		{
			TArray<FIntPoint> Outward,Inward;
			if (!Grid->FindPath(Lip,Yard,Outward,&LipPos,&YardPos) || !Grid->FindPath(Yard,Lip,Inward,&YardPos,&LipPos))
			{
				FPlatformMisc::RequestExitWithStatus(false,1,TEXT("TWChapterPlaytest blocked facade approach"));
				return;
			}
			UE_LOG(LogTemp,Display,TEXT("TWChapterReview %s facade Ivan=%s lip=%s yard=%s route_out=%d route_back=%d"),
				*Story.GetId(),*Here.ToCompactString(),*Lip.ToString(),*Yard.ToString(),Outward.Num(),Inward.Num());
			if (bOutside && !FScreenshotRequest::IsScreenshotRequested())
			{
				const FString Dir=FPaths::ProjectSavedDir()/TEXT("TWShots/Chapter1");
				IFileManager::Get().MakeDirectory(*Dir,true);
				FScreenshotRequest::RequestScreenshot(Dir/TEXT("facade_ch1a_exit.png"),true,false);
				bCrackExitCaptured=true;
			}
		}
		if (bYardWalk)
		{
			if (YardWalkLeg==0)
			{
				PC.SelectOnly(Ivan);
				Ivan->CommandMoveToSpot(LipPos,FVector::ZeroVector);
				Ivan->SetRunOrder(true);
				if (auto* Camera=Cast<ATWCameraPawn>(PC.GetPawn())) Camera->FocusOn(LipPos+FVector(120,-55,0));
				YardWalkLeg=1;
				YardWalkDeadline=Now+16.f;
			}
			else if (FVector::Dist2D(Here,YardWalkLeg==1?LipPos:YardPos)<45. && !FScreenshotRequest::IsScreenshotRequested())
			{
				const FString Dir=FPaths::ProjectSavedDir()/TEXT("TWShots/Chapter1");
				IFileManager::Get().MakeDirectory(*Dir,true);
				FScreenshotRequest::RequestScreenshot(Dir/(YardWalkLeg==1?TEXT("facade_ch1b_lip.png"):TEXT("facade_ch1b_return.png")),true,false);
				UE_LOG(LogTemp,Display,TEXT("TWChapterReview yard walk leg %d reached %s"),YardWalkLeg,*Here.ToCompactString());
				if (++YardWalkLeg==2)
				{
					Ivan->CommandMoveToSpot(YardPos,FVector::ZeroVector);
					Ivan->SetRunOrder(true);
					YardWalkDeadline=Now+16.f;
				}
			}
			if (Now>YardWalkDeadline) FPlatformMisc::RequestExitWithStatus(false,1,TEXT("TWChapterPlaytest facade walk stalled"));
			return;
		}
	}
	if (Now >= ReviewNextReport)
	{
		ReviewNextReport = Now + 18.f;
		UE_LOG(LogTemp, Log, TEXT("TWChapterReview %s Ivan %s marker %s state %s"),
			*Story.GetId(), *GM.EnsureGrid()->WorldToCell(Ivan->GetActorLocation()).ToString(), *Marker.Text, *Story.DebugState());
		if (Story.GetId() == TEXT("ch1b") && Marker.bOn)
		{
			for (ATWUnit* Unit : GM.GetUnits())
			{
				if (IsValid(Unit) && Unit->IsActive() && !Unit->IsCivilian() && Unit->GetFaction() == Ivan->GetFaction())
				{
					UE_LOG(LogTemp, Log, TEXT("TWChapterReview squad %s %s %s"), *Unit->GetName(),
						*Unit->GetStoryName(), *GM.EnsureGrid()->WorldToCell(Unit->GetActorLocation()).ToString());
				}
			}
		}
	}
	if (Story.IsCinema() || !Marker.bOn)
	{
		ReviewMarker.Reset();
		return;
	}
	if (!Ivan->IsSelected()) { PC.SelectOnly(Ivan); }
	ATWUnit* Target = Marker.Unit.Get();
	if (Target == Ivan) { return; }
	const FVector Destination = Target ? Target->GetActorLocation() : Marker.Pos;
	const FString Key = FString::Printf(TEXT("%s/%s/%d"), *Marker.Text,
		*GM.EnsureGrid()->WorldToCell(Destination).ToString(), Target && Target->IsStoneTarget());
	if (Key == ReviewMarker) { return; }
	ReviewMarker = Key;
	UE_LOG(LogTemp, Display, TEXT("TWChapterReview input %s %s"), *Story.GetId(), *Key);
	if (Target && Target->IsStoneTarget()) { Story.ThrowStone(GM, Ivan, Target); }
	else
	{
		Ivan->CommandMoveToSpot(Destination, FVector::ZeroVector);
		Ivan->SetRunOrder(true);
	}
}
#endif
