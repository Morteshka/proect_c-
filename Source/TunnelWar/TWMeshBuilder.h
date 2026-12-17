#pragma once

#include "CoreMinimal.h"

class UProceduralMeshComponent;
class UMaterialInterface;
class UObject;

/**
 * Каждая грань хранит свои вершины, чтобы на ребре не смешивались нормали.
 * Результат одной сборки попадает в одну секцию UProceduralMeshComponent
 */
class TUNNELWAR_API FTWMeshBuilder
{
public:
	FTWMeshBuilder();

	/** Треугольник; OutwardHint — куда должна смотреть лицевая сторона. */
	void AddTriangle(FVector A, FVector B, FVector C, const FLinearColor& Color, const FVector& OutwardHint);

	/** Четырёхугольник P0-P1-P2-P3 (по кругу), бьётся на 2 треугольника. */
	void AddQuad(const FVector& P0, const FVector& P1, const FVector& P2, const FVector& P3,
		const FLinearColor& Color, const FVector& OutwardHint);
	void AddAtlasPage(const FVector& Center, const FVector& Right, const FVector& Down,
		const FVector& Normal, int32 Tile, float U0 = 0.f, float U1 = 1.f);

	/** Коробка с возможным сужением верха (TopScale < 1 — пирамидка, 0 — шип). */
	void AddBox(const FVector& Center, const FVector& Half, const FLinearColor& Color,
		float TopScale = 1.f, const FRotator& Rotation = FRotator::ZeroRotator);

	/** Призма/конус между двумя точками (RadiusB = 0 — конус). */
	void AddPrism(const FVector& A, const FVector& B, float RadiusA, float RadiusB, int32 Sides, const FLinearColor& Color, float Phase = 0.f);

	/** Плоское кольцо на земле. */
	void AddRing(const FVector& Center, float InnerRadius, float OuterRadius, int32 Segments, const FLinearColor& Color);

	/** UV по мировым координатам (проекция по главной оси нормали) — для тайловых текстур. */
	void SetWorldUV(bool bEnable, float CmPerTile = 300.f) { bWorldUV = bEnable; UVScale = 1.f / FMath::Max(1.f, CmPerTile); }
	/** "Запекать" ли простой свет в цвет вершин (нужно только для неосвещённого материала). */
	void SetBakeLighting(bool bEnable) { bBake = bEnable; }

	void Reset();
	bool IsEmpty() const { return Vertices.Num() == 0; }
	int32 NumVertices() const { return Vertices.Num(); }
	int32 NumUVs() const { return UVs.Num(); }
	int32 NumTriangleIndices() const { return Triangles.Num(); }

	/** Полностью заменить меш одной секцией (старое поведение). */
	void ApplyTo(UProceduralMeshComponent* Mesh, bool bCreateCollision) const;
	/** Записать в указанную секцию (меш не очищается). */
	void ApplyToSection(UProceduralMeshComponent* Mesh, int32 Section, bool bCreateCollision, UMaterialInterface* Material) const;

	// Общий материал вершинных цветов
	static UMaterialInterface* GetVertexColorMaterial();
	static bool ShouldBakeLighting();

private:
	TArray<FVector> Vertices;
	TArray<int32> Triangles;
	TArray<FVector> Normals;
	TArray<FVector2D> UVs;
	TArray<FLinearColor> Colors;

	bool bBake = true;
	bool bWorldUV = false;
	float UVScale = 1.f / 300.f;
};

/** Поверхности текстурированных поделок: у каждой — своя секция меша и свой материал (текстура × цвет вершин). */
enum class ETWSurf : uint8
{
	Plain,   // только цвет вершин (стекло, огни, верёвки)
	Rust,    // клёпаная броня с ржавчиной и подтёками
	Gun,     // воронёная сталь с потёртостями
	Wood,    // доски/древко
	Paper,   // вощёная бумага с печатью (динамит)
	Num
};

struct TUNNELWAR_API FTWSurfMesh
{
	FTWMeshBuilder S[static_cast<int32>(ETWSurf::Num)];

	/** RustTileCm — размер тайла брони (заклёпки/швы), у мелких предметов меньше. */
	explicit FTWSurfMesh(float RustTileCm = 150.f);
	FTWMeshBuilder& operator[](ETWSurf Kind) { return S[static_cast<int32>(Kind)]; }
	/** Очищает меш и пишет непустые поверхности отдельными секциями. */
	void ApplyTo(UProceduralMeshComponent* Mesh) const;
	static UMaterialInterface* GetMaterial(ETWSurf Kind);
};
