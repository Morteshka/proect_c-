#include "TWMeshBuilder.h"
#include "ProceduralMeshComponent.h"
#include "Materials/MaterialInterface.h"
#include "Materials/Material.h"
#include "Engine/Engine.h"
#include "UObject/UObjectGlobals.h"

namespace
{
	UMaterialInterface* GCachedMaterial = nullptr;
	bool GBakeLighting = true;
	bool GMaterialResolved = false;

	void ResolveMaterial()
	{
		if (GMaterialResolved && GCachedMaterial)
		{
			return;
		}
		GMaterialResolved = true;

		GCachedMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/TunnelWar/M_VertexColor.M_VertexColor"), nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (GCachedMaterial)
		{
			GBakeLighting = false;
			GCachedMaterial->AddToRoot();
			return;
		}

		GBakeLighting = true;
		if (GEngine && GEngine->VertexColorMaterial)
		{
			GCachedMaterial = GEngine->VertexColorMaterial;
			return;
		}
		GCachedMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial"));
		if (GCachedMaterial)
		{
			GCachedMaterial->AddToRoot();
		}
	}
}

UMaterialInterface* FTWMeshBuilder::GetVertexColorMaterial()
{
	ResolveMaterial();
	return GCachedMaterial;
}

bool FTWMeshBuilder::ShouldBakeLighting()
{
	ResolveMaterial();
	return GBakeLighting;
}

FTWMeshBuilder::FTWMeshBuilder()
{
	bBake = ShouldBakeLighting();
}

void FTWMeshBuilder::Reset()
{
	Vertices.Reset();
	Triangles.Reset();
	Normals.Reset();
	UVs.Reset();
	Colors.Reset();
}

void FTWMeshBuilder::AddTriangle(FVector A, FVector B, FVector C, const FLinearColor& Color, const FVector& OutwardHint)
{
	// Проверено в игре: у Unreal лицевая сторона треугольника — та, ПРОТИВ которой смотрит (B-A)x(C-A).
	// Поэтому порядок вершин делаем таким, чтобы (B-A)x(C-A) смотрел внутрь, а нормаль N — наружу.
	FVector N = FVector::CrossProduct(B - A, C - A);
	if (N.SizeSquared() < KINDA_SMALL_NUMBER)
	{
		return;
	}
	if (FVector::DotProduct(N, OutwardHint) > 0.f)
	{
		Swap(B, C);
	}
	else
	{
		N = -N;
	}
	N.Normalize();

	FLinearColor Final = Color;
	if (bBake)
	{
		static const FVector LightDir = FVector(0.45f, 0.3f, 0.85f).GetSafeNormal();
		const float Diffuse = FMath::Max(0.f, FVector::DotProduct(N, LightDir));
		const float Up = N.Z * 0.5f + 0.5f;
		const float Shade = 0.35f + 0.5f * Diffuse + 0.15f * Up;
		Final = FLinearColor(Color.R * Shade, Color.G * Shade, Color.B * Shade, 1.f);
	}

	const int32 Base = Vertices.Num();
	const FVector P[3] = { A, B, C };
	for (int32 i = 0; i < 3; ++i)
	{
		Vertices.Add(P[i]);
		Normals.Add(N);
		Colors.Add(Final);
		Triangles.Add(Base + i);
		if (bWorldUV)
		{
			// Проекция на плоскость, наиболее перпендикулярную нормали
			const FVector Abs = N.GetAbs();
			FVector2D UV;
			if (Abs.Z >= Abs.X && Abs.Z >= Abs.Y)      UV = FVector2D(P[i].X, P[i].Y);
			else if (Abs.X >= Abs.Y)                    UV = FVector2D(P[i].Y, -P[i].Z);
			else                                        UV = FVector2D(P[i].X, -P[i].Z);
			UVs.Add(UV * UVScale);
		}
	}
	if (!bWorldUV)
	{
		UVs.Add(FVector2D(0, 0));
		UVs.Add(FVector2D(1, 0));
		UVs.Add(FVector2D(0, 1));
	}
}

void FTWMeshBuilder::AddQuad(const FVector& P0, const FVector& P1, const FVector& P2, const FVector& P3,
	const FLinearColor& Color, const FVector& OutwardHint)
{
	AddTriangle(P0, P1, P2, Color, OutwardHint);
	AddTriangle(P0, P2, P3, Color, OutwardHint);
}

void FTWMeshBuilder::AddAtlasPage(const FVector& Center, const FVector& Right, const FVector& Down,
	const FVector& Normal, int32 Tile, float U0, float U1)
{
	const FVector2D Origin(Tile % 8, Tile / 8);
	const int32 Base = Vertices.Num();
	const FVector2D Corners[] = { {0,0},{1,0},{1,1},{0,1} };
	for (const FVector2D& Corner : Corners)
	{
		Vertices.Add(Center + Right*(2*Corner.X-1) + Down*(2*Corner.Y-1));
		Normals.Add(Normal);
		Colors.Add(FLinearColor::White);
		const FVector2D UV(FMath::Lerp(U0,U1,Corner.X),Corner.Y);
		UVs.Add((Origin + FVector2D(.005,.005) + UV*.99)/8.f);
	}
	const bool bReverse = FVector::DotProduct(FVector::CrossProduct(Right,Down),Normal) > 0;
	for (const int32 Index : {0,1,2,0,2,3})
		Triangles.Add(Base + (bReverse ? (4-Index)%4 : Index));
}

void FTWMeshBuilder::AddBox(const FVector& Center, const FVector& Half, const FLinearColor& Color,
	float TopScale, const FRotator& Rotation)
{
	const FVector Local[8] =
	{
		FVector(-Half.X, -Half.Y, -Half.Z), FVector(Half.X, -Half.Y, -Half.Z),
		FVector(Half.X,  Half.Y, -Half.Z), FVector(-Half.X,  Half.Y, -Half.Z),
		FVector(-Half.X * TopScale, -Half.Y * TopScale, Half.Z), FVector(Half.X * TopScale, -Half.Y * TopScale, Half.Z),
		FVector(Half.X * TopScale,  Half.Y * TopScale, Half.Z), FVector(-Half.X * TopScale,  Half.Y * TopScale, Half.Z)
	};

	FVector P[8];
	for (int32 i = 0; i < 8; ++i)
	{
		P[i] = Center + Rotation.RotateVector(Local[i]);
	}

	auto Face = [&](int32 A, int32 B, int32 C, int32 D)
	{
		const FVector FaceCenter = (P[A] + P[B] + P[C] + P[D]) * 0.25f;
		AddQuad(P[A], P[B], P[C], P[D], Color, FaceCenter - Center);
	};

	Face(0, 1, 2, 3);
	Face(4, 5, 6, 7);
	Face(0, 1, 5, 4);
	Face(1, 2, 6, 5);
	Face(2, 3, 7, 6);
	Face(3, 0, 4, 7);
}

void FTWMeshBuilder::AddPrism(const FVector& A, const FVector& B, float RadiusA, float RadiusB, int32 Sides, const FLinearColor& Color, float Phase)
{
	Sides = FMath::Max(Sides, 3);
	const FVector D = (B - A).GetSafeNormal();
	const FVector Ref = FMath::Abs(D.Z) < 0.9f ? FVector::UpVector : FVector::ForwardVector;
	const FVector E1 = FVector::CrossProduct(D, Ref).GetSafeNormal();
	const FVector E2 = FVector::CrossProduct(D, E1);

	TArray<FVector> RingA, RingB;
	for (int32 k = 0; k < Sides; ++k)
	{
		const float T = 2.f * PI * (k + Phase) / Sides;
		const FVector Dir = E1 * FMath::Cos(T) + E2 * FMath::Sin(T);
		RingA.Add(A + Dir * RadiusA);
		RingB.Add(B + Dir * RadiusB);
	}
	const FVector Mid = (A + B) * 0.5f;
	for (int32 k = 0; k < Sides; ++k)
	{
		const int32 k2 = (k + 1) % Sides;
		if (RadiusB < 0.01f)
		{
			AddTriangle(RingA[k], RingA[k2], B, Color, (RingA[k] + RingA[k2]) * 0.5f - Mid);
		}
		else
		{
			AddQuad(RingA[k], RingA[k2], RingB[k2], RingB[k], Color, (RingA[k] + RingB[k2]) * 0.5f - Mid);
			AddTriangle(B, RingB[k], RingB[k2], Color, D);
		}
		AddTriangle(A, RingA[k2], RingA[k], Color, -D);
	}
}

void FTWMeshBuilder::AddRing(const FVector& Center, float InnerRadius, float OuterRadius, int32 Segments, const FLinearColor& Color)
{
	Segments = FMath::Max(Segments, 6);
	for (int32 i = 0; i < Segments; ++i)
	{
		const float A0 = 2.f * PI * i / Segments;
		const float A1 = 2.f * PI * (i + 1) / Segments;
		const FVector D0(FMath::Cos(A0), FMath::Sin(A0), 0.f);
		const FVector D1(FMath::Cos(A1), FMath::Sin(A1), 0.f);
		AddQuad(Center + D0 * InnerRadius, Center + D0 * OuterRadius, Center + D1 * OuterRadius, Center + D1 * InnerRadius,
			Color, FVector::UpVector);
	}
}

void FTWMeshBuilder::ApplyTo(UProceduralMeshComponent* Mesh, bool bCreateCollision) const
{
	if (!Mesh)
	{
		return;
	}
	Mesh->ClearAllMeshSections();
	ApplyToSection(Mesh, 0, bCreateCollision, GetVertexColorMaterial());
}

void FTWMeshBuilder::ApplyToSection(UProceduralMeshComponent* Mesh, int32 Section, bool bCreateCollision, UMaterialInterface* Material) const
{
	if (!Mesh || Vertices.Num() == 0)
	{
		return;
	}
	Mesh->CreateMeshSection_LinearColor(Section, Vertices, Triangles, Normals, UVs, Colors, TArray<FProcMeshTangent>(), bCreateCollision);
	Mesh->SetMaterial(Section, Material ? Material : GetVertexColorMaterial());
}


// Текстурированные поверхности


FTWSurfMesh::FTWSurfMesh(float RustTileCm)
{
	const bool bBake = FTWMeshBuilder::ShouldBakeLighting();
	for (FTWMeshBuilder& B : S)
	{
		B.SetBakeLighting(bBake);
	}
	(*this)[ETWSurf::Rust].SetWorldUV(true, RustTileCm);
	(*this)[ETWSurf::Gun].SetWorldUV(true, 45.f);
	(*this)[ETWSurf::Wood].SetWorldUV(true, 70.f);
	(*this)[ETWSurf::Paper].SetWorldUV(true, 22.f);
}

void FTWSurfMesh::ApplyTo(UProceduralMeshComponent* Mesh) const
{
	if (!Mesh)
	{
		return;
	}
	Mesh->ClearAllMeshSections();
	int32 Section = 0;
	for (int32 i = 0; i < static_cast<int32>(ETWSurf::Num); ++i)
	{
		if (!S[i].IsEmpty())
		{
			S[i].ApplyToSection(Mesh, Section++, false, GetMaterial(static_cast<ETWSurf>(i)));
		}
	}
}

UMaterialInterface* FTWSurfMesh::GetMaterial(ETWSurf Kind)
{
	static UMaterialInterface* Cache[static_cast<int32>(ETWSurf::Num)] = {};
	static bool bTried[static_cast<int32>(ETWSurf::Num)] = {};
	const int32 i = static_cast<int32>(Kind);
	if (Kind == ETWSurf::Plain)
	{
		return FTWMeshBuilder::GetVertexColorMaterial();
	}
	if (!bTried[i])
	{
		bTried[i] = true;
		static const TCHAR* Paths[] = { nullptr,
			TEXT("/Game/TunnelWar/Materials/MI_RustMetal.MI_RustMetal"), TEXT("/Game/TunnelWar/Materials/MI_GunMetal.MI_GunMetal"),
			TEXT("/Game/TunnelWar/Materials/MI_WoodPlanks.MI_WoodPlanks"), TEXT("/Game/TunnelWar/Materials/MI_Paper.MI_Paper") };
		Cache[i] = LoadObject<UMaterialInterface>(nullptr, Paths[i], nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Cache[i] && Kind == ETWSurf::Wood)
		{
			Cache[i] = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/TunnelWar/Materials/MI_Wood.MI_Wood"), nullptr, LOAD_NoWarn | LOAD_Quiet);
		}
		if (Cache[i])
		{
			Cache[i]->AddToRoot();
		}
	}
	// нет материала (не импортирован) — как раньше, один цвет вершин
	return Cache[i] ? Cache[i] : FTWMeshBuilder::GetVertexColorMaterial();
}
