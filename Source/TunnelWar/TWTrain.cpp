#include "TWTrain.h"
#include "TWMeshBuilder.h"
#include "ProceduralMeshComponent.h"

void TWTrain::BuildExterior(UProceduralMeshComponent* Mesh, bool bKL, bool bStory, bool bLocomotive, UProceduralMeshComponent* Cutaway, UProceduralMeshComponent* EngineMesh)
{
	// Бронепоезд: обшитый бронёй паровоз со скошенными листами, бронированная будка, юбки над колёсами;
	// за ним броневагон с двумя орудийными башнями, командирской рубкой и пулемётными амбразурами.
	// Броня — тёмная клёпаная сталь в ржавчине (текстура × почти чёрный цвет вершин).
	// Локальные оси: X — вперёд по ходу, Y — вбок, Z — вверх; нос в начале координат; весь меш масштабирован TrainScale.
	FTWSurfMesh M(150.f);
	FTWSurfMesh Removable(150.f);
	FTWSurfMesh& Roof = Cutaway ? Removable : M;
	FTWMeshBuilder& Ar = M[ETWSurf::Rust];
	FTWMeshBuilder& Gn = M[ETWSurf::Gun];
	FTWMeshBuilder& Pl = M[ETWSurf::Plain];

	// цвет вершин = итоговый средний цвет (материал нормирует текстуру): почти чёрная сталь, ржавчина — из текстуры
	const FLinearColor Armor = bStory ? FLinearColor(.104f,.105f,.096f) : FLinearColor(.026f,.025f,.024f), ArmorD = bStory ? FLinearColor(.068f,.067f,.064f) : FLinearColor(.017f,.016f,.016f), Black(0.009f, 0.009f, 0.009f), Soot(0.004f, 0.004f, 0.004f),
		WheelC(0.06f, 0.016f, 0.01f), Brass(0.2f, 0.14f, 0.05f), Slit(0.f, 0.f, 0.f),
		Band = bKL ? FLinearColor(0.16f, 0.035f, 0.24f) : FLinearColor(0.4f, 0.37f, 0.31f),
		Trim = bKL ? FLinearColor(0.03f, 0.025f, 0.035f) : FLinearColor(0.32f, 0.22f, 0.05f);

	auto Wheel = [&](FTWSurfMesh& Part, float X, float Y, float R)
	{
		Part[ETWSurf::Rust].AddPrism(FVector(X, Y - 3.f, R), FVector(X, Y + 3.f, R), R, R, 16, WheelC);
		Part[ETWSurf::Gun].AddPrism(FVector(X, Y - 3.5f, R), FVector(X, Y + 3.5f, R), R * 0.3f, R * 0.3f, 8, Black);
	};
	auto Emblem = [&](FTWMeshBuilder& Target, float X, float Y, float Z, float R)
	{
		const float S = Y > 0.f ? 1.f : -1.f;
		Target.AddPrism(FVector(X, Y, Z), FVector(X, Y + S * 1.2f, Z), R, R, 16, Band);
		Target.AddPrism(FVector(X, Y + S * 1.2f, Z), FVector(X, Y + S * 1.8f, Z), R * 0.62f, R * 0.62f, 16, Trim);
		Target.AddBox(FVector(X, Y + S * 1.9f, Z), FVector(R * 0.1f, 0.3f, R * 0.5f), Band);
		Target.AddBox(FVector(X, Y + S * 1.9f, Z + R * 0.15f), FVector(R * 0.35f, 0.3f, R * 0.08f), Band);
	};

	if (bLocomotive)
	{
		FTWSurfMesh Engine(150.f);
		FTWSurfMesh& Part = EngineMesh ? Engine : M;
		auto& EngineArmor = Part[ETWSurf::Rust];
		auto& EngineMetal = Part[ETWSurf::Gun];
		auto& EnginePlain = Part[ETWSurf::Plain];
		// паровоз
		EngineArmor.AddBox(FVector(-250.f, 0, 50.f), FVector(245.f, 64.f, 12.f), Black);                                // рама
		EngineArmor.AddBox(FVector(-6.f, 0, 42.f), FVector(16.f, 70.f, 28.f), ArmorD, 0.35f);                           // бронированный клин-путеочиститель
		for (const float S : { -1.f, 1.f })
		{
			EngineMetal.AddPrism(FVector(8.f, S * 48.f, 34.f), FVector(18.f, S * 48.f, 34.f), 8.f, 9.f, 10, Black);   // буфера
		}
		// бронекожух котла: скошенные борта и крыша, лобовой лист
		EngineArmor.AddBox(FVector(-190.f, 0, 148.f), FVector(160.f, 62.f, 60.f), Armor, 0.74f);
		EngineArmor.AddBox(FVector(-26.f, 0, 140.f), FVector(8.f, 58.f, 52.f), ArmorD, 0.7f);
		EngineArmor.AddBox(FVector(-190.f, 0, 210.f), FVector(150.f, 44.f, 3.f), ArmorD);                               // крыша кожуха
		for (const float X : { -70.f, -150.f, -230.f, -310.f })
		{
			EngineArmor.AddBox(FVector(X, 0, 148.f), FVector(3.f, 63.f, 61.f), ArmorD, 0.74f);                          // накладки-стыки листов
		}
		// труба сквозь броню, закопчённая крыша вокруг
		EngineMetal.AddPrism(FVector(-80.f, 0, 205.f), FVector(-80.f, 0, 268.f), 17.f, 21.f, 12, Black);
		EngineMetal.AddPrism(FVector(-80.f, 0, 268.f), FVector(-80.f, 0, 280.f), 26.f, 23.f, 12, Soot);
		EngineArmor.AddBox(FVector(-80.f, 0, 214.f), FVector(40.f, 40.f, 1.f), Soot);
		EngineMetal.AddPrism(FVector(-190.f, 0, 212.f), FVector(-190.f, 0, 236.f), 20.f, 14.f, 12, Brass * 0.6f);      // сухопарник
		EngineMetal.AddPrism(FVector(-255.f, 0, 212.f), FVector(-255.f, 0, 232.f), 7.f, 5.f, 8, Brass);                // свисток
		// прожектор в бронированном коробе
		EngineArmor.AddBox(FVector(-30.f, 0, 206.f), FVector(12.f, 18.f, 14.f), ArmorD);
		EnginePlain.AddPrism(FVector(-17.f, 0, 206.f), FVector(-16.f, 0, 206.f), 11.f, 11.f, 14, FLinearColor(1.f, 0.92f, 0.65f));
		// поручни и лесенки
		for (const float S : { -1.f, 1.f })
		{
			EngineMetal.AddPrism(FVector(-40.f, S * 66.f, 168.f), FVector(-330.f, S * 66.f, 168.f), 1.2f, 1.2f, 5, Black);
			// юбки над колёсами с нижней кромкой
			EngineArmor.AddBox(FVector(-195.f, S * 67.f, 72.f), FVector(170.f, 3.f, 34.f), Armor);
			EngineArmor.AddBox(FVector(-195.f, S * 69.f, 40.f), FVector(170.f, 2.f, 3.f), ArmorD);
			for (const float X : { -115.f, -205.f, -295.f })
			{
				Wheel(Part, X, S * 58.f, 44.f);
			}
			EngineMetal.AddBox(FVector(-205.f, S * 62.f, 40.f), FVector(95.f, 1.5f, 3.f), Black);                     // спарник (виден снизу)
			EngineArmor.AddBox(FVector(-150.f, S * 61.f, 132.f), FVector(130.f, 1.f, 5.f), Band);                     // полоса фракции
			EngineArmor.AddBox(FVector(-150.f, S * 61.3f, 140.f), FVector(130.f, 1.f, 1.5f), Trim);
		}
		// бронированная будка машиниста: смотровые щели, дверь, эмблема фракции
		if (!bStory)
			EngineArmor.AddBox(FVector(-400.f, 0, 170.f), FVector(78.f, 74.f, 112.f), Armor, 0.9f);
		else
		{
			EngineArmor.AddBox(FVector(-465,0,170),FVector(13,74,112),Armor,.94f);
			EngineArmor.AddBox(FVector(-365,0,170),FVector(43,74,112),Armor,.94f);
			EngineArmor.AddBox(FVector(-430,-64,170),FVector(25,6,112),ArmorD);
			EngineArmor.AddBox(FVector(-430,0,252),FVector(25,68,31),ArmorD);
			Part[ETWSurf::Wood].AddBox(FVector(-430,0,63),FVector(24,73,3),FLinearColor(.29f,.19f,.11f));
			// A shaded oil lantern lights the service hatch.
			EngineMetal.AddBox(FVector(-397,79,209),FVector(7,5,11),Brass);
			EnginePlain.AddBox(FVector(-397,85,209),FVector(5,2,7),FLinearColor(1.f,.82f,.55f));
			EngineMetal.AddBox(FVector(-397,84,219),FVector(9,8,2),ArmorD);
			EngineMetal.AddBox(FVector(-452,77,66),FVector(5,4,3),ArmorD);
			EnginePlain.AddBox(FVector(-452,81,64),FVector(4,1,1.2f),FLinearColor(.85f,.68f,.42f));
		}
		EngineArmor.AddBox(FVector(-400.f, 0, 285.f), FVector(84.f, 72.f, 5.f), ArmorD, 0.85f);
		EngineArmor.AddBox(FVector(-326.f, 0, 230.f), FVector(5.f, 50.f, 24.f), ArmorD);                                // лобовой лист будки
		for (const float Y : { -30.f, 30.f })
		{
			EnginePlain.AddBox(FVector(-320.f, Y, 236.f), FVector(1.f, 14.f, 2.2f), Slit);                              // щели вперёд
		}
		for (const float S : { -1.f, 1.f })
		{
			EnginePlain.AddBox(FVector(-380.f, S * 71.5f, 238.f), FVector(30.f, 1.f, 2.2f), Slit);
			if (!bStory || S<0)
			{
				EngineArmor.AddBox(FVector(-430.f,S*71.f,150.f), FVector(22.f,1.2f,50.f),ArmorD);
				EngineMetal.AddBox(FVector(-412.f,S*72.5f,150.f),FVector(1.f,1.f,6.f),Black);
			}
			Emblem(EngineArmor, -372.f, S * 72.f, 170.f, 22.f);
			if (!bStory)
			{
				for (int32 k = 0; k < 4; ++k)
					EngineMetal.AddBox(FVector(-470.f, S * 70.f, 50.f + k * 18.f), FVector(6.f, 4.f, 1.2f), Black);
			}
		}
		// отблеск топки под будкой
		EnginePlain.AddBox(FVector(-345.f, 0, 66.f), FVector(16.f, 30.f, 6.f), FLinearColor(1.f, 0.35f, 0.05f));
		if (EngineMesh) Engine.ApplyTo(EngineMesh);
	}

	// броневагон
	const float W0 = -500.f;
	Gn.AddBox(FVector(W0 + 4.f, 0, 40.f), FVector(14.f, 18.f, 8.f), Black);                                 // сцепка
	Ar.AddBox(FVector(W0 - 290.f, 0, 52.f), FVector(275.f, 66.f, 12.f), Black);                             // рама
	if (bStory)
	{
		// The loading aperture is in the side armour; the riveted roof spans the doorway.
		const float C = TWTrain::CoachCenterX;
		auto& NearPlate = Roof[ETWSurf::Rust];
		auto& NearIron = Roof[ETWSurf::Gun];
		auto SideShell = [&](FTWMeshBuilder& Builder, float X, float Half, float Side)
		{
			// Retain the original inset top silhouette while leaving room between the two side sheets.
			const FVector A(X-Half,Side*74,62), B(X+Half,Side*74,62);
			const FVector D(X-Half*.94f,Side*69.56f,242), E(X+Half*.94f,Side*69.56f,242);
			const FVector Normal(0,Side,0), Inset=-Normal*2.8f;
			Builder.AddQuad(A,B,E,D,Armor,Normal);
			Builder.AddQuad(A+Inset,D+Inset,E+Inset,B+Inset,ArmorD,-Normal);
			Builder.AddQuad(A,D,D+Inset,A+Inset,ArmorD,-FVector::ForwardVector);
			Builder.AddQuad(B,B+Inset,E+Inset,E,ArmorD,FVector::ForwardVector);
			Builder.AddQuad(D,E,E+Inset,D+Inset,ArmorD,FVector::UpVector);
		};
		for (float End : {-1.f,1.f})
		{
			Ar.AddBox(FVector(C+End*269,0,152),FVector(3,74,90),Armor,.94f);
			SideShell(NearPlate,C+End*161,111,1);
			SideShell(Ar,C+End*161,111,-1);
		}
		Ar.AddBox(FVector(C,-69,152),FVector(58,2,90),ArmorD);
		NearPlate.AddBox(FVector(C,0,245),FVector(272,71,4),ArmorD,.97f);
		NearPlate.AddBox(FVector(C,68,234),FVector(52,3.8,8.5),ArmorD);
		// Enclosed roller track sits against the eave. Only the two rollers travel with the door.
		NearIron.AddBox(FVector(C+51,74,240),FVector(104,4,2.4),ArmorD);
		for (float X : {-49.f,51.f,150.f})
			NearIron.AddBox(FVector(C+X,70,240),FVector(3,5,3),Black);
		M[ETWSurf::Wood].AddBox(FVector(C,0,63),FVector(267,74,3),FLinearColor(.29f,.19f,.11f));
		Gn.AddBox(FVector(C+50,77,65),FVector(105,4,2),ArmorD);
		// A hood keeps the boarding lamp out of the sliding panel's path.
		const FVector Lamp(C - 72, 81, 206);
		NearIron.AddBox(Lamp, FVector(8, 4, 10), Brass);
		Roof[ETWSurf::Plain].AddBox(Lamp + FVector(0, 5, 0), FVector(6, 2, 7), FLinearColor(1.f,.74f,.38f));
		NearIron.AddBox(Lamp + FVector(0, 4, 9), FVector(10, 8, 2), ArmorD);
	}
	else
	{
		Ar.AddBox(FVector(W0 - 290.f, 0, 152.f), FVector(272.f, 74.f, 90.f), Armor, 0.82f);
		Ar.AddBox(FVector(W0 - 290.f, 0, 245.f), FVector(246.f, 58.f, 4.f), ArmorD);
	}
	for (const float X : { W0 - 110.f, W0 - 200.f, W0 - 380.f, W0 - 470.f })
	{
		if (!bStory) Ar.AddBox(FVector(X, 0, 152.f), FVector(3.f, 75.f, 91.f), ArmorD, 0.82f);
		else for (float S : {-1.f,1.f})
			(S>0 ? Roof : M)[ETWSurf::Rust].AddBox(FVector(X,S*72,152),FVector(3,3,91),ArmorD,.82f);
	}
	// две орудийные башни (носовая смотрит вперёд, кормовая назад) и рубка командира посередине
	for (const float Tx : { W0 - 120.f, W0 - 460.f })
	{
		const float Fwd = Tx > W0 - 290.f ? 1.f : -1.f;
		Roof[ETWSurf::Rust].AddPrism(FVector(Tx, 0, 249.f), FVector(Tx, 0, 292.f), 48.f, 44.f, 14, Armor);
		Roof[ETWSurf::Rust].AddPrism(FVector(Tx, 0, 292.f), FVector(Tx, 0, 304.f), 44.f, 30.f, 14, ArmorD);
		Roof[ETWSurf::Rust].AddBox(FVector(Tx + Fwd * 44.f, 0, 272.f), FVector(8.f, 16.f, 12.f), ArmorD);                    // маска орудия
		Roof[ETWSurf::Gun].AddPrism(FVector(Tx + Fwd * 50.f, 0, 272.f), FVector(Tx + Fwd * 150.f, 0, 272.f), 5.f, 4.f, 10, Black);
		Roof[ETWSurf::Gun].AddPrism(FVector(Tx + Fwd * 150.f, 0, 272.f), FVector(Tx + Fwd * 158.f, 0, 272.f), 6.f, 6.f, 10, Black);   // дульный срез
		Roof[ETWSurf::Plain].AddBox(FVector(Tx + Fwd * 20.f, 0, 300.f), FVector(10.f, 3.f, 1.f), Slit);                       // перископ
	}
	Roof[ETWSurf::Rust].AddBox(FVector(W0 - 290.f, 0, 262.f), FVector(28.f, 26.f, 14.f), Armor, 0.8f);                       // рубка
	for (const float S : { -1.f, 1.f })
	{
		Roof[ETWSurf::Plain].AddBox(FVector(W0 - 290.f, S * 23.f, 266.f), FVector(18.f, 1.f, 2.f), Slit);
		// полосы фракции, амбразуры с пулемётами, дверь по центру, эмблема
		const bool bOpenDoor = bStory && S > 0;
		FTWSurfMesh& SidePlates = bOpenDoor ? Roof : M;
		const float StripHalf = bOpenDoor ? 106.f : 266.f;
		for (int32 Panel=0; Panel<(bOpenDoor ? 2 : 1); ++Panel)
		{
			const float X = TWTrain::CoachCenterX + (bOpenDoor ? (Panel ? 160.f : -160.f) : 0.f);
			SidePlates[ETWSurf::Rust].AddBox(FVector(X, S*70.f,178), FVector(StripHalf,1,6), Band);
			SidePlates[ETWSurf::Rust].AddBox(FVector(X, S*70.3f,187), FVector(StripHalf,1,1.6f), Trim);
		}
		for (int32 k = 0; k < 6; ++k)
		{
			const float X = W0 - 70.f - k * 88.f;
			if (FMath::Abs(X - (W0 - 290.f)) < 50.f)
			{
				continue;
			}
			SidePlates[ETWSurf::Rust].AddBox(FVector(X, S * 69.f, 210.f), FVector(16.f, 2.f, 7.f), ArmorD);                       // броневой козырёк
			SidePlates[ETWSurf::Plain].AddBox(FVector(X, S * 70.5f, 206.f), FVector(11.f, 1.f, 3.f), Slit);
			if (k == 1 || k == 4)
			{
				SidePlates[ETWSurf::Gun].AddPrism(FVector(X, S * 68.f, 206.f), FVector(X, S * 92.f, 206.f), 2.2f, 1.8f, 8, Black);   // ствол «Максима»
				SidePlates[ETWSurf::Gun].AddPrism(FVector(X, S * 70.f, 206.f), FVector(X, S * 78.f, 206.f), 4.5f, 4.5f, 10, Black);    // кожух
			}
		}
		if (!bOpenDoor)
		{
			SidePlates[ETWSurf::Rust].AddBox(FVector(W0 - 290.f, S * 72.5f, 128.f), FVector(36.f, 1.5f, 66.f), ArmorD);                 // дверь
			SidePlates[ETWSurf::Plain].AddBox(FVector(W0 - 290.f, S * 74.2f, 128.f), FVector(34.f, 0.4f, 64.f), Black * 0.5f);          // проём-тень
			SidePlates[ETWSurf::Gun].AddBox(FVector(W0 - 262.f, S * 75.f, 132.f), FVector(1.2f, 1.2f, 8.f), Black);                   // ручка
			if (!bStory)
				SidePlates[ETWSurf::Gun].AddBox(FVector(W0 - 290.f, S * 76.f, 58.f), FVector(32.f, 6.f, 2.f), Black);
		}
		Emblem(SidePlates[ETWSurf::Rust], W0 - 200.f, S * 72.f, 140.f, 26.f);
		Emblem(SidePlates[ETWSurf::Rust], W0 - 380.f, S * 72.f, 140.f, 26.f);
		// запасные рельсы на борту
		if (!bOpenDoor) Gn.AddBox(FVector(W0 - 290.f, S * 75.f, 92.f), FVector(220.f, 2.5f, 3.f), Black);
		for (const float X : { W0 - 80.f, W0 - 140.f, W0 - 440.f, W0 - 500.f })
		{
			Wheel(M, X, S * 58.f, 36.f);
		}
		Ar.AddBox(FVector(W0 - 110.f, S * 68.f, 50.f), FVector(70.f, 2.f, 18.f), ArmorD);                   // щитки тележек
		Ar.AddBox(FVector(W0 - 470.f, S * 68.f, 50.f), FVector(70.f, 2.f, 18.f), ArmorD);
	}
	// хвостовые красные фонари
	for (const float S : { -1.f, 1.f })
	{
		Ar.AddBox(FVector(W0 - 566.f, S * 52.f, 110.f), FVector(4.f, 8.f, 8.f), ArmorD);
		Pl.AddPrism(FVector(W0 - 570.f, S * 52.f, 110.f), FVector(W0 - 571.f, S * 52.f, 110.f), 5.f, 5.f, 10, FLinearColor(1.f, 0.05f, 0.02f));
	}
	M.ApplyTo(Mesh);
	if (Cutaway) Removable.ApplyTo(Cutaway);
}

void TWTrain::BuildCarriageInterior(UProceduralMeshComponent* Mesh)
{
	// This mesh uses centimetres directly in the moving carriage root's frame.
	FTWSurfMesh Surfaces(130.f);
	auto& Wood=Surfaces[ETWSurf::Wood];
	auto& Metal=Surfaces[ETWSurf::Gun];
	auto& Plate=Surfaces[ETWSurf::Rust];
	auto& Plain=Surfaces[ETWSurf::Plain];
	const FLinearColor Oak(.33f,.205f,.106f), Frame(.12f,.135f,.14f), Brass(.38f,.255f,.10f);
	const float Floor=CoachFloorZ;
	for (float Bank : {-1.f,1.f})
	{
		for (float End : {-1.f,1.f})
		{
			const float BenchX=End*207.f;
			for (float Slat : {-1.f,1.f})
				Wood.AddBox(FVector(BenchX,Bank*(SeatY+Slat*11),Floor+41.5f),FVector(131,10,2.5),Oak);
			Wood.AddBox(FVector(BenchX,Bank*90,Floor+67),FVector(131,2,7),Oak*.86f);
			for (float X : {BenchX-111,BenchX+111})
			{
				Metal.AddBox(FVector(X,Bank*88,Floor+36),FVector(2,2,36),Frame);
				Metal.AddBox(FVector(X,Bank*56,Floor+20),FVector(2,2,20),Frame);
				Metal.AddBox(FVector(X,Bank*72,Floor+38),FVector(3,18,2),Frame);
			}
		}
	}
	// Glazed slits, shutters, ribs and a handrail on the far bulkhead.
	for (float X : {-313.f,-209.f,-105.f,0.f,105.f,209.f,313.f})
	{
		Metal.AddBox(FVector(X-49,-93,Floor+112),FVector(2.5,2,96),Frame);
		Plate.AddBox(FVector(X,-92,Floor+149),FVector(32,3,11),Frame);
		Plain.AddBox(FVector(X,-88,Floor+146),FVector(27,1.3,3),FLinearColor(.085f,.14f,.15f));
		Plate.AddBox(FVector(X,-88,Floor+160),FVector(30,2,4),Frame);
		for (float H : {34.f,117.f,198.f})
			Metal.AddPrism(FVector(X-49,-91,Floor+H),FVector(X-49,-89,Floor+H),2,1.7f,6,Brass);
	}
	for (float X : {-207.f,207.f})
	{
		for (float End : {-1.f,1.f})
			Metal.AddPrism(FVector(X+End*97,-94,Floor+99),FVector(X+End*97,-84,Floor+99),2.3f,2.3f,6,Frame);
		Metal.AddPrism(FVector(X-97,-84,Floor+99),FVector(X+97,-84,Floor+99),2,2,8,Brass);
		Metal.AddBox(FVector(X,-91,Floor+194),FVector(10,4,11),Frame);
		Plain.AddBox(FVector(X,-86,Floor+194),FVector(6.5,1.2,7),FLinearColor(.95f,.72f,.42f));
		Metal.AddBox(FVector(X,-87,Floor+205),FVector(12,7,2),Frame);
	}
	// Ivan's stowed canvas bag lies under the end of the far bench.
	const FVector Bag(-300,-77,Floor+10);
	Plain.AddBox(Bag,FVector(20,12,10),FLinearColor(.19f,.17f,.095f),.82f);
	for (float X : {-10.f,10.f})
		Metal.AddBox(Bag+FVector(X,0,.7),FVector(1.7,12.1,10.1),FLinearColor(.095f,.071f,.04f),.82f);
	Metal.AddPrism(Bag+FVector(-8,0,10),Bag+FVector(-6,0,15),1.2f,1.2f,6,Frame);
	Metal.AddPrism(Bag+FVector(-6,0,15),Bag+FVector(6,0,15),1.2f,1.2f,6,Frame);
	Metal.AddPrism(Bag+FVector(6,0,15),Bag+FVector(8,0,10),1.2f,1.2f,6,Frame);
	Surfaces.ApplyTo(Mesh);
}

void TWTrain::BuildBreachGate(UProceduralMeshComponent* FrameMesh, UProceduralMeshComponent* NegativeLeaf, UProceduralMeshComponent* PositiveLeaf)
{
	FTWSurfMesh Posts(205.f);
	FTWMeshBuilder& PostIron = Posts[ETWSurf::Rust];
	FTWMeshBuilder& PostSteel = Posts[ETWSurf::Gun];
	const FLinearColor Sheet(.14f,.155f,.137f), Frame(.08f,.095f,.097f), Edge(.24f,.24f,.205f);
	const FLinearColor Ochre(.54f,.34f,.106f), Bolt(.19f,.17f,.135f);
	for (float Side : {-1.f,1.f})
	{
		const float PostY = Side*465.f;
		PostIron.AddBox(FVector(0,PostY,24),FVector(64,35,24),Frame);
		PostIron.AddBox(FVector(0,PostY,253),FVector(43,27,217),Sheet);
		PostIron.AddBox(FVector(0,PostY,473),FVector(50,34,11),Frame,.88f);
		for (float X : {-43.f,43.f})
		{
			PostSteel.AddBox(FVector(X,PostY,255),FVector(4,30,211),Edge);
			for (float Z : {67.f,145.f,306.f,441.f})
				PostSteel.AddPrism(FVector(X,PostY,Z),FVector(X*1.14f,PostY,Z),5.f,4.f,6,Bolt);
		}
		for (float Z : {68.f,232.f,403.f})
		{
			PostSteel.AddBox(FVector(0,Side*445.f,Z),FVector(15,18,14),Frame);
			PostSteel.AddPrism(FVector(0,Side*445.f,Z-16),FVector(0,Side*445.f,Z+16),8.f,8.f,10,Edge);
		}

		FTWSurfMesh Leaf(205.f);
		FTWMeshBuilder& Iron = Leaf[ETWSurf::Rust];
		FTWMeshBuilder& Steel = Leaf[ETWSurf::Gun];
		FTWMeshBuilder& Paint = Leaf[ETWSurf::Plain];
		auto At = [Side](float Face, float Across, float Z)
		{
			return FVector(Face,-Side*Across,Z);
		};
		for (int32 Bay=0; Bay<4; ++Bay)
		{
			const float Across=55.5f+111.f*Bay;
			Iron.AddBox(At(0,Across,224),FVector(6.5f,55.25f,224),Sheet*(.91f+.035f*Bay));
		}
		for (float Across : {5.f,111.f,222.f,333.f,439.f})
			Steel.AddBox(At(0,Across,224),FVector(9,4,223),Frame);
		for (float Z : {8.f,145.f,295.f,440.f})
			Steel.AddBox(At(0,222,Z),FVector(10,222,6),Frame);
		for (float Face : {-11.f,11.f})
		{
			// Two flat diagonal straps lead the eye from the jambs to the join.
			for (int32 Half=0; Half<2; ++Half)
			{
				const float Low=Half==0 ? 20.f : 217.f, High=Half==0 ? 217.f : 426.f;
				const float From=Half==0 ? 12.f : 432.f, To=444.f-From;
				Steel.AddQuad(At(Face,From,Low-6),At(Face,To,High-6),At(Face,To,High+6),
					At(Face,From,Low+6),Edge,FVector(Face,0,0));
			}
			for (float Across : {22.f,115.f,222.f,329.f,422.f})
			{
				for (float Z : {145.f,295.f})
					Steel.AddPrism(At(Face,Across,Z),At(Face*1.35f,Across,Z),3.7f,3.2f,6,Bolt);
			}
			const float Sign=FMath::Sign(Face);
			Paint.AddBox(At(Face+Sign,222,267),FVector(.85f,218,10),Ochre);
			for (float Across : {52.f,140.f,228.f,316.f,404.f})
				Paint.AddQuad(At(Face+Sign*2,Across-14,257),At(Face+Sign*2,Across,277),
					At(Face+Sign*2,Across+16,277),At(Face+Sign*2,Across+2,257),Frame,FVector(Face,0,0));
		}
		// Hinge straps travel with their sheared leaf; hinge pins stay in the posts.
		for (float Z : {54.f,218.f,389.f})
			Steel.AddBox(At(10,36,Z),FVector(5,35,5),Edge);
		Leaf.ApplyTo(Side<0.f ? NegativeLeaf : PositiveLeaf);
	}
	Posts.ApplyTo(FrameMesh);
	PoseBreachGate(NegativeLeaf,PositiveLeaf,0.f);
}

void TWTrain::PoseBreachGate(UProceduralMeshComponent* NegativeLeaf, UProceduralMeshComponent* PositiveLeaf, float Progress)
{
	const float T=FMath::Clamp(Progress,0.f,1.f);
	// The initial impact swings both leaves forward on their pins. Only later
	// does the mounting tear loose, letting them settle out against the jambs.
	const float Swing=T*(1.6f-.6f*T);
	const float Shear=FMath::SmoothStep(.38f,1.f,T);
	for (float Side : {-1.f,1.f})
	{
		UProceduralMeshComponent* Leaf=Side<0.f ? NegativeLeaf : PositiveLeaf;
		if (!Leaf) continue;
		const float FinalYaw=Side<0.f ? -86.f : 92.f;
		// Once the hinges tear, the panels fall away from the track and the exit.
		const float FinalPitch=Side<0.f ? -78.f : -86.f;
		const float FinalX=Side<0.f ? 78.f : 46.f;
		Leaf->SetRelativeLocationAndRotation(FVector(FinalX*Shear,Side*445.f,14.f-8.f*Shear),
			FRotator(FinalPitch*Shear,FinalYaw*Swing,0.f));
	}
}

float TWTrain::ApproachSpeed(float Distance)
{
	return FMath::Clamp(FMath::Sqrt(FMath::Max(0.f,2.f*260.f*Distance))+20.f,0.f,950.f);
}

void TWTrain::BuildStoryTrack(UProceduralMeshComponent* Mesh, float StartX, float EndX, bool bBuriedTail, bool bTunnel, float TunnelMouthX, UProceduralMeshComponent* TunnelCover, bool bOpenThroughTrack)
{
	FTWSurfMesh Surfaces(150.f);
	FTWSurfMesh Cover(150.f);
	auto& CoverWood=Cover[ETWSurf::Wood];
	auto& Steel = Surfaces[ETWSurf::Gun];
	auto& Iron = Surfaces[ETWSurf::Rust];
	auto& Wood = Surfaces[ETWSurf::Wood];
	const FLinearColor Rail(.17f,.17f,.16f), Polished(.36f,.38f,.37f), Timber(.17f,.11f,.07f);
	const float GaugeHalf = 57.f*StoryScale.Y;
	const float HalfLength = (EndX-StartX)*.5f;
	const float Center = (StartX+EndX)*.5f;
	for (float Side : {-GaugeHalf,GaugeHalf})
	{
		Steel.AddBox(FVector(Center,Side,3), FVector(HalfLength,6,1),Rail);
		Steel.AddBox(FVector(Center,Side,5), FVector(HalfLength,2,2),Rail);
		Steel.AddBox(FVector(Center,Side,8), FVector(HalfLength,3.8f,1.3f),Polished);
	}
	const float Pitch = 37.f*StoryScale.X;
	for (float X = FMath::CeilToFloat((StartX+10)/Pitch)*Pitch; X < EndX-10; X+=Pitch)
	{
		Wood.AddBox(FVector(X,0,1.3f), FVector(9,106,2.2f), Timber);
		for (float Side : {-GaugeHalf,GaugeHalf})
			Iron.AddBox(FVector(X,Side,3.6f),FVector(7,11,1.1f),Rail);
	}
	auto Buffer = [&](float X, float Inward)
	{
		for (float Y : {-GaugeHalf, GaugeHalf})
		{
			Steel.AddPrism(FVector(X,Y,7),FVector(X+Inward*14,Y,67),5,5,6,Rail);
			Steel.AddPrism(FVector(X-Inward*32,Y,7),FVector(X+Inward*14,Y,64),4,4,6,Rail);
		}
		Wood.AddBox(FVector(X+Inward*16,0,68),FVector(9,102,12),Timber*1.35f);
		for (float Y : {-56.f,56.f})
			Iron.AddBox(FVector(X+Inward*26,Y,69),FVector(3,14,9),Rail);
	};
	if (!bBuriedTail) Buffer(StartX+62,1);
	// On the short final siding the heel of the stop sits right against the wall.
	if (!bOpenThroughTrack && !bTunnel) Buffer(EndX-20,-1);
	if (!bOpenThroughTrack && bTunnel)
	{
		// A covered mine entrance extends into the rock. From above the first frame,
		// a second frame and the dark back wall give the track a visible destination.
		const FLinearColor Soot(.012f,.014f,.016f), Oak(.18f,.12f,.076f);
		const float Mouth = TunnelMouthX;
		const float PostY = EndX-Mouth>200.f ? 208.f : 144.f;
		if (bBuriedTail)
		{
			// An open-sided station canopy continues the covered bore over the rail.
			// The platform edge stays clear for the men waiting on the south side.
			const float Lead=800.f;
			for (float X=Mouth-Lead; X<Mouth; X+=200.f)
			{
				Wood.AddBox(FVector(X,-PostY,220),FVector(9,10,220),Oak);
				Cover[ETWSurf::Gun].AddBox(FVector(X,-34,443),FVector(6,PostY-7,5),Rail);
				Steel.AddPrism(FVector(X,-PostY,350),FVector(X,-63,441),5,5,6,Rail);
			}
			CoverWood.AddBox(FVector(Mouth-Lead*.5f,-33,452),FVector(Lead*.5f,PostY-5,4),Oak*.78f);
			Cover[ETWSurf::Rust].AddBox(FVector(Mouth-Lead*.5f,PostY-37,447),FVector(Lead*.5f,3,7),Rail);
		}
		for (float X=Mouth; X<EndX; X+=104.f)
		{
			for (float Y : {-PostY,PostY})
			{
				auto& PostWood=Y>0 ? CoverWood : Wood;
				PostWood.AddBox(FVector(X,Y,226),FVector(12,13,226),Oak);
				PostWood.AddPrism(FVector(X,Y,350),FVector(X,.68f*Y,438),9,9,6,Oak);
				(Y>0 ? Cover[ETWSurf::Rust] : Iron).AddBox(FVector(X,Y,34),FVector(14,15,28),Rail);
			}
			CoverWood.AddBox(FVector(X,0,451),FVector(16,PostY+20,14),Oak);
		}
		const float Length = (EndX-Mouth)*.5f;
		for (float Y : {-(PostY+8),PostY+8})
			(Y>0 ? CoverWood : Wood).AddBox(FVector((Mouth+EndX)*.5f,Y,225),FVector(Length,5,225),Oak*.66f);
		CoverWood.AddBox(FVector((Mouth+EndX)*.5f,0,460),FVector(Length+3,PostY+19,6),Oak*.75f);
		Surfaces[ETWSurf::Plain].AddBox(FVector(EndX-7,0,219),FVector(4,PostY,219),Soot);
	}
	Surfaces.ApplyTo(Mesh);
	Cover.ApplyTo(TunnelCover);
}

void TWTrain::BuildPlatformDoor(UProceduralMeshComponent* Mesh, bool bRollerTrack)
{
	FTWSurfMesh Panels(150.f);
	auto& Plate = Panels[ETWSurf::Rust];
	auto& Fittings = Panels[ETWSurf::Gun];
	const FLinearColor Armor(.088f,.094f,.09f), Edge(.13f,.145f,.14f);
	Plate.AddBox(FVector::ZeroVector,FVector(52,2.2f,80),Armor);
	Plate.AddBox(FVector(0,2.5f,28),FVector(51,1.3f,4),FLinearColor(.16f,.035f,.24f));
	Fittings.AddBox(FVector(0,4,45),FVector(16,2,4),Edge);
	Panels[ETWSurf::Plain].AddBox(FVector(0,6.1f,45),FVector(13,.3f,1.6f),FLinearColor(.01f,.01f,.012f));
	for (float X : {-45.f,45.f})
	{
		if (bRollerTrack)
		{
			Fittings.AddBox(FVector(X,-.5f,84),FVector(2,1.8f,6.5f),Edge);
			Fittings.AddPrism(FVector(X,-4,91),FVector(X,1,91),3.7f,3.7f,10,Edge);
		}
		Plate.AddBox(FVector(X,3,0),FVector(1.7f,1,77),Edge);
		for (float Z : {-69.f,-27.f,17.f,65.f})
			Fittings.AddPrism(FVector(X,4,Z),FVector(X,5.5f,Z),2.3f,1.8f,7,Edge);
	}
	Fittings.AddBox(FVector(-34,6,-6),FVector(1.9f,2.2f,11),FLinearColor(.32f,.22f,.085f));
	Panels.ApplyTo(Mesh);
}
