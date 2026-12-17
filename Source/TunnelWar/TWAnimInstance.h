// Предыдущий клип нужен до конца BlendTime, иначе новая поза появится скачком

#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimInstanceProxy.h"
#include "TWAnimInstance.generated.h"

class UAnimSequence;
class UTWAnimInstance;

/** Рабочий поток читает снимок кадра, пока игровой поток уже готовит следующую позу */
struct FTWAnimProxy : public FAnimInstanceProxy
{
	FTWAnimProxy() = default;
	explicit FTWAnimProxy(UAnimInstance* InInstance) : FAnimInstanceProxy(InInstance) {}

	virtual void PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds) override;
	virtual bool Evaluate(FPoseContext& Output) override;

	const UAnimSequence* CurSeq = nullptr;
	const UAnimSequence* PrevSeq = nullptr;
	float CurTime = 0.f, PrevTime = 0.f;
	bool bCurLoop = true, bPrevLoop = true;
	float CurWeight = 1.f;   // вес новой анимации (1 — переход закончен)
	FVector GripTarget = FVector::ZeroVector;
	float GripWeight = 0.f;
	FVector LeftGripTarget = FVector::ZeroVector;
	float LeftGripWeight = 0.f;
	FQuat TorsoTilt = FQuat::Identity;
	void ApplyGrip(FPoseContext& Output) const;
	void SolveArm(FPoseContext& Output, bool bLeft, const FVector& Target, float Weight) const;
};

UCLASS(Transient, NotBlueprintable)
class TUNNELWAR_API UTWAnimInstance : public UAnimInstance
{
	GENERATED_BODY()

public:
	/** Сменить анимацию: прежняя доигрывает и тает за BlendTime. StartTime — с какого места начать новую. */
	void Play(UAnimSequence* Anim, bool bLoop, float BlendTime, float StartTime = 0.f);
	void SetRate(float InRate) { Rate = InRate; }
	void SetPosition(float InTime) { CurTime = InTime; }
	float GetPosition() const { return CurTime; }
	void SetGrip(const FVector& Target, float Weight) { GripTarget = Target; GripWeight = Weight; }
	void SetLeftGrip(const FVector& Target, float Weight) { LeftGripTarget = Target; LeftGripWeight = Weight; }
	void SetTorsoTilt(const FQuat& Tilt) { TorsoTilt = Tilt; }
	/** Доля пройденного цикла (0..1) — для стыковки шагов ходьба <-> бег. */
	float GetPhase() const;
	bool HasAnim() const { return Cur != nullptr; }
	bool IsBlending() const { return Prev != nullptr && BlendLeft > 0.f; }
	UAnimSequence* GetCurrent() const { return Cur; }

	/** Продвинуть время (из прокси, раз в кадр анимации). */
	void Advance(float DeltaSeconds);

protected:
	virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override;
	virtual void DestroyAnimInstanceProxy(FAnimInstanceProxy* InProxy) override;

private:
	friend struct FTWAnimProxy;
	FVector GripTarget = FVector::ZeroVector;
	float GripWeight = 0.f;
	FVector LeftGripTarget = FVector::ZeroVector;
	float LeftGripWeight = 0.f;
	FQuat TorsoTilt = FQuat::Identity;

	UPROPERTY(Transient)
	TObjectPtr<UAnimSequence> Cur;
	UPROPERTY(Transient)
	TObjectPtr<UAnimSequence> Prev;

	float CurTime = 0.f, PrevTime = 0.f;
	float Rate = 1.f, PrevRate = 1.f;
	float BlendTime = 0.2f, BlendLeft = 0.f;
	bool bCurLoop = true, bPrevLoop = true;
};
