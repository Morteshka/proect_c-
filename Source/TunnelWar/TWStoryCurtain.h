#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TWStoryCurtain.generated.h"

class UProceduralMeshComponent;

UCLASS()
class ATWStoryCurtain : public AActor
{
    GENERATED_BODY()
public:
    ATWStoryCurtain();
    static void SetOpen(UWorld* World, const FVector& Location, bool bOpen);
    virtual void Tick(float DeltaSeconds) override;
protected:
    virtual void BeginPlay() override;
private:
    UPROPERTY() TObjectPtr<UProceduralMeshComponent> Cloth;
    float Opening = 0.f;
    float TargetOpening = 0.f;
};
