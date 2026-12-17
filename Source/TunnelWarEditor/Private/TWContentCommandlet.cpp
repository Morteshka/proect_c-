#include "TWContentCommandlet.h"
#include "TWCharacterAuthoring.h"
#include "AssetImportTask.h"
#include "AssetToolsModule.h"
#include "Dom/JsonObject.h"
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Sound/SoundWave.h"
#include "UObject/SavePackage.h"

namespace
{
struct FImport
{
	FString Source, Folder, AssetName;
	TSharedPtr<FJsonObject> Rule;
};

FString Field(const FJsonObject& Object, const TCHAR* Key)
{
	FString Result;
	Object.TryGetStringField(Key, Result);
	return Result;
}

bool Expand(const TArray<TSharedPtr<FJsonValue>>& Rules, const FString& Root, TArray<FImport>& Work)
{
	TSet<FString> Destinations;
	for (const auto& Value : Rules)
	{
		const TSharedPtr<FJsonObject>* RuleObject = nullptr;
		if (!Value.IsValid() || !Value->TryGetObject(RuleObject) || !RuleObject || !RuleObject->IsValid())
		{
			UE_LOG(LogTemp, Error, TEXT("Each TWContent recipe entry must be a JSON object"));
			return false;
		}
		const TSharedPtr<FJsonObject>& Rule = *RuleObject;
		const FString Skip = Field(*Rule, TEXT("unless"));
		if (!Skip.IsEmpty() && !FPlatformMisc::GetEnvironmentVariable(*Skip).IsEmpty()) continue;
		const FString Source = Field(*Rule, TEXT("source"));
		const FString Destination = Field(*Rule, TEXT("dest"));
		if (Source.IsEmpty() || Destination.IsEmpty())
		{
			UE_LOG(LogTemp, Error, TEXT("TWContent import entries require source and dest"));
			return false;
		}
		const FString Pattern = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / Source);
		const FString Folder = Root / Destination;
		TArray<FString> Files;
		IFileManager::Get().FindFiles(Files, *Pattern, true, false);
		Files.Sort();
		TArray<FString> Wanted;
		const FString Selection = Field(*Rule, TEXT("selection"));
		if (!Selection.IsEmpty()) FPlatformMisc::GetEnvironmentVariable(*Selection).ParseIntoArray(Wanted, TEXT(","));
		const bool bSubset = !Wanted.IsEmpty();
		if (Files.IsEmpty()) { UE_LOG(LogTemp, Error, TEXT("No input matches %s"), *Pattern); return false; }
		for (const FString& File : Files)
		{
			const FString Name = FPaths::GetBaseFilename(File);
			if (bSubset && !Wanted.Remove(Name)) continue;
			const FString Target = Folder / Name;
			if (Destinations.Contains(Target)) { UE_LOG(LogTemp, Error, TEXT("Duplicate destination %s"), *Target); return false; }
			Destinations.Add(Target);
			Work.Add({FPaths::GetPath(Pattern) / File, Folder, Name, Rule});
		}
		if (!Wanted.IsEmpty()) { UE_LOG(LogTemp, Error, TEXT("Missing selected inputs: %s"), *FString::Join(Wanted, TEXT(", "))); return false; }
	}
	return !Work.IsEmpty();
}

bool Apply(UObject* Object, const FImport& Item)
{
	const FJsonObject& Rule = *Item.Rule;
	if (auto* Texture = Cast<UTexture2D>(Object))
	{
		double Width;
		if (Rule.TryGetNumberField(TEXT("width"), Width) && Texture->Source.GetSizeX() != Width) return false;
		const FString Preset = Field(Rule, TEXT("preset"));
		if (!Preset.IsEmpty())
		{
			Texture->LODGroup = TEXTUREGROUP_UI;
			if (Preset != TEXT("portraitKeepStreaming")) Texture->NeverStream = true;
			if (Preset == TEXT("illustration")) Texture->CompressionNoAlpha = true;
			else Texture->CompressionSettings = TC_EditorIcon;
			if (Preset == TEXT("icon") || Preset == TEXT("illustration")) Texture->MipGenSettings = TMGS_NoMipmaps;
			if (Preset == TEXT("notebook")) Texture->MipGenSettings = TMGS_SimpleAverage;
		}
	}
	else if (auto* Wave = Cast<USoundWave>(Object))
	{
		double Expected;
		if (Rule.TryGetNumberField(TEXT("seconds"), Expected) && FMath::Abs(Wave->Duration - Expected) > .005) return false;
		bool bInline = false;
		if (Rule.TryGetBoolField(TEXT("forceInline"), bInline) && bInline) Wave->LoadingBehavior = ESoundWaveLoadingBehavior::ForceInline;
		TArray<FString> Loops;
		if (Rule.TryGetStringArrayField(TEXT("loops"), Loops) && Loops.Contains(Item.AssetName)) Wave->bLooping = true;
	}
	else return false;
	Object->PostEditChange();
	Object->MarkPackageDirty();
	UPackage* Package = Object->GetOutermost();
	const FString Filename = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	return UPackage::SavePackage(Package, Object, *Filename, Args);
}
}

int32 UTWContentCommandlet::Main(const FString& Params)
{
	FString Recipe;
	FParse::Value(*Params, TEXT("recipe="), Recipe);
	if (Recipe == TEXT("writing_hands") || Recipe == TEXT("bind_character_atlas")) return TWCharacterAuthoring::Run(Recipe, Params);
	const FString Path = FPaths::ProjectDir() / TEXT("Tools/Content/imports.json");
	FString Text;
	TSharedPtr<FJsonObject> Catalog;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		UE_LOG(LogTemp, Error, TEXT("Cannot read TWContent catalog %s"), *Path);
		return 1;
	}
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	if (!FJsonSerializer::Deserialize(Reader, Catalog) || !Catalog.IsValid())
	{
		UE_LOG(LogTemp, Error, TEXT("Invalid TWContent catalog %s: %s"), *Path, *Reader->GetErrorMessage());
		return 1;
	}
	const TArray<TSharedPtr<FJsonValue>>* Rules;
	if (!Catalog->TryGetArrayField(Recipe, Rules)) { UE_LOG(LogTemp, Error, TEXT("Unknown TWContent recipe '%s'"), *Recipe); return 1; }
	FString Root = TEXT("/Game/TunnelWar");
	if (FParse::Param(*Params, TEXT("testoutput")))
	{
		const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("NativeImportTest/"));
		IFileManager::Get().MakeDirectory(*Directory, true);
		FPackageName::RegisterMountPoint(TEXT("/TWImportTest/"), Directory);
		Root = TEXT("/TWImportTest");
	}
	TArray<FImport> Work;
	if (!Expand(*Rules, Root, Work)) return 1;
	if (!FParse::Param(*Params, TEXT("listonly")))
	{
		auto& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
		for (const auto& Item : Work)
		{
			TStrongObjectPtr<UAssetImportTask> Task(NewObject<UAssetImportTask>());
			Task->Filename = Item.Source;
			Task->DestinationPath = Item.Folder;
			Task->bAutomated = Task->bReplaceExisting = true;
			Tools.ImportAssetTasks({Task.Get()});
			const auto& Objects = Task->GetObjects();
			UObject* Imported = Objects.Num() == 1 ? Objects[0] : nullptr;
			if (!IsValid(Imported) || Imported->GetOutermost()->GetName() != Item.Folder / Item.AssetName || !Apply(Imported, Item))
			{
				UE_LOG(LogTemp, Error, TEXT("Failed to import or save %s"), *Item.Source);
				return 1;
			}
		}
	}
	UE_LOG(LogTemp, Display, TEXT("TWContent done %s %d"), *Recipe, Work.Num());
	return 0;
}
