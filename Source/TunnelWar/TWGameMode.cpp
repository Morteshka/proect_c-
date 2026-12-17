#include "TWGameMode.h"
#include "TWPerf.h"
#include "TWFieldProps.h"
#include "TWSettings.h"
#include "TWDigGrid.h"
#include "TWUnit.h"
#include "TWCapturePoint.h"
#include "TWCameraPawn.h"
#include "TWPlayerController.h"
#include "TWHUD.h"
#include "TWBat.h"
#include "TWGasCloud.h"
#include "TWExplosionFX.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Scalability.h"
#include "Engine/DirectionalLight.h"
#include "Engine/PointLight.h"
#include "Components/LightComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/PostProcessComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/Texture2D.h"
#include "Kismet/GameplayStatics.h"
#include "Components/DecalComponent.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundAttenuation.h"
#include "Components/AudioComponent.h"
#include "TimerManager.h"
#include "Sound/ReverbEffect.h"
#include "HAL/FileManager.h"
#include "Engine/AssetManager.h"
#include "Misc/Paths.h"
#include "Misc/PackageName.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/SkeletalMesh.h"
#include "Components/SkeletalMeshComponent.h"
#include "ProceduralMeshComponent.h"
#include "EngineUtils.h"
#include "Misc/App.h"
#include "RenderCore.h"
#include "RHI.h"
#include "HAL/IConsoleManager.h"
#include "UObject/UObjectIterator.h"
#if WITH_EDITOR
#include "ShaderCompiler.h"
#include "SoundWaveCompiler.h"
#include "TextureCompiler.h"
#endif

ATWGameMode::ATWGameMode()
{
	PrimaryActorTick.bCanEverTick = true;

	DefaultPawnClass = ATWCameraPawn::StaticClass();
	PlayerControllerClass = ATWPlayerController::StaticClass();
	HUDClass = ATWHUD::StaticClass();
}

ATWDigGrid* ATWGameMode::EnsureGrid()
{
	if (!Grid)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Grid = GetWorld()->SpawnActor<ATWDigGrid>(ATWDigGrid::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, Params);
		if (Grid)
		{
			if (Story.IsActive())
			{
				Grid->Seed = Story.GetSeed();   // у миссии своя карта
				if (Story.GetPlan().Num() > 0)
				{
					Grid->SetPlan(Story.GetPlan());   // карта по плану из сценария (цитадель)
				}
			}
			Grid->BuildMap();
		}
	}
	return Grid;
}

void ATWGameMode::InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)
{
	Super::InitGame(MapName, Options, ErrorMessage);
	bMenuMode = !UGameplayStatics::HasOption(Options, TEXT("play"));
	bSandbox = !bMenuMode && UGameplayStatics::HasOption(Options, TEXT("sandbox"));
	TW::GHumansPeace = false;   // флаги песочницы не должны протекать в обычную игру
	TW::GGhoulsPeace = false;
	TWSettings::Load();
	Difficulty = FMath::Clamp(UGameplayStatics::GetIntOption(Options, TEXT("diff"), TWSettings::Difficulty()), 0, 2);
	PlayerSide = UGameplayStatics::GetIntOption(Options, TEXT("side"), 0) == 1 ? ETWFaction::QueensDecree : ETWFaction::KingsLeave;
	// сюжетная миссия — сценарий задаёт сторону, карту, правила и отряды
	const FString Mission = UGameplayStatics::ParseOption(Options, TEXT("mission"));
	if (!bMenuMode && !bSandbox && !Mission.IsEmpty())
	{
		FString Err;
		if (Story.Load(Mission, Err))
		{
			if (Story.GetSideIndex() >= 0)
			{
				PlayerSide = Story.GetSideIndex() == 1 ? ETWFaction::QueensDecree : ETWFaction::KingsLeave;
			}
		}
		else
		{
			UE_LOG(LogTemp, Error, TEXT("TWStory: %s"), *Err);
		}
	}
	const ETWFaction Enemy = PlayerSide == ETWFaction::KingsLeave ? ETWFaction::QueensDecree : ETWFaction::KingsLeave;
	EnemyAI = FTWAICommander(Enemy);
	EnemyAI.ThinkInterval = Difficulty == 0 ? 4.5f : (Difficulty == 2 ? 2.f : 3.f);
	MenuAI = FTWAICommander(PlayerSide);
	DebugLookClass = UGameplayStatics::GetIntOption(Options, TEXT("look"), -1);
	DebugLookArm = static_cast<float>(UGameplayStatics::GetIntOption(Options, TEXT("lookarm"), 420));
	bDebugBarks = UGameplayStatics::HasOption(Options, TEXT("barktest"));
	bDebugWound = UGameplayStatics::HasOption(Options, TEXT("woundtest"));
	bDebugPatch = UGameplayStatics::HasOption(Options, TEXT("patchtest"));
	bDebugBrace = UGameplayStatics::HasOption(Options, TEXT("bracetest"));
	bDebugGas = UGameplayStatics::HasOption(Options, TEXT("gastest"));
	bDebugNade = UGameplayStatics::HasOption(Options, TEXT("nadetest"));
	DebugBooms = UGameplayStatics::HasOption(Options, TEXT("boomtest")) ? 8 : 0;
}

FString ATWGameMode::GetMapPath() const
{
	return UWorld::RemovePIEPrefix(GetWorld()->GetOutermost()->GetName());
}

AActor* ATWGameMode::ChoosePlayerStart_Implementation(AController* Player)
{
	if (ATWPlayerController* PC = Cast<ATWPlayerController>(Player))
	{
		PC->PlayerFaction = PlayerSide;
	}
	return EnsureGrid();
}

void ATWGameMode::BeginPlay()
{
	Super::BeginPlay();


	static const TCHAR* PerfCommands[] =
	{
		TEXT("r.AntiAliasingMethod 1"), TEXT("r.AmbientOcclusionLevels 0"), TEXT("r.Shadow.CSM.MaxCascades 1"),
		TEXT("r.Shadow.MaxResolution 1024"), TEXT("r.SSR.Quality 0"), TEXT("r.Tonemapper.Quality 0"),
		TEXT("r.SceneColorFringeQuality 0"), TEXT("r.DepthOfFieldQuality 0"), TEXT("r.LensFlareQuality 0"),
		TEXT("r.ScreenPercentage 100"), TEXT("t.MaxFPS 60"), TEXT("r.SkeletalMeshLODBias 0"), TEXT("r.MaxAnisotropy 8"), TEXT("r.Tonemapper.Sharpen 0.6")
	};
	if (GEngine)
	{
		for (const TCHAR* Command : PerfCommands)
		{
			GEngine->Exec(GetWorld(), Command);
		}
	}
	// На средней дальности Unreal раньше переключал LOD, и вдали расплывались лица
	// Поэтому у дальности обзора есть нижняя граница даже на слабом компьютере
	{
		Scalability::FQualityLevels Q = Scalability::GetQualityLevels();
		Q.TextureQuality = 3;
		Q.ViewDistanceQuality = FMath::Max(2, Q.ViewDistanceQuality);
		Scalability::SetQualityLevels(Q);
	}

	Rng.Initialize(FMath::Rand());
	Supplies[0] = Supplies[1] = StartingSupplies;
	Morale[0] = Morale[1] = StartingMorale;
	OrcWaveTimer = FirstOrcWaveDelay;

	PreloadFrames = 2;   // PreloadAssets() — в Tick через 2 кадра, когда экран загрузки уже нарисован
	EnsureGrid();
	SpawnLights();
	SpawnCapturePoints();
	SpawnBats();
	if (Story.IsActive())
	{
		Supplies[0] = Supplies[1] = Story.RuleNum(TEXT("supplies"), StartingSupplies);
		if (!Story.HasUnits())
		{
			SpawnStartingUnits();
		}
		Story.Begin(*this);
	}
	else
	{
		SpawnStartingUnits();
	}
}

void ATWGameMode::StoryEnd(bool bPlayerWon)
{
	bMatchOver = true;
	Winner = bPlayerWon ? PlayerSide : (PlayerSide == ETWFaction::KingsLeave ? ETWFaction::QueensDecree : ETWFaction::KingsLeave);
}

void ATWGameMode::AddSupplies(ETWFaction Faction, float Amount)
{
	if (Faction != ETWFaction::Infected)
	{
		Supplies[static_cast<int32>(Faction)] = FMath::Max(0.f, Supplies[static_cast<int32>(Faction)] + Amount);
	}
}





void ATWGameMode::ApplySandboxRules()
{
	TW::GHumansPeace = bSandbox && !Sb.bHumansFight;
	TW::GGhoulsPeace = bSandbox && !Sb.bGhoulsFight;
	for (ATWUnit* U : Units)
	{
		ATWUnit* T = U ? U->GetTargetUnit() : nullptr;
		if (T && !TW::AreEnemies(U->GetFaction(), T->GetFaction()))
		{
			U->CommandStop();   // перемирие: перестать стрелять в того, кто больше не враг
		}
	}
}

bool ATWGameMode::IsShaderBusy() const
{
#if WITH_EDITOR
	return GShaderCompilingManager && GShaderCompilingManager->IsCompiling();
#else
	return false;
#endif
}

bool ATWGameMode::WarmupEffects()
{
	// При первом появлении эффекта в кадре вместо копоти на мгновение был виден серый квадрат
	// Материалы нужно успеть показать движку до того, как игрок увидит сцену
	// В сюжетной комнате пробные эффекты могут пережить затемнение,
	// а след на полу останется и после начала диалога
	if (IsStory() && Story.GetId() == TEXT("ch3a") && GetNetMode() != NM_DedicatedServer)
	{
		if (UMaterialInterface* Fire = LoadObject<UMaterialInterface>(nullptr,
			TEXT("/Game/TunnelWar/FX/M_StructureFire.M_StructureFire"), nullptr, LOAD_NoWarn | LOAD_Quiet))
		{
			Fire->EnsureIsComplete();
		}
		return true;
	}
	if (IsMenuMode() || IsStory() || GetNetMode() == NM_DedicatedServer)
	{
		return true;
	}
	ATWDigGrid* G = EnsureGrid();
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (!G || !PC || !PC->PlayerCameraManager)
	{
		return false;
	}
	const FVector Cam = PC->PlayerCameraManager->GetCameraLocation();
	const FVector Dir = PC->PlayerCameraManager->GetCameraRotation().Vector();
	const float FloorZ = G->GetActorLocation().Z;
	FVector Focus = Cam + Dir * 1500.f;
	if (Dir.Z < -0.05f)
	{
		Focus = Cam + Dir * ((FloorZ - Cam.Z) / Dir.Z);
	}
	Focus.Z = FloorZ;
	FActorSpawnParameters SP;
	SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (ATWExplosionFX* Fx = GetWorld()->SpawnActor<ATWExplosionFX>(ATWExplosionFX::StaticClass(), Focus, FRotator::ZeroRotator, SP))
	{
		// Маленький эффект отсекался по размеру на экране. Полный размер скрывает экран загрузки
		Fx->SetWarmup();
		Fx->Init(200.f, false, 300.f);
	}
	if (UMaterialInterface* Mat = GetScorchMaterial())
	{
		// копоть остаётся навсегда («старая подпалина») — пока в кадре есть хоть одна декаль, буфер декалей уже готов,
		// и первый настоящий взрыв не рисует серый квадрат (второй взрыв был чистым именно потому, что копоть от первого лежала)
		if (UDecalComponent* D = UGameplayStatics::SpawnDecalAtLocation(this, Mat, FVector(45.f, 70.f, 70.f), FVector(Focus.X + 260.f, Focus.Y - 180.f, FloorZ + 6.f), FRotator(-90.f, 37.f, 0.f), 0.f))
		{
			D->SetFadeScreenSize(0.f);
			D->SetSortOrder(-1);
		}
	}
	// и настоящая «старая» воронка — пересборка куска пола с воронкой впервые давала на 1-м кадре серый квадрат
	// (на снимке 0.05 с, ещё ДО копоти; второй взрыв чистый) — пусть первая случится под экраном загрузки
	G->AddScorchAt(FVector(Focus.X + 260.f, Focus.Y - 180.f, 0.f));
	// так же прогреваем «призраков» укрытий (M_TWGhost на скелетной модели бойца) и газ (M_TWGas на
	// процедурной сетке) — их шейдеры тоже собирались при первом показе. Настоящее облако газа не годится — оно травит.
	FActorSpawnParameters WP;
	WP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	WP.ObjectFlags |= RF_Transient;
	if (AActor* Warm = GetWorld()->SpawnActor<AActor>(AActor::StaticClass(), FTransform(Focus), WP))
	{
		USceneComponent* R = NewObject<USceneComponent>(Warm, TEXT("WarmRoot"));
		Warm->SetRootComponent(R);
		R->RegisterComponent();
		Warm->SetActorLocation(Focus);
		int32 Parts = 0;
		if (UMaterialInterface* GhostBase = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/TunnelWar/Materials/M_TWGhost.M_TWGhost"), nullptr, LOAD_NoWarn | LOAD_Quiet))
		{
			USkeletalMesh* SM = nullptr;
			for (TActorIterator<ATWUnit> It(GetWorld()); It && !SM; ++It)
			{
				SM = It->GetGhostMesh();
			}
			if (SM)
			{
				USkeletalMeshComponent* C = NewObject<USkeletalMeshComponent>(Warm, TEXT("WarmGhost"));
				C->SetupAttachment(R);
				C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				C->SetCastShadow(false);
				C->SetSkeletalMesh(SM);
				C->RegisterComponent();
				C->SetRelativeLocation(FVector(-220.f, 160.f, 0.f));
				UMaterialInstanceDynamic* GM = UMaterialInstanceDynamic::Create(GhostBase, Warm);
				GM->SetScalarParameterValue(TEXT("Opacity"), 0.4f);
				for (int32 i = 0; i < C->GetNumMaterials(); ++i)
				{
					C->SetMaterial(i, GM);
				}
				++Parts;
			}
		}
		if (UMaterialInterface* GasBase = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/TunnelWar/Materials/M_TWGas.M_TWGas"), nullptr, LOAD_NoWarn | LOAD_Quiet))
		{
			UProceduralMeshComponent* PM = NewObject<UProceduralMeshComponent>(Warm, TEXT("WarmGas"));
			PM->SetupAttachment(R);
			PM->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			PM->SetCastShadow(false);
			PM->RegisterComponent();
			const float H = 150.f;
			TArray<FVector> V = { FVector(-H, -H, 40.f), FVector(H, -H, 40.f), FVector(H, H, 40.f), FVector(-H, H, 40.f) };
			TArray<int32> Tri = { 0, 2, 1, 0, 3, 2 };
			TArray<FVector> N = { FVector::UpVector, FVector::UpVector, FVector::UpVector, FVector::UpVector };
			TArray<FVector2D> UV = { FVector2D(0, 0), FVector2D(1, 0), FVector2D(1, 1), FVector2D(0, 1) };
			TArray<FLinearColor> Col = { FLinearColor(1, 1, 1, 0.5f), FLinearColor(1, 1, 1, 0.5f), FLinearColor(1, 1, 1, 0.5f), FLinearColor(1, 1, 1, 0.5f) };
			TArray<FProcMeshTangent> Tan = { FProcMeshTangent(1, 0, 0), FProcMeshTangent(1, 0, 0), FProcMeshTangent(1, 0, 0), FProcMeshTangent(1, 0, 0) };
			PM->CreateMeshSection_LinearColor(0, V, Tri, N, UV, Col, Tan, false);
			PM->SetRelativeLocation(FVector(180.f, 220.f, 0.f));
			PM->SetMaterial(0, UMaterialInstanceDynamic::Create(GasBase, Warm));
			++Parts;
		}
		Warm->SetLifeSpan(3.0f);
		UE_LOG(LogTemp, Log, TEXT("TWPerf: ghost/gas warm-up parts %d"), Parts);
	}
	UE_LOG(LogTemp, Log, TEXT("TWPerf: effects warm-up at %s"), *Focus.ToString());
	return true;
}

float ATWGameMode::GetPreloadProgress() const
{
	return PreloadHandle && PreloadHandle->IsLoadingInProgress() ? PreloadHandle->GetLoadProgress() : -1.f;
}

static FString SoundPackage(const FString& Name)
{
	const bool bVoice = Name.StartsWith(TEXT("V_")) || Name.StartsWith(TEXT("H_"));
	return FString(bVoice ? TEXT("/Game/TunnelWar/Audio/Voice/") : TEXT("/Game/TunnelWar/Audio/")) + Name;
}

void ATWGameMode::QueueLevelAudio()
{
	if (bMenuMode) { return; }
	TSet<FString> Direct, Positional, Critical, UITextures;
	if (Story.IsActive())
		Story.CollectPreloadAssets(*this, Direct, Positional, Critical, UITextures);
	else if (GetWorld()->GetAudioDeviceRaw())
	{
		FTWBarks::CollectNamedAudio(Critical, ETWFaction::KingsLeave);
		FTWBarks::CollectNamedAudio(Critical, ETWFaction::QueensDecree);
	}
	Direct.Append(Critical);
	TArray<FSoftObjectPath> Paths;
	for (const FString& Path : UITextures)
	{
		Paths.Emplace(FString::Printf(TEXT("/Game/TunnelWar/UI/%s.%s"), *Path, *FPaths::GetCleanFilename(Path)));
	}
	if (!GetWorld()->GetAudioDeviceRaw()) { Direct.Reset(); Positional.Reset(); }
	auto Add = [this, &Paths](const FString& Name, bool bCritical)
	{
		const FString Package = SoundPackage(Name);
		if (!FPackageName::DoesPackageExist(Package)) { return false; }
		Paths.AddUnique(FSoftObjectPath(Package + TEXT(".") + Name));
		if (bCritical) { CriticalStoryAudioNames.Add(FName(*Name)); }
		return true;
	};
	for (const FString& Name : Direct) { Add(Name, Critical.Contains(Name)); }
	for (const FString& Name : Positional)
	{
		const bool bCritical = Critical.Contains(Name);
		Add(Name, bCritical);
		// Match the near and far numbered alternatives selected by PlaySfx.
		for (const TCHAR* Prefix : { TEXT("_"), TEXT("_far_") })
		{
			for (int32 Index = 0; Index < 16; ++Index)
			{
				if (!Add(Name + Prefix + FString::FromInt(Index), bCritical)) { break; }
			}
		}
	}
	if (!Paths.IsEmpty())
	{
		// This manager belongs to this world. The menu's shared handle may already
		// be complete and does not own mission-specific recordings on integrated GPUs.
		StoryAudioHandle = Streamable.RequestAsyncLoad(MoveTemp(Paths), FStreamableDelegate());
	}
}

bool ATWGameMode::PrepareLevelAudio()
{
	if (!StoryAudioHandle) { return true; }
	if (StoryAudioHandle->IsLoadingInProgress()) { return false; }
	TArray<USoundWave*> Waves;
	TArray<UTexture*> Textures;
	StoryAudioHandle->ForEachLoadedAsset([&](UObject* Asset)
	{
		if (USoundWave* Wave = Cast<USoundWave>(Asset)) { Waves.Add(Wave); }
		else if (UTexture2D* Texture = Cast<UTexture2D>(Asset)) { Textures.Add(Texture); }
	});
#if WITH_EDITOR
	for (UTexture* Texture : Textures)
	{
		if (Texture->IsCompiling()) { return false; }
	}
	for (USoundWave* Wave : Waves)
	{
		if (Wave && Wave->IsCompiling()) { return false; }
	}
	// Completed workers may still be registered with the editor until the next manager tick.
	FSoundWaveCompilingManager::Get().FinishCompilation(Waves);
	FTextureCompilingManager::Get().FinishCompilation(Textures);
#endif
	if (!GUsingNullRHI && GetNetMode() != NM_DedicatedServer)
	{
		bool bWaitingForTextures = false;
		for (UTexture* Texture : Textures)
		{
			if (!Texture->IsFullyStreamedIn())
			{
				Texture->SetForceMipLevelsToBeResident(5.f);
				bWaitingForTextures = true;
			}
			bWaitingForTextures |= Texture->HasPendingInitOrStreaming();
		}
		if (bWaitingForTextures) { return false; }
	}
	for (UTexture* Texture : Textures)
	{
		StoryUITextures.Add(CastChecked<UTexture2D>(Texture));
		UE_LOG(LogTemp, Log, TEXT("TWStory UI texture prepared %s for %s"), *Texture->GetName(), *Story.GetId());
	}
	for (USoundWave* Wave : Waves)
	{
		if (!Wave) { continue; }
		SoundCache.Add(Wave->GetFName(), Wave);
		if (Wave->ShouldUseStreamCaching())
		{
			Wave->GetZerothChunk();
			if (CriticalStoryAudioNames.Contains(Wave->GetFName()) && Wave->GetNumChunks() > 1)
			{
				// Pin the first streamed block until this world is released, including in editor -game.
				Wave->GetHandleForChunkOfAudio([this, Wave](FAudioChunkHandle&& Chunk)
				{
					if (Chunk.IsValid())
					{
						UE_LOG(LogTemp, Log, TEXT("TWStory audio primed %s chunk=1 bytes=%u"), *Wave->GetName(), Chunk.Num());
						StoryAudioChunks.Add(MoveTemp(Chunk));
					}
				}, true);
			}
		}
		else if (Wave->InitAudioResource(Wave->GetRuntimeFormat()))
		{
			UE_LOG(LogTemp, Log, TEXT("TWStory audio primed %s inline_bytes=%d"), *Wave->GetName(), Wave->GetResourceSize());
		}
	}
	UE_LOG(LogTemp, Log, TEXT("TWStory audio prepared %d assets for %s"), Waves.Num(), *Story.GetId());
	StoryAudioHandle.Reset(); // The world's caches retain the recordings and notebook pages.
	return true;
}

void ATWGameMode::PreloadAssets()
{
#if !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(), TEXT("twskippreload")))
	{
		return;
	}
#endif
	QueueLevelAudio();
	// The global streamable manager owns the active request across map travel. A new
	// world can join the menu's in-flight request or reuse its loaded assets.
	static TWeakPtr<FStreamableHandle> SharedRequest;
	const bool bGlobal = UAssetManager::IsInitialized();
	PreloadStart = FPlatformTime::Seconds();
	if (bGlobal)
	{
		PreloadHandle = SharedRequest.Pin();
		if (PreloadHandle && PreloadHandle->IsActive() && !PreloadHandle->HasError())
		{
			UE_LOG(LogTemp, Log, TEXT("TWPerf: reusing %s preload"), PreloadHandle->HasLoadCompleted() ? TEXT("completed") : TEXT("pending"));
			return;
		}
		if (PreloadHandle) { PreloadHandle->ReleaseHandle(); }
		PreloadHandle.Reset();
	}
	TArray<FSoftObjectPath> Paths;
	Paths.Emplace(TEXT("/Game/TunnelWar/FX/M_StructureFire.M_StructureFire"));
	const FString ContentDir = FPaths::ProjectContentDir();
	// A managed preload survives map travel. On low-memory integrated GPUs, pin
	// only common surfaces; each scene already loads the actors and audio it uses.
	constexpr uint64 OneGiB = 1024ull * 1024ull * 1024ull;
	const bool bSharedMemory = GRHIGlobals.DeviceIsIntegrated && GRHIGlobals.GpuInfo.DedicatedVideoMemory <= OneGiB;
	TArray<const TCHAR*, TInlineAllocator<3>> Folders = { TEXT("TunnelWar/Materials") };
	if (!bSharedMemory)
	{
		Folders.Add(TEXT("TunnelWar/Characters"));
		Folders.Add(TEXT("TunnelWar/Audio"));
	}
	for (const TCHAR* Sub : Folders)
	{
		TArray<FString> Files;
		IFileManager::Get().FindFilesRecursive(Files, *(ContentDir / Sub), TEXT("*.uasset"), true, false);
		for (const FString& F : Files)
		{
			FString Pkg;
			if (FPackageName::TryConvertFilenameToLongPackageName(F, Pkg))
			{
				Paths.Add(FSoftObjectPath(Pkg + TEXT(".") + FPaths::GetBaseFilename(F)));
			}
		}
	}
	const int32 Num = Paths.Num();
	if (Num > 0)
	{
		FStreamableManager& SM = bGlobal ? UAssetManager::GetStreamableManager() : Streamable;
		PreloadHandle = SM.RequestAsyncLoad(MoveTemp(Paths), FStreamableDelegate(), FStreamableManager::DefaultAsyncLoadPriority, bGlobal, false, TEXT("TWPreload"));
		if (bGlobal) { SharedRequest = PreloadHandle; }
	}
		UE_LOG(LogTemp, Log, TEXT("TWPerf: queued async preload for %d assets (%s) in %.0f ms"), Num,
			bSharedMemory ? TEXT("surfaces, scene-based character/audio loading") : TEXT("full library"),
			(FPlatformTime::Seconds() - PreloadStart) * 1000.0);
}

void ATWGameMode::SpawnLights()
{
	UWorld* World = GetWorld();
	if (!World || !Grid)
	{
		return;
	}

	const bool bStoryFill = IsStory() && Story.Rule(TEXT("dialogue_camera"), false);
	// Основной свет с тенями
	if (ADirectionalLight* Key = World->SpawnActor<ADirectionalLight>(FVector::ZeroVector, FRotator(-62.f, 40.f, 0.f)))
	{
		ULightComponent* LC = Key->GetLightComponent();
		LC->SetMobility(EComponentMobility::Movable);
		LC->SetIntensity(3.0f);
		LC->SetLightColor(bStoryFill ? FLinearColor(0.94f, 0.89f, 0.83f) : FLinearColor(0.72f, 0.78f, 0.9f));
		if (UDirectionalLightComponent* DLC = Cast<UDirectionalLightComponent>(LC))
		{
			DLC->ForwardShadingPriority = 1; // главный свет
			DLC->SetDynamicShadowDistanceMovableLight(9000.f);
			DLC->SetDynamicShadowCascades(2);
		}
	}

	// Заполняющий свет без теней — чтобы стены не были чёрными
	if (ADirectionalLight* Fill = World->SpawnActor<ADirectionalLight>(FVector::ZeroVector, FRotator(-35.f, 220.f, 0.f)))
	{
		ULightComponent* LC = Fill->GetLightComponent();
		LC->SetMobility(EComponentMobility::Movable);
		LC->SetIntensity(bStoryFill ? 1.9f : 1.1f);
		LC->SetCastShadows(false);
		if (UDirectionalLightComponent* DLC = Cast<UDirectionalLightComponent>(LC))
		{
			DLC->ForwardShadingPriority = 0;
		}
		LC->SetLightColor(bStoryFill ? FLinearColor(0.74f, 0.76f, 0.86f) : FLinearColor(0.5f, 0.55f, 0.75f));
	}

	// Фонари на базах (без теней — дёшево)
	auto SpawnCaveLight = [this, World](const FIntPoint& Cell, const FLinearColor& Color)
	{
		const FVector Location = Grid->CellToWorld(Cell) + FVector(0, 0, 250);
		if (APointLight* Light = World->SpawnActor<APointLight>(Location, FRotator::ZeroRotator))
		{
			if (UPointLightComponent* PLC = Cast<UPointLightComponent>(Light->GetLightComponent()))
			{
				PLC->SetMobility(EComponentMobility::Movable);
				PLC->SetCastShadows(false);
				PLC->SetIntensityUnits(ELightUnits::Candelas);
				PLC->SetIntensity(40.f);
				PLC->SetAttenuationRadius(1500.f);
				PLC->SetLightColor(Color);
			}
		}
	};
	SpawnCaveLight(Grid->GetBaseCell(ETWFaction::KingsLeave), FLinearColor(0.75f, 0.6f, 1.f));
	SpawnCaveLight(Grid->GetBaseCell(ETWFaction::QueensDecree), FLinearColor(1.f, 0.9f, 0.65f));
	// тусклые фонари у точек захвата и у части фонарей на рельсах
	for (const FIntPoint& P : Grid->GetPointCells())
	{
		SpawnCaveLight(P, FLinearColor(1.f, 0.62f, 0.3f));
	}
	SpawnAtmosphere();
}

void ATWGameMode::SpawnCapturePoints()
{
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	int32 Index = 0;
	for (const FIntPoint& Cell : Grid->GetPointCells())
	{
		if (ATWCapturePoint* Point = GetWorld()->SpawnActor<ATWCapturePoint>(ATWCapturePoint::StaticClass(),
			Grid->CellToWorld(Cell), FRotator::ZeroRotator, Params))
		{
			Point->InitPoint(Grid, Cell, Index++);
			CapturePoints.Add(Point);
		}
	}
}

void ATWGameMode::SpawnStartingUnits()
{
	// Стартовый отряд: солдаты, щитовик, медик, траппер, знаменосец, офицер
	static const ETWUnitClass StartSquad[] = { ETWUnitClass::Soldier, ETWUnitClass::Soldier, ETWUnitClass::Shield,
		ETWUnitClass::Medic, ETWUnitClass::Trapper, ETWUnitClass::Banner, ETWUnitClass::Officer, ETWUnitClass::Engineer };
	// в настоящей игре стартовый отряд привозит бронепоезд (в меню и отладочных режимах — сразу на базе)
	if (bSandbox)
	{
		// песочница: небольшой отряд игрока сразу на базе, без врагов и охраны точек — остальное игрок ставит сам
		static const ETWUnitClass SbSquad[] = { ETWUnitClass::Soldier, ETWUnitClass::Soldier, ETWUnitClass::Officer, ETWUnitClass::Medic,
			ETWUnitClass::Shield, ETWUnitClass::Banner };
		TArray<FIntPoint> Cells;
		const int32 NumSq = static_cast<int32>(UE_ARRAY_COUNT(SbSquad));
		Grid->CollectOpenCellsNear(Grid->GetBaseCell(PlayerSide), NumSq, Cells);
		for (int32 i = 0; i < Cells.Num() && i < NumSq; ++i)
		{
			SpawnUnit(PlayerSide, SbSquad[i], Cells[i]);
		}
		return;
	}
	const bool bByTrain = !bMenuMode && DebugLookClass < 0 && !bDebugBarks && !bDebugWound && !bDebugPatch && !bDebugBrace && !bDebugGas && !bDebugNade && DebugBooms == 0;
	for (ETWFaction Faction : { ETWFaction::KingsLeave, ETWFaction::QueensDecree })
	{
		if (bByTrain)
		{
			const int32 i = static_cast<int32>(Faction);
			for (int32 k = 0; k < StartingUnitsPerFaction; ++k)
			{
				Orders[i].Add(StartSquad[k % UE_ARRAY_COUNT(StartSquad)]);
			}
			TrainTimer[i] = 0.5f;
			continue;
		}
		TArray<FIntPoint> Cells;
		Grid->CollectOpenCellsNear(Grid->GetBaseCell(Faction), StartingUnitsPerFaction, Cells);
		for (int32 i = 0; i < Cells.Num(); ++i)
		{
			SpawnUnit(Faction, StartSquad[i % UE_ARRAY_COUNT(StartSquad)], Cells[i]);
		}
	}

	// Маленькие группы орков охраняют точки
	for (const FIntPoint& Point : Grid->GetPointCells())
	{
		TArray<FIntPoint> Cells;
		Grid->CollectOpenCellsNear(Point, OrcsPerPoint, Cells);
		for (const FIntPoint& Cell : Cells)
		{
			SpawnUnit(ETWFaction::Infected, ETWUnitClass::Ghoul, Cell);
		}
	}
}


// Юниты


ATWUnit* ATWGameMode::SpawnUnit(ETWFaction Faction, ETWUnitClass Class, const FIntPoint& Cell, ETWFaction Look, int32 Variant, const FString& Practice)
{
	if (!Grid)
	{
		return nullptr;
	}

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	const double T0 = FPlatformTime::Seconds();
	const FVector Offset(FMath::FRandRange(-40.f, 40.f), FMath::FRandRange(-40.f, 40.f), 0.f);
	ATWUnit* Unit = GetWorld()->SpawnActor<ATWUnit>(ATWUnit::StaticClass(), Grid->CellToWorld(Cell) + Offset,
		FRotator(0.f, FMath::FRandRange(0.f, 360.f), 0.f), Params);
	const double T1 = FPlatformTime::Seconds();
	if (Unit)
	{
		if (!Practice.IsEmpty())
		{
			Unit->SetStoryPracticeTarget(Practice);
		}
		Unit->InitUnit(Grid, Faction, Class, Look, Variant);
	}
	const double T2 = FPlatformTime::Seconds();
	if (T2 - T0 > 0.004)
	{
		UE_LOG(LogTemp, Log, TEXT("TWPerf: SpawnUnit class %d: spawn %.1f ms, init %.1f ms"), static_cast<int32>(Class), (T1 - T0) * 1000.0, (T2 - T1) * 1000.0);
	}
	return Unit;
}

bool ATWGameMode::TryBuyUnit(ETWFaction Faction, ETWUnitClass Class)
{
	if (bMatchOver || Faction == ETWFaction::Infected)
	{
		return false;
	}

	const int32 FactionIndex = static_cast<int32>(Faction);
	const int32 Cost = TW::GetStats(Class).Cost;
	if (Supplies[FactionIndex] < Cost || CountUnits(Faction) + Orders[FactionIndex].Num() >= MaxUnitsPerFaction)
	{
		return false;
	}
	if (!bMenuMode && !bSandbox)
	{
		// заказ едет бронепоездом: копим 10 с и везём всех разом
		Supplies[FactionIndex] -= Cost;
		Orders[FactionIndex].Add(Class);
		if (Orders[FactionIndex].Num() == 1 && !bTrainOut[FactionIndex])
		{
			TrainTimer[FactionIndex] = 10.f;
		}
		return true;
	}

	TArray<FIntPoint> Cells;
	Grid->CollectOpenCellsNear(Grid->GetBaseCell(Faction), 12, Cells);
	if (Cells.Num() == 0)
	{
		return false;
	}

	if (SpawnUnit(Faction, Class, Cells[Rng.RandRange(0, Cells.Num() - 1)]))
	{
		Supplies[FactionIndex] -= Cost;
		return true;
	}
	return false;
}

void ATWGameMode::RegisterUnit(ATWUnit* Unit)
{
	if (Unit)
	{
		Units.AddUnique(Unit);
	}
}

void ATWGameMode::UnregisterUnit(ATWUnit* Unit)
{
	Units.Remove(Unit);
}

int32 ATWGameMode::CountUnits(ETWFaction Faction) const
{
	int32 Count = 0;
	for (const ATWUnit* Unit : Units)
	{
		if (Unit && Unit->IsAlive() && Unit->GetFaction() == Faction)
		{
			++Count;
		}
	}
	return Count;
}

ATWUnit* ATWGameMode::FindNearestEnemy(const ATWUnit* Seeker, float MaxRange) const
{
	if (!Seeker || !Grid)
	{
		return nullptr;
	}

	const FVector From = Seeker->GetActorLocation();
	ATWUnit* Best = nullptr;
	float BestDistSq = MaxRange * MaxRange;

	for (ATWUnit* Unit : Units)
	{
		if (!Unit || !Unit->IsActive() || !TW::AreEnemies(Seeker->GetFaction(), Unit->GetFaction()) || Unit->IsStoryPassive())
		{
			continue;
		}
		const float DistSq = FVector::DistSquared2D(From, Unit->GetActorLocation());
		if (DistSq < BestDistSq && Grid->HasLineOfSight(From, Unit->GetActorLocation()))
		{
			BestDistSq = DistSq;
			Best = Unit;
		}
	}
	return Best;
}

bool ATWGameMode::HasAuraNear(ETWFaction Faction, ETWUnitClass Class, const FVector& Location, float Radius) const
{
	const float RadiusSq = Radius * Radius;
	for (const ATWUnit* Unit : Units)
	{
		if (Unit && Unit->IsActive() && Unit->GetFaction() == Faction && Unit->GetUnitClass() == Class
			&& FVector::DistSquared2D(Unit->GetActorLocation(), Location) <= RadiusSq)
		{
			return true;
		}
	}
	return false;
}

void ATWGameMode::AddPing(ETWFaction Faction, const FVector& At, const TCHAR* Icon, const FLinearColor& Tint, float Time)
{
	if (Pings.Num() >= 24)
	{
		Pings.RemoveAt(0);
	}
	FTWPing P;
	P.At = At;
	P.Icon = Icon;
	P.Tint = Tint;
	P.Faction = Faction;
	P.TimeLeft = Time;
	Pings.Add(P);
}

void ATWGameMode::OnCrateLooted(ETWFaction Faction, const FVector& Where)
{
	AddPing(Faction, Where + FVector(0, 0, 80), TEXT("I_EvLoot"), FLinearColor(1.f, 0.9f, 0.6f), 2.5f);
	if (Faction == ETWFaction::Infected)
	{
		return;
	}
	const int32 Gain = 25 + FMath::RandRange(0, 3) * 5;
	Supplies[static_cast<int32>(Faction)] += Gain;
	PlaySfx(TEXT("S_Buy"), Where, 0.7f, 0.05f);
	AddEffect(ETWFx::Dust, Where + FVector(0, 0, 40), 40.f, 0.8f);
	PushNotice(Faction, FString::Printf(TEXT("Ящик вскрыт: +%d припасов, гранаты и фильтры пополнены"), Gain), Where, false);
}

void ATWGameMode::TickTrains(float DeltaSeconds)
{
	if (!Grid || bMenuMode)
	{
		return;
	}
	for (int32 i = 0; i < 2; ++i)
	{
		if (Orders[i].Num() == 0 || bTrainOut[i])
		{
			continue;
		}
		TrainTimer[i] -= DeltaSeconds;
		if (TrainTimer[i] > 0.f)
		{
			continue;
		}
		const ETWFaction F = static_cast<ETWFaction>(i);
		FVector Start, Stop, Dir;
		Grid->GetTrainPath(F, Start, Stop, Dir);
		FActorSpawnParameters Sp;
		Sp.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		if (ATWTrain* T = GetWorld()->SpawnActor<ATWTrain>(ATWTrain::StaticClass(), Start, Dir.Rotation(), Sp))
		{
			T->Init(F, Start, Stop, Dir, Orders[i]);
			Trains.Add(T);
			Orders[i].Reset();
			bTrainOut[i] = true;
			if (F == GetPlayerFaction())
			{
				PushNotice(F, TEXT("Бронепоезд прибывает с подкреплением   [Пробел — показать]"), Stop, false);
			}
		}
	}
}

bool ATWGameMode::IsTrainBlocking(const FVector& A, const FVector& B, float Margin) const
{
	for (const TWeakObjectPtr<ATWTrain>& T : Trains)
	{
		if (T.IsValid() && T->BlocksSegment(A, B, Margin))
		{
			return true;
		}
	}
	return false;
}

void ATWGameMode::OnTrainGone(ETWFaction Faction)
{
	if (Faction == ETWFaction::Infected)
	{
		return;
	}
	const int32 i = static_cast<int32>(Faction);
	bTrainOut[i] = false;
	Trains.RemoveAll([](const TWeakObjectPtr<ATWTrain>& T) { return !T.IsValid() || T->IsActorBeingDestroyed(); });
	if (Orders[i].Num() > 0)
	{
		TrainTimer[i] = 10.f;   // следующий рейс
	}
}

void ATWGameMode::TickGhoulDirector(float DeltaSeconds)
{
	TW_PERF(GhoulDir);
	GhoulThink -= DeltaSeconds;
	if (GhoulThink > 0.f || !Grid || bMenuMode)
	{
		return;
	}
	GhoulThink = 2.f;
	const double Now = GetWorld()->GetTimeSeconds();
	for (ATWUnit* G : Units)
	{
		if (!G || !G->IsActive() || G->GetFaction() != ETWFaction::Infected || !G->IsIdle() || G->IsStoryPassive())
		{
			continue;
		}
		const FVector Me = G->GetActorLocation();
		// 1) запах крови: ближайший раненый (лежит) в 25 м
		FVector Goal = FVector::ZeroVector;
		float Best = 2500.f * 2500.f;
		for (const ATWUnit* U : Units)
		{
			if (U && U->IsAlive() && U->IsDowned() && U->GetFaction() != ETWFaction::Infected)
			{
				const float D = FVector::DistSquared2D(U->GetActorLocation(), Me);
				if (D < Best)
				{
					Best = D;
					Goal = U->GetActorLocation();
				}
			}
		}
		// 2) шум боя за последние 15 с в 35 м — вся стая туда
		if (Goal.IsZero() && Now - LastNoiseTime < 15.0 && FVector::DistSquared2D(LastNoise, Me) < 3500.f * 3500.f)
		{
			Goal = LastNoise + FVector(FMath::FRandRange(-150.f, 150.f), FMath::FRandRange(-150.f, 150.f), 0.f);
		}
		// 3) иначе — к ближайшему живому человеку (чуют), но не дальше 45 м
		if (Goal.IsZero())
		{
			Best = 4500.f * 4500.f;
			for (const ATWUnit* U : Units)
			{
				if (U && U->IsActive() && U->GetFaction() != ETWFaction::Infected)
				{
					const float D = FVector::DistSquared2D(U->GetActorLocation(), Me);
					if (D < Best)
					{
						Best = D;
						Goal = U->GetActorLocation();
					}
				}
			}
		}
		if (!Goal.IsZero() && FVector::DistSquared2D(Goal, Me) > 250.f * 250.f)
		{
			G->CommandMoveTo(Grid->WorldToCell(Goal), false);
		}
	}
}

void ATWGameMode::RegisterFlare(ATWFlare* Flare)
{
	Flares.Add(Flare);
}

bool ATWGameMode::IsLitByFlare(const FVector& Location) const
{
	for (const TWeakObjectPtr<ATWFlare>& F : Flares)
	{
		if (F.IsValid() && F->IsBurning() && FVector::DistSquared2D(F->GetActorLocation(), Location) < FMath::Square(ATWFlare::Radius))
		{
			return true;
		}
	}
	return false;
}

void ATWGameMode::OnUnitKilled(ATWUnit* Victim, ATWUnit* Killer)
{
	if (Story.IsActive())
	{
		Story.OnUnitKilled(*this, Victim);
	}
	if (Victim && Victim->GetFaction() != ETWFaction::Infected)
	{
		// значок над местом гибели: командир — фуражка с крестом, остальные — череп
		AddPing(Victim->GetFaction(), Victim->GetActorLocation() + FVector(0, 0, 120),
			Victim->GetUnitClass() == ETWUnitClass::Officer ? TEXT("I_EvOfficer") : TEXT("I_EvDead"), FLinearColor::White, 3.5f);
	}
	// свой павший — жетон в HUD
	if (Victim && !bMenuMode && Victim->GetFaction() == GetPlayerFaction())
	{
		FTWFallen Fa;
		const FString Cls = TW::ClassName(Victim->GetUnitClass());
		const FString Sp = FTWBarks::SpeakerName(Victim);
		Fa.Name = Sp.Len() > Cls.Len() ? Sp.RightChop(Cls.Len()).TrimStart() : FString();
		Fa.Class = Victim->GetUnitClass();
		Fa.Time = GetWorld()->GetTimeSeconds();
		Fallen.Add(Fa);
		if (Fallen.Num() > 12)
		{
			Fallen.RemoveAt(0);
		}
	}
	// Награда припасами за убийство
	if (Killer && Victim && Killer->GetFaction() != ETWFaction::Infected && TW::AreEnemies(Killer->GetFaction(), Victim->GetFaction()))
	{
		Supplies[static_cast<int32>(Killer->GetFaction())] += Victim->GetFaction() == ETWFaction::Infected ? 12.f : 18.f;
	}
	// погиб твой офицер — тяжёлая нота
	if (Victim && !bMenuMode && Victim->GetUnitClass() == ETWUnitClass::Officer && Victim->GetFaction() == PlayerSide)
	{
		if (USoundBase* St = GetSound(TEXT("S_StingOfficer")))
		{
			UGameplayStatics::PlaySound2D(this, St, 0.6f * TWSettings::AmbientGain());
		}
	}
	// товарищ рядом видел, как погиб свой
	if (Victim && Victim->GetFaction() != ETWFaction::Infected && FMath::FRand() < 0.75f)
	{
		if (Victim->GetUnitClass() == ETWUnitClass::Officer)
		{
			// командир: «Командира убили!» / гули — «Эта тварь сожрала командира!»
			Barks.FriendReacts(*this, Victim, (Killer && Killer->GetFaction() == ETWFaction::Infected) ? ETWBark::OfficerEaten : ETWBark::OfficerDown);
		}
		else if (FMath::FRand() > 0.6f || !Barks.FriendReactsNamed(*this, Victim))
		{
			Barks.FriendReacts(*this, Victim, ETWBark::Comrade);   // «Его убили!», «Брат!..»
		}
	}
	TryOfficerRally(Victim);
}

void ATWGameMode::TryOfficerRally(const ATWUnit* Victim)
{
	if (!Victim || Victim->GetFaction() == ETWFaction::Infected)
	{
		return;
	}
	const int32 F = static_cast<int32>(Victim->GetFaction());
	if (F < 0 || F > 2)
	{
		return;
	}
	// «накал потерь» затухает за ~10 с: две-три смерти подряд — и офицер берёт людей в руки
	const double Now = GetWorld()->GetTimeSeconds();
	LossHeat[F] = LossHeat[F] * FMath::Exp(-static_cast<float>(Now - LossTime[F]) / 10.f) + 1.f;
	LossTime[F] = Now;
	if (LossHeat[F] < 2.2f || Now < RallyNext[F])
	{
		return;
	}
	ATWUnit* Officer = nullptr;
	float BestSq = 2600.f * 2600.f;
	for (ATWUnit* U : Units)
	{
		if (U && U != Victim && U->IsActive() && U->GetFaction() == Victim->GetFaction() && U->GetUnitClass() == ETWUnitClass::Officer)
		{
			const float D = FVector::DistSquared2D(U->GetActorLocation(), Victim->GetActorLocation());
			if (D < BestSq)
			{
				BestSq = D;
				Officer = U;
			}
		}
	}
	if (!Officer)
	{
		return;
	}
	RallyNext[F] = Now + 35.0;
	LossHeat[F] = 0.f;
	Barks.Say(*this, Officer, ETWBark::Rally);
	// бойцы рядом приходят в себя: меньше подавления, короткое «Стойко!» (−25% урона), если нет другого приказа
	for (ATWUnit* U : Units)
	{
		if (U && U->IsActive() && U->GetFaction() == Officer->GetFaction()
			&& FVector::DistSquared2D(U->GetActorLocation(), Officer->GetActorLocation()) < 1600.f * 1600.f)
		{
			U->ReduceSuppression(0.5f);
			if (U->GetBuff() == 0)
			{
				U->ApplyBuff(1, 6.f);
			}
		}
	}
}


// Экономика, боевой дух, волны орков


int32 ATWGameMode::CountOwnedPoints(ETWFaction Faction) const
{
	int32 Count = 0;
	for (const ATWCapturePoint* Point : CapturePoints)
	{
		if (Point && Point->IsOwnedBy(Faction))
		{
			++Count;
		}
	}
	return Count;
}

float ATWGameMode::GetSupplies(ETWFaction Faction) const
{
	return Faction == ETWFaction::Infected ? 0.f : Supplies[static_cast<int32>(Faction)];
}

float ATWGameMode::GetMorale(ETWFaction Faction) const
{
	return Faction == ETWFaction::Infected ? 0.f : Morale[static_cast<int32>(Faction)];
}

void ATWGameMode::OnPointOwnerChanged(ATWCapturePoint* Point)
{
	if (Story.IsActive())
	{
		Story.OnPointChanged(*this, Point);
	}
	UE_LOG(LogTemp, Log, TEXT("Point %d -> %s"), Point ? Point->GetIndex() : -1,
		Point ? TW::FactionName(Point->GetOwnerFaction()) : TEXT("?"));
}

void ATWGameMode::TickEconomy(float DeltaSeconds)
{
	const int32 Owned[2] = { CountOwnedPoints(ETWFaction::KingsLeave), CountOwnedPoints(ETWFaction::QueensDecree) };

	auto IncomeScale = [this](ETWFaction Side)
	{
		if (bMenuMode) return 1.f;
		const bool bPlayer = Side == PlayerSide;
		switch (Difficulty)
		{
		case 0: return bPlayer ? 1.2f : 0.7f;
		case 2: return bPlayer ? 0.9f : 1.4f;
		default: return 1.f;
		}
	};

	for (int32 Side = 0; Side < UE_ARRAY_COUNT(Owned); ++Side)
	{
		const float Income = BaseIncome + IncomePerPoint * Owned[Side];
		Supplies[Side] += Income * IncomeScale(static_cast<ETWFaction>(Side)) * DeltaSeconds;

		const int32 Deficit = Owned[1 - Side] - Owned[Side];
		if (Deficit > 0)
		{
			Morale[Side] = FMath::Max(0.f, Morale[Side] - MoraleDrainPerPoint * Deficit * DeltaSeconds);
		}
	}

	if (!bMatchOver)
	{
		if (Morale[0] <= 0.f) { bMatchOver = true; Winner = ETWFaction::QueensDecree; }
		else if (Morale[1] <= 0.f) { bMatchOver = true; Winner = ETWFaction::KingsLeave; }
	}
}

void ATWGameMode::TickOrcWaves(float DeltaSeconds)
{
	OrcWaveTimer -= DeltaSeconds;
	if (OrcWaveTimer > 0.f || CapturePoints.Num() == 0)
	{
		return;
	}
	OrcWaveTimer = Rng.FRandRange(60.f, 90.f);
	++OrcWaveNumber;

	if (CountUnits(ETWFaction::Infected) > 20)
	{
		return;
	}

	// волна вылезает из стены посреди одного из краёв карты: прогрызают нору наружу
	const FIntPoint Size = Grid->GetSize();
	const int32 Edge = Rng.RandRange(0, 3);
	FIntPoint SpawnCell = Edge == 0 ? FIntPoint(Size.X / 2, 2) : Edge == 1 ? FIntPoint(Size.X / 2, Size.Y - 3)
		: Edge == 2 ? FIntPoint(2, Size.Y / 2) : FIntPoint(Size.X - 3, Size.Y / 2);
	SpawnCell += FIntPoint(Rng.RandRange(-3, 3) * (Edge < 2 ? 1 : 0), Rng.RandRange(-3, 3) * (Edge < 2 ? 0 : 1));
	for (int32 DY = -1; DY <= 1; ++DY)
	{
		for (int32 DX = -1; DX <= 1; ++DX)
		{
			if (Grid->GetCell(SpawnCell + FIntPoint(DX, DY)) == ETWCell::Rock)
			{
				Grid->AddDigProgress(SpawnCell + FIntPoint(DX, DY), 1.0e6f);
			}
		}
	}
	if (!Grid->IsOpen(SpawnCell) && !Grid->FindRemoteOpenCell(Rng, 16, SpawnCell))
	{
		return;
	}
	AddEffect(ETWFx::Dust, Grid->CellToWorld(SpawnCell) + FVector(0, 0, 60), 120.f, 2.f);
	PlaySfx(TEXT("S_Dig2"), Grid->CellToWorld(SpawnCell), 1.f, 0.1f);

	// Цель волны — случайная точка; орки прокопают к ней путь и нападут на всех по дороге
	const ATWCapturePoint* TargetPoint = CapturePoints[Rng.RandRange(0, CapturePoints.Num() - 1)];
	const int32 Count = FMath::Min(3 + OrcWaveNumber / 2 + (Difficulty == 2 ? 2 : 0) - (Difficulty == 0 ? 1 : 0), 9);

	TArray<FIntPoint> Cells;
	Grid->CollectOpenCellsNear(SpawnCell, Count, Cells);
	TArray<FIntPoint> TargetCells;
	Grid->CollectOpenCellsNear(TargetPoint->GetCell(), Count, TargetCells);

	for (int32 i = 0; i < Count; ++i)
	{
		if (ATWUnit* Orc = SpawnUnit(ETWFaction::Infected, ETWUnitClass::Ghoul, Cells[i]))
		{
			Orc->CommandMoveTo(TargetCells[i], false);
		}
	}
	UE_LOG(LogTemp, Log, TEXT("Infected wave %d: %d ghouls"), OrcWaveNumber, Count);
	PushNotice(GetPlayerFaction(), TEXT("Из туннелей лезут заражённые!   [Пробел — показать]"), Grid->CellToWorld(SpawnCell), false);
	PlaySfx2D(TEXT("S_Wave"), 0.9f);
}

void ATWGameMode::AddTracer(const FVector& Start, const FVector& End, const FLinearColor& Color)
{
	// Короткий штрих должен перемещаться по траектории, иначе в кадре остаётся сплошная линия
	const float Dur = FMath::Clamp(FVector::Dist(Start, End) / 17000.f, 0.03f, 0.13f);
	// пуля прошла рядом с точкой обзора — свист; изредка рикошет от камня
	{
		const double Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
		FVector Focus;
		if (GetListenFocus(Focus))
		{
			const FVector F2(Focus.X, Focus.Y, Start.Z);
			const FVector P = FMath::ClosestPointOnSegment(F2, Start, FVector(End.X, End.Y, Start.Z));
			if (FVector::Dist2D(P, Focus) < 450.f && FVector::Dist2D(Start, Focus) > 600.f && Now - LastWhiz > 0.12)
			{
				LastWhiz = Now;
				PlaySfx(TEXT("S_Whiz"), P, 0.55f, 0.1f);
			}
		}
		if (FMath::FRand() < 0.06f && Now - LastRico > 0.4)
		{
			LastRico = Now;
			PlaySfx(TEXT("S_Ricochet"), End, 0.4f, 0.12f);
		}
	}
	Tracers.Add(FTWTracer{ Start, End, Color, Dur, Dur });
}

namespace TWPerfStat
{
	double GMs[Num] = {};
	int32 GCalls[Num] = {};
	const TCHAR* Name(int32 Slot)
	{
		static const TCHAR* N[Num] = { TEXT("unit"), TEXT("combat"), TEXT("follow"), TEXT("separation"), TEXT("anim"), TEXT("gas+inf"),
			TEXT("pathfind"), TEXT("commander"), TEXT("gamemode"), TEXT("fog"), TEXT("barks"), TEXT("ghouldir"), TEXT("hud"), TEXT("controller"), TEXT("grid") };
		return (Slot >= 0 && Slot < Num) ? N[Slot] : TEXT("?");
	}
}

void ATWGameMode::TickAutoResolution(float DeltaSeconds)
{
	// замер (С91) показал — на встроенной видеокарте всё упирается в число пикселей: тени и эффекты
	// ниже дают +1..3 кадра, а рендер в 75 % разрешения — с 47 до 60 (упор в предел 60). Поэтому в режиме «Авто»
	// разрешение рендера плавно снижается (до 67 %), пока видеокарта не укладывается в кадр, и возвращается к 100 %,
	// когда запас есть. Интерфейс рисуется в полном разрешении.
	static IConsoleVariable* CV = IConsoleManager::Get().FindConsoleVariable(TEXT("r.ScreenPercentage"));   // С115: искать один раз (движок предупреждал о частом поиске)
	if (!CV)
	{
		return;
	}
	TWSettings::Load();
	if (TWSettings::Sharpness() != 0)
	{
		if (AutoResPct != 100 || FMath::RoundToInt(CV->GetFloat()) != 100)
		{
			AutoResPct = 100;
			CV->Set(100.f, ECVF_SetByConsole);
		}
		return;
	}
	const float Gpu = FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles(0));
	static const bool bBenchRun = FParse::Param(FCommandLine::Get(), TEXT("twbench"));
	if (Gpu <= 0.f || Gpu > 250.f || !(FApp::HasFocus() || bBenchRun))
	{
		return;   // В фоне Unreal сам ограничивает частоту кадров, а без замера GPU менять масштаб рано
	}
	AutoResGpu = AutoResGpu <= 0.f ? Gpu : FMath::Lerp(AutoResGpu, Gpu, FMath::Min(1.f, DeltaSeconds * 3.f));
	AutoResClock += DeltaSeconds;
	if (AutoResClock < 1.0f)
	{
		return;
	}
	AutoResClock = 0.f;
	int32 Pct = AutoResPct;
	// бюджет кадра 60 к/с = 16.7 мс; держим видеокарту ~15 мс, поднимаем разрешение только при явном запасе
	// С96: нижний предел 58 % (при 67 % в затяжном бою видеокарта всё ещё не успевала: 17.5 мс, 48 к/с)
	if (AutoResGpu > 15.5f && Pct > 58)
	{
		Pct = FMath::Max(58, Pct - (AutoResGpu > 19.f ? 10 : 5));
	}
	else if (AutoResGpu < 11.5f && Pct < 100)
	{
		Pct = FMath::Min(100, Pct + 5);
	}
	if (Pct != AutoResPct || FMath::RoundToInt(CV->GetFloat()) != Pct)
	{
		if (Pct != AutoResPct)
		{
			UE_LOG(LogTemp, Log, TEXT("TWPerf: auto resolution %d%% (gpu %.1f ms)"), Pct, AutoResGpu);
		}
		AutoResPct = Pct;
		CV->Set(static_cast<float>(Pct), ECVF_SetByConsole);
	}
}

void ATWGameMode::Tick(float DeltaSeconds)
{
	TW_PERF(GameMode);
	Super::Tick(DeltaSeconds);
	// окно в фоне — движок сам режет до ~3 кадров/с (333 мс), это не подвисание; раньше лог пух на десятки тысяч строк
	static const bool bBench = FParse::Param(FCommandLine::Get(), TEXT("twbench"));
	const bool bFg = FApp::HasFocus() || bBench;
	if (DeltaSeconds > 0.06f && GetWorld()->GetTimeSeconds() > 1.0 && bFg)
	{
		UE_LOG(LogTemp, Log, TEXT("TWPerf: hitch %.0f ms at %.1f s"), DeltaSeconds * 1000.f, GetWorld()->GetTimeSeconds());
		++PerfHitches;
	}
	TickAutoResolution(DeltaSeconds);
	// сводка раз в 30 с: средний FPS, худший кадр, число рывков, бойцов на поле
	if (bFg)
	{
		PerfTime += DeltaSeconds; ++PerfFrames; PerfWorst = FMath::Max(PerfWorst, DeltaSeconds);
		// С88б: куда уходит кадр — логика (game thread), отрисовка (render thread), видеокарта
		PerfGame += FPlatformTime::ToMilliseconds(GGameThreadTime); PerfRender += FPlatformTime::ToMilliseconds(GRenderThreadTime); PerfGpu += FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles(0));
		if (PerfTime >= 30.f)
		{
			int32 NUnits = 0;
			for (TActorIterator<ATWUnit> It(GetWorld()); It; ++It) { ++NUnits; }
			UE_LOG(LogTemp, Log, TEXT("TWPerf: summary %.0f fps avg, worst %.0f ms, hitches %d, units %d, at %.0f s; game %.1f ms, render %.1f ms, gpu %.1f ms; screen %d%%"),
				PerfFrames / PerfTime, PerfWorst * 1000.f, PerfHitches, NUnits, GetWorld()->GetTimeSeconds(),
				PerfGame / PerfFrames, PerfRender / PerfFrames, PerfGpu / PerfFrames, AutoResPct);
			{
				FString Sys;
				for (int32 k = 0; k < TWPerfStat::Num; ++k)
				{
					if (TWPerfStat::GCalls[k] > 0)
					{
						Sys += FString::Printf(TEXT("%s %.2f ms/%.0f; "), TWPerfStat::Name(k), TWPerfStat::GMs[k] / PerfFrames, double(TWPerfStat::GCalls[k]) / PerfFrames);
					}
					TWPerfStat::GMs[k] = 0.0; TWPerfStat::GCalls[k] = 0;
				}
				UE_LOG(LogTemp, Log, TEXT("TWPerf: systems (ms per frame / calls per frame): %s"), *Sys);
			}
			PerfTime = 0.f; PerfFrames = 0; PerfWorst = 0.f; PerfHitches = 0; PerfGame = PerfRender = PerfGpu = 0.0;
			// С94: встроенный профайлер движка (CSV) на время замера — что в «game thread» тратит сам движок
			static int32 CsvStep = 0;
			if (bBench && GEngine)
			{
				++CsvStep;
				if (CsvStep == 2) { GEngine->Exec(GetWorld(), TEXT("csvprofile start")); UE_LOG(LogTemp, Log, TEXT("TWPerf: csv start")); }
				if (CsvStep == 4) { GEngine->Exec(GetWorld(), TEXT("csvprofile stop")); UE_LOG(LogTemp, Log, TEXT("TWPerf: csv stop")); }
			}
			// С90: перепись видимых объектов при замере — что грузит отрисовку (render thread)
			static int32 Census = 0;
			if (bBench && Census++ == 1)
			{
				TMap<FString, int32> ByType, ByOwner;
				int32 Total = 0, Sections = 0, Mats = 0;
				for (TObjectIterator<UPrimitiveComponent> It; It; ++It)
				{
					UPrimitiveComponent* C = *It;
					if (!C || C->GetWorld() != GetWorld() || !C->IsRegistered() || !C->IsVisible() || C->bHiddenInGame || !C->SceneProxy)
					{
						continue;
					}
					if (const AActor* O = C->GetOwner()) { if (O->IsHidden()) { continue; } }
					++Total;
					ByType.FindOrAdd(C->GetClass()->GetName())++;
					ByOwner.FindOrAdd(C->GetOwner() ? C->GetOwner()->GetClass()->GetName() : FString(TEXT("-")))++;
					Mats += C->GetNumMaterials();
					if (const UProceduralMeshComponent* PM = Cast<UProceduralMeshComponent>(C)) { Sections += PM->GetNumSections(); }
				}
				UE_LOG(LogTemp, Log, TEXT("TWPerf: census %d visible primitives, %d material slots, %d procedural sections"), Total, Mats, Sections);
				ByType.ValueSort([](int32 A, int32 B) { return A > B; });
				ByOwner.ValueSort([](int32 A, int32 B) { return A > B; });
				FString T, O;
				int32 k = 0;
				for (const auto& P : ByType) { if (k++ < 10) { T += FString::Printf(TEXT("%s=%d "), *P.Key, P.Value); } }
				k = 0;
				for (const auto& P : ByOwner) { if (k++ < 12) { O += FString::Printf(TEXT("%s=%d "), *P.Key, P.Value); } }
				UE_LOG(LogTemp, Log, TEXT("TWPerf: census by type: %s"), *T);
				UE_LOG(LogTemp, Log, TEXT("TWPerf: census by owner: %s"), *O);
				int32 Lights = 0;
				for (TObjectIterator<ULightComponent> It; It; ++It)
				{
					if (*It && It->GetWorld() == GetWorld() && It->IsRegistered() && It->IsVisible() && It->Intensity > 0.f) { ++Lights; }
				}
				UE_LOG(LogTemp, Log, TEXT("TWPerf: census lights %d"), Lights);
			}
		}
	}
	if (PreloadFrames > 0 && --PreloadFrames == 0)
	{
		PreloadAssets();
	}
	if (PreloadFrames != 0) { return; }
	if (!bPreloadFinished && (!PreloadHandle || !PreloadHandle->IsLoadingInProgress()) && PrepareLevelAudio())
	{
		bPreloadFinished = true;
		if (PreloadHandle)
		{
			if (PreloadHandle->WasCanceled() || PreloadHandle->HasError())
			{
				UE_LOG(LogTemp, Warning, TEXT("TWPerf: preload incomplete; remaining assets will load on demand"));
				PreloadHandle->ReleaseHandle();
				PreloadHandle.Reset();
			}
			else
			{
				UE_LOG(LogTemp, Log, TEXT("TWPerf: preload ready in %.2f s"), FPlatformTime::Seconds() - PreloadStart);
			}
		}
	}
	if (!bLevelPrepared)
	{
		// The title screen is usable during streaming; gameplay waits for the
		// actual content and the world's effect warm-up.
		bLevelPrepared = bMenuMode || (bPreloadFinished && WarmupEffects() && Story.PrepareOpeningCamera(*this));
		if (!bLevelPrepared) { return; }
	}
	if (!bMenuMode && Grid)
	{
		UDecalComponent* K = KeepDecal.Get();
		if (!K)
		{
			if (UMaterialInterface* Mat = GetScorchMaterial())
			{
				K = UGameplayStatics::SpawnDecalAtLocation(this, Mat, FVector(4.f, 1.f, 1.f), FVector::ZeroVector, FRotator(-90.f, 0.f, 0.f), 0.f);
				if (K)
				{
					K->SetFadeScreenSize(0.f);
					K->SetSortOrder(-100);
					KeepDecal = K;
				}
			}
		}
		APlayerController* KPC = GetWorld()->GetFirstPlayerController();
		if (K && KPC && KPC->PlayerCameraManager)
		{
			const FVector C = KPC->PlayerCameraManager->GetCameraLocation();
			const FVector D = KPC->PlayerCameraManager->GetCameraRotation().Vector();
			const float FZ = Grid->GetActorLocation().Z;
			if (D.Z < -0.05f)
			{
				const FVector Hit = C + D * ((FZ - C.Z) / D.Z);
				K->SetWorldLocation(FVector(Hit.X, Hit.Y, FZ + 2.f));
			}
		}
	}
	if (Story.IsActive() && !bStoryScreenReady)
	{
		const APlayerController* PC = GetWorld()->GetFirstPlayerController();
		const ATWHUD* HUD = PC && PC->IsLocalController() ? Cast<ATWHUD>(PC->GetHUD()) : nullptr;
		if (HUD && !GUsingNullRHI && HUD->IsLoadingInputBlocked()) { return; }
		bStoryScreenReady = true;
	}
	// подвисание (компиляция шейдеров, сворачивание окна) не должно разом съедать боевой дух
	DeltaSeconds = FMath::Min(DeltaSeconds, 0.1f);

	if (!Grid)
	{
		return;
	}

	if (bSandbox)
	{
		// песочница: без конца матча, припасы по желанию, волны и ИИ — только если включены
		Morale[0] = Morale[1] = StartingMorale;
		if (Sb.bInfinite)
		{
			Supplies[0] = Supplies[1] = 9999.f;
		}
		if (Sb.bWaves)
		{
			TickOrcWaves(DeltaSeconds);
		}
		TickGhoulDirector(DeltaSeconds);
		if (Sb.bEnemyAI)
		{
			EnemyAI.Tick(*this, DeltaSeconds);
		}
	}
	else if (!bMatchOver && Story.IsActive())
	{
		// сюжет: что включено — решают правила миссии (по умолчанию: экономика, поезда и ИИ есть, волн и падения духа нет)
		if (!Story.Rule(TEXT("morale"), false))
		{
			Morale[0] = Morale[1] = StartingMorale;
		}
		if (Story.Rule(TEXT("economy"), true)) TickEconomy(DeltaSeconds);
		if (Story.Rule(TEXT("waves"), false)) TickOrcWaves(DeltaSeconds);
		TickGhoulDirector(DeltaSeconds);
		if (Story.Rule(TEXT("trains"), true)) TickTrains(DeltaSeconds);
		if (Story.Rule(TEXT("ai"), true)) EnemyAI.Tick(*this, DeltaSeconds);
	}
	else if (!bMatchOver)
	{
		TickEconomy(DeltaSeconds);
		TickOrcWaves(DeltaSeconds);
		TickGhoulDirector(DeltaSeconds);
		TickTrains(DeltaSeconds);
		EnemyAI.Tick(*this, DeltaSeconds);
		if (bMenuMode)
		{
			MenuAI.Tick(*this, DeltaSeconds);
			Morale[0] = Morale[1] = StartingMorale;   // фоновая битва в меню не кончается
		}
	}

	if (Story.IsActive())
	{
		Story.Tick(*this, DeltaSeconds);
	}
	TickFog(DeltaSeconds);
	if (!Story.IsActive() || Story.Rule(TEXT("gas"), true))
	{
		TickGas(DeltaSeconds);
	}
	if (bDebugGas && GetWorld()->GetTimeSeconds() > 4.0)
	{
		bDebugGas = false;
		if (APlayerController* PCg = GetWorld()->GetFirstPlayerController())
		{
			if (APawn* Cam = PCg->GetPawn())
			{
				SpawnGasCloud(Cam->GetActorLocation() + FVector(150.f, 0.f, 0.f), true);
			}
		}
	}
	if (DebugBooms > 0 && GetWorld()->GetTimeSeconds() > DebugBoomNext)
	{
		--DebugBooms;
		DebugBoomNext = GetWorld()->GetTimeSeconds() + 2.5;
		if (APlayerController* PCb = GetWorld()->GetFirstPlayerController())
		{
			if (APawn* Cam = PCb->GetPawn())
			{
				const FVector At = Cam->GetActorLocation() + FVector(FMath::FRandRange(-200.f, 200.f), FMath::FRandRange(-300.f, 300.f), 0.f);
				ExplodeAt(FVector(At.X, At.Y, 0.f), 380.f, 0.f, nullptr, DebugBooms % 2 == 0);
			}
		}
	}
	if (bDebugNade && GetWorld()->GetTimeSeconds() > 5.0)
	{
		bDebugNade = false;
		const ETWFaction Me = GetPlayerFaction();
		const ETWFaction Foe = Me == ETWFaction::KingsLeave ? ETWFaction::QueensDecree : ETWFaction::KingsLeave;
		ATWUnit* Thrower = nullptr;
		for (ATWUnit* U : Units)
		{
			if (U && U->IsActive() && U->GetFaction() == Me && U->GetUnitClass() == ETWUnitClass::Soldier)
			{
				Thrower = U;
				break;
			}
		}
		if (Thrower && Grid)
		{
			const FIntPoint C0 = Grid->WorldToCell(Thrower->GetActorLocation());
			FIntPoint Best(-1, -1);
			for (int32 R = 6; R >= 4 && Best.X < 0; --R)
			{
				for (int32 A = 0; A < 16; ++A)
				{
					const float Ang = A * PI / 8.f;
					const FIntPoint C(C0.X + FMath::RoundToInt(FMath::Cos(Ang) * R), C0.Y + FMath::RoundToInt(FMath::Sin(Ang) * R));
					if (Grid->IsOpen(C) && Grid->HasLineOfSightCells(C0, C))
					{
						Best = C;
						break;
					}
				}
			}
			if (Best.X >= 0)
			{
				TArray<FIntPoint> Cells;
				Grid->CollectOpenCellsNear(Best, 4, Cells);
				FVector Sum = FVector::ZeroVector;
				int32 N = 0;
				for (const FIntPoint& C : Cells)
				{
					if (ATWUnit* E = SpawnUnit(Foe, ETWUnitClass::Soldier, C, Foe))
					{
						Sum += E->GetActorLocation();
						++N;
					}
				}
				if (N > 0)
				{
					Thrower->CommandThrowGrenade(Sum / N);
				}
			}
		}
	}
	if (bDebugBarks)
	{
		bDebugBarks = false;
		Barks.DebugSoon(GetWorld()->GetTimeSeconds());
	}
	if (DebugLookClass >= 0 && GetWorld()->GetTimeSeconds() > 3.0)
	{
		if (ATWPlayerController* PC = Cast<ATWPlayerController>(GetWorld()->GetFirstPlayerController()))
		{
			PC->TWLook(DebugLookClass, DebugLookArm);
		}
		DebugLookClass = -1;
	}
	if ((bDebugWound || bDebugPatch) && GetWorld()->GetTimeSeconds() > 4.0)
	{
		if (ATWPlayerController* PC = Cast<ATWPlayerController>(GetWorld()->GetFirstPlayerController()))
		{
			PC->ClearSelectionPublic();
			PC->TWWound(bDebugPatch ? 1 : 0);
		}
		bDebugWound = bDebugPatch = false;
	}
	if (bDebugBrace && GetWorld()->GetTimeSeconds() > 5.0)
	{
		bDebugBrace = false;
		for (ATWUnit* U : Units)
		{
			if (U && U->IsActive() && U->GetFaction() == GetPlayerFaction() && U->GetUnitClass() == ETWUnitClass::Shield && !U->IsBraced())
			{
				U->ToggleBrace();
			}
		}
	}
	Barks.Tick(*this, DeltaSeconds);
	AlarmCooldown -= DeltaSeconds;
	for (int32 i = Pings.Num() - 1; i >= 0; --i)
	{
		if ((Pings[i].TimeLeft -= DeltaSeconds) <= 0.f)
		{
			Pings.RemoveAt(i);
		}
	}
	for (int32 i = Effects.Num() - 1; i >= 0; --i)
	{
		Effects[i].TimeLeft -= DeltaSeconds;
		if (Effects[i].TimeLeft <= 0.f)
		{
			Effects.RemoveAtSwap(i);
		}
	}
	if (!AmbientAudio)
	{
		if (USoundBase* Amb = GetSound(TEXT("S_Ambient")))
		{
			AmbientAudio = UGameplayStatics::SpawnSound2D(this, Amb, 0.55f * TWSettings::AmbientGain(), 1.f, 0.f, nullptr, false, false);
		}
	}
	else if (!FMath::IsNearlyEqual(AmbientAudio->VolumeMultiplier, 0.55f * TWSettings::AmbientGain() * (1.f - 0.3f * VoiceDuck), 0.005f))
	{
		AmbientAudio->SetVolumeMultiplier(0.55f * TWSettings::AmbientGain() * (1.f - 0.3f * VoiceDuck));   // громкость окружения меняется сразу; С100: уступает голосу
	}
	TickSoundscape(DeltaSeconds);

	for (int32 i = Tracers.Num() - 1; i >= 0; --i)
	{
		Tracers[i].TimeLeft -= DeltaSeconds;
		if (Tracers[i].TimeLeft <= 0.f)
		{
			Tracers.RemoveAtSwap(i);
		}
	}
}


// Заражённые


void ATWGameMode::ConvertToInfected(ATWUnit* Victim)
{
	if (!Victim || !Victim->IsAlive() || !Grid)
	{
		return;
	}
	const ETWFaction Look = Victim->GetFaction();
	const FVector Loc = Victim->GetActorLocation();
	const FRotator Rot = Victim->GetActorRotation();
	const FIntPoint Cell = Grid->WorldToCell(Loc);
	PushNotice(Look, FString::Printf(TEXT("%s обратился в гуля!   [Пробел — показать]"), TW::ClassName(Victim->GetUnitClass())), Loc, true);
	PlaySfx(TEXT("S_GhoulDeath"), Loc, 1.0f, 0.05f);
	AddEffect(ETWFx::GhoulBlood, Loc + FVector(0, 0, 120), 70.f, 0.8f);
	if (Look != ETWFaction::Infected)
	{
		Morale[static_cast<int32>(Look)] = FMath::Max(0.f, Morale[static_cast<int32>(Look)] - 6.f);
	}
	// обращённый стрелок (винтовка) так и не выпускает её; офицер, знаменосец, щитовик, трапер — бросаются с голыми руками
	const ETWUnitClass VC = Victim->GetUnitClass();
	ATWUnit::SetNextGhoulArmed(VC == ETWUnitClass::Soldier || VC == ETWUnitClass::Medic || VC == ETWUnitClass::Engineer ? 1 : 0);
	Victim->Destroy();
	if (ATWUnit* Ghoul = SpawnUnit(ETWFaction::Infected, ETWUnitClass::Ghoul, Cell, Look, FMath::FRand() < 0.35f ? 1 : 0))
	{
		Ghoul->SetActorLocationAndRotation(Loc, Rot);
	}
	ATWUnit::SetNextGhoulArmed(-1);
}

void ATWGameMode::PushNotice(ETWFaction Faction, const FString& Text, const FVector& Location, bool bAlarm)
{
	if (bMenuMode)
	{
		return;
	}
	if (!Location.IsNearlyZero() && Faction == GetPlayerFaction())
	{
		LastAlertLocation = Location;
		bHasAlert = true;
	}
	if (bAlarm && Faction == GetPlayerFaction() && AlarmCooldown <= 0.f)
	{
		PlaySfx2D(TEXT("S_Alert"), 0.7f);
		AlarmCooldown = 4.f;
	}
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		if (ATWPlayerController* PC = Cast<ATWPlayerController>(It->Get()))
		{
			if (PC->PlayerFaction == Faction)
			{
				PC->ShowNotice(Text);
			}
		}
	}
}

float ATWGameMode::CoverFactor(const FVector& Target, const FVector& From) const
{
	// Укрытие: каменная стена/ящик между стрелком и целью в пределах ~1 клетки от цели
	if (!Grid)
	{
		return 1.f;
	}
	const FVector Dir = (From - Target).GetSafeNormal2D();
	// за развёрнутым щитом (в рост) прячутся: щит между стрелком и целью, в паре метров от цели
	for (const ATWUnit* U : Units)
	{
		if (!U || !U->IsActive() || !U->IsBraced())
		{
			continue;
		}
		const FVector D = U->GetActorLocation() - Target;
		const float Along = FVector::DotProduct(FVector(D.X, D.Y, 0.f), Dir);
		const float Side = FVector::CrossProduct(FVector(D.X, D.Y, 0.f), Dir).Size();
		if (Along > 25.f && Along < 260.f && Side < 55.f && FVector::DotProduct(U->GetActorForwardVector(), Dir) > 0.3f)
		{
			return 0.15f;
		}
	}
	const FIntPoint Near = Grid->WorldToCell(Target + Dir * Grid->CellSize * 0.75f);
	const FIntPoint Here = Grid->WorldToCell(Target);
	if (Near != Here && Grid->GetCell(Near) != ETWCell::Open)
	{
		return 0.45f;   // за выступом скалы
	}
	return Grid->GetCoverAt(Target, From);
}


// Атмосфера: туман, холодная мрачная цветокоррекция, виньетка


void ATWGameMode::SpawnAtmosphere()
{
	UWorld* World = GetWorld();
	if (AExponentialHeightFog* Fog = World->SpawnActor<AExponentialHeightFog>(FVector(0, 0, -200), FRotator::ZeroRotator))
	{
		UExponentialHeightFogComponent* FC = Fog->GetComponent();
		FC->SetMobility(EComponentMobility::Movable);
		FC->SetFogDensity(0.03f);
		FC->SetFogHeightFalloff(0.6f);
		// почти чёрный туман: неразведанное (скрытые чанки) — тьма шахты, а не серая дымка
		FC->SetFogInscatteringColor(FLinearColor(0.010f, 0.011f, 0.012f));
		FC->SetStartDistance(1500.f);
	}
	if (APostProcessVolume* PPV = World->SpawnActor<APostProcessVolume>(FVector::ZeroVector, FRotator::ZeroRotator))
	{
		PPV->bUnbound = true;
		FPostProcessSettings& PP = PPV->Settings;
		PP.bOverride_VignetteIntensity = true;   PP.VignetteIntensity = 0.75f;
		PP.bOverride_ColorSaturation = true;     PP.ColorSaturation = FVector4(0.78f, 0.80f, 0.78f, 1.f);
		PP.bOverride_ColorContrast = true;       PP.ColorContrast = FVector4(1.12f, 1.12f, 1.12f, 1.f);
		PP.bOverride_ColorGain = true;           PP.ColorGain = FVector4(0.95f, 1.0f, 0.97f, 1.f);
		PP.bOverride_ColorGamma = true;          PP.ColorGamma = FVector4(0.98f, 0.98f, 1.0f, 1.f);
		PP.bOverride_FilmGrainIntensity = true;  PP.FilmGrainIntensity = 0.0f;
	}
}


// Туман войны: что видят юниты игрока (дальность + линия видимости)


ETWFaction ATWGameMode::GetPlayerFaction() const
{
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		if (const ATWPlayerController* PC = Cast<ATWPlayerController>(It->Get()))
		{
			return PC->PlayerFaction;
		}
	}
	return ETWFaction::KingsLeave;
}

bool ATWGameMode::IsCellVisibleToPlayer(const FIntPoint& Cell) const
{
	if (!Grid || FogVisible.Num() == 0 || !Grid->IsInside(Cell))
	{
		return true;
	}
	return FogVisible[Cell.Y * Grid->GetSize().X + Cell.X] != 0;
}

bool ATWGameMode::IsCellExploredByPlayer(const FIntPoint& Cell) const
{
	if (!Grid || FogExplored.Num() == 0 || !Grid->IsInside(Cell))
	{
		return true;
	}
	return FogExplored[Cell.Y * Grid->GetSize().X + Cell.X] != 0;
}

bool ATWGameMode::IsUnitVisibleToPlayer(const ATWUnit* Unit) const
{
	if (!Unit || !Grid)
	{
		return false;
	}
	const TOptional<FIntPoint>& Interior = Story.GetInteriorBerth();
	if (Interior.IsSet() && Unit->IsRidingStoryTrain(Grid->GetStoryTrainBody(Interior.GetValue())))
	{
		return true;
	}
	const bool bStoryCivilian = Grid->IsStoryMap() && Story.Rule(TEXT("fog"), false) && Unit->IsCivilian() && !Unit->IsPlayerSelectable();
	const FIntPoint Cell = Grid->WorldToCell(Unit->GetActorLocation());
	return !Grid->IsUnderStoryRoof(Cell) && ((!bStoryCivilian && Unit->GetFaction() == GetPlayerFaction()) || IsCellVisibleToPlayer(Cell));
}

void ATWGameMode::TickFog(float DeltaSeconds)
{
	TW_PERF(Fog);
	FogTimer -= DeltaSeconds;
	if (FogTimer > 0.f || !Grid)
	{
		return;
	}
	FogTimer = 0.2f;

	const FIntPoint Size = Grid->GetSize();
	const int32 N = Size.X * Size.Y;
	// Материалы используют один масштаб для X и Y, даже на прямоугольном плане.
	const int32 FogSize = FMath::Max(Size.X, Size.Y);
	if (FogVisible.Num() != N)
	{
		FogVisible.Init(0, N);
		FogExplored.Init(0, N);
		FogTex = UTexture2D::CreateTransient(FogSize, FogSize, PF_B8G8R8A8);
		if (FogTex)
		{
			FogTex->Filter = TF_Bilinear;
			FogTex->SRGB = true;
			FogTex->AddressX = TA_Clamp;
			FogTex->AddressY = TA_Clamp;
			FogTex->UpdateResource();
			Grid->SetFogTexture(FogTex);
		}
	}
	FMemory::Memzero(FogVisible.GetData(), N);
	const bool bStoryMap = Grid->IsStoryMap();
	const bool bStoryFog = bStoryMap && Story.Rule(TEXT("fog"), false);
	if (bStoryMap && !bStoryFog)
	{
		// Сюжетные планы без правила fog сохраняют открытый обзор.
		FMemory::Memset(FogVisible.GetData(), 1, N);
		FMemory::Memset(FogExplored.GetData(), 1, N);
	}
	const ETWFaction Me = GetPlayerFaction();

	for (const ATWUnit* Unit : Units)
	{
		if (!Unit || !Unit->IsAlive() || Unit->GetFaction() != Me || bMenuMode)
		{
			continue;
		}
		if (bStoryFog && Unit->IsCivilian() && !Unit->IsPlayerSelectable())
		{
			continue;
		}
		const FIntPoint C = Grid->WorldToCell(Unit->GetActorLocation());
		if (Grid->IsUnderStoryRoof(C))
		{
			continue;
		}
		const int32 R = FMath::CeilToInt(Unit->GetStats().SightRange / Grid->CellSize);
		for (int32 DY = -R; DY <= R; ++DY)
		{
			for (int32 DX = -R; DX <= R; ++DX)
			{
				if (DX * DX + DY * DY > R * R)
				{
					continue;
				}
				const FIntPoint Cell(C.X + DX, C.Y + DY);
				if (!Grid->IsInside(Cell))
				{
					continue;
				}
				const int32 Idx = Cell.Y * Size.X + Cell.X;
				if (FogVisible[Idx] || !Grid->IsOpen(Cell))
				{
					continue;
				}
				if (Grid->HasLineOfSightCells(C, Cell))
				{
					FogVisible[Idx] = 1;
				}
			}
		}
	}
	// горящие ракеты своей стороны: круг света виден
	Flares.RemoveAll([](const TWeakObjectPtr<ATWFlare>& F) { return !F.IsValid(); });
	for (const TWeakObjectPtr<ATWFlare>& F : Flares)
	{
		if (!F->IsBurning() || F->GetFaction() != Me)
		{
			continue;
		}
		const FIntPoint C = Grid->WorldToCell(F->GetActorLocation());
		const int32 R = FMath::CeilToInt(ATWFlare::Radius / Grid->CellSize);
		for (int32 DY = -R; DY <= R; ++DY)
		{
			for (int32 DX = -R; DX <= R; ++DX)
			{
				const FIntPoint Cell(C.X + DX, C.Y + DY);
				if (DX * DX + DY * DY > R * R || !Grid->IsInside(Cell) || !Grid->IsOpen(Cell))
				{
					continue;
				}
				const int32 Idx = Cell.Y * Size.X + Cell.X;
				if (!FogVisible[Idx] && Grid->HasLineOfSightCells(C, Cell))
				{
					FogVisible[Idx] = 1;
				}
			}
		}
	}
	// стены, примыкающие к видимому полу, тоже видны
	TArray<uint8> Walls;
	Walls.Init(0, N);
	for (int32 Y = 0; Y < Size.Y; ++Y)
	{
		for (int32 X = 0; X < Size.X; ++X)
		{
			const int32 Idx = Y * Size.X + X;
			if (FogVisible[Idx] || Grid->IsOpen(FIntPoint(X, Y)))
			{
				continue;
			}
			for (int32 DY = -1; DY <= 1 && !Walls[Idx]; ++DY)
			{
				for (int32 DX = -1; DX <= 1; ++DX)
				{
					const FIntPoint Nb(X + DX, Y + DY);
					if (Grid->IsInside(Nb) && FogVisible[Nb.Y * Size.X + Nb.X] && Grid->IsOpen(Nb))
					{
						Walls[Idx] = 1;
						break;
					}
				}
			}
		}
	}
	for (int32 i = 0; i < N; ++i)
	{
		FogVisible[i] |= Walls[i];
		FogExplored[i] |= FogVisible[i];
	}
	if (bMenuMode || (bSandbox && !Sb.bFog))
	{
		// в меню (и в песочнице без тумана) видно всю шахту
		FMemory::Memset(FogVisible.GetData(), 1, N);
		FMemory::Memset(FogExplored.GetData(), 1, N);
	}

	// текстура тумана для материалов пещеры: видно 255, разведано ~150 (темнее), неизвестно 0
	if (FogTex)
	{
		TArray<FColor> Pixels;
		Pixels.Init(FColor::Black, FogSize * FogSize);
		for (int32 Y = 0; Y < Size.Y; ++Y)
		{
			for (int32 X = 0; X < Size.X; ++X)
			{
				const int32 I = Y * Size.X + X;
				const uint8 V = FogVisible[I] ? 255 : (FogExplored[I] ? 150 : 0);
				Pixels[Y * FogSize + X] = FColor(V, V, V, 255);
			}
		}
		FTexture2DMipMap& Mip = FogTex->GetPlatformData()->Mips[0];
		void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE);
		FMemory::Memcpy(Data, Pixels.GetData(), Pixels.Num() * sizeof(FColor));
		Mip.BulkData.Unlock();
		FogTex->UpdateResource();
	}

	// неразведанные куски карты вообще не рисуются
	TArray<uint8> ChunkSeen;
	ChunkSeen.Init(0, Grid->GetChunkCount());
	for (int32 Y = 0; Y < Size.Y; ++Y)
	{
		for (int32 X = 0; X < Size.X; ++X)
		{
			if (FogExplored[Y * Size.X + X])
			{
				const int32 CI = Grid->GetChunkIndexOfCell(FIntPoint(X, Y));
				if (ChunkSeen.IsValidIndex(CI))
				{
					ChunkSeen[CI] = 1;
				}
			}
		}
	}
	for (int32 i = 0; i < ChunkSeen.Num(); ++i)
	{
		Grid->SetChunkExplored(i, ChunkSeen[i] != 0);
	}

	// A civilian who changes into a friendly uniform may still carry last tick's fog visibility.
	for (ATWUnit* Unit : Units)
	{
		if (Unit && (Unit->IsHidden() || Grid->HasClosedRoom() || Unit->GetFaction() != Me
			|| (bStoryMap && Unit->IsCivilian() && !Unit->IsPlayerSelectable())))
		{
			const bool bVisible = IsUnitVisibleToPlayer(Unit);
			if (Unit->IsHidden() == bVisible)
			{
				Unit->SetActorHiddenInGame(!bVisible);
			}
		}
	}
}


// Звук, эффекты, взрывы


USoundBase* ATWGameMode::GetSound(const TCHAR* Name)
{
	const FName Key(Name);
	if (TObjectPtr<USoundBase>* Found = SoundCache.Find(Key))
	{
#if WITH_EDITOR
		if (FCString::Strncmp(Name, TEXT("V_nm"), 4) == 0 && FParse::Param(FCommandLine::Get(), TEXT("twpumpnames")))
		{
			const USoundWave* Wave = Cast<USoundWave>(Found->Get());
			UE_LOG(LogTemp, Display, TEXT("TWNamedVoice cache key=%s ready=%d time=%.3f"),
				Name, Wave && !Wave->IsCompiling(), GetWorld()->GetTimeSeconds());
		}
#endif
		return Found->Get();
	}
	// голоса (V_ — реплики, H_ — жуткий фон) лежат отдельной папкой
	USoundBase* S = LoadObject<USoundBase>(nullptr, *(SoundPackage(Name) + TEXT(".") + Name),
		nullptr, LOAD_NoWarn | LOAD_Quiet);
#if WITH_EDITOR
	if (S && bPreloadFinished && Story.IsActive() && FParse::Param(FCommandLine::Get(), TEXT("twstorycapture")))
	{
		UE_LOG(LogTemp, Log, TEXT("TWStory audio late lookup %s pending_soundwaves=%d"),
			Name, FSoundWaveCompilingManager::Get().GetNumRemainingSoundWaves());
	}
#endif
	SoundCache.Add(Key, S);
	return S;
}

int32 ATWGameMode::VariantCount(const FString& Base)
{
	if (const int32* N = VariantCounts.Find(Base))
	{
		return *N;
	}
	int32 N = 0;
	while (N < 16 && GetSound(*FString::Printf(TEXT("%s_%d"), *Base, N)))
	{
		++N;
	}
	VariantCounts.Add(Base, N);
	return N;
}

void ATWGameMode::PlaySfx(const TCHAR* Name, const FVector& Location, float Volume, float PitchVariance)
{
	// если есть варианты Name_0..N — случайный; далеко от точки обзора и есть Name_far_0..N — «дальняя» версия
	// (глухой раскат с эхом штольни вместо резкого щелчка)
	USoundBase* S = nullptr;
	{
		const FString Base(Name);
		FVector Focus;
		if (GetListenFocus(Focus) && FVector::Dist2D(Focus, Location) > 3800.f)
		{
			if (const int32 NF = VariantCount(Base + TEXT("_far")))
			{
				S = GetSound(*FString::Printf(TEXT("%s_far_%d"), *Base, FMath::RandRange(0, NF - 1)));
			}
		}
		if (!S)
		{
			if (const int32 NV = VariantCount(Base))
			{
				S = GetSound(*FString::Printf(TEXT("%s_%d"), *Base, FMath::RandRange(0, NV - 1)));
			}
		}
		if (!S)
		{
			S = GetSound(Name);
		}
	}
	if (!S)
	{
		return;
	}
	if (!SfxAttenuation)
	{
		// камера RTS высоко — слышно всё, что примерно на экране, дальше — тише
		SfxAttenuation = NewObject<USoundAttenuation>(this);
		FSoundAttenuationSettings& A = SfxAttenuation->Attenuation;
		A.bAttenuate = true;
		A.bSpatialize = true;
		A.AttenuationShape = EAttenuationShape::Sphere;
		A.AttenuationShapeExtents = FVector(3200.f, 0.f, 0.f);
		A.FalloffDistance = 6000.f;
		// дальнее — глуше (верха съедает порода) и «мокрее» (больше эха штольни): бой за краем экрана слышен как далёкий
		A.bAttenuateWithLPF = true;
		A.LPFRadiusMin = 3300.f;
		A.LPFRadiusMax = 7500.f;
		A.LPFFrequencyAtMin = 20000.f;
		A.LPFFrequencyAtMax = 1500.f;
		A.bEnableReverbSend = true;
		A.ReverbSendMethod = EReverbSendMethod::Linear;
		A.ReverbWetLevelMin = 0.2f;
		A.ReverbWetLevelMax = 0.75f;
		A.ReverbDistanceMin = 2600.f;
		A.ReverbDistanceMax = 7500.f;
	}
	const float Pitch = FMath::FRandRange(1.f - PitchVariance, 1.f + PitchVariance);
	if (DeafenTime > 0.f)
	{
		// контузия: всё новое — тише и как через вату
		const float K = FMath::Clamp(DeafenTime / DeafenLen, 0.f, 1.f);
		if (UAudioComponent* C = UGameplayStatics::SpawnSoundAtLocation(this, S, Location, FRotator::ZeroRotator,
			Volume * TWSettings::SfxGain() * (1.f - 0.65f * K), Pitch, 0.f, SfxAttenuation, nullptr, true))
		{
			C->SetLowPassFilterEnabled(true);
			C->SetLowPassFilterFrequency(FMath::Lerp(20000.f, 500.f, K));
		}
	}
	else
	{
		UGameplayStatics::PlaySoundAtLocation(this, S, Location, FRotator::ZeroRotator, Volume * TWSettings::SfxGain(), Pitch, 0.f, SfxAttenuation);
	}
	NoteSoundEvent(Name, Location);
}


// звуковой дизайн «безнадёжности» (как в The Last of Us / Half-Life 2).
// Накал боя у камеры (выстрелы, взрывы, смерти) плавно переводит слои: «безнадёга» (затишье) → «напряжение» →
// «бой» (индустриальная перкуссия). Бой стих после сильного накала — одинокая гитара. Близкий взрыв — контузия:
// звон в ушах, мир глохнет и медленно возвращается. Вокруг камеры живёт шахта: капли, скрип крепи, стук по трубам,
// осыпь, далёкие обвалы и редкий далёкий вой. Дух своей стороны < 30 % — слышно сердце.

bool ATWGameMode::GetListenFocus(FVector& OutFocus) const
{
	const APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (PC && PC->GetPawn())
	{
		OutFocus = PC->GetPawn()->GetActorLocation();
		return true;
	}
	return false;
}

void ATWGameMode::NoteSoundEvent(const TCHAR* Name, const FVector& Location)
{
	float Bump = 0.f;
	if (FCString::Strncmp(Name, TEXT("S_Rifle"), 7) == 0 || FCString::Strncmp(Name, TEXT("S_Shotgun"), 9) == 0
		|| FCString::Strncmp(Name, TEXT("S_Pistol"), 8) == 0 || FCString::Strncmp(Name, TEXT("S_Musket"), 8) == 0)
	{
		Bump = 0.045f;
	}
	else if (FCString::Strcmp(Name, TEXT("S_Explosion")) == 0)
	{
		Bump = 0.35f;
	}
	else if (FCString::Strncmp(Name, TEXT("S_Death"), 7) == 0 || FCString::Strcmp(Name, TEXT("S_GhoulDeath")) == 0)
	{
		Bump = 0.15f;
	}
	else if (FCString::Strncmp(Name, TEXT("S_GGrowl"), 8) == 0 || FCString::Strncmp(Name, TEXT("S_Growl"), 7) == 0)
	{
		Bump = 0.02f;
	}
	if (Bump <= 0.f)
	{
		return;
	}
	FVector Focus;
	const float Dist = GetListenFocus(Focus) ? FVector::Dist2D(Focus, Location) : 3000.f;
	Bump *= FMath::Clamp(1.f - Dist / 9000.f, 0.2f, 1.f);
	Intensity = FMath::Min(1.f, Intensity + Bump);
	IntensityHold = 5.f;
	PeakIntensity = FMath::Max(PeakIntensity, Intensity);
	if (FCString::Strcmp(Name, TEXT("S_Explosion")) == 0)
	{
		// после взрыва сверху сыплется порода
		TWeakObjectPtr<ATWGameMode> WeakThis = this;
		const FVector At = Location;
		FTimerHandle H;
		GetWorldTimerManager().SetTimer(H, FTimerDelegate::CreateWeakLambda(this, [WeakThis, At]()
		{
			if (ATWGameMode* G = WeakThis.Get())
			{
				G->PlaySfx(FMath::RandBool() ? TEXT("S_Debris0") : TEXT("S_Debris1"), At, 0.75f, 0.1f);
			}
		}), 0.45f, false);
		// близко к камере — контузия
		if (!bMenuMode && Dist < 1900.f)
		{
			const float Len = Dist < 900.f ? 3.2f : 1.6f;
			if (Len > DeafenTime)
			{
				DeafenTime = DeafenLen = Len;
			}
			if (Dist < 900.f)
			{
				if (USoundBase* Ring = GetSound(TEXT("S_Tinnitus")))
				{
					UGameplayStatics::PlaySound2D(this, Ring, 0.55f * TWSettings::SfxGain());
				}
			}
		}
	}
}

void ATWGameMode::TickSoundscape(float DeltaSeconds)
{
	UWorld* W = GetWorld();
	if (!W)
	{
		return;
	}
	// реверберация шахты на всё (один раз)
	if (!MineReverb)
	{
		MineReverb = NewObject<UReverbEffect>(this);
		MineReverb->Density = 0.9f;
		MineReverb->Diffusion = 0.85f;
		MineReverb->Gain = 0.4f;
		MineReverb->GainHF = 0.35f;
		MineReverb->DecayTime = 2.6f;
		MineReverb->DecayHFRatio = 0.45f;
		MineReverb->ReflectionsGain = 0.4f;
		MineReverb->ReflectionsDelay = 0.02f;
		MineReverb->LateGain = 1.1f;
		MineReverb->LateDelay = 0.03f;
		MineReverb->AirAbsorptionGainHF = 0.98f;
		UGameplayStatics::ActivateReverbEffect(this, MineReverb, TEXT("TWMine"), 1.f, 0.4f, 2.f);
	}
	// накал: держится 5 с после события, потом спадает (~30 с с максимума)
	if (IntensityHold > 0.f)
	{
		IntensityHold -= DeltaSeconds;
	}
	else
	{
		Intensity = FMath::Max(0.f, Intensity - 0.035f * DeltaSeconds);
	}
	DeafenTime = FMath::Max(0.f, DeafenTime - DeltaSeconds);
	const float Deaf = DeafenTime > 0.f ? FMath::Clamp(DeafenTime / DeafenLen, 0.f, 1.f) : 0.f;

	auto Smooth = [](float A, float B, float X) { const float T = FMath::Clamp((X - A) / (B - A), 0.f, 1.f); return T * T * (3.f - 2.f * T); };
	const float I = Intensity;
	const float Menu = bMenuMode ? 0.6f : 1.f;
	FVector Focus = FVector::ZeroVector;
	const bool bHasFocus = GetListenFocus(Focus);
	FVector SceneFocus = Focus;
	if (const FTWStoryLine* Line = Story.GetLine(); Line && Line->SpeakerUnit.IsValid())
	{
		SceneFocus = Line->SpeakerUnit->GetActorLocation();
	}
	else if (Story.IsActive())
	{
		const ATWPlayerController* PC = Cast<ATWPlayerController>(W->GetFirstPlayerController());
		if (PC && !PC->GetSelection().IsEmpty() && PC->GetSelection()[0].IsValid())
		{
			SceneFocus = PC->GetSelection()[0]->GetActorLocation();
		}
	}
	const bool bInRoom = Story.IsActive() && Grid && Grid->IsStoryInterior(Grid->WorldToCell(SceneFocus));
	const bool bQuietScene = Story.IsPeace() || (bInRoom && I < 0.12f);
	float TDread = (bQuietScene ? 0.15f : 0.55f) * (1.f - 0.65f * Smooth(0.2f, 0.7f, I));
	float TTension = 0.5f * Smooth(0.06f, 0.4f, I) * (1.f - 0.6f * Smooth(0.55f, 0.85f, I));
	float TCombat = 0.55f * Smooth(0.42f, 0.8f, I);
	float THeart = 0.f;
	if (!bMenuMode && !bSandbox)
	{
		const float M = Morale[static_cast<int32>(PlayerSide) < 2 ? static_cast<int32>(PlayerSide) : 0];
		THeart = M < 30.f ? 0.5f * (1.f - M / 30.f) + 0.15f : 0.f;
	}
	// гули рядом с точкой обзора — шёпот-дыхание (в тишине) и щелчки горлом
	int32 NearGhouls = 0;
	ATWUnit* Clicker = nullptr;
	{
		if (bHasFocus)
		{
			for (ATWUnit* U : Units)
			{
				if (U && U->IsAlive() && U->GetFaction() == ETWFaction::Infected && FVector::Dist2D(U->GetActorLocation(), Focus) < 2600.f)
				{
					++NearGhouls;
					if (FMath::RandRange(0, NearGhouls - 1) == 0)
					{
						Clicker = U;
					}
				}
			}
		}
	}
	float TInfected = 0.45f * FMath::Min(1.f, NearGhouls / 4.f) * (1.f - Smooth(0.3f, 0.6f, I));
	ClickTimer -= DeltaSeconds;
	if (ClickTimer <= 0.f && Clicker)
	{
		ClickTimer = FMath::FRandRange(2.5f, 6.5f);
		PlaySfx(TEXT("S_GClick"), Clicker->GetActorLocation(), 0.55f, 0.08f);
	}
	// конец матча: горькая победа или поражение; остальное затихает
	if (bMatchOver)
	{
		if (!bEndMusicPlayed && !bMenuMode)
		{
			bEndMusicPlayed = true;
			if (USoundBase* E = GetSound(Winner == PlayerSide ? TEXT("S_EndWin") : TEXT("S_EndLose")))
			{
				UGameplayStatics::PlaySound2D(this, E, 0.7f * TWSettings::AmbientGain());
			}
		}
		TDread *= 0.3f; TTension = 0.f; TCombat = 0.f; THeart = 0.f; TInfected = 0.f;
	}
	// голос важнее — пока кто-то говорит, слои музыки уступают (быстро уходят, медленно возвращаются)
	const bool bStorySpeaking = Story.IsSpeaking();
	const bool bBarksSpeaking = Barks.IsSpeaking();
	const bool bSpeaking = bBarksSpeaking || bStorySpeaking;
	VoiceDuck = bSpeaking ? FMath::Min(1.f, VoiceDuck + DeltaSeconds * 6.f) : FMath::Max(0.f, VoiceDuck - DeltaSeconds * 1.5f);
	const float Gain = TWSettings::AmbientGain() * Menu * (1.f - 0.7f * Deaf) * (1.f - 0.4f * VoiceDuck);
	VolInfected = FMath::FInterpConstantTo(VolInfected, TInfected, DeltaSeconds, 0.12f);
	VolDread = FMath::FInterpConstantTo(VolDread, TDread, DeltaSeconds, 0.12f);
	VolTension = FMath::FInterpConstantTo(VolTension, TTension, DeltaSeconds, 0.15f);
	VolCombat = FMath::FInterpConstantTo(VolCombat, TCombat, DeltaSeconds, I > 0.5f ? 0.3f : 0.07f);
	VolHeart = FMath::FInterpConstantTo(VolHeart, THeart, DeltaSeconds, 0.2f);
	auto Layer = [&](TObjectPtr<UAudioComponent>& C, const TCHAR* Name, float V)
	{
		if (!C)
		{
			if (USoundBase* S = GetSound(Name))
			{
				if (USoundWave* SW = Cast<USoundWave>(S))
				{
					SW->bLooping = true;
				}
				C = UGameplayStatics::SpawnSound2D(this, S, 0.001f, 1.f, 0.f, nullptr, false, false);
				if (C)
				{
					C->SetLowPassFilterEnabled(true);
				}
			}
		}
		if (C)
		{
			C->SetVolumeMultiplier(FMath::Max(0.001f, V * Gain));
			C->SetLowPassFilterFrequency(FMath::Lerp(20000.f, 400.f, Deaf));
		}
	};
	Layer(MusDread, TEXT("L_Dread"), VolDread);
	Layer(MusTension, TEXT("L_Tension"), VolTension);
	Layer(MusCombat, TEXT("L_Combat"), VolCombat);
	Layer(MusHeart, TEXT("L_Heart"), VolHeart);
	Layer(MusInfected, TEXT("L_Infected"), VolInfected);
	if (AmbientAudio)
	{
		AmbientAudio->SetLowPassFilterEnabled(Deaf > 0.f);
		AmbientAudio->SetLowPassFilterFrequency(FMath::Lerp(20000.f, 400.f, Deaf));
	}

	// бой стих после сильного накала — одинокая гитара (и изредка в долгом затишье)
	const double Now = W->GetTimeSeconds();
	if (Intensity < 0.08f && ((PeakIntensity > 0.55f && Now - LastMelody > 90.0) || (Now - LastMelody > 260.0 && Now > 120.0)))
	{
		if (USoundBase* S = GetSound(*FString::Printf(TEXT("S_Aftermath%d"), FMath::RandRange(0, 2))))
		{
			MusAftermath = UGameplayStatics::SpawnSound2D(this, S, 0.55f * Gain, 1.f, 0.f, nullptr, false, true);
			LastMelody = Now;
			PeakIntensity = 0.f;
		}
	}
	if (IsValid(MusAftermath) && MusAftermath->IsPlaying())
	{
		MusAftermath->SetVolumeMultiplier(0.55f * Gain);
		MusAftermath->SetLowPassFilterEnabled(Deaf > 0.f);
		MusAftermath->SetLowPassFilterFrequency(FMath::Lerp(20000.f, 400.f, Deaf));
	}
#if !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(), TEXT("twaudioreview")))
	{
		AudioReviewClock -= DeltaSeconds;
		if (AudioReviewClock <= 0.f)
		{
			AudioReviewClock = 1.f;
			const FTWStoryLine* Line = Story.GetLine();
			auto PlayingVolume = [](const UAudioComponent* Audio)
			{
				return IsValid(Audio) && Audio->IsPlaying() ? Audio->VolumeMultiplier : 0.f;
			};
			int32 AmbientVoices = 0;
			if (IsValid(AmbientAudio))
			{
				for (TObjectIterator<UAudioComponent> It; It; ++It)
				{
					if (It->IsPlaying() && It->GetSound() == AmbientAudio->GetSound()) { ++AmbientVoices; }
				}
			}
			UE_LOG(LogTemp, Log, TEXT("TWAUDIO scene=%s voice=%s story_playing=%d barks_playing=%d duck=%.3f ambient_setting=%.3f music_gain=%.3f dread=%.4f tension=%.4f combat=%.4f aftermath_playing=%d aftermath=%.4f ambient=%.4f quiet=%d ambient_voices=%d"),
				*Story.GetId(), Line ? *Line->Voice : TEXT("none"), bStorySpeaking, bBarksSpeaking, VoiceDuck,
				TWSettings::AmbientGain(), Gain, PlayingVolume(MusDread), PlayingVolume(MusTension), PlayingVolume(MusCombat),
				IsValid(MusAftermath) && MusAftermath->IsPlaying(), PlayingVolume(MusAftermath), PlayingVolume(AmbientAudio), bQuietScene, AmbientVoices);
		}
	}
#endif
	if (Intensity < 0.05f)
	{
		PeakIntensity = FMath::Min(PeakIntensity, 0.6f);
	}

	// жизнь шахты вокруг камеры
	AmbEventTimer -= DeltaSeconds;
	if (AmbEventTimer <= 0.f && bHasFocus)
	{
		AmbEventTimer = (bQuietScene || I > 0.4f) ? FMath::FRandRange(12.f, 24.f) : FMath::FRandRange(5.f, 13.f);
		struct FAmb { const TCHAR* Base; int32 N; float W; float Vol; };
		static const FAmb MineSounds[] = { { TEXT("S_AmbDrip"), 3, 3.f, 0.55f }, { TEXT("S_AmbCreak"), 3, 2.f, 0.6f }, { TEXT("S_AmbKnock"), 2, 1.3f, 0.5f },
			{ TEXT("S_AmbPebbles"), 2, 1.5f, 0.6f }, { TEXT("S_AmbRumble"), 2, 0.7f, 0.9f }, { TEXT("S_AmbWail"), 2, 0.45f, 0.5f } };
		static const FAmb QuietSounds[] = { { TEXT("S_AmbCreak"), 3, 2.f, 0.30f }, { TEXT("S_AmbKnock"), 2, 1.f, 0.25f } };
		const TConstArrayView<FAmb> Kinds = bQuietScene ? MakeArrayView(QuietSounds) : MakeArrayView(MineSounds);
		float Sum = 0.f;
		for (const FAmb& K : Kinds) { Sum += K.W; }
		float Pick = FMath::FRandRange(0.f, Sum);
		const FAmb* Ch = &Kinds[0];
		for (const FAmb& K : Kinds) { if (Pick < K.W) { Ch = &K; break; } Pick -= K.W; }
		const float Ang = FMath::FRandRange(0.f, 2.f * PI);
		const float R = FMath::FRandRange(1300.f, 3600.f);
		const FVector At = Focus + FVector(FMath::Cos(Ang) * R, FMath::Sin(Ang) * R, 0.f);
		if (USoundBase* S = GetSound(*FString::Printf(TEXT("%s%d"), Ch->Base, FMath::RandRange(0, Ch->N - 1))))
		{
			UGameplayStatics::PlaySoundAtLocation(this, S, At, FRotator::ZeroRotator, Ch->Vol * TWSettings::AmbientGain() * (1.f - 0.6f * Deaf),
				FMath::FRandRange(0.92f, 1.06f), 0.f, SfxAttenuation);
		}
	}
}

void ATWGameMode::PlayDrainDrop(const FVector& Location, int32 Pulse)
{
	FVector Focus;
	if (!GetListenFocus(Focus)) return;
	const float DistanceGain = 1.f - FMath::SmoothStep(200.f, 1350.f, float(FVector::Dist2D(Focus, Location)));
	const float Gain = .40f * DistanceGain * TWSettings::AmbientGain() * (1.f - .6f * VoiceDuck);
	if (Gain <= .001f) return;
	static const TCHAR* Drops[] = { TEXT("S_AmbDrip0"), TEXT("S_AmbDrip1"), TEXT("S_AmbDrip2") };
	if (USoundBase* S = GetSound(Drops[Pulse % UE_ARRAY_COUNT(Drops)]))
		UGameplayStatics::PlaySoundAtLocation(this, S, Location, FRotator::ZeroRotator, Gain, 1.f, 0.f, SfxAttenuation);
}

void ATWGameMode::PlaySfx2D(const TCHAR* Name, float Volume)
{
	if (USoundBase* S = GetSound(Name))
	{
		// щелчки и покупка — громкость «Интерфейс», остальное (тревога, волна) — «Эффекты»
		const bool bUi = FCString::Strcmp(Name, TEXT("S_Click")) == 0 || FCString::Strcmp(Name, TEXT("S_Buy")) == 0;
		UGameplayStatics::PlaySound2D(this, S, Volume * (bUi ? TWSettings::UiGain() : TWSettings::SfxGain()));
	}
}

void ATWGameMode::AddEffect(ETWFx Type, const FVector& Location, float Size, float Duration)
{
	if (Effects.Num() > 300)
	{
		return;
	}
	FTWEffect E;
	E.Type = Type; E.Location = Location; E.Size = Size; E.Duration = Duration; E.TimeLeft = Duration;
	E.Rotation = FMath::FRandRange(0.f, 360.f);
	Effects.Add(E);
}

void ATWGameMode::ExplodeAt(const FVector& Location, float Radius, float Damage, ATWUnit* Source, bool bBig)
{
	PlaySfx(TEXT("S_Explosion"), Location, 1.4f, 0.05f);
	ScareWildlife(Location, 2600.f);
	// объёмный взрыв: огонь, искры, обломки, волна пыли, дым под свод, вспышка света
	FActorSpawnParameters SP;
	SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (ATWExplosionFX* Fx = GetWorld()->SpawnActor<ATWExplosionFX>(ATWExplosionFX::StaticClass(), FVector(Location.X, Location.Y, 0.f), FRotator::ZeroRotator, SP))
	{
		Fx->Init(Radius, bBig, Grid ? Grid->WallHeight * 0.95f : 300.f);
	}
	// чёрная копоть веером и воронка с валом земли — от любого взрыва (граната, бочка, динамит)
	// копоть — через 0.08 с, когда кусок пола с новой воронкой уже пересобран и показан
	// (декаль на только что пересозданной геометрии давала на первом кадре серый квадрат; на старой воронке — чисто)
	if (Grid)
	{
		Grid->AddScorchAt(FVector(Location.X, Location.Y, 0.f));
	}
	{
		FTimerHandle H;
		TWeakObjectPtr<ATWGameMode> Self(this);
		const FVector L = Location;
		GetWorldTimerManager().SetTimer(H, FTimerDelegate::CreateLambda([Self, L, Radius, bBig]()
		{
			if (Self.IsValid())
			{
				Self->AddScorchDecal(L, Radius, bBig);
			}
		}), 0.08f, false);
	}
	if (Damage <= 0.f)
	{
		return;
	}
	TArray<ATWUnit*> Hit;
	TArray<bool> Low;
	for (ATWUnit* U : Units)
	{
		if (U && U->IsAlive())
		{
			const float D = FVector::Dist2D(U->GetActorLocation(), Location);
			if (D < Radius)
			{
				Hit.Add(U);
				Low.Add(U->IsHuggingGround());   // залёгший получает меньше осколков
			}
			if (D < Radius * 2.f)
			{
				U->AddSuppression(1.f);
			}
		}
	}
	for (int32 i = 0; i < Hit.Num(); ++i)
	{
		ATWUnit* U = Hit[i];
		const float D = FVector::Dist2D(U->GetActorLocation(), Location);
		const float Falloff = 1.f - 0.6f * D / Radius;
		// укрытие между взрывом и бойцом (мешки, ящики) гасит часть осколков
		const float Cover = FMath::Lerp(1.f, CoverFactor(U->GetActorLocation(), Location), 0.6f);
		U->SetHitImpulse(((U->GetActorLocation() - Location).GetSafeNormal2D() * 560.f + FVector(0.f, 0.f, 420.f)) * Falloff);
		U->TakeHit(Damage * (1.f - 0.7f * D / Radius) * (Low[i] ? 0.6f : 1.f) * Cover, Source, true);
	}
	// кто рядом и уцелел — пригибается или бежит в укрытие от следующих разрывов
	for (ATWUnit* U : Units)
	{
		if (U && U->IsActive() && FVector::Dist2D(U->GetActorLocation(), Location) < Radius * 3.5f)
		{
			U->OnNearExplosion(Location, Radius);
		}
	}
}

UMaterialInterface* ATWGameMode::GetScorchMaterial()
{
	if (!bScorchMaterialLoadAttempted)
	{
		bScorchMaterialLoadAttempted = true;
		ScorchMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/TunnelWar/Materials/M_TWScorch.M_TWScorch"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	}
	return ScorchMaterial.Get();
}

void ATWGameMode::AddScorchDecal(const FVector& Location, float Radius, bool bBig)
{
	UMaterialInterface* Mat = GetScorchMaterial();
	if (!Mat)
	{
		return;   // материал ещё не импортирован — остаётся только воронка
	}
	const float Half = FMath::Clamp(Radius * (bBig ? 0.42f : 0.36f), 80.f, 230.f) * FMath::FRandRange(0.85f, 1.15f);
	const float FloorZ = Grid ? Grid->GetActorLocation().Z : 0.f;
	// декаль проецируется вниз (ось X): на пол и нижние ~40 см стен/ящиков рядом
	UDecalComponent* D = UGameplayStatics::SpawnDecalAtLocation(this, Mat, FVector(45.f, Half, Half),
		FVector(Location.X, Location.Y, FloorZ + 6.f), FRotator(-90.f, FMath::FRandRange(0.f, 360.f), 0.f), 0.f);
	if (!D)
	{
		return;
	}
	D->SetSortOrder(++ScorchSerial);   // свежая копоть поверх старой
	D->SetFadeScreenSize(0.f);
	Scorches.RemoveAll([](const TWeakObjectPtr<UDecalComponent>& C) { return !C.IsValid(); });
	Scorches.Add(D);
	while (Scorches.Num() > 48)
	{
		if (UDecalComponent* Old = Scorches[0].Get())
		{
			Old->DestroyComponent();
		}
		Scorches.RemoveAt(0);
	}
}

void ATWGameMode::SpawnCasing(const FVector& Pos, const FVector& Vel, uint8 Kind)
{
	if (!Casings)
	{
		FActorSpawnParameters SP;
		SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Casings = GetWorld()->SpawnActor<ATWCasings>(ATWCasings::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, SP);
	}
	if (Casings)
	{
		Casings->Add(Pos, Vel, Kind);
	}
}

bool ATWGameMode::TryGhoulVoice()
{
	const double Now = GetWorld()->GetTimeSeconds();
	if (Now >= GhoulVoiceNext)
	{
		GhoulVoiceNext = Now + 2.5;
		GhoulVoiceCount = 0;
	}
	if (GhoulVoiceCount >= 3)
	{
		return false;
	}
	++GhoulVoiceCount;
	return true;
}

void ATWGameMode::GrenadeBlast(const FVector& Location, float Radius, float Damage, ATWUnit* Source)
{
	const FVector P(Location.X, Location.Y, 0.f);
	ExplodeAt(P, Radius, Damage, Source, false);
	if (Grid)
	{
		Grid->AddScorchAt(P);
		FVector Barrel;
		if (Grid->PopExplosiveNear(P, Radius * 0.75f, Barrel))
		{
			ExplodeAt(Barrel, 320.f, 75.f, Source);
		}
	}
	Barks.NoteCombat(GetWorld()->GetTimeSeconds());
}

bool ATWGameMode::TrySpendSupplies(ETWFaction Faction, float Amount)
{
	if (Faction == ETWFaction::Infected || bMatchOver)
	{
		return false;
	}
	float& S = Supplies[static_cast<int32>(Faction)];
	if (S < Amount)
	{
		return false;
	}
	S -= Amount;
	return true;
}

void ATWGameMode::StrayShot(const FVector& Impact, ATWUnit* Shooter)
{
	FVector Barrel;
	if (Grid && FMath::FRand() < 0.35f && Grid->PopExplosiveNear(Impact, 170.f, Barrel))
	{
		ExplodeAt(Barrel, 320.f, 75.f, Shooter);
	}
}


// Живность шахты: летучие мыши у фонарей


void ATWGameMode::SpawnBats()
{
	if (!Grid)
	{
		return;
	}
	TArray<FVector> Homes;
	for (const ATWDigGrid::FTWProp& P : Grid->GetProps())
	{
		if (P.Type == ATWDigGrid::PropLantern)
		{
			Homes.Add(P.Pos + FVector(0.f, 0.f, 250.f));
		}
	}
	// перемешать и взять часть фонарей, плюс точки захвата (там светло — там и мыши)
	for (int32 i = Homes.Num() - 1; i > 0; --i)
	{
		Homes.Swap(i, Rng.RandRange(0, i));
	}
	Homes.SetNum(FMath::Min(Homes.Num(), 9));
	for (const FIntPoint& Cell : Grid->GetPointCells())
	{
		Homes.Add(Grid->CellToWorld(Cell) + FVector(0.f, 0.f, 300.f));
	}

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	for (const FVector& Home : Homes)
	{
		const int32 Count = Rng.RandRange(1, 3);
		for (int32 k = 0; k < Count; ++k)
		{
			if (ATWBat* Bat = GetWorld()->SpawnActor<ATWBat>(ATWBat::StaticClass(), Home, FRotator::ZeroRotator, Params))
			{
				Bat->InitBat(Home, Rng.FRandRange(0.f, 2.f * PI));
				Bats.Add(Bat);
			}
		}
	}
}


// Газ


float ATWGameMode::GasAt(const FVector& Location, float* OutEdge) const
{
	float Best = 0.f, Edge = 1.0e6f;
	for (const ATWGasCloud* C : GasClouds)
	{
		if (!C)
		{
			continue;
		}
		Best = FMath::Max(Best, C->StrengthAt(Location));
		if (C->GetStrength() > 0.05f)
		{
			Edge = FMath::Min(Edge, FVector::Dist2D(Location, C->GetActorLocation()) - C->GetRadius());
		}
	}
	if (OutEdge)
	{
		*OutEdge = Edge;
	}
	return Best;
}

void ATWGameMode::SpawnGasCloud(const FVector& Location, bool bAnnounce)
{
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	FVector L = Location;
	L.Z = Grid ? Grid->CellToWorld(Grid->WorldToCell(Location)).Z : Location.Z;
	if (ATWGasCloud* C = GetWorld()->SpawnActor<ATWGasCloud>(ATWGasCloud::StaticClass(), L, FRotator::ZeroRotator, Params))
	{
		C->InitCloud(Rng.FRandRange(430.f, 620.f), Rng.FRandRange(45.f, 65.f), Rng.FRand());
		GasClouds.Add(C);
		AddEffect(ETWFx::Dust, L + FVector(0, 0, 40), 80.f, 2.0f);
		if (bAnnounce)
		{
			PushNotice(GetPlayerFaction(), TEXT("Газ! Из трещин ползёт отрава — без противогаза боец обратится   [Пробел — показать]"), L, true);
		}
	}
}

bool ATWGameMode::PickGasSpot(FVector& OutLocation)
{
	if (!Grid)
	{
		return false;
	}
	const FIntPoint Size = Grid->GetSize();
	const FIntPoint B0 = Grid->GetBaseCell(ETWFaction::KingsLeave), B1 = Grid->GetBaseCell(ETWFaction::QueensDecree);
	for (int32 Try = 0; Try < 120; ++Try)
	{
		FIntPoint C;
		if (CapturePoints.Num() > 0 && Rng.FRand() < 0.6f)
		{
			// чаще — у спорных точек, где идут бои
			const ATWCapturePoint* P = CapturePoints[Rng.RandRange(0, CapturePoints.Num() - 1)];
			const FIntPoint PC = Grid->WorldToCell(P->GetActorLocation());
			C = PC + FIntPoint(Rng.RandRange(-7, 7), Rng.RandRange(-7, 7));
		}
		else
		{
			C = FIntPoint(Rng.RandRange(0, Size.X - 1), Rng.RandRange(0, Size.Y - 1));
		}
		if (!Grid->IsOpen(C))
		{
			continue;
		}
		const auto Dist = [](const FIntPoint& A, const FIntPoint& B) { return FMath::Sqrt(static_cast<float>(FMath::Square(A.X - B.X) + FMath::Square(A.Y - B.Y))); };
		if (Dist(C, B0) < 12.f || Dist(C, B1) < 12.f)
		{
			continue;   // у баз не травим
		}
		OutLocation = Grid->CellToWorld(C);
		return true;
	}
	return false;
}

void ATWGameMode::TickGas(float DeltaSeconds)
{
	for (int32 i = GasClouds.Num() - 1; i >= 0; --i)
	{
		if (!GasClouds[i] || GasClouds[i]->IsFinished())
		{
			if (GasClouds[i])
			{
				GasClouds[i]->Destroy();
			}
			GasClouds.RemoveAt(i);
		}
	}
	if (bMatchOver)
	{
		return;
	}
	GasTimer -= DeltaSeconds;
	if (GasTimer <= 0.f)
	{
		GasTimer = Rng.FRandRange(80.f, 140.f);
		FVector Spot;
		if (GasClouds.Num() < 2 && PickGasSpot(Spot))
		{
			SpawnGasCloud(Spot, !bMenuMode);
		}
	}
}

void ATWGameMode::ScareWildlife(const FVector& Location, float Radius)
{
	LastNoise = Location;   // гули слышат стрельбу
	LastNoiseTime = GetWorld()->GetTimeSeconds();
	ATWBat* First = nullptr;
	for (ATWBat* Bat : Bats)
	{
		if (Bat && Bat->Scare(Location, Radius) && !First)
		{
			First = Bat;
		}
	}
	// писк стаи — не чаще раза в 3 секунды
	const double Now = GetWorld()->GetTimeSeconds();
	if (First && Now - LastBatSqueak > 3.0)
	{
		LastBatSqueak = Now;
		PlaySfx(TEXT("S_Bats"), First->GetActorLocation(), 0.5f, 0.15f);
	}
}

bool ATWGameMode::TryClaimDig(const FIntPoint& Cell, ATWUnit* Unit)
{
	const double Now = GetWorld()->GetTimeSeconds();
	FDigClaim& C = DigClaims.FindOrAdd(Cell);
	if (C.Unit.IsValid() && C.Unit.Get() != Unit && C.Unit->IsAlive() && Now - C.Time < 0.35)
	{
		return false;
	}
	C.Unit = Unit;
	C.Time = Now;
	return true;
}

bool ATWGameMode::TryPlayGroup(FName Group, float MinInterval)
{
	const double Now = GetWorld()->GetTimeSeconds();
	if (double* Last = GroupLastPlay.Find(Group))
	{
		if (Now - *Last < MinInterval)
		{
			return false;
		}
		*Last = Now;
		return true;
	}
	GroupLastPlay.Add(Group, Now);
	return true;
}
