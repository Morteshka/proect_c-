#include "TWTrainRoofPlaytest.h"

#if !UE_BUILD_SHIPPING
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "TWDigGrid.h"
#include "TWTrain.h"

namespace
{
// An independent camera samples the actual level without interrupting boarding or changing the player's view.
bool CaptureCoach(ATWDigGrid& Grid, const USceneComponent& Car, const FString& File, bool bClosed)
{
	constexpr int32 Width=1152, Height=648;
	auto* Target=UKismetRenderingLibrary::CreateRenderTarget2D(&Grid,Width,Height,RTF_RGBA16f);
	if (!Target) return false;
	auto* Camera=NewObject<USceneCaptureComponent2D>(&Grid);
	Camera->bCaptureEveryFrame=false;
	Camera->bCaptureOnMovement=false;
	Camera->CaptureSource=ESceneCaptureSource::SCS_BaseColor;
	Camera->TextureTarget=Target;
	Camera->FOVAngle=bClosed ? 60.f : 57.f;
	const FVector Focus=Car.GetComponentLocation()+FVector(0,0,bClosed ? 340.f : 201.f);
	const FVector Eye=Focus+(bClosed ? FVector(0,0,1010) : FVector(135,780,340));
	Camera->SetWorldLocationAndRotation(Eye,bClosed ? FRotator(-90,-90,0) : (Focus-Eye).Rotation());
	Camera->RegisterComponent();
	Camera->CaptureScene();
	// Export the same surface textures and silhouettes under fixed inspection lighting.
	// Independent scene captures do not share the main viewport's exposure and light history.
	TArray<FLinearColor> Albedo, Normals;
	const bool bReadColor=UKismetRenderingLibrary::ReadRenderTargetRaw(&Grid,Target,Albedo,false);
	Camera->CaptureSource=ESceneCaptureSource::SCS_Normal;
	Camera->CaptureScene();
	const bool bReadNormals=UKismetRenderingLibrary::ReadRenderTargetRaw(&Grid,Target,Normals,false);
	Camera->DestroyComponent();
	UKismetRenderingLibrary::ReleaseRenderTarget2D(Target);
	if (!bReadColor || !bReadNormals || Albedo.Num()!=Width*Height || Normals.Num()!=Albedo.Num()) return false;
	const FVector LightDirection=FVector(-.45,.55,.72).GetSafeNormal();
	TArray<FColor> Pixels;
	Pixels.SetNumUninitialized(Albedo.Num());
	for (int32 I=0; I<Pixels.Num(); ++I)
	{
		const FLinearColor& N=Normals[I];
		const double Incidence=FVector::DotProduct(FVector(N.R,N.G,N.B),LightDirection);
		FLinearColor Lit=Albedo[I]*(.65f+.85f*FMath::Max(0.f,float(Incidence)));
		Lit.A=1.f;
		Pixels[I]=Lit.ToFColorSRGB();
	}
	TArray64<uint8> Encoded;
	FImageUtils::PNGCompressImageArray(Width,Height,Pixels,Encoded);
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(File),true);
	return !Encoded.IsEmpty() && FFileHelper::SaveArrayToFile(Encoded,*File);
}
}

FString FTWTrainRoofPlaytest::Observe(ATWDigGrid& Grid, const FString& Folder, FMeshBlocks MeshBlocks)
{
	if (IsComplete()) return {};
	const FIntPoint Berth=Grid.GetPlanMark(TEXT('N'))-FIntPoint(0,1);
	const USceneComponent* Car=Grid.GetStoryTrainBody(Berth);
	FVector Sill;
	if (!Car || !Grid.GetStoryTrainDoor(Berth,Sill)) return TEXT("missing exterior coach at final platform");
	TArray<UProceduralMeshComponent*,TInlineAllocator<4>> Parts;
	UProceduralMeshComponent* Leaf=nullptr;
	for (USceneComponent* Child : Car->GetAttachChildren())
	{
		auto* Part=Cast<UProceduralMeshComponent>(Child);
		if (!Part || !Part->IsVisible() || Part->bHiddenInGame) continue;
		Parts.Add(Part);
		if (Part->ComponentHasTag(TEXT("StoryCoachSlidingLeaf"))) Leaf=Part;
	}
	if (!Leaf) return TEXT("missing visible side door on final coach");
	const bool bClosed=bOpenCaptured;
	if (!bClosed)
	{
		if (!Grid.IsStoryTrainStopped(Berth)) return {};
		if (Leaf->GetRelativeLocation().X<140.) return TEXT("parked coach door did not fully open");
		ParkedSill=Sill;
	}
	else
	{
		if (FVector::Dist2D(ParkedSill,Sill)>.5) return TEXT("coach left before verification of fully closed roof and door");
		if (FMath::Abs(Leaf->GetRelativeLocation().X)>.01) return {};
	}
	auto Blocks=[&](FVector From, FVector To)
	{
		const FTransform Transform=Car->GetComponentTransform();
		From=Transform.TransformPosition(From*TWTrain::StoryScale);
		To=Transform.TransformPosition(To*TWTrain::StoryScale);
		for (UProceduralMeshComponent* Part : Parts)
			if (MeshBlocks(*Part,From,To)) return true;
		return false;
	};
	// Keep rays within the top plate's height. Lower walls or the coach floor must not count as a roof.
	int32 RoofSamples=0;
	for (int32 X=-260; X<=260; X+=20)
	{
		for (int32 Y=-66; Y<=66; Y+=11)
		{
			if (!Blocks(FVector(X,Y,251),FVector(X,Y,244)))
				return FString::Printf(TEXT("exposed coach roof at x=%d y=%d door closed=%d"),X,Y,bClosed);
			++RoofSamples;
		}
	}
	// Stop inside the near side of the opening. The wall on the opposite side should never intercept these rays.
	for (int32 X : {-35,0,35})
	{
		for (int32 Z : {91,134,176,208})
		{
			if (Blocks(FVector(X,95,Z),FVector(X,38,Z))!=bClosed)
				return FString::Printf(TEXT("coach side aperture mismatch at x=%d z=%d door closed=%d"),X,Z,bClosed);
		}
	}
	const FString File=Folder/(bClosed ? TEXT("roof_02_closed_top.png") : TEXT("roof_01_open_side.png"));
	if (!CaptureCoach(Grid,*Car,File,bClosed)) return TEXT("failed to capture exterior coach roof inspection");
	if (bClosed) bClosedCaptured=true;
	else bOpenCaptured=true;
	UE_LOG(LogTemp,Display,TEXT("TWTrainRoofTest door=%s roof_hits=%d/%d side_hits=%d/12 sill_motion_cm=%.2f view=material_inspection file=%s"),
		bClosed?TEXT("closed"):TEXT("open"),RoofSamples,RoofSamples,bClosed?12:0,FVector::Dist2D(ParkedSill,Sill),*File);
	return {};
}
#endif
