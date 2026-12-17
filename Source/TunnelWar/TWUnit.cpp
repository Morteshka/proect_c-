#include "TWUnit.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "TWPerf.h"
#include "TWDigGrid.h"
#include "TWGameMode.h"
#include "TWMeshBuilder.h"
#include "ProceduralMeshComponent.h"
#include "Components/BoxComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture2D.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "TWRagdoll.h"
#include "TWGrenade.h"
#include "TWFieldProps.h"
#include "EngineUtils.h"
#include "Components/PoseableMeshComponent.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "Misc/PackageName.h"
#include "TWBarkLines.h"
#include "TWAnimInstance.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"
#include "TWPairScenes.h"
#include "TWSettings.h"
#include "Engine/Texture.h"
#if WITH_EDITOR
#include "TextureCompiler.h"
#endif

namespace
{
	// С111: механика оружия у толпы — не чаще раза в окно на всё поле (0 — затвор после выстрела, 1 — перезарядка)
	bool TWMechGate(int32 Kind)
	{
		static double Last[2] = { -10.0, -10.0 };
		const double Gap[2] = { 0.09, 0.3 };
		const double Now = FPlatformTime::Seconds();
		if (Now - Last[Kind] < Gap[Kind])
		{
			return false;
		}
		Last[Kind] = Now;
		return true;
	}

	// Все "вариантные" кости человеческих моделей: H_/C_/P_<класс>, особые детали и оружие
	const TCHAR* GClassSuffixes[] = { TEXT("soldier"), TEXT("officer"), TEXT("medic"), TEXT("engineer"), TEXT("banner"), TEXT("trapper"), TEXT("shield") };
	const TCHAR* GWeaponBones[] = { TEXT("rifle_r"), TEXT("shotgun_r"), TEXT("pistol_r"), TEXT("halberd_r"), TEXT("shield_l") };

	// Скорость шага анимации ходьбы при PlayRate = 1 (см/с) — из параметров генератора моделей
	constexpr float HumanWalkAnimSpeed = 207.f;
	constexpr float OrcWalkAnimSpeed = 125.f;   // шаркающая походка гуля
	constexpr float DigSpeedScale = 0.45f;      // копание медленнее: порода тяжёлая
	constexpr float DigStrikeTime = 0.62f;      // момент удара кирки в анимации копания (цикл 1 с)
	constexpr float StoryKitGripTime = 30.f / 30.f;  // authored contact in Civ_Equip at frame 30
	constexpr float LootPryEnd = 2.6f, LootTossEnd = 3.4f, LootRummageEnd = 5.3f, LootDone = 6.2f;   // ящик: ломик, крышка, порыться, в карман
	constexpr float LootLand = LootPryEnd + 0.8f * 0.95f;   // крышка коснулась пола (Loot_Toss 0.8 с)
	constexpr float WallClearance = 58.f;       // от края клетки до бойца у неровной стены (выпуклость скалы ~40 см + тело)

	const TCHAR* PickRandom(std::initializer_list<const TCHAR*> List)
	{
		const int32 N = static_cast<int32>(List.size());
		return *(List.begin() + FMath::RandRange(0, N - 1));
	}

	UMaterialInstanceDynamic* MakeStoryCharacterMaterial(USkeletalMeshComponent& Mesh, bool bCivilianPalette = false)
	{
		static TWeakObjectPtr<UMaterialInterface> ShadowMaterial;
		static TWeakObjectPtr<UMaterialInterface> DyedMaterial;
		TWeakObjectPtr<UMaterialInterface>& Cached = bCivilianPalette ? DyedMaterial : ShadowMaterial;
		UMaterialInterface* Material = Cached.Get();
		if (!Material)
		{
			Material = LoadObject<UMaterialInterface>(nullptr,
				bCivilianPalette ? TEXT("/Game/TunnelWar/CharacterShared/M_CivilianCloth.M_CivilianCloth")
				                 : TEXT("/Game/TunnelWar/CharacterShared/M_StoryShadow.M_StoryShadow"));
			Cached = Material;
		}
		if (!Material)
		{
			return nullptr;
		}
		UMaterialInstanceDynamic* Instance = UMaterialInstanceDynamic::Create(Material, &Mesh);
		for (int32 Slot = 0; Slot < Mesh.GetNumMaterials(); ++Slot)
		{
			Mesh.SetMaterial(Slot, Instance);
		}
		return Instance;
	}

	void BindCharacterAtlas(USkeletalMeshComponent& Mesh)
	{
		// Earlier Interchange packages stored the generic glTF material instead of the shared atlas.
		static TWeakObjectPtr<UMaterialInterface> Cached;
		if (!Cached.IsValid())
		{
			Cached = LoadObject<UMaterialInterface>(nullptr,
				TEXT("/Game/TunnelWar/CharacterShared/M_TWCharacter.M_TWCharacter"));
		}
		if (UMaterialInterface* Atlas = Cached.Get())
		{
			for (int32 Slot = 0; Slot < Mesh.GetNumMaterials(); ++Slot) { Mesh.SetMaterial(Slot, Atlas); }
		}
	}

	void LowerStoryLimb(const FReferenceSkeleton& Ref, TArray<FTransform>& Pose, FName Joint, FName Tip, double Height)
	{
		const int32 Parent = Ref.FindBoneIndex(Joint);
		const int32 Child = Ref.FindBoneIndex(Tip);
		if (Parent == INDEX_NONE || Child == INDEX_NONE || Pose[Child].GetLocation().Z <= Height)
		{
			return;
		}
		const FVector Pivot = Pose[Parent].GetLocation();
		const FVector Original = Pose[Child].GetLocation() - Pivot;
		const double Length = Original.Size();
		const FVector Flat = Original.GetSafeNormal2D();
		if (Flat.IsNearlyZero())
		{
			return;
		}

		const double Drop = FMath::Clamp(Height - Pivot.Z, -Length * 0.82, Length * 0.82);
		const FVector Grounded = Flat * FMath::Sqrt(FMath::Square(Length) - FMath::Square(Drop)) + FVector(0, 0, Drop);
		const FQuat Rotate = FQuat::FindBetweenVectors(Original, Grounded);
		for (int32 Bone = Parent; Bone < Pose.Num(); ++Bone)
		{
			if (Bone == Parent || Ref.BoneIsChildOf(Bone, Parent))
			{
				Pose[Bone].SetLocation(Pivot + Rotate.RotateVector(Pose[Bone].GetLocation() - Pivot));
				Pose[Bone].SetRotation(Rotate * Pose[Bone].GetRotation());
			}
		}
	}
}

int32 ATWUnit::NextGhoulArmed = -1;

ATWUnit::ATWUnit()
{
	PrimaryActorTick.bCanEverTick = true;
	AutoPossessAI = EAutoPossessAI::Disabled;
	AutoPossessPlayer = EAutoReceiveInput::Disabled;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	ClickBox = CreateDefaultSubobject<UBoxComponent>(TEXT("ClickBox"));
	ClickBox->SetupAttachment(Root);
	ClickBox->SetBoxExtent(FVector(40.f, 40.f, 95.f));
	ClickBox->SetRelativeLocation(FVector(0, 0, 95));
	ClickBox->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	ClickBox->SetCollisionResponseToAllChannels(ECR_Ignore);
	ClickBox->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
	ClickBox->SetGenerateOverlapEvents(false);

	Body = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Body"));
	Body->SetupAttachment(Root);
	Body->SetRelativeRotation(FRotator(0.f, -90.f, 0.f)); // модели смотрят вдоль +Y, юнит — вдоль +X
	Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Body->SetGenerateOverlapEvents(false);
	Body->SetCanEverAffectNavigation(false);
	Body->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
	Body->bEnableUpdateRateOptimizations = true;
	Body->SetAnimationMode(EAnimationMode::AnimationBlueprint);   // свой C++-экземпляр с плавными переходами
	Body->AnimClass = UTWAnimInstance::StaticClass();
	Body->SetReceivesDecals(false);   // копоть взрывов — на полу, не на бойцах

	SelectionRing = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("SelectionRing"));
	SelectionRing->SetupAttachment(Root);
	SelectionRing->SetRelativeLocation(FVector(0, 0, 3));
	SelectionRing->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SelectionRing->SetCastShadow(false);
	SelectionRing->SetVisibility(false);
	SelectionRing->SetReceivesDecals(false);
}

ATWGameMode* ATWUnit::GetGM() const
{
	return GetWorld() ? GetWorld()->GetAuthGameMode<ATWGameMode>() : nullptr;
}

void ATWUnit::InitUnit(ATWDigGrid* InGrid, ETWFaction InFaction, ETWUnitClass InClass, ETWFaction InLook, int32 InVariant)
{
	Grid = InGrid;
	Faction = InFaction;
	if (Faction == ETWFaction::Infected)
	{
		// гуль выглядит как солдат своей бывшей фракции; ~треть — с рогами
		LookFaction = InVariant >= 0 ? InLook : (FMath::RandBool() ? ETWFaction::KingsLeave : ETWFaction::QueensDecree);
		Variant = InVariant >= 0 ? InVariant : (FMath::FRand() < 0.33f ? 1 : 0);
	}
	UnitClass = (Faction == ETWFaction::Infected) ? ETWUnitClass::Ghoul : InClass;
	Stats = TW::GetStats(UnitClass);
	Visual = TW::GetVisual(UnitClass);
	if (UnitClass == ETWUnitClass::Ghoul)
	{
		// винтовка только у гулей-стрелков (обращённый стрелок не выпускает её из рук); остальные — когти и зубы
		bGhoulArmed = NextGhoulArmed >= 0 ? NextGhoulArmed > 0 : FMath::FRand() < 0.35f;
		NextGhoulArmed = -1;
		if (!bGhoulArmed)
		{
			Stats.bMelee = true;
			Stats.AttackRange = Stats.BiteRange;
			Stats.AttackCooldown = 1.3f;
			Stats.Accuracy = 0.75f;
			Stats.Damage = 8;
			Stats.MoveSpeed = 235.f;      // без оружия — бросается быстрее
			Visual.AnimSet = TEXT("Claw");
			Visual.Weapons.Reset();
			Visual.MuzzleBone = NAME_None;
		}
	}
	// «Отпуск короля»: все, кроме офицера, — всегда в противогазах.
	// «Декрет королевы»: знаменосец (топфхельм с фильтром) и щитовик (бацинет-«морда» с фильтром) — газонепроницаемые
	// шлемы; остальные надевают белые противогазы при газе.
	if (Faction == ETWFaction::KingsLeave)
	{
		bNativeMask = UnitClass != ETWUnitClass::Officer && UnitClass != ETWUnitClass::Ghoul;
	}
	else
	{
		bNativeMask = UnitClass == ETWUnitClass::Banner || UnitClass == ETWUnitClass::Shield;
	}
	bMaskOn = bNativeMask;
	Grenades = Stats.Grenades;
	GrenadeCooldown = FMath::FRandRange(6.f, 14.f);
	// магазины: винтовка 5, пистолет 7, дробовик 2, мушкет гуля 1 (патроны бесконечны)
	if (Stats.bMelee)
	{
		MagSize = 0;
	}
	else if (UnitClass == ETWUnitClass::Ghoul)
	{
		MagSize = 1; ReloadTime = 3.2f;
	}
	else if (UnitClass == ETWUnitClass::Trapper)
	{
		MagSize = 2; ReloadTime = 2.4f;          // переломить, два патрона, закрыть (Rifle_Reload трапера)
	}
	else if (UnitClass == ETWUnitClass::Officer || UnitClass == ETWUnitClass::Shield)
	{
		MagSize = 7; ReloadTime = 4.0f;   // револьвер: по патрону в барабан (щитовик — за щитом, револьвер в левой со щитом)
	}
	else
	{
		MagSize = 5; ReloadTime = 2.6f;          // затвор, обойма, вдавить, затвор (Rifle_Reload)
	}
	Ammo = MagSize;
	if (UnitClass == ETWUnitClass::Trapper)
	{
		Devices[0] = 3; Devices[1] = 2; Devices[2] = 1;
	}
	else if (UnitClass == ETWUnitClass::Engineer)
	{
		Devices[3] = 2;
	}
	Health = Stats.MaxHealth;
	CooldownLeft = FMath::FRandRange(0.f, Stats.AttackCooldown);
	AbilityTimer = FMath::FRandRange(0.f, 1.5f);
	IdleVarNext = FMath::FRandRange(8.f, 30.f);   // вариации покоя — не все разом
	// имя: из 8 имён своей фракции — то, что реже всего носят живые товарищи
	NameIdx = -1;
	if (Faction != ETWFaction::Infected)
	{
		int32 Used[GTWNameCount] = {};
		if (UWorld* W = GetWorld())
		{
			if (ATWGameMode* GMn = W->GetAuthGameMode<ATWGameMode>())
			{
				for (const ATWUnit* O : GMn->GetUnits())
				{
					if (O && O != this && O->IsAlive() && O->Faction == Faction && O->NameIdx >= 0)
					{
						++Used[O->NameIdx];
					}
				}
			}
		}
		int32 MinUse = MAX_int32;
		for (const int32 U : Used)
		{
			MinUse = FMath::Min(MinUse, U);
		}
		TArray<int32, TInlineAllocator<GTWNameCount>> Free;
		for (int32 i = 0; i < GTWNameCount; ++i)
		{
			if (Used[i] == MinUse)
			{
				Free.Add(i);
			}
		}
		NameIdx = Free[FMath::RandRange(0, Free.Num() - 1)];
	}

	// A range target already has its prop mesh and needs no character animation set.
	if (PracticeTarget == EPracticeTarget::None)
	{
		SetupVisual();
	}

	FTWMeshBuilder Ring;
	Ring.AddRing(FVector::ZeroVector, 48.f, 58.f, 20, FLinearColor(0.1f, 0.9f, 0.15f));
	Ring.ApplyTo(SelectionRing, false);

	if (ATWGameMode* GM = GetGM())
	{
		GM->RegisterUnit(this);
	}
}

void ATWUnit::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (ATWGameMode* GM = GetGM())
	{
		GM->UnregisterUnit(this);
	}
	Super::EndPlay(EndPlayReason);
}


// Модель и анимации


namespace
{
	// Модель и анимации класса грузятся с диска один раз; отсутствующие анимации тоже запоминаются —
	// раньше каждый новый боец заново искал ~35 файлов (половины нет), отсюда рывки кадра при высадке.
	struct FTWVisualSet
	{
		FString MeshName;
		TWeakObjectPtr<USkeletalMesh> Mesh;
		TMap<FString, TWeakObjectPtr<UAnimSequence>> Anims;
	};
	TMap<FString, FTWVisualSet> GTWVisualCache;

	const FTWVisualSet* TWLoadVisualSet(const FString& Preferred, const FString& Fallback, const FString& Set)
	{
		const FString CacheKey = Preferred + TEXT("|") + Set;
		if (const FTWVisualSet* Found = GTWVisualCache.Find(CacheKey))
		{
			bool bAlive = Found->Mesh.IsValid();
			for (const TPair<FString, TWeakObjectPtr<UAnimSequence>>& A : Found->Anims)
			{
				bAlive = bAlive && A.Value.IsValid();
			}
			if (bAlive)
			{
				return Found;
			}
		}
		FTWVisualSet V;
		// Сначала отдельная модель класса, иначе — общая модель фракции
		FString MeshName = Preferred;
		FString Folder = FString::Printf(TEXT("/Game/TunnelWar/Characters/%s/%s/SkeletalMeshes/"), *MeshName, *MeshName);
		USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, *(Folder + MeshName + TEXT(".") + MeshName), nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Mesh && !Fallback.IsEmpty())
		{
			MeshName = Fallback;
			Folder = FString::Printf(TEXT("/Game/TunnelWar/Characters/%s/%s/SkeletalMeshes/"), *MeshName, *MeshName);
			Mesh = LoadObject<USkeletalMesh>(nullptr, *(Folder + MeshName + TEXT(".") + MeshName));
		}
		if (!Mesh)
		{
			if (!Fallback.IsEmpty())
			{
				UE_LOG(LogTemp, Error, TEXT("TunnelWar: не найдена модель %s в Content/TunnelWar"), *MeshName);
			}
			return nullptr;
		}
		V.MeshName = MeshName;
		V.Mesh = Mesh;
		// Анимации: "<Набор>_<Действие>" (у орка тоже — набор Rifle с мушкетоном) + Dig, Death
		TArray<FString> Keys;
		for (const TCHAR* Action : { TEXT("Idle"), TEXT("Walk"), TEXT("Aim"), TEXT("Shoot"), TEXT("Attack"), TEXT("Brace"),
			TEXT("CrouchIdle"), TEXT("CrouchAim"), TEXT("CrouchShoot"), TEXT("KneelDown"), TEXT("StandUp"), TEXT("GetUp"), TEXT("Finish"),
			TEXT("Deploy"), TEXT("Fold"), TEXT("MaskOn"), TEXT("MaskOff"), TEXT("Throw"), TEXT("Run"), TEXT("Reload"), TEXT("Struggle"), TEXT("Grab"),
			TEXT("Binoc"), TEXT("Bash"), TEXT("Charge"), TEXT("Impale"), TEXT("Flare"), TEXT("Stab"), TEXT("IdlePhoto"), TEXT("IdleWarm"), TEXT("IdleWatch"), TEXT("Feed"), TEXT("IdleCheck"), TEXT("IdleWipe"), TEXT("IdleTap"), TEXT("Cough"),
			TEXT("Jab"), TEXT("Butt"), TEXT("Punch"), TEXT("HitFace"), TEXT("HitGut"), TEXT("BraceReload"), TEXT("BraceShoot"),
			TEXT("PeekL"), TEXT("PeekR"), TEXT("PeekShootL"), TEXT("PeekShootR"), TEXT("CrouchReload"), TEXT("Duck"), TEXT("PairBayonet"), TEXT("PairButt"), TEXT("PairCollar"),
			// мирная жизнь (набор Civ у моделей SK_Civ_*)
			TEXT("Talk"), TEXT("Scold"), TEXT("Wave"), TEXT("Cheer"), TEXT("Give"), TEXT("Take"), TEXT("HoldBook"), TEXT("Point"), TEXT("Push"), TEXT("Fear"), TEXT("Cower"), TEXT("Fall"), TEXT("BackCrawl"),
			TEXT("Mourn"), TEXT("Look"), TEXT("Sit"), TEXT("SitDown"), TEXT("ChairTurn"), TEXT("Sleep"), TEXT("Wake"), TEXT("BedRise"), TEXT("ListOffer"), TEXT("ListReceive"), TEXT("Equip"), TEXT("SitEat"), TEXT("SitTalk"), TEXT("SitPray"), TEXT("SitWrite"), TEXT("SitRead"), TEXT("Squeeze"), TEXT("WardrobePush") })
		{
			Keys.Add(Set + TEXT("_") + Action);
		}
		Keys.Add(TEXT("Dig"));
		if (MeshName == TEXT("SK_KingsLeave_soldier")) { Keys.Add(TEXT("Rifle_FieldGetUp")); }
		if (MeshName == TEXT("SK_KingsLeave_medic")) { Keys.Add(TEXT("Medic_FieldBandage")); }
		if (Set == TEXT("Shield"))
		{
			Keys.Add(TEXT("Shield_TurnL"));
			Keys.Add(TEXT("Shield_TurnR"));
		}
		if (MeshName.StartsWith(TEXT("SK_Infected_")))
		{
			Keys.Add(TEXT("Ghoul_Rise"));
			Keys.Add(TEXT("Ghoul_TurnL"));
			Keys.Add(TEXT("Ghoul_TurnR"));
			Keys.Add(TEXT("Ghoul_ShieldFall"));
		}
		if (Set == TEXT("Civ") && MeshName == TEXT("SK_Civ_ivan"))
		{
			Keys.Add(TEXT("Civ_CrackTurnIn"));
			Keys.Add(TEXT("Civ_CrackTurnOut"));
		}
		if (Set == TEXT("Civ") && MeshName == TEXT("SK_Civ_mom"))
		{
			Keys.Add(TEXT("Civ_WardrobeBrace"));
		}
		Keys.Add(TEXT("Death"));
		for (const TCHAR* Extra : { TEXT("Loot_Open"), TEXT("Loot_Rummage"), TEXT("Loot_Toss"), TEXT("Loot_Pocket"), TEXT("MG_Sit"), TEXT("MG_Fire"), TEXT("Turn_Convulse"), TEXT("Wounded_Fall"), TEXT("Wounded_Writhe"), TEXT("Wounded_Crawl"), TEXT("Medic_Bandage"), TEXT("Medic_Patch"), TEXT("Ghoul_Feed"), TEXT("Engineer_Build"), TEXT("Impaled"), TEXT("Wounded_Plead"), TEXT("Hit_Stabbed"), TEXT("PV_Bayonet"), TEXT("PV_Butt"), TEXT("PV_Collar"),
			TEXT("Medic_Drag"), TEXT("Carry_Lift"), TEXT("Carry_Move"), TEXT("Carry_Idle"), TEXT("Carry_Drop"), TEXT("Wounded_Dragged"), TEXT("Wounded_Lifted"),
			TEXT("Wounded_CarriedMove"), TEXT("Wounded_CarriedIdle"), TEXT("Wounded_Dropped") })
		{
			Keys.Add(Extra);
		}
		for (const FString& Key : Keys)
		{
			FString AssetName = MeshName + Key;
			if (MeshName == TEXT("SK_Civ_woman_c") &&
				(Key == TEXT("Civ_Sleep") || Key == TEXT("Civ_Wake") || Key == TEXT("Civ_BedRise") || Key == TEXT("Medic_Bandage") || Key == TEXT("Medic_Patch")))
			{
				const FString SisterClip = AssetName + TEXT("_Sister");
				if (FPackageName::DoesPackageExist(Folder + SisterClip)) { AssetName = SisterClip; }
			}
			const FString Pkg = Folder + AssetName;
			// без файла на диске не дёргаем загрузчик (он долго ищет пакет и пишет в лог)
			if (!FPackageName::DoesPackageExist(Pkg))
			{
				continue;
			}
			if (UAnimSequence* Anim = LoadObject<UAnimSequence>(nullptr, *(Pkg + TEXT(".") + AssetName), nullptr, LOAD_NoWarn | LOAD_Quiet))
			{
				V.Anims.Add(Key, Anim);
			}
		}
		return &GTWVisualCache.Add(CacheKey, MoveTemp(V));
	}
}

void ATWUnit::PreloadVisual(ETWFaction InFaction, ETWUnitClass InClass, ETWFaction Look, int32 InVariant, TArray<UObject*>& OutKeep)
{
	const bool bInf = InFaction == ETWFaction::Infected;
	const ETWUnitClass Cls = bInf ? ETWUnitClass::Ghoul : InClass;
	const FString Preferred = bInf ? TW::InfectedMeshName(Look, InVariant) : TW::MeshAssetName(InFaction, Cls);
	for (const TCHAR* Set : { TW::GetVisual(Cls).AnimSet, bInf ? TEXT("Claw") : TEXT("") })
	{
		if (!*Set)
		{
			continue;
		}
		if (const FTWVisualSet* V = TWLoadVisualSet(Preferred, FString(TW::FactionMeshName(InFaction)), Set))
		{
			OutKeep.Add(V->Mesh.Get());
			for (const TPair<FString, TWeakObjectPtr<UAnimSequence>>& A : V->Anims)
			{
				OutKeep.Add(A.Value.Get());
			}
		}
	}
}

void ATWUnit::UpdateLod(float DeltaSeconds)
{
	// LOD0 вблизи, LOD1 издалека; переход с запасом 6 м, чтобы при прокрутке камеры модель не прыгала туда-сюда.
	// LOD2 (самый грубый — «искажённый» силуэт) не используется: 18 тыс. треугольников на бойца видеокарта тянет.
	LodTimer -= DeltaSeconds;
	if (LodTimer > 0.f || !Body)
	{
		return;
	}
	LodTimer = 0.25f + FMath::FRand() * 0.1f;
	const APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (!PC || !PC->PlayerCameraManager)
	{
		return;
	}
	const float D = FVector::Dist(PC->PlayerCameraManager->GetCameraLocation(), GetActorLocation());
	// упрощённая модель (LOD1) только дальше всего, что видно с RTS-камеры (зум до 55 м);
	// на «Низком» качестве — как раньше, с 48 м
	const int32 Q = TWSettings::Quality();
	const float Far = Q >= 2 ? 9000.f : (Q == 1 ? 7000.f : 4800.f);
	int32 Want = CurLod < 0 ? (D > Far ? 1 : 0) : CurLod;
	if (CurLod == 0 && D > Far)
	{
		Want = 1;
	}
	else if (CurLod == 1 && D < Far - 600.f)
	{
		Want = 0;
	}
	if (Want != CurLod)
	{
		CurLod = Want;
		Body->SetForcedLOD(Want + 1);
	}
}

UTWAnimInstance* ATWUnit::GetAnimInst() const
{
	return Body ? Cast<UTWAnimInstance>(Body->GetAnimInstance()) : nullptr;
}

float ATWUnit::AnimBlendFor(const FString& K) const
{
	// резкие действия — почти без перехода (иначе выстрел «размазывается»), позы и покой — мягко
	if (K.EndsWith(TEXT("Shoot")) || K.EndsWith(TEXT("Attack")) || K.EndsWith(TEXT("Bash")) || K.StartsWith(TEXT("HitR_")))
	{
		return 0.07f;
	}
	if (K == TEXT("Death") || K.StartsWith(TEXT("PV_")) || K.Contains(TEXT("_Pair")) || K.EndsWith(TEXT("Stab")) || K.EndsWith(TEXT("Jab")) || K.EndsWith(TEXT("Butt")) || K.EndsWith(TEXT("Punch")))
	{
		return 0.12f;
	}
	if (K.StartsWith(TEXT("Wounded_")) || K.StartsWith(TEXT("MG_")) || K.StartsWith(TEXT("Loot_")) || K.EndsWith(TEXT("GetUp")))
	{
		return 0.25f;
	}
	if (K.Contains(TEXT("Idle")) || K.EndsWith(TEXT("Cough")) || K.EndsWith(TEXT("Aim")) || K.EndsWith(TEXT("Brace")))
	{
		return 0.28f;
	}
	if (K.EndsWith(TEXT("Walk")) || K.EndsWith(TEXT("Run")) || K.EndsWith(TEXT("Charge")))
	{
		return 0.22f;
	}
	return 0.18f;
}

void ATWUnit::SetupVisual()
{
	const FString Preferred = Faction == ETWFaction::Infected ? TW::InfectedMeshName(LookFaction, Variant) : TW::MeshAssetName(Faction, UnitClass);
	const FTWVisualSet* V = TWLoadVisualSet(Preferred, FString(TW::FactionMeshName(Faction)), Visual.AnimSet);
	if (!V)
	{
		return;
	}
	Body->SetSkeletalMeshAsset(V->Mesh.Get());
	BindCharacterAtlas(*Body);
	if (!Cast<UTWAnimInstance>(Body->GetAnimInstance()))
	{
		Body->SetAnimInstanceClass(UTWAnimInstance::StaticClass());
	}
	for (const TPair<FString, TWeakObjectPtr<UAnimSequence>>& A : V->Anims)
	{
		Anims.Add(A.Key, A.Value.Get());
	}

	// Прячем детали других классов
	if (Faction != ETWFaction::Infected)
	{
		for (const TCHAR* Suffix : GClassSuffixes)
		{
			if (FCString::Strcmp(Suffix, Visual.BoneSuffix) == 0)
			{
				continue;
			}
			for (const TCHAR* Prefix : { TEXT("H_"), TEXT("C_"), TEXT("P_"), TEXT("G_") })
			{
				Body->HideBoneByName(FName(FString(Prefix) + Suffix), EPhysBodyOp::PBO_None);
			}
		}
		SetMaskVisible(bMaskOn && !bNativeMask);
		if (UnitClass != ETWUnitClass::Medic)
		{
			Body->HideBoneByName(TEXT("A_medic"), EPhysBodyOp::PBO_None);
		}
		if (UnitClass != ETWUnitClass::Officer)
		{
			Body->HideBoneByName(TEXT("TL_officer"), EPhysBodyOp::PBO_None);
			Body->HideBoneByName(TEXT("TR_officer"), EPhysBodyOp::PBO_None);
		}
	}

	MuzzleBone = Visual.MuzzleBone;
	bToolVisible = true;      // принудительно применить видимость оружия
	SetToolVisible(false);
	CurrentAnimKey.Reset();
	UpdateAnimation(0.f);
}

void ATWUnit::StartDrop(const FVector& From, const FVector& To, float Duration)
{
	DropFrom = From;
	DropTo = To;
	DropDuration = FMath::Max(0.1f, Duration);
	DropTimer = DropDuration;
	DropStartFrame = GFrameCounter;
	SetActorLocation(From);
	const FVector D = (To - From).GetSafeNormal2D();
	if (!D.IsNearlyZero())
	{
		SetActorRotation(D.Rotation());
	}
	UpdateAnimation(0.f);
}

void ATWUnit::SetStoryName(const FString& InName)
{
	StoryName = InName;
}

bool ATWUnit::BoardStoryTrain(USceneComponent* Carriage)
{
	if (!IsValid(Carriage) || !IsAlive() || IsStoryTraversing()) { return false; }
	CommandStop();
	if (!AttachToComponent(Carriage, FAttachmentTransformRules::KeepWorldTransform)) { return false; }
	RidingStoryTrain = Carriage;
	PlayScriptAnim(bCivilian ? TEXT("Civ_Idle") : TEXT("Idle"), true, .18f);
	return true;
}

bool ATWUnit::StartTrainWalk(FVector2D LocalXY, float EndYaw, float Seconds, const FString& Animation)
{
	if (!RidingStoryTrain.IsValid() || !IsActive() || IsStoryTraversing()) return false;
	StoryStand(FVector::ZeroVector);
	CommandStop();
	StoryTraverseFrom = GetRootComponent()->GetRelativeLocation();
	StoryTraverseTo = FVector(LocalXY,StoryTraverseFrom.Z);
	StoryTraverseDuration = FMath::Max(.1f,Seconds);
	StoryTraverseLeft = StoryTraverseDuration;
	StoryTraverseStartYaw = GetRootComponent()->GetRelativeRotation().Yaw;
	StoryTraverseEndYaw = EndYaw;
	bTrainWalking = true;
	PlayScriptAnim(Animation.IsEmpty() ? (bCivilian ? TEXT("Civ_Walk") : TEXT("Rifle_Walk")) : Animation,
		Animation != TEXT("Civ_SitDown"), .12f);
	return true;
}

const FString& ATWUnit::GetStoryName() const
{
	return StoryName;
}

void ATWUnit::StartStoryTraverse(const FVector& To, const FVector& FaceTo, float Seconds, const FString& Animation, bool bSlide, float YawOffset, bool bSyncAnimation, TOptional<float> EndYaw)
{
	CommandStop();
	bWalkingAtStorySeat = false;
	StoryTraverseFrom = GetActorLocation();
	StoryTraverseTo = To;
	StoryTraverseDuration = FMath::Max(0.1f, Seconds);
	StoryTraverseLeft = StoryTraverseDuration;
	bStorySlide = bSlide;
	bStorySyncTraversal = bSyncAnimation;
	StoryTraverseEndYaw = EndYaw;
	StoryTraverseStartYaw = GetActorRotation().Yaw;
	FaceTowards(FaceTo);
	AddActorWorldRotation(FRotator(0.f, YawOffset, 0.f));
	if (bStorySyncTraversal)
	{
		StoryTraverseTurn = FMath::FindDeltaAngleDegrees(StoryTraverseStartYaw, GetActorRotation().Yaw);
		if (StoryTraverseFrom.Equals(StoryTraverseTo, 0.5f) && FMath::IsNearlyEqual(FMath::Abs(StoryTraverseTurn), 180.f, .05f))
		{
			// Both half-turns end at the same heading. The planted turn clip steps to the right.
			StoryTraverseTurn = 180.f;
		}
		SetActorRotation(FRotator(0.f, StoryTraverseStartYaw, 0.f));
	}
	if (bStorySyncTraversal || ScriptAnim != Animation)
	{
		PlayScriptAnim(Animation, !bStorySyncTraversal);
	}
}

void ATWUnit::UpdateBinoc()
{
	// бинокль в руке у глаз, пока офицер смотрит (на груди висит свой — этот только на время осмотра)
	const bool bShow = BinocTimer > 0.f && !bDead && !bDowned && Body->IsVisible() && UnitClass == ETWUnitClass::Officer;
	if (!bShow)
	{
		if (BinocMesh)
		{
			BinocMesh->SetVisibility(false);
		}
		return;
	}
	if (!BinocMesh)
	{
		BinocMesh = NewObject<UProceduralMeshComponent>(this, TEXT("BinocHand"));
		BinocMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		BinocMesh->SetCastShadow(false);
		BinocMesh->RegisterComponent();
		FTWSurfMesh M(40.f);
		const FLinearColor Body0(0.08f, 0.08f, 0.08f), Leather(0.22f, 0.13f, 0.07f);
		for (const float Y : { -3.2f, 3.2f })
		{
			M[ETWSurf::Gun].AddPrism(FVector(-5.f, Y, 0.f), FVector(6.f, Y, 0.f), 2.1f, 2.4f, 10, Body0);        // трубы
			M[ETWSurf::Plain].AddPrism(FVector(6.f, Y, 0.f), FVector(6.4f, Y, 0.f), 2.f, 2.f, 10, FLinearColor(0.35f, 0.45f, 0.5f));   // объективы
			M[ETWSurf::Gun].AddPrism(FVector(-7.f, Y, 0.f), FVector(-5.f, Y, 0.f), 1.4f, 1.6f, 8, Body0);         // окуляры
		}
		M[ETWSurf::Gun].AddBox(FVector(-2.f, 0.f, 0.5f), FVector(2.f, 2.4f, 1.f), Body0);                         // мостик
		M[ETWSurf::Plain].AddBox(FVector(0.f, 0.f, -2.2f), FVector(4.f, 3.4f, 0.3f), Leather);                     // ремешок
		M.ApplyTo(BinocMesh);
	}
	// ставим по голове в мире: не зависим от осей кости
	const FVector Head = Body->GetBoneLocation(TEXT("head"));
	const FRotator Rot(-4.f, GetActorRotation().Yaw, 0.f);
	const float S = Body->GetComponentScale().Z;
	BinocMesh->SetWorldLocationAndRotation(Head + Rot.RotateVector(FVector(19.f, 0.f, 12.f)) * S, Rot);
	BinocMesh->SetWorldScale3D(FVector(S));
	BinocMesh->SetVisibility(true);
}

FVector ATWUnit::GetFlareMuzzle() const
{
	if (FlareGunMesh && FlareGunMesh->IsVisible())
	{
		return FlareGunMesh->GetComponentTransform().TransformPosition(FVector(22.f, 0.f, 4.f));
	}
	return GetActorLocation() + FVector(0, 0, 170.f) + GetActorForwardVector() * 30.f;
}

void ATWUnit::UpdateFlareGun()
{
	// ракетница (26-мм, как обр. 1930): толстый короткий ствол, рамка, курок, деревянная рукоять, спусковая скоба.
	// Видна только пока офицер стреляет; пистолет на это время прячем.
	const bool bShow = FlareAnimTimer > 0.f && !bDead && !bDowned && Body->IsVisible() && Body->GetSkeletalMeshAsset()
		&& FindAnim(FString(Visual.AnimSet) + TEXT("_Flare"));
	if (bShow != bFlareHidPistol)
	{
		bFlareHidPistol = bShow;
		if (bShow)
		{
			Body->HideBoneByName(TEXT("pistol_r"), EPhysBodyOp::PBO_None);
		}
		else if (!bWeaponsHidden)
		{
			Body->UnHideBoneByName(TEXT("pistol_r"));
		}
	}
	if (!bShow)
	{
		if (FlareGunMesh)
		{
			FlareGunMesh->SetVisibility(false);
		}
		return;
	}
	if (!FlareGunMesh)
	{
		FlareGunMesh = NewObject<UProceduralMeshComponent>(this, TEXT("FlareGun"));
		FlareGunMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		FlareGunMesh->SetCastShadow(false);
		FlareGunMesh->RegisterComponent();
		FTWSurfMesh M(25.f);
		const FLinearColor Steel(0.07f, 0.07f, 0.075f), Brass(0.55f, 0.4f, 0.16f), Grip(0.28f, 0.16f, 0.08f), Bore(0.02f, 0.015f, 0.01f);
		// ствол: гладкий, с утолщением у казённика и дульным кольцом
		M[ETWSurf::Gun].AddPrism(FVector(-3.f, 0, 4.f), FVector(20.f, 0, 4.f), 1.9f, 1.75f, 12, Steel);
		M[ETWSurf::Gun].AddPrism(FVector(-3.f, 0, 4.f), FVector(2.f, 0, 4.f), 2.25f, 2.25f, 12, Steel * 1.2f);
		M[ETWSurf::Gun].AddPrism(FVector(19.f, 0, 4.f), FVector(21.f, 0, 4.f), 2.1f, 2.1f, 12, Steel * 1.3f);
		M[ETWSurf::Plain].AddPrism(FVector(21.f, 0, 4.f), FVector(21.1f, 0, 4.f), 1.4f, 1.4f, 12, Bore);           // канал ствола
		// рамка, шарнир, курок
		M[ETWSurf::Gun].AddBox(FVector(-5.f, 0, 3.6f), FVector(3.f, 1.6f, 2.6f), Steel * 1.1f);
		M[ETWSurf::Plain].AddPrism(FVector(-1.f, -1.9f, 1.9f), FVector(-1.f, 1.9f, 1.9f), 0.7f, 0.7f, 8, Brass);    // ось шарнира
		M[ETWSurf::Gun].AddBox(FVector(-8.2f, 0, 6.6f), FVector(0.9f, 0.6f, 1.6f), Steel, 0.6f, FRotator(-30.f, 0.f, 0.f));   // курок
		// рукоять: накладки из дерева, затыльник
		M[ETWSurf::Wood].AddBox(FVector(-8.f, 0, -2.6f), FVector(1.8f, 1.5f, 5.4f), Grip, 1.f, FRotator(18.f, 0.f, 0.f));
		M[ETWSurf::Gun].AddBox(FVector(-10.f, 0, -7.6f), FVector(2.f, 1.6f, 0.6f), Steel, 1.f, FRotator(18.f, 0.f, 0.f));
		// спусковая скоба и крючок
		M[ETWSurf::Gun].AddPrism(FVector(-1.f, 0, 1.2f), FVector(-1.5f, 0, -1.6f), 0.35f, 0.35f, 5, Steel);
		M[ETWSurf::Gun].AddPrism(FVector(-1.5f, 0, -1.6f), FVector(-6.f, 0, -1.4f), 0.35f, 0.35f, 5, Steel);
		M[ETWSurf::Gun].AddPrism(FVector(-4.f, 0, 1.2f), FVector(-3.4f, 0, -0.6f), 0.3f, 0.25f, 5, Steel * 1.3f);
		M.ApplyTo(FlareGunMesh);
	}
	// по костям в мире: рукоять в кисти, ствол вдоль предплечья, «верх» — к небу
	const FVector Hand = Body->GetBoneLocation(TEXT("hand_r"));
	FVector Dir = (Hand - Body->GetBoneLocation(TEXT("lowerarm_r"))).GetSafeNormal();
	if (Dir.IsNearlyZero())
	{
		Dir = GetActorForwardVector();
	}
	FVector Up = FVector::UpVector - Dir * FVector::DotProduct(FVector::UpVector, Dir);
	if (Up.SizeSquared() < 0.01f)
	{
		Up = -GetActorForwardVector();
	}
	const float S = Body->GetComponentScale().Z;
	FlareGunMesh->SetWorldLocationAndRotation(Hand + Dir * (3.f * S) - Up.GetSafeNormal() * (1.5f * S), FRotationMatrix::MakeFromXZ(Dir, Up).Rotator());
	FlareGunMesh->SetWorldScale3D(FVector(S));
	FlareGunMesh->SetVisibility(true);
}

void ATWUnit::UpdateLid()
{
	if (LidProp == INDEX_NONE)
	{
		if (LidMesh)
		{
			LidMesh->SetVisibility(false);
		}
		return;
	}
	if (!Grid.IsValid() || !Grid->GetProps().IsValidIndex(LidProp))
	{
		LidProp = INDEX_NONE;
		return;
	}
	if (LootProp != LidProp || bDead)
	{
		// прервали (приказ, ранение, смерть) — крышка падает рядом, а не исчезает
		Grid->SetPropLid(LidProp, 2, LidLand, LidLandYaw);
		LidProp = INDEX_NONE;
		if (LidMesh)
		{
			LidMesh->SetVisibility(false);
		}
		return;
	}
	if (!LidMesh)
	{
		LidMesh = NewObject<UProceduralMeshComponent>(this, TEXT("CrateLid"));
		LidMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		LidMesh->RegisterComponent();
		FTWSurfMesh M(40.f);
		const FLinearColor Board(0.46f, 0.34f, 0.2f), Dark(0.3f, 0.21f, 0.12f), Nail(0.2f, 0.2f, 0.2f);
		M[ETWSurf::Wood].AddBox(FVector::ZeroVector, FVector(37.f, 25.f, 2.5f), Board * 1.05f);
		for (const float X : { -24.f, 0.f, 24.f })
		{
			M[ETWSurf::Wood].AddBox(FVector(X, 0.f, 2.8f), FVector(3.f, 23.f, 1.f), Dark);          // планки
			for (const float Y : { -20.f, 20.f })
			{
				M[ETWSurf::Gun].AddPrism(FVector(X, Y, 2.f), FVector(X, Y, -4.5f), 0.35f, 0.3f, 4, Nail);   // гвозди торчат снизу
			}
		}
		M.ApplyTo(LidMesh);
	}
	const ATWDigGrid::FTWProp& P = Grid->GetProps()[LidProp];
	const FVector Crate = Grid->GetActorLocation() * FVector(1, 1, 0) + P.Pos;
	const FQuat CrateQ = FRotator(0.f, P.Yaw, 0.f).Quaternion();
	const FVector Me = GetActorLocation() * FVector(1, 1, 0);
	const FVector F = GetActorForwardVector(), R = GetActorRightVector(), Up = FVector::UpVector;
	const FQuat MeQ = FRotator(0.f, GetActorRotation().Yaw, 0.f).Quaternion();
	auto Smooth = [](float X) { X = FMath::Clamp(X, 0.f, 1.f); return X * X * (3.f - 2.f * X); };
	FVector Pos = Crate + FVector(0, 0, 44.f);
	FQuat Q = CrateQ;
	if (LootTimer < LootPryEnd)
	{
		// поддевает: ближний край приподнимается рывками в такт ломику
		const float Tilt = 7.f * Smooth((LootTimer - 0.5f) / 2.1f) * (0.75f + 0.25f * FMath::Abs(FMath::Sin(LootTimer * PI / 0.6f)));
		Q = FQuat(R, FMath::DegreesToRadians(-Tilt)) * CrateQ;
		Pos += Up * (Tilt * 0.35f);
	}
	else
	{
		const float U = (LootTimer - LootPryEnd) / 0.8f;   // доля Loot_Toss
		const FQuat Tilted = FQuat(R, FMath::DegreesToRadians(-7.f)) * CrateQ;
		const FVector Lift = Me + F * 70.f + Up * 72.f;
		const FQuat LiftQ = FQuat(R, FMath::DegreesToRadians(-30.f)) * MeQ;
		const FVector Throw = Me + F * 62.f + R * 32.f + Up * 82.f;
		const FQuat ThrowQ = FQuat(F, FMath::DegreesToRadians(40.f)) * MeQ;
		const FVector Land = LidLand + Up * 4.f;
		const FQuat LandQ = FRotator(0.f, LidLandYaw, 6.f).Quaternion();
		if (U < 0.2f)
		{
			Q = Tilted;
			Pos += Up * 2.5f;
		}
		else if (U < 0.5f)
		{
			const float A = Smooth((U - 0.2f) / 0.3f);
			Pos = FMath::Lerp(Pos + Up * 2.5f, Lift, A);
			Q = FQuat::Slerp(Tilted, LiftQ, A);
		}
		else if (U < 0.62f)
		{
			const float A = Smooth((U - 0.5f) / 0.12f);
			Pos = FMath::Lerp(Lift, Throw, A);
			Q = FQuat::Slerp(LiftQ, ThrowQ, A);
		}
		else
		{
			// полёт: дуга и кувырок, касание на 0.95
			const float A = FMath::Clamp((U - 0.62f) / 0.33f, 0.f, 1.f);
			Pos = FMath::Lerp(Throw, Land, A) + Up * (30.f * FMath::Sin(A * PI));
			Q = FQuat::Slerp(ThrowQ, LandQ, A) * FQuat(FVector::ForwardVector, FMath::DegreesToRadians(360.f * A * (1.f - A) * 0.6f));
		}
	}
	LidMesh->SetWorldLocationAndRotation(Pos, Q);
	LidMesh->SetVisibility(true);
}

void ATWUnit::PlayCough()
{
	if (ATWGameMode* GM = GetGM())
	{
		// в противогазе — глухо, с щелчком клапана
		const int32 V = int32(GetUniqueID() % 4u);
		static const TCHAR* Open[4] = { TEXT("S_Cough0"), TEXT("S_Cough1"), TEXT("S_Cough2"), TEXT("S_Cough3") };
		static const TCHAR* Mask[4] = { TEXT("S_CoughM0"), TEXT("S_CoughM1"), TEXT("S_CoughM2"), TEXT("S_CoughM3") };
		GM->PlaySfx(bMaskOn ? Mask[V] : Open[V], GetActorLocation() + FVector(0, 0, 150), 0.5f, 0.06f);   // тише
	}
}

void ATWUnit::UpdateWeaponFx(float DeltaSeconds)
{
	ATWGameMode* GM = GetGM();
	const bool bOk = GM && !bDead && Body->IsVisible() && Body->GetSkeletalMeshAsset();
	const float S = bOk ? Body->GetComponentScale().Z : 1.f;
	const FVector Fwd = GetActorForwardVector(), Right = GetActorRightVector(), Up = FVector::UpVector;
	auto BoneAt = [&](const TCHAR* Bone, const TCHAR* Fallback) -> FVector
	{
		if (Body->GetBoneIndex(Bone) != INDEX_NONE)
		{
			return Body->GetBoneLocation(Bone);
		}
		return Body->GetBoneIndex(Fallback) != INDEX_NONE ? Body->GetBoneLocation(Fallback) : GetActorLocation() + FVector(0, 0, 120);
	};
	auto Eject = [&](const FVector& At, uint8 Kind, int32 Count, const FVector& Dir, float Speed)
	{
		for (int32 i = 0; i < Count; ++i)
		{
			const FVector V = (Dir.GetSafeNormal() + FMath::VRand() * 0.22f).GetSafeNormal() * Speed * FMath::FRandRange(0.8f, 1.2f);
			GM->SpawnCasing(At + FMath::VRand() * 1.2f, V, Kind);
		}
	};
	int32 WantAmmo = -1;
	const TCHAR* AmmoHand = TEXT("hand_r");
	if (bOk)
	{
		// 1) винтовка после выстрела: рукоять вверх-назад (звук), гильза вправо-вверх, затвор вперёд-вниз
		if (ShotFxT >= 0.f)
		{
			ShotFxT += DeltaSeconds;
			if (!(ShotFxFlags & 1) && ShotFxT >= 0.36f)
			{
				ShotFxFlags |= 1;
				if (TWMechGate(0))   // С111: толпа не трещит затворами хором
				{
					GM->PlaySfx(TEXT("S_BoltCycle"), GetActorLocation() + FVector(0, 0, 130), 0.45f, 0.05f);
				}
			}
			if (!(ShotFxFlags & 2) && ShotFxT >= 0.59f)
			{
				ShotFxFlags |= 2;
				Eject(BoneAt(TEXT("bolt_r"), TEXT("rifle_r")), 0, 1, Right * 1.f + Up * 1.3f - Fwd * 0.3f, 240.f);
			}
			if (ShotFxT > 1.2f)
			{
				ShotFxT = -1.f;
			}
		}
		// 2) перезарядка — по ходу анимации (K — доля)
		if (ReloadTimer > 0.f && ReloadTime > 0.f && !bMovedThisFrame)
		{
			const float K = 1.f - ReloadTimer / ReloadTime;
			if (MagSize == 5)
			{
				if (!(ReloadFxFlags & 1) && K >= 0.25f)
				{
					ReloadFxFlags |= 1;
					Eject(BoneAt(TEXT("bolt_r"), TEXT("rifle_r")), 0, 1, Right + Up * 1.2f, 200.f);
				}
				if (K >= 0.40f && K < 0.68f)
				{
					WantAmmo = 3;   // обойма с пятью патронами в правой руке
				}
				if (!(ReloadFxFlags & 2) && K >= 0.76f)
				{
					ReloadFxFlags |= 2;
					Eject(BoneAt(TEXT("bolt_r"), TEXT("rifle_r")) + Up * 4.f, 3, 1, Right * 0.7f + Up * 1.f, 250.f);   // пустая обойма вылетает
				}
			}
			else if (MagSize == 2)
			{
				if (!(ReloadFxFlags & 1) && K >= 0.22f)
				{
					ReloadFxFlags |= 1;
					Eject(BoneAt(TEXT("brl_r"), TEXT("shotgun_r")), 1, 2, -Fwd * 0.7f + Up * 1.3f + Right * 0.4f, 270.f);   // гильзы через плечо
				}
				if (K >= 0.36f && K < 0.53f)
				{
					WantAmmo = 12; AmmoHand = TEXT("hand_l");
				}
				else if (K >= 0.53f && K < 0.61f)
				{
					WantAmmo = 11; AmmoHand = TEXT("hand_l");
				}
			}
			else if (MagSize == 7 && (UnitClass == ETWUnitClass::Officer || UnitClass == ETWUnitClass::Shield))
			{
				const TCHAR* LoadHand = UnitClass == ETWUnitClass::Shield ? TEXT("hand_r") : TEXT("hand_l");   // щитовик заряжает правой
				if (!(ReloadFxFlags & 1) && K >= 0.22f)
				{
					ReloadFxFlags |= 1;
					Eject(BoneAt(TEXT("cyl_r"), TEXT("pistol_r")), 2, 7, -Up + Fwd * 0.15f, 70.f);   // экстрактор: гильзы сыплются вниз
				}
				constexpr float K0 = 0.28f, DK = (0.84f - 0.28f) / 7.f;
				if (K >= K0 && K < 0.84f)
				{
					const float F = FMath::Fmod(K - K0, DK) / DK;
					if (F >= 0.42f && F < 0.92f)
					{
						WantAmmo = 20; AmmoHand = LoadHand;   // патрон из подсумка к барабану
					}
				}
			}
		}
		// 3) редкий кашель на ходу/в строю: в газе и в маске чаще
		RandomCoughTimer -= DeltaSeconds;
		if (RandomCoughTimer <= 0.f)
		{
			RandomCoughTimer = FMath::FRandRange(80.f, 220.f);
			if (Faction != ETWFaction::Infected && !bDowned && !Target.IsValid() && (bMaskOn || GasHere > 0.05f || FMath::FRand() < 0.35f))
			{
				PlayCough();
			}
		}
	}
	// патроны/обойма в руке: по костям в мире (оси костей после импорта не надёжны)
	if (WantAmmo < 0)
	{
		if (AmmoMesh)
		{
			AmmoMesh->SetVisibility(false);
		}
	}
	else
	{
		if (!AmmoMesh)
		{
			AmmoMesh = NewObject<UProceduralMeshComponent>(this, TEXT("AmmoHand"));
			AmmoMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			AmmoMesh->SetCastShadow(false);
			AmmoMesh->RegisterComponent();
		}
		if (AmmoMeshKind != WantAmmo)
		{
			AmmoMeshKind = WantAmmo;
			FTWSurfMesh M(10.f);
			const FLinearColor Brass(0.62f, 0.44f, 0.16f), Lead(0.3f, 0.3f, 0.3f), Red(0.42f, 0.06f, 0.04f), Steel(0.25f, 0.25f, 0.24f);
			if (WantAmmo == 3)
			{
				M[ETWSurf::Gun].AddBox(FVector(0, 0, 0), FVector(0.25f, 2.6f, 0.8f), Steel);                        // обойма
				for (int32 i = 0; i < 5; ++i)
				{
					const float Y = -2.f + i * 1.0f;
					M[ETWSurf::Gun].AddPrism(FVector(0.2f, Y, 0), FVector(5.0f, Y, 0), 0.45f, 0.45f, 6, Brass);    // патроны
					M[ETWSurf::Gun].AddPrism(FVector(5.0f, Y, 0), FVector(7.0f, Y, 0), 0.4f, 0.1f, 6, Brass * 0.8f);
				}
			}
			else if (WantAmmo == 11 || WantAmmo == 12)
			{
				for (int32 i = 0; i < WantAmmo - 10; ++i)
				{
					const float Y = i * 2.1f - (WantAmmo - 11) * 1.05f;
					M[ETWSurf::Plain].AddPrism(FVector(-1.5f, Y, 0), FVector(3.2f, Y, 0), 1.0f, 1.0f, 8, Red);
					M[ETWSurf::Gun].AddPrism(FVector(-2.6f, Y, 0), FVector(-1.5f, Y, 0), 1.05f, 1.05f, 8, Brass);
				}
			}
			else
			{
				M[ETWSurf::Gun].AddPrism(FVector(-1.6f, 0, 0), FVector(1.4f, 0, 0), 0.5f, 0.5f, 6, Brass);
				M[ETWSurf::Gun].AddPrism(FVector(1.4f, 0, 0), FVector(2.4f, 0, 0), 0.45f, 0.15f, 6, Lead);
			}
			M.ApplyTo(AmmoMesh);
		}
		const FVector Hand = Body->GetBoneLocation(AmmoHand);
		const FVector Fore = Body->GetBoneLocation(FCString::Strcmp(AmmoHand, TEXT("hand_l")) == 0 ? TEXT("lowerarm_l") : TEXT("lowerarm_r"));
		FVector Dir = (Hand - Fore).GetSafeNormal();
		if (Dir.IsNearlyZero())
		{
			Dir = Fwd;
		}
		AmmoMesh->SetWorldLocationAndRotation(Hand + Dir * (7.5f * S), FRotationMatrix::MakeFromXZ(Dir, Up).Rotator());
		AmmoMesh->SetWorldScale3D(FVector(S * 1.25f));
		AmmoMesh->SetVisibility(true);
	}
	// тряпка в левой руке знаменосца, пока протирает алебарду
	const bool bRag = bOk && IdleVarLeft > 0.f && IdleVarKey.EndsWith(TEXT("IdleWipe"))
		&& (1.f - IdleVarLeft / FMath::Max(0.1f, IdleVarDur)) > 0.1f && (1.f - IdleVarLeft / FMath::Max(0.1f, IdleVarDur)) < 0.9f;
	if (!bRag)
	{
		if (RagMesh)
		{
			RagMesh->SetVisibility(false);
		}
		return;
	}
	if (!RagMesh)
	{
		RagMesh = NewObject<UProceduralMeshComponent>(this, TEXT("Rag"));
		RagMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		RagMesh->SetCastShadow(false);
		RagMesh->RegisterComponent();
		FTWSurfMesh M(20.f);
		const FLinearColor Cloth(0.55f, 0.52f, 0.45f), Dirty(0.32f, 0.28f, 0.22f);
		M[ETWSurf::Wood].AddBox(FVector(0, 0, 0), FVector(3.5f, 4.2f, 1.6f), Cloth, 0.7f);                       // скомканная тряпка
		M[ETWSurf::Wood].AddBox(FVector(-2.f, 2.f, -2.5f), FVector(2.5f, 2.5f, 1.2f), Dirty, 0.6f, FRotator(20.f, 30.f, 0.f));   // свисающий край
		M.ApplyTo(RagMesh);
	}
	const FVector Hand = Body->GetBoneLocation(TEXT("hand_l"));
	FVector Dir = (Hand - Body->GetBoneLocation(TEXT("lowerarm_l"))).GetSafeNormal();
	if (Dir.IsNearlyZero())
	{
		Dir = Fwd;
	}
	RagMesh->SetWorldLocationAndRotation(Hand + Dir * (7.f * S), FRotationMatrix::MakeFromXZ(Dir, Up).Rotator());
	RagMesh->SetWorldScale3D(FVector(S));
	RagMesh->SetVisibility(true);
}

void ATWUnit::UpdateIdleProps()
{
	const bool bVar = IdleVarLeft > 0.f && !bDead && !bDowned && Body->IsVisible() && Body->GetSkeletalMeshAsset();
	const float K = bVar ? 1.f - IdleVarLeft / FMath::Max(0.1f, IdleVarDur) : -1.f;
	bool bPhoto = bVar && IdleVarKey.EndsWith(TEXT("IdlePhoto")) && K > 0.12f && K < 0.87f;
	if (RidingStoryTrain.IsValid() && ScriptAnim == TEXT("Rifle_IdlePhoto"))
	{
		const UTWAnimInstance* Anim = GetAnimInst();
		if (Anim && Anim->GetCurrent() && Anim->GetCurrent()->GetPlayLength()>0.f)
		{
			const float Phase = Anim->GetPosition()/Anim->GetCurrent()->GetPlayLength();
			bPhoto = Phase>.12f && Phase<.87f;
		}
	}
	const bool bWatch = bVar && IdleVarKey.EndsWith(TEXT("IdleWatch")) && K > 0.12f && K < 0.87f;
	if (PhotoMesh && !bPhoto)
	{
		PhotoMesh->SetVisibility(false);
	}
	if (WatchMesh && !bWatch)
	{
		WatchMesh->SetVisibility(false);
	}
	ATWGameMode* GM = GetGM();
	// пар изо рта на выдохах
	if (bVar && GM && IdleVarKey.EndsWith(TEXT("IdleWarm")))
	{
		for (int32 i = 0; i < 2; ++i)
		{
			const float At = i == 0 ? 0.46f : 0.52f;   // В Rifle_IdleWarm руки подходят к лицу в разные моменты
			if (K >= At && !(IdleVarFlags & uint8(1u << i)))
			{
				IdleVarFlags |= uint8(1u << i);
				GM->AddEffect(ETWFx::Dust, Body->GetBoneLocation(TEXT("head")) + GetActorForwardVector() * 16.f - FVector(0, 0, 6.f), 9.f, 1.1f);
			}
		}
	}
	if (!bPhoto && !bWatch)
	{
		return;
	}
	// предмет в левой ладони, лицевой стороной к глазам
	const FVector Hand = Body->GetBoneLocation(TEXT("hand_l"));
	const FVector Head = Body->GetBoneLocation(TEXT("head"));
	FVector N = (Head - Hand).GetSafeNormal();
	if (N.IsNearlyZero())
	{
		N = -GetActorForwardVector();
	}
	FVector Up = FVector::UpVector - N * FVector::DotProduct(FVector::UpVector, N);
	Up = Up.SizeSquared() < 0.01f ? GetActorForwardVector() : Up.GetSafeNormal();
	const FRotator R = FRotationMatrix::MakeFromXZ(N, Up).Rotator();   // X — к лицу, Z — вверх
	const float S = Body->GetComponentScale().Z;
	if (bPhoto)
	{
		if (!PhotoMesh)
		{
			PhotoMesh = NewObject<UProceduralMeshComponent>(this, TEXT("Photo"));
			PhotoMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			PhotoMesh->SetCastShadow(false);
			PhotoMesh->RegisterComponent();
			// старая карточка: белое поле, сепия, мать и ребёнок (силуэты), загнутый угол
			FTWMeshBuilder B;
			const FLinearColor Border(0.82f, 0.78f, 0.68f), Sepia(0.36f, 0.27f, 0.17f), Fig(0.2f, 0.14f, 0.09f), Light(0.55f, 0.45f, 0.32f);
			B.AddBox(FVector(0, 0, 0), FVector(0.12f, 4.6f, 3.2f), Border);
			B.AddBox(FVector(0.13f, 0, 0.2f), FVector(0.02f, 3.9f, 2.6f), Sepia);
			B.AddBox(FVector(0.16f, 0, 1.4f), FVector(0.02f, 3.9f, 1.1f), Light);                     // светлое небо/стена
			B.AddBox(FVector(0.18f, -1.1f, -0.6f), FVector(0.02f, 1.0f, 1.6f), Fig);                  // мать
			B.AddBox(FVector(0.18f, -1.1f, 1.45f), FVector(0.02f, 0.55f, 0.55f), Fig);
			B.AddBox(FVector(0.18f, 1.0f, -1.1f), FVector(0.02f, 0.65f, 1.05f), Fig);                 // ребёнок
			B.AddBox(FVector(0.18f, 1.0f, 0.3f), FVector(0.02f, 0.42f, 0.42f), Fig);
			B.ApplyTo(PhotoMesh, false);
			PhotoMesh->SetMaterial(0, FTWMeshBuilder::GetVertexColorMaterial());
		}
		PhotoMesh->SetWorldLocationAndRotation(Hand + N * (3.f * S) + Up * (3.5f * S), R);
		PhotoMesh->SetWorldScale3D(FVector(S));
		PhotoMesh->SetVisibility(true);
	}
	if (bWatch)
	{
		if (!WatchMesh)
		{
			WatchMesh = NewObject<UProceduralMeshComponent>(this, TEXT("Watch"));
			WatchMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			WatchMesh->SetCastShadow(false);
			WatchMesh->RegisterComponent();
			FTWSurfMesh M(20.f);
			const FLinearColor Gold(0.75f, 0.55f, 0.2f), Dial(0.88f, 0.85f, 0.76f), Hand2(0.05f, 0.05f, 0.05f);
			M[ETWSurf::Plain].AddPrism(FVector(-0.45f, 0, 0), FVector(0.45f, 0, 0), 2.5f, 2.5f, 16, Gold);       // корпус
			M[ETWSurf::Plain].AddPrism(FVector(0.45f, 0, 0), FVector(0.55f, 0, 0), 2.1f, 2.1f, 16, Dial);        // циферблат
			M[ETWSurf::Plain].AddBox(FVector(0.6f, 0, 0.7f), FVector(0.03f, 0.12f, 0.75f), Hand2);               // часовая
			M[ETWSurf::Plain].AddBox(FVector(0.6f, 0.75f, 0.1f), FVector(0.03f, 1.0f, 0.1f), Hand2);             // минутная
			for (int32 i = 0; i < 12; ++i)
			{
				const float A = i * PI / 6.f;
				M[ETWSurf::Plain].AddBox(FVector(0.58f, FMath::Sin(A) * 1.75f, FMath::Cos(A) * 1.75f), FVector(0.02f, 0.08f, 0.18f), Hand2);
			}
			M[ETWSurf::Plain].AddPrism(FVector(0, 0, 2.5f), FVector(0, 0, 3.3f), 0.45f, 0.45f, 8, Gold);         // заводная головка
			M[ETWSurf::Plain].AddPrism(FVector(0, 0, 3.4f), FVector(0, 0, 3.5f), 0.7f, 0.7f, 8, Gold);           // ушко
			// откинутая крышка на шарнире сбоку
			M[ETWSurf::Plain].AddPrism(FVector(0.8f, 3.2f, 0), FVector(1.6f, 4.9f, 0), 0.4f, 0.4f, 8, Gold);
			M[ETWSurf::Plain].AddBox(FVector(1.9f, 4.2f, 0), FVector(1.2f, 0.12f, 2.3f), Gold * 0.9f, 1.f, FRotator(0.f, -35.f, 0.f));
			// цепочка к жилетному карману
			for (int32 i = 0; i < 6; ++i)
			{
				const FVector P0(-0.5f - i * 0.6f, -0.4f * i, 3.5f - i * 2.2f), P1(-1.1f - i * 0.6f, -0.4f * (i + 1), 3.5f - (i + 1) * 2.2f);
				M[ETWSurf::Plain].AddPrism(P0, P1, 0.15f, 0.15f, 4, Gold);
			}
			M.ApplyTo(WatchMesh);
		}
		WatchMesh->SetWorldLocationAndRotation(Hand + N * (2.5f * S) + Up * (2.f * S), R);
		WatchMesh->SetWorldScale3D(FVector(S));
		WatchMesh->SetVisibility(true);
		if (GM && !(IdleVarFlags & 4) && K > 0.2f)
		{
			IdleVarFlags |= 4;
			GM->PlaySfx(TEXT("S_WatchTick"), Hand, 0.6f, 0.03f);
		}
	}
}

void ATWUnit::UpdateCrowbar()
{
	// ломик — у стрелков, инженеров и траперов: висит на спине, при вскрытии ящика — в правой руке
	const bool bHas = UnitClass == ETWUnitClass::Soldier || UnitClass == ETWUnitClass::Engineer || UnitClass == ETWUnitClass::Trapper;
	if (!bHas || !Body->GetSkeletalMeshAsset() || bDead)
	{
		if (Crowbar)
		{
			Crowbar->SetVisibility(false);
		}
		return;
	}
	if (!Crowbar)
	{
		Crowbar = NewObject<UProceduralMeshComponent>(this, TEXT("Crowbar"));
		Crowbar->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Crowbar->RegisterComponent();
		// воронёный шестигранник, крюк в облупленной красной краске с ржавчиной, обмотка рукояти
		FTWSurfMesh M(30.f);
		const FLinearColor Iron(0.1f, 0.1f, 0.105f), Paint(0.3f, 0.05f, 0.035f), Grip(0.12f, 0.1f, 0.08f);
		M[ETWSurf::Gun].AddPrism(FVector(0, 0, -30.f), FVector(0, 0, 30.f), 1.2f, 1.2f, 6, Iron);           // шестигранный стержень
		M[ETWSurf::Plain].AddPrism(FVector(0, 0, -30.f), FVector(0, 0, -20.f), 1.5f, 1.5f, 6, Grip);        // обмотка
		M[ETWSurf::Rust].AddPrism(FVector(0, 0, 30.f), FVector(3.f, 0, 35.f), 1.2f, 1.1f, 6, Paint);        // гнутый крюк
		M[ETWSurf::Rust].AddPrism(FVector(3.f, 0, 35.f), FVector(8.f, 0, 34.f), 1.1f, 0.9f, 6, Paint);
		M[ETWSurf::Rust].AddBox(FVector(9.5f, 0, 33.6f), FVector(1.8f, 1.6f, 0.5f), Paint);                // раздвоенный «гвоздодёр»
		M[ETWSurf::Gun].AddBox(FVector(0, 0, -31.5f), FVector(0.6f, 1.6f, 1.6f), Iron, 0.4f);             // плоское жало
		M.ApplyTo(Crowbar);
		bCrowbarInHand = true;   // форсировать первую привязку
	}
	const bool bWantHand = LootProp != INDEX_NONE && LootTimer > 0.35f && LootTimer < LootPryEnd;   // крышку бросает уже без ломика
	if (bWantHand != bCrowbarInHand || (bWantHand && !Crowbar->GetAttachParent()))
	{
		bCrowbarInHand = bWantHand;
		if (bWantHand)
		{
			Crowbar->AttachToComponent(Body, FAttachmentTransformRules::SnapToTargetNotIncludingScale, TEXT("hand_r"));
			Crowbar->SetRelativeLocationAndRotation(FVector(0.f, 0.f, -6.f), FRotator(0.f, 0.f, 90.f));
		}
		else
		{
			Crowbar->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
		}
	}
	if (!bWantHand)
	{
		// за спиной наискось, ПОВЕРХ шинели/ранца: ставим по костям в мире (оси костей не важны).
		// Замер по мешам: спина в 15-17 см за грудной костью, у инженера ранец — 22-24 см; стержень 1.2 см.
		const FVector Pelvis = Body->GetBoneLocation(TEXT("pelvis"));
		const FVector Neck = Body->GetBoneLocation(TEXT("neck"));
		const FVector Chest = Body->GetBoneLocation(TEXT("chest"));
		FVector Up = (Neck - Pelvis).GetSafeNormal();
		if (Up.IsNearlyZero())
		{
			Up = FVector::UpVector;
		}
		FVector Right = Body->GetBoneLocation(TEXT("clavicle_r")) - Body->GetBoneLocation(TEXT("clavicle_l"));
		Right = (Right - Up * FVector::DotProduct(Right, Up)).GetSafeNormal();
		FVector Fwd = FVector::CrossProduct(Right, Up).GetSafeNormal();
		if (Right.IsNearlyZero() || Fwd.IsNearlyZero())
		{
			Fwd = GetActorForwardVector();
			Right = FVector::CrossProduct(Up, Fwd).GetSafeNormal();
		}
		if (FVector::DotProduct(Fwd, GetActorForwardVector()) < 0.f)
		{
			Fwd = -Fwd;
		}
		const float S = Body->GetComponentScale().Z;
		const float Back = UnitClass == ETWUnitClass::Engineer ? 24.5f : 17.8f;   // вплотную к шинели/ранцу (было 20.5 — висел в воздухе)
		const FVector Axis = (Up * FMath::Cos(FMath::DegreesToRadians(35.f)) + Right * FMath::Sin(FMath::DegreesToRadians(35.f))).GetSafeNormal();
		const FVector Center = Chest + (Up * -11.f - Fwd * Back) * S;
		// ось ломика — локальная Z, крюк смотрит назад от спины (локальная X)
		Crowbar->SetWorldLocationAndRotation(Center, FRotationMatrix::MakeFromZX(Axis, -Fwd).Rotator());
		Crowbar->SetWorldScale3D(FVector(S));
	}
	Crowbar->SetVisibility(Body->IsVisible() && !bDowned);
}

void ATWUnit::SetWeaponsHidden(bool bHide)
{
	if (bHide == bWeaponsHidden || !Body->GetSkeletalMeshAsset())
	{
		return;
	}
	bWeaponsHidden = bHide;
	if (bHide)
	{
		// раненый выронил оружие, медику нужны обе руки, гуль рвёт тело руками
		for (const TCHAR* Weapon : GWeaponBones)
		{
			Body->HideBoneByName(FName(Weapon), EPhysBodyOp::PBO_None);
		}
		Body->HideBoneByName(TEXT("tool_r"), EPhysBodyOp::PBO_None);
		if (Faction == ETWFaction::Infected)
		{
			Body->HideBoneByName(TEXT("weapon_r"), EPhysBodyOp::PBO_None);
		}
	}
	else
	{
		bToolVisible = !bDigging;   // заново применить видимость оружия/кирки
		SetToolVisible(bDigging);
		UpdateCrowbar();
	}
}

void ATWUnit::SetToolVisible(bool bTool)
{
	if (bWeaponsHidden || bTool == bToolVisible || !Body->GetSkeletalMeshAsset())
	{
		return;
	}
	bToolVisible = bTool;

	// Кирка видна только во время копания, остальное время — оружие класса
	if (bTool)
	{
		Body->UnHideBoneByName(TEXT("tool_r"));
	}
	else
	{
		Body->HideBoneByName(TEXT("tool_r"), EPhysBodyOp::PBO_None);
	}

	// гулю — как всем: своё оружие (винтовка у стрелка, ничего у безоружного) видно, чужое скрыто.
	// Раньше у гуля тут переключалась несуществующая кость weapon_r, и винтовка, спрятанная на время схватки, не возвращалась.
	for (const TCHAR* Weapon : GWeaponBones)
	{
		const FName Bone(Weapon);
		const bool bMine = Visual.Weapons.Contains(Bone);
		if (bMine && !bTool)
		{
			Body->UnHideBoneByName(Bone);
		}
		else
		{
			Body->HideBoneByName(Bone, EPhysBodyOp::PBO_None);
		}
	}
}

UAnimSequence* ATWUnit::FindAnim(const FString& Key) const
{
	const TObjectPtr<UAnimSequence>* Found = Anims.Find(Key);
	return Found ? Found->Get() : nullptr;
}

USkeletalMesh* ATWUnit::GetGhostMesh() const
{
	return Body ? Body->GetSkeletalMeshAsset() : nullptr;
}

UAnimSequence* ATWUnit::GetGhostPose(bool bLow) const
{
	const FString Set = FString(Visual.AnimSet) + TEXT("_");
	if (UnitClass == ETWUnitClass::Shield)
	{
		if (UAnimSequence* A = FindAnim(Set + TEXT("Brace")))
		{
			return A;   // щитовик встаёт за щитом
		}
	}
	if (bLow)
	{
		for (const TCHAR* K : { TEXT("CrouchAim"), TEXT("CrouchIdle") })
		{
			if (UAnimSequence* A = FindAnim(Set + K))
			{
				return A;
			}
		}
	}
	for (const TCHAR* K : { TEXT("Aim"), TEXT("Idle") })
	{
		if (UAnimSequence* A = FindAnim(Set + K))
		{
			return A;
		}
	}
	return nullptr;
}

FTransform ATWUnit::GetBodyRelative() const
{
	return Body ? Body->GetRelativeTransform() : FTransform::Identity;
}

void ATWUnit::CopyHiddenBones(USkeletalMeshComponent* To) const
{
	if (!Body || !To || To->GetSkeletalMeshAsset() != Body->GetSkeletalMeshAsset())
	{
		return;
	}
	const int32 N = FMath::Min(Body->GetNumBones(), To->GetNumBones());
	for (int32 b = 0; b < N; ++b)
	{
		if (Body->IsBoneHidden(b))
		{
			To->HideBone(b, EPhysBodyOp::PBO_None);
		}
		else if (To->IsBoneHidden(b))
		{
			To->UnHideBone(b);
		}
	}
}

void ATWUnit::UpdateAnimation(float DeltaSeconds)
{
	TW_PERF(Anim);
	if (!Body->GetSkeletalMeshAsset())
	{
		return;
	}

	const bool bOrc = Faction == ETWFaction::Infected;
	if (ChainGripTarget.IsSet())
	{
		ChainGripBlend = FMath::Clamp(ChainGripBlend + DeltaSeconds * (bHoldingStoryChain ? 3.2f : -5.f), 0.f, 1.f);
		if (UTWAnimInstance* Anim = GetAnimInst())
		{
			Anim->SetGrip(Body->GetComponentTransform().InverseTransformPosition(ChainGripTarget.GetValue()),
				FMath::SmoothStep(0.f,1.f,ChainGripBlend));
		}
		if (!bHoldingStoryChain && ChainGripBlend<=0.f) { ChainGripTarget.Reset(); }
	}
	const FString Set = (LookAnimSet.IsEmpty() ? FString(Visual.AnimSet) : LookAnimSet) + TEXT("_");
	auto Key = [&](const TCHAR* Action) { return Set + Action; };

	FString Wanted;
	bool bLoop = true;
	bool bIdleBranch = false;
	// на колене: в укрытии или под огнём, когда стоит на месте; держим стойку ~2 с, чтобы не дёргался
	const bool bSpecial = bDowned || GetUpTimer > 0.f || bBandaging || bFeeding || FinishAnimTimer > 0.f || ShieldTransTimer > 0.f || MaskAnimTimer > 0.f
		|| ThrowTimer > 0.f || bBuilding;
	const bool bCanCrouch = !bDead && !bSpecial && !bDigging && !bBraced && Faction != ETWFaction::Infected && FindAnim(Key(TEXT("CrouchIdle"))) != nullptr;
	// из-за угла выглядывают стоя; под обстрелом и при перезарядке в бою — на колене
	const bool bPostHere = IsOnCoverPost();
	const bool bCrouchCond = bCanCrouch && PeekSide == 0 && (((bPostHere && bCoverPostLow) || bInCover || (Suppression > 0.3f && !(bPostHere && !bCoverPostLow)) || DuckTimer > 0.f || RummageTimer > 0.f || PlaceTimer > 0.f)
		|| ShellTimer > 0.f || (ReloadTimer > 0.f && Target.IsValid()));
	CrouchHold = bCrouchCond ? 2.f : FMath::Max(0.f, CrouchHold - DeltaSeconds);
	const bool bCrouch = bCanCrouch && !bMovedThisFrame && (bCrouchCond || CrouchHold > 0.f);
	if (bCrouch != bWasCrouch)
	{
		// плавный переход «сесть на колено / встать», если стоит на месте
		if (!bMovedThisFrame && FindAnim(Key(bCrouch ? TEXT("KneelDown") : TEXT("StandUp"))))
		{
			StanceTimer = 0.4f;
		}
		bWasCrouch = bCrouch;
	}
	StanceTimer = FMath::Max(0.f, StanceTimer - DeltaSeconds);

	if (bDead)
	{
		Wanted = TEXT("Death"); bLoop = false;
	}
	else if (bDowned && CarriedBy.IsValid() && !CarriedAnimKey.IsEmpty() && FindAnim(CarriedAnimKey))
	{
		Wanted = CarriedAnimKey;        // на плече у товарища / медик тащит за ремни
		bLoop = CarriedAnimKey.EndsWith(TEXT("Move")) || CarriedAnimKey.EndsWith(TEXT("Idle")) || CarriedAnimKey.EndsWith(TEXT("Dragged"));
	}
	else if (bDowned || bStoryFieldLitter)
	{
		// упал -> корчится / ползёт к своим
		bLoop = bStoryFieldLitter || DownedTime >= FallTime;
		Wanted = !bLoop ? TEXT("Wounded_Fall") : (bCrawling ? TEXT("Wounded_Crawl") : TEXT("Wounded_Writhe"));
		if (bLoop && !bCrawling && IsFinisherNear() && FindAnim(TEXT("Wounded_Plead")))
		{
			Wanted = TEXT("Wounded_Plead");   // видит, что идут добивать: закрылся руками, отползает
		}
	}
	else if (CarryPhase == 2 || CarryPhase == 4 || CarryPhase == 12)
	{
		Wanted = CarryPhase == 2 ? TEXT("Carry_Lift") : (CarryPhase == 4 ? TEXT("Carry_Drop") : TEXT("Medic_Drag"));
		bLoop = CarryPhase == 12;
	}
	else if (CarryPhase == 3)
	{
		// несёт на плече: шаг и стояние — синхронно с раненым (обе анимации стартуют в один кадр)
		CarryMoveHold = bMovedThisFrame ? 0.3f : FMath::Max(0.f, CarryMoveHold - DeltaSeconds);
		const bool bGo = CarryMoveHold > 0.f;
		const TCHAR* Mine = bGo ? TEXT("Carry_Move") : TEXT("Carry_Idle");
		if (CurrentAnimKey != Mine)
		{
			SetCarryAnims(Mine, bGo ? TEXT("Wounded_CarriedMove") : TEXT("Wounded_CarriedIdle"), 0.2f, true);
		}
		Wanted = Mine;
		bLoop = true;
	}
	else if (bHeldVictim && !HeldAnimKey.IsEmpty() && FindAnim(HeldAnimKey))
	{
		Wanted = HeldAnimKey;           // своя половина парной сцены
		bLoop = false;
	}
	else if (bHeldVictim && FindAnim(TEXT("Hit_Stabbed")))
	{
		Wanted = TEXT("Hit_Stabbed");   // согнулся от удара, оседает
		bLoop = false;
	}
	else if (HitReactTimer > 0.f && FindAnim(HitReactKey))
	{
		Wanted = HitReactKey;           // получил прикладом / штыком / кулаком — корпус дёрнулся
		bLoop = false;
	}
	else if (bOnHalberd && FindAnim(TEXT("Impaled")))
	{
		Wanted = TEXT("Impaled");   // скрючился на алебарде знаменосца
	}
	else if (DropTimer > 0.f && FindAnim(Key(TEXT("Run"))))
	{
		Wanted = Key(TEXT("Run"));   // прыжок с подножки вагона
	}
	else if (LandTimer > 0.f && FindAnim(Key(TEXT("StandUp"))))
	{
		Wanted = Key(TEXT("StandUp"));   // приземлился на полусогнутые — выпрямляется
		bLoop = false;
	}
	else if (bTurning && TurnTimer < 4.f && FindAnim(TEXT("Turn_Convulse")))
	{
		Wanted = TEXT("Turn_Convulse");   // обращается в гуля
	}
	else if (PairTimer > 0.f && FindAnim(Key(Faction == ETWFaction::Infected ? TEXT("Grab") : TEXT("Struggle"))))
	{
		Wanted = Key(Faction == ETWFaction::Infected ? TEXT("Grab") : TEXT("Struggle"));   // схватка с гулем
	}
	else if (GetUpTimer > 0.f)
	{
		Wanted = bWaitingForMedicInPlace && FindAnim(Key(TEXT("FieldGetUp"))) ? Key(TEXT("FieldGetUp")) : Key(TEXT("GetUp"));
		bLoop = false;
	}
	else if (MaskAnimTimer > 0.f)
	{
		Wanted = Key(bMaskGoal ? TEXT("MaskOn") : TEXT("MaskOff"));
		bLoop = false;
	}
	else if (ThrowTimer > 0.f)
	{
		Wanted = Key(TEXT("Throw"));
		bLoop = false;
	}
	else if (bBandaging)
	{
		if (Patient.IsValid() && Patient->bWaitingForMedicInPlace && FindAnim(TEXT("Medic_FieldBandage")))
		{
			Wanted = TEXT("Medic_FieldBandage");
			bLoop = false;
		}
		else
		{
			Wanted = (Patient.IsValid() && Patient->IsDowned()) ? TEXT("Medic_Bandage") : TEXT("Medic_Patch");
		}
	}
	else if (bFeeding)
	{
		Wanted = FindAnim(Key(TEXT("Feed"))) ? Key(TEXT("Feed")) : FString(TEXT("Ghoul_Feed"));   // стрелок ест, не выпуская винтовку
	}
	else if (FinishAnimTimer > 0.f)
	{
		Wanted = FindAnim(Key(TEXT("Finish"))) ? Key(TEXT("Finish")) : Key(Stats.bMelee ? TEXT("Attack") : TEXT("Shoot"));
		bLoop = false;
	}
	else if (ShieldTransTimer > 0.f)
	{
		// раскрыть щит в рост (присесть, упереть в землю) / сложить створки
		Wanted = Key(bBraced ? TEXT("Deploy") : TEXT("Fold"));
		bLoop = false;
	}
	else if (LootProp != INDEX_NONE && LootTimer > 0.f && LootTimer < 0.5f && FindAnim(Key(TEXT("Throw"))))   // рука за спину — достаёт ломик
	{
		Wanted = Key(TEXT("Throw"));
		bLoop = false;
	}
	else if (LootProp != INDEX_NONE && LootTimer > 0.f && LootTimer < LootPryEnd && FindAnim(TEXT("Loot_Open")))   // ломиком под крышку
	{
		Wanted = TEXT("Loot_Open");
	}
	else if (LootProp != INDEX_NONE && LootTimer >= LootPryEnd && LootTimer < LootTossEnd && FindAnim(TEXT("Loot_Toss")))   // отбросить крышку
	{
		Wanted = TEXT("Loot_Toss");
		bLoop = false;
	}
	else if (LootProp != INDEX_NONE && LootTimer >= LootTossEnd && LootTimer < LootRummageEnd && FindAnim(TEXT("Loot_Rummage")))   // порыться
	{
		Wanted = TEXT("Loot_Rummage");
	}
	else if (LootProp != INDEX_NONE && LootTimer >= LootRummageEnd && FindAnim(TEXT("Loot_Pocket")))   // встать, рассовать по карманам
	{
		Wanted = TEXT("Loot_Pocket");
		bLoop = false;
	}
	else if (RummageTimer > 0.f && FindAnim(TEXT("Loot_Rummage")))   // роется в ящике снабжения
	{
		Wanted = TEXT("Loot_Rummage");
	}
	else if (IsSeatedAtGun() && FindAnim(TEXT("MG_Sit")))
	{
		const ATWMachineGun* G = GunPost.Get();
		if (G && G->IsChangingBelt() && FindAnim(TEXT("Loot_Rummage")))
		{
			Wanted = TEXT("Loot_Rummage");   // С111: меняет ленту
		}
		else
		{
			Wanted = G && G->IsFiring() && FindAnim(TEXT("MG_Fire")) ? FString(TEXT("MG_Fire")) : FString(TEXT("MG_Sit"));
		}
	}
	else if (bDigging)
	{
		Wanted = TEXT("Dig");
	}
	else if (bBuilding)
	{
		Wanted = TEXT("Engineer_Build");
	}
	else if (BiteAnimTimer > 0.f)
	{
		Wanted = Key(TEXT("Attack"));
		bLoop = false;
	}
	else if (StrikeTimer > 0.f && FindAnim(StrikeKey))
	{
		Wanted = StrikeKey;             // удар вблизи: штык / приклад / кулак
		bLoop = false;
	}
	else if (MeleeKillTimer > 0.f)
	{
		Wanted = PairScene != INDEX_NONE ? FString(GTWPairScenes[PairScene].AttAnim)
			: Key(MeleeKillKind == 0 ? TEXT("Stab") : (MeleeKillKind == 1 ? TEXT("Shoot") : TEXT("Bash")));
		bLoop = false;
	}
	else if (ImpaleTimer > 0.f && FindAnim(Key(TEXT("Impale"))))
	{
		Wanted = Key(TEXT("Impale"));   // насадил, поднял, сбросил в сторону
		bLoop = false;
	}
	else if (ChargeTimer > 0.f && FindAnim(Key(TEXT("Charge"))))
	{
		Wanted = Key(TEXT("Charge"));   // рывок знаменосца: алебарда наперевес
	}
	else if (BashAnimTimer > 0.f && FindAnim(Key(TEXT("Bash"))))
	{
		Wanted = Key(TEXT("Bash"));     // толчок кромкой щита
		bLoop = false;
	}
	else if (FlareAnimTimer > 0.f && FindAnim(Key(TEXT("Flare"))))
	{
		Wanted = Key(TEXT("Flare"));    // вскинул ракетницу вверх
		bLoop = false;
	}
	else if (BinocTimer > 0.f && FindAnim(Key(TEXT("Binoc"))))
	{
		Wanted = Key(TEXT("Binoc"));    // офицер смотрит в бинокль
	}
	else if (AttackAnimTimer > 0.f)
	{
		Wanted = Stats.bMelee ? Key(TEXT("Attack")) : Key(bCrouch ? TEXT("CrouchShoot") : TEXT("Shoot"));
		if (!Stats.bMelee && bBraced && FindAnim(Key(TEXT("BraceShoot"))))
		{
			Wanted = Key(TEXT("BraceShoot"));   // щитовик стреляет из-за развёрнутого щита, не вставая
		}
		else if (!Stats.bMelee && !bCrouch && PeekSide != 0 && FindAnim(Key(PeekSide > 0 ? TEXT("PeekShootR") : TEXT("PeekShootL"))))
		{
			Wanted = Key(PeekSide > 0 ? TEXT("PeekShootR") : TEXT("PeekShootL"));   // выстрел, высунувшись из-за угла
		}
		bLoop = false;
	}
	else if (ReloadTimer > 0.f && !bMovedThisFrame && FindAnim(Key(TEXT("Reload"))))
	{
		Wanted = (bCrouch && FindAnim(Key(TEXT("CrouchReload")))) ? Key(TEXT("CrouchReload")) : Key(TEXT("Reload"));
		if (bBraced && FindAnim(Key(TEXT("BraceReload"))))
		{
			Wanted = Key(TEXT("BraceReload"));   // щитовик: за развёрнутым щитом, не вставая
		}
		bLoop = false;
	}
	else if (StanceTimer > 0.f && !bMovedThisFrame)
	{
		Wanted = Key(bCrouch ? TEXT("KneelDown") : TEXT("StandUp"));
		bLoop = false;
	}
	else if (!bMovedThisFrame && bCrouch && FindAnim(Key(TEXT("Duck")))
		&& (DuckTimer > 0.f || (ShellTimer > 0.f && !Target.IsValid())
			|| (bInCover && Target.IsValid() && Suppression > 0.45f && CooldownLeft > 0.6f)))
	{
		Wanted = Key(TEXT("Duck"));     // сжался за укрытием, ладонь на каске; к выстрелу — снова привстаёт
	}
	else if (bMovedThisFrame)
	{
		Wanted = (bRunOrder && FindAnim(Key(TEXT("Run")))) ? Key(TEXT("Run")) : Key(TEXT("Walk"));
	}
	else if (bBraced)
	{
		Wanted = Key(TEXT("Brace"));
	}
	else if ((bAiming || (bPostHere && !bBraced && ReloadTimer <= 0.f)) && !Stats.bMelee)
	{
		Wanted = Key(bCrouch ? TEXT("CrouchAim") : TEXT("Aim"));   // на посту за укрытием — поза как у силуэта, с оружием наготове
		if (!bCrouch && PeekSide != 0 && FindAnim(Key(PeekSide > 0 ? TEXT("PeekR") : TEXT("PeekL"))))
		{
			Wanted = Key(PeekSide > 0 ? TEXT("PeekR") : TEXT("PeekL"));   // выглядывает из-за угла
		}
	}
	else
	{
		Wanted = Key(bCrouch ? TEXT("CrouchIdle") : TEXT("Idle"));
		// давно стоит без дела: иногда — фото родных, греет руки дыханием, офицер смотрит на часы
		if (!bCrouch && !Target.IsValid() && !bSelected && Faction != ETWFaction::Infected && DeltaSeconds > 0.f)
		{
			bIdleBranch = true;
			if (IdleVarLeft > 0.f)
			{
				IdleVarLeft -= DeltaSeconds;
				if (IdleVarLeft > 0.f && FindAnim(IdleVarKey))
				{
					Wanted = IdleVarKey;
					bLoop = false;
				}
				else
				{
					IdleVarLeft = 0.f;
					IdleVarNext = FMath::FRandRange(14.f, 32.f);
				}
			}
			else if ((IdleVarNext -= DeltaSeconds) <= 0.f && CurrentAnimKey == Wanted && GetAnimInst() && GetAnimInst()->GetPosition() < 0.12f)
			{
				// вариация начинается ровно с кадра 0 базовой стойки и им же кончается — без скачка позы
				TArray<FString, TInlineAllocator<8>> Options;
				for (const TCHAR* V : { TEXT("IdlePhoto"), TEXT("IdleWarm"), TEXT("IdleWatch"), TEXT("IdleCheck"), TEXT("IdleWipe"), TEXT("IdleTap"), TEXT("Cough") })
				{
					if (FindAnim(Key(V)))
					{
						Options.Add(Key(V));
					}
				}
				IdleVarNext = FMath::FRandRange(14.f, 32.f);
				if (Options.Num() > 0)
				{
					IdleVarKey = Options[FMath::RandRange(0, Options.Num() - 1)];
					const UAnimSequence* VA = FindAnim(IdleVarKey);
					IdleVarDur = VA ? VA->GetPlayLength() : 4.f;
					IdleVarLeft = IdleVarDur;
					IdleVarFlags = 0;
					Wanted = IdleVarKey;
					bLoop = false;
					if (ATWGameMode* GMi = GetGM())
					{
						// звук вариации с её начала (затвор/барабан/стволы, тряпка, стук по щиту, кашель)
						const FVector At = GetActorLocation() + FVector(0, 0, 120);
						if (IdleVarKey.EndsWith(TEXT("IdleCheck")))
						{
							GMi->PlaySfx(UnitClass == ETWUnitClass::Trapper ? TEXT("S_CheckShotgun") : (MagSize == 7 ? TEXT("S_CheckRevolver") : TEXT("S_CheckRifle")), At, 0.6f, 0.04f);
						}
						else if (IdleVarKey.EndsWith(TEXT("IdleWipe")))
						{
							GMi->PlaySfx(TEXT("S_Wipe"), At, 0.45f, 0.05f);
						}
						else if (IdleVarKey.EndsWith(TEXT("IdleTap")))
						{
							GMi->PlaySfx(TEXT("S_ShieldTap"), At, 0.8f, 0.05f);
						}
						else if (IdleVarKey.EndsWith(TEXT("Cough")))
						{
							PlayCough();
						}
					}
				}
			}
		}
	}
	if (!bIdleBranch && IdleVarLeft > 0.f)
	{
		IdleVarLeft = 0.f;   // отвлёкся (приказ, враг, выделили) — убрал фото/часы
		IdleVarNext = FMath::Max(IdleVarNext, 8.f);
	}

	// анимация по сценарию важнее всего, кроме смерти и ранения
	if (!ScriptAnim.IsEmpty() && !bDead && !bDowned)
	{
		const FString K = FindAnim(ScriptAnim) ? ScriptAnim : Key(*ScriptAnim);
		if (UAnimSequence* SA = FindAnim(K))
		{
			if (CurrentAnimKey != K && !bScriptAnimLoop)
			{
				ScriptAnimLeft = SA->GetPlayLength();
			}
			Wanted = K;
			bLoop = bScriptAnimLoop;
			if (!bScriptAnimLoop && !bStorySyncTraversal && CurrentAnimKey == K)
			{
				ScriptAnimLeft -= DeltaSeconds;
				if (ScriptAnimLeft <= 0.f)
				{
					ScriptAnim.Reset();
				}
			}
		}
	}

	if (!FindAnim(Wanted))
	{
		Wanted = Key(TEXT("Idle"));
		bLoop = true;
	}

	// оружие снова в руках к концу подъёма (на колено -> встал), а не пока сидит на земле
	const bool bPassengerHandsFree = RidingStoryTrain.IsValid() && (bStorySeat || ScriptAnim == TEXT("Rifle_IdlePhoto"));
	SetWeaponsHidden(bCivilian || bPassengerHandsFree || bStoryFieldLitter || IsStoryPullActive() || PullController.IsValid() || IsShakingHands() || IsSeatedAtGun() || bDowned || CarryPhase >= 2 || bOnHalberd || bHeldVictim || bBandaging || (bFeeding && !bGhoulArmed) || bBuilding || (bTurning && TurnTimer < 4.f) || RummageTimer > 0.f || (LootProp != INDEX_NONE && LootTimer > 0.f) || GetUpTimer > GetUpTime * 0.4f);   // медику и строителю нужны обе руки
	SetToolVisible(bDigging);

	UTWAnimInstance* AnimI = GetAnimInst();
	if (Wanted != CurrentAnimKey || (AnimI && !AnimI->HasAnim()))
	{
		if (UAnimSequence* Anim = FindAnim(Wanted))
		{
			if (AnimI)
			{
				// плавный переход; шаг ходьбы и бега подхватывается с той же фазы
				float StartAt = 0.f;
				const bool bGait = Wanted.EndsWith(TEXT("Walk")) || Wanted.EndsWith(TEXT("Run")) || Wanted.EndsWith(TEXT("Charge"));
				const bool bWasGait = CurrentAnimKey.EndsWith(TEXT("Walk")) || CurrentAnimKey.EndsWith(TEXT("Run")) || CurrentAnimKey.EndsWith(TEXT("Charge"));
				if (bGait && bWasGait && AnimI->HasAnim())
				{
					StartAt = AnimI->GetPhase() * Anim->GetPlayLength();
				}
				else if (bLoop && (bGait || Wanted.EndsWith(TEXT("Idle"))))
				{
					// петли (стойка, шаг) стартуют со случайной фазы — толпа не дышит и не шагает в ногу
					StartAt = FMath::FRand() * Anim->GetPlayLength();
				}
				AnimI->Play(Anim, bLoop, ScriptAnimBlend > 0.f ? ScriptAnimBlend : AnimBlendFor(Wanted), StartAt);
				ScriptAnimBlend = 0.f;
			}
			else
			{
				Body->PlayAnimation(Anim, bLoop);
			}
			CurrentAnimKey = Wanted;
		}
	}

	// Шаг ног совпадает со скоростью движения
	float Rate = 1.f;
	if (bDead)
	{
		Rate = DeathRate;
	}
	else if (CurrentAnimKey.EndsWith(TEXT("Run")))
	{
		Rate = Stats.MoveSpeed * 1.65f / 340.f;   // Run-цикл 0.62 с ~ 2.1 м
	}
	else if (CurrentAnimKey.EndsWith(TEXT("Charge")))
	{
		Rate = 1.45f;
	}
	else if (CurrentAnimKey.EndsWith(TEXT("Reload")))
	{
		const UAnimSequence* RA = FindAnim(CurrentAnimKey);
		Rate = RA ? FMath::Clamp(RA->GetPlayLength() / FMath::Max(0.3f, ReloadTime), 0.5f, 2.f) : 1.f;
	}
	else if (CurrentAnimKey.EndsWith(TEXT("Walk")))
	{
		Rate = Stats.MoveSpeed * (bRunOrder ? 1.45f : 1.f) / (bOrc ? OrcWalkAnimSpeed : HumanWalkAnimSpeed);
	}
	// у каждого бойца свой темп стойки (±5 %), у гулей — и стойки, и шага (±9 %): не синхронный «балет»
	if (!bDead && (CurrentAnimKey.EndsWith(TEXT("Idle")) || (Faction == ETWFaction::Infected && CurrentAnimKey.EndsWith(TEXT("Walk")))))
	{
		const float Jit = FMath::Frac(static_cast<float>(GetUniqueID()) * 0.6180339f);
		Rate *= (Faction == ETWFaction::Infected) ? (0.91f + 0.18f * Jit) : (0.95f + 0.10f * Jit);
	}
	if (AnimI)
	{
		AnimI->SetRate(Rate);
	}
	else
	{
		Body->SetPlayRate(Rate);
	}
	// навесные предметы: ломик (спина/рука) и бинокль у глаз — каждый кадр, привязка меняется только при смене состояния
	UpdateCrowbar();
	UpdateBinoc();
	UpdateFlareGun();
	UpdateIdleProps();
	UpdateWeaponFx(DeltaSeconds);
	UpdateLid();
}


// Приказы


bool ATWUnit::IsIdle() const
{
	return !bDead && !bDowned && GetUpTimer <= 0.f && !bMoveOrder && Path.Num() == 0 && !Target.IsValid()
		&& !Patient.IsValid() && !Meal.IsValid() && !FinishTarget.IsValid() && FinishAnimTimer <= 0.f
		&& !bBuildOrder && !bThrowPending && ThrowTimer <= 0.f && CarryPhase == 0;
}

void ATWUnit::SetPathTo(const FIntPoint& Cell, const FVector* ExactGoal)
{
	if (!Grid.IsValid())
	{
		return;
	}

	TArray<FIntPoint> NewPath;
	StuckIndex = -1;
	const FVector Here = GetActorLocation();
	if (Grid->FindPath(Grid->WorldToCell(Here), Cell, NewPath, &Here, ExactGoal))
	{
		Path = MoveTemp(NewPath);
		PathIndex = 0;
		FinalOffset = FVector(FMath::FRandRange(-45.f, 45.f), FMath::FRandRange(-45.f, 45.f), 0.f);
	}
	else
	{
		Path.Reset();
		PathIndex = 0;
	}
}

void ATWUnit::SetCoverPost(const FVector& Dir, bool bLow)
{
	if (bDead || bDowned || Faction == ETWFaction::Infected)
	{
		return;
	}
	bCoverPost = true;
	bCoverPostLow = bLow;
	CoverPostDir = Dir.GetSafeNormal2D();
	CoverPostLoc = SlotLoc;
	if (ArriveFace.IsNearlyZero())
	{
		ArriveFace = CoverPostDir;      // встать лицом туда, куда смотрел силуэт
	}
}

bool ATWUnit::IsOnCoverPost() const
{
	return bCoverPost && !bDead && !bDowned && !bMovedThisFrame && Path.Num() == 0 && FVector::Dist2D(GetActorLocation(), CoverPostLoc) < 90.f;
}

void ATWUnit::CommandMoveTo(const FIntPoint& TargetCell, bool bForced, const FVector* ExactGoal)
{
	ScriptAnim.Reset();
	bStorySeat = false;
	LeaveGunPost();
	bCoverPost = false;                 // новый приказ снимает с поста
	PlaceKind = 0;
	PlaceTimer = 0.f;
	LootProp = INDEX_NONE;
	RummageTimer = 0.f;
	bHasOrderSpot = false;
	bRunOrder = false;
	if (bDead || bDowned)
	{
		return;
	}
	if (bBraced)
	{
		ShieldTransTimer = ShieldFoldTime;   // сперва сложить створки, потом идти
		CurrentAnimKey.Reset();
	}
	if (bForced)
	{
		// приказ игрока важнее перевязки и добивания
		if (bStoryFieldLitter)
		{
			// Recovery leaves the patient on the stretcher until the evacuation order.
			bStoryFieldLitter = false;
			GetUpTimer = GetUpTime;
			CurrentAnimKey.Reset();
		}
		if (ATWUnit* P = Patient.Get())
		{
			P->StopTreatment(this);
		}
		Patient = nullptr;
		bBandaging = false;
		FinishTarget = nullptr;
	}
	bBraced = false;
	Target = nullptr;
	bForcedTarget = false;
	if (bForced)
	{
		bThrowPending = false;
		bBuildOrder = false;
		bBuilding = false;
	}
	bHasSlot = false;   // обычный приказ «иди туда» — без места в строю (CommandMoveToSpot выставит его после)
	SetPathTo(TargetCell, ExactGoal);
	bMoveOrder = bForced && Path.Num() > 0;
}

void ATWUnit::CommandMoveToSpot(const FVector& Spot, const FVector& FaceDir)
{
	if (!Grid.IsValid() || bDead || bDowned)
	{
		return;
	}
	const FIntPoint Cell = Grid->WorldToCell(Spot);
	const bool bHere = FVector::Dist2D(GetActorLocation(), Spot) < 5.f;
	if (bHere)
	{
		// уже на месте — только развернуться (щитовик перекладывает щит)
		if (bBraced && !FaceDir.IsNearlyZero())
		{
			bBraced = false;
			ShieldTransTimer = ShieldFoldTime;
			CurrentAnimKey.Reset();
		}
		Target = nullptr;
		bForcedTarget = false;
		bCoverPost = false;
		StopMoving();
	}
	else
	{
		CommandMoveTo(Cell, true, &Spot);
		// Cell paths omit the starting cell, so an in-cell command still needs
		// a final waypoint for FollowPath to apply the requested world offset.
		if (Grid->WorldToCell(GetActorLocation()) == Cell && Grid->IsOpen(Cell))
		{
			Path.Add(Cell);
			PathIndex = 0;
			bMoveOrder = true;
		}
		FinalOffset = Spot - Grid->CellToWorld(Cell);
		FinalOffset.Z = 0.f;
	}
	bHasSlot = true;                                   // место в строю: его держат, с него не выталкивают
	SlotLoc = FVector(Spot.X, Spot.Y, GetActorLocation().Z);
	ArriveFace = FaceDir.GetSafeNormal2D();
	OrderSpot = FVector(Spot.X, Spot.Y, 0.f);
	bHasOrderSpot = !bHere;
	OrderSpotTime = GetWorld()->GetTimeSeconds();
	bBraceOnArrive = UnitClass == ETWUnitClass::Shield && !ArriveFace.IsNearlyZero();
}

bool ATWUnit::GetOrderSpot(FVector& OutSpot, FVector& OutFace) const
{
	if (!bHasOrderSpot || bDead || bDowned || FVector::Dist2D(GetActorLocation(), OrderSpot) < 45.f
		|| GetWorld()->GetTimeSeconds() - OrderSpotTime > 25.0)
	{
		return false;
	}
	OutSpot = OrderSpot;
	OutFace = ArriveFace;
	return true;
}

bool ATWUnit::CanOrderBayonet() const
{
	return IsActive() && !bCivilian && !bStoryPassive && Faction != ETWFaction::Infected &&
		(UnitClass == ETWUnitClass::Soldier || UnitClass == ETWUnitClass::Engineer || UnitClass == ETWUnitClass::Medic) &&
		FindAnim(TEXT("Rifle_Jab"));
}

bool ATWUnit::CanBeBayonetTarget(ETWFaction AttackingFaction) const
{
	return IsActive() && TW::AreEnemies(AttackingFaction, Faction) &&
		(!bStoryPassive || RequiresBayonetOrder());
}

float ATWUnit::GetBayonetReach() const
{
	return 130.f * Body->GetComponentScale().Z;
}

void ATWUnit::CommandAttack(ATWUnit* Enemy, bool bUseBayonet)
{
	if (bUseBayonet && (!CanOrderBayonet() || !Enemy || !Enemy->CanBeBayonetTarget(Faction))) { return; }
	if (Enemy && Enemy->RequiresBayonetOrder() && !bUseBayonet) { return; }
	LeaveGunPost();
	bCoverPost = false;
	LootProp = INDEX_NONE;
	RummageTimer = 0.f;
	bHasOrderSpot = false;
	if (bDead || bDowned || !Enemy || !Enemy->IsAlive())
	{
		return;
	}
	if (ATWUnit* P = Patient.Get())
	{
		P->StopTreatment(this);
	}
	Patient = nullptr;
	bBandaging = false;
	bMoveOrder = false;
	bThrowPending = false;
	bBuildOrder = false;
	bBuilding = false;
	Target = Enemy;
	bForcedTarget = true;
	bBayonetOrder = bUseBayonet;
	if (bUseBayonet)
	{
		bSeekingCover = false;
		bHasSlot = false;
		PlaceKind = 0;
		PlaceTimer = 0.f;
		FinishTarget = nullptr;
		StopMoving();
	}
	RepathTimer = 0.f;
}

void ATWUnit::CommandStop()
{
	LeaveGunPost();
	bCoverPost = false;
	PlaceKind = 0;
	PlaceTimer = 0.f;
	LootProp = INDEX_NONE;
	RummageTimer = 0.f;
	bHasOrderSpot = false;
	bThrowPending = false;
	bBuildOrder = false;
	bBuilding = false;
	Target = nullptr;
	bForcedTarget = false;
	bMoveOrder = false;
	StopMoving();
}

void ATWUnit::StopMoving()
{
	bRunOrder = false;
	Path.Reset();
	PathIndex = 0;
	StuckIndex = -1;
	StuckRepaths = 0;
	DetourTime = 0.f;
	ClimbProp = INDEX_NONE;
	FollowProp = INDEX_NONE;
}

void ATWUnit::ToggleBrace()
{
	if (bDead || bDowned || UnitClass != ETWUnitClass::Shield)
	{
		return;
	}
	bBraced = !bBraced;
	ShieldTransTimer = bBraced ? ShieldDeployTime : ShieldFoldTime;
	CurrentAnimKey.Reset();
	if (bBraced)
	{
		StopMoving();
		bMoveOrder = false;
	}
}

void ATWUnit::SetSelected(bool bInSelected)
{
	bSelected = bInSelected && !bDead && !bDowned;
	SelectionRing->SetVisibility(bSelected);
}


// Основной цикл


void ATWUnit::Tick(float DeltaSeconds)
{
	TW_PERF(UnitTick);
	Super::Tick(DeltaSeconds);
	UpdateLod(DeltaSeconds);
	if (HeldBook) { UpdateHeldBookPose(); }

	if (StoryShadowMaterial && StoryShadowRevealLeft > 0.f)
	{
		StoryShadowRevealLeft = FMath::Max(0.f, StoryShadowRevealLeft - DeltaSeconds);
		StoryShadowMaterial->SetScalarParameterValue(TEXT("ShadowStrength"),
			FMath::SmoothStep(0.f, 1.f, StoryShadowRevealLeft / StoryShadowRevealDuration));
	}

	if (bDead)
	{
		// регдолл: ждём, пока тело уляжется, и замораживаем позу
		if (bRagdoll && !bFrozen)
		{
			RagdollTime += DeltaSeconds;
			// «мышцы» слабеют: сначала тело держит позу и валится по инерции, потом обмякает
			if (bMotorsOn)
			{
				const float K = FMath::Clamp(1.f - RagdollTime / MotorFadeTime, 0.f, 1.f);
				if (K <= 0.f)
				{
					Body->SetAllMotorsAngularPositionDrive(false, false);
					Body->bUpdateJointsFromAnimation = false;
					bMotorsOn = false;
				}
				else
				{
					Body->SetAllMotorsAngularDriveParams(MotorStrength * K * K, MotorDamping * K + 40.f, 1.0e7f);
				}
			}
			const float Speed = Body->GetPhysicsLinearVelocity(TEXT("pelvis")).Size();
			StillTime = Speed < 12.f ? StillTime + DeltaSeconds : 0.f;
			const bool bFellThrough = Body->GetBoneLocation(TEXT("pelvis")).Z < GetActorLocation().Z - 300.f;
			if (RagdollTime > 6.f || (RagdollTime > 1.2f && StillTime > 0.5f) || bFellThrough)
			{
				FreezeRagdoll();
			}
		}
		return;
	}

	// вздрагивание от попадания: тело дёргается от стрелка и возвращается
	if (HitFlinch > 0.f)
	{
		HitFlinch = FMath::Max(0.f, HitFlinch - DeltaSeconds);
		const float K = FMath::Sin(PI * (1.f - HitFlinch / FlinchTime));
		Body->SetRelativeLocation(GetActorTransform().InverseTransformVectorNoScale(HitDir) * 10.f * K);
	}
	else if (!Body->GetRelativeLocation().IsNearlyZero())
	{
		Body->SetRelativeLocation(FVector::ZeroVector);
	}

	CooldownLeft -= DeltaSeconds;
	if (ReloadTimer > 0.f)
	{
		if (!(bSeekingCover && Path.Num() > 0))
		{
			ReloadTimer -= DeltaSeconds;   // бежит в укрытие — перезаряжается уже там
		}
		if (ReloadTimer <= 0.f || bDowned)
		{
			ReloadTimer = 0.f;
			Ammo = MagSize;
		}
	}
	else if (MagSize > 0 && Ammo < MagSize && !Target.IsValid() && !bMovedThisFrame && !bDowned && !bDead
		&& !bDigging && !bBuilding && !bBandaging && ThrowTimer <= 0.f && AttackAnimTimer <= 0.f)
	{
		StartReload();   // затишье — дозарядиться
	}
	PainCooldown -= DeltaSeconds;
	AttackAnimTimer = FMath::Max(0.f, AttackAnimTimer - DeltaSeconds);
	BashAnimTimer = FMath::Max(0.f, BashAnimTimer - DeltaSeconds);
	BiteCooldownLeft -= DeltaSeconds;
	BiteAnimTimer = FMath::Max(0.f, BiteAnimTimer - DeltaSeconds);
	ShieldTransTimer = FMath::Max(0.f, ShieldTransTimer - DeltaSeconds);
	Suppression = FMath::Max(0.f, Suppression - 0.28f * DeltaSeconds);
	DuckTimer = FMath::Max(0.f, DuckTimer - DeltaSeconds);
	ShellTimer = FMath::Max(0.f, ShellTimer - DeltaSeconds);
	PeekSeekTimer -= DeltaSeconds;
	GrenadeCooldown -= DeltaSeconds;
	// гранаты пополняются у своей базы
	if (Grenades < Stats.Grenades && Grid.IsValid() && Faction != ETWFaction::Infected)
	{
		if (FVector::Dist2D(GetActorLocation(), Grid->CellToWorld(Grid->GetBaseCell(Faction))) < 1000.f)
		{
			ResupplyTimer += DeltaSeconds;
			if (ResupplyTimer > 12.f)
			{
				ResupplyTimer = 0.f;
				++Grenades;
			}
		}
		else
		{
			ResupplyTimer = 0.f;
		}
	}
	bAiming = false;

	UpdateInfection(DeltaSeconds);
	if (bDead || IsActorBeingDestroyed())
	{
		return;
	}
	if (ATWGameMode* GMs = GetGM())
	{
		// гули рычат, кирка стучит
		if (Faction == ETWFaction::Infected)
		{
			// ест — чавкает; видит людей — рычит; бродит — стонет и бормочет бред (не больше трёх голосов разом)
			GrowlTimer -= DeltaSeconds;
			if (GrowlTimer <= 0.f)
			{
				const bool bAggro = Target.IsValid() && FVector::DistSquared2D(Target->GetActorLocation(), GetActorLocation()) < 1600.f * 1600.f;
				GrowlTimer = bFeeding ? FMath::FRandRange(1.2f, 2.2f) : (bAggro ? FMath::FRandRange(3.f, 6.5f) : FMath::FRandRange(7.f, 16.f));
				if (GMs->TryGhoulVoice())
				{
					const FVector At = GetActorLocation() + FVector(0, 0, 140);
					if (bFeeding)
					{
						static const TCHAR* Eat[4] = { TEXT("S_GEat0"), TEXT("S_GEat1"), TEXT("S_GEat2"), TEXT("S_GEat3") };
						GMs->PlaySfx(Eat[FMath::RandRange(0, 3)], At, 0.6f, 0.1f);
					}
					else if (bAggro)
					{
						static const TCHAR* Gr[10] = { TEXT("S_GGrowl0"), TEXT("S_GGrowl1"), TEXT("S_GGrowl2"), TEXT("S_GGrowl3"), TEXT("S_GGrowl4"),
							TEXT("S_GGrowl5"), TEXT("S_GGrowl6"), TEXT("S_GGrowl7"), TEXT("S_GGrowl8"), TEXT("S_GGrowl9") };
						GMs->PlaySfx(Gr[FMath::RandRange(0, 9)], At, 0.7f, 0.08f);
					}
					else if (FMath::FRand() < 0.55f)
					{
						static const TCHAR* Mo[10] = { TEXT("S_GMoan0"), TEXT("S_GMoan1"), TEXT("S_GMoan2"), TEXT("S_GMoan3"), TEXT("S_GMoan4"),
							TEXT("S_GMoan5"), TEXT("S_GMoan6"), TEXT("S_GMoan7"), TEXT("S_GMoan8"), TEXT("S_GMoan9") };
						GMs->PlaySfx(Mo[FMath::RandRange(0, 9)], At, 0.55f, 0.08f);
					}
					else
					{
						static const TCHAR* Mu[8] = { TEXT("S_GMutter0"), TEXT("S_GMutter1"), TEXT("S_GMutter2"), TEXT("S_GMutter3"),
							TEXT("S_GMutter4"), TEXT("S_GMutter5"), TEXT("S_GMutter6"), TEXT("S_GMutter7") };
						GMs->PlaySfx(Mu[FMath::RandRange(0, 7)], At, 0.5f, 0.05f);
					}
				}
			}
		}
		if (bDigging)
		{
			// звук и пыль — ровно в момент удара кирки в анимации
			if (!bWasDigging)
			{
				DigCycle = 0.f;
			}
			const float Prev = DigCycle;
			DigCycle += DeltaSeconds;
			if (Prev < DigStrikeTime && DigCycle >= DigStrikeTime)
			{
				const FVector Face = GetActorLocation() + GetActorForwardVector() * 95.f;
				if (GMs->TryPlayGroup(TEXT("dig"), 0.08f))
				{
					GMs->PlaySfx(PickRandom({ TEXT("S_Dig0"), TEXT("S_Dig1"), TEXT("S_Dig2"), TEXT("S_Dig3") }), Face, 0.5f, 0.06f);
				}
				GMs->AddEffect(ETWFx::Dust, Face + FVector(0, 0, 70), 34.f, 0.7f);
			}
			if (DigCycle >= 1.f)
			{
				DigCycle -= 1.f;
			}
		}
		bWasDigging = bDigging;
	}

	UpdateGas(DeltaSeconds);
	if (bDead || IsActorBeingDestroyed())
	{
		return;
	}
	if (bHeldVictim)
	{
		// стоит на штыке / под выстрелом: двигает его добивающий; тот пропал — падает сам
		bMovedThisFrame = false;
		ATWUnit* B = HeldBy.Get();
		if (!B || !B->IsAlive() || B->MeleeKillVictim.Get() != this)
		{
			bHeldVictim = false;
			HeldBy = nullptr;
			if (!HeldAnimKey.IsEmpty() && !bHeldHurt)
			{
				// парная сцена оборвалась до удара (добивающего убили) — вырвался и живёт дальше
				HeldAnimKey.Reset();
				CurrentAnimKey.Reset();
				return;
			}
			HeldAnimKey.Reset();
			PendingImpulse = FVector(0, 0, 100.f);
			TakeHit(Stats.MaxHealth * 3.f, B);
			return;
		}
		UpdateAnimation(DeltaSeconds);
		return;
	}
	if (HitReactTimer > 0.f)
	{
		// реакция на удар вблизи: полсекунды не стреляет и не идёт
		HitReactTimer -= DeltaSeconds;
		bMovedThisFrame = false;
		UpdateAnimation(DeltaSeconds);
		return;
	}
	if (bOnHalberd)
	{
		// висит на алебарде: позицию каждый кадр задаёт знаменосец; погиб/упал знаменосец — тело слетает само
		bMovedThisFrame = false;
		ATWUnit* B = ImpaledBy.Get();
		if (!B || !B->IsActive() || B->ImpaleVictim.Get() != this)
		{
			bOnHalberd = false;
			ImpaledBy = nullptr;
			if (B && B->ImpaleVictim.Get() == this)
			{
				B->ImpaleVictim = nullptr;
			}
			PendingImpulse = FVector(0, 0, 150.f);
			TakeHit(Stats.MaxHealth * 3.f, B);
			return;
		}
		UpdateAnimation(DeltaSeconds);
		return;
	}
	if (bDowned)
	{
		bMovedThisFrame = false;
		UpdateDowned(DeltaSeconds);
		if (!bDead && !IsActorBeingDestroyed())
		{
			UpdateAnimation(DeltaSeconds);
		}
		return;
	}
	if (IsStoryPullActive()) { TickStoryPull(DeltaSeconds); return; }
	if (!PullController.IsExplicitlyNull())
	{
		if (!PullController.IsValid()) { ReleaseStoryPullPose(); }
		return;
	}
	// On the moving deck the carriage owns our position. Crowd avoidance would push riders off the step.
	if (bStoryFieldLitter || RidingStoryTrain.IsValid())
	{
		if (IsShakingHands()) { TickHandshake(DeltaSeconds); return; }
		if (IsTrainWalking())
		{
			StoryTraverseLeft = FMath::Max(0.f,StoryTraverseLeft-DeltaSeconds);
			const float T = 1.f-StoryTraverseLeft/StoryTraverseDuration;
			const FVector Travel = StoryTraverseTo-StoryTraverseFrom;
			const float EndYaw = StoryTraverseEndYaw.GetValue();
			const bool bSittingDown = ScriptAnim == TEXT("Civ_SitDown");
			const float WalkYaw = !bSittingDown && Travel.SizeSquared2D()>1.f ? Travel.Rotation().Yaw : EndYaw;
			float Facing = StoryTraverseStartYaw + FMath::FindDeltaAngleDegrees(StoryTraverseStartYaw,WalkYaw)*FMath::SmoothStep(0.f,.22f,T);
			Facing += FMath::FindDeltaAngleDegrees(WalkYaw,EndYaw)*FMath::SmoothStep(.70f,1.f,T);
			const float Progress = bSittingDown ? FMath::SmoothStep(.1f,.88f,T) : T;
			SetActorRelativeLocation(FMath::Lerp(StoryTraverseFrom,StoryTraverseTo,Progress));
			SetActorRelativeRotation(FRotator(0,Facing,0));
			if (StoryTraverseLeft<=0.f)
			{
				bTrainWalking = false;
				PlayScriptAnim(bSittingDown ? TEXT("Civ_Sit") : TEXT("none"),true,.15f);
			}
		}
		bMovedThisFrame = false;
		UpdateAnimation(DeltaSeconds);
		return;
	}
	if (StoryShadowMaterial && Faction == ETWFaction::Infected)
	{
		StoryShadowMaterial->SetVectorParameterValue(TEXT("HeadCenter"), Body->GetBoneLocation(TEXT("head")) + FVector(0, 0, 9));
	}
	if (StoryTraverseLeft > 0.f)
	{
		bMovedThisFrame = false;
		if (StoryShieldPhase == EStoryShieldPhase::Close && StoryShieldVictim.IsValid())
		{
			StoryShieldVictim->FaceTowards(GetActorLocation(), DeltaSeconds);
		}
		StoryTraverseLeft = FMath::Max(0.f, StoryTraverseLeft - DeltaSeconds);
		const float T = 1.f - StoryTraverseLeft / StoryTraverseDuration;
		const float Progress = bStorySlide ? T * T * (2.f - T) : FMath::SmoothStep(0.f, 1.f, T);
		SetActorLocation(FMath::Lerp(StoryTraverseFrom, StoryTraverseTo, Progress));
		if (StoryTraverseEndYaw.IsSet())
		{
			const float WalkYaw = (StoryTraverseTo - StoryTraverseFrom).Rotation().Yaw;
			const float Turn = FMath::SmoothStep(0.f, 1.f, FMath::Clamp((T - 0.68f) / 0.32f, 0.f, 1.f));
			SetActorRotation(FRotator(0.f, WalkYaw + FMath::FindDeltaAngleDegrees(WalkYaw, StoryTraverseEndYaw.GetValue()) * Turn, 0.f));
		}
		if (bStorySyncTraversal)
		{
			const float Turn = StoryTraverseFrom.Equals(StoryTraverseTo, 0.5f)
				? Progress
				: FMath::SmoothStep(0.f, 1.f, FMath::Clamp(T * 12.f, 0.f, 1.f));
			SetActorRotation(FRotator(0.f, StoryTraverseStartYaw + StoryTraverseTurn * Turn, 0.f));
		}
		UpdateAnimation(DeltaSeconds);
		if (bStorySyncTraversal)
		{
			if (UTWAnimInstance* Instance = GetAnimInst(); Instance && Instance->GetCurrent())
			{
				Instance->SetPosition(T * Instance->GetCurrent()->GetPlayLength());
				Instance->SetRate(0.f);
			}
			bStorySyncTraversal = StoryTraverseLeft > 0.f;
		}
		if (bWalkingAtStorySeat && StoryTraverseLeft <= 0.f)
		{
			bWalkingAtStorySeat = false;
			PlayScriptAnim(TEXT("none"), false, .12f);
		}
		return;
	}
	if (bHoldingStoryChain)
	{
		bMovedThisFrame = false;
		UpdateAnimation(DeltaSeconds);
		return;
	}
	if (EvacuationListPartner.IsValid())
	{
		// Their walks have completed. Other units can pass them without changing
		// the distance between the two wrists while the paper changes hands.
		bMovedThisFrame = false;
		if (ScriptAnim == TEXT("Civ_Walk")) { PlayScriptAnim(TEXT("Civ_Idle"), true, .12f); }
		UpdateAnimation(DeltaSeconds);
		return;
	}
	if (bFittingStoryKit)
	{
		bMovedThisFrame = false;
		if (ScriptAnim == TEXT("Civ_Walk"))
		{
			PlayScriptAnim(TEXT("Civ_Idle"), true, 0.12f);
		}
		UpdateAnimation(DeltaSeconds);
		if (StoryKit && !StoryKit->GetAttachParent() && ScriptAnim == TEXT("Civ_Equip"))
		{
			if (UTWAnimInstance* Anim = GetAnimInst(); Anim && Anim->GetPosition() >= StoryKitGripTime)
			{
				Anim->SetPosition(StoryKitGripTime);
				Anim->SetRate(0.f);
			}
		}
		return;
	}
	if (IsStoryShieldRescuing())
	{
		bMovedThisFrame = false;
		const bool bWasWindingUp = StoryShieldPhase == EStoryShieldPhase::Bash;
		TickStoryShieldRescue(DeltaSeconds);
		UpdateAnimation(DeltaSeconds);
		const bool bContact = bWasWindingUp && StoryShieldPhase == EStoryShieldPhase::Fall;
		if (StoryShieldPhase == EStoryShieldPhase::Bash || bContact)
		{
			// A long mesh tick can consume the whole swing. Sample the windup on
			// the same timeline as the impact, and present contact for one frame.
			if (UTWAnimInstance* Anim = GetAnimInst(); Anim && CurrentAnimKey == TEXT("Shield_Bash") && Anim->GetCurrent())
			{
				const float ContactTime = Anim->GetCurrent()->GetPlayLength() * 0.5f;
				Anim->SetPosition(bContact ? ContactTime : FMath::Clamp(ContactTime - StoryShieldLeft, 0.f, ContactTime));
				Anim->SetRate(0.f);
				if (bContact)
				{
					UE_LOG(LogTemp, Log, TEXT("TWStory: shield rescue knockdown cue=S_ShieldBodyImpact phase=%.2f"), Anim->GetPhase());
				}
			}
		}
		return;
	}
	// Remain on the planted mark for the conversation. Ordinary idle separation
	// and returning to a formation slot would move the speaker away from the child.
	if (ATWUnit* Witness = StoryShieldWitness.Get())
	{
		if (bStoryPassive && !bMoveOrder && !bForcedTarget && !bHasOrderSpot && Path.IsEmpty() && !bBraced)
		{
			bMovedThisFrame = false;
			FaceTowards(Witness->GetActorLocation(), DeltaSeconds);
			UpdateAnimation(DeltaSeconds);
			return;
		}
		StoryShieldWitness.Reset();
	}
	if (HandshakePartner.IsValid())
	{
		TickHandshake(DeltaSeconds);
		return;
	}
	if (bLockedStoryPose)
	{
		bMovedThisFrame = false;
		return;
	}
	if (DropTimer > 0.f || LandTimer > 0.f)
	{
		bMovedThisFrame = false;
		if (DropTimer > 0.f)
		{
			// A story trigger can start the drop during this tick. Its elapsed time belongs to the previous pose.
			if (GFrameCounter != DropStartFrame)
			{
				DropTimer = FMath::Max(0.f, DropTimer - DeltaSeconds);
			}
			const float K = 1.f - DropTimer / FMath::Max(0.05f, DropDuration);
			FVector P = FMath::Lerp(DropFrom, DropTo, K);
			P.Z += FMath::Sin(PI * K) * 38.f;   // дуга прыжка
			SetActorLocation(P);
			if (DropTimer <= 0.f)
			{
				SetActorLocation(DropTo);
				LandTimer = 0.38f;
				if (ATWGameMode* GMd = GetGM())
				{
					GMd->AddEffect(ETWFx::Dust, DropTo + FVector(0, 0, 10.f), 38.f, 0.8f);
					GMd->PlaySfx(TEXT("S_Land"), DropTo, 0.6f, 0.15f);
				}
			}
		}
		else
		{
			LandTimer = FMath::Max(0.f, LandTimer - DeltaSeconds);
		}
		UpdateAnimation(DeltaSeconds);
		return;
	}
	if (GetUpTimer > 0.f)
	{
		bMovedThisFrame = false;
		GetUpTimer -= DeltaSeconds;
		if (GetUpTimer <= 0.f) { bWaitingForMedicInPlace = false; }
		if (GetUpTimer <= 0.f && FMath::FRand() < 0.6f)
		{
			if (ATWGameMode* GMt = GetGM())
			{
				GMt->GetBarks().Say(*GMt, this, ETWBark::Thanks);   // «Спасибо, брат.»
			}
		}
		UpdateAnimation(DeltaSeconds);
		return;
	}

	if (Caretaker.IsValid() && (!Caretaker->IsActive() || Caretaker->Patient.Get() != this))
	{
		Caretaker = nullptr;
		TreatTime = 0.f;
	}
	bDirectMove = false;
	bool bBusy = false;
	const bool bRoleBusy = UpdateRoleAbilities(DeltaSeconds);   // бинокль / рывок / оглушён
	const bool bMasking = MaskAnimTimer > 0.f || bRoleBusy;   // надевает противогаз — больше ничего не делает
	// заметил гранату: отбежать от неё или залечь
	if (GrenadeReactDelay >= 0.f)
	{
		GrenadeReactDelay -= DeltaSeconds;
		GrenadeSeenFuse -= DeltaSeconds;
		if (GrenadeReactDelay < 0.f)
		{
			GrenadeReactDelay = -1.f;
			const FVector Me = GetActorLocation();
			FVector Away = (Me - GrenadeSeen).GetSafeNormal2D();
			if (Away.IsNearlyZero())
			{
				Away = -GetActorForwardVector();
			}
			const float Need = ATWGrenade::BlastRadius + 140.f - FVector::Dist2D(Me, GrenadeSeen);
			bool bRun = false;
			if (Need > 0.f && !bBraced && !bCoverPost && GrenadeSeenFuse > 0.7f && Grid.IsValid())
			{
				for (const float Ang : { 0.f, 35.f, -35.f, 70.f, -70.f, 110.f, -110.f })
				{
					const FVector Dir = Away.RotateAngleAxis(Ang, FVector::UpVector);
					const FVector Spot = Me + Dir * (Need + 120.f);
					const FIntPoint C = Grid->WorldToCell(Spot);
					if (!Grid->IsOpen(C) || !Grid->HasLineOfSight(Me + FVector(0, 0, 60), Spot + FVector(0, 0, 60)))
					{
						continue;
					}
					if (ATWUnit* P = Patient.Get())
					{
						P->StopTreatment(this);
					}
					Patient = nullptr;
					bBandaging = false;
					bThrowPending = false;
					bBuilding = false;
					SetPathTo(C);
					if (Path.Num() > 0)
					{
						FinalOffset = Spot - Grid->CellToWorld(C);
						FinalOffset.Z = 0.f;
						bMoveOrder = true;
						bRun = true;
						break;
					}
				}
			}
			if (!bRun && Need > -100.f)
			{
				DuckTimer = FMath::Max(0.6f, GrenadeSeenFuse + 0.5f);   // некуда бежать — ничком
				StopMoving();
				bMoveOrder = false;
			}
			AddSuppression(0.4f);
		}
	}
	if (!bMasking && Faction != ETWFaction::Infected)
	{
		bBusy = UpdateLooting(DeltaSeconds) || UpdatePlacing(DeltaSeconds) || UpdateGrenade(DeltaSeconds);
		if (!bBusy && UnitClass == ETWUnitClass::Engineer)
		{
			bBusy = UpdateBuilding(DeltaSeconds);
		}
	}
	if (UnitClass == ETWUnitClass::Medic && bMedicAuto && !bMasking && !bBusy)
	{
		bBusy = UpdateMedicWork(DeltaSeconds);
	}
	else if (Faction == ETWFaction::Infected && !bStoryPassive)
	{
		bBusy = UpdateFeeding(DeltaSeconds);
	}
	if (!bBusy && !bMasking && Faction != ETWFaction::Infected && UnitClass != ETWUnitClass::Medic && UnitClass != ETWUnitClass::Banner
		&& UnitClass != ETWUnitClass::Shield)
	{
		bBusy = UpdateCarry(DeltaSeconds);   // вынести лежачего товарища к медику
	}
	if (!bBusy && FinishAnimTimer <= 0.f && !bMasking)
	{
		UpdateCombat(DeltaSeconds);
	}
	if (!bBusy && !bMasking && Faction != ETWFaction::Infected && UnitClass != ETWUnitClass::Medic)
	{
		bBusy = UpdateFinishing(DeltaSeconds);
	}
	UpdateAbilities(DeltaSeconds);
	const bool bPinned = bRoleBusy || bBandaging || bFeeding || FinishAnimTimer > 0.f || ShieldTransTimer > 0.f || MaskAnimTimer > 0.f
		|| ThrowTimer > 0.f || bBuilding || (DuckTimer > 0.f && !bMoveOrder) || bStorySeat;   // складывая щит / надевая маску / бросая / сидя — стоит
	bMovedThisFrame = (bPinned ? false : FollowPath(DeltaSeconds)) || bDirectMove;
	// шаги по гравию — по пройденному пути (бег — шаг длиннее); общий ограничитель, чтобы толпа не сливалась в шум
	{
		const FVector Here = GetActorLocation();
		const float Moved = StepPrev.IsZero() ? 0.f : FVector::Dist2D(Here, StepPrev);
		StepPrev = Here;
		if (bMovedThisFrame && Moved < 200.f)
		{
			StepAccum += Moved;
			const float Speed = Moved / FMath::Max(DeltaSeconds, 0.001f);
			const float Stride = Speed > 330.f ? 120.f : 80.f;
			if (StepAccum >= Stride)
			{
				StepAccum = 0.f;
				static double LastStep = 0.0;
				static int32 StepsThisWindow = 0;
				const double Now = GetWorld()->GetTimeSeconds();
				if (Now - LastStep > 0.25) { StepsThisWindow = 0; }
				if (StepsThisWindow < 6)
				{
					++StepsThisWindow;
					LastStep = Now;
					if (ATWGameMode* SGM = GetGM())
					{
						const bool bGhoul = Faction == ETWFaction::Infected;
						SGM->PlaySfx(*FString::Printf(TEXT("S_Step%d"), FMath::RandRange(0, 7)), Here,
							(Speed > 330.f ? 0.32f : 0.22f) * (bGhoul ? 0.8f : 1.f), bGhoul ? 0.06f : 0.1f);
					}
				}
			}
		}
		else if (!bMovedThisFrame)
		{
			StepAccum = 0.f;
		}
	}
	if (CarryPhase >= 2 && CarryPhase != 11)
	{
		PlaceCarried();   // раненый — на плече / у рук медика, вслед за шагом
	}

	// прибыл по приказу с направлением: развернуться, щитовик — упереть щит
	if (!ArriveFace.IsNearlyZero() && !bMovedThisFrame && Path.Num() == 0 && ShieldTransTimer <= 0.f)
	{
		if (Target.IsValid() && !bBraceOnArrive)
		{
			ArriveFace = FVector::ZeroVector;
		}
		else
		{
			FaceTowards(GetActorLocation() + ArriveFace * 200.f, DeltaSeconds);
			if (FVector::DotProduct(GetActorForwardVector().GetSafeNormal2D(), ArriveFace) > 0.985f)
			{
				if (bBraceOnArrive && !bBraced)
				{
					ToggleBrace();
				}
				ArriveFace = FVector::ZeroVector;
				bBraceOnArrive = false;
			}
		}
	}
	if (IsOnCoverPost() && !Target.IsValid() && ArriveFace.IsNearlyZero() && !CoverPostDir.IsNearlyZero() && ShieldTransTimer <= 0.f)
	{
		FaceTowards(GetActorLocation() + CoverPostDir * 200.f, DeltaSeconds);   // смотрит в свой сектор
	}
	const bool bKneelingAtPatient = bBandaging && Patient.IsValid() && (Patient->bStoryFieldLitter || Patient->bWaitingForMedicInPlace);
	if (!bMovedThisFrame && !bDigging && !bPinned && !bStorySeat && !bKneelingAtPatient && ArriveFace.IsNearlyZero())
	{
		UpdateSeparation(DeltaSeconds);
	}

	UpdateAnimation(DeltaSeconds);
}

void ATWUnit::FaceTowards(const FVector& WorldTarget, float DeltaSeconds)
{
	FVector Dir = WorldTarget - GetActorLocation();
	Dir.Z = 0.f;
	if (!Dir.IsNearlyZero())
	{
		const FRotator Desired(0.f, Dir.Rotation().Yaw, 0.f);
		SetActorRotation(FMath::RInterpTo(GetActorRotation(), Desired, DeltaSeconds, 10.f));
	}
}

bool ATWUnit::FollowPath(float DeltaSeconds)
{
	TW_PERF(Follow);
	bDigging = false;

	if (!Grid.IsValid() || !Path.IsValidIndex(PathIndex))
	{
		if (Path.Num() > 0)
		{
			StopMoving();
		}
		bMoveOrder = false;
		return false;
	}

	const FIntPoint Next = Path[PathIndex];
	const ETWCell NextCell = Grid->GetCell(Next);

	if (NextCell == ETWCell::Bedrock)
	{
		StopMoving();
		return false;
	}

	if (NextCell == ETWCell::Rock)
	{
		// в забое копает один: остальные ждут рядом, а не лезут всей толпой в одну точку
		ATWGameMode* GMd = GetGM();
		FaceTowards(Grid->CellToWorld(Next), DeltaSeconds);
		if (GMd && !GMd->TryClaimDig(Next, this))
		{
			// забой занят: отойти на шаг назад и в сторону (у каждого своё место), а не стоять в спине копающего
			const FVector Face = Grid->CellToWorld(Next);
			const FIntPoint Prev = PathIndex > 0 ? Path[PathIndex - 1] : Grid->WorldToCell(GetActorLocation());
			const FVector Base = Grid->CellToWorld(Prev);
			const FVector DigDir = (Face - Base).GetSafeNormal2D();
			const FVector Lat(-DigDir.Y, DigDir.X, 0.f);
			const uint32 Id = GetUniqueID();
			const float SlotL = (float(int32(Id % 3)) - 1.f) * 70.f;
			const float SlotB = 25.f + 70.f * float((Id / 3) % 2);
			FVector Wait = Base - DigDir * SlotB + Lat * SlotL;
			if (!Grid->IsOpen(Grid->WorldToCell(Wait)))
			{
				Wait = Base - DigDir * SlotB;
			}
			Wait.Z = GetActorLocation().Z;
			const FVector ToW = Wait - GetActorLocation();
			const float DW = ToW.Size2D();
			if (DW > 15.f && Grid->IsOpen(Grid->WorldToCell(Wait)))
			{
				SetActorLocation(GetActorLocation() + ToW / DW * FMath::Min(DW, Stats.MoveSpeed * 0.6f * DeltaSeconds));
			}
			return false;
		}
		bDigging = true;
		Grid->AddDigProgress(Next, Stats.DigPower * DigSpeedScale * DeltaSeconds);
		return false;
	}

	const bool bLastCell = PathIndex == Path.Num() - 1;
	FVector TargetLoc = Grid->CellToWorld(Next) + (bLastCell ? FinalOffset : FVector::ZeroVector);
	TargetLoc.Z = GetActorLocation().Z;
	if (bLastCell)
	{
		// точка укрытия/угла у стены или у ящика могла лежать в зоне отступа (58 см от скалы) —
		// боец бежал в стену бесконечно (его отталкивало каждый кадр). Цель сдвигаем туда, куда можно встать.
		for (int32 It = 0; It < 3; ++It)
		{
			const FVector Fix = Grid->WallPushOut(TargetLoc, WallClearance + 3.f) + Grid->PropPushOut(TargetLoc, 27.f);
			if (Fix.SizeSquared2D() < 1.f)
			{
				break;
			}
			const FVector Moved = TargetLoc + FVector(Fix.X, Fix.Y, 0.f);
			if (!Grid->IsOpen(Grid->WorldToCell(Moved)))
			{
				break;
			}
			TargetLoc = Moved;
		}
	}

	const FVector Delta = TargetLoc - GetActorLocation();
	const float Distance = Delta.Size2D();
	if (Grid->WaitForStoryDoor(GetActorLocation(), TargetLoc))
	{
		StuckIndex = -1;
		FaceTowards(TargetLoc, DeltaSeconds);
		return false;
	}

	// страховка от «бега в стену» — если 1.2 с не приблизился к точке пути ни на 8 см:
	// у последней точки (или в 90 см от неё) — считаем, что пришёл; иначе путь заново (2 раза), потом стоп
	const ATWGameMode* GMs = GetGM();
	if (GMs && GMs->IsTrainBlocking(GetActorLocation(), TargetLoc))
	{
		StuckIndex = -1;    // ждёт поезд — это не застревание
	}
	else if (StuckIndex != PathIndex || DetourTime > 0.f || FollowProp != INDEX_NONE)
	{
		StuckIndex = PathIndex;
		StuckBestDist = Distance;
		StuckTimer = 0.f;
	}
	else if (Distance < StuckBestDist - 8.f)
	{
		StuckBestDist = Distance;
		StuckTimer = 0.f;
	}
	else
	{
		StuckTimer += DeltaSeconds;
		if (StuckTimer > 1.2f)
		{
			StuckTimer = 0.f;
			StuckIndex = -1;
			if (Distance < (bLastCell ? 32.f : 90.f))
			{
				++PathIndex;
				if (!Path.IsValidIndex(PathIndex))
				{
					StopMoving();
					if (bHasSlot)
					{
						SlotLoc = GetActorLocation();
					}
				}
				return true;
			}
			if (StuckRepaths < 2)
			{
				++StuckRepaths;
				const FIntPoint Goal = Path.Last();
				const FVector KeepOffset = FinalOffset;
				const FVector GoalPosition = Grid->CellToWorld(Goal) + KeepOffset;
				SetPathTo(Goal, &GoalPosition);
				FinalOffset = KeepOffset;
				return true;
			}
			StuckRepaths = 0;
			StopMoving();
			bSeekingCover = false;
			return false;
		}
	}
	// под огнём (подавление) бегут пригнувшись — медленнее; колючка цепляет и рвёт (гулей — ранит)
	float Slow = 1.f;
	if (Grid->IsWireNear(GetActorLocation()))
	{
		Slow = 0.4f;
		if (Faction == ETWFaction::Infected)
		{
			WireHurt += DeltaSeconds;
			if (WireHurt > 0.6f)
			{
				WireHurt = 0.f;
				if (ATWGameMode* GMw = GetGM())
				{
					GMw->AddEffect(ETWFx::GhoulBlood, GetActorLocation() + FVector(0, 0, 60), 22.f, 0.5f);
				}
				TakeHit(5.f, nullptr);
				if (bDead || bDowned)
				{
					return false;
				}
			}
		}
	}
	const float RunMul = (bRunOrder ? 1.65f : 1.f) * (GetBuff() == 2 ? 1.25f : 1.f);
	const float Step = Stats.MoveSpeed * RunMul * (1.f - 0.4f * Suppression * (bRunOrder ? 0.5f : 1.f)) * Slow * MoveMul * DeltaSeconds
		* (ClimbProp != INDEX_NONE ? 0.4f : 1.f);   // через мешки перелезают медленно

	ATWGameMode* GMm = GetGM();
	// поезд на путях: сквозь бронепоезд не ходят — ждут у путей, пока он не уедет
	if (GMm && GMm->IsTrainBlocking(GetActorLocation(), TargetLoc))
	{
		FaceTowards(TargetLoc, DeltaSeconds);
		return false;
	}

	// точка пути внутри бочки/ящика (реквизит стоит посреди клетки) — считаем пройденной, иначе упрёмся
	if (Distance < 110.f && Path.IsValidIndex(PathIndex + 1) && Grid->PropPushOut(TargetLoc, 24.f).SizeSquared() > 25.f)
	{
		++PathIndex;
		return true;
	}

	if (Distance <= Step)
	{
		SetActorLocation(TargetLoc + ClearanceFix(TargetLoc, Step));
		++PathIndex;
		if (!Path.IsValidIndex(PathIndex))
		{
			StopMoving();
			if (bHasSlot)
			{
				SlotLoc = GetActorLocation();   // пришёл на своё место в строю
			}
		}
	}
	else
	{
		// обходим стоящих товарищей, а не толкаем их с мест (строй не «расталкивается» прохожими)
		FVector MoveDir = Delta / Distance;
		// реквизит поперёк дороги (путь по клеткам его не видит) — обойти у свободного конца или перелезть
		{
			const FVector Here = GetActorLocation();
			PropCheckTimer -= DeltaSeconds;
			const bool bCheckNow = PropCheckTimer <= 0.f;
			if (bCheckNow)
			{
				PropCheckTimer = 0.15f;
			}
			if (DetourTime <= 0.f && ClimbProp == INDEX_NONE && FollowProp == INDEX_NONE && bCheckNow)
			{
				int32 Blk = INDEX_NONE;
				FVector Via = TargetLoc;
				bool bClimb = false;
				if (Grid->PropBlocking(Here, Here + MoveDir * FMath::Min(Distance, 170.f), 24.f, Blk, Via, bClimb))
				{
					if (bClimb)
					{
						ClimbProp = Blk;
						ClimbTime = 3.5f;
					}
					else if (FVector::Dist2D(Via, Here) > 20.f)
					{
						DetourLoc = Via;
						DetourTime = 2.5f;
					}
					else
					{
						// обойти у концов нельзя (раньше боец шёл прямо в ящик/бочку и упирался) — идём вдоль предмета
						FollowProp = Blk;
						FollowTime = 3.2f;
						bFollowFlipped = false;
						const FVector N0 = Grid->PropAway(Blk, Here);
						const FVector T0(-N0.Y, N0.X, 0.f);
						const float Side = FVector::DotProduct(T0, (TargetLoc - Here).GetSafeNormal2D());
						FollowSign = FMath::Abs(Side) > 0.08f ? FMath::Sign(Side) : ((GetUniqueID() & 1) ? 1.f : -1.f);
					}
				}
			}
			if (FollowProp != INDEX_NONE)
			{
				FollowTime -= DeltaSeconds;
				const FVector N = Grid->PropAway(FollowProp, Here);
				const FVector Tn(-N.Y * FollowSign, N.X * FollowSign, 0.f);
				const float Gap = Grid->PropDistance(FollowProp, Here);
				const FVector Dir = (Tn + N * (Gap < 34.f ? 0.45f : (Gap > 60.f ? -0.3f : 0.f))).GetSafeNormal2D();
				const FVector Probe = Here + Dir * 55.f;
				bool bEnd = FollowTime <= 0.f || N.IsNearlyZero();
				if (!bEnd && (!Grid->IsOpen(Grid->WorldToCell(Probe)) || Grid->WallPushOut(Probe, 40.f).Size2D() > 14.f))
				{
					if (!bFollowFlipped)
					{
						bFollowFlipped = true;      // с этой стороны стена — пробуем с другой
						FollowSign = -FollowSign;
					}
					else
					{
						bEnd = true;                // тупик с обеих сторон: перелезть, если это ящики/мешки
						if (Grid->PropClimbable(FollowProp))
						{
							ClimbProp = FollowProp;
							ClimbTime = 3.5f;
						}
					}
				}
				else if (!bEnd)
				{
					MoveDir = Dir;
					if (bCheckNow)
					{
						int32 Blk2 = INDEX_NONE;
						FVector Via2 = TargetLoc;
						bool bClimb2 = false;
						const FVector ToT = (TargetLoc - Here).GetSafeNormal2D();
						if (!Grid->PropBlocking(Here, Here + ToT * FMath::Min(Distance, 170.f), 24.f, Blk2, Via2, bClimb2) || Blk2 != FollowProp)
						{
							bEnd = true;            // дорога к точке свободна
						}
					}
				}
				if (bEnd)
				{
					FollowProp = INDEX_NONE;
				}
			}
			if (DetourTime > 0.f)
			{
				DetourTime -= DeltaSeconds;
				const FVector DV = (DetourLoc - Here) * FVector(1.f, 1.f, 0.f);
				if (DV.Size() < 25.f)
				{
					DetourTime = 0.f;
				}
				else
				{
					MoveDir = DV.GetSafeNormal();
				}
			}
			if (ClimbProp != INDEX_NONE)
			{
				ClimbTime -= DeltaSeconds;
				// перелез: отошёл от мешков на ширину тела (или долго — сдаёмся, дальше обычная страховка от застревания)
				if (ClimbTime <= 0.f || (ClimbTime < 3.1f && Grid->PropDistance(ClimbProp, Here) > 30.f))
				{
					ClimbProp = INDEX_NONE;
				}
			}
		}
		if (GMm && Distance > 40.f)
		{
			const FVector MyLoc = GetActorLocation();
			FVector Steer = FVector::ZeroVector;
			for (const ATWUnit* O : GMm->GetUnits())
			{
				if (!O || O == this || !O->IsActive() || O->bMovedThisFrame || O == PairPartner.Get() || O->Faction != Faction)
				{
					continue;
				}
				FVector D = O->GetActorLocation() - MyLoc;
				D.Z = 0.f;
				const float Ahead = FVector::DotProduct(D, MoveDir);
				if (Ahead <= 0.f || Ahead > 115.f || Ahead > Distance + 30.f)
				{
					continue;
				}
				const FVector Lat = D - MoveDir * Ahead;
				const float LatDist = Lat.Size();
				if (LatDist > 64.f)
				{
					continue;
				}
				const FVector Away = LatDist > 2.f ? -Lat / LatDist : FVector(-MoveDir.Y, MoveDir.X, 0.f);
				Steer += Away * (1.f - LatDist / 64.f) * (1.f - Ahead / 115.f);
			}
			if (!Steer.IsNearlyZero())
			{
				const FVector Dir2 = (MoveDir + Steer.GetClampedToMaxSize(1.f) * 1.4f).GetSafeNormal2D();
				if (Grid->IsOpen(Grid->WorldToCell(MyLoc + Dir2 * (Step + 30.f))))
				{
					MoveDir = Dir2;
				}
			}
		}
		const FVector NewLoc = GetActorLocation() + MoveDir * Step;
		SetActorLocation(NewLoc + ClearanceFix(NewLoc, Step));   // скользит вдоль бочек, ящиков и неровных стен, а не сквозь них
		FaceTowards(GetActorLocation() + MoveDir * (bWalkBackward ? -100.f : 100.f), DeltaSeconds);   // медик с раненым пятится
	}
	return true;
}

bool ATWUnit::IsSeatedAtGun() const
{
	const ATWMachineGun* G = GunPost.Get();
	return G && !bMovedThisFrame && !bDowned && FVector::Dist2D(GetActorLocation(), G->GetSeat()) < 60.f;
}

FVector ATWUnit::ClearanceFix(const FVector& Loc, float Step) const
{
	if (!Grid.IsValid())
	{
		return FVector::ZeroVector;
	}
	const FVector Fix = Grid->PropPushOut(Loc, 24.f, ClimbProp) + Grid->WallPushOut(Loc, WallClearance);
	if (Fix.IsNearlyZero())
	{
		return FVector::ZeroVector;
	}
	const FVector Clamped = FVector(Fix.X, Fix.Y, 0.f).GetClampedToMaxSize(Step * 1.5f + 3.f);
	return Grid->IsOpen(Grid->WorldToCell(Loc + Clamped)) ? Clamped : FVector::ZeroVector;
}

void ATWUnit::UpdateSeparation(float DeltaSeconds)
{
	TW_PERF(Separation);
	ATWGameMode* GM = GetGM();
	if (!GM || !Grid.IsValid())
	{
		return;
	}

	const FVector MyLoc = GetActorLocation();
	FVector Push = FVector::ZeroVector;
	// своё место в строю держим: прохожие (идущие мимо) не толкают; кто без места — уступает тому, кто на месте
	const bool bOnSlot = bHasSlot && !Target.IsValid() && FVector::DistSquared2D(MyLoc, SlotLoc) < 130.f * 130.f;
	const bool bHoldPost = IsOnCoverPost();
	for (const ATWUnit* Other : GM->GetUnits())
	{
		if (!Other || Other == this || !Other->IsActive() || Other == PairPartner.Get()
			|| Other->StoryShieldVictim.Get() == this || StoryShieldVictim.Get() == Other)
		{
			continue;
		}
		const bool bInf = Faction == ETWFaction::Infected || Other->Faction == ETWFaction::Infected;
		if (bHoldPost && Other->Faction == Faction) continue;
		float W = 1.f;
		if (!bInf)
		{
			if (Other->bMovedThisFrame)
			{
				continue;                       // идущий мимо обходит сам (FollowPath)
			}
			const bool bOtherOnSlot = Other->bHasSlot && FVector::DistSquared2D(Other->GetActorLocation(), Other->SlotLoc) < 130.f * 130.f;
			if (bOnSlot)
			{
				W = bOtherOnSlot ? 0.3f : 0.f;   // два места рядом — чуть разойтись; чужак без места — уступит он
			}
		}
		if (W <= 0.f)
		{
			continue;
		}
		FVector D = MyLoc - Other->GetActorLocation();
		D.Z = 0.f;
		const float DistSq = D.SizeSquared();
		const float MinDist = bInf ? 95.f : 70.f;
		if (DistSq < MinDist * MinDist)
		{
			const float Dist = FMath::Sqrt(DistSq);
			Push += (Dist > 1.f ? D / Dist : FVector(FMath::FRandRange(-1.f, 1.f), FMath::FRandRange(-1.f, 1.f), 0.f)) * (MinDist - Dist) * W;
		}
	}
	// сдвинули (толчок, взрыв) — понемногу возвращается на своё место
	if (bOnSlot)
	{
		const FVector Back = SlotLoc - MyLoc;
		if (Back.Size2D() > 8.f)
		{
			Push += FVector(Back.X, Back.Y, 0.f) * 0.6f;
		}
	}

	// твёрдый реквизит: сквозь ящики, вагонетки, бочки и мешки не проходят — обходят; от неровной скалы — отступ
	Push += Grid->PropPushOut(MyLoc, 26.f, ClimbProp) * 1.5f;   // через мешки, которые сейчас перелезает, — не выталкивать
	Push += Grid->WallPushOut(MyLoc, WallClearance) * 1.5f;
	if (!Push.IsNearlyZero())
	{
		const FVector NewLoc = MyLoc + Push.GetClampedToMaxSize(60.f) * FMath::Min(1.f, DeltaSeconds * 5.f);
		if (Grid->IsOpen(Grid->WorldToCell(NewLoc)))
		{
			SetActorLocation(NewLoc);
		}
	}
}


// Бой и способности


void ATWUnit::UpdateBayonetOrder(float DeltaSeconds)
{
	ATWUnit* Enemy = Target.Get();
	if (!Enemy || !Enemy->CanBeBayonetTarget(Faction) || !CanOrderBayonet())
	{
		CommandStop();
		return;
	}
	const FVector From = GetActorLocation(), To = Enemy->GetActorLocation();
	if (FVector::DistSquared2D(From, To) <= FMath::Square(GetBayonetReach()) && Grid->HasLineOfSight(From, To))
	{
		StopMoving();
		FaceTowards(To, DeltaSeconds);
		if (CooldownLeft <= 0.f && TryMeleeStrike(Enemy, true)) { CooldownLeft = Stats.AttackCooldown; }
		return;
	}
	RepathTimer -= DeltaSeconds;
	if (RepathTimer > 0.f) { return; }
	RepathTimer = .35f;
	const FIntPoint Goal = Grid->WorldToCell(To);
	if (Path.IsEmpty() || Path.Last() != Goal) { SetPathTo(Goal); }
	if (Path.IsEmpty() && Grid->WorldToCell(From) == Goal && Grid->IsOpen(Goal))
	{
		Path.Add(Goal);
		PathIndex = 0;
	}
	FinalOffset = To - Grid->CellToWorld(Goal);
	FinalOffset.Z = 0.f;
}

void ATWUnit::UpdateCombat(float DeltaSeconds)
{
	TW_PERF(Combat);
	PeekSide = 0;
	if (StunTimer > 0.f)
	{
		return;
	}
	if (bCivilian || bStoryPassive)
	{
		Target = nullptr;   // мирный житель не стреляет и не лезет в драку; 117 — и тот, кто ждёт своей сцены
		return;
	}
	ATWGameMode* GM = GetGM();
	if (!GM || !Grid.IsValid())
	{
		return;
	}

	if (bBayonetOrder)
	{
		if (bForcedTarget && !bMoveOrder) { UpdateBayonetOrder(DeltaSeconds); return; }
		bBayonetOrder = false;
	}

	if (Target.IsValid() && (!Target->IsAlive() || (Target->IsDowned() && !bForcedTarget)))
	{
		Target = nullptr;
		bForcedTarget = false;
	}

	if (bMoveOrder)
	{
		return;
	}
	CoverTimer -= DeltaSeconds;
	if (bSeekingCover)
	{
		CoverSeekTime += DeltaSeconds;
		if (Path.Num() > 0 && CoverSeekTime < 8.f)
		{
			return;   // бежим к укрытию
		}
		if (Path.Num() > 0)
		{
			StopMoving();   // не добежал за 8 с — укрытие недостижимо, воюет с места
		}
		bSeekingCover = false;
		CoverSeekTime = 0.f;
	}

	SearchTimer -= DeltaSeconds;
	if (!Target.IsValid() && SearchTimer <= 0.f)
	{
		SearchTimer = 0.3f + FMath::FRand() * 0.2f;
		Target = GM->FindNearestEnemy(this, GetSightRange());
		if (Target.IsValid() && GetWorld()->GetTimeSeconds() - LastEnemySeen > 12.0)
		{
			// гули — «нечисть»; люди противника — иногда «еретики/безбожники» или «святоши/фанатики»
			const ETWBark Sit = Target->Faction == ETWFaction::Infected ? ETWBark::Ghouls : (FMath::FRand() < 0.55f ? ETWBark::Insult : ETWBark::Spotted);
			if (!GM->GetBarks().Say(*GM, this, Sit) && Sit == ETWBark::Insult)
			{
				GM->GetBarks().Say(*GM, this, ETWBark::Spotted);
			}
		}
	}

	if (!Target.IsValid())
	{
		return;
	}
	LastEnemySeen = GetWorld()->GetTimeSeconds();

	const FVector MyLoc = GetActorLocation();
	const FVector TargetLoc = Target->GetActorLocation();
	const float Dist = FVector::Dist2D(MyLoc, TargetLoc);

	if (!bForcedTarget && Dist > GetSightRange() * 1.5f)
	{
		Target = nullptr;
		return;
	}

	// Гуль: вблизи бросается кусать
	if (Stats.BiteRange > 0.f && Target->Faction != ETWFaction::Infected)
	{
		if (Dist <= Stats.BiteRange + 40.f)
		{
			StopMoving();
			FaceTowards(TargetLoc, DeltaSeconds);
			if (BiteCooldownLeft <= 0.f && !Target->IsPaired() && !IsPaired() && FMath::FRand() < 0.55f && StartGrab(Target.Get()))
			{
				return;   // вцепился — дальше схватка
			}
			if (BiteCooldownLeft <= 0.f)
			{
				BiteCooldownLeft = Stats.BiteCooldown * FMath::FRandRange(0.9f, 1.2f);
				BiteAnimTimer = 0.9f;
				Target->ReceiveBite(this, Stats.BiteDamage * FMath::FRandRange(0.8f, 1.2f), Stats.InfectPerBite);
			}
			return;
		}
		if (Dist < 700.f)
		{
			RepathTimer -= DeltaSeconds;
			if (RepathTimer <= 0.f || Path.Num() == 0)
			{
				RepathTimer = 0.4f;
				SetPathTo(Grid->WorldToCell(TargetLoc));
			}
			return;
		}
	}

	const float Reach = Stats.AttackRange;
	bool bSight = Stats.bMelee || Grid->HasLineOfSight(MyLoc, TargetLoc);
	if (!bSight && Dist <= Reach && Faction != ETWFaction::Infected && FindAnim(FString(Visual.AnimSet) + TEXT("_PeekR")))
	{
		// стоит за углом — центр закрыт стеной, а высунувшись вбок враг виден: стреляет из-за угла
		int8 Side = 0;
		if (CanPeekFrom(MyLoc, TargetLoc, Side))
		{
			bSight = true;
			PeekSide = Side;
		}
	}
	const bool bInRange = Dist <= Reach && bSight;

	if (bInRange)
	{
		// Под огнём — ищем укрытие рядом (ящики, вагонетки, мешки, выступы скал)
		bInCover = GM->CoverFactor(MyLoc, TargetLoc) < 0.99f;
		// держать дистанцию: враг слишком близко — отойти назад, к своим
		RetreatTimer -= DeltaSeconds;
		if (Stance == 2 && !bCoverPost && !Stats.bMelee && Dist < Reach * 0.55f && RetreatTimer <= 0.f)
		{
			RetreatTimer = 2.5f;
			const FVector Away = (MyLoc - TargetLoc).GetSafeNormal2D();
			for (const float Ang : { 0.f, 35.f, -35.f, 70.f, -70.f })
			{
				const FVector Spot = MyLoc + Away.RotateAngleAxis(Ang, FVector::UpVector) * 350.f;
				if (Grid->IsOpen(Grid->WorldToCell(Spot)))
				{
					SetPathTo(Grid->WorldToCell(Spot));
					if (Path.Num() > 0)
					{
						bSeekingCover = true;
						CoverSeekTime = 0.f;
						return;
					}
				}
			}
		}
		if (!bInCover && PeekSide == 0 && Suppression > 0.3f && CoverTimer <= 0.f && Stats.BiteRange <= 0.f && !bBraced && Stance == 0)
		{
			CoverTimer = 7.f;
			if (SeekCoverFrom(TargetLoc, 480.f, true))
			{
				return;   // ящик/мешки — присесть за ними; нет — угол стены, чтобы стрелять из-за него
			}
		}
		StopMoving();
		bAiming = true;
		FaceTowards(TargetLoc, DeltaSeconds);
		// Развёрнутый щит прикрывает, но не даёт стрелять
		if (CooldownLeft <= 0.f && !bBraced && Target->PracticeTarget == EPracticeTarget::None && TryMeleeKill(Target.Get()))
		{
			CooldownLeft = Stats.AttackCooldown;   // вплотную и ранен — штыком/в упор/щитом, а не выстрелом
		}
		else if (CooldownLeft <= 0.f && !bBraced && Target->PracticeTarget == EPracticeTarget::None && TryMeleeStrike(Target.Get()))
		{
			CooldownLeft = Stats.AttackCooldown * 0.9f;   // вплотную — штыком, прикладом, кулаком
		}
		else if (CooldownLeft <= 0.f && !bBraced && ReloadTimer <= 0.f)
		{
			FireAt(Target.Get());
			CooldownLeft = Stats.AttackCooldown * FMath::FRandRange(0.9f, 1.1f);
			if (MagSize > 0 && --Ammo <= 0)
			{
				StartReload();
			}
		}
	}
	else if (!bBraced && (Stance == 1 || (bCoverPost && !bForcedTarget)))
	{
		FaceTowards(TargetLoc, DeltaSeconds);   // держит позицию (или пост за укрытием): не бежит за целью
		if (!bForcedTarget)
		{
			Target = nullptr;
		}
	}
	else if (!bBraced)
	{
		RepathTimer -= DeltaSeconds;
		if (RepathTimer <= 0.f || Path.Num() == 0)
		{
			RepathTimer = 0.6f;
			SetPathTo(Grid->WorldToCell(TargetLoc));
		}
	}
	else
	{
		FaceTowards(TargetLoc, DeltaSeconds);
	}
}

void ATWUnit::UpdateAbilities(float DeltaSeconds)
{
	AbilityTimer -= DeltaSeconds;
	if (AbilityTimer > 0.f)
	{
		return;
	}
	AbilityTimer = 1.5f;

	ATWGameMode* GM = GetGM();
	if (!GM)
	{
		return;
	}

	// (медик больше не лечит издалека — см. UpdateMedicWork: подходит и бинтует)
	(void)GM;
}


// Гранаты


void ATWUnit::CommandStoryGrenade(const FVector& Where, const TArray<ATWUnit*>& Victims)
{
	if (!IsActive() || bBraced || Victims.IsEmpty())
	{
		UE_LOG(LogTemp, Warning, TEXT("TWStory: grenade order rejected for %s (active=%d braced=%d targets=%d)"),
			*GetName(), IsActive(), bBraced, Victims.Num());
		return;
	}
	// The authored throw owns its target and animation, including when an earlier
	// autonomous throw has already begun. Never lose this one-shot story command.
	CommandStop();
	ThrowTimer = 0.f;
	bThrowReleased = false;
	PlayScriptAnim(TEXT("none"), false);
	CurrentAnimKey.Reset();
	GiveGrenades(1);
	CommandThrowGrenade(Where);
	if (bThrowPending)
	{
		FaceTowards(Where);
		StoryGrenadeVictims.Reset();
		for (ATWUnit* Victim : Victims)
		{
			StoryGrenadeVictims.Add(Victim);
		}
		UE_LOG(LogTemp, Log, TEXT("TWStory: corner grenade ordered by %s at %s (%d scripted targets)"),
			*GetName(), *Where.ToCompactString(), StoryGrenadeVictims.Num());
	}
}

void ATWUnit::CommandThrowGrenade(const FVector& Where)
{
	if (!CanThrowGrenade() || bBraced)
	{
		return;
	}
	if (ATWUnit* P = Patient.Get())
	{
		P->StopTreatment(this);
	}
	Patient = nullptr;
	bBandaging = false;
	bBuildOrder = false;
	bBuilding = false;
	Target = nullptr;
	bForcedTarget = false;
	StoryGrenadeVictims.Reset();
	ThrowTarget = FVector(Where.X, Where.Y, 0.f);
	bThrowPending = true;
	bThrowOrdered = true;
	RepathTimer = 0.f;
}

void ATWUnit::ReactToGrenade(const FVector& Where, float FuseLeft)
{
	if (PracticeTarget != EPracticeTarget::None || !IsActive() || Faction == ETWFaction::Infected || ThrowTimer > 0.f || GrenadeReactDelay >= 0.f)
	{
		return;
	}
	GrenadeSeen = Where;
	GrenadeSeenFuse = FuseLeft;
	GrenadeReactDelay = FMath::FRandRange(0.15f, 0.6f);
}

bool ATWUnit::FindGrenadeCluster(FVector& OutPoint) const
{
	ATWGameMode* GM = GetGM();
	if (!GM || !Grid.IsValid() || (GM->IsStory() && !GM->GetStory().Rule(TEXT("auto_grenades"), true)))
	{
		return false;
	}
	const FVector Me = GetActorLocation();
	const float Reach = FMath::Min(ThrowRange, GetSightRange());
	TArray<const ATWUnit*, TInlineAllocator<32>> Enemies;
	TArray<const ATWUnit*, TInlineAllocator<32>> Friends;
	for (const ATWUnit* U : GM->GetUnits())
	{
		if (!U || U == this || !U->IsActive())
		{
			continue;
		}
		const float D = FVector::Dist2D(U->GetActorLocation(), Me);
		if (U->PracticeTarget != EPracticeTarget::None)
		{
			continue;
		}
		if (TW::AreEnemies(Faction, U->Faction))
		{
			if (D < Reach + 300.f)
			{
				Enemies.Add(U);
			}
		}
		else if (D < ThrowRange + 600.f)
		{
			Friends.Add(U);
		}
	}
	if (Enemies.Num() < 2)
	{
		return false;
	}
	float BestScore = 0.f;
	FVector Best = FVector::ZeroVector;
	for (const ATWUnit* C : Enemies)
	{
		const FVector CL = C->GetActorLocation();
		const float D = FVector::Dist2D(CL, Me);
		if (D < ThrowMinRange + 100.f || D > Reach)
		{
			continue;
		}
		FVector Sum = FVector::ZeroVector;
		int32 N = 0;
		float Score = 0.f;
		for (const ATWUnit* E : Enemies)
		{
			if (FVector::DistSquared2D(E->GetActorLocation(), CL) < 300.f * 300.f)
			{
				Sum += E->GetActorLocation();
				++N;
				Score += 1.f + (E->bInCover ? 0.6f : 0.f) + (E->bBraced ? 1.5f : 0.f) + (E->bDigging ? 0.4f : 0.f);
			}
		}
		if (N < 2)
		{
			continue;
		}
		const FVector Ctr = Sum / N;
		if (FVector::Dist2D(Ctr, Me) < ThrowMinRange + 120.f)
		{
			continue;
		}
		bool bSafe = true;
		for (const ATWUnit* F : Friends)
		{
			if (FVector::DistSquared2D(F->GetActorLocation(), Ctr) < 480.f * 480.f)
			{
				bSafe = false;
				break;
			}
		}
		if (bSafe && Score > BestScore && Grid->HasLineOfSight(Me + FVector(0, 0, 120), Ctr + FVector(0, 0, 40)))
		{
			BestScore = Score;
			Best = Ctr;
		}
	}
	if (BestScore >= 3.f)
	{
		OutPoint = FVector(Best.X, Best.Y, 0.f);
		return true;
	}
	return false;
}

bool ATWUnit::UpdateGrenade(float DeltaSeconds)
{
	ATWGameMode* GM = GetGM();
	if (!GM || !Grid.IsValid())
	{
		return false;
	}
	if (ThrowTimer > 0.f)
	{
		FaceTowards(ThrowTarget, DeltaSeconds);
		ThrowTimer -= DeltaSeconds;
		if (!bThrowReleased && ThrowTimer <= ThrowLen * (1.f - ThrowRelease))
		{
			bThrowReleased = true;
			ReleaseGrenade();
		}
		return true;
	}
	auto StartThrow = [&]()
	{
		StopMoving();
		bMoveOrder = false;
		bThrowPending = false;
		const FString ThrowKey = (LookAnimSet.IsEmpty() ? FString(Visual.AnimSet) : LookAnimSet) + TEXT("_Throw");
		if (const UAnimSequence* A = FindAnim(ThrowKey))
		{
			ThrowLen = FMath::Clamp(A->GetPlayLength(), 0.6f, 2.f);
		}
		ThrowTimer = ThrowLen;
		if (!StoryGrenadeVictims.IsEmpty() && FParse::Param(FCommandLine::Get(), TEXT("twstorycapture")))
		{
			UE_LOG(LogTemp, Log, TEXT("TWStory: corner grenade windup actor=%s clip=%s length=%.3f t=%.3f"),
				*GetName(), *ThrowKey, ThrowLen, GetWorld()->GetTimeSeconds());
		}
		bThrowReleased = false;
		CurrentAnimKey.Reset();
		GrenadeCooldown = FMath::FRandRange(11.f, 18.f);
	};
	if (bThrowPending)
	{
		if (Grenades <= 0 || bBraced)
		{
			bThrowPending = false;
			return false;
		}
		const FVector Me = GetActorLocation();
		const float D = FVector::Dist2D(Me, ThrowTarget);
		if (!StoryGrenadeVictims.IsEmpty() || (D <= ThrowRange && Grid->HasLineOfSight(Me + FVector(0, 0, 120), ThrowTarget + FVector(0, 0, 40))))
		{
			StartThrow();
			return true;
		}
		RepathTimer -= DeltaSeconds;
		if (Path.Num() == 0 || RepathTimer <= 0.f)
		{
			RepathTimer = 0.8f;
			SetPathTo(Grid->WorldToCell(ThrowTarget));
			if (Path.Num() == 0)
			{
				bThrowPending = false;
				return false;
			}
			bMoveOrder = true;
		}
		return true;   // идёт на бросок — не отвлекается
	}
	// сам: враги сбились в кучу / засели за укрытием / упёрли щит — гранату туда
	if (!bStoryPassive && !bBayonetOrder && Grenades > 0 && GrenadeCooldown <= 0.f && !bMoveOrder && !bDigging && !bBraced && !bBandaging && !bBuilding
		&& DuckTimer <= 0.f && UnitClass != ETWUnitClass::Medic)
	{
		GrenadeScan -= DeltaSeconds;
		if (GrenadeScan <= 0.f)
		{
			GrenadeScan = FMath::FRandRange(0.8f, 1.3f);
			FVector P;
			if (FindGrenadeCluster(P))
			{
				ThrowTarget = P;
				bThrowOrdered = false;
				StartThrow();
				return true;
			}
		}
	}
	return false;
}

void ATWUnit::ReleaseGrenade()
{
	ATWGameMode* GM = GetGM();
	if (!GM || Grenades <= 0 || !GetWorld())
	{
		return;
	}
	--Grenades;
	const bool bStoryThrow = !StoryGrenadeVictims.IsEmpty();
	UTWAnimInstance* Anim = GetAnimInst();
	if (bStoryThrow && Anim)
	{
		// Sample the wrist on the authored release frame even if the actor and mesh tick at different rates.
		const FString Key = (LookAnimSet.IsEmpty() ? FString(Visual.AnimSet) : LookAnimSet) + TEXT("_Throw");
		if (UAnimSequence* Clip = FindAnim(Key))
		{
			if (Anim->GetCurrent() != Clip)
			{
				Anim->Play(Clip, false, 0.f);
			}
			Anim->SetPosition(Clip->GetPlayLength() * ThrowRelease);
			Body->TickAnimation(0.f, false);
			Body->RefreshBoneTransforms();
		}
	}
	const FVector Hand = Body->GetSkeletalMeshAsset() ? Body->GetBoneLocation(TEXT("hand_l")) : FVector::ZeroVector;
	const bool bUseFallback = Hand.IsNearlyZero() || Hand.Z < GetActorLocation().Z + 60.f;
	FVector Start = Hand;
	if (bUseFallback)
	{
		Start = GetActorLocation() + GetActorForwardVector() * 30.f + FVector(0, 0, 165.f);
	}
	FVector Tgt = ThrowTarget;
	const float Dist = FVector::Dist2D(Start, Tgt);
	// разброс: дальше — неточнее, под огнём и в противогазе — ещё хуже
	const float Spread = 25.f + Dist * (0.05f + 0.08f * Suppression + ((bMaskOn && !bNativeMask) ? 0.03f : 0.f));
	if (!bStoryThrow)
	{
		Tgt += FVector(FMath::FRandRange(-1.f, 1.f), FMath::FRandRange(-1.f, 1.f), 0.f).GetSafeNormal() * FMath::FRandRange(0.f, Spread);
	}
	Tgt.Z = 5.f;
	const float G = 980.f;
	float T = FMath::Clamp(0.5f + Dist / 1700.f, 0.55f, 1.4f);
	FVector V = (Tgt - Start) / T;
	V.Z = (Tgt.Z - Start.Z) / T + 0.5f * G * T;
	// низкий свод штольни: дуга не выше потолка — тогда бросок более пологий и быстрый
	const float Ceil = Grid.IsValid() ? Grid->WallHeight * 0.85f : 270.f;
	const float MaxVz = FMath::Sqrt(FMath::Max(0.f, 2.f * G * (Ceil - Start.Z)));
	if (V.Z > MaxVz)
	{
		V.Z = MaxVz;
		T = (V.Z + FMath::Sqrt(V.Z * V.Z + 2.f * G * FMath::Max(0.f, Start.Z - Tgt.Z))) / G;
		const FVector Flat = (Tgt - Start) * FVector(1, 1, 0);
		V.X = Flat.X / T;
		V.Y = Flat.Y / T;
	}
	FActorSpawnParameters SP;
	SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (ATWGrenade* Gr = GetWorld()->SpawnActor<ATWGrenade>(ATWGrenade::StaticClass(), Start, FRotator::ZeroRotator, SP))
	{
		Gr->Launch(this, Faction, Start, V, bStoryThrow ? T + 0.48f : FMath::Clamp(T + 1.7f, 2.3f, 3.3f));
		if (bStoryThrow)
		{
			if (FParse::Param(FCommandLine::Get(), TEXT("twstorycapture")))
			{
				UE_LOG(LogTemp, Log, TEXT("TWStory: corner grenade release pose actor=%s clip=%s phase=%.3f hand_l=%s projectile=%s fallback=%d t=%.3f"),
					*GetName(), *GetNameSafe(Anim ? Anim->GetCurrent() : nullptr), Anim ? Anim->GetPhase() : 0.f,
					*Hand.ToString(), *Gr->GetActorLocation().ToString(), bUseFallback, GetWorld()->GetTimeSeconds());
			}
			UE_LOG(LogTemp, Log, TEXT("TWStory: corner grenade released by %s (%d scripted targets)"),
				*GetName(), StoryGrenadeVictims.Num());
			Gr->SetStoryVictims(MoveTemp(StoryGrenadeVictims));
			GM->GetStory().OnStoryGrenadeReleased(*GM, *this);
		}
	}
	StoryGrenadeVictims.Reset();
	if (!bStoryThrow && FMath::FRand() < 0.75f)
	{
		GM->GetBarks().Say(*GM, this, ETWBark::GrenadeOut);
	}
	GM->GetBarks().NoteCombat(GetWorld()->GetTimeSeconds());
}


// Инженер: мешки с песком и колючая проволока


void ATWUnit::CommandBuild(const FVector& Where, uint8 PropType, float Yaw)
{
	bCoverPost = false;
	if (!IsActive() || UnitClass != ETWUnitClass::Engineer || !Grid.IsValid())
	{
		return;
	}
	if (ATWUnit* P = Patient.Get())
	{
		P->StopTreatment(this);
	}
	bThrowPending = false;
	Target = nullptr;
	bForcedTarget = false;
	bMoveOrder = false;
	bBuildOrder = true;
	bBuilding = false;
	BuildType = PropType;
	BuildSpot = FVector(Where.X, Where.Y, 0.f);
	// стенка встаёт поперёк линии «инженер -> место»: он строит перед собой и потом за ней прячется
	FVector Dir = (BuildSpot - GetActorLocation()).GetSafeNormal2D();
	if (Dir.IsNearlyZero())
	{
		Dir = GetActorForwardVector();
	}
	BuildYaw = Yaw > -999.f ? Yaw : Dir.Rotation().Yaw;   // игрок повернул колесом — ставит так
	BuildDuration = PropType == ATWDigGrid::PropSandbags ? 5.0f : (PropType == ATWDigGrid::PropSupply ? 4.0f : (PropType == BuildMG ? 8.0f : 3.6f));
	BuildProgress = 0.f;
	RepathTimer = 0.f;
}

bool ATWUnit::UpdateBuilding(float DeltaSeconds)
{
	if (!bBuildOrder)
	{
		return false;
	}
	ATWGameMode* GM = GetGM();
	if (!GM || !Grid.IsValid() || !Grid->CanBuildAt(Grid->WorldToCell(BuildSpot)))
	{
		bBuildOrder = false;
		bBuilding = false;
		return false;
	}
	const FVector Dir = FRotator(0.f, BuildYaw, 0.f).Vector();
	if (!bBuilding)
	{
		// встаёт со своей стороны, в шаге от будущей стенки
		const FVector Stand = BuildSpot - Dir * 95.f;
		const FVector Goal = Grid->IsOpen(Grid->WorldToCell(Stand)) ? Stand : BuildSpot;
		if (!ApproachPoint(Goal, 40.f, DeltaSeconds))
		{
			return true;
		}
		const float Cost = BuildType == ATWDigGrid::PropSandbags ? 20.f : (BuildType == ATWDigGrid::PropSupply ? 40.f : (BuildType == BuildMG ? 60.f : 15.f));
		if (!GM->TrySpendSupplies(Faction, Cost))
		{
			bBuildOrder = false;
			return false;
		}
		bBuilding = true;
		BuildProgress = 0.f;
		CurrentAnimKey.Reset();
		if (FMath::FRand() < 0.6f)
		{
			GM->GetBarks().Say(*GM, this, ETWBark::Build);
		}
	}
	FaceTowards(BuildSpot, DeltaSeconds);
	const float Prev = BuildProgress;
	BuildProgress += DeltaSeconds;
	// стук мешков в такт анимации (цикл 1.6 с, укладка на 0.7)
	if (FMath::Fmod(Prev, 1.6f) < 1.12f && FMath::Fmod(BuildProgress, 1.6f) >= 1.12f)
	{
		GM->PlaySfx(TEXT("S_Dig1"), BuildSpot, 0.35f, 0.15f);
		GM->AddEffect(ETWFx::Dust, BuildSpot + FVector(0, 0, 30), 30.f, 0.8f);
	}
	if (BuildProgress >= BuildDuration)
	{
		if (BuildType == BuildMG)
		{
			FActorSpawnParameters Sp;
			Sp.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			if (ATWMachineGun* Gun = GetWorld()->SpawnActor<ATWMachineGun>(ATWMachineGun::StaticClass(), BuildSpot, FRotator(0.f, BuildYaw, 0.f), Sp))
			{
				Gun->Init(Faction, BuildYaw);
			}
		}
		else
		{
			Grid->AddBuiltProp(BuildSpot, BuildType, BuildYaw);
		}
		GM->AddEffect(ETWFx::Dust, BuildSpot + FVector(0, 0, 30), 55.f, 1.0f);
		bBuilding = false;
		bBuildOrder = false;
		CurrentAnimKey.Reset();
	}
	return true;
}

ATWMachineGun* ATWUnit::GetGunPost() const
{
	return GunPost.Get();
}

void ATWUnit::SetGunPost(ATWMachineGun* Gun)
{
	GunPost = Gun;
}

void ATWUnit::CommandManGun(ATWMachineGun* Gun)
{
	if (!Gun || !IsActive() || Gun->GetFaction() != Faction)
	{
		return;
	}
	if (GunPost.Get() == Gun)
	{
		return;
	}
	CommandStop();          // снимает с прочих приказов и с другого пулемёта
	GunPost = Gun;
	Gun->AssignGunner(this);
	RepathTimer = 0.f;
}

void ATWUnit::LeaveGunPost()
{
	if (ATWMachineGun* Gun = GunPost.Get())
	{
		Gun->ReleaseGunner(this);
	}
	GunPost = nullptr;
}

bool ATWUnit::CommandPlaceDevice(uint8 Kind, const FVector& Where, float Yaw)
{
	if (!IsActive() || GetDevices(Kind) <= 0 || !Grid.IsValid() || !Grid->IsOpen(Grid->WorldToCell(Where)))
	{
		return false;
	}
	CommandStop();
	PlaceKind = Kind;
	PlaceSpot = FVector(Where.X, Where.Y, 0.f);
	PlaceTimer = 0.f;
	PlaceYaw = Yaw;
	return true;
}

bool ATWUnit::UpdatePlacing(float DeltaSeconds)
{
	if (PlaceKind == 0)
	{
		return false;
	}
	ATWGameMode* GM = GetGM();
	if (!GM || !Grid.IsValid() || GetDevices(PlaceKind) <= 0)
	{
		PlaceKind = 0;
		return false;
	}
	if (PlaceTimer <= 0.f)
	{
		if (!ApproachPoint(PlaceSpot, 70.f, DeltaSeconds))
		{
			return true;
		}
		PlaceTimer = 0.001f;
	}
	FaceTowards(PlaceSpot, DeltaSeconds);
	StopMoving();
	PlaceTimer += DeltaSeconds;
	if (PlaceTimer < 1.5f)
	{
		return true;
	}
	PlaceTimer = 0.f;
	FActorSpawnParameters Sp;
	Sp.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	// растяжка — поперёк прохода (перпендикулярно взгляду бойца) или как повернул игрок
	const float Yaw = PlaceYaw > -999.f ? PlaceYaw : GetActorRotation().Yaw;
	if (ATWDevice* D = GetWorld()->SpawnActor<ATWDevice>(ATWDevice::StaticClass(), PlaceSpot, FRotator(0.f, Yaw, 0.f), Sp))
	{
		D->Init(static_cast<ETWDevice>(PlaceKind), Faction, this, Yaw);
		--Devices[PlaceKind - 1];
		GM->PlaySfx(TEXT("S_Dig1"), PlaceSpot, 0.4f, 0.1f);
		if (PlaceKind != uint8(ETWDevice::Dynamite) && FMath::FRand() < 0.6f)
		{
			GM->GetBarks().Say(*GM, this, ETWBark::Trap);
		}
		if (PlaceKind == uint8(ETWDevice::Dynamite))
		{
			// поджёг фитиль — бегом назад
			GM->GetBarks().Say(*GM, this, ETWBark::Fuse);
			const FVector Away = (GetActorLocation() - PlaceSpot).GetSafeNormal2D();
			for (const float Ang : { 0.f, 40.f, -40.f, 80.f, -80.f, 140.f, -140.f })
			{
				const FVector Spot = PlaceSpot + Away.RotateAngleAxis(Ang, FVector::UpVector) * 650.f;
				if (Grid->IsOpen(Grid->WorldToCell(Spot)))
				{
					SetPathTo(Grid->WorldToCell(Spot));
					if (Path.Num() > 0)
					{
						bMoveOrder = true;
						bRunOrder = true;
						break;
					}
				}
			}
		}
	}
	PlaceKind = 0;
	return false;
}

void ATWUnit::CommandOpenCrate(int32 PropIndex)
{
	bCoverPost = false;
	if (!IsActive() || !Grid.IsValid() || UnitClass == ETWUnitClass::Ghoul)
	{
		return;
	}
	CommandStop();
	LootProp = PropIndex;
	LootTimer = 0.f;
	RepathTimer = 0.f;
}

bool ATWUnit::UpdateLooting(float DeltaSeconds)
{
	if (LootProp == INDEX_NONE)
	{
		return false;
	}
	ATWGameMode* GM = GetGM();
	if (!GM || !Grid.IsValid() || !Grid->GetProps().IsValidIndex(LootProp) || Grid->GetProps()[LootProp].Charges <= 0)
	{
		LootProp = INDEX_NONE;
		bDigging = false;
		return false;
	}
	const FVector Pos = Grid->GetActorLocation() * FVector(1, 1, 0) + Grid->GetProps()[LootProp].Pos;
	if (LootTimer <= 0.f)
	{
		if (!ApproachPoint(Pos, 85.f, DeltaSeconds))
		{
			return true;
		}
		LootTimer = 0.001f;
		CurrentAnimKey.Reset();
	}
	FaceTowards(Pos, DeltaSeconds);
	const float Prev = LootTimer;
	LootTimer += DeltaSeconds;
	if (LootTimer > 0.5f && LootTimer < LootPryEnd && FMath::Fmod(Prev, 0.6f) > FMath::Fmod(LootTimer, 0.6f))
	{
		GM->PlaySfx(TEXT("S_Dig2"), Pos, 0.45f, 0.15f);
	}
	if (Prev < 0.5f && LootTimer >= 0.5f && LidProp == INDEX_NONE)
	{
		// крышку теперь рисует боец: поддевает ломиком, отбрасывает в сторону (куда — решаем сразу: вправо, если там не стена)
		LidProp = LootProp;
		const FVector Me = GetActorLocation() * FVector(1, 1, 0);
		const FVector F = GetActorForwardVector(), R = GetActorRightVector();
		LidLand = Me + R * 105.f + F * 40.f;
		if (!Grid->IsOpen(Grid->WorldToCell(LidLand)))
		{
			LidLand = Me - R * 105.f + F * 40.f;
			if (!Grid->IsOpen(Grid->WorldToCell(LidLand)))
			{
				LidLand = Me - F * 30.f + R * 40.f;
			}
		}
		LidLandYaw = GetActorRotation().Yaw + 35.f;
		Grid->SetPropLid(LootProp, 1);
	}
	if (Prev < LootPryEnd && LootTimer >= LootPryEnd)
	{
		GM->PlaySfx(TEXT("S_LidCreak"), Pos, 0.6f, 0.1f);   // гвозди вышли
	}
	if (Prev < LootLand && LootTimer >= LootLand && LidProp == LootProp)
	{
		Grid->SetPropLid(LootProp, 2, LidLand, LidLandYaw);
		LidProp = INDEX_NONE;
		GM->PlaySfx(TEXT("S_LidThud"), LidLand, 0.7f, 0.1f);
	}
	if (Prev < LootTossEnd && LootTimer >= LootTossEnd)
	{
		GM->PlaySfx(TEXT("S_Rummage"), Pos, 0.55f, 0.08f);
	}
	if (Prev < LootRummageEnd && LootTimer >= LootRummageEnd)
	{
		GM->PlaySfx(TEXT("S_Pocket"), GetActorLocation() + FVector(0, 0, 100), 0.5f, 0.08f);
	}
	if (LootTimer >= LootDone)
	{
		CurrentAnimKey.Reset();
		if (Grid->UseProp(LootProp))
		{
			Grenades = FMath::Max(Grenades, Stats.Grenades);
			MaskFilter = 45.f;
			GM->OnCrateLooted(Faction, Pos);
			GM->GetBarks().Say(*GM, this, ETWBark::Loot);
		}
		LootProp = INDEX_NONE;
	}
	return true;
}

FVector ATWUnit::GetMuzzleLocation() const
{
	if (MuzzleBone != NAME_None && Body->GetSkeletalMeshAsset())
	{
		return Body->GetBoneLocation(MuzzleBone) + GetActorForwardVector() * 60.f;
	}
	return GetActorLocation() + FVector(0, 0, 135) + GetActorForwardVector() * 70.f;
}

bool ATWUnit::UpdateRoleAbilities(float DeltaSeconds)
{
	ATWGameMode* GM = GetGM();
	BuffTimer = FMath::Max(0.f, BuffTimer - DeltaSeconds);
	MarkedTimer = FMath::Max(0.f, MarkedTimer - DeltaSeconds);
	WhistleCd = FMath::Max(0.f, WhistleCd - DeltaSeconds);
	BinocCd = FMath::Max(0.f, BinocCd - DeltaSeconds);
	ChargeCd = FMath::Max(0.f, ChargeCd - DeltaSeconds);
	BashCd = FMath::Max(0.f, BashCd - DeltaSeconds);

	// броня от знамени: рядом со своим воткнутым знаменем набирается до 1/3 здоровья, вдали тает
	ArmorCheck -= DeltaSeconds;
	if (ArmorCheck <= 0.f && Faction != ETWFaction::Infected)
	{
		ArmorCheck = 0.5f;
		bNearBanner = false;
		for (TActorIterator<ATWPlantedBanner> It(GetWorld()); It; ++It)
		{
			if (It->GetFaction() == Faction && FVector::DistSquared2D(It->GetActorLocation(), GetActorLocation()) < FMath::Square(ATWPlantedBanner::AuraRadius))
			{
				bNearBanner = true;
				break;
			}
		}
	}
	Armor = bNearBanner ? FMath::Min(Stats.MaxHealth / 3.f, Armor + 6.f * DeltaSeconds) : FMath::Max(0.f, Armor - 3.f * DeltaSeconds);

	if (PairTimer > 0.f)
	{
		return UpdatePair(DeltaSeconds);
	}
	// последние секунды заражения: упал на колени и корчится — уже не боец
	if (bTurning && TurnTimer < 4.f)
	{
		StopMoving();
		Target = nullptr;
		bMoveOrder = false;
		LeaveGunPost();
		return true;
	}
	if (StunTimer > 0.f)
	{
		StunTimer -= DeltaSeconds;
		StopMoving();
		return true;
	}
	// ящик снабжения рядом: кому не хватает гранат / фильтра / ракет — роется 2 с и пополняется
	if (RummageTimer > 0.f)
	{
		RummageTimer -= DeltaSeconds;
		StopMoving();
		if (RummageTimer <= 0.f && Grid.IsValid() && Grid->UseProp(RummageProp))
		{
			Grenades = Stats.Grenades;
			MaskFilter = 45.f;
			Ammo = MagSize;
			if (UnitClass == ETWUnitClass::Officer)
			{
				Flares = 2;
			}
			if (GM)
			{
				GM->PlaySfx(TEXT("S_Reload_Rifle1"), GetActorLocation(), 0.4f, 0.1f);
			}
		}
		return true;
	}
	SupplyCheck -= DeltaSeconds;
	if (SupplyCheck <= 0.f && Grid.IsValid() && Faction != ETWFaction::Infected && IsIdle() && !Target.IsValid())
	{
		SupplyCheck = 1.f;
		const bool bNeed = Grenades < Stats.Grenades || MaskFilter < 40.f || (UnitClass == ETWUnitClass::Officer && Flares < 2);
		if (bNeed)
		{
			const int32 Idx = Grid->FindChargedProp(GetActorLocation(), ATWDigGrid::PropSupply, 260.f);
			if (Idx != INDEX_NONE)
			{
				RummageProp = Idx;
				RummageTimer = 2.f;
				return true;
			}
		}
	}
	// расчёт пулемёта: дойти до места за щитком и сидеть там
	if (ATWMachineGun* Gun = GunPost.Get())
	{
		const FVector Seat = Gun->GetSeat();
		if (FVector::Dist2D(GetActorLocation(), Seat) > 50.f)
		{
			Target = nullptr;
			if (!ApproachPoint(Seat, 40.f, DeltaSeconds))
			{
				bMoveOrder = Path.Num() > 0;
				return false;
			}
		}
		StopMoving();
		bMoveOrder = false;
		Target = nullptr;
		if (!bInCover && GM)
		{
			GM->GetBarks().Say(*GM, this, ETWBark::MGReady);   // только что сел
		}
		bInCover = true;
		// сидит ровно за затыльником и поворачивается вместе со стволом (руки на рукоятках — MG_Sit/MG_Fire)
		SetActorLocation(FMath::VInterpTo(GetActorLocation(), FVector(Seat.X, Seat.Y, GetActorLocation().Z), DeltaSeconds, 8.f));
		SetActorRotation(FMath::RInterpTo(GetActorRotation(), FRotator(0.f, Gun->GetGunYaw(), 0.f), DeltaSeconds, 10.f));
		return true;
	}
	// знаменосец идёт забрать знамя
	if (bBannerPickup)
	{
		ATWPlantedBanner* B = PlantedBanner.Get();
		if (!B)
		{
			bBannerPickup = false;
		}
		else if (FVector::Dist2D(B->GetActorLocation(), GetActorLocation()) < 120.f)
		{
			B->Destroy();
			PlantedBanner = nullptr;
			bBannerPickup = false;
			StopMoving();
		}
		else if (Path.Num() == 0 && Grid.IsValid())
		{
			SetPathTo(Grid->WorldToCell(B->GetActorLocation()));
			bMoveOrder = Path.Num() > 0;
			if (!bMoveOrder)
			{
				bBannerPickup = false;
			}
		}
	}
	// ракетница: стоит, вскинул руку; на 0.35 с — выстрел из дула
	if (FlareAnimTimer > 0.f)
	{
		FlareAnimTimer = FMath::Max(0.f, FlareAnimTimer - DeltaSeconds);
		StopMoving();
		FaceTowards(PendingFlareTo, DeltaSeconds);
		if (bFlarePending && FlareAnimTimer <= 0.65f && GM)
		{
			bFlarePending = false;
			const FVector From = GetFlareMuzzle();
			FActorSpawnParameters Sp;
			Sp.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			if (ATWFlare* F = GetWorld()->SpawnActor<ATWFlare>(ATWFlare::StaticClass(), From, FRotator::ZeroRotator, Sp))
			{
				F->Launch(Faction, From, PendingFlareTo);
				GM->RegisterFlare(F);
			}
			GM->PlaySfx(TEXT("S_FlareShot"), From, 1.1f, 0.06f);
			GM->AddEffect(ETWFx::Flash, From, 26.f, 0.1f);
			GM->AddEffect(ETWFx::Smoke, From, 30.f, 1.2f);
		}
		return true;
	}
	// бинокль: стоит и смотрит; в конце — пометить врагов
	if (BinocTimer > 0.f)
	{
		BinocTimer -= DeltaSeconds;
		StopMoving();
		bAiming = true;
		FaceTowards(GetActorLocation() + BinocDir * 300.f, DeltaSeconds);
		if (BinocTimer <= 0.f && GM)
		{
			int32 N = 0;
			for (ATWUnit* O : GM->GetUnits())
			{
				if (!O || !O->IsAlive() || !TW::AreEnemies(Faction, O->Faction))
				{
					continue;
				}
				const FVector To = O->GetActorLocation() - GetActorLocation();
				const float D = To.Size2D();
				if (D < 3200.f && FVector::DotProduct(To.GetSafeNormal2D(), BinocDir) > FMath::Cos(FMath::DegreesToRadians(25.f))
					&& Grid.IsValid() && Grid->HasLineOfSight(GetActorLocation() + FVector(0, 0, 150), O->GetActorLocation() + FVector(0, 0, 120)))
				{
					O->Mark(15.f);
					++N;
				}
			}
			GM->GetBarks().Say(*GM, this, N > 0 ? ETWBark::Spot : ETWBark::Move);
		}
		return true;
	}
	// удар вблизи
	if (StrikeTimer > 0.f)
	{
		UpdateStrike(DeltaSeconds);
		return true;
	}
	// добивание стоящего вблизи: штык / в упор / щит
	if (MeleeKillTimer > 0.f)
	{
		UpdateMeleeKill(DeltaSeconds);
		return true;
	}
	// насадил врага на алебарду: стоит на месте, держит, сбрасывает в сторону
	if (ImpaleTimer > 0.f)
	{
		UpdateImpaleBearer(DeltaSeconds);
		return true;
	}
	// рывок знаменосца
	if (ChargeTimer > 0.f)
	{
		ChargeTimer -= DeltaSeconds;
		const FVector Step = ChargeDir * Stats.MoveSpeed * 3.2f * DeltaSeconds;
		const FVector Next = GetActorLocation() + Step;
		if (!Grid.IsValid() || !Grid->IsOpen(Grid->WorldToCell(Next + ChargeDir * 40.f)))
		{
			ChargeTimer = 0.f;   // упёрся в стену
			return false;
		}
		SetActorLocation(Next);
		SetActorRotation(ChargeDir.Rotation());
		bDirectMove = true;
		if (GM)
		{
			for (ATWUnit* O : GM->GetUnits())
			{
				if (O && O->IsAlive() && !O->IsDowned() && !O->IsImpaled() && TW::AreEnemies(Faction, O->Faction)
					&& FVector::DistSquared2D(O->GetActorLocation(), GetActorLocation() + ChargeDir * 70.f) < 85.f * 85.f)
				{
					ChargeTimer = 0.f;
					if (FindAnim(FString(Visual.AnimSet) + TEXT("_Impale")) && O->FindAnim(TEXT("Impaled")))
					{
						StartImpale(O);   // насадил, поднял, сбросил (парная анимация)
					}
					else
					{
						O->PendingImpulse = ChargeDir * 650.f + FVector(0, 0, 260.f);
						GM->AddEffect(O->Faction == ETWFaction::Infected ? ETWFx::GhoulBlood : ETWFx::Blood, O->GetActorLocation() + FVector(0, 0, 120), 55.f, 0.7f);
						GM->PlaySfx(TEXT("S_Bite"), O->GetActorLocation(), 0.8f, 0.1f);
						O->TakeHit(O->Stats.MaxHealth * 3.f, this);
						AttackAnimTimer = 0.8f;
					}
					break;
				}
			}
		}
		return true;
	}
	// щитовик: удар кромкой щита по тому, кто вплотную спереди (гули отлетают и на секунду теряются)
	if (UnitClass == ETWUnitClass::Shield && !bBraced && BashCd <= 0.f && GM && ShieldTransTimer <= 0.f)
	{
		for (ATWUnit* O : GM->GetUnits())
		{
			if (O && O->IsAlive() && !O->IsDowned() && TW::AreEnemies(Faction, O->Faction))
			{
				const FVector To = O->GetActorLocation() - GetActorLocation();
				if (To.SizeSquared2D() < 150.f * 150.f && FVector::DotProduct(To.GetSafeNormal2D(), GetActorForwardVector()) > 0.4f)
				{
					BashCd = 3.5f;
					AttackAnimTimer = 0.45f;
					BashAnimTimer = 0.5f;
					O->Stun(1.0f);
					const FVector Push = To.GetSafeNormal2D() * 90.f;
					if (Grid.IsValid() && Grid->IsOpen(Grid->WorldToCell(O->GetActorLocation() + Push)))
					{
						O->SetActorLocation(O->GetActorLocation() + Push);
					}
					GM->PlaySfx(TEXT("S_ShieldHit0"), O->GetActorLocation() + FVector(0, 0, 110), 0.9f, 0.1f);
					O->TakeHit(15.f, this);
					break;
				}
			}
		}
	}
	return false;
}

bool ATWUnit::AbilityBinoculars(const FVector& Where)
{
	if (UnitClass != ETWUnitClass::Officer || BinocCd > 0.f || !IsActive())
	{
		return false;
	}
	BinocDir = (Where - GetActorLocation()).GetSafeNormal2D();
	if (BinocDir.IsNearlyZero())
	{
		BinocDir = GetActorForwardVector();
	}
	BinocTimer = 1.5f;
	BinocCd = 20.f;
	return true;
}

bool ATWUnit::AbilityFlare(const FVector& Where)
{
	ATWGameMode* GM = GetGM();
	if (UnitClass != ETWUnitClass::Officer || Flares <= 0 || !IsActive() || !GM)
	{
		return false;
	}
	FVector To = Where;
	const FVector D = To - GetActorLocation();
	if (D.Size2D() > 1800.f)
	{
		To = GetActorLocation() + D.GetSafeNormal2D() * 1800.f;
	}
	if (FlareAnimTimer > 0.f)
	{
		return false;   // уже стреляет
	}
	--Flares;
	PendingFlareTo = To;
	FaceTowards(To, 1.f);
	if (FindAnim(FString(Visual.AnimSet) + TEXT("_Flare")))
	{
		// вскинуть ракетницу; сама ракета вылетит из дула на 0.35 с анимации (UpdateRoleAbilities)
		FlareAnimTimer = 1.f;
		bFlarePending = true;
		CurrentAnimKey.Reset();
		return true;
	}
	bFlarePending = true;
	FlareAnimTimer = 0.66f;   // запасной путь без анимации: пуск почти сразу
	AttackAnimTimer = 0.4f;
	return true;
}

bool ATWUnit::AbilityWhistle(uint8 Kind)
{
	ATWGameMode* GM = GetGM();
	if (UnitClass != ETWUnitClass::Officer || WhistleCd > 0.f || !IsActive() || !GM || Kind < 1 || Kind > 3)
	{
		return false;
	}
	WhistleCd = 45.f;
	GM->PlaySfx(TEXT("S_Whistle"), GetActorLocation() + FVector(0, 0, 160), 1.0f, 0.03f);
	GM->GetBarks().Say(*GM, this, Kind == 1 ? ETWBark::WhistleHold : (Kind == 2 ? ETWBark::WhistleRun : ETWBark::WhistleAim));
	for (ATWUnit* O : GM->GetUnits())
	{
		if (O && O->IsActive() && O->Faction == Faction && FVector::DistSquared2D(O->GetActorLocation(), GetActorLocation()) < 1500.f * 1500.f)
		{
			O->ApplyBuff(Kind, 12.f);
		}
	}
	return true;
}

bool ATWUnit::AbilityBanner()
{
	if (UnitClass != ETWUnitClass::Banner || !IsActive())
	{
		return false;
	}
	if (PlantedBanner.IsValid())
	{
		bBannerPickup = true;   // идёт забрать
		return true;
	}
	FActorSpawnParameters Sp;
	Sp.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	const FVector At = GetActorLocation() + GetActorForwardVector() * 50.f;
	if (ATWPlantedBanner* B = GetWorld()->SpawnActor<ATWPlantedBanner>(ATWPlantedBanner::StaticClass(), FVector(At.X, At.Y, 0.f), FRotator(0.f, GetActorRotation().Yaw + 90.f, 0.f), Sp))
	{
		B->Init(Faction, this);
		PlantedBanner = B;
		AttackAnimTimer = 0.6f;
		if (ATWGameMode* GM = GetGM())
		{
			GM->PlaySfx(TEXT("S_Dig0"), At, 0.8f, 0.1f);
			GM->GetBarks().Say(*GM, this, ETWBark::BannerUp);
		}
		return true;
	}
	return false;
}

bool ATWUnit::AbilityCharge(const FVector& Where)
{
	if (UnitClass != ETWUnitClass::Banner || ChargeCd > 0.f || !IsActive())
	{
		return false;
	}
	ChargeDir = (Where - GetActorLocation()).GetSafeNormal2D();
	if (ChargeDir.IsNearlyZero())
	{
		return false;
	}
	ChargeTimer = FMath::Clamp(FVector::Dist2D(Where, GetActorLocation()) / (Stats.MoveSpeed * 3.2f), 0.3f, 1.2f);
	ChargeCd = 20.f;
	StopMoving();
	Target = nullptr;
	if (ATWGameMode* GM = GetGM())
	{
		GM->GetBarks().Say(*GM, this, ETWBark::Charge);
	}
	return true;
}

bool ATWUnit::StartGrab(ATWUnit* Victim)
{
	if (!Victim || !Victim->IsActive() || Victim->IsPaired() || IsPaired() || Faction != ETWFaction::Infected || Victim->Faction == ETWFaction::Infected
		|| Victim->bStoryImmortal)
	{
		return false;
	}
	// поднятый щит спереди — не ухватить
	if (Victim->UnitClass == ETWUnitClass::Shield
		&& FVector::DotProduct(Victim->GetActorForwardVector(), (GetActorLocation() - Victim->GetActorLocation()).GetSafeNormal2D()) > 0.35f)
	{
		return false;
	}
	const float Time = FMath::FRandRange(2.6f, 3.6f);
	PairPartner = Victim;
	Victim->PairPartner = this;
	PairTimer = Victim->PairTimer = Time;
	bPairGrabber = true;
	Victim->bPairGrabber = false;
	StopMoving();
	Victim->StopMoving();
	Victim->LeaveGunPost();
	Victim->LootProp = INDEX_NONE;
	Victim->PlaceKind = 0;
	CurrentAnimKey.Reset();
	Victim->CurrentAnimKey.Reset();
	if (ATWGameMode* GM = GetGM())
	{
		GM->PlaySfx(TEXT("S_Growl0"), GetActorLocation(), 1.f, 0.1f);
		GM->GetBarks().FriendReacts(*GM, Victim, ETWBark::Eaten, 1000.f);   // «Его жрут! Огонь по твари!»
	}
	return true;
}

void ATWUnit::EndPair()
{
	if (ATWUnit* O = PairPartner.Get())
	{
		if (O->PairPartner.Get() == this)
		{
			O->PairPartner = nullptr;
			O->PairTimer = 0.f;
			O->CurrentAnimKey.Reset();
		}
	}
	PairPartner = nullptr;
	PairTimer = 0.f;
	CurrentAnimKey.Reset();
}

namespace
{
	// Остриё алебарды в осях юнита (см, до масштаба модели) по ходу Halberd_Impale, 15 кадров на 1.4 с,
	// + курс древка (град). Посчитано из анимации: chargen/anims_s39.py -> impale_tip_table().
	const float GImpaleTip[15][4] = {
		{ 141.5f, -24.5f, 111.0f, -16.0f }, { 154.3f, -25.7f, 100.1f, -15.7f }, { 160.6f, -25.9f, 93.2f, -15.3f },
		{ 160.3f, -22.3f, 103.2f, -14.1f }, { 157.8f, -16.3f, 120.2f, -12.1f }, { 152.5f, -10.0f, 138.0f, -10.1f },
		{ 146.8f, -5.4f, 150.7f, -8.6f }, { 145.1f, -4.2f, 153.9f, -8.2f }, { 147.1f, 34.8f, 142.6f, 7.7f },
		{ 120.2f, 104.8f, 123.8f, 37.6f }, { 87.3f, 137.4f, 115.7f, 55.6f }, { 103.0f, 125.8f, 114.8f, 48.0f },
		{ 134.8f, 86.8f, 113.2f, 28.7f }, { 153.6f, 42.9f, 112.2f, 9.0f }, { 157.0f, 20.4f, 111.9f, 0.0f } };
	constexpr float GImpaleDur = 1.4f;
	constexpr float GImpaleThrowK = 0.72f;
	const FVector GImpaledBelly(2.7f, 0.f, 89.8f);   // живот жертвы в позе Impaled (в осях жертвы)

	void ImpaleTipAt(float K, FVector& OutLocal, float& OutYaw)
	{
		const float F = FMath::Clamp(K, 0.f, 1.f) * 14.f;
		const int32 I = FMath::Min(13, FMath::FloorToInt(F));
		const float A = F - I;
		OutLocal = FMath::Lerp(FVector(GImpaleTip[I][0], GImpaleTip[I][1], GImpaleTip[I][2]),
			FVector(GImpaleTip[I + 1][0], GImpaleTip[I + 1][1], GImpaleTip[I + 1][2]), A);
		OutYaw = FMath::Lerp(GImpaleTip[I][3], GImpaleTip[I + 1][3], A);
	}
}

bool ATWUnit::TryMeleeKill(ATWUnit* V, bool bForce)
{
	if (!V || !V->IsActive() || V->IsImpaled() || V->PairTimer > 0.f || PairTimer > 0.f || !IsActive() || MeleeKillTimer > 0.f || ImpaleTimer > 0.f
		|| bHeldVictim || V->MeleeKillTimer > 0.f || V->ImpaleTimer > 0.f || StrikeTimer > 0.f
		|| Faction == ETWFaction::Infected || !TW::AreEnemies(Faction, V->Faction) || !Body->GetSkeletalMeshAsset())
	{
		return false;
	}
	const float D = FVector::Dist2D(GetActorLocation(), V->GetActorLocation());
	// знаменосец: «насадил и сбросил» — та же сцена, что на рывке
	if (UnitClass == ETWUnitClass::Banner)
	{
		if (D > 230.f || (!bForce && V->Health > Stats.Damage * 1.3f) || !FindAnim(FString(Visual.AnimSet) + TEXT("_Impale")) || !V->FindAnim(TEXT("Impaled")))
		{
			return false;
		}
		StartImpale(V);
		return true;
	}
	// настоящая парная сцена — обе половины анимации есть, место для жертвы свободно
	if (!bForce && (V->Health > 45.f || FMath::FRand() > 0.9f))
	{
		return false;
	}
	const int32 Sc = ChoosePairScene(V, D);
	if (Sc != INDEX_NONE)
	{
		const FTWPairScene& P = GTWPairScenes[Sc];
		PairScene = Sc;
		PairEvMask = 0;
		MeleeKillKind = 0;
		MeleeKillDur = P.Dur;
		MeleeKillTimer = P.Dur;
		bMeleeHitDone = false;
		MeleeKillVictim = V;
		V->bHeldVictim = true;
		V->HeldBy = this;
		V->HeldStartLoc = V->GetActorLocation();
		V->HeldStartYaw = V->GetActorRotation().Yaw;
		V->HeldAnimKey = P.VicAnim;
		V->bHeldHurt = false;
		V->Target = nullptr;
		V->Path.Reset();
		V->StrikeTimer = 0.f;
		V->HitReactTimer = 0.f;
		V->LeaveGunPost();
		V->LootProp = INDEX_NONE;
		V->PlaceKind = 0;
		StopMoving();
		SetActorRotation(FRotator(0.f, (V->GetActorLocation() - GetActorLocation()).Rotation().Yaw, 0.f));
		// обе половины — в один кадр: удар и реакция совпадают точно
		StartAnimNow(P.AttAnim, 0.12f);
		V->StartAnimNow(P.VicAnim, 0.12f);
		UpdateMeleeKill(0.f);
		return true;
	}
	uint8 Kind = 0;
	float KillDmg = 45.f, Dur = 1.2f;
	if (FCString::Strcmp(Visual.AnimSet, TEXT("Pistol")) == 0) { Kind = 1; KillDmg = 40.f; Dur = 1.1f; }
	else if (FCString::Strcmp(Visual.AnimSet, TEXT("Shield")) == 0) { Kind = 2; KillDmg = 35.f; Dur = 1.1f; }
	const FString Anim = FString(Visual.AnimSet) + (Kind == 0 ? TEXT("_Stab") : (Kind == 1 ? TEXT("_Shoot") : TEXT("_Bash")));
	if (D > 150.f || !FindAnim(Anim) || !V->FindAnim(TEXT("Hit_Stabbed")) || (!bForce && (V->Health > KillDmg || FMath::FRand() > 0.85f)))
	{
		return false;
	}
	MeleeKillKind = Kind;
	MeleeKillDur = Dur;
	MeleeKillTimer = Dur;
	bMeleeHitDone = false;
	MeleeKillVictim = V;
	V->bHeldVictim = true;
	V->HeldBy = this;
	V->HeldStartLoc = V->GetActorLocation();
	V->Target = nullptr;
	V->Path.Reset();
	V->CurrentAnimKey.Reset();
	StopMoving();
	SetActorRotation(FRotator(0.f, (V->GetActorLocation() - GetActorLocation()).Rotation().Yaw, 0.f));
	CurrentAnimKey.Reset();
	if (Kind == 1)
	{
		Ammo = FMath::Max(0, Ammo - 1);
	}
	UpdateMeleeKill(0.f);
	return true;
}

void ATWUnit::ReleaseHeld(ATWUnit* V, FVector Impulse)
{
	if (!V)
	{
		return;
	}
	V->bHeldVictim = false;
	V->HeldBy = nullptr;
	V->HeldAnimKey.Reset();
	V->CurrentAnimKey.Reset();
	if (MeleeKillVictim.Get() == V)
	{
		MeleeKillVictim = nullptr;
	}
	if (V->IsAlive())
	{
		V->PendingImpulse = Impulse.IsNearlyZero() ? GetActorForwardVector() * 260.f + FVector(0, 0, 40.f) : Impulse;   // осел и завалился от бойца
		V->TakeHit(V->Stats.MaxHealth * 3.f, this);
	}
}

void ATWUnit::UpdateMeleeKill(float DeltaSeconds)
{
	MeleeKillTimer = FMath::Max(0.f, MeleeKillTimer - DeltaSeconds);
	bMovedThisFrame = false;
	if (MeleeKillTimer <= 0.f && DeltaSeconds > 0.f)
	{
		PairScene = INDEX_NONE;
	}
	const float K = 1.f - MeleeKillTimer / FMath::Max(0.1f, MeleeKillDur);
	ATWUnit* V = MeleeKillVictim.Get();
	if (!V)
	{
		return;
	}
	if (!V->IsAlive() || V->HeldBy.Get() != this)
	{
		V->bHeldVictim = false;
		V->HeldBy = nullptr;
		V->HeldAnimKey.Reset();
		MeleeKillVictim = nullptr;
		return;
	}
	ATWGameMode* GM = GetGM();
	if (PairScene != INDEX_NONE)
	{
		// парная сцена: жертва стоит ровно там, где её «видела» анимация атакующего
		const FTWPairScene& P = GTWPairScenes[PairScene];
		const float Sc = Body->GetComponentScale().Z;
		const FRotator Rr(0.f, GetActorRotation().Yaw, 0.f);
		FVector Want = GetActorLocation() + Rr.RotateVector(FVector(P.VX, P.VY, 0.f) * Sc);
		Want.Z = V->HeldStartLoc.Z;
		const float Bl = FMath::Clamp(K * P.Dur / 0.18f, 0.f, 1.f);
		const float Sm = Bl * Bl * (3.f - 2.f * Bl);
		const FQuat QA = FRotator(0.f, V->HeldStartYaw, 0.f).Quaternion();
		const FQuat QB = FRotator(0.f, Rr.Yaw + 180.f, 0.f).Quaternion();
		V->SetActorLocationAndRotation(FMath::Lerp(V->HeldStartLoc, Want, Sm), FQuat::Slerp(QA, QB, Sm).Rotator());
		for (int32 i = 0; i < P.NumEvents; ++i)
		{
			if (!(PairEvMask & (1 << i)) && K >= P.Events[i].K)
			{
				PairEvMask |= (1 << i);
				FirePairEvent(V, i);
			}
		}
		if (K >= P.Release)
		{
			// обмяк — дальше регдолл с импульсом из сцены (в осях жертвы)
			ReleaseHeld(V, FRotator(0.f, V->GetActorRotation().Yaw, 0.f).RotateVector(P.Impulse));
		}
		return;
	}
	// жертва лицом к бойцу; живот — на штыке (точка посчитана по Rifle_Stab, chargen/anims_s42.py), в упор — 90 см, щит — 75 см
	const float S = Body->GetComponentScale().Z;
	const FRotator R(0.f, GetActorRotation().Yaw, 0.f);
	const FVector Off = MeleeKillKind == 0 ? FVector(171.f, 17.f, 0.f) : (MeleeKillKind == 1 ? FVector(90.f, 10.f, 0.f) : FVector(75.f, -8.f, 0.f));
	FVector Want = GetActorLocation() + R.RotateVector(Off * S);
	Want.Z = V->HeldStartLoc.Z;
	const float Blend = FMath::Clamp(K / 0.14f, 0.f, 1.f);
	V->SetActorLocationAndRotation(FMath::Lerp(V->HeldStartLoc, Want, Blend * Blend * (3.f - 2.f * Blend)), FRotator(0.f, R.Yaw + 180.f, 0.f));
	// момент удара: кровь и звук
	const float HitK = MeleeKillKind == 0 ? 0.18f : (MeleeKillKind == 1 ? 0.08f : 0.4f);
	if (!bMeleeHitDone && K >= HitK && GM)
	{
		bMeleeHitDone = true;
		const FVector Belly = V->GetActorLocation() + FVector(0, 0, 100.f);
		GM->AddEffect(V->Faction == ETWFaction::Infected ? ETWFx::GhoulBlood : ETWFx::Blood, Belly, 40.f, 0.6f);
		if (MeleeKillKind == 1)
		{
			GM->PlaySfx(TEXT("S_Pistol"), GetActorLocation(), 0.9f, 0.06f);
			GM->AddEffect(ETWFx::Flash, GetMuzzleLocation(), 30.f, 0.08f);
		}
		else
		{
			GM->PlaySfx(PickRandom({ TEXT("S_Hit0"), TEXT("S_Hit1"), TEXT("S_Hit2") }), Belly, 0.9f, 0.1f);
		}
		GM->PlaySfx(PickRandom({ TEXT("S_Pain0"), TEXT("S_Pain1"), TEXT("S_Pain2"), TEXT("S_Pain3") }), Belly, 0.7f, 0.1f);
	}
	// жертва обмякла — регдолл
	if (K >= 0.78f)
	{
		ReleaseHeld(V);
	}
}


// парные сцены рукопашной, удары вблизи, реакции на удар


void ATWUnit::StartAnimNow(const FString& AnimKey, float Blend, bool bLoop)
{
	UAnimSequence* A = FindAnim(AnimKey);
	UTWAnimInstance* I = GetAnimInst();
	if (A && I)
	{
		I->Play(A, bLoop, Blend);
		I->SetRate(1.f);
		CurrentAnimKey = AnimKey;
	}
	else
	{
		CurrentAnimKey.Reset();
	}
}

int32 ATWUnit::ChoosePairScene(const ATWUnit* V, float Dist) const
{
	if (!V || !Grid.IsValid() || !Body || Faction == ETWFaction::Infected)
	{
		return INDEX_NONE;
	}
	const float S = Body->GetComponentScale().Z;
	const FVector Dir = (V->GetActorLocation() - GetActorLocation()).GetSafeNormal2D();
	const FVector Right(-Dir.Y, Dir.X, 0.f);
	TArray<int32, TInlineAllocator<4>> Ok;
	for (int32 i = 0; i < GTWPairSceneCount; ++i)
	{
		const FTWPairScene& P = GTWPairScenes[i];
		if (FCString::Strcmp(P.Set, Visual.AnimSet) != 0)
		{
			continue;
		}
		if (UnitClass == ETWUnitClass::Trapper && FCString::Strcmp(P.Name, TEXT("Bayonet")) == 0)
		{
			continue;   // у двустволки нет штыка
		}
		if (!FindAnim(P.AttAnim) || !V->FindAnim(P.VicAnim))
		{
			continue;
		}
		if (FMath::Abs(Dist - P.VX * S) > 60.f)
		{
			continue;   // жертву пришлось бы тащить дальше шага
		}
		const FVector Spot = GetActorLocation() + Dir * (P.VX * S) + Right * (P.VY * S);
		if (!Grid->IsOpen(Grid->WorldToCell(Spot)) || !Grid->IsOpen(Grid->WorldToCell((Spot + GetActorLocation()) * 0.5f)))
		{
			continue;
		}
		Ok.Add(i);
	}
	return Ok.Num() > 0 ? Ok[FMath::RandRange(0, Ok.Num() - 1)] : INDEX_NONE;
}

void ATWUnit::FirePairEvent(ATWUnit* V, int32 EventIdx)
{
	ATWGameMode* GM = GetGM();
	if (!V || !GM || PairScene == INDEX_NONE)
	{
		return;
	}
	const FTWPairScene& P = GTWPairScenes[PairScene];
	const FTWPairEvent& E = P.Events[EventIdx];
	const FVector At = V->Body->GetBoneLocation(FName(E.Bone));
	const bool bGhoul = V->Faction == ETWFaction::Infected;
	const ETWFx BloodFx = bGhoul ? ETWFx::GhoulBlood : ETWFx::Blood;
	auto Voice = [&](float Vol)
	{
		GM->PlaySfx(bGhoul ? PickRandom({ TEXT("S_GHurt0"), TEXT("S_GHurt1"), TEXT("S_GHurt2") })
			: PickRandom({ TEXT("S_Pain0"), TEXT("S_Pain1"), TEXT("S_Pain2"), TEXT("S_Pain3"), TEXT("S_Pain4"), TEXT("S_Pain5") }), At, Vol, 0.1f);
	};
	switch (E.Kind)
	{
	case 0:   // тупой удар: приклад или кулак
		if (FCString::Strcmp(P.Set, TEXT("Pistol")) == 0)
		{
			GM->PlaySfx(PickRandom({ TEXT("S_Punch0"), TEXT("S_Punch1"), TEXT("S_Punch2"), TEXT("S_Punch3"), TEXT("S_Punch4") }), At, 0.95f, 0.08f);
		}
		else
		{
			GM->PlaySfx(PickRandom({ TEXT("S_Blunt0"), TEXT("S_Blunt1"), TEXT("S_Blunt2"), TEXT("S_Blunt3"), TEXT("S_Blunt4"), TEXT("S_Blunt5") }), At, 1.f, 0.06f);
		}
		GM->AddEffect(BloodFx, At, 16.f, 0.4f);
		V->bHeldHurt = true;
		break;
	case 1:   // штык
		GM->PlaySfx(PickRandom({ TEXT("S_Stab0"), TEXT("S_Stab1"), TEXT("S_Stab2") }), At, 1.f, 0.06f);
		GM->AddEffect(BloodFx, At, 40.f, 0.7f);
		Voice(0.8f);
		V->bHeldHurt = true;
		break;
	case 2:   // выстрел в упор
		GM->PlaySfx(TEXT("S_Pistol"), GetActorLocation(), 0.95f, 0.06f);
		GM->AddEffect(ETWFx::Flash, GetMuzzleLocation(), 30.f, 0.08f);
		GM->AddEffect(BloodFx, At, 36.f, 0.6f);
		V->bHeldHurt = true;
		break;
	default:  // вскрик жертвы
		Voice(0.75f);
		break;
	}
}

bool ATWUnit::TryMeleeStrike(ATWUnit* V, bool bUseBayonet)
{
	if (!V || !V->IsActive() || !IsActive() || Faction == ETWFaction::Infected || !Body || StrikeTimer > 0.f || MeleeKillTimer > 0.f || ImpaleTimer > 0.f
		|| PairTimer > 0.f || V->bHeldVictim || V->IsImpaled() || V->PairTimer > 0.f || !TW::AreEnemies(Faction, V->Faction))
	{
		return false;
	}
	const bool bRifle = FCString::Strcmp(Visual.AnimSet, TEXT("Rifle")) == 0;
	const bool bPistol = FCString::Strcmp(Visual.AnimSet, TEXT("Pistol")) == 0;
	if (!bRifle && !bPistol)
	{
		return false;
	}
	const float S = Body->GetComponentScale().Z;
	const float D = FVector::Dist2D(GetActorLocation(), V->GetActorLocation());
	const bool bTrapper = UnitClass == ETWUnitClass::Trapper;
	const float Reach = (bPistol ? 100.f : (bTrapper ? 125.f : 165.f)) * S;   // кулак — вплотную, приклад — на руку, штык — на винтовку
	if (D > Reach)
	{
		return false;
	}
	const bool bNoAmmo = MagSize > 0 && (Ammo <= 0 || ReloadTimer > 0.f);
	if (!bUseBayonet && !bNoAmmo && FMath::FRand() > 0.65f)
	{
		return false;   // вплотную чаще бьёт, чем стреляет
	}
	const TCHAR* Anim = bUseBayonet ? TEXT("Rifle_Jab") :
		(bPistol ? TEXT("Pistol_Punch") : ((bTrapper || D < 115.f * S) ? TEXT("Rifle_Butt") : TEXT("Rifle_Jab")));
	const FTWStrike* St = nullptr;
	for (int32 i = 0; i < GTWStrikeCount; ++i)
	{
		if (FCString::Strcmp(GTWStrikes[i].Anim, Anim) == 0)
		{
			St = &GTWStrikes[i];
		}
	}
	if (!St || !FindAnim(Anim))
	{
		return false;
	}
	StrikeKey = Anim;
	StrikeDur = St->Dur;
	StrikeHitK = St->HitK;
	StrikeTimer = St->Dur;
	bStrikeHitDone = false;
	StrikeVictim = V;
	bOrderedJab = bUseBayonet;
	StopMoving();
	SetActorRotation(FRotator(0.f, (V->GetActorLocation() - GetActorLocation()).Rotation().Yaw, 0.f));
	StartAnimNow(StrikeKey, 0.08f);
	return true;
}

void ATWUnit::UpdateStrike(float DeltaSeconds)
{
	StrikeTimer = FMath::Max(0.f, StrikeTimer - DeltaSeconds);
	bMovedThisFrame = false;
	ATWUnit* V = StrikeVictim.Get();
	const float K = 1.f - StrikeTimer / FMath::Max(0.1f, StrikeDur);
	if (V && V->IsAlive() && K < StrikeHitK)
	{
		FaceTowards(V->GetActorLocation(), DeltaSeconds);
	}
	if (!bStrikeHitDone && K >= StrikeHitK)
	{
		bStrikeHitDone = true;
		ATWGameMode* GM = GetGM();
		const float S = Body->GetComponentScale().Z;
		const bool bJab = StrikeKey.EndsWith(TEXT("Jab"));
		const bool bPunch = StrikeKey.EndsWith(TEXT("Punch"));
		const float Reach = bOrderedJab ? GetBayonetReach() : (bPunch ? 100.f : (bJab ? 165.f : 125.f)) * S + 50.f;
		if (V && V->IsActive() && !V->bHeldVictim && GM && FVector::Dist2D(GetActorLocation(), V->GetActorLocation()) <= Reach &&
			(!bOrderedJab || (Grid.IsValid() && Grid->HasLineOfSight(GetActorLocation(), V->GetActorLocation()))))
		{
			if (V->PracticeTarget == EPracticeTarget::Melee)
			{
				if (bOrderedJab) { V->DamagePracticeTarget(34.f); }
				return;
			}
			const bool bGhoul = V->Faction == ETWFaction::Infected;
			const FVector At = V->Body->GetBoneLocation(bJab ? FName(TEXT("spine")) : FName(TEXT("head")));
			if (bJab)
			{
				GM->PlaySfx(PickRandom({ TEXT("S_Stab0"), TEXT("S_Stab1"), TEXT("S_Stab2") }), At, 0.9f, 0.08f);
				GM->AddEffect(bGhoul ? ETWFx::GhoulBlood : ETWFx::Blood, At, 26.f, 0.5f);
			}
			else if (bPunch)
			{
				GM->PlaySfx(PickRandom({ TEXT("S_Punch0"), TEXT("S_Punch1"), TEXT("S_Punch2"), TEXT("S_Punch3"), TEXT("S_Punch4") }), At, 0.9f, 0.08f);
			}
			else
			{
				GM->PlaySfx(PickRandom({ TEXT("S_Blunt0"), TEXT("S_Blunt1"), TEXT("S_Blunt2"), TEXT("S_Blunt3"), TEXT("S_Blunt4"), TEXT("S_Blunt5") }), At, 0.95f, 0.06f);
				GM->AddEffect(bGhoul ? ETWFx::GhoulBlood : ETWFx::Blood, At, 12.f, 0.35f);
			}
			GM->PlaySfx(bGhoul ? PickRandom({ TEXT("S_GHurt0"), TEXT("S_GHurt1"), TEXT("S_GHurt2") })
				: PickRandom({ TEXT("S_Pain0"), TEXT("S_Pain1"), TEXT("S_Pain2"), TEXT("S_Pain3") }), At, 0.6f, 0.1f);
			V->PlayHitReact(!bJab);
			V->CooldownLeft = FMath::Max(V->CooldownLeft, 0.6f);
			if (bOrderedJab && V->bStoryBayonetOnly)
			{
				V->Health = 0.f;
				V->Die(this);
			}
			else
			{
				V->TakeHit(bJab ? 34.f : (bPunch ? 14.f : 26.f), this);
			}
		}
	}
	if (StrikeTimer <= 0.f)
	{
		StrikeVictim = nullptr;
	}
}

void ATWUnit::PlayHitReact(bool bFace)
{
	const FString K = FString(Visual.AnimSet) + (bFace ? TEXT("_HitFace") : TEXT("_HitGut"));
	if (bDowned || bDead || bHeldVictim || IsImpaled() || PairTimer > 0.f || MeleeKillTimer > 0.f || ImpaleTimer > 0.f || StrikeTimer > 0.f || !FindAnim(K))
	{
		return;
	}
	const UAnimSequence* A = FindAnim(K);
	HitReactKey = K;
	HitReactTimer = A ? A->GetPlayLength() : 0.5f;
	StartAnimNow(K, 0.06f);
}


// укрытия


bool ATWUnit::CanPeekFrom(const FVector& From, const FVector& TargetLoc, int8& OutSide) const
{
	if (!Grid.IsValid())
	{
		return false;
	}
	const FVector Dir = (TargetLoc - From).GetSafeNormal2D();
	const FVector Right(-Dir.Y, Dir.X, 0.f);
	const float S = Body ? Body->GetComponentScale().Z : 1.f;
	for (const int8 Sd : { (int8)1, (int8)-1 })
	{
		// голова и винтовка высовываются на ~40 см вбок
		const FVector P = From + Right * (Sd * 45.f * S) + Dir * 10.f;
		if (Grid->IsOpen(Grid->WorldToCell(P)) && Grid->HasLineOfSight(P, TargetLoc))
		{
			OutSide = Sd;
			return true;
		}
	}
	return false;
}

bool ATWUnit::FindPeekSpot(const FVector& TargetLoc, float MaxDist, FVector& OutSpot) const
{
	if (!Grid.IsValid())
	{
		return false;
	}
	const FVector Me = GetActorLocation();
	const float CS = Grid->CellSize;
	const FIntPoint C0 = Grid->WorldToCell(Me);
	const int32 R = FMath::CeilToInt(MaxDist / CS);
	float Best = MaxDist;
	bool bFound = false;
	for (int32 DY = -R; DY <= R; ++DY)
	{
		for (int32 DX = -R; DX <= R; ++DX)
		{
			const FIntPoint N(C0.X + DX, C0.Y + DY);
			if (!Grid->IsOpen(N))
			{
				continue;
			}
			const FVector Ctr = Grid->CellToWorld(N);
			// в клетке — центр и четыре точки ближе к стенам (угол обычно у края клетки)
			for (const FVector2D Off : { FVector2D(0.f, 0.f), FVector2D(0.3f, 0.f), FVector2D(-0.3f, 0.f), FVector2D(0.f, 0.3f), FVector2D(0.f, -0.3f) })
			{
				const FVector P(Ctr.X + Off.X * CS, Ctr.Y + Off.Y * CS, Me.Z);
				const float D = FVector::Dist2D(Me, P);
				if (D >= Best || Grid->HasLineOfSight(P, TargetLoc))
				{
					continue;   // далеко или стоит на виду
				}
				int8 Side = 0;
				if (CanPeekFrom(P, TargetLoc, Side))
				{
					Best = D;
					OutSpot = P;
					bFound = true;
				}
			}
		}
	}
	return bFound;
}

bool ATWUnit::SeekCoverFrom(const FVector& Threat, float MaxDist, bool bAllowPeek)
{
	if (!Grid.IsValid() || bCoverPost)   // на посту за укрытием — никуда не перебегает
	{
		return false;
	}
	FVector Spot;
	bool bOk = Grid->FindCoverSpot(GetActorLocation(), Threat, MaxDist, Spot);
	if (!bOk && bAllowPeek && PeekSeekTimer <= 0.f)
	{
		PeekSeekTimer = 4.f;
		bOk = FindPeekSpot(Threat, MaxDist, Spot);
	}
	if (!bOk)
	{
		return false;
	}
	const FIntPoint SpotCell = Grid->WorldToCell(Spot);
	SetPathTo(SpotCell);
	if (Path.Num() == 0)
	{
		return false;
	}
	FinalOffset = Spot - Grid->CellToWorld(SpotCell);
	FinalOffset.Z = 0.f;
	bSeekingCover = true;
	CoverSeekTime = 0.f;
	return true;
}

void ATWUnit::OnNearExplosion(const FVector& Where, float Radius)
{
	if (PracticeTarget != EPracticeTarget::None || !IsActive() || Faction == ETWFaction::Infected || bHeldVictim || IsImpaled() || IsPaired() || MeleeKillTimer > 0.f || StrikeTimer > 0.f
		|| ImpaleTimer > 0.f || bBraced || bBuilding || bDigging)
	{
		return;
	}
	ShellTimer = 6.f;
	AddSuppression(0.3f);
	// на открытом месте — бегом к ближайшему укрытию от взрывов; приказ игрока важнее
	if (!bMoveOrder && !bInCover && !bSeekingCover && Stance == 0 && SeekCoverFrom(Where, 520.f, false))
	{
		CoverTimer = 4.f;
		return;
	}
	DuckTimer = FMath::Max(DuckTimer, FMath::FRandRange(0.9f, 1.6f));   // некуда — пригнулся, ладонь на каску
}


// раненые — медик оттаскивает в укрытие, бойцы выносят на плече к медику
// Смещения и скорости — из chargen/anims_s58.py (DRAG_X, DRAG_SPEED, CARRY_X, CARRY_SPEED, LIFT_D, DROP_D).

namespace
{
	constexpr float GDragX = 92.f;          // раненый — перед медиком (тот же курс)
	constexpr float GDragSpeed = 56.f;      // см/с, пятится
	constexpr float GCarryX = 112.f;        // раненый — перед бойцом (курс +180°)
	constexpr float GCarrySpeed = 92.f;     // см/с с ношей
	constexpr float GLiftDur = 2.2f;
	constexpr float GDropDur = 1.6f;
}

void ATWUnit::SetCarryAnims(const TCHAR* Mine, const TCHAR* His, float Blend, bool bLoop)
{
	StartAnimNow(Mine, Blend, bLoop);
	if (ATWUnit* W = CarryVictim.Get())
	{
		W->CarriedAnimKey = His;
		W->StartAnimNow(His, Blend, bLoop);
	}
}

void ATWUnit::PlaceCarried()
{
	ATWUnit* W = CarryVictim.Get();
	if (!W || !Body)
	{
		return;
	}
	const float S = Body->GetComponentScale().Z;
	const FRotator R(0.f, GetActorRotation().Yaw, 0.f);
	const bool bDrag = CarryPhase >= 11;
	FVector L = GetActorLocation() + R.Vector() * ((bDrag ? GDragX : GCarryX) * S);
	L.Z = W->GetActorLocation().Z;
	W->SetActorLocationAndRotation(L, FRotator(0.f, R.Yaw + (bDrag ? 0.f : 180.f), 0.f));
}

void ATWUnit::EndCarry(bool bPutDown)
{
	if (ATWUnit* W = CarryVictim.Get())
	{
		if (W->CarriedBy.Get() == this)
		{
			W->CarriedBy = nullptr;
			W->CarriedAnimKey.Reset();
			W->CurrentAnimKey.Reset();
			if (bPutDown)
			{
				W->CrawlLeft = 0.f;   // положили у медика / в укрытии — лежит и ждёт
			}
		}
	}
	CarryVictim = nullptr;
	CarryPhase = 0;
	CarryT = 0.f;
	MoveMul = 1.f;
	bWalkBackward = false;
	CurrentAnimKey.Reset();
}

bool ATWUnit::IsSpotExposed(const FVector& Loc) const
{
	ATWGameMode* GM = GetGM();
	if (!GM || !Grid.IsValid())
	{
		return false;
	}
	for (const ATWUnit* O : GM->GetUnits())
	{
		if (O && O->IsActive() && TW::AreEnemies(Faction, O->Faction) && FVector::DistSquared2D(O->GetActorLocation(), Loc) < 2200.f * 2200.f
			&& Grid->HasLineOfSight(O->GetActorLocation(), Loc))
		{
			return true;
		}
	}
	return false;
}

bool ATWUnit::FindHiddenSpot(const FVector& From, float MaxDist, FVector& OutSpot) const
{
	ATWGameMode* GM = GetGM();
	if (!GM || !Grid.IsValid())
	{
		return false;
	}
	TArray<FVector, TInlineAllocator<24>> Threats;
	for (const ATWUnit* O : GM->GetUnits())
	{
		if (O && O->IsActive() && TW::AreEnemies(Faction, O->Faction) && FVector::DistSquared2D(O->GetActorLocation(), From) < 2600.f * 2600.f)
		{
			Threats.Add(O->GetActorLocation());
		}
	}
	if (Threats.Num() == 0)
	{
		return false;
	}
	const FIntPoint C0 = Grid->WorldToCell(From);
	const int32 R = FMath::CeilToInt(MaxDist / Grid->CellSize);
	float Best = MaxDist;
	bool bFound = false;
	for (int32 DY = -R; DY <= R; ++DY)
	{
		for (int32 DX = -R; DX <= R; ++DX)
		{
			const FIntPoint N(C0.X + DX, C0.Y + DY);
			if (!Grid->IsOpen(N))
			{
				continue;
			}
			FVector P = Grid->CellToWorld(N);
			P.Z = From.Z;
			const float D = FVector::Dist2D(P, From);
			if (D < 150.f || D >= Best)
			{
				continue;
			}
			bool bUnseen = true;
			for (const FVector& T : Threats)
			{
				if (Grid->HasLineOfSight(T, P))
				{
					bUnseen = false;
					break;
				}
			}
			if (bUnseen)
			{
				Best = D;
				OutSpot = P;
				bFound = true;
			}
		}
	}
	return bFound;
}

bool ATWUnit::UpdateMedicDrag(ATWUnit* P, float DeltaSeconds)
{
	if (!P || !Grid.IsValid() || !Body)
	{
		return false;
	}
	const float S = Body->GetComponentScale().Z;
	if (CarryPhase == 12)
	{
		if (!P->IsDowned() || P->IsBeingEaten() || P->CarriedBy.Get() != this)
		{
			EndCarry(false);
			return false;
		}
		CarryT += DeltaSeconds;
		if (Path.Num() == 0 || FVector::Dist2D(GetActorLocation(), DragGoal) < 60.f || CarryT > 25.f)
		{
			StopMoving();
			EndCarry(true);
			P->bDragDone = true;   // в укрытии — теперь перевязывать
			return false;
		}
		return true;
	}
	if (CarryPhase == 11)
	{
		// встать у головы лицом к раненому, взяться за плечевые ремни
		const FVector Fwd = P->GetActorForwardVector().GetSafeNormal2D();
		FVector Stand = P->GetActorLocation() - Fwd * (GDragX * S);
		Stand.Z = GetActorLocation().Z;
		if (!ApproachPoint(Stand, 35.f, DeltaSeconds))
		{
			return true;
		}
		SetActorLocationAndRotation(Stand, FRotator(0.f, Fwd.Rotation().Yaw, 0.f));
		SetPathTo(Grid->WorldToCell(DragGoal));
		if (Path.Num() == 0)
		{
			CarryPhase = 0;
			CarryVictim = nullptr;
			P->bDragDone = true;
			return false;
		}
		FinalOffset = FVector::ZeroVector;
		CarryVictim = P;
		P->CarriedBy = this;
		P->CrawlLeft = 0.f;
		CarryPhase = 12;
		CarryT = 0.f;
		bWalkBackward = true;
		MoveMul = GDragSpeed / FMath::Max(50.f, Stats.MoveSpeed);
		bRunOrder = false;
		SetCarryAnims(TEXT("Medic_Drag"), TEXT("Wounded_Dragged"), 0.3f, true);
		if (ATWGameMode* GM = GetGM())
		{
			GM->GetBarks().Say(*GM, this, ETWBark::Heal);
		}
		return true;
	}
	// решить: лежит под огнём, а рядом есть место, которого враг не видит, — тащить
	if (!FindAnim(TEXT("Medic_Drag")) || !P->FindAnim(TEXT("Wounded_Dragged")) || !IsSpotExposed(P->GetActorLocation()))
	{
		P->bDragDone = true;
		return false;
	}
	FVector Goal;
	const FVector Fwd = P->GetActorForwardVector().GetSafeNormal2D();
	const FVector Stand = P->GetActorLocation() - Fwd * (GDragX * S);
	if (!Grid->IsOpen(Grid->WorldToCell(Stand)) || !FindHiddenSpot(P->GetActorLocation(), 900.f, Goal))
	{
		P->bDragDone = true;
		return false;
	}
	DragGoal = Goal;
	CarryVictim = P;
	CarryPhase = 11;
	return true;
}

bool ATWUnit::UpdateCarry(float DeltaSeconds)
{
	ATWGameMode* GM = GetGM();
	if (!GM || !Grid.IsValid() || !Body || !FindAnim(TEXT("Carry_Lift")))
	{
		return false;
	}
	const float S = Body->GetComponentScale().Z;
	ATWUnit* W = CarryVictim.Get();
	if (CarryPhase != 0 && (bMoveOrder || bForcedTarget))
	{
		EndCarry(false);   // приказ игрока важнее: положил и пошёл
		return false;
	}
	const auto IsAlliedMedic = [this](const ATWUnit* Unit)
	{
		return Unit && Unit->IsActive() && Unit->Faction == Faction
			&& Unit->UnitClass == ETWUnitClass::Medic;
	};

	if (CarryPhase == 0)
	{
		if (Target.IsValid() || IsPaired() || bBraced || bDigging || bBuilding || GunPost.IsValid() || (CarrySearch -= DeltaSeconds) > 0.f)
		{
			return false;
		}
		CarrySearch = FMath::FRandRange(1.f, 1.6f);
		// Приказ держать пост важнее автоматической помощи.
		if (bCoverPost || !GM->GetUnits().ContainsByPredicate(IsAlliedMedic))
		{
			return false;
		}
		ATWUnit* Best = nullptr;
		float BestSq = 1300.f * 1300.f;
		for (ATWUnit* O : GM->GetUnits())
		{
			if (!O || O == this || O->Faction != Faction || !O->IsDowned() || O->bStoryFieldLitter || O->bWaitingForMedicInPlace || O->CarriedBy.IsValid() || O->Caretaker.IsValid() || O->IsBeingEaten()
				|| O->IsFinisherNear() || O->bTurning || O->DownedTime < FallTime + 1.f || !O->FindAnim(TEXT("Wounded_Lifted")))
			{
				continue;
			}
			const float D = FVector::DistSquared2D(O->GetActorLocation(), GetActorLocation());
			if (D >= BestSq)
			{
				continue;
			}
			bool bTaken = false;
			for (const ATWUnit* M : GM->GetUnits())
			{
				if (!M || M == this || !M->IsActive())
				{
					continue;
				}
				// уже несут / медик идёт к нему / медик и так рядом
				if (M->CarryVictim.Get() == O || M->Patient.Get() == O
					|| (M->UnitClass == ETWUnitClass::Medic && M->Faction == Faction && FVector::DistSquared2D(M->GetActorLocation(), O->GetActorLocation()) < 450.f * 450.f))
				{
					bTaken = true;
					break;
				}
			}
			if (!bTaken)
			{
				BestSq = D;
				Best = O;
			}
		}
		if (!Best)
		{
			return false;
		}
		CarryVictim = Best;
		CarryPhase = 1;
		W = Best;
		GM->GetBarks().Say(*GM, this, ETWBark::MedicGo);
	}
	if (!W || !W->IsDowned() || (W->CarriedBy.IsValid() && W->CarriedBy.Get() != this) || W->IsBeingEaten() || (CarryPhase == 1 && W->Caretaker.IsValid()))
	{
		StopMoving();
		EndCarry(false);
		return false;
	}
	switch (CarryPhase)
	{
	case 1:
	{
		// встать у ног лицом к лежащему: дальше анимация тянет его за руки, ставит и перекидывает через плечо
		const FVector Fwd = W->GetActorForwardVector().GetSafeNormal2D();
		FVector Stand = W->GetActorLocation() + Fwd * (GCarryX * S);
		Stand.Z = GetActorLocation().Z;
		if (!Grid->IsOpen(Grid->WorldToCell(Stand)))
		{
			EndCarry(false);
			return false;
		}
		if (!ApproachPoint(Stand, 35.f, DeltaSeconds))
		{
			return true;
		}
		StopMoving();
		SetActorLocationAndRotation(Stand, FRotator(0.f, (-Fwd).Rotation().Yaw, 0.f));
		W->CarriedBy = this;
		W->CrawlLeft = 0.f;
		CarryPhase = 2;
		CarryT = 0.f;
		bRunOrder = false;
		SetCarryAnims(TEXT("Carry_Lift"), TEXT("Wounded_Lifted"), 0.2f, false);
		return true;
	}
	case 2:
		CarryT += DeltaSeconds;
		if (CarryT >= GLiftDur)
		{
			CarryPhase = 3;
			CarryRepath = 0.f;
			CarryMoveHold = 0.f;
			MoveMul = GCarrySpeed / FMath::Max(50.f, Stats.MoveSpeed);
		}
		return true;
	case 3:
	{
		const ATWUnit* Medic = nullptr;
		float BestDistanceSq = TNumericLimits<float>::Max();
		for (const ATWUnit* Candidate : GM->GetUnits())
		{
			if (!IsAlliedMedic(Candidate))
			{
				continue;
			}

			const float DistanceSq = FVector::DistSquared2D(
				Candidate->GetActorLocation(), GetActorLocation());
			if (DistanceSq < BestDistanceSq)
			{
				BestDistanceSq = DistanceSq;
				Medic = Candidate;
			}
		}

		const auto LowerPatient = [this]()
		{
			CarryPhase = 4;
			CarryT = 0.f;
			SetCarryAnims(TEXT("Carry_Drop"), TEXT("Wounded_Dropped"), 0.2f, false);
		};
		if (!Medic)
		{
			StopMoving();
			LowerPatient();
			return true;
		}
		const FVector Away = (GetActorLocation() - Medic->GetActorLocation()).GetSafeNormal2D();
		const FVector Goal = Medic->GetActorLocation() + Away * 190.f;
		if (FMath::Sqrt(BestDistanceSq) < 240.f || FVector::Dist2D(Goal, GetActorLocation()) < 70.f)
		{
			StopMoving();
			LowerPatient();
			return true;
		}
		CarryRepath -= DeltaSeconds;
		if (CarryRepath <= 0.f || Path.Num() == 0)
		{
			CarryRepath = 1.2f;
			SetPathTo(Grid->WorldToCell(Goal));
			if (Path.Num() == 0 && !Grid->IsOpen(Grid->WorldToCell(Goal)))
			{
				SetPathTo(Grid->WorldToCell(Medic->GetActorLocation()));
			}
		}
		return true;
	}
	case 4:
		CarryT += DeltaSeconds;
		if (CarryT >= GDropDur)
		{
			EndCarry(true);
			GM->GetBarks().Say(*GM, W, ETWBark::Thanks);   // положили у медика: «Спасибо, братец…»
		}
		return true;
	default:
		EndCarry(false);
		return false;
	}
}

void ATWUnit::StartImpale(ATWUnit* Victim)
{
	if (!Victim)
	{
		return;
	}
	if (Victim->PairTimer > 0.f)
	{
		Victim->EndPair();   // гуль, вцепившийся в кого-то, отпускает
	}
	Victim->bOnHalberd = true;
	Victim->ImpaledBy = this;
	Victim->ImpaleStartLoc = Victim->GetActorLocation();
	Victim->Target = nullptr;
	Victim->Path.Reset();
	Victim->ReloadTimer = 0.f;
	Victim->CurrentAnimKey.Reset();
	ImpaleVictim = Victim;
	ImpaleTimer = GImpaleDur;
	UE_LOG(LogTemp, Log, TEXT("TWImpale: start %s -> %s"), *GetName(), *Victim->GetName());
	CurrentAnimKey.Reset();
	if (ATWGameMode* GM = GetGM())
	{
		const FVector At = Victim->GetActorLocation() + FVector(0, 0, 100.f);
		GM->AddEffect(Victim->Faction == ETWFaction::Infected ? ETWFx::GhoulBlood : ETWFx::Blood, At, 50.f, 0.6f);
		GM->PlaySfx(TEXT("S_Bite"), At, 1.0f, 0.1f);
	}
	UpdateImpaleBearer(0.f);
}

void ATWUnit::ReleaseImpaled(ATWUnit* Victim, const FVector& ThrowDir)
{
	if (!Victim)
	{
		return;
	}
	Victim->bOnHalberd = false;
	Victim->ImpaledBy = nullptr;
	Victim->CurrentAnimKey.Reset();
	if (ImpaleVictim.Get() == Victim)
	{
		ImpaleVictim = nullptr;
	}
	if (Victim->IsAlive())
	{
		UE_LOG(LogTemp, Log, TEXT("TWImpale: release %s at %s"), *Victim->GetName(), *Victim->GetActorLocation().ToString());
		// слетел с алебарды вбок — регдолл подхватывает импульс
		Victim->PendingImpulse = ThrowDir * 900.f + FVector(0, 0, 220.f);
		if (ATWGameMode* GM = GetGM())
		{
			GM->AddEffect(Victim->Faction == ETWFaction::Infected ? ETWFx::GhoulBlood : ETWFx::Blood, Victim->GetActorLocation() + FVector(0, 0, 90.f), 60.f, 0.8f);
		}
		Victim->TakeHit(Victim->Stats.MaxHealth * 3.f, this);
	}
}

void ATWUnit::UpdateImpaleBearer(float DeltaSeconds)
{
	ImpaleTimer = FMath::Max(0.f, ImpaleTimer - DeltaSeconds);
	bMovedThisFrame = false;
	const float K = 1.f - ImpaleTimer / GImpaleDur;
	ATWUnit* V = ImpaleVictim.Get();
	if (!V)
	{
		return;
	}
	if (!V->IsAlive() || V->ImpaledBy.Get() != this)
	{
		// жертву добили со стороны (или она уже не наша) — отпускаем
		V->bOnHalberd = false;
		V->ImpaledBy = nullptr;
		ImpaleVictim = nullptr;
		return;
	}
	FVector TipL; float TipYaw;
	ImpaleTipAt(K, TipL, TipYaw);
	const float SB = Body->GetComponentScale().Z;
	const FRotator BR(0.f, GetActorRotation().Yaw, 0.f);
	const FVector TipW = GetActorLocation() + BR.RotateVector(TipL * SB);
	if (K >= GImpaleThrowK)
	{
		ReleaseImpaled(V, BR.RotateVector(FVector(-0.25f, 1.f, 0.f)).GetSafeNormal());
		return;
	}
	// жертва лицом к знаменосцу вдоль древка, живот на острие; первые 0.12 с — подтягиваем с места удара
	const FRotator VR(0.f, BR.Yaw + TipYaw + 180.f, 0.f);
	const float SV = V->Body->GetComponentScale().Z;
	FVector VRoot = TipW - VR.RotateVector(GImpaledBelly * SV);
	const float Blend = FMath::Clamp(K / 0.09f, 0.f, 1.f);
	VRoot = FMath::Lerp(V->ImpaleStartLoc, VRoot, Blend * Blend * (3.f - 2.f * Blend));
	V->SetActorLocationAndRotation(VRoot, VR);
}

bool ATWUnit::UpdatePair(float DeltaSeconds)
{
	ATWUnit* O = PairPartner.Get();
	if (!O || !O->IsAlive() || O->IsDowned() || bDowned || bDead)
	{
		EndPair();   // гуля застрелили / боец упал — схватка окончена
		return false;
	}
	StopMoving();
	Target = nullptr;
	const FVector ToO = (O->GetActorLocation() - GetActorLocation()).GetSafeNormal2D();
	FaceTowards(O->GetActorLocation(), DeltaSeconds * 3.f);
	if (bPairGrabber)
	{
		// гуль держится вплотную, лицом к лицу
		const FVector Want = O->GetActorLocation() - ToO * 72.f;
		const FVector Cur = GetActorLocation();
		SetActorLocation(FVector(FMath::FInterpTo(Cur.X, Want.X, DeltaSeconds, 8.f), FMath::FInterpTo(Cur.Y, Want.Y, DeltaSeconds, 8.f), Cur.Z));
		// С111: возня — шинель, шарканье, натужное дыхание бойца, хрип гуля; короткими кусками, пока держит
		StruggleSfx -= DeltaSeconds;
		if (StruggleSfx <= 0.f)
		{
			StruggleSfx = FMath::FRandRange(0.5f, 0.9f);
			if (ATWGameMode* GMs = GetGM())
			{
				const FVector Mid = (GetActorLocation() + O->GetActorLocation()) * 0.5f + FVector(0, 0, 110);
				GMs->PlaySfx(TEXT("S_Struggle"), Mid, 0.8f, 0.06f);
				if (FMath::FRand() < 0.55f)
				{
					GMs->PlaySfx(TEXT("S_Effort"), O->GetActorLocation() + FVector(0, 0, 150), 0.7f, 0.07f);
				}
			}
		}
		PairTimer -= DeltaSeconds;
		O->PairTimer = FMath::Max(0.01f, PairTimer);
		if (PairTimer <= 0.f)
		{
			ATWGameMode* GM = GetGM();
			float PushChance = 0.55f;
			switch (O->UnitClass)
			{
			case ETWUnitClass::Shield: PushChance += 0.25f; break;
			case ETWUnitClass::Banner: PushChance += 0.15f; break;
			case ETWUnitClass::Medic: case ETWUnitClass::Officer: PushChance -= 0.1f; break;
			default: break;
			}
			PushChance *= FMath::Clamp(O->GetHealth01() + 0.3f, 0.5f, 1.f);
			EndPair();
			if (FMath::FRand() < PushChance)
			{
				// отпихнул: гуль отлетает и теряется на секунду
				const FVector Back = GetActorLocation() - ToO * 110.f;
				if (Grid.IsValid() && Grid->IsOpen(Grid->WorldToCell(Back)))
				{
					SetActorLocation(FVector(Back.X, Back.Y, GetActorLocation().Z));
				}
				Stun(1.3f);
				TakeHit(12.f, O);
				BiteCooldownLeft = Stats.BiteCooldown;
				if (GM)
				{
					GM->PlaySfx(TEXT("S_Shove"), GetActorLocation() + FVector(0, 0, 110), 0.95f, 0.06f);   // С111: оттолкнул — удар и шарканье
				}
			}
			else
			{
				// вцепился зубами
				BiteAnimTimer = 0.9f;
				BiteCooldownLeft = Stats.BiteCooldown;
				if (GM)
				{
					GM->PlaySfx(TEXT("S_Bite"), O->GetActorLocation(), 1.f, 0.1f);
					GM->AddEffect(ETWFx::Blood, O->GetActorLocation() + FVector(0, 0, 135), 45.f, 0.6f);
				}
				O->ReceiveBite(this, Stats.BiteDamage * 1.4f, Stats.InfectPerBite * 1.5f);
			}
			return false;
		}
	}
	return true;
}

void ATWUnit::StartReload()
{
	if (MagSize <= 0 || ReloadTimer > 0.f)
	{
		return;
	}
	ReloadTimer = ReloadTime;
	// в бою на открытом месте — сперва в укрытие рядом, перезаряжается уже там (на колене)
	if (Target.IsValid() && !bInCover && PeekSide == 0 && !bMoveOrder && Stance == 0 && CoverTimer <= 0.f && Faction != ETWFaction::Infected
		&& !bBraced && !bDigging && !bBuilding)
	{
		CoverTimer = 5.f;
		SeekCoverFrom(Target->GetActorLocation(), 360.f, false);
	}
	if (ATWGameMode* GM = GetGM())
	{
		ReloadFxFlags = 0;
		const TCHAR* Snd = TEXT("S_Reload_Rifle2");                 // под анимацию: затвор, обойма, затвор
		if (MagSize == 7)      Snd = TEXT("S_Reload_Revolver");     // барабан, экстрактор, 7 патронов
		else if (MagSize == 1) Snd = TEXT("S_Reload_Musket");       // мушкет гуля: порох, пуля, шомпол
		else if (MagSize == 2) Snd = TEXT("S_Reload_Shotgun2");     // переломить, два патрона, закрыть
		if (TWMechGate(1))   // С111: тише и не все разом — толпа перезаряжающихся действовала на нервы
		{
			GM->PlaySfx(Snd, GetActorLocation() + FVector(0, 0, 110), 0.6f, 0.04f);
		}
		if (Target.IsValid() && FMath::FRand() < 0.45f)
		{
			GM->GetBarks().Say(*GM, this, ETWBark::Reload);   // в бою: «Перезаряжаю!»
		}
	}
}

bool ATWUnit::ShieldStops(const FVector& From) const
{
	if (UnitClass != ETWUnitClass::Shield || bDowned)
	{
		return false;
	}
	const float Dot = FVector::DotProduct(GetActorForwardVector(), (From - GetActorLocation()).GetSafeNormal2D());
	return (bBraced && ShieldTransTimer <= 0.f && Dot > 0.34f);
}

void ATWUnit::FireAt(ATWUnit* Enemy)
{
	if (!Enemy)
	{
		return;
	}

	ATWGameMode* GM = GetGM();
	// Попадание как в «В тылу врага»: дистанция, движение цели, подавление стрелка, цель пригнулась
	const float Dist = FVector::Dist2D(GetActorLocation(), Enemy->GetActorLocation());
	const float Range01 = FMath::Clamp(Dist / FMath::Max(1.f, Stats.AttackRange), 0.f, 1.f);
	float Chance = Stats.Accuracy * FMath::Lerp(1.2f, 0.5f, Range01);
	if (Enemy->bMovedThisFrame)
	{
		Chance *= 0.75f;
	}
	Chance *= 1.f - 0.5f * Suppression;
	if (bMaskOn && !bNativeMask)
	{
		Chance *= 0.85f;   // запотевшие окуляры
	}
	if (Enemy->Suppression > 0.5f)
	{
		Chance *= 0.8f;
	}
	if (Enemy->PeekSide != 0)
	{
		Chance *= 0.6f;   // из-за угла видна только голова и плечо
	}
	if (GM)
	{
		Chance *= GM->CoverFactor(Enemy->GetActorLocation(), GetActorLocation());
		if (GM->IsLitByFlare(Enemy->GetActorLocation()))
		{
			Chance *= 1.15f;   // в свете ракеты
		}
	}
	if (GetBuff() == 3)
	{
		Chance *= 1.2f;   // «Прицельно!»
	}
	if (Enemy->IsMarked())
	{
		Chance *= 1.25f;  // враг помечен в бинокль
	}
	const bool bHit = Enemy->PracticeTarget == EPracticeTarget::Rifle
		|| FMath::FRand() <= (Stats.bMelee ? Stats.Accuracy : FMath::Clamp(Chance, 0.04f, 0.95f));
	// анимация выстрела играет целиком: отдача и передёргивание затвора
	AttackAnimTimer = 0.35f;
	if (Stats.bMelee)
	{
		AttackAnimTimer = 0.8f;
	}
	else if (const UAnimSequence* ShotAnim = FindAnim(FString(Visual.AnimSet) + TEXT("_Shoot")))
	{
		AttackAnimTimer = FMath::Clamp(ShotAnim->GetPlayLength() * 0.95f, 0.3f, 1.2f);
	}
	// винтовка: после выстрела передёрнуть затвор — звук и гильза (у трапера двустволка, у гуля мушкет — нет)
	if (!Stats.bMelee && MagSize == 5 && Faction != ETWFaction::Infected)
	{
		ShotFxT = 0.f;
		ShotFxFlags = 0;
	}
	if (!Stats.bMelee)
	{
		// огонь прижимает к земле — и цель, и тех, кто рядом с ней
		Enemy->AddSuppression(bHit ? 0.10f : 0.16f);
		if (GM)
		{
			for (ATWUnit* Other : GM->GetUnits())
			{
				if (Other && Other != Enemy && Other->IsAlive() && Other->Faction == Enemy->Faction
					&& FVector::DistSquared2D(Other->GetActorLocation(), Enemy->GetActorLocation()) < 220.f * 220.f)
				{
					Other->AddSuppression(0.05f);
				}
			}
		}
	}

	float Damage = Stats.Damage * FMath::FRandRange(0.85f, 1.15f);
	if (GM && GM->HasAuraNear(Faction, ETWUnitClass::Officer, GetActorLocation(), 900.f))
	{
		Damage *= 1.2f; // свисток офицера
	}

	// зона попадания: голова 8% (x2.5), тело 55%, руки 20% (x0.6), ноги 17% (x0.7); кровь — у кости
	FName HitBone = TEXT("chest");
	const bool bShieldStop = !Stats.bMelee && bHit && Enemy->ShieldStops(GetActorLocation());
	if (bHit && !Stats.bMelee && !bShieldStop)
	{
		const float Roll = FMath::FRand();
		const float HeadP = GetBuff() == 3 ? 0.16f : 0.08f;
		if (Roll < HeadP)      { HitBone = TEXT("head"); Damage *= 2.5f; }
		else if (Roll < 0.63f) { HitBone = FMath::RandBool() ? FName(TEXT("chest")) : FName(TEXT("spine")); }
		else if (Roll < 0.83f) { HitBone = FMath::RandBool() ? FName(TEXT("upperarm_l")) : FName(TEXT("lowerarm_r")); Damage *= 0.6f; }
		else                   { HitBone = FMath::RandBool() ? FName(TEXT("thigh_l")) : FName(TEXT("calf_r")); Damage *= 0.7f; }
	}

	if (!Stats.bMelee && GM)
	{
		FVector End = Enemy->GetActorLocation() + FVector(0, 0, 110);
		if (bShieldStop)
		{
			End = Enemy->GetActorLocation() + Enemy->GetActorForwardVector() * 45.f + FVector(0, 0, FMath::FRandRange(60.f, 140.f));
		}
		else if (bHit && Enemy->Body && Enemy->Body->GetBoneIndex(HitBone) != INDEX_NONE)
		{
			End = Enemy->Body->GetBoneLocation(HitBone);
		}
		if (!bHit)
		{
			// промах: пуля проходит рядом с целью и летит дальше — до стены или пола (по сетке), иногда рикошет
			const FVector Near = End + FVector(FMath::FRandRange(-80.f, 80.f), FMath::FRandRange(-80.f, 80.f), FMath::FRandRange(-60.f, 60.f));
			const FVector From = GetMuzzleLocation();
			const FVector Dir = (Near - From).GetSafeNormal();
			FVector P = Near;
			bool bWall = false;
			if (Grid.IsValid())
			{
				for (int32 Step = 0; Step < 120; ++Step)
				{
					const FVector N = P + Dir * 25.f;
					if (N.Z < 2.f || N.Z > Grid->WallHeight * 0.95f)
					{
						P = FVector(N.X, N.Y, FMath::Clamp(N.Z, 2.f, Grid->WallHeight * 0.95f));
						bWall = true;
						break;
					}
					if (!Grid->IsOpen(Grid->WorldToCell(N)))
					{
						bWall = true;
						break;
					}
					P = N;
				}
			}
			End = P;
			if (bWall && FMath::FRand() < 0.25f)
			{
				// рикошет: искра, короткий отлёт под углом
				const FVector Bounce = (FVector(-Dir.X, -Dir.Y, FMath::Abs(Dir.Z) * 0.5f + 0.2f) + FMath::VRand() * 0.6f).GetSafeNormal();
				GM->AddEffect(ETWFx::Flash, End, 12.f, 0.05f);
				GM->AddTracer(End, End + Bounce * FMath::FRandRange(150.f, 320.f), FLinearColor(1.f, 0.75f, 0.35f));
				GM->PlaySfx(TEXT("S_ShieldHit0"), End, 0.22f, 0.3f);
			}
		}
		const FLinearColor Color = Faction == ETWFaction::KingsLeave ? FLinearColor(0.85f, 0.6f, 1.f)
			: (Faction == ETWFaction::Infected ? FLinearColor(0.7f, 0.9f, 0.4f) : FLinearColor(1.f, 0.9f, 0.5f));
		GM->AddTracer(GetMuzzleLocation(), End, Color);
		// звук выстрела и вспышка
		const TCHAR* Shot = TEXT("S_Rifle");
		switch (UnitClass)
		{
		case ETWUnitClass::Officer: case ETWUnitClass::Shield: Shot = TEXT("S_Pistol"); break;
		case ETWUnitClass::Trapper: Shot = TEXT("S_Shotgun"); break;
		case ETWUnitClass::Ghoul:   Shot = TEXT("S_Musket"); break;
		default: Shot = FMath::RandBool() ? TEXT("S_Rifle") : TEXT("S_Rifle2"); break;
		}
		GM->PlaySfx(Shot, GetActorLocation(), 0.8f, 0.07f);
		GM->GetBarks().NoteCombat(GetWorld()->GetTimeSeconds());
		GM->ScareWildlife(GetActorLocation(), 1300.f);
		const FVector Muzzle = GetMuzzleLocation();
		GM->AddEffect(ETWFx::Flash, Muzzle, UnitClass == ETWUnitClass::Trapper ? 48.f : 34.f, 0.09f);
		// пороховой дымок у ствола (чёрный порох — заметный клуб, медленно тает)
		GM->AddEffect(ETWFx::Dust, Muzzle + GetActorForwardVector() * 25.f + FVector(0, 0, 10), UnitClass == ETWUnitClass::Ghoul ? 30.f : 22.f, 1.0f);
		if (bShieldStop)
		{
			GM->AddEffect(ETWFx::Flash, End, 14.f, 0.06f);   // звон и искра — в TakeHit
		}
		else if (bHit)
		{
			GM->AddEffect(Enemy->Faction == ETWFaction::Infected ? ETWFx::GhoulBlood : ETWFx::Blood, End, HitBone == TEXT("head") ? 46.f : 32.f, 0.6f);
		}
		else
		{
			GM->AddEffect(ETWFx::Dust, End, 30.f, 0.7f);
			GM->StrayShot(FVector(End.X, End.Y, 15.f), this);
		}
		if (UnitClass == ETWUnitClass::Trapper)
		{
			// дробь — несколько трассеров веером
			for (int32 i = 0; i < 3; ++i)
			{
				GM->AddTracer(GetMuzzleLocation(), End + FVector(FMath::FRandRange(-60.f, 60.f), FMath::FRandRange(-60.f, 60.f), FMath::FRandRange(-30.f, 30.f)), Color);
			}
		}
	}

	if (bHit)
	{
		Enemy->TakeHit(Damage, this);
	}
}

void ATWUnit::SetStoryPracticeTarget(const FString& Mode)
{
	PracticeTarget = Mode == TEXT("grenade") ? EPracticeTarget::Grenade : (Mode == TEXT("melee") ? EPracticeTarget::Melee : EPracticeTarget::Rifle);
	SetStoryPassive(true);
	Body->SetVisibility(false);
	Body->SetComponentTickEnabled(false);
	UProceduralMeshComponent* Mesh = NewObject<UProceduralMeshComponent>(this);
	Mesh->SetupAttachment(Root);
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->RegisterComponent();
	FTWSurfMesh Parts;
	FTWMeshBuilder& Wood = Parts[ETWSurf::Wood];
	FTWMeshBuilder& Paint = Parts[ETWSurf::Plain];
	const FLinearColor Timber(.30f, .20f, .115f), Chalk(.51f, .42f, .28f), Oxide(.22f, .038f, .015f);
	if (PracticeTarget == EPracticeTarget::Grenade)
	{
		// A low marker crate, identifiable even when seen almost straight from above.
		for (int32 Slat = -2; Slat <= 2; ++Slat)
		{
			Wood.AddBox(FVector(0, Slat * 14.f, 24), FVector(30, 6.7f, 23), Timber * (1.f + .055f * Slat));
		}
		for (float X : {-23.f, 23.f})
		{
			Parts[ETWSurf::Rust].AddBox(FVector(X, 0, 25), FVector(3, 35.8f, 23), FLinearColor(.27f,.20f,.13f));
		}
		for (float Angle : {-47.f, 47.f})
		{
			Paint.AddBox(FVector(0, 0, 48.5f), FVector(24, 3, .4f), Chalk, 1.f, FRotator(0, Angle, 0));
		}
	}
	else
	{
		for (float Side : {-1.f, 1.f})
		{
			Wood.AddBox(FVector(0, Side * 19.f, 6), FVector(31, 5, 6), Timber);
			Wood.AddPrism(FVector(0, Side * 19.f, 5), FVector(0, Side * 10.f, 104), 4, 4, 6, Timber);
		}
		if (PracticeTarget == EPracticeTarget::Rifle)
		{
			const FVector Center(0, 0, 106);
			const FRotator Tilt(22.f, 0, 0);
			const FVector Normal = Tilt.Vector();
			for (int32 Slat = -2; Slat <= 2; ++Slat)
			{
				const float HalfHeight = 38.f - 4.5f * Slat * Slat;
				Wood.AddBox(Center + FVector(0, Slat * 15.f, 0), FVector(3, 7.3f, HalfHeight),
					Timber * (1.f + .07f * Slat), 1.f, Tilt);
			}
			for (float Side : {-1.f, 1.f})
			{
				const FVector Axis = Normal * Side;
				Paint.AddPrism(Center + Axis * 3.2f, Center + Axis * 3.8f, 28, 28, 28, Chalk);
				Paint.AddPrism(Center + Axis * 3.9f, Center + Axis * 4.5f, 20, 20, 28, Oxide);
				Paint.AddPrism(Center + Axis * 4.6f, Center + Axis * 5.2f, 10, 10, 20, Chalk);
				Paint.AddPrism(Center + Axis * 5.3f, Center + Axis * 5.9f, 5, 5, 16, Oxide);
			}
		}
		else
		{
			const FLinearColor Canvas(.20f, .14f, .073f), Binding(.085f, .059f, .035f);
			Wood.AddPrism(FVector(0, -39, 101), FVector(0, 39, 101), 4, 4, 7, Timber);
			Paint.AddPrism(FVector(0, 0, 55), FVector(0, 0, 102), 15, 23, 10, Canvas);
			Paint.AddPrism(FVector(0, 0, 102), FVector(0, 0, 116), 23, 11, 10, Canvas);
			Paint.AddPrism(FVector(0, 0, 75), FVector(0, 0, 82), 19, 20, 10, Binding);
			Paint.AddPrism(FVector(0, 0, 117), FVector(0, 0, 141), 10, 13, 9, Canvas);
			Paint.AddPrism(FVector(0, 0, 141), FVector(0, 0, 146), 13, 6, 9, Canvas);
		}
	}
	Parts.ApplyTo(Mesh);
}

void ATWUnit::DamagePracticeTarget(float Amount)
{
	if (bStoryImmortal || bDead) { return; }
	Health -= Amount;
	if (ATWGameMode* GM = GetGM())
	{
		GM->AddEffect(ETWFx::Dust, GetActorLocation() + FVector(0, 0, 100), 23.f, 0.5f);
		GM->PlaySfx(TEXT("S_Blunt0"), GetActorLocation(), 0.38f, 0.1f);
		if (Health <= 0.f)
		{
			bDead = true;
			GM->GetStory().OnUnitKilled(*GM, this);
			Destroy();
		}
	}
}

void ATWUnit::TakeHit(float Amount, ATWUnit* Attacker, bool bBlast)
{
	if (bDead || bStoryBayonetOnly)
	{
		return;
	}
	if (PracticeTarget != EPracticeTarget::None)
	{
		if (PracticeTarget != EPracticeTarget::Melee && (PracticeTarget == EPracticeTarget::Grenade) == bBlast) { DamagePracticeTarget(Amount); }
		return;
	}
	if (Faction == ETWFaction::Infected && Amount > 4.f && FMath::FRand() < 0.35f)
	{
		if (ATWGameMode* GMh = GetGM(); GMh && GMh->TryGhoulVoice())
		{
			static const TCHAR* Hu[3] = { TEXT("S_GHurt0"), TEXT("S_GHurt1"), TEXT("S_GHurt2") };
			GMh->PlaySfx(Hu[FMath::RandRange(0, 2)], GetActorLocation() + FVector(0, 0, 140), 0.7f, 0.1f);
		}
	}
	if (bDowned)
	{
		// лежачего добивает любое попадание
		Health = 0.f;
		Die(Attacker);
		return;
	}

	// Щитовик: сложенный щит спереди держит половину удара (сектор 120°), развёрнутый в рост — всё (сектор 140°)
	if (UnitClass == ETWUnitClass::Shield && Attacker)
	{
		const FVector ToAttacker = (Attacker->GetActorLocation() - GetActorLocation()).GetSafeNormal2D();
		const float Dot = FVector::DotProduct(GetActorForwardVector(), ToAttacker);
		const bool bBlockedFully = bBraced && ShieldTransTimer <= 0.f && Dot > 0.34f;
		if (bBlockedFully || Dot > 0.5f)
		{
			if (ATWGameMode* GMs = GetGM())
			{
				const FVector Spark = GetActorLocation() + GetActorForwardVector() * 45.f + FVector(0, 0, bBraced ? 100.f : 115.f);
				GMs->PlaySfx(FMath::RandBool() ? TEXT("S_ShieldHit0") : TEXT("S_ShieldHit1"), Spark, 0.75f, 0.12f);
				GMs->AddEffect(ETWFx::Flash, Spark, 14.f, 0.06f);
			}
			if (bBlockedFully)
			{
				return;   // пуля звякнула о сталь
			}
			Amount *= 0.5f;
		}
	}
	// Знамя рядом — союзники держатся крепче
	if (ATWGameMode* GM = GetGM())
	{
		if (GM->HasAuraNear(Faction, ETWUnitClass::Banner, GetActorLocation(), 900.f))
		{
			Amount *= 0.85f;
		}
	}

	// свисток «Стойко!» и броня от знамени (тратится первой)
	if (GetBuff() == 1)
	{
		Amount *= 0.75f;
	}
	if (Armor > 0.f)
	{
		const float Absorb = FMath::Min(Armor, Amount);
		Armor -= Absorb;
		Amount -= Absorb;
		if (Amount <= 0.f)
		{
			HitFlinch = FlinchTime * 0.5f;
			return;
		}
	}

	HitFlinch = FlinchTime;
	if (!PendingImpulse.IsNearlyZero())
	{
		LastImpulse = PendingImpulse;
		PendingImpulse = FVector::ZeroVector;
	}
	else
	{
		const FVector Away = Attacker ? (GetActorLocation() - Attacker->GetActorLocation()).GetSafeNormal2D() : -GetActorForwardVector();
		const float Kick = (Attacker && Attacker->UnitClass == ETWUnitClass::Trapper) ? 1.7f : 1.f;
		LastImpulse = (Away * FMath::FRandRange(170.f, 290.f) + FVector(0.f, 0.f, FMath::FRandRange(20.f, 90.f))) * Kick;
	}
	if (bStoryImmortal)
	{
		Amount = FMath::Min(Amount, FMath::Max(0.f, Health - 1.f));   // сюжетный персонаж: ранен, но жив
	}
	Health -= Amount;
	if (Health <= 0.f)
	{
		Health = 0.f;
		// «В тылу врага»: часть смертельных попаданий — тяжёлое ранение (не от взрыва/картечи в упор, не у заражённых)
		if (Faction != ETWFaction::Infected && !bTurning && Amount < Stats.MaxHealth * 0.85f && FMath::FRand() < 0.4f)
		{
			EnterDowned(Attacker);
			return;
		}
		Die(Attacker);
		return;
	}

	HitDir = Attacker ? (GetActorLocation() - Attacker->GetActorLocation()).GetSafeNormal2D() : -GetActorForwardVector();

	// звук попадания и (иногда) вскрик
	if (ATWGameMode* GMh = GetGM())
	{
		const bool bGhoul = Faction == ETWFaction::Infected;
		GMh->PlaySfx(bGhoul ? PickRandom({ TEXT("S_HitGhoul0"), TEXT("S_HitGhoul1") }) : PickRandom({ TEXT("S_Hit0"), TEXT("S_Hit1"), TEXT("S_Hit2") }),
			GetActorLocation() + FVector(0, 0, 110), 0.55f, 0.1f);
		if (!bGhoul && PainCooldown <= 0.f && FMath::FRand() < 0.45f)
		{
			PainCooldown = FMath::FRandRange(3.f, 6.f);
			GMh->PlaySfx(PickRandom({ TEXT("S_Pain0"), TEXT("S_Pain1"), TEXT("S_Pain2"), TEXT("S_Pain3"), TEXT("S_Pain4"), TEXT("S_Pain5"), TEXT("S_Pain6"), TEXT("S_Pain7") }),
				GetActorLocation(), 0.7f, 0.05f);
		}
	}

	if (!Target.IsValid() && !bMoveOrder && Attacker && Attacker->IsAlive())
	{
		Target = Attacker;
	}
}

void ATWUnit::AddSuppression(float Amount)
{
	if (bDead)
	{
		return;
	}
	const float Before = Suppression;
	Suppression = FMath::Min(1.f, Suppression + Amount);
	if (Before < 0.6f && Suppression >= 0.6f)
	{
		if (ATWGameMode* GM = GetGM())
		{
			GM->GetBarks().Say(*GM, this, ETWBark::Suppressed);   // «Ложись!», «Прижали!»
		}
	}
}

void ATWUnit::Heal(float Amount)
{
	if (!bDead && !bDowned)
	{
		Health = FMath::Min(Stats.MaxHealth, Health + Amount);
	}
}

void ATWUnit::Die(ATWUnit* Killer, UAnimSequence* CorpsePose)
{
	if (bStoryImmortal)
	{
		Health = FMath::Max(Health, 1.f);
		return;
	}
	const bool bWasDowned = bDowned;
	if (CarryPhase != 0)
	{
		EndCarry(false);
	}
	bDowned = false;
	bCrawling = false;
	bBandaging = false;
	bFeeding = false;
	GetUpTimer = 0.f;
	FinishAnimTimer = 0.f;
	if (ATWUnit* P = Patient.Get())
	{
		P->StopTreatment(this);
	}
	if (ATWUnit* M = Meal.Get())
	{
		if (M->Feeder.Get() == this)
		{
			M->Feeder = nullptr;
		}
	}
	Patient = nullptr;
	Meal = nullptr;
	FinishTarget = nullptr;
	bRagdollLimp = bWasDowned;
	bDead = true;
	bDigging = false;
	bBraced = false;
	StopMoving();
	Target = nullptr;
	SetSelected(false);
	ClickBox->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	// каждая смерть немного своя: темп падения, разворот, отброс от убийцы
	DeathRate = FMath::FRandRange(0.8f, 1.25f);
	Body->SetRelativeLocation(FVector::ZeroVector);
	if (CorpsePose)
	{
		PlayLockedStoryPose(CorpsePose, true);
		FreezeRagdoll(CorpsePose);
	}
	else
	{
		if (!bWasDowned)
		{
			UpdateAnimation(0.f);   // анимация смерти: цель для «мышц» регдолла (и запасной вариант без физики)
		}
		StartRagdoll();
	}
	if (CorpsePose && !Killer)
	{
		SetLifeSpan(0.f);   // тело было здесь до начала сцены
		return;
	}

	if (ATWGameMode* GM = GetGM())
	{
		GM->OnUnitKilled(this, Killer);
		if (Faction == ETWFaction::Infected)
		{
			GM->PlaySfx(TEXT("S_GhoulDeath"), GetActorLocation(), 0.8f, 0.1f);
		}
		else
		{
			GM->PlaySfx(PickRandom({ TEXT("S_Hit0"), TEXT("S_Hit1"), TEXT("S_Hit2") }), GetActorLocation() + FVector(0, 0, 110), 0.6f, 0.1f);
			GM->PlaySfx(PickRandom({ TEXT("S_DeathV0"), TEXT("S_DeathV1"), TEXT("S_DeathV2"), TEXT("S_DeathV3"),
				TEXT("S_DeathV4"), TEXT("S_DeathV5"), TEXT("S_DeathV6"), TEXT("S_DeathV7") }), GetActorLocation(), bWasDowned ? 0.5f : 0.75f, 0.04f);
		}
	}
	SetLifeSpan(120.f);   // тела остаются на поле боя
}


// Заражение


void ATWUnit::ReceiveBite(ATWUnit* Biter, float Damage, float Infect)
{
	if (bDead || (bDowned && bStoryImmortal))
	{
		return;
	}
	// поднятый щит спереди: гуль не дотягивается (только с боков/сзади)
	if (UnitClass == ETWUnitClass::Shield && Biter && !bDowned)
	{
		const float Dot = FVector::DotProduct(GetActorForwardVector(), (Biter->GetActorLocation() - GetActorLocation()).GetSafeNormal2D());
		if (Dot > 0.35f)
		{
			if (ATWGameMode* GMb = GetGM())
			{
				GMb->PlaySfx(TEXT("S_ShieldHit1"), GetActorLocation() + GetActorForwardVector() * 45.f + FVector(0, 0, 110), 0.6f, 0.15f);
			}
			return;
		}
	}
	// знаменосец в латах: один гуль не прокусывает — заражает, только если вцепились двое и больше
	if (UnitClass == ETWUnitClass::Banner && Biter)
	{
		int32 Ghouls = 0;
		if (ATWGameMode* GMb = GetGM())
		{
			for (const ATWUnit* O : GMb->GetUnits())
			{
				if (O && O->IsAlive() && O->Faction == ETWFaction::Infected && FVector::DistSquared2D(O->GetActorLocation(), GetActorLocation()) < 170.f * 170.f)
				{
					++Ghouls;
				}
			}
		}
		if (Ghouls < 2)
		{
			Infect = 0.f;
			Damage *= 0.5f;
			if (ATWGameMode* GMb = GetGM())
			{
				GMb->PlaySfx(TEXT("S_ShieldHit0"), GetActorLocation() + FVector(0, 0, 110), 0.7f, 0.12f);
			}
		}
	}
	if (Infect > 0.f)
	{
		if (ATWGameMode* GMb = GetGM())
		{
			const FVector At = GetActorLocation() + FVector(0, 0, 125);
			GMb->PlaySfx(TEXT("S_Blunt2"), At, 0.52f, 0.1f);
			GMb->AddEffect(ETWFx::Blood, At, 35.f, 0.5f);
		}
	}
	TakeHit(Damage, Biter);
	if (bDead || Faction == ETWFaction::Infected)
	{
		return;
	}
	Suppression = 1.f;
	Infection = FMath::Min(1.f, Infection + Infect);
	if (Infection >= 1.f && !bTurning)
	{
		BeginTurning();
	}
}

void ATWUnit::BeginTurning()
{
	if (bTurning || bDead || Faction == ETWFaction::Infected || bStoryImmortal)
	{
		return;
	}
	bTurning = true;
	TurnTimer = 10.f;
	if (ATWGameMode* GMp = GetGM())
	{
		GMp->AddPing(Faction, GetActorLocation() + FVector(0, 0, 120), TEXT("I_StTurn"), FLinearColor::White, 4.f);
	}
	if (ATWGameMode* GM = GetGM())
	{
		GM->PushNotice(Faction, FString::Printf(TEXT("%s заражён! Обратится через 10 с   [Пробел — показать]"), TW::ClassName(UnitClass)),
			GetActorLocation(), true);
		GM->GetBarks().FriendReacts(*GM, this, ETWBark::Turning);
	}
}

void ATWUnit::SetMaskVisible(bool bOn)
{
	if (!Body->GetSkeletalMeshAsset() || Faction == ETWFaction::Infected)
	{
		return;
	}
	const FName Bone(FString(TEXT("G_")) + Visual.BoneSuffix);
	bOn ? Body->UnHideBoneByName(Bone) : Body->HideBoneByName(Bone, EPhysBodyOp::PBO_None);
}

void ATWUnit::UpdateGas(float DeltaSeconds)
{
	TW_PERF(GasInf);
	if (Faction == ETWFaction::Infected || bDead)
	{
		return;
	}
	ATWGameMode* GM = GetGM();
	if (!GM)
	{
		return;
	}
	GasCheck -= DeltaSeconds;
	if (GasCheck <= 0.f)
	{
		GasCheck = 0.25f;
		GasHere = GM->GasAt(GetActorLocation(), &GasEdge);
	}
	const bool bThreat = GasHere > 0.01f || GasEdge < 260.f;
	NoGasTime = bThreat ? 0.f : NoGasTime + DeltaSeconds;

	// надеть / снять: маска появляется на лице, когда рука прижала её (45% анимации)
	if (MaskAnimTimer > 0.f)
	{
		MaskAnimTimer -= DeltaSeconds;
		const float K = 1.f - FMath::Max(0.f, MaskAnimTimer) / MaskAnimLen;
		if (bMaskGoal && !bMaskOn && K >= 0.45f)
		{
			bMaskOn = true;
			SetMaskVisible(true);
		}
		else if (!bMaskGoal && bMaskOn && K >= 0.4f)
		{
			bMaskOn = false;
			SetMaskVisible(false);
		}
	}
	else if (!bNativeMask && !bDowned && GetUpTimer <= 0.f && FinishAnimTimer <= 0.f && ShieldTransTimer <= 0.f)
	{
		// приказ игрока (кнопка M)
		const bool bPlayerUnit = Faction == GM->GetPlayerFaction();
		if (MaskRequest >= 0)
		{
			const bool bWant = MaskRequest == 1;
			MaskRequest = -1;
			if (bWant != bMaskOn)
			{
				bMaskGoal = bWant;
				MaskAnimLen = MaskAnimTimer = bWant ? MaskOnTime : MaskOffTime;
				CurrentAnimKey.Reset();
				NoGasTime = 0.f;
			}
		}
		else if (bThreat && !bMaskOn)
		{
			bMaskGoal = true;
			MaskAnimLen = MaskAnimTimer = MaskOnTime;
			CurrentAnimKey.Reset();   // надевает на месте (путь не сбрасывается — после маски пойдёт дальше)
			GM->GetBarks().Say(*GM, this, ETWBark::Gas);   // «Газы!»
		}
		else if (!bThreat && bMaskOn && NoGasTime > 8.f && !bPlayerUnit)   // свои снимают только по приказу (маска режет меткость)
		{
			bMaskGoal = false;
			MaskAnimLen = MaskAnimTimer = MaskOffTime;
			CurrentAnimKey.Reset();
		}
	}

	// отравление: без маски (или с выработанным фильтром) — заражение, кашель; итог — обращение в гуля
	if (GasHere > 0.01f && !bTurning)
	{
		if (bMaskOn)
		{
			MaskFilter = FMath::Max(0.f, MaskFilter - DeltaSeconds);
		}
		const float Rate = (bMaskOn && MaskFilter > 0.f) ? 0.f : (bMaskOn ? GasRate * 0.35f : GasRate);
		if (Rate > 0.f)
		{
			Infection = FMath::Min(1.f, Infection + Rate * GasHere * DeltaSeconds);
			Suppression = FMath::Max(Suppression, 0.35f);
			CoughTimer -= DeltaSeconds;
			if (CoughTimer <= 0.f)
			{
				CoughTimer = FMath::FRandRange(2.2f, 3.8f);   // приступ (3 толчка, ~1.8 с), в маске — глухо
				GM->PlaySfx(bMaskOn ? PickRandom({ TEXT("S_CoughM0"), TEXT("S_CoughM1"), TEXT("S_CoughM2"), TEXT("S_CoughM3") })
					: PickRandom({ TEXT("S_Cough0"), TEXT("S_Cough1"), TEXT("S_Cough2"), TEXT("S_Cough3") }), GetActorLocation() + FVector(0, 0, 150), 0.7f, 0.08f);
				if (FMath::FRand() < 0.25f)
				{
					GM->GetBarks().Say(*GM, this, bDowned ? ETWBark::Wounded : ETWBark::GasChoke);   // «Не могу… дышать…»
				}
			}
			if (Infection >= 1.f)
			{
				BeginTurning();
			}
		}
	}
}

void ATWUnit::UpdateInfection(float DeltaSeconds)
{
	TW_PERF(GasInf);
	if (!bTurning || bDead)
	{
		return;
	}
	TurnTimer -= DeltaSeconds;
	if (TurnTimer <= 0.f)
	{
		if (ATWGameMode* GM = GetGM())
		{
			GM->ConvertToInfected(this);
		}
	}
}


// Раненые, медик, гуль над телом, добивание («В тылу врага»)


void ATWUnit::EnterDowned(ATWUnit* Attacker, bool bWaitForMedic)
{
	if (bStoryImmortal)
	{
		Health = FMath::Max(Health, 1.f);
		return;
	}
	bDowned = true;
	bWaitingForMedicInPlace = bWaitForMedic;
	if (ATWGameMode* GMp = GetGM(); GMp && !bWaitForMedic)
	{
		GMp->AddPing(Faction, GetActorLocation() + FVector(0, 0, 90), TEXT("I_EvDown"), FLinearColor::White, 3.f);
	}
	bCrawling = false;
	DownedTime = bWaitForMedic ? FallTime : 0.f;
	Health = 1.f;
	bDragDone = false;
	if (CarryPhase != 0)
	{
		EndCarry(false);   // сам упал — уронил того, кого нёс
	}
	BleedLeft = BleedTime * FMath::FRandRange(0.8f, 1.15f);
	CrawlLeft = FMath::FRandRange(200.f, 520.f);
	CrawlDir = FVector::ZeroVector;
	CryTimer = FallTime + FMath::FRandRange(0.4f, 1.4f);
	TreatTime = 0.f;
	Caretaker = nullptr;
	Feeder = nullptr;
	FinishClaim = nullptr;

	StopMoving();
	Target = nullptr;
	bForcedTarget = false;
	bMoveOrder = false;
	bBraced = false;
	bDigging = false;
	bAiming = false;
	bSeekingCover = false;
	bInCover = false;
	AttackAnimTimer = 0.f;
	StanceTimer = 0.f;
	HitFlinch = 0.f;
	if (ATWUnit* P = Patient.Get())
	{
		P->StopTreatment(this);
	}
	Patient = nullptr;
	bBandaging = false;
	FinishTarget = nullptr;
	FinishAnimTimer = 0.f;
	SetSelected(false);
	Body->SetRelativeLocation(FVector::ZeroVector);

	// лицом к стрелку: падает навзничь — от него
	if (Attacker)
	{
		const FVector To = (Attacker->GetActorLocation() - GetActorLocation()).GetSafeNormal2D();
		if (!To.IsNearlyZero())
		{
			SetActorRotation(FRotator(0.f, To.Rotation().Yaw, 0.f));
		}
	}

	if (ATWGameMode* GM = GetGM(); GM && !bWaitForMedic)
	{
		GM->PlaySfx(PickRandom({ TEXT("S_Pain0"), TEXT("S_Pain1"), TEXT("S_Pain2"), TEXT("S_Pain3"), TEXT("S_Pain4"), TEXT("S_Pain5"), TEXT("S_Pain6"), TEXT("S_Pain7") }),
			GetActorLocation(), 0.8f, 0.05f);
		GM->PushNotice(Faction, FString::Printf(TEXT("%s тяжело ранен — нужен медик!   [Пробел — показать]"), TW::ClassName(UnitClass)), GetActorLocation(), false);
	}
	CurrentAnimKey.Reset();
	UpdateAnimation(0.f);
	if (bWaitForMedic)
	{
		// This casualty was already on the ground before the squad arrived.
		if (UTWAnimInstance* Anim = GetAnimInst(); Anim && Anim->GetCurrent())
		{
			Anim->Play(Anim->GetCurrent(), true, 0.f);
		}
	}
}

float ATWUnit::GetTreat01() const
{
	return Caretaker.IsValid() ? FMath::Clamp(TreatTime / (bDowned ? BandageTime : PatchTime), 0.f, 1.f) : 0.f;
}

bool ATWUnit::NeedsMedic() const
{
	if (bDead || bTurning || Faction == ETWFaction::Infected)
	{
		return false;
	}
	return bDowned || (GetUpTimer <= 0.f && (Health < Stats.MaxHealth * 0.75f || (Infection > 0.f && GasHere <= 0.01f)));
}

bool ATWUnit::TryStartTreatment(ATWUnit* Medic)
{
	if (bDead || Feeder.IsValid() || !Medic || !NeedsMedic())
	{
		return false;
	}
	if (Caretaker.IsValid() && Caretaker.Get() != Medic && Caretaker->IsActive())
	{
		return false;
	}
	if (Caretaker.Get() != Medic)
	{
		TreatTime = 0.f;
	}
	Caretaker = Medic;
	bCrawling = false;
	return true;
}

void ATWUnit::BindToStoryLitter()
{
	if (!bDowned || !Grid.IsValid())
	{
		return;
	}
	const FIntPoint Cell = Grid->WorldToCell(GetActorLocation());
	for (const ATWDigGrid::FTWProp& Prop : Grid->GetProps())
	{
		const FVector Center = Grid->GetActorLocation() + Prop.Pos;
		if (Prop.Type != ATWDigGrid::PropFieldLitter || Grid->WorldToCell(Center) != Cell)
		{
			continue;
		}
		FRotator Rotation(0.f, Prop.Yaw, 0.f);
		if (FVector::DotProduct(Rotation.Vector(), GetActorForwardVector()) < 0.f)
		{
			Rotation.Yaw += 180.f;
		}
		SetActorLocationAndRotation(Center + FVector(0, 0, 2.5f), Rotation);
		bStoryFieldLitter = true;
		DownedTime = FallTime;
		return;
	}
	UE_LOG(LogTemp, Warning, TEXT("TWStory: no field litter under %s at cell %s"), *GetName(), *Cell.ToString());
}

void ATWUnit::ReviveFromWounds()
{
	if (!bDowned || bDead)
	{
		return;
	}
	bDowned = false;
	bCrawling = false;
	Caretaker = nullptr;
	FinishClaim = nullptr;
	TreatTime = 0.f;
	Health = Stats.MaxHealth * 0.45f;
	Suppression = 0.f;
	GetUpTimer = bStoryFieldLitter ? 0.f : GetUpTime;
	CurrentAnimKey.Reset();
}

bool ATWUnit::TryStartFeeding(ATWUnit* Ghoul)
{
	if (!bDowned || bStoryImmortal || !Ghoul || (Feeder.IsValid() && Feeder.Get() != Ghoul && Feeder->IsAlive()))
	{
		return false;
	}
	Feeder = Ghoul;
	bCrawling = false;
	return true;
}

bool ATWUnit::ApproachPoint(const FVector& Where, float Reach, float DeltaSeconds)
{
	const FVector Loc = GetActorLocation();
	const float Dist = FVector::Dist2D(Loc, Where);
	if (Dist < 260.f && Grid.IsValid() && Grid->WaitForStoryDoor(Loc, Where))
	{
		FaceTowards(Where, DeltaSeconds);
		return false;
	}
	if (Dist <= Reach)
	{
		StopMoving();
		return true;
	}
	if (!Grid.IsValid())
	{
		return false;
	}
	if (Dist < 260.f)
	{
		// последние метры — напрямую, без сетки (центр клетки может быть дальше цели)
		StopMoving();
		const FVector Dir = (Where - Loc).GetSafeNormal2D();
		const FVector NewLoc = Loc + Dir * FMath::Min(Stats.MoveSpeed * DeltaSeconds, Dist - Reach + 1.f);
		if (Grid->IsOpen(Grid->WorldToCell(NewLoc)))
		{
			SetActorLocation(NewLoc);
			bDirectMove = true;
		}
		FaceTowards(Where, DeltaSeconds);
		return false;
	}
	RepathTimer -= DeltaSeconds;
	if (RepathTimer <= 0.f || Path.Num() == 0)
	{
		RepathTimer = 0.5f;
		SetPathTo(Grid->WorldToCell(Where));
	}
	return false;
}

void ATWUnit::UpdateDowned(float DeltaSeconds)
{
	DownedTime += DeltaSeconds;
	ATWGameMode* GM = GetGM();

	if (Feeder.IsValid() && !Feeder->IsAlive())
	{
		Feeder = nullptr;
	}
	if (Caretaker.IsValid() && (!Caretaker->IsActive() || Caretaker->Patient.Get() != this))
	{
		Caretaker = nullptr;
		TreatTime = 0.f;
	}
	if (CarriedBy.IsValid() && (!CarriedBy->IsActive() || CarriedBy->CarryVictim.Get() != this))
	{
		CarriedBy = nullptr;   // несущий упал или бросил — лежит где оставили
		CarriedAnimKey.Reset();
		CurrentAnimKey.Reset();
	}
	const bool bTreated = Caretaker.IsValid();
	const bool bHeld = bWaitingForMedicInPlace || bStoryFieldLitter || bTreated || Feeder.IsValid() || bTurning || IsFinisherNear() || CarriedBy.IsValid();

	// кровотечение: без медика — минута с небольшим (на руках у товарища — вдвое медленнее)
	if (!bTreated && !bStoryImmortal)
	{
		BleedLeft -= DeltaSeconds * (CarriedBy.IsValid() ? 0.5f : 1.f);
		if (BleedLeft <= 0.f)
		{
			Health = 0.f;
			Die(nullptr);
			return;
		}
	}

	// стоны и крики: «Санитар!», «Мама…»; когда жрут — кричит без перерыва
	CryTimer -= DeltaSeconds;
	if (CryTimer <= 0.f && GM && DownedTime > FallTime + 0.3f)
	{
		if (Feeder.IsValid())
		{
			CryTimer = FMath::FRandRange(1.1f, 1.9f);
			GM->PlaySfx(PickRandom({ TEXT("S_Pain0"), TEXT("S_Pain1"), TEXT("S_Pain2"), TEXT("S_Pain3"), TEXT("S_Pain4"), TEXT("S_Pain5"), TEXT("S_Pain6"), TEXT("S_Pain7") }),
				GetActorLocation(), 0.85f, 0.08f);
		}
		else
		{
			CryTimer = FMath::FRandRange(6.f, 13.f);
			if (!bTreated && !bTurning && !GM->GetBarks().Say(*GM, this, ETWBark::Wounded) && FMath::FRand() < 0.5f)
			{
				GM->PlaySfx(PickRandom({ TEXT("S_Pain0"), TEXT("S_Pain1"), TEXT("S_Pain2"), TEXT("S_Pain3") }), GetActorLocation(), 0.55f, 0.06f);
			}
		}
	}

	// ползёт к своим: немного покорчившись, несколько метров головой вперёд
	bCrawling = false;
	if (bHeld || DownedTime < FallTime + 1.6f || CrawlLeft <= 0.f || !Grid.IsValid() || !GM)
	{
		return;
	}
	const FVector Loc = GetActorLocation();
	if (CrawlDir.IsNearlyZero())
	{
		// цель: ближайший свой медик, иначе ближайший свой боец, иначе база
		FVector Goal = Grid->CellToWorld(Grid->GetBaseCell(Faction));
		float BestSq = 4000.f * 4000.f;
		bool bMedic = false;
		for (const ATWUnit* O : GM->GetUnits())
		{
			if (!O || O == this || !O->IsActive() || O->Faction != Faction)
			{
				continue;
			}
			const bool bIsMedic = O->UnitClass == ETWUnitClass::Medic;
			const float D = FVector::DistSquared2D(O->GetActorLocation(), Loc);
			if ((bIsMedic && (!bMedic || D < BestSq)) || (!bMedic && !bIsMedic && D < BestSq))
			{
				BestSq = D;
				Goal = O->GetActorLocation();
				bMedic = bIsMedic;
			}
		}
		// голова лежит позади (упал навзничь) — ползёт в ту сторону, но поворачивает к цели не больше чем на 55°
		const FVector Back = -GetActorForwardVector();
		FVector ToGoal = (Goal - Loc).GetSafeNormal2D();
		if (ToGoal.IsNearlyZero())
		{
			ToGoal = Back;
		}
		const float Angle = FMath::RadiansToDegrees(FMath::Atan2(FVector::CrossProduct(Back, ToGoal).Z, FVector::DotProduct(Back, ToGoal)));
		CrawlDir = Back.RotateAngleAxis(FMath::Clamp(Angle, -55.f, 55.f), FVector::UpVector);
	}
	const float Step = CrawlSpeed * DeltaSeconds;
	FVector NewLoc = Loc + CrawlDir * Step;
	if (!Grid->IsOpen(Grid->WorldToCell(NewLoc + CrawlDir * 40.f)))
	{
		// упёрся в стену — пробует обползти, иначе остаётся лежать
		bool bFound = false;
		for (const float Turn : { 40.f, -40.f, 75.f, -75.f })
		{
			const FVector D = CrawlDir.RotateAngleAxis(Turn, FVector::UpVector);
			if (Grid->IsOpen(Grid->WorldToCell(Loc + D * (Step + 40.f))))
			{
				CrawlDir = D;
				bFound = true;
				break;
			}
		}
		if (!bFound)
		{
			CrawlLeft = 0.f;
			return;
		}
		NewLoc = Loc + CrawlDir * Step;
	}
	SetActorLocation(NewLoc);
	CrawlLeft -= Step;
	bCrawling = true;
	// тело разворачивается по ходу постепенно: ноги назад, голова вперёд
	const FRotator Want(0.f, (-CrawlDir).Rotation().Yaw, 0.f);
	SetActorRotation(FMath::RInterpTo(GetActorRotation(), Want, DeltaSeconds, 1.5f));
}

bool ATWUnit::UpdateMedicWork(float DeltaSeconds)
{
	// Медик лечит руками, а не издалека: подходит к раненому, лежачего перевязывает на коленях,
	// стоящему бинтует руку. Лежачие важнее; приказ игрока важнее всего.
	ATWGameMode* GM = GetGM();
	if (!GM)
	{
		return false;
	}
	ATWUnit* P = Patient.Get();
	if (CarryPhase != 0 && (bMoveOrder || bForcedTarget || !P || CarryVictim.Get() != P))
	{
		EndCarry(false);
	}
	if (bMoveOrder || bForcedTarget)
	{
		if (P)
		{
			P->StopTreatment(this);
		}
		Patient = nullptr;
		bBandaging = false;
		return false;
	}
	if (P && (!P->NeedsMedic() || P->IsBeingEaten() || (P->Caretaker.IsValid() && P->Caretaker.Get() != this && P->Caretaker->IsActive())))
	{
		P->StopTreatment(this);
		Patient = nullptr;
		bBandaging = false;
		P = nullptr;
	}
	if (!P)
	{
		bBandaging = false;
		PatientSearch -= DeltaSeconds;
		if (PatientSearch > 0.f)
		{
			return false;
		}
		PatientSearch = 0.6f;
		ATWUnit* BestDown = nullptr;
		ATWUnit* BestUp = nullptr;
		float DownSq = 1900.f * 1900.f, UpSq = 1500.f * 1500.f;
		for (ATWUnit* O : GM->GetUnits())
		{
			if (!O || O == this || O->Faction != Faction || !O->NeedsMedic() || O->IsBeingEaten())
			{
				continue;
			}
			if (O->Caretaker.IsValid() && O->Caretaker.Get() != this && O->Caretaker->IsActive())
			{
				continue;
			}
			bool bTaken = false;
			for (const ATWUnit* M : GM->GetUnits())
			{
				if (M && M != this && M->IsActive() && M->Patient.Get() == O)
				{
					bTaken = true;
					break;
				}
			}
			if (bTaken)
			{
				continue;
			}
			const float D = FVector::DistSquared2D(O->GetActorLocation(), GetActorLocation());
			if (O->IsDowned() && D < DownSq)
			{
				DownSq = D;
				BestDown = O;
			}
			else if (!O->IsDowned() && D < UpSq)
			{
				UpSq = D;
				BestUp = O;
			}
		}
		P = BestDown ? BestDown : BestUp;
		if (!P)
		{
			return false;
		}
		Patient = P;
		Target = nullptr;
		if (P->IsDowned() && DownSq > 450.f * 450.f)
		{
			GM->GetBarks().Say(*GM, this, ETWBark::MedicGo);   // «Держись! Иду!»
		}
	}

	const FVector PL = P->GetActorLocation();
	const bool bDown = P->IsDowned();
	const float Reach = bDown ? 72.f : 78.f;
	if (bBandaging && FVector::Dist2D(PL, GetActorLocation()) > Reach + 60.f)
	{
		bBandaging = false;   // стоящий отошёл — догнать и продолжить
		CurrentAnimKey.Reset();
	}
	const bool bFieldBandage = bDown && P->bWaitingForMedicInPlace && FindAnim(TEXT("Medic_FieldBandage"));
	const bool bFixedPatient = P->bStoryFieldLitter || (bDown && P->bWaitingForMedicInPlace);
	if (bDown && !bBandaging && !bFixedPatient && !P->bDragDone && UpdateMedicDrag(P, DeltaSeconds))
	{
		return true;   // сначала оттащить из-под огня, потом перевязывать
	}
	FVector CareTarget = PL;
	FVector KneelAt = PL;
	if (bFixedPatient)
	{
		CareTarget -= P->GetActorForwardVector() * (bFieldBandage ? 37.f : 22.f);
		const FVector Side = P->GetActorRightVector();
		const float KneelDistance = bFieldBandage ? 47.f : 56.f;
		KneelAt = CareTarget + Side * (FVector::DotProduct(GetActorLocation() - CareTarget, Side) >= 0.f ? KneelDistance : -KneelDistance);
	}
	if (!bBandaging)
	{
		const float ApproachTolerance = bFieldBandage ? 2.f : (bFixedPatient ? 5.f : Reach);
		if (!ApproachPoint(KneelAt, ApproachTolerance, DeltaSeconds))
		{
			return true;
		}
		if (!P->TryStartTreatment(this))
		{
			Patient = nullptr;
			return false;
		}
		bBandaging = true;
		CurrentAnimKey.Reset();
		if (P->bWaitingForMedicInPlace && FParse::Param(FCommandLine::Get(), TEXT("twstorycapture")))
		{
			UE_LOG(LogTemp, Log, TEXT("TWFieldAid begin medic=\"%s\" patient=\"%s\" distance=%.1f hp=%.3f t=%.3f"),
				*GetStoryName(), *P->GetStoryName(), FVector::Dist2D(GetActorLocation(), PL), P->GetHealth01(), GetWorld()->GetTimeSeconds());
		}
		if (P->TreatTime <= 0.f)
		{
			GM->GetBarks().Say(*GM, this, ETWBark::Heal);   // «Держись, сейчас перевяжу.»
		}
	}
	FaceTowards(CareTarget, DeltaSeconds);
	P->TreatTime += DeltaSeconds;
	if (P->TreatTime >= (bDown ? BandageTime : PatchTime))
	{
		if (bDown)
		{
			P->ReviveFromWounds();
			P->CureInfection(0.5f);
			if (P->bWaitingForMedicInPlace && FParse::Param(FCommandLine::Get(), TEXT("twstorycapture")))
			{
				UE_LOG(LogTemp, Log, TEXT("TWFieldAid healed medic=\"%s\" patient=\"%s\" distance=%.1f hp=%.3f t=%.3f"),
					*GetStoryName(), *P->GetStoryName(), FVector::Dist2D(GetActorLocation(), PL), P->GetHealth01(), GetWorld()->GetTimeSeconds());
			}
		}
		else
		{
			P->Heal(P->Stats.MaxHealth * 0.6f);
			P->CureInfection(1.f);
			P->Caretaker = nullptr;
			P->TreatTime = 0.f;
			if (FMath::FRand() < 0.4f)
			{
				GM->GetBarks().Say(*GM, P, ETWBark::Thanks);
			}
		}
		Patient = nullptr;
		bBandaging = false;
		CurrentAnimKey.Reset();
	}
	return true;
}

bool ATWUnit::UpdateFeeding(float DeltaSeconds)
{
	ATWGameMode* GM = GetGM();
	if (!GM || !Grid.IsValid())
	{
		return false;
	}
	ATWUnit* M = Meal.Get();
	if (M && (!M->IsDowned() || M->IsStoryImmortal() || (M->Feeder.IsValid() && M->Feeder.Get() != this && M->Feeder->IsAlive())))
	{
		if (M->Feeder.Get() == this)
		{
			M->Feeder = nullptr;
		}
		Meal = nullptr;
		bFeeding = false;
		M = nullptr;
	}
	if (!M)
	{
		bFeeding = false;
		FeedTime = 0.f;
		PatientSearch -= DeltaSeconds;
		if (PatientSearch > 0.f)
		{
			return false;
		}
		PatientSearch = 0.5f;
		// учуял кровь: раненый рядом важнее живых
		float BestSq = 1100.f * 1100.f;
		for (ATWUnit* O : GM->GetUnits())
		{
			if (!O || !O->IsDowned() || O->IsStoryImmortal() || O->Faction == ETWFaction::Infected || O->bTurning
				|| (O->Feeder.IsValid() && O->Feeder.Get() != this && O->Feeder->IsAlive()))
			{
				continue;
			}
			const float D = FVector::DistSquared2D(O->GetActorLocation(), GetActorLocation());
			if (D < BestSq && Grid->HasLineOfSight(GetActorLocation(), O->GetActorLocation()))
			{
				BestSq = D;
				M = O;
			}
		}
		if (!M)
		{
			return false;
		}
		Meal = M;
		Target = nullptr;
	}

	const FVector ML = M->GetActorLocation();
	if (!bFeeding)
	{
		if (!ApproachPoint(ML, 78.f, DeltaSeconds))
		{
			return true;
		}
		if (!M->TryStartFeeding(this))
		{
			Meal = nullptr;
			return false;
		}
		bFeeding = true;
		FeedTime = 0.f;
		FeedFx = 0.f;
		CurrentAnimKey.Reset();
		GM->PlaySfx(TEXT("S_Bite"), ML, 1.f, 0.1f);
		GM->GetBarks().FriendReacts(*GM, M, ETWBark::Eaten, 1400.f);   // «Его жрут! Огонь по твари!»
	}
	FaceTowards(ML, DeltaSeconds);
	FeedTime += DeltaSeconds;
	FeedFx -= DeltaSeconds;
	if (FeedFx <= 0.f)
	{
		FeedFx = FMath::FRandRange(0.45f, 0.9f);
		GM->AddEffect(ETWFx::Blood, ML + FVector(FMath::FRandRange(-25.f, 25.f), FMath::FRandRange(-25.f, 25.f), 30.f), 30.f, 0.6f);
		if (FMath::RandBool())
		{
			GM->PlaySfx(TEXT("S_Bite"), ML, 0.7f, 0.15f);
		}
	}
	if (FeedTime >= FeedDuration)
	{
		bFeeding = false;
		Meal = nullptr;
		M->Feeder = nullptr;
		if (FMath::FRand() < 0.5f)
		{
			// поднимется гулем
			M->Infection = 1.f;
			M->bTurning = true;
			M->TurnTimer = 4.f;
			GM->PushNotice(M->Faction, FString::Printf(TEXT("%s встаёт гулем!   [Пробел — показать]"), TW::ClassName(M->UnitClass)), ML, true);
		}
		else
		{
			M->Health = 0.f;
			M->Die(this);
		}
	}
	return true;
}

bool ATWUnit::IsFinisherNear() const
{
	const ATWUnit* F = FinishClaim.Get();
	return bDowned && F && F->IsActive() && F->FinishTarget.Get() == this
		&& FVector::DistSquared2D(F->GetActorLocation(), GetActorLocation()) < 340.f * 340.f;
}

bool ATWUnit::GetFinishStand(const ATWUnit* V, FVector& OutStand, FVector& OutFace, FVector& OutHit) const
{
	if (!V || !V->Body || !V->Body->GetSkeletalMeshAsset() || !Body->GetSkeletalMeshAsset() || !Grid.IsValid())
	{
		return false;
	}
	// куда приходится удар в осях добивающего (посчитано по анимациям *_Finish, chargen/anims_s41.py):
	// штык — 64 см вперёд, пистолет — ~1.1 м, ребро щита — 54 см (по голове), алебарда — 1.5 м и левее
	FVector2D Off(64.f, 12.f);
	bool bHead = false;
	if (FCString::Strcmp(Visual.AnimSet, TEXT("Pistol")) == 0) { Off = FVector2D(110.f, 15.f); }
	else if (FCString::Strcmp(Visual.AnimSet, TEXT("Shield")) == 0) { Off = FVector2D(54.f, -2.f); bHead = true; }
	else if (FCString::Strcmp(Visual.AnimSet, TEXT("Halberd")) == 0) { Off = FVector2D(150.f, -35.f); }
	Off *= Body->GetComponentScale().Z;
	const FVector Pel = V->Body->GetBoneLocation(TEXT("pelvis"));
	const FVector HeadP = V->Body->GetBoneLocation(TEXT("head"));
	OutHit = bHead ? HeadP : V->Body->GetBoneLocation(TEXT("chest"));
	FVector Axis = (HeadP - Pel).GetSafeNormal2D();
	if (Axis.IsNearlyZero())
	{
		Axis = -V->GetActorForwardVector();
	}
	const FVector N(-Axis.Y, Axis.X, 0.f);
	// со стороны, ближней к добивающему; если там стена — с другой
	const float Pref = FVector::DotProduct(GetActorLocation() - OutHit, N) >= 0.f ? 1.f : -1.f;
	for (const float Sd : { Pref, -Pref })
	{
		const FVector Face = -N * Sd;                         // смотрит на тело
		const FVector Right(-Face.Y, Face.X, 0.f);
		const FVector Stand = OutHit - Face * Off.X - Right * Off.Y;
		if (Grid->IsOpen(Grid->WorldToCell(Stand)) && Grid->IsOpen(Grid->WorldToCell((Stand + OutHit) * 0.5f)))
		{
			OutStand = FVector(Stand.X, Stand.Y, GetActorLocation().Z);
			OutFace = Face;
			return true;
		}
	}
	return false;
}

bool ATWUnit::UpdateFinishing(float DeltaSeconds)
{
	ATWGameMode* GM = GetGM();
	if (!GM || !Grid.IsValid())
	{
		return false;
	}
	if (FinishAnimTimer > 0.f)
	{
		const float Prev = FinishAnimTimer;
		FinishAnimTimer -= DeltaSeconds;
		ATWUnit* V = FinishTarget.Get();
		if (V && !bFinishPaired)
		{
			FaceTowards(V->GetActorLocation(), DeltaSeconds);
		}
		else if (bFinishPaired)
		{
			SetActorRotation(FRotator(0.f, FinishYaw, 0.f));   // стоит боком к телу — удар точно в грудь
		}
		if (Prev > FinishStrikeAt && FinishAnimTimer <= FinishStrikeAt && V && V->IsDowned())
		{
			FVector VL = V->GetActorLocation();
			if (bFinishPaired)
			{
				FVector Stand = FVector::ZeroVector, Face = FVector::ForwardVector, Hit = FVector::ZeroVector;
				if (GetFinishStand(V, Stand, Face, Hit))
				{
					VL = Hit - FVector(0, 0, 25.f);
					V->PendingImpulse = Face * 220.f + FVector(0, 0, -60.f);   // тело дёрнулось от удара
				}
			}
			const bool bShot = FCString::Strcmp(Visual.AnimSet, TEXT("Pistol")) == 0;
			if (bShot)
			{
				GM->PlaySfx(TEXT("S_Pistol"), GetActorLocation(), 0.85f, 0.06f);
				GM->AddEffect(ETWFx::Flash, GetMuzzleLocation(), 30.f, 0.08f);
			}
			else
			{
				GM->PlaySfx(PickRandom({ TEXT("S_Hit0"), TEXT("S_Hit1"), TEXT("S_Hit2") }), VL + FVector(0, 0, 30), 0.8f, 0.1f);
			}
			GM->AddEffect(ETWFx::Blood, VL + FVector(0, 0, 25), 34.f, 0.6f);
			V->TakeHit(1000.f, this);
		}
		if (FinishAnimTimer <= 0.f)
		{
			FinishTarget = nullptr;
			bFinishPaired = false;
		}
		return true;
	}
	if (Target.IsValid() || bMoveOrder || bForcedTarget || bDigging || bBraced)
	{
		FinishTarget = nullptr;
		return false;
	}
	ATWUnit* V = FinishTarget.Get();
	if (V && (!V->IsDowned() || V->IsClaimedForFinish(this) || V->IsBeingEaten() || V->bTurning))
	{
		FinishTarget = nullptr;
		V = nullptr;
	}
	if (!V)
	{
		FinishSearch -= DeltaSeconds;
		if (FinishSearch > 0.f)
		{
			return false;
		}
		FinishSearch = FMath::FRandRange(0.8f, 1.3f);
		// раненый враг совсем рядом и на виду — подойти и добить
		float BestSq = 800.f * 800.f;
		for (ATWUnit* O : GM->GetUnits())
		{
			if (!O || !O->IsDowned() || !TW::AreEnemies(Faction, O->Faction) || O->IsClaimedForFinish(this) || O->IsBeingEaten() || O->bTurning)
			{
				continue;
			}
			const float D = FVector::DistSquared2D(O->GetActorLocation(), GetActorLocation());
			if (D < BestSq && Grid->HasLineOfSight(GetActorLocation(), O->GetActorLocation()))
			{
				BestSq = D;
				V = O;
			}
		}
		if (!V)
		{
			return false;
		}
		FinishTarget = V;
		V->ClaimFinish(this);
	}
	// парное добивание: встать сбоку от лежащего так, чтобы удар этим оружием пришёлся в грудь (щитом — в голову)
	FVector Stand = FVector::ZeroVector, Face = FVector::ForwardVector, Hit = FVector::ZeroVector;
	const bool bPaired = FindAnim(FString(Visual.AnimSet) + TEXT("_Finish")) && GetFinishStand(V, Stand, Face, Hit);
	if (bPaired)
	{
		if (!ApproachPoint(Stand, 14.f, DeltaSeconds))
		{
			return true;
		}
	}
	else if (!ApproachPoint(V->GetActorLocation(), 105.f, DeltaSeconds))
	{
		return true;
	}
	// удар: штык (винтовка), выстрел в упор (пистолет), ребро щита, алебарда
	float Len = 1.0f, Strike = 0.42f;
	if (FCString::Strcmp(Visual.AnimSet, TEXT("Pistol")) == 0) { Len = 0.8f; Strike = 0.32f; }
	else if (FCString::Strcmp(Visual.AnimSet, TEXT("Shield")) == 0) { Len = bPaired ? 0.9f : 0.35f; Strike = bPaired ? 0.45f : 0.2f; }
	else if (FCString::Strcmp(Visual.AnimSet, TEXT("Halberd")) == 0) { Len = bPaired ? 1.0f : 0.8f; Strike = bPaired ? 0.5f : 0.55f; }
	FinishAnimTimer = Len;
	FinishStrikeAt = Len * (1.f - Strike);
	bFinishPaired = bPaired;
	CurrentAnimKey.Reset();
	StopMoving();
	{
		const FVector Ax = (V->Body->GetBoneLocation(TEXT("head")) - V->Body->GetBoneLocation(TEXT("pelvis"))).GetSafeNormal2D();
		UE_LOG(LogTemp, Log, TEXT("TWFinish: %s paired=%d set=%s dist_to_hit=%.0f stand_err=%.0f face_vs_body=%.0f deg"), *GetName(), bPaired ? 1 : 0, Visual.AnimSet,
			FVector::Dist2D(GetActorLocation(), Hit), bPaired ? FVector::Dist2D(GetActorLocation(), Stand) : -1.f,
			bPaired ? FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FMath::Abs(FVector::DotProduct(Face, Ax)), 0.f, 1.f))) : -1.f);
	}
	if (bPaired)
	{
		FinishYaw = Face.Rotation().Yaw;
		SetActorLocation(FVector(Stand.X, Stand.Y, GetActorLocation().Z));
		SetActorRotation(FRotator(0.f, FinishYaw, 0.f));
	}
	else
	{
		FaceTowards(V->GetActorLocation(), 1.f);
	}
	if (FMath::FRand() < 0.5f)
	{
		GM->GetBarks().Say(*GM, this, ETWBark::Finish);   // «Не мучайся.»
	}
	return true;
}


// Регдолл


void ATWUnit::StartRagdoll()
{
	USkeletalMesh* Mesh = Body->GetSkeletalMeshAsset();
	UPhysicsAsset* PA = TWRagdoll::GetOrBuild(Mesh);
	if (!PA)
	{
		return;
	}
	Body->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	Body->bEnableUpdateRateOptimizations = false;
	Body->SetPhysicsAsset(PA, true);
	Body->SetCollisionObjectType(ECC_PhysicsBody);
	Body->SetCollisionResponseToAllChannels(ECR_Ignore);
	Body->SetCollisionResponseToChannel(ECC_WorldStatic, ECR_Block);
	Body->SetCollisionEnabled(ECollisionEnabled::PhysicsOnly);
	Body->SetAllBodiesSimulatePhysics(true);
	Body->SetSimulatePhysics(true);
	Body->SetAllBodiesPhysicsBlendWeight(1.f);
	Body->WakeAllRigidBodies();
	if (!Body->IsSimulatingPhysics())
	{
		Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		return;
	}
	// мышцы: суставы тянутся к текущей анимации (смерть: колени подгибаются, корпус заваливается) и слабеют.
	// Умер лёжа (раненым) — без мышц: тело просто обмякает там, где лежало.
	if (!bRagdollLimp)
	{
		Body->bUpdateJointsFromAnimation = true;
		Body->SetAllMotorsAngularPositionDrive(true, true);
		Body->SetAllMotorsAngularDriveParams(MotorStrength, MotorDamping, 1.0e7f);
		bMotorsOn = true;
	}
	// толчок пули: верх тела сильнее, ноги почти на месте — человек опрокидывается, а не оседает столбом
	const FVector Imp = (LastImpulse.IsNearlyZero() ? -GetActorForwardVector() * 200.f : LastImpulse) * (bRagdollLimp ? 0.25f : 1.f);
	Body->AddImpulse(Imp, TEXT("chest"), true);
	Body->AddImpulse(Imp * 0.9f + FVector(0.f, 0.f, 25.f), TEXT("head"), true);
	Body->AddImpulse(Imp * 0.35f, TEXT("pelvis"), true);
	Body->AddImpulse(Imp * 0.6f, TEXT("upperarm_l"), true);
	Body->AddImpulse(Imp * 0.6f, TEXT("upperarm_r"), true);
	bRagdoll = true;
	RagdollTime = 0.f;
	StillTime = 0.f;
}

void ATWUnit::FreezeRagdoll(UAnimSequence* FinalSequence)
{
	bFrozen = true;
	USkeletalMesh* Mesh = Body->GetSkeletalMeshAsset();
	if (!Mesh)
	{
		return;
	}
	// копия позы без физики и анимации: тело остаётся лежать как упало
	UPoseableMeshComponent* P = NewObject<UPoseableMeshComponent>(this, TEXT("Corpse"));
	P->SetSkinnedAssetAndUpdate(Mesh);
	for (int32 Slot = 0; Slot < Body->GetNumMaterials(); ++Slot)
	{
		P->SetMaterial(Slot, Body->GetMaterial(Slot));
	}
	P->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	P->SetCastShadow(true);
	P->SetForcedLOD(1);                 // тело всегда в полной модели (без LOD-упрощения и LODBias)
	P->SetWorldTransform(Body->GetComponentTransform());
	P->RegisterComponent();
	P->AttachToComponent(Root, FAttachmentTransformRules::KeepWorldTransform);
	const FReferenceSkeleton& Ref = Mesh->GetRefSkeleton();
	TArray<FTransform> StoryPose;
	if (FinalSequence && FinalSequence->GetSkeleton())
	{
		// Scripted bodies can be placed while hidden in fog, before their mesh has evaluated a frame.
		const FReferenceSkeleton& ClipSkeleton = FinalSequence->GetSkeleton()->GetReferenceSkeleton();
		const FAnimExtractContext EndPose(static_cast<double>(FinalSequence->GetPlayLength()), false);
		StoryPose.Reserve(Ref.GetNum());
		for (int32 Bone = 0; Bone < Ref.GetNum(); ++Bone)
		{
			FTransform Local = Ref.GetRefBonePose()[Bone];
			const int32 TrackBone = ClipSkeleton.FindBoneIndex(Ref.GetBoneName(Bone));
			if (TrackBone != INDEX_NONE)
			{
				FinalSequence->GetBoneTransform(Local, FSkeletonPoseBoneIndex(TrackBone), EndPose, false);
			}
			const int32 Parent = Ref.GetParentIndex(Bone);
			StoryPose.Add(Local * (Parent == INDEX_NONE ? Body->GetComponentTransform() : StoryPose[Parent]));
		}
		// The shield fall has already settled on the floor. Freeze that exact pose.
		if (FinalSequence != FindAnim(TEXT("Ghoul_ShieldFall")))
		{
			const double Floor = GetActorLocation().Z;
			LowerStoryLimb(Ref, StoryPose, TEXT("upperarm_l"), TEXT("lowerarm_l"), Floor + 21.f);
			LowerStoryLimb(Ref, StoryPose, TEXT("upperarm_r"), TEXT("lowerarm_r"), Floor + 21.f);
			LowerStoryLimb(Ref, StoryPose, TEXT("lowerarm_l"), TEXT("hand_l"), Floor + 16.f);
			LowerStoryLimb(Ref, StoryPose, TEXT("lowerarm_r"), TEXT("hand_r"), Floor + 16.f);
			LowerStoryLimb(Ref, StoryPose, TEXT("calf_l"), TEXT("foot_l"), Floor + 15.f);
			LowerStoryLimb(Ref, StoryPose, TEXT("calf_r"), TEXT("foot_r"), Floor + 15.f);
		}
	}
	for (int32 i = 0; i < Ref.GetNum(); ++i)
	{
		const FName Name = Ref.GetBoneName(i);
		P->SetBoneTransformByName(Name, StoryPose.IsEmpty() ? Body->GetBoneTransform(i) : StoryPose[i], EBoneSpaces::WorldSpace);
	}
	for (int32 i = 0; i < Ref.GetNum(); ++i)
	{
		const FName Name = Ref.GetBoneName(i);
		if (Body->IsBoneHiddenByName(Name))
		{
			P->HideBoneByName(Name, EPhysBodyOp::PBO_None);
		}
	}
	Body->SetSimulatePhysics(false);
	Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Body->SetVisibility(false);
	Body->SetComponentTickEnabled(false);
	Corpse = P;
	// замер показал — в затяжном бою кадр дорожает на ~5 мс (TickActors + EndOfFrameUpdates) по мере
	// накопления трупов: застывшее тело каждый кадр тикало и пересылало кости на отрисовку. Поза уже применена —
	// через полсекунды выключаем тик трупа.
	TWeakObjectPtr<UPoseableMeshComponent> WeakP = P;
	FTimerHandle H;
	GetWorldTimerManager().SetTimer(H, FTimerDelegate::CreateWeakLambda(this, [WeakP]()
	{
		if (UPoseableMeshComponent* C = WeakP.Get())
		{
			C->SetComponentTickEnabled(false);
		}
	}), 0.5f, false);
}


// сюжет — мирные жители, подростки, анимации и перестановки по сценарию


void ATWUnit::SetCivilian(bool bOn)
{
	bCivilian = bOn;
	if (!bOn || !Body->GetSkeletalMeshAsset() || Faction == ETWFaction::Infected)
	{
		return;
	}
	// всё снаряжение всех классов (каски, маски, плащи, подсумки), повязка медика, эполеты — прочь; остаётся одежда
	for (const TCHAR* Suffix : GClassSuffixes)
	{
		for (const TCHAR* Prefix : { TEXT("H_"), TEXT("C_"), TEXT("P_"), TEXT("G_") })
		{
			Body->HideBoneByName(FName(FString(Prefix) + Suffix), EPhysBodyOp::PBO_None);
		}
	}
	for (const TCHAR* B : { TEXT("A_medic"), TEXT("TL_officer"), TEXT("TR_officer") })
	{
		Body->HideBoneByName(FName(B), EPhysBodyOp::PBO_None);
	}
	SetWeaponsHidden(true);
	Target = nullptr;
}

void ATWUnit::PlayScriptAnim(const FString& InKey, bool bLoop, float Blend)
{
	ScriptAnimBlend = Blend;
	ScriptAnim = (InKey == TEXT("none")) ? FString() : InKey;
	bScriptAnimLoop = bLoop;
	ScriptAnimLeft = 0.f;
	CurrentAnimKey.Reset();   // перезапустить даже ту же анимацию
}

void ATWUnit::PlayLockedStoryPose(UAnimSequence* Animation, bool bFinalFrame)
{
	if (UTWAnimInstance* Instance = GetAnimInst())
	{
		bLockedStoryPose = true;
		const float Blend = !bFinalFrame && Animation == FindAnim(TEXT("Ghoul_ShieldFall")) ? .08f : 0.f;
		Instance->Play(Animation, false, Blend, bFinalFrame ? Animation->GetPlayLength() : 0.f);
		Instance->SetRate(1.f);
		Body->TickAnimation(0.f, false);
		Body->RefreshBoneTransforms();
	}
}

void ATWUnit::SetStoryShadow(bool bOn, bool bWholeBody, float RevealSeconds)
{
	StoryShadowRevealLeft = StoryShadowRevealDuration = bOn ? 0.f : FMath::Max(RevealSeconds, 0.f);
	if (!bOn)
	{
		if (StoryShadowMaterial && StoryShadowRevealLeft == 0.f)
		{
			StoryShadowMaterial->SetScalarParameterValue(TEXT("ShadowStrength"), 0.f);
		}
		return;
	}

	if (!StoryShadowMaterial)
	{
		StoryShadowMaterial = MakeStoryCharacterMaterial(*Body);
	}
	if (!StoryShadowMaterial) { return; }
	StoryShadowMaterial->SetScalarParameterValue(TEXT("ShadowStrength"), 1.f);
	StoryShadowMaterial->SetScalarParameterValue(TEXT("WholeBody"), bWholeBody ? 1.f : 0.f);
	StoryShadowMaterial->SetVectorParameterValue(TEXT("HeadCenter"), Body->GetBoneLocation(TEXT("head")) + FVector(0, 0, 9));
}

void ATWUnit::StoryPlaceCorpse(const FString& Animation)
{
	bStoryImmortal = false;
	Health = 0.f;
	Die(nullptr, GetAnimInst() ? FindAnim(Animation) : nullptr);
}

bool ATWUnit::StartStoryShieldRescue(ATWUnit& Victim, ATWUnit* Witness)
{
	UAnimSequence* Fall = Witness ? Victim.FindAnim(TEXT("Ghoul_ShieldFall")) : nullptr;
	if (!Fall) Fall = Victim.FindAnim(TEXT("Death"));
	if (UnitClass != ETWUnitClass::Shield || !IsActive() || !Victim.IsActive() || !Grid.IsValid()
		|| !FindAnim(TEXT("Shield_Bash")) || (!Witness && !FindAnim(TEXT("Shield_Finish"))) || !Fall || !Victim.GetAnimInst())
	{
		return false;
	}
	const FVector At = Victim.GetActorLocation();
	const FVector Dir = (At - GetActorLocation()).GetSafeNormal2D();
	// The shield rim reaches 60 cm on frame 7.5 of the 15-frame source action.
	const float ContactGap = 60.f * Body->GetComponentScale().Z + 13.f * Victim.Body->GetComponentScale().Z;
	const FVector Stand = At - Dir * ContactGap;
	if (Dir.IsNearlyZero() || !Grid->IsOpen(Grid->WorldToCell(Stand)))
	{
		return false;
	}
	bStoryShieldWasPassive = bStoryPassive;
	ArriveFace = FVector::ZeroVector;
	bBraceOnArrive = false;
	SetStoryPassive(true);
	Victim.CommandStop();
	Victim.SetStoryPassive(true);
	PlayScriptAnim(TEXT("none"), false);
	StoryShieldVictim = &Victim;
	StoryShieldWitness = Witness;
	StoryShieldFall = Fall;
	StoryShieldPhase = EStoryShieldPhase::Close;
	StoryShieldLeft = 0.f;
	const float CloseTime = FMath::Clamp(FVector::Dist2D(GetActorLocation(), Stand) / 330.f, 0.14f, 0.7f);
	StartStoryTraverse(Stand, At, CloseTime, TEXT("Shield_Run"), false);
	return true;
}

void ATWUnit::TickStoryShieldRescue(float DeltaSeconds)
{
	const float Before = StoryShieldLeft;
	StoryShieldLeft -= DeltaSeconds;
	if (StoryShieldPhase == EStoryShieldPhase::Fall && !StoryShieldWitness.IsExplicitlyNull() && StoryShieldFall.IsValid())
	{
		// In the authored knockdown the hip lands at frame 24 of 42.
		const float RemainingAtLanding = StoryShieldFall->GetPlayLength() * (18.f / 42.f);
		if (Before > RemainingAtLanding && StoryShieldLeft <= RemainingAtLanding && StoryShieldVictim.IsValid())
		{
			if (ATWGameMode* GM = GetGM()) { GM->PlaySfx(TEXT("S_Land"), StoryShieldVictim->GetActorLocation(), 0.65f, 0.05f); }
		}
	}
	if (StoryShieldLeft > 0.f)
	{
		return;
	}
	ATWUnit* Victim = StoryShieldVictim.Get();
	UAnimSequence* Fall = StoryShieldFall.Get();
	ATWGameMode* GM = GetGM();
	if (StoryShieldPhase == EStoryShieldPhase::TurnToWitness)
	{
		if (ATWUnit* Witness = StoryShieldWitness.Get())
		{
			const FVector ToWitness = (Witness->GetActorLocation() - GetActorLocation()).GetSafeNormal2D();
			if (!ToWitness.IsNearlyZero())
			{
				const float TargetYaw = ToWitness.Rotation().Yaw;
				const float CurrentYaw = FMath::FixedTurn(GetActorRotation().Yaw, TargetYaw, 210.f * DeltaSeconds);
				SetActorRotation(FRotator(0.f, CurrentYaw, 0.f));
				if (FMath::Abs(FMath::FindDeltaAngleDegrees(CurrentYaw, TargetYaw)) > 0.1f) return;
			}
		}
		UE_LOG(LogTemp, Log, TEXT("TWStory: shield rescue facing witness"));
		StoryShieldPhase = EStoryShieldPhase::Recover;
	}
	if (!Victim || !Fall || !GM || StoryShieldPhase == EStoryShieldPhase::Recover)
	{
		SetStoryPassive(bStoryShieldWasPassive);
		bBraced = false;
		StoryShieldVictim.Reset();
		if (StoryShieldPhase != EStoryShieldPhase::Recover || !bStoryShieldWasPassive)
		{
			StoryShieldWitness.Reset();
		}
		StoryShieldPhase = EStoryShieldPhase::None;
		StoryShieldFall.Reset();
		PlayScriptAnim(TEXT("none"), false);
		return;
	}
	switch (StoryShieldPhase)
	{
	case EStoryShieldPhase::Close:
		PlayScriptAnim(TEXT("Shield_Bash"), false, 0.08f);
		StoryShieldLeft = FindAnim(TEXT("Shield_Bash"))->GetPlayLength() * 0.5f;
		StoryShieldPhase = EStoryShieldPhase::Bash;
		break;
	case EStoryShieldPhase::Bash:
		Victim->PlayLockedStoryPose(Fall, false);
		GM->PlaySfx(TEXT("S_ShieldBodyImpact"), Victim->GetActorLocation() + FVector(0, 0, 75), 0.9f, 0.025f);
		StoryShieldLeft = Fall->GetPlayLength();
		StoryShieldPhase = EStoryShieldPhase::Fall;
		break;
	case EStoryShieldPhase::Fall:
	{
		if (!StoryShieldWitness.IsExplicitlyNull())
		{
			Victim->SetStoryImmortal(false);
			Victim->Health = 0.f;
			Victim->Die(this, Fall);
			bBraced = false;
			ShieldTransTimer = 0.f;
			StoryShieldPhase = EStoryShieldPhase::TurnToWitness;
			ATWUnit* Witness = StoryShieldWitness.Get();
			const FVector Position = GetActorLocation();
			const FVector Direction = Witness ? Witness->GetActorLocation() - Position : FVector::ZeroVector;
			const float Angle = FMath::FindDeltaAngleDegrees(GetActorRotation().Yaw, Direction.Rotation().Yaw);
			const TCHAR* TurnKey = Angle < 0.f && !FMath::IsNearlyEqual(FMath::Abs(Angle), 180.f, .05f)
				? TEXT("Shield_TurnL") : TEXT("Shield_TurnR");
			if (UAnimSequence* Turn = FindAnim(TurnKey); Witness && Turn && FMath::Abs(Angle) >= 55.f)
			{
				StartStoryTraverse(Position, Witness->GetActorLocation(), Turn->GetPlayLength(), TurnKey, false, 0.f, true);
			}
			else
			{
				PlayScriptAnim(TEXT("Shield_Idle"), true, .22f);
			}
			UE_LOG(LogTemp, Log, TEXT("TWStory: shield rescue finish (single impact)"));
			break;
		}
		GM->PlaySfx(TEXT("S_Land"), Victim->GetActorLocation(), 0.65f, 0.05f);
		Victim->PlayLockedStoryPose(Fall, true);
		FVector Stand, Face, Hit;
		StoryShieldFinishYaw = GetActorRotation().Yaw;
		if (GetFinishStand(Victim, Stand, Face, Hit))
		{
			StoryShieldFinishYaw = Face.Rotation().Yaw;
			const float WalkTime = FMath::Max(0.14f, FVector::Dist2D(GetActorLocation(), Stand) / 175.f);
			StartStoryTraverse(Stand, Stand, WalkTime, TEXT("Shield_Walk"), false, 0.f, false, StoryShieldFinishYaw);
		}
		StoryShieldPhase = EStoryShieldPhase::Step;
		break;
	}
	case EStoryShieldPhase::Step:
		SetActorRotation(FRotator(0.f, StoryShieldFinishYaw, 0.f));
		PlayScriptAnim(TEXT("Shield_Finish"), false, 0.12f);
		StoryShieldLeft = FindAnim(TEXT("Shield_Finish"))->GetPlayLength() * 0.5f;
		StoryShieldPhase = EStoryShieldPhase::Finish;
		break;
	case EStoryShieldPhase::Finish:
		GM->PlaySfx(TEXT("S_Blunt1"), Victim->Body->GetBoneLocation(TEXT("head")), 0.85f, 0.05f);
		Victim->SetStoryImmortal(false);
		Victim->Health = 0.f;
		Victim->Die(this, Fall);
		// Let the planted recovery play out before giving control back to dialogue.
		StoryShieldLeft = FindAnim(TEXT("Shield_Finish"))->GetPlayLength() * 0.5f;
		StoryShieldPhase = EStoryShieldPhase::Recover;
		UE_LOG(LogTemp, Log, TEXT("TWStory: shield rescue finish"));
		break;
	default:
		break;
	}
}

void ATWUnit::SetBodyScale(float S)
{
	const float MaxScale = Faction == ETWFaction::Infected ? 2.5f : 1.5f;
	Body->SetRelativeScale3D(FVector(FMath::Clamp(S, 0.5f, MaxScale)));
}


// свои модели горожан (SK_Civ_*), сидение за столом/на кровати


bool ATWUnit::SetStoryLook(const FString& MeshName)
{
	if (MeshName.IsEmpty() || MeshName == TEXT("none"))
	{
		if (!LookAnimSet.IsEmpty())
		{
			LookAnimSet.Reset();
			StoryLookName.Reset();
			Anims.Reset();
			if (StoryShadowMaterial)
			{
				Body->EmptyOverrideMaterials();
				StoryShadowMaterial = nullptr;
			}
			SetupVisual();          // обратно модель и набор своего класса
		}
		return true;
	}
	const FTWVisualSet* V = TWLoadVisualSet(MeshName, FString(), TEXT("Civ"));
	if (!V || !V->Mesh.IsValid())
	{
		UE_LOG(LogTemp, Warning, TEXT("TWStory: нет модели %s — остаётся модель класса"), *MeshName);
		return false;
	}
	Body->SetSkeletalMeshAsset(V->Mesh.Get());
	BindCharacterAtlas(*Body);
	if (!Cast<UTWAnimInstance>(Body->GetAnimInstance()))
	{
		Body->SetAnimInstanceClass(UTWAnimInstance::StaticClass());
	}
	Anims.Reset();
	for (const TPair<FString, TWeakObjectPtr<UAnimSequence>>& A : V->Anims)
	{
		Anims.Add(A.Key, A.Value.Get());
	}
	LookAnimSet = TEXT("Civ");
	StoryLookName = MeshName;
	const bool bMother = MeshName.EndsWith(TEXT("_rmom"));
	const bool bSofia = MeshName.EndsWith(TEXT("_girl")) || MeshName.EndsWith(TEXT("_woman_c"));
	if (const ATWGameMode* GM = GetGM(); bMother || bSofia || (GM && GM->GetStory().Rule(TEXT("dialogue_camera"), false)))
	{
		StoryShadowMaterial = MakeStoryCharacterMaterial(*Body, bMother || bSofia);
		if (StoryShadowMaterial)
		{
			if (bMother)
			{
				if (UTexture2D* Dye = LoadObject<UTexture2D>(nullptr,
					TEXT("/Game/TunnelWar/CharacterShared/T_CivDyeMadder.T_CivDyeMadder")))
				{
					StoryShadowMaterial->SetTextureParameterValue(TEXT("ClothPalette"), Dye);
				}
			}
			// A small bounce keeps faces readable in shadow without flattening cloth in daylight.
			StoryShadowMaterial->SetScalarParameterValue(TEXT("CivilianFill"), 0.07f);
		}
	}
	{
		// подростки ниже ростом; взрослые чуть разные (±4%), чтобы толпа не была одного роста
		const bool bKid = MeshName.EndsWith(TEXT("_ivan")) || MeshName.EndsWith(TEXT("_roma")) || MeshName.EndsWith(TEXT("_kid_c")) || MeshName.EndsWith(TEXT("_girl"));
		const float Var = (static_cast<float>(GetUniqueID() % 9) - 4.f) * 0.01f;
		SetBodyScale(bKid ? 0.8f + Var * 0.5f : 1.f + Var);
	}
	bCivilian = true;
	bWeaponsHidden = true;        // у этих моделей оружия нет вовсе
	Target = nullptr;
	CurrentAnimKey.Reset();
	UpdateAnimation(0.f);
	return true;
}

void ATWUnit::SetStoryCommanderCrest()
{
	if (!Body || !Body->GetSkeletalMeshAsset() || FindComponentByTag<UProceduralMeshComponent>(TEXT("StoryCommanderCrest"))) return;
	const auto& Ref=Body->GetSkeletalMeshAsset()->GetRefSkeleton();
	if (Ref.FindBoneIndex(TEXT("H_soldier"))==INDEX_NONE) return;
	int32 Head=Ref.FindBoneIndex(TEXT("head"));
	if (Head==INDEX_NONE) return;
	FTransform Rest=Ref.GetRefBonePose()[Head];
	while ((Head=Ref.GetParentIndex(Head))!=INDEX_NONE) Rest*=Ref.GetRefBonePose()[Head];
	auto* Marker=NewObject<UProceduralMeshComponent>(this);
	Marker->ComponentTags.Add(TEXT("StoryCommanderCrest"));
	Marker->SetupAttachment(Body,TEXT("head"));
	Marker->SetRelativeRotation((Body->GetRelativeRotation().Quaternion()*Rest.GetRotation()).Inverse());
	Marker->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Marker->SetCanEverAffectNavigation(false);
	Marker->RegisterComponent();
	FTWMeshBuilder Crest;
	Crest.SetBakeLighting(FTWMeshBuilder::ShouldBakeLighting());
	Crest.AddBox(FVector(0,0,18),FVector(8,2,1.5),FLinearColor(.28f,.23f,.13f));
	for (int32 Index=0; Index<11; ++Index)
	{
		const float T=Index/10.f;
		const float X=7.f-15.f*T;
		Crest.AddPrism(FVector(X,0,18),FVector(X-2.f-6.f*T,0,26.f+3.f*FMath::Sin(PI*T)-3.f*T),
			2.2f,.7f,6,FLinearColor(.018f,.13f+.09f*T,.52f+.22f*T));
	}
	Crest.ApplyToSection(Marker,0,false,FTWMeshBuilder::GetVertexColorMaterial());
}

void ATWUnit::SetStoryAttire(const FString& Style)
{
	for (auto& Part : StoryAttire) { if (Part) Part->DestroyComponent(); }
	StoryAttire.Reset();
	if (SisterHabit)
	{
		SisterHabit->DestroyComponent();
		SisterHabit = nullptr;
		Body->VisibilityBasedAnimTickOption = HabitPreviousTickOption;
		Body->SetVisibility(bHabitBodyWasVisible, false);
	}
	if (bStoryLegDressed && Body)
	{
		Body->UnHideBoneByName(TEXT("calf_l"));
		bStoryLegDressed = false;
	}
	const bool bDreamMarks = Style == TEXT("bloodstained");
	if (bDreamArmHidden && Body)
	{
		Body->UnHideBoneByName(TEXT("upperarm_l"));
		bDreamArmHidden = false;
	}
	if (StoryShadowMaterial && StoryLookName == TEXT("SK_Civ_rmom"))
	{
		StoryShadowMaterial->SetScalarParameterValue(TEXT("DreamMarks"), bDreamMarks ? 1.f : 0.f);
		if (bDreamMarks && Body && Body->GetBoneIndex(TEXT("upperarm_l")) != INDEX_NONE)
		{
			Body->HideBoneByName(TEXT("upperarm_l"), EPhysBodyOp::PBO_None);
			bDreamArmHidden = true;
		}
	}
	if (bDreamMarks || Style == TEXT("none") || !Body || !Body->GetSkeletalMeshAsset()) return;
	if (Style == TEXT("decree_yard_uniform"))
	{
		// In the authored UV map only (5,2) is the Decree coat. The white
		// tile in (12,0) is shared by the head, extremities and infection.
		// Keep it and every face, skin, strap and metal tile at full colour.
		constexpr int32 Side = 16;
		TArray<FColor> Dyes;
		Dyes.Init(FColor::White,Side*Side);
		Dyes[2*Side+5] = FColor(142,72,182);
		const TConstArrayView64<uint8> Bytes(reinterpret_cast<const uint8*>(Dyes.GetData()),Dyes.Num()*sizeof(FColor));
		UTexture2D* Palette = UTexture2D::CreateTransient(Side,Side,PF_B8G8R8A8,NAME_None,Bytes);
		if (!Palette) { return; }
		Palette->SRGB=true;
		Palette->Filter=TF_Nearest;
		Palette->UpdateResource();
		StoryShadowMaterial = MakeStoryCharacterMaterial(*Body,true);
		if (StoryShadowMaterial) { StoryShadowMaterial->SetTextureParameterValue(TEXT("ClothPalette"),Palette); }
		return;
	}
	if (Style == TEXT("ivan_service_uniform"))
	{
		// Keep the regular soldier's mesh, issued helmet and equipment bones.
		// The named civilian clips animate the same anatomical bones for story contacts.
		const FTWVisualSet* Acting=TWLoadVisualSet(TEXT("SK_Civ_ivan19"),FString(),TEXT("Civ"));
		if (!Acting) return;
		for (const auto& Clip : Acting->Anims)
			if (Clip.Key.StartsWith(TEXT("Civ_"))) Anims.Add(Clip.Key,Clip.Value.Get());
		LookAnimSet=TEXT("Civ");
		bCivilian=true;
		SetWeaponsHidden(true);
		CurrentAnimKey.Reset();
		UpdateAnimation(0.f);
		return;
	}

	// The authored shapes use actor-forward X. Align them to the rest skeleton once,
	// so the mask and crest follow the head in walking, sitting and prone poses.
	const FReferenceSkeleton& Ref = Body->GetSkeletalMeshAsset()->GetRefSkeleton();
	auto Attach = [&](const FName Bone, const FTWMeshBuilder& Mesh)
	{
		int32 Index = Ref.FindBoneIndex(Bone);
		if (Index == INDEX_NONE) return;
		FTransform Rest = Ref.GetRefBonePose()[Index];
		while ((Index = Ref.GetParentIndex(Index)) != INDEX_NONE) { Rest *= Ref.GetRefBonePose()[Index]; }
		auto* Part = NewObject<UProceduralMeshComponent>(this);
		Part->SetupAttachment(Body, Bone);
		Part->SetRelativeRotation((Body->GetRelativeRotation().Quaternion() * Rest.GetRotation()).Inverse());
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetCanEverAffectNavigation(false);
		Part->RegisterComponent();
		Mesh.ApplyToSection(Part, 0, false, FTWMeshBuilder::GetVertexColorMaterial());
		StoryAttire.Add(Part);
	};
	if (Style == TEXT("field_dressing"))
	{
		const int32 Knee = Ref.FindBoneIndex(TEXT("calf_l"));
		if (Knee == INDEX_NONE || Ref.GetParentIndex(Knee) == INDEX_NONE) return;
		const int32 Thigh = Ref.GetParentIndex(Knee);
		const float Length = Ref.GetRefBonePose()[Knee].GetTranslation().Size();
		FTWMeshBuilder Dressing;
		Dressing.SetBakeLighting(FTWMeshBuilder::ShouldBakeLighting());
		for (int32 I = 0; I < 4; ++I)
		{
			const float Z = -Length + I * 2.5f;
			Dressing.AddPrism(FVector(0,0,Z), FVector(0,0,Z+2.7f), 7.6f+.18f*I, 7.8f+.18f*I, 10,
				I % 2 ? FLinearColor(.64f,.60f,.47f) : FLinearColor(.79f,.74f,.57f));
		}
		Attach(Ref.GetBoneName(Thigh), Dressing);
		Body->HideBoneByName(TEXT("calf_l"), EPhysBodyOp::PBO_None);
		bStoryLegDressed = true;
		return;
	}
	if (Style == TEXT("commander"))
	{
		SetStoryCommanderCrest();
		return;
	}
	if (Style != TEXT("sister")) return;
	const TCHAR* CostumePath = TEXT("/Game/TunnelWar/Characters/Mercy/SK_MercySister/SkeletalMeshes/SK_MercySister.SK_MercySister");
	USkeletalMesh* Costume = LoadObject<USkeletalMesh>(nullptr, CostumePath);
	if (!Costume) { UE_LOG(LogTemp, Error, TEXT("TWStory: missing sister habit %s"), CostumePath); return; }
	TArray<UTexture*> HabitTextures;
	for (const FSkeletalMaterial& Slot : Costume->GetMaterials())
	{
		if (!Slot.MaterialInterface) continue;
		TArray<UTexture*> Used;
		Slot.MaterialInterface->GetUsedTextures(Used);
		for (UTexture* Texture : Used) { if (Texture) HabitTextures.AddUnique(Texture); }
	}
#if WITH_EDITOR
	FTextureCompilingManager::Get().FinishCompilation(HabitTextures);
#endif
	for (UTexture* Texture : HabitTextures)
	{
		Texture->SetForceMipLevelsToBeResident(6.f);
		Texture->WaitForStreaming();
	}
	SisterHabit = NewObject<USkeletalMeshComponent>(this);
	SisterHabit->SetupAttachment(Body);
	SisterHabit->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SisterHabit->SetCanEverAffectNavigation(false);
	SisterHabit->SetSkeletalMeshAsset(Costume);
	SisterHabit->RegisterComponent();
	SisterHabit->SetLeaderPoseComponent(Body);
	// The original rig still drives every bone and interaction socket under the costume.
	HabitPreviousTickOption = Body->VisibilityBasedAnimTickOption;
	bHabitBodyWasVisible = Body->IsVisible();
	Body->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	Body->SetVisibility(false, false);
}

void ATWUnit::PlaceStoryKit(const FVector& ChestTop, float Yaw)
{
	if (!StoryKit)
	{
		StoryKit = NewObject<UProceduralMeshComponent>(this);
		StoryKit->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		StoryKit->RegisterComponent();
		FTWMeshBuilder Mesh;
		Mesh.SetBakeLighting(FTWMeshBuilder::ShouldBakeLighting());
		const FLinearColor Cloth(.36f, .30f, .18f), Leather(.16f, .085f, .04f);
		Mesh.AddPrism(FVector(0,-20,0), FVector(0,20,0), 10, 9, 10, Cloth);
		for (float Y : {-12.f, 12.f})
		{
			Mesh.AddPrism(FVector(0,Y-1.5,0), FVector(0,Y+1.5,0), 10.5f, 10.5f, 10, Leather);
			Mesh.AddBox(FVector(4,Y,9), FVector(2.8f,2.6f,1.3f), FLinearColor(.52f,.42f,.23f));
		}
		Mesh.AddPrism(FVector(0,-20.4f,0), FVector(0,-20.7f,0), 6.5f, 6.5f, 10, Leather);
		Mesh.AddPrism(FVector(0,-20.8f,0), FVector(0,-21.f,0), 5.4f, 5.4f, 10, Cloth);
		Mesh.ApplyToSection(StoryKit, 0, false, FTWMeshBuilder::GetVertexColorMaterial());
	}
	StoryKit->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
	StoryKit->SetWorldLocationAndRotation(ChestTop + FVector(0, 0, 10), FRotator(0, Yaw, 0));
	if (FParse::Param(FCommandLine::Get(), TEXT("twstorycapture")))
	{
		UE_LOG(LogTemp, Log, TEXT("TWKit chest %s"), *StoryKit->GetComponentLocation().ToCompactString());
	}
}

void ATWUnit::ApproachStoryKit()
{
	if (!StoryKit)
	{
		UE_LOG(LogTemp, Warning, TEXT("TWStory: no equipment roll placed for %s"), *GetName());
		return;
	}
	const FVector Kit = StoryKit->GetComponentLocation();
	const FVector Facing = (Kit - GetActorLocation()).GetSafeNormal2D();
	const FVector Right(-Facing.Y, Facing.X, 0);
	const float Scale = Body->GetComponentScale().Y;
	FVector Feet = Kit - Scale * (42.f * Facing + 12.f * Right);
	Feet.Z = GetActorLocation().Z;
	const float Seconds = FMath::Max(.25f, FVector::Dist2D(GetActorLocation(), Feet) / 170.f);
	if (!bFittingStoryKit)
	{
		KitPreviousTickOption = Body->VisibilityBasedAnimTickOption;
		bKitPreviousRateOptimization = Body->bEnableUpdateRateOptimizations;
		// The prop stays with the recruit even if the camera turns away during the reach.
		Body->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
		Body->bEnableUpdateRateOptimizations = false;
	}
	StartStoryTraverse(Feet, Feet + Facing * 100.f, Seconds, TEXT("Civ_Walk"), false, 0, false, Facing.Rotation().Yaw);
	bFittingStoryKit = true;
}

void ATWUnit::AttachStoryKit(bool bWorn)
{
	if (!StoryKit || !Body) { return; }
	if (bWorn)
	{
		if (bFittingStoryKit)
		{
			Body->VisibilityBasedAnimTickOption = KitPreviousTickOption;
			Body->bEnableUpdateRateOptimizations = bKitPreviousRateOptimization;
			bFittingStoryKit = false;
		}
		StoryKit->AttachToComponent(Body, FAttachmentTransformRules::SnapToTargetNotIncludingScale, TEXT("chest"));
		const FTransform BodyFrame = GetActorTransform();
		const FVector Spine = Body->GetSocketLocation(TEXT("chest"));
		StoryKit->SetWorldLocationAndRotation(Spine - BodyFrame.GetUnitAxis(EAxis::X) * 19.f, GetActorRotation());
	}
	else
	{
		// Evaluate the contact pose on this actor before asking for its socket.
		// The story clock and the component's animation tick run independently.
		if (UTWAnimInstance* Anim = GetAnimInst(); Anim && ScriptAnim == TEXT("Civ_Equip") && Anim->GetCurrent() == FindAnim(ScriptAnim))
		{
			Anim->SetPosition(StoryKitGripTime);
			Anim->SetRate(0.f);
			Body->TickAnimation(0.f, false);
			Body->RefreshBoneTransforms();
			Anim->SetRate(1.f);
		}
		if (FParse::Param(FCommandLine::Get(), TEXT("twstorycapture")))
		{
			UE_LOG(LogTemp, Log, TEXT("TWKit pickup hand-to-roll %.1f cm actor=%s look=%s"), FVector::Dist(StoryKit->GetComponentLocation(), Body->GetSocketLocation(TEXT("hand_r"))), *GetName(), *StoryLookName);
		}
		StoryKit->AttachToComponent(Body, FAttachmentTransformRules::KeepWorldTransform, TEXT("hand_r"));
	}
}

void ATWUnit::StageEvacuationList(ATWUnit* Recipient)
{
	if (!Recipient || Recipient == this) { return; }
	CommandStop();
	Recipient->CommandStop();
	EvacuationListPartner = Recipient;
	Recipient->EvacuationListPartner = this;
}

void ATWUnit::SetEvacuationList(bool bOn)
{
	if (!bOn)
	{
		if (EvacuationList) { EvacuationList->DestroyComponent(); EvacuationList = nullptr; }
		if (EvacuationListPartner.IsValid()) { EvacuationListPartner->EvacuationListPartner.Reset(); }
		EvacuationListPartner.Reset();
		return;
	}
	if (EvacuationList || !Body) { return; }
	UStaticMesh* Plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
	UMaterialInterface* Paper = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/TunnelWar/Materials/M_EvacuationList.M_EvacuationList"));
	if (!Plane || !Paper) { UE_LOG(LogTemp, Error, TEXT("TWStory: evacuation list mesh or material missing")); return; }
	EvacuationList = NewObject<UStaticMeshComponent>(this);
	EvacuationList->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	EvacuationList->SetCastShadow(false);
	EvacuationList->SetStaticMesh(Plane);
	EvacuationList->SetMaterial(0, Paper);
	EvacuationList->SetupAttachment(Body, TEXT("hand_r"));
	EvacuationList->RegisterComponent();
	// Landscape form, 22 cm along the passing direction. Sofia holds its near edge.
	EvacuationList->SetWorldScale3D(FVector(.30f, .22f, 1.f));
	const FRotator Rotation(0.f, GetActorRotation().Yaw - 90.f, -8.f);
	const FVector HalfSheet = Rotation.RotateVector(FVector(0.f, 11.f, 0.f));
	EvacuationList->SetWorldLocationAndRotation(Body->GetSocketLocation(TEXT("hand_r")) + HalfSheet, Rotation);
}

void ATWUnit::PassEvacuationList(ATWUnit* Recipient)
{
	if (!EvacuationList || !Recipient || Recipient == this || !Recipient->Body || Recipient->EvacuationList) { return; }
	const FVector FarEdge = EvacuationList->GetComponentLocation() + EvacuationList->GetRightVector() * 11.f;
	const FVector Hand = Recipient->Body->GetSocketLocation(TEXT("hand_l"));
	EvacuationList->AttachToComponent(Recipient->Body, FAttachmentTransformRules::KeepWorldTransform, TEXT("hand_l"));
	Recipient->EvacuationList = EvacuationList;
	EvacuationList = nullptr;
	UE_LOG(LogTemp, Log, TEXT("TWStory: evacuation list passed to %s, far edge to left wrist %.1f cm"),
		*Recipient->GetName(), FVector::Dist(FarEdge, Hand));
}

void ATWUnit::HoldStoryChain(const FVector& Link, bool bHold)
{
	if (bHold)
	{
		ChainGripTarget = Link;
		CommandStop();
	}
	else if (ChainGripTarget.IsSet() && Body)
	{
		UE_LOG(LogTemp, Log, TEXT("TWTrain release chain hand_r to link=%.2f cm"),
			FVector::Dist(Body->GetBoneLocation(TEXT("hand_r")),ChainGripTarget.GetValue()));
	}
	bHoldingStoryChain = bHold;
}

void ATWUnit::BeginGripBoneUpdates()
{
	GripPreviousTickOption = Body->VisibilityBasedAnimTickOption;
	bGripPreviousRateOptimization = Body->bEnableUpdateRateOptimizations;
	Body->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	Body->bEnableUpdateRateOptimizations = false;
	Body->TickAnimation(0.f,false);
	Body->RefreshBoneTransforms();
}

void ATWUnit::EndGripBoneUpdates()
{
	Body->VisibilityBasedAnimTickOption = GripPreviousTickOption;
	Body->bEnableUpdateRateOptimizations = bGripPreviousRateOptimization;
}

bool ATWUnit::StartStoryPull(ATWUnit* Sofia, ATWUnit* Roma, const FVector& Sill)
{
	if (!Sofia || !Roma || this==Sofia || this==Roma || Sofia==Roma) { return false; }
	for (ATWUnit* U : {this,Sofia,Roma})
	{
		if (!U->Body || !U->IsActive() || !U->GetAnimInst() || U->IsStoryPullActive() || U->PullController.IsValid()
			|| U->IsShakingHands()) { return false; }
		for (const TCHAR* Bone : {TEXT("spine"),TEXT("upperarm_l"),TEXT("lowerarm_l"),TEXT("hand_l"),
			TEXT("upperarm_r"),TEXT("lowerarm_r"),TEXT("hand_r")})
		{
			if (U->Body->GetBoneIndex(Bone)==INDEX_NONE) { return false; }
		}
	}
	PullFrom = GetActorLocation();
	const FVector Helpers = (Sofia->GetActorLocation()+Roma->GetActorLocation())*.5;
	PullTo = Sill+(Helpers-PullFrom).GetSafeNormal2D()*42.f;
	PullTime = 0.f;
	PullContactWait = 0.f;
	bPullGripped = false;
	PullSofia = Sofia;
	PullRoma = Roma;
	for (ATWUnit* U : {this,Sofia,Roma})
	{
		U->CommandStop();
		// During this paired motion Ivan advances all three poses together.
		// A scheduled mesh tick may already have handed its bone buffers to a worker.
		U->bPullBodyWasTickEnabled = U->Body->IsComponentTickEnabled();
		U->Body->SetComponentTickEnabled(false);
		U->Body->HandleExistingParallelEvaluationTask(true,true);
		U->BeginGripBoneUpdates();
		U->FaceTowards(U==this ? Helpers : PullFrom);
		if (U!=this) { U->PullController = this; }
		// Carry_Lift folds into a floor pickup. The doorway pull keeps both feet
		// on deck; the torso and contact solver provide the weight shift.
		U->PlayScriptAnim(U==Roma ? TEXT("Rifle_Idle") : TEXT("Civ_Take"),true,.2f);
	}
	return true;
}

void ATWUnit::ReleaseStoryPullPose()
{
	if (UTWAnimInstance* Anim = GetAnimInst())
	{
		Anim->SetGrip(FVector::ZeroVector,0.f);
		Anim->SetLeftGrip(FVector::ZeroVector,0.f);
		Anim->SetTorsoTilt(FQuat::Identity);
		Anim->SetRate(1.f);
	}
	EndGripBoneUpdates();
	Body->SetComponentTickEnabled(bPullBodyWasTickEnabled);
	PullController.Reset();
	PlayScriptAnim(TEXT("none"),true,.20f);
}

void ATWUnit::TickStoryPull(float DeltaSeconds)
{
	ATWUnit* Sofia = PullSofia.Get();
	ATWUnit* Roma = PullRoma.Get();
	auto Finish = [&]()
	{
		for (ATWUnit* U : {this,Sofia,Roma}) { if (U) { U->ReleaseStoryPullPose(); } }
		PullSofia.Reset();
		PullRoma.Reset();
		PullTime = -1.f;
	};
	if (!Sofia || !Roma || !Sofia->IsActive() || !Roma->IsActive()) { Finish(); return; }
	constexpr float LiftStart = .86f, LiftEnd = 1.83f;
	if (!bPullGripped && PullTime + DeltaSeconds >= LiftStart)
	{
		// The body cannot rise until both supporters have taken its weight.
		PullTime = LiftStart;
		PullContactWait += DeltaSeconds;
		if (PullContactWait > 1.f)
		{
			UE_LOG(LogTemp,Error,TEXT("TWTrain pull aborted: simultaneous grips out of reach"));
			Finish();
			return;
		}
	}
	else { PullTime += DeltaSeconds; }
	const float Weight = FMath::SmoothStep(0.f,.48f,PullTime)*(1.f-FMath::SmoothStep(2.05f,2.42f,PullTime));
	const float Lift = FMath::SmoothStep(LiftStart,LiftEnd,PullTime);
	// Lift from platform level outside the carriage. The feet clear the sill
	// before the helpers draw Ivan through the opening and onto the deck.
	const float HeightAlpha = FMath::SmoothStep(LiftStart,1.58f,PullTime);
	const float InwardAlpha = FMath::SmoothStep(1.40f,LiftEnd,PullTime);
	FVector Feet = FMath::Lerp(PullFrom,PullTo,InwardAlpha);
	Feet.Z = FMath::Lerp(PullFrom.Z,PullTo.Z,HeightAlpha);
	SetActorLocation(Feet);
	for (ATWUnit* U : {this,Sofia,Roma})
	{
		U->bMovedThisFrame = false;
		U->UpdateAnimation(DeltaSeconds);
		UTWAnimInstance* Anim = U->GetAnimInst();
		const float LeanDegrees = U==this ? 9.f : FMath::Lerp(43.f,-7.f,Lift);
		const FVector Towards = U==this ? PullTo-PullFrom : GetActorLocation()-U->GetActorLocation();
		const FVector WorldAxis = FVector::CrossProduct(FVector::UpVector,Towards.GetSafeNormal2D());
		const FVector Axis = U->Body->GetComponentTransform().InverseTransformVectorNoScale(WorldAxis);
		Anim->SetTorsoTilt(FQuat(Axis,FMath::DegreesToRadians(LeanDegrees * Weight)));
		if (UAnimSequence* Seq = Anim->GetCurrent())
		{
			// No looping or transition to a standing idle halfway through a loaded arm.
			const float Phase = .20f + .25f*FMath::SmoothStep(0.f,.48f,PullTime) + .36f*Lift;
			Anim->SetPosition(Seq->GetPlayLength()*Phase);
			Anim->SetRate(0.f);
		}
	}
	auto SetPair = [&](ATWUnit* Helper,bool bLeft)
	{
		const FName Shoulder = bLeft ? TEXT("upperarm_l") : TEXT("upperarm_r");
		const FVector A = Body->GetBoneLocation(Shoulder), B = Helper->Body->GetBoneLocation(Shoulder);
		const FVector Middle = (A+B)*.5 - FVector(0,0,9.f);
		const FVector PalmOffset = (B-A).GetSafeNormal()*1.5f;
		for (ATWUnit* U : {this,Helper})
		{
			const FVector Goal = Middle + (U==this ? -PalmOffset : PalmOffset);
			const FVector Local = U->Body->GetComponentTransform().InverseTransformPosition(Goal);
			if (bLeft) { U->GetAnimInst()->SetLeftGrip(Local,Weight); }
			else { U->GetAnimInst()->SetGrip(Local,Weight); }
		}
	};
	SetPair(Sofia,true);
	SetPair(Roma,false);
	for (ATWUnit* U : {this,Sofia,Roma})
	{
		U->Body->TickAnimation(DeltaSeconds,false);
		U->Body->RefreshBoneTransforms();
	}
	if (!bPullGripped && PullTime >= .48f)
	{
		const double Left = FVector::Dist(Body->GetBoneLocation(TEXT("hand_l")),Sofia->Body->GetBoneLocation(TEXT("hand_l")));
		const double Right = FVector::Dist(Body->GetBoneLocation(TEXT("hand_r")),Roma->Body->GetBoneLocation(TEXT("hand_r")));
		if (Left<=8. && Right<=8.)
		{
			bPullGripped = true;
			GetGM()->GetStory().OnTrainPullContact();
			UE_LOG(LogTemp,Log,TEXT("TWTrain pull loaded: left=%.2f right=%.2f cm z=%.2f"),Left,Right,GetActorLocation().Z);
		}
	}
	if (PullTime >= 2.42f) { Finish(); }
}

bool ATWUnit::StartStoryHandshake(ATWUnit* Partner)
{
	if (!Partner || Partner==this || IsShakingHands() || Partner->IsShakingHands()) { return false; }
	for (ATWUnit* U : {this,Partner})
	{
		if (!U->Body || !U->GetAnimInst() || U->bDead || U->bDowned) { return false; }
		for (const TCHAR* Joint : {TEXT("upperarm_r"),TEXT("lowerarm_r"),TEXT("hand_r")})
		{
			if (U->Body->GetBoneIndex(Joint)==INDEX_NONE) { return false; }
		}
	}
	for (ATWUnit* U : {this,Partner})
	{
		ATWUnit* Other = U==this ? Partner : this;
		U->CommandStop();
		U->FaceTowards(Other->GetActorLocation());
		U->HandshakePartner = Other;
		U->HandshakeTime = 0.f;
		U->HandshakeClosest = MAX_flt;
		U->BeginGripBoneUpdates();
		const FVector Shoulder=U->Body->GetBoneLocation(TEXT("upperarm_r")), Elbow=U->Body->GetBoneLocation(TEXT("lowerarm_r"));
		UE_LOG(LogTemp, Log, TEXT("TWHandshake start %s root=%s shoulder=%s upper=%.2f forearm=%.2f cm"),
			*U->GetName(),*U->GetActorLocation().ToCompactString(),*Shoulder.ToCompactString(),FVector::Dist(Shoulder,Elbow),
			FVector::Dist(Elbow,U->Body->GetBoneLocation(TEXT("hand_r"))));
		U->bHandshakeLead = U==this;
		U->bHandshakeTouched = false;
		U->PlayScriptAnim(TEXT("Idle"),true,.15f);
	}
	return true;
}

void ATWUnit::TickHandshake(float DeltaSeconds)
{
	ATWUnit* Other = HandshakePartner.Get();
	// Dialogue and crowd movement can shift the marks. Close the measured
	// distance with a step before reaching, while the partner holds position.
	if (HandshakeTime == 0.f)
	{
		const FVector Here = GetActorLocation();
		const FVector Toward = (Other->GetActorLocation() - Here) * FVector(1,1,0);
		const float Distance = Toward.Size();
		constexpr float StanceDistance = 64.f;
		if (Distance > StanceDistance + 1.f)
		{
			bMovedThisFrame = bHandshakeLead;
			if (bHandshakeLead)
			{
				const float Step = FMath::Min(Distance - StanceDistance, 132.f * DeltaSeconds);
				if (ScriptAnim != TEXT("Rifle_Walk")) { PlayScriptAnim(TEXT("Rifle_Walk"),true,.15f); }
				SetActorLocation(Here + Toward.GetSafeNormal() * Step);
			}
			UpdateAnimation(DeltaSeconds);
			SetWeaponsHidden(true);
			return;
		}
		FaceTowards(Other->GetActorLocation());
		if (bHandshakeLead) { PlayScriptAnim(TEXT("Idle"),true,.16f); }
	}
	HandshakeTime += DeltaSeconds;
	const float T = HandshakeTime;
	const float Weight = FMath::SmoothStep(0.f,.65f,T)*(1.f-FMath::SmoothStep(1.95f,2.55f,T));
	// A shared position between the right shoulders remains reachable with both elbows bent.
	FVector Grip = .5*(Body->GetSocketLocation(TEXT("upperarm_r")) + Other->Body->GetSocketLocation(TEXT("upperarm_r")));
	Grip.Z -= 22.f + 2.4f*FMath::Sin(T*8.f);
	Grip -= GetActorForwardVector()*2.f;
	bMovedThisFrame = false;
	GetAnimInst()->SetGrip(Body->GetComponentTransform().InverseTransformPosition(Grip),Weight);
	UpdateAnimation(DeltaSeconds);
	SetWeaponsHidden(true);
	if (bHandshakeLead && !bHandshakeTouched && T>.65f && T<1.95f)
	{
		const float Gap = FVector::Dist(Body->GetSocketLocation(TEXT("hand_r")), Other->Body->GetSocketLocation(TEXT("hand_r")));
		if (HandshakeClosest == MAX_flt)
		{
			UE_LOG(LogTemp,Log,TEXT("TWHandshake reach: goal=%s wrists=%s / %s gap=%.2f cm"),
				*Grip.ToCompactString(),*Body->GetBoneLocation(TEXT("hand_r")).ToCompactString(),*Other->Body->GetBoneLocation(TEXT("hand_r")).ToCompactString(),Gap);
		}
		HandshakeClosest = FMath::Min(HandshakeClosest,Gap);
		if (Gap<=8.f)
		{
			bHandshakeTouched=true;
			GetGM()->GetStory().OnHandshakeContact();
			UE_LOG(LogTemp,Log,TEXT("TWHandshake contact %s %s hand_r gap=%.2f cm t=%.2f"),*GetName(),*Other->GetName(),Gap,T);
		}
	}
	if (T>=2.55f)
	{
		GetAnimInst()->SetGrip(FVector::ZeroVector,0.f);
		EndGripBoneUpdates();
		if (bHandshakeLead && !bHandshakeTouched) { UE_LOG(LogTemp,Warning,TEXT("TWHandshake finished without wrist contact, closest=%.2f cm"),HandshakeClosest); }
		HandshakePartner.Reset();
		PlayScriptAnim(TEXT("none"),true,.2f);
	}
}

void ATWUnit::SetHeldBook(bool bOn)
{
	if (!bOn)
	{
		if (HeldPencil)
		{
			HeldPencil->DestroyComponent();
			HeldPencil = nullptr;
		}
		if (HeldBook)
		{
			HeldBook->DestroyComponent();
			HeldBook = nullptr;
		}
		return;
	}
	if (HeldBook)
	{
		return;
	}
	HeldBook = NewObject<UProceduralMeshComponent>(this);
	HeldBook->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	HeldBook->SetCastShadow(false);
	HeldBook->RegisterComponent();
	HeldBook->AttachToComponent(Body, FAttachmentTransformRules::SnapToTargetNotIncludingScale, TEXT("hand_r"));
	// кисть: X — большой палец, −Z — пальцы, ладонь смотрит в −Y; книга лежит на ладони
	FTWMeshBuilder B;
	B.SetBakeLighting(FTWMeshBuilder::ShouldBakeLighting());
	const FVector C(1.f, -3.5f, -8.f);
	B.AddBox(C, FVector(9.f, 1.6f, 6.5f), FLinearColor(0.16f, 0.07f, 0.035f));                 // обложка
	B.AddBox(C + FVector(0.4f, 0.f, 0.f), FVector(8.6f, 1.25f, 6.2f), FLinearColor(0.62f, 0.56f, 0.42f));   // страницы
	B.AddBox(C + FVector(-9.f, 0.f, 0.f), FVector(0.6f, 1.7f, 6.6f), FLinearColor(0.1f, 0.04f, 0.02f));     // корешок
	B.ApplyTo(HeldBook, false);
	HeldBook->SetMaterial(0, FTWMeshBuilder::GetVertexColorMaterial());

	// Open spread in its own coordinates: X runs along the lines of the spine,
	// Y across the fold. The left wrist supports the pages; the right writes.
	FTWMeshBuilder Pages;
	const FLinearColor Paper(.88f, .80f, .60f), Leather(.18f, .09f, .04f);
	Pages.AddBox(FVector(0, 0, -.7f), FVector(9.0f, 12.4f, .4f), Leather);
	for (float Side : {-1.f, 1.f})
	{
		Pages.AddBox(FVector(0, Side * 6.f, 0), FVector(8.65f, 5.85f, .48f), Paper);
	}
	for (int32 Row = 0; Row < 5; ++Row)
	{
		const float Length = 4.f - (Row % 3) * .65f;
		Pages.AddBox(FVector(5.8f - Row * 1.8f, -9.8f + Length, .5f),
			FVector(.10f, Length, .035f), FLinearColor(.36f, .33f, .27f));
	}
	Pages.ApplyToSection(HeldBook, 1, false, FTWMeshBuilder::GetVertexColorMaterial());
	HeldBook->SetMeshSectionVisible(1, false);
	UpdateHeldBookPose();
}

void ATWUnit::UpdateHeldBookPose()
{
	const bool bWriting = ScriptAnim == TEXT("Civ_SitWrite");
	const bool bOpen = bWriting || ScriptAnim == TEXT("Civ_SitRead");
	const FName Wrist(bOpen ? TEXT("hand_l") : TEXT("hand_r"));
	if (HeldBook->GetAttachSocketName() != Wrist)
	{
		HeldBook->SetUsingAbsoluteRotation(false);
		HeldBook->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
		HeldBook->AttachToComponent(Body, FAttachmentTransformRules::SnapToTargetNotIncludingScale, Wrist);
		HeldBook->SetUsingAbsoluteRotation(bOpen);
		HeldBook->SetMeshSectionVisible(0, !bOpen);
		HeldBook->SetMeshSectionVisible(1, bOpen);
	}
	if (HeldPencil) { HeldPencil->SetVisibility(bWriting); }
	if (!bOpen) { return; }

	// Both writing rigs have a steady left wrist and a small moving right-hand
	// stroke. Keep the spread below the right hand, in front of the coat.
	const FVector Left = Body->GetSocketLocation(Wrist);
	const FVector Right = Body->GetSocketLocation(TEXT("hand_r"));
	const FVector Forward = GetActorForwardVector();
	const FVector Across = GetActorRightVector();
	const FVector Center = Left + Forward * 7.f + Across * 6.f + FVector::UpVector * 1.f;
	const FRotator PageRotation(bWriting ? 12.f : 32.f, GetActorRotation().Yaw, 0);
	HeldBook->SetWorldLocationAndRotation(Center, PageRotation);
	if (!bWriting) { return; }

	if (!HeldPencil)
	{
		HeldPencil = NewObject<UProceduralMeshComponent>(this);
		HeldPencil->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		HeldPencil->SetCastShadow(false);
		HeldPencil->RegisterComponent();
		HeldPencil->AttachToComponent(Body, FAttachmentTransformRules::SnapToTargetNotIncludingScale, TEXT("hand_r"));
		HeldPencil->SetUsingAbsoluteRotation(true);
		FTWMeshBuilder Pencil;
		Pencil.AddPrism(FVector::ZeroVector, FVector(0, 0, .6f), .09f, .22f, 6, FLinearColor(.07f, .065f, .06f));
		Pencil.AddPrism(FVector(0, 0, .6f), FVector(0, 0, 1.8f), .22f, .42f, 6, FLinearColor(.69f, .44f, .21f));
		Pencil.AddPrism(FVector(0, 0, 1.8f), FVector(0, 0, 13.f), .42f, .42f, 6, FLinearColor(.38f, .21f, .08f));
		Pencil.ApplyToSection(HeldPencil, 0, false, FTWMeshBuilder::GetVertexColorMaterial());
	}
	const FVector Grip = Right + Forward * 3.f + FVector::UpVector * 2.f;
	const FVector NibOnPage = PageRotation.UnrotateVector(Grip + Forward * 4.f - Across * 1.5f - Center);
	const FVector Nib = Center + PageRotation.RotateVector(FVector(
		FMath::Clamp(NibOnPage.X, -8., 8.), FMath::Clamp(NibOnPage.Y, -11., 11.), .55));
	HeldPencil->SetWorldLocationAndRotation(Nib, FRotationMatrix::MakeFromZ(Grip - Nib).Rotator());
}

void ATWUnit::StorySit(const FVector& SeatPos, const FVector& FaceDir, const FString& AnimKey, float Blend)
{
	if (RidingStoryTrain.IsValid() && AnimKey.StartsWith(TEXT("Civ_Sit")) && !FindAnim(AnimKey))
	{
		// The rifleman's MG_Sit is a ground emplacement squat. Use the same
		// adult anatomical bones as the passenger bench gestures.
		const FTWVisualSet* Seated = TWLoadVisualSet(TEXT("SK_Civ_ivan19"), FString(), TEXT("Civ"));
		if (Seated)
		{
			if (const auto* Sequence = Seated->Anims.Find(AnimKey))
			{
				Anims.Add(AnimKey,Sequence->Get());
			}
		}
	}
	CommandStop();
	ArriveFace = FVector::ZeroVector;
	bBraceOnArrive = false;
	bStorySeat = true;
	SetActorLocation(FVector(SeatPos.X, SeatPos.Y, GetActorLocation().Z), false, nullptr, ETeleportType::TeleportPhysics);
	if (!FaceDir.IsNearlyZero())
	{
		SetActorRotation((FaceDir * FVector(1, 1, 0)).Rotation());
	}
	PlayScriptAnim(AnimKey.IsEmpty() ? FString(TEXT("Sit")) : AnimKey, true, Blend);
}

void ATWUnit::WalkAtStorySeat(FVector Destination, float Speed, TOptional<float> EndYaw)
{
	Destination.Z = GetActorLocation().Z;
	const float Distance = FVector::Dist2D(GetActorLocation(), Destination);
	if (Distance < 2.f)
	{
		PlayScriptAnim(TEXT("none"), false, .12f);
		if (EndYaw.IsSet()) { SetActorRotation(FRotator(0.f, EndYaw.GetValue(), 0.f)); }
		return;
	}
	StartStoryTraverse(Destination, Destination, Distance / Speed, TEXT("Civ_Walk"), false, 0.f, false, EndYaw);
	bWalkingAtStorySeat = true;
}

void ATWUnit::StoryStand(const FVector& ExitPos)
{
	if (!bStorySeat)
	{
		return;
	}
	bStorySeat = false;
	ScriptAnim.Reset();
	CurrentAnimKey.Reset();
	if (!ExitPos.IsNearlyZero())
	{
		SetActorLocation(FVector(ExitPos.X, ExitPos.Y, GetActorLocation().Z), false, nullptr, ETeleportType::TeleportPhysics);
	}
}

void ATWUnit::FaceTowards(const FVector& WorldPos)
{
	const FVector D = (WorldPos - GetActorLocation()) * FVector(1, 1, 0);
	if (!D.IsNearlyZero())
	{
		SetActorRotation(D.Rotation());
	}
}

void ATWUnit::StoryTeleport(const FVector& WorldPos, const FVector& FaceTo, bool bUseFloor)
{
	if (RidingStoryTrain.IsValid())
	{
		DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
		RidingStoryTrain.Reset();
	}
	CommandStop();
	SetActorLocation(FVector(WorldPos.X, WorldPos.Y, bUseFloor ? WorldPos.Z : GetActorLocation().Z), false, nullptr, ETeleportType::TeleportPhysics);
	FaceTowards(FaceTo);
}

void ATWUnit::SetBare()
{
	bCivilian = true;
	if (!Body->GetSkeletalMeshAsset() || Faction == ETWFaction::Infected)
	{
		return;
	}
	for (const TCHAR* Suffix : GClassSuffixes)
	{
		for (const TCHAR* Prefix : { TEXT("H_"), TEXT("G_") })
		{
			Body->HideBoneByName(FName(FString(Prefix) + Suffix), EPhysBodyOp::PBO_None);
		}
	}
	SetWeaponsHidden(true);
	Target = nullptr;
}
