#include "TWCharacterAuthoring.h"
#include "AnimPose.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Engine/SkeletalMesh.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

namespace TWCharacterAuthoring
{
bool BindAtlas(USkeletalMesh& Mesh, UMaterialInterface& Material, bool& bChanged)
{
	bChanged = false;
	auto Slots = Mesh.GetMaterials();
	if (Slots.IsEmpty()) { UE_LOG(LogTemp, Error, TEXT("No material slots on %s"), *Mesh.GetPathName()); return false; }
	for (auto& Slot : Slots)
	{
		if (Slot.MaterialInterface != &Material) { Slot.MaterialInterface = &Material; bChanged = true; }
	}
	if (bChanged)
	{
		Mesh.Modify();
		Mesh.SetMaterials(Slots);
		Mesh.PostEditChange();
		Mesh.MarkPackageDirty();
	}
	return !Mesh.GetMaterials().ContainsByPredicate([&](const FSkeletalMaterial& Slot) { return Slot.MaterialInterface != &Material; });
}

namespace
{
struct FBoneKeys
{
	TArray<FVector3f> Position, Scale;
	TArray<FQuat4f> Rotation;
	void Add(const FTransform& Local)
	{
		Position.Add(FVector3f(Local.GetLocation()));
		Scale.Add(FVector3f(Local.GetScale3D()));
		Rotation.Add(FQuat4f(Local.GetRotation()));
	}
};
FTransform Bone(const FAnimPose& Pose, FName Name)
{
	return UAnimPoseExtensions::GetBonePose(Pose, Name, EAnimPoseSpaces::World);
}
FVector WristCenter(const FAnimPose& Pose)
{
	return (Bone(Pose, TEXT("hand_l")).GetLocation() + Bone(Pose, TEXT("hand_r")).GetLocation()) * .5;
}
bool FitArm(const FAnimPose& Pose, const FString& Side, const FVector& Shift, TMap<FName, FBoneKeys>& Keys, double& Worst)
{
	auto Name = [&Side](const TCHAR* Base) { return FName(FString(Base) + Side); };
	const FName Upper = Name(TEXT("upperarm_")), Lower = Name(TEXT("lowerarm_")), Hand = Name(TEXT("hand_"));
	const FTransform Parent = Bone(Pose, Name(TEXT("clavicle_")));
	FTransform Root = Bone(Pose, Upper), Joint = Bone(Pose, Lower), Tip = Bone(Pose, Hand);
	const FVector Pivot = Root.GetLocation(), Elbow = Joint.GetLocation(), End = Tip.GetLocation();
	const FVector UpperLink = Elbow - Pivot, LowerLink = End - Elbow, Delta = End + Shift - Pivot;
	const double A = UpperLink.Size(), B = LowerLink.Size(), Length = Delta.Size();
	if (FMath::Min3(A,B,Length) < UE_SMALL_NUMBER) return false;
	const FVector Direction = Delta / Length;
	const double Reach = FMath::Min(Length, A + B - .02);
	const double Along = (A*A + Reach*Reach - B*B) / (2.*Reach);
	FVector Bend = UpperLink - Direction * FVector::DotProduct(UpperLink, Direction);
	if (Bend.SquaredLength() < 1.e-8)
	{
		const FVector Pole = FMath::Abs(Direction.Y) < .9 ? FVector::YAxisVector : FVector::ZAxisVector;
		Bend = Pole - Direction * FVector::DotProduct(Pole, Direction);
	}
	const FVector NewElbow = Pivot + Direction * Along + Bend.GetSafeNormal() * FMath::Sqrt(FMath::Max(0.,A*A-Along*Along));
	const FVector NewEnd = Pivot + Direction * Reach;
	Root.SetRotation(FQuat::FindBetweenVectors(UpperLink, NewElbow - Pivot) * Root.GetRotation());
	Joint.SetRotation(FQuat::FindBetweenVectors(LowerLink, NewEnd - NewElbow) * Joint.GetRotation());
	Joint.SetLocation(NewElbow);
	Tip.SetLocation(NewEnd);
	Keys.FindOrAdd(Upper).Add(Root.GetRelativeTransform(Parent));
	Keys.FindOrAdd(Lower).Add(Joint.GetRelativeTransform(Root));
	Keys.FindOrAdd(Hand).Add(Tip.GetRelativeTransform(Joint));
	Worst = FMath::Max(Worst, Length - Reach);
	return true;
}
bool LiftWriting(const FString& Root, const TCHAR* Model, TArray<UPackage*>& Packages)
{
	const FString Prefix = FString::Printf(TEXT("%s/%s/%s/SkeletalMeshes/%s"), *Root, Model, Model, Model);
	auto* Write = LoadObject<UAnimSequence>(nullptr, *(Prefix + TEXT("Civ_SitWrite")));
	auto* Read = LoadObject<UAnimSequence>(nullptr, *(Prefix + TEXT("Civ_SitRead")));
	if (!Write || !Read || !Write->GetDataModel() || Read->GetSkeleton()!=Write->GetSkeleton()) return false;
	auto* Skeleton = Write->GetSkeleton();
	const double Duration = Write->GetPlayLength();
	const int32 Count = Write->GetDataModel()->GetNumberOfKeys();
	if (Count < 2 || Duration <= 0.) return false;
	FAnimPose Start, Reference;
	const FAnimPoseEvaluationOptions Options;
	UAnimPoseExtensions::GetAnimPoseAtTime(Write, 0., Options, Start);
	UAnimPoseExtensions::GetAnimPoseAtTime(Read, 0., Options, Reference);
	TArray<FName> Names;
	UAnimPoseExtensions::GetBoneNames(Start,Names);
	for (const TCHAR* Name : {TEXT("clavicle_l"),TEXT("clavicle_r"),TEXT("upperarm_l"),TEXT("upperarm_r"),
		TEXT("lowerarm_l"),TEXT("lowerarm_r"),TEXT("hand_l"),TEXT("hand_r"),TEXT("pelvis")})
		if (!Names.Contains(FName(Name))) return false;
	const FVector Rest = WristCenter(Reference);
	const FVector Forward = (Rest - Bone(Reference, TEXT("pelvis")).GetLocation()).GetSafeNormal2D();
	if (Forward.IsNearlyZero()) return false;
	const FVector Shift = Rest + Forward * 8. + FVector(0,0,4.) - WristCenter(Start);
	if (Shift.Size() < .3) { UE_LOG(LogTemp, Display, TEXT("TW writing %s already within %.3f cm"), Model,Shift.Size()); return true; }
	double Worst = 0.;
	TMap<FName,FBoneKeys> Tracks;
	for (int32 Frame = 0; Frame < Count; ++Frame)
	{
		FAnimPose Pose;
		UAnimPoseExtensions::GetAnimPoseAtTime(Write, Duration * Frame / (Count-1), Options, Pose);
		if (!FitArm(Pose,TEXT("l"),Shift,Tracks,Worst) || !FitArm(Pose,TEXT("r"),Shift,Tracks,Worst)) return false;
	}
	if (Worst > .5) { UE_LOG(LogTemp, Error, TEXT("TW writing %s hand out of reach %.3f cm"),Model,Worst); return false; }
	const FString BackupDir = FPaths::ProjectSavedDir() / TEXT("ChapterPlaytests/animation_review/writing_before");
	IFileManager::Get().MakeDirectory(*BackupDir,true);
	const FString Source = FPackageName::LongPackageNameToFilename(Write->GetOutermost()->GetName(),FPackageName::GetAssetPackageExtension());
	const FString Backup = BackupDir / FPaths::GetCleanFilename(Source);
	if (!IFileManager::Get().FileExists(*Backup) && IFileManager::Get().Copy(*Backup,*Source,false)!=COPY_OK) return false;
	auto& Controller = Write->GetController();
	Controller.OpenBracket(FText::FromString(TEXT("Lift writing wrists clear of lap")),false);
	bool bOK = true;
	for (auto& Track : Tracks)
		bOK &= Controller.SetBoneTrackKeys(Track.Key,Track.Value.Position,Track.Value.Rotation,Track.Value.Scale,false);
	Controller.CloseBracket(false);
	if (!bOK || Write->GetDataModel()->GetNumberOfKeys()!=Count || FMath::Abs(Duration-Write->GetPlayLength())>.001 || Write->GetSkeleton()!=Skeleton)
		return false;
	Write->MarkPackageDirty();
	Packages.Add(Write->GetOutermost());
	UE_LOG(LogTemp,Display,TEXT("TW writing %s: %d keys %.3f s max reach error %.3f cm"),Model,Count,Duration,Worst);
	return true;
}
}
int32 Run(const FString& Recipe, const FString& Params)
{
	TArray<UPackage*> Dirty;
	if (Recipe == TEXT("writing_hands"))
	{
		FString Root = TEXT("/Game/TunnelWar/Characters");
		FParse::Value(*Params,TEXT("assetroot="),Root);
		for (const TCHAR* Name : {TEXT("SK_Civ_ivan"),TEXT("SK_Civ_ivan19")})
			if (!LiftWriting(Root,Name,Dirty)) { UE_LOG(LogTemp,Error,TEXT("Writing contact failed for %s"),Name); return 1; }
	}
	else if (Recipe == TEXT("bind_character_atlas"))
	{
		FString MeshPath, MaterialPath;
		if (!FParse::Value(*Params,TEXT("mesh="),MeshPath) || !FParse::Value(*Params,TEXT("material="),MaterialPath))
		{ UE_LOG(LogTemp,Error,TEXT("Specify -mesh=/Game/... and -material=/Game/...")); return 2; }
		auto* Mesh = LoadObject<USkeletalMesh>(nullptr,*MeshPath);
		auto* Material = LoadObject<UMaterialInterface>(nullptr,*MaterialPath);
		bool bChanged=false;
		if (!Mesh || !Material || !BindAtlas(*Mesh,*Material,bChanged)) return 1;
		if (bChanged) Dirty.Add(Mesh->GetOutermost());
		UE_LOG(LogTemp,Display,TEXT("TW atlas %s %d slots changed=%d"),*MeshPath,Mesh->GetMaterials().Num(),bChanged);
	}
	else return 2;
	return Dirty.IsEmpty() || UEditorLoadingAndSavingUtils::SavePackages(Dirty,true) ? 0 : 1;
}
}
