#pragma once
#include "CoreMinimal.h"

class USkeletalMesh;
class UMaterialInterface;
namespace TWCharacterAuthoring
{
	bool BindAtlas(USkeletalMesh& Mesh, UMaterialInterface& Material, bool& bChanged);
	int32 Run(const FString& Recipe, const FString& Params);
}
