#include "TWStoryCurtain.h"
#include "TWMeshBuilder.h"
#include "EngineUtils.h"
#include "ProceduralMeshComponent.h"

ATWStoryCurtain::ATWStoryCurtain()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Rail")));
    Cloth = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Cloth"));
    Cloth->SetupAttachment(RootComponent);
    Cloth->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void ATWStoryCurtain::BeginPlay()
{
    Super::BeginPlay();
    FTWMeshBuilder Mesh;
    // Anchor the gathered curtain at the right jamb of the gallery doorway.
    for (int32 Fold = 0; Fold < 16; ++Fold)
    {
        const float X = -200.f + Fold * 12.5f;
        const float Y = Fold % 2 ? 4.f : -4.f;
        const FVector A(X, Y, 8.f), B(X+12.5f, -Y, 8.f);
        const FVector C(X+12.5f, -Y, 220.f), D(X, Y, 220.f);
        const FLinearColor Velvet(.24f,.036f,.043f);
        Mesh.AddQuad(A,B,C,D,Velvet,FVector::RightVector);
        Mesh.AddQuad(D,C,B,A,Velvet,-FVector::RightVector);
    }
    Mesh.ApplyTo(Cloth, false);
    Cloth->SetMaterial(0, FTWMeshBuilder::GetVertexColorMaterial());
    Cloth->SetRelativeLocation(FVector(100.f,0.f,0.f));
}

void ATWStoryCurtain::SetOpen(UWorld* World, const FVector& Location, bool bOpen)
{
    if (!World) { return; }
    for (TActorIterator<ATWStoryCurtain> It(World); It; ++It)
    {
        if (FVector::DistSquared2D(It->GetActorLocation(),Location) < 100.f)
        {
            It->TargetOpening = bOpen ? 1.f : 0.f;
            It->SetActorTickEnabled(true);
            return;
        }
    }
    if (!bOpen) { World->SpawnActor<ATWStoryCurtain>(Location,FRotator::ZeroRotator); }
}

void ATWStoryCurtain::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    Opening = FMath::FInterpConstantTo(Opening,TargetOpening,DeltaSeconds,.9f);
    Cloth->SetRelativeScale3D(FVector(FMath::Lerp(1.f,.12f,FMath::SmoothStep(0.f,1.f,Opening)),1.f,1.f));
    if (Opening == TargetOpening) { SetActorTickEnabled(false); }
}
