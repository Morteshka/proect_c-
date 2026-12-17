#include "TWRagdoll.h"
#include "Engine/SkeletalMesh.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "PhysicsEngine/PhysicsConstraintTemplate.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "UObject/StrongObjectPtr.h"
#include "ReferenceSkeleton.h"
#include "PhysicalMaterials/PhysicalMaterial.h"

namespace
{
	TMap<FName, TStrongObjectPtr<UPhysicsAsset>> GCache;

	struct FRagdollBuilder
	{
		USkeletalMesh* Mesh = nullptr;
		UPhysicsAsset* PA = nullptr;
		UPhysicalMaterial* Flesh = nullptr;   // тело не скользит и не подпрыгивает
		TArray<FTransform> CS;          // позы костей в пространстве компонента (бинд)
		FVector Up = FVector::UpVector;
		FVector Lateral = FVector::RightVector;
		FVector Forward = FVector::ForwardVector;

		int32 Bone(FName N) const { return Mesh->GetRefSkeleton().FindBoneIndex(N); }
		FVector P(FName N) const { const int32 I = Bone(N); return I == INDEX_NONE ? FVector::ZeroVector : CS[I].GetLocation(); }

		/** Масса по частям тела взрослого (кг), всего ~80 кг: таз 12, живот 10, грудь 15, шея 2, голова 5,
		 *  плечо 2.5, предплечье с кистью 2, бедро 9, голень 4.5, стопа 1.2. */
		static float MassOf(FName B)
		{
			const FString N = B.ToString();
			if (N == TEXT("pelvis")) return 12.f;
			if (N == TEXT("spine")) return 10.f;
			if (N == TEXT("chest")) return 15.f;
			if (N == TEXT("neck")) return 2.f;
			if (N == TEXT("head")) return 5.f;
			if (N.StartsWith(TEXT("upperarm"))) return 2.5f;
			if (N.StartsWith(TEXT("lowerarm"))) return 2.f;
			if (N.StartsWith(TEXT("thigh"))) return 9.f;
			if (N.StartsWith(TEXT("calf"))) return 4.5f;
			if (N.StartsWith(TEXT("foot"))) return 1.2f;
			return 2.f;
		}

		USkeletalBodySetup* NewBody(FName B)
		{
			USkeletalBodySetup* BS = NewObject<USkeletalBodySetup>(PA);
			BS->BoneName = B;
			BS->PhysicsType = EPhysicsType::PhysType_Default;
			BS->CollisionTraceFlag = ECollisionTraceFlag::CTF_UseSimpleAsComplex;
			// вес по частям тела, слабое «сопротивление воздуха» (раньше 0.55 — падал как в воде),
			// умеренная вязкость суставов; трение высокое, отскока нет
			BS->DefaultInstance.SetMassOverride(MassOf(B), true);
			BS->DefaultInstance.LinearDamping = 0.08f;
			BS->DefaultInstance.AngularDamping = 1.6f;
			BS->PhysMaterial = Flesh;
			PA->SkeletalBodySetups.Add(BS);
			return BS;
		}

		/** Перевод формы из пространства компонента в пространство кости. */
		FTransform ToBone(FName B, const FTransform& ShapeCS) const
		{
			return ShapeCS.GetRelativeTransform(CS[Bone(B)]);
		}

		void Capsule(FName B, const FVector& A, const FVector& Z, float Radius)
		{
			USkeletalBodySetup* BS = NewBody(B);
			const FVector Dir = (Z - A).GetSafeNormal();
			const float Len = FMath::Max(1.f, FVector::Dist(A, Z) - 2.f * Radius);
			const FTransform T(FRotationMatrix::MakeFromZ(Dir).ToQuat(), (A + Z) * 0.5f);
			const FTransform L = ToBone(B, T);
			FKSphylElem E(Radius, Len);
			E.Center = L.GetLocation();
			E.Rotation = L.Rotator();
			BS->AggGeom.SphylElems.Add(E);
		}

		void Box(FName B, const FVector& Center, float SizeLat, float SizeFwd, float SizeUp)
		{
			USkeletalBodySetup* BS = NewBody(B);
			const FTransform T(FRotationMatrix::MakeFromXY(Lateral, Forward).ToQuat(), Center);
			const FTransform L = ToBone(B, T);
			FKBoxElem E(SizeLat, SizeFwd, SizeUp);
			E.Center = L.GetLocation();
			E.Rotation = L.Rotator();
			BS->AggGeom.BoxElems.Add(E);
		}

		void Sphere(FName B, const FVector& Center, float Radius)
		{
			USkeletalBodySetup* BS = NewBody(B);
			FKSphereElem E(Radius);
			E.Center = ToBone(B, FTransform(Center)).GetLocation();
			BS->AggGeom.SphereElems.Add(E);
		}

		/**
		 * Сустав Child->Parent. Ось скручивания (X) — вдоль кости ребёнка, ось Y — поперёк тела.
		 * Для шарниров (колено, локоть) BendDeg сдвигает «ноль» сустава в сторону естественного сгиба,
		 * тогда симметричный предел Swing2 даёт диапазон [Bend - S2, Bend + S2] — в обратную сторону почти не гнётся.
		 */
		void Joint(FName Child, FName Parent, const FVector& TwistDir, float S1, float S2, float Twist,
			float BendDeg = 0.f, const FVector& BendToward = FVector::ZeroVector)
		{
			const int32 IC = Bone(Child), IP = Bone(Parent);
			if (IC == INDEX_NONE || IP == INDEX_NONE)
			{
				return;
			}
			const FVector X = TwistDir.GetSafeNormal();
			const FQuat JointRot = FRotationMatrix::MakeFromXY(X, Lateral).ToQuat();
			const FVector JointPos = CS[IC].GetLocation();
			FQuat Frame2Rot = JointRot;
			if (BendDeg != 0.f)
			{
				const FVector Axis = (FVector::CrossProduct(X, Lateral).IsNearlyZero() ? Lateral : JointRot.GetAxisY());
				const FQuat Plus(Axis, FMath::DegreesToRadians(BendDeg));
				const FQuat Minus(Axis, -FMath::DegreesToRadians(BendDeg));
				const FQuat Bend = (FVector::DotProduct(Plus.RotateVector(X), BendToward) >= FVector::DotProduct(Minus.RotateVector(X), BendToward)) ? Plus : Minus;
				Frame2Rot = Bend * JointRot;
			}
			UPhysicsConstraintTemplate* CT = NewObject<UPhysicsConstraintTemplate>(PA);
			FConstraintInstance& CI = CT->DefaultInstance;
			CI.JointName = Child;
			CI.ConstraintBone1 = Child;
			CI.ConstraintBone2 = Parent;
			CI.SetRefFrame(EConstraintFrame::Frame1, FTransform(JointRot, JointPos).GetRelativeTransform(CS[IC]));
			CI.SetRefFrame(EConstraintFrame::Frame2, FTransform(Frame2Rot, JointPos).GetRelativeTransform(CS[IP]));
			CI.SetLinearXLimit(ELinearConstraintMotion::LCM_Locked, 0.f);
			CI.SetLinearYLimit(ELinearConstraintMotion::LCM_Locked, 0.f);
			CI.SetLinearZLimit(ELinearConstraintMotion::LCM_Locked, 0.f);
			CI.SetAngularSwing1Limit(EAngularConstraintMotion::ACM_Limited, S1);
			CI.SetAngularSwing2Limit(EAngularConstraintMotion::ACM_Limited, S2);
			CI.SetAngularTwistLimit(EAngularConstraintMotion::ACM_Limited, Twist);
			CI.SetDisableCollision(true);
			// у пределов нет «отскока»: конечность упирается и останавливается, а не пружинит обратно
			CI.ProfileInstance.ConeLimit.Restitution = 0.f;
			CI.ProfileInstance.TwistLimit.Restitution = 0.f;
			PA->ConstraintSetup.Add(CT);
		}

		UPhysicsAsset* Build()
		{
			static const FName Need[] = { TEXT("pelvis"), TEXT("spine"), TEXT("chest"), TEXT("neck"), TEXT("head"),
				TEXT("upperarm_l"), TEXT("lowerarm_l"), TEXT("hand_l"), TEXT("upperarm_r"), TEXT("lowerarm_r"), TEXT("hand_r"),
				TEXT("thigh_l"), TEXT("calf_l"), TEXT("foot_l"), TEXT("thigh_r"), TEXT("calf_r"), TEXT("foot_r") };
			for (const FName& N : Need)
			{
				if (Bone(N) == INDEX_NONE)
				{
					return nullptr;
				}
			}
			const FReferenceSkeleton& Ref = Mesh->GetRefSkeleton();
			const TArray<FTransform>& Local = Ref.GetRefBonePose();
			CS.SetNum(Ref.GetNum());
			for (int32 i = 0; i < Ref.GetNum(); ++i)
			{
				const int32 Par = Ref.GetParentIndex(i);
				CS[i] = Par == INDEX_NONE ? Local[i] : Local[i] * CS[Par];
			}
			Up = (P("head") - P("pelvis")).GetSafeNormal();
			Lateral = (P("thigh_r") - P("thigh_l"));
			Lateral = (Lateral - Up * FVector::DotProduct(Lateral, Up)).GetSafeNormal();
			// модели смотрят вдоль +Y компонента
			Forward = FVector(0.f, 1.f, 0.f);
			Forward = (Forward - Up * FVector::DotProduct(Forward, Up) - Lateral * FVector::DotProduct(Forward, Lateral)).GetSafeNormal();

			PA = NewObject<UPhysicsAsset>(GetTransientPackage(), *FString::Printf(TEXT("PA_Ragdoll_%s"), *Mesh->GetName()));
			Flesh = NewObject<UPhysicalMaterial>(PA, TEXT("PM_TWFlesh"));
			Flesh->Friction = 1.1f;
			Flesh->Restitution = 0.f;
			Flesh->bOverrideFrictionCombineMode = true;
			Flesh->FrictionCombineMode = EFrictionCombineMode::Max;
			Flesh->bOverrideRestitutionCombineMode = true;
			Flesh->RestitutionCombineMode = EFrictionCombineMode::Min;

			const FVector Hips = (P("thigh_l") + P("thigh_r")) * 0.5f;
			const float HipW = FVector::Dist(P("thigh_l"), P("thigh_r"));
			const FVector Pel = P("pelvis"), Spi = P("spine"), Che = P("chest"), Nec = P("neck"), Hea = P("head");

			Box(TEXT("pelvis"), (Pel + Hips) * 0.5f, HipW + 16.f, 21.f, FMath::Max(14.f, FVector::Dist(Pel, Hips) + 12.f));
			Box(TEXT("spine"), (Spi + Che) * 0.5f, HipW + 12.f, 19.f, FMath::Max(10.f, FVector::Dist(Spi, Che)));
			Box(TEXT("chest"), (Che + Nec) * 0.5f - Up * 1.f, HipW + 18.f, 22.f, FMath::Max(12.f, FVector::Dist(Che, Nec) + 2.f));
			// шея — отдельное тело, голова качается на ней, а не на груди
			Capsule(TEXT("neck"), Nec, Hea, 5.0f);
			Sphere(TEXT("head"), Hea + Up * 9.f, 11.5f);
			for (const TCHAR* S : { TEXT("l"), TEXT("r") })
			{
				const FName UA(*FString::Printf(TEXT("upperarm_%s"), S)), LA(*FString::Printf(TEXT("lowerarm_%s"), S)), HA(*FString::Printf(TEXT("hand_%s"), S));
				const FName TH(*FString::Printf(TEXT("thigh_%s"), S)), CA(*FString::Printf(TEXT("calf_%s"), S)), FO(*FString::Printf(TEXT("foot_%s"), S));
				Capsule(UA, P(UA), P(LA), 5.5f);
				const FVector Hand = P(HA) + (P(HA) - P(LA)).GetSafeNormal() * 8.f;
				Capsule(LA, P(LA), Hand, 4.6f);
				Capsule(TH, P(TH), P(CA), 7.5f);
				Capsule(CA, P(CA), P(FO), 6.0f);
				Box(FO, P(FO) + Forward * 6.f - Up * 3.f, 10.f, 24.f, 8.f);
			}

			// суставы
			Joint(TEXT("spine"), TEXT("pelvis"), Spi - Pel, 14.f, 24.f, 10.f);
			Joint(TEXT("chest"), TEXT("spine"), Che - Spi, 14.f, 22.f, 10.f);
			// шея и голова: вперёд гнётся больше, чем назад (смещение «нуля» к груди), повороты — в пределах человеческих
			Joint(TEXT("neck"), TEXT("chest"), Hea - Nec, 14.f, 22.f, 22.f, 8.f, Forward);
			Joint(TEXT("head"), TEXT("neck"), Hea - Nec + Up * 4.f, 16.f, 24.f, 24.f, 8.f, Forward);
			for (const TCHAR* S : { TEXT("l"), TEXT("r") })
			{
				const FName UA(*FString::Printf(TEXT("upperarm_%s"), S)), LA(*FString::Printf(TEXT("lowerarm_%s"), S)), HA(*FString::Printf(TEXT("hand_%s"), S));
				const FName TH(*FString::Printf(TEXT("thigh_%s"), S)), CA(*FString::Printf(TEXT("calf_%s"), S)), FO(*FString::Printf(TEXT("foot_%s"), S));
				Joint(UA, TEXT("chest"), P(LA) - P(UA), 62.f, 70.f, 30.f);
				Joint(LA, UA, P(HA) - P(LA), 6.f, 70.f, 20.f, 70.f, Forward);         // локоть
				Joint(TH, TEXT("pelvis"), P(CA) - P(TH), 26.f, 58.f, 10.f, 22.f, Forward);
				Joint(CA, TH, P(FO) - P(CA), 4.f, 68.f, 6.f, 66.f, -Forward);        // колено
				Joint(FO, CA, Forward, 12.f, 28.f, 8.f);
			}

			PA->UpdateBodySetupIndexMap();
			PA->UpdateBoundsBodiesArray();
			for (int32 i = 0; i < PA->SkeletalBodySetups.Num(); ++i)
			{
				for (int32 j = i + 1; j < PA->SkeletalBodySetups.Num(); ++j)
				{
					PA->DisableCollision(i, j);
				}
			}
			return PA;
		}
	};
}

UPhysicsAsset* TWRagdoll::GetOrBuild(USkeletalMesh* Mesh)
{
	if (!Mesh)
	{
		return nullptr;
	}
	const FName Key = Mesh->GetFName();
	if (TStrongObjectPtr<UPhysicsAsset>* Found = GCache.Find(Key))
	{
		return Found->Get();
	}
	FRagdollBuilder B;
	B.Mesh = Mesh;
	UPhysicsAsset* PA = B.Build();
	GCache.Add(Key, TStrongObjectPtr<UPhysicsAsset>(PA));
	return PA;
}
