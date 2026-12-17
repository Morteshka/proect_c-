#include "TWAnimInstance.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimNodeBase.h"
#include "Animation/AnimationPoseData.h"
#include "AnimationRuntime.h"

namespace
{
	float StepTime(float T, float Dt, float Len, bool bLoop)
	{
		if (Len <= KINDA_SMALL_NUMBER)
		{
			return 0.f;
		}
		T += Dt;
		if (bLoop)
		{
			T = FMath::Fmod(T, Len);
			if (T < 0.f)
			{
				T += Len;
			}
			return T;
		}
		return FMath::Clamp(T, 0.f, Len);
	}

	void ExtractPose(const UAnimSequence* Seq, float Time, bool bLoop, FPoseContext& Into)
	{
		FAnimationPoseData Data(Into);
		const FAnimExtractContext Ctx(static_cast<double>(Time), false, FDeltaTimeRecord(), bLoop);
		Seq->GetAnimationPose(Data, Ctx);
	}
}


// Игровой поток


void UTWAnimInstance::Play(UAnimSequence* Anim, bool bLoop, float InBlendTime, float StartTime)
{
	if (!Anim)
	{
		return;
	}
	const float Len = Anim->GetPlayLength();
	if (Cur && InBlendTime > 0.f)
	{
		// новая поверх старой; если переход ещё шёл — «старой» становится текущая смесь (берём ту, что весит больше)
		const bool bKeepPrev = Prev && BlendLeft > 0.f && (BlendLeft / FMath::Max(0.01f, BlendTime)) > 0.5f;
		if (!bKeepPrev)
		{
			Prev = Cur;
			PrevTime = CurTime;
			bPrevLoop = bCurLoop;
			PrevRate = Rate;
		}
		BlendTime = InBlendTime;
		BlendLeft = InBlendTime;
	}
	else
	{
		Prev = nullptr;
		BlendLeft = 0.f;
	}
	Cur = Anim;
	bCurLoop = bLoop;
	CurTime = Len > 0.f ? (bLoop ? FMath::Fmod(FMath::Max(0.f, StartTime), Len) : FMath::Clamp(StartTime, 0.f, Len)) : 0.f;
}

float UTWAnimInstance::GetPhase() const
{
	const float Len = Cur ? Cur->GetPlayLength() : 0.f;
	return Len > KINDA_SMALL_NUMBER ? CurTime / Len : 0.f;
}

void UTWAnimInstance::Advance(float DeltaSeconds)
{
	if (Cur)
	{
		CurTime = StepTime(CurTime, DeltaSeconds * Rate, Cur->GetPlayLength(), bCurLoop);
	}
	if (Prev)
	{
		PrevTime = StepTime(PrevTime, DeltaSeconds * PrevRate, Prev->GetPlayLength(), bPrevLoop);
		BlendLeft -= DeltaSeconds;
		if (BlendLeft <= 0.f)
		{
			BlendLeft = 0.f;
			Prev = nullptr;
		}
	}
}

FAnimInstanceProxy* UTWAnimInstance::CreateAnimInstanceProxy()
{
	return new FTWAnimProxy(this);
}

void UTWAnimInstance::DestroyAnimInstanceProxy(FAnimInstanceProxy* InProxy)
{
	delete static_cast<FTWAnimProxy*>(InProxy);
}


// Прокси


void FTWAnimProxy::PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds)
{
	FAnimInstanceProxy::PreUpdate(InAnimInstance, DeltaSeconds);
	UTWAnimInstance* I = Cast<UTWAnimInstance>(InAnimInstance);
	if (!I)
	{
		return;
	}
	I->Advance(DeltaSeconds);
	GripTarget = I->GripTarget;
	GripWeight = I->GripWeight;
	LeftGripTarget = I->LeftGripTarget;
	LeftGripWeight = I->LeftGripWeight;
	TorsoTilt = I->TorsoTilt;
	CurSeq = I->Cur;
	PrevSeq = I->Prev;
	CurTime = I->CurTime;
	PrevTime = I->PrevTime;
	bCurLoop = I->bCurLoop;
	bPrevLoop = I->bPrevLoop;
	const float A = (PrevSeq && I->BlendTime > 0.f) ? FMath::Clamp(1.f - I->BlendLeft / I->BlendTime, 0.f, 1.f) : 1.f;
	CurWeight = A * A * (3.f - 2.f * A);   // плавный старт и финиш перехода
}

bool FTWAnimProxy::Evaluate(FPoseContext& Output)
{
	const bool bCurOk = CurSeq && !CurSeq->HasAnyFlags(RF_BeginDestroyed);
	const bool bPrevOk = PrevSeq && !PrevSeq->HasAnyFlags(RF_BeginDestroyed) && CurWeight < 0.999f;
	if (!bCurOk)
	{
		if (bPrevOk)
		{
			ExtractPose(PrevSeq, PrevTime, bPrevLoop, Output);
		}
		else
		{
			Output.ResetToRefPose();
		}
		ApplyGrip(Output);
		return true;
	}
	if (!bPrevOk)
	{
		ExtractPose(CurSeq, CurTime, bCurLoop, Output);
		ApplyGrip(Output);
		return true;
	}
	FPoseContext A(Output);
	FPoseContext B(Output);
	ExtractPose(CurSeq, CurTime, bCurLoop, A);
	ExtractPose(PrevSeq, PrevTime, bPrevLoop, B);
	const FAnimationPoseData DA(A);
	const FAnimationPoseData DB(B);
	FAnimationPoseData DO(Output);
	FAnimationRuntime::BlendTwoPosesTogether(DA, DB, CurWeight, DO);
	ApplyGrip(Output);
	return true;
}

void FTWAnimProxy::ApplyGrip(FPoseContext& Output) const
{
	if (!TorsoTilt.IsIdentity())
	{
		FBoneReference SpineBone;
		SpineBone.BoneName = TEXT("spine");
		SpineBone.Initialize(Output.Pose.GetBoneContainer());
		const auto Spine = SpineBone.GetCompactPoseIndex(Output.Pose.GetBoneContainer());
		if (Spine.IsValid())
		{
			FCSPose<FCompactPose> Pose;
			Pose.InitPose(Output.Pose);
			const FQuat Parent = Pose.GetComponentSpaceTransform(Output.Pose.GetParentBoneIndex(Spine)).GetRotation();
			const FQuat Rot = Pose.GetComponentSpaceTransform(Spine).GetRotation();
			Output.Pose[Spine].SetRotation((Parent.Inverse() * TorsoTilt * Rot).GetNormalized());
		}
	}
	if (GripWeight > 0.f) { SolveArm(Output, false, GripTarget, GripWeight); }
	if (LeftGripWeight > 0.f) { SolveArm(Output, true, LeftGripTarget, LeftGripWeight); }
}

void FTWAnimProxy::SolveArm(FPoseContext& Output, bool bLeft, const FVector& Target, float Weight) const
{
	const FBoneContainer& Bones = Output.Pose.GetBoneContainer();
	auto Index = [&Bones](const TCHAR* Name)
	{
		FBoneReference Bone;
		Bone.BoneName = FName(Name);
		Bone.Initialize(Bones);
		return Bone.GetCompactPoseIndex(Bones);
	};
	const auto Upper = Index(bLeft ? TEXT("upperarm_l") : TEXT("upperarm_r"));
	const auto Lower = Index(bLeft ? TEXT("lowerarm_l") : TEXT("lowerarm_r"));
	const auto Hand = Index(bLeft ? TEXT("hand_l") : TEXT("hand_r"));
	if (!Upper.IsValid() || !Lower.IsValid() || !Hand.IsValid()) { return; }
	FCSPose<FCompactPose> Current;
	Current.InitPose(Output.Pose);
	const FTransform S = Current.GetComponentSpaceTransform(Upper), E = Current.GetComponentSpaceTransform(Lower);
	const FVector W = Current.GetComponentSpaceTransform(Hand).GetTranslation();
	const FVector A = S.GetTranslation(), B = E.GetTranslation();
	const FVector Goal = FMath::Lerp(W, Target, Weight);
	const FVector Aim = (Goal-A).GetSafeNormal();
	const double U = FVector::Distance(A,B), L = FVector::Distance(B,W);
	if (Aim.IsNearlyZero() || FMath::Min(U,L)<.1) { return; }
	const double D = FMath::Clamp(FVector::Distance(Goal,A), FMath::Abs(U-L)+.01, U+L-.01);
	const double Along = (U*U-L*L+D*D)/(2.*D);
	FVector Bend = FVector::VectorPlaneProject(B-A,Aim).GetSafeNormal();
	if (Bend.IsNearlyZero()) { Bend = FVector::VectorPlaneProject(FVector::DownVector,Aim).GetSafeNormal(); }
	const FVector Elbow = A + Aim*Along + Bend*FMath::Sqrt(FMath::Max(0.,U*U-Along*Along));
	const FQuat Arm = FQuat::FindBetweenNormals((B-A).GetSafeNormal(),(Elbow-A).GetSafeNormal())*S.GetRotation();
	const FQuat Forearm = FQuat::FindBetweenNormals((W-B).GetSafeNormal(),(A+Aim*D-Elbow).GetSafeNormal())*E.GetRotation();
	const auto Parent = Output.Pose.GetParentBoneIndex(Upper);
	Output.Pose[Upper].SetRotation((Current.GetComponentSpaceTransform(Parent).GetRotation().Inverse()*Arm).GetNormalized());
	Output.Pose[Lower].SetRotation((Arm.Inverse()*Forearm).GetNormalized());
}
