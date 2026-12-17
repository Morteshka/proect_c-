#pragma once

#include "Math/Vector.h"

class UProceduralMeshComponent;

namespace TWTrain
{
    constexpr float CoachCenterX = -790.f;
    constexpr float BattleScale = 1.30f;
    inline const FVector StoryScale(BattleScale*1.12f, BattleScale*1.08f, BattleScale*1.05f);
    // Positions in centimetres relative to the moving carriage root (after exterior scale).
    constexpr float CoachFloorZ = 66.f*(BattleScale*1.05f);
    constexpr float SeatY = 70.f;
    constexpr float SeatX(int32 Index) { constexpr float Places[] = {-300.f,-205.f,-110.f,110.f,205.f,300.f}; return Places[Index]; }
    void BuildExterior(UProceduralMeshComponent* Mesh, bool bKingsLeave, bool bStory, bool bLocomotive, UProceduralMeshComponent* Cutaway = nullptr, UProceduralMeshComponent* EngineMesh = nullptr);
    void BuildCarriageInterior(UProceduralMeshComponent* Mesh);
    void BuildPlatformDoor(UProceduralMeshComponent* Mesh, bool bRollerTrack);
    // Both leaf components are direct children of the frame. All dimensions are centimetres.
    void BuildBreachGate(UProceduralMeshComponent* Frame, UProceduralMeshComponent* NegativeLeaf, UProceduralMeshComponent* PositiveLeaf);
    void PoseBreachGate(UProceduralMeshComponent* NegativeLeaf, UProceduralMeshComponent* PositiveLeaf, float Progress);
    void BuildStoryTrack(UProceduralMeshComponent* Mesh, float StartX, float EndX, bool bBuriedTail, bool bTunnel, float TunnelMouthX, UProceduralMeshComponent* TunnelCover, bool bOpenThroughTrack = false);
    float ApproachSpeed(float Distance);
}
