#include "MJRockBake.h"
#include "MJGameMode.h"
#include "MJCore.h"
#include "LandscapeProxy.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

// Names in this namespace stay unique under the unity build (one blob, many cpp files).
namespace MJRockBake_NS
{
	constexpr float MarsGCm = 371.f;          // 3.71 m/s^2
	constexpr float DropCm = 400.f;           // a few metres above the sand
	constexpr float AxisJitter = 0.25f;       // ±25% on each axis
	constexpr int32 ClusterTarget = 240;
	constexpr int32 IsolatedTarget = 200;
	constexpr int32 HeapTarget = 14;
	constexpr int32 GravelTarget = 4200;
	constexpr int32 BatchMax = 200;
	constexpr float FallMinSec = 1.8f;        // do not freeze them while they are still in the air
	constexpr float RestHoldSec = 0.45f;
	constexpr float SettleCapSec = 6.0f;
	constexpr float RestLinCm = 14.f;
	constexpr float RestAngDeg = 18.f;
	constexpr float RoadHalfM = 8.f;
	constexpr float ClearExtraM = 4.f;    // rock body past the tested centre, so a rested rock does not sit on a road or a pad
	constexpr float ParcelMarginM = 3.f;
	constexpr float RobotClearM = 8.f;
	constexpr float ShotNearX = 90.f;         // metres, just off the memorial, for the capture
	constexpr float ShotNearY = -240.f;

	enum class ERkKind : uint8 { Big, Medium, Small, Chip, Gravel };

	struct FRkMesh
	{
		FString Name;
		UStaticMesh* Mesh = nullptr;
		FBox Box = FBox(ForceInit);
	};

	struct FRkRock
	{
		int32 MeshId = 0;
		FTransform Xf = FTransform::Identity;
		FVector Push = FVector::ZeroVector;
		ERkKind Kind = ERkKind::Small;
		int32 Group = 0;
		float OwnBury = 0.f;
		bool bAnchor = false;
		bool bHeap = false;
		float Tint = 0.f;
		float Dust = 0.5f;
		float Warm = 0.f;
		float SpawnX = 0.f;
		float SpawnY = 0.f;
	};

	struct FRkDisk { float X = 0.f; float Y = 0.f; float R = 0.f; };
	struct FRkRect { float X = 0.f; float Y = 0.f; float Yaw = 0.f; float HalfN = 0.f; float HalfE = 0.f; };
	struct FRkSeg { float X0 = 0.f; float Y0 = 0.f; float X1 = 0.f; float Y1 = 0.f; float R = 0.f; };

	struct FRkClear
	{
		TArray<FRkDisk> Disks;
		TArray<FRkRect> Rects;
		TArray<FRkSeg> Segs;
		float OuterM = 465.f;
	};

	const TCHAR* RkKindName(ERkKind Kind)
	{
		switch (Kind)
		{
		case ERkKind::Big: return TEXT("big");
		case ERkKind::Medium: return TEXT("medium");
		case ERkKind::Chip: return TEXT("chip");
		case ERkKind::Gravel: return TEXT("gravel");
		default: return TEXT("small");
		}
	}

	uint32 RkHash(int32 X, int32 Y, int32 Seed)
	{
		uint32 H = (uint32)Seed * 747796405u ^ (uint32)X * 1664525u ^ (uint32)Y * 1013904223u;
		H ^= H >> 16;
		H *= 2246822519u;
		H ^= H >> 13;
		return H;
	}

	float RkNoise(float X, float Y, int32 Seed)
	{
		const int32 X0 = FMath::FloorToInt(X);
		const int32 Y0 = FMath::FloorToInt(Y);
		const float Tx = X - (float)X0;
		const float Ty = Y - (float)Y0;
		const float Sx = Tx * Tx * (3.f - 2.f * Tx);
		const float Sy = Ty * Ty * (3.f - 2.f * Ty);
		auto Hash01 = [&](int32 Cx, int32 Cy)
		{
			return (float)(RkHash(Cx, Cy, Seed) & 65535u) / 65535.f;
		};
		const float A = FMath::Lerp(Hash01(X0, Y0), Hash01(X0 + 1, Y0), Sx);
		const float B = FMath::Lerp(Hash01(X0, Y0 + 1), Hash01(X0 + 1, Y0 + 1), Sx);
		return FMath::Lerp(A, B, Sy);
	}

	float RkFbm(float Xm, float Ym, int32 Seed, float WaveM)
	{
		const float S = 1.f / FMath::Max(WaveM, 1.f);
		const float A = RkNoise(Xm * S, Ym * S, Seed);
		const float B = RkNoise(Xm * S * 2.1f, Ym * S * 2.1f, Seed + 17);
		return FMath::Clamp((A + 0.5f * B) / 1.5f, 0.f, 1.f);
	}

	void RkZoneTint(float Xm, float Ym, int32 Seed, float& Tint, float& Dust, float& Warm)
	{
		// Wavelengths sit inside the 50–150 m band the brief asks for.
		const float Broad = RkFbm(Xm, Ym, Seed + 91, 110.f);
		const float Fine = RkFbm(Xm, Ym, Seed + 44, 55.f);
		const float Mix = FMath::Clamp(Broad * 0.7f + Fine * 0.3f, 0.f, 1.f);
		Tint = (Mix - 0.5f) * 0.16f;
		Warm = (RkFbm(Xm, Ym, Seed + 200, 140.f) - 0.5f) * 2.f;
		Dust = FMath::Clamp(0.28f + 0.6f * RkFbm(Xm, Ym, Seed + 7, 70.f), 0.12f, 0.92f);
	}

	float RkLowestZ(const FRkMesh& Mesh, const FTransform& Xf)
	{
		const FVector Lo = Mesh.Box.Min;
		const FVector Hi = Mesh.Box.Max;
		float Lowest = TNumericLimits<float>::Max();
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			const FVector At(Corner & 1 ? Hi.X : Lo.X, Corner & 2 ? Hi.Y : Lo.Y, Corner & 4 ? Hi.Z : Lo.Z);
			Lowest = FMath::Min(Lowest, Xf.TransformPosition(At).Z);
		}
		return Lowest;
	}

	FTransform RkSeat(const FRkMesh& Mesh, const FRotator& Rot, const FVector& Scale, float Xcm, float Ycm, float BottomZ)
	{
		FTransform Xf(Rot, FVector(Xcm, Ycm, 0.f), Scale);
		const float Lowest = RkLowestZ(Mesh, Xf);
		FVector Loc = Xf.GetLocation();
		Loc.Z += BottomZ - Lowest;
		Xf.SetLocation(Loc);
		return Xf;
	}

	float RkRadiusCm(const FRkMesh& Mesh, const FVector& Scale)
	{
		const FVector Ext = Mesh.Box.GetExtent();
		return FMath::Max(Ext.X * FMath::Abs(Scale.X), Ext.Y * FMath::Abs(Scale.Y));
	}

	float RkHeightCm(const FRkMesh& Mesh, const FVector& Scale)
	{
		return Mesh.Box.GetSize().Z * FMath::Abs(Scale.Z);
	}

	bool RkGround(ALandscapeProxy* Ground, float Xcm, float Ycm, float& OutZ, FVector* OutNormal)
	{
		if (!Ground)
		{
			return false;
		}
		FHitResult GroundHit;
		FCollisionQueryParams Params(TEXT("RkGround"), true);
		if (!Ground->ActorLineTraceSingle(GroundHit, FVector(Xcm, Ycm, 40000.f), FVector(Xcm, Ycm, -40000.f), ECC_WorldStatic, Params))
		{
			return false;
		}
		OutZ = GroundHit.ImpactPoint.Z;
		if (OutNormal)
		{
			*OutNormal = GroundHit.ImpactNormal;
		}
		return true;
	}

	bool RkInRect(const FRkRect& Rect, float X, float Y)
	{
		const float Rad = FMath::DegreesToRadians(Rect.Yaw);
		const float Fx = FMath::Cos(Rad);
		const float Fy = FMath::Sin(Rad);
		const float Dx = X - Rect.X;
		const float Dy = Y - Rect.Y;
		const float Along = Dx * Fx + Dy * Fy;
		const float Across = -Dx * Fy + Dy * Fx;
		return FMath::Abs(Along) <= Rect.HalfN && FMath::Abs(Across) <= Rect.HalfE;
	}

	float RkSegDist(float X, float Y, const FRkSeg& Seg)
	{
		const float Abx = Seg.X1 - Seg.X0;
		const float Aby = Seg.Y1 - Seg.Y0;
		const float Len2 = Abx * Abx + Aby * Aby;
		float T = 0.f;
		if (Len2 > 0.01f)
		{
			T = FMath::Clamp(((X - Seg.X0) * Abx + (Y - Seg.Y0) * Aby) / Len2, 0.f, 1.f);
		}
		const float Px = Seg.X0 + Abx * T;
		const float Py = Seg.Y0 + Aby * T;
		return FMath::Sqrt((X - Px) * (X - Px) + (Y - Py) * (Y - Py));
	}

	bool RkBlocked(const FRkClear& Clear, float X, float Y)
	{
		if (X * X + Y * Y > Clear.OuterM * Clear.OuterM)
		{
			return true;
		}
		for (const FRkDisk& Disk : Clear.Disks)
		{
			const float Dx = X - Disk.X;
			const float Dy = Y - Disk.Y;
			const float Lim = Disk.R + ClearExtraM;
			if (Dx * Dx + Dy * Dy < Lim * Lim)
			{
				return true;
			}
		}
		for (const FRkRect& Rect : Clear.Rects)
		{
			FRkRect Grown = Rect;
			Grown.HalfN += ClearExtraM;
			Grown.HalfE += ClearExtraM;
			if (RkInRect(Grown, X, Y))
			{
				return true;
			}
		}
		for (const FRkSeg& Seg : Clear.Segs)
		{
			if (RkSegDist(X, Y, Seg) < Seg.R + ClearExtraM)
			{
				return true;
			}
		}
		return false;
	}

	bool RkFar(const TArray<FVector2D>& Centers, float X, float Y, float MinM)
	{
		const float Lim = MinM * MinM;
		for (const FVector2D& P : Centers)
		{
			const float Dx = P.X - X;
			const float Dy = P.Y - Y;
			if (Dx * Dx + Dy * Dy < Lim)
			{
				return false;
			}
		}
		return true;
	}

	void RkAddNames(TArray<FString>& Names)
	{
		static const TCHAR* Whole[] = {
			TEXT("SM_Rock_A"), TEXT("SM_Rock_B"), TEXT("SM_Rock_C"),
			TEXT("SM_Rock_Block"), TEXT("SM_Rock_Boulder"), TEXT("SM_Rock_Layered"),
			TEXT("SM_Rock_Slab"), TEXT("SM_Rock_Pebble"), TEXT("SM_Rock_Shard"), TEXT("SM_Rock_Ventifact"),
		};
		for (const TCHAR* One : Whole)
		{
			Names.Add(One);
		}
		static const TCHAR* Bases[] = { TEXT("A"), TEXT("B"), TEXT("C"), TEXT("Block"), TEXT("Boulder"), TEXT("Layered"), TEXT("Slab") };
		for (const TCHAR* Base : Bases)
		{
			for (int32 Piece = 1; Piece <= 3; ++Piece)
			{
				const TCHAR* N = Piece == 1 ? TEXT("01") : (Piece == 2 ? TEXT("02") : TEXT("03"));
				Names.Add(FString::Printf(TEXT("SM_Rock_%s_Broken_%s"), Base, N));
			}
			const int32 Chips = (FCString::Strcmp(Base, TEXT("C")) == 0 || FCString::Strcmp(Base, TEXT("Boulder")) == 0) ? 3 : 2;
			for (int32 Piece = 1; Piece <= Chips; ++Piece)
			{
				const TCHAR* N = Piece == 1 ? TEXT("01") : (Piece == 2 ? TEXT("02") : TEXT("03"));
				Names.Add(FString::Printf(TEXT("SM_Rock_%s_Chip_%s"), Base, N));
			}
		}
	}

	void RkLoadMeshes(TArray<FRkMesh>& Meshes, TArray<int32>& BigIds, TArray<int32>& MedIds, TArray<int32>& SmallIds, TArray<int32>& ChipIds, TArray<int32>& GravelIds, FString& MatParams)
	{
		TArray<FString> Names;
		RkAddNames(Names);
		for (const FString& Name : Names)
		{
			UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("/Game/Site/Meshes/%s.%s"), *Name, *Name), nullptr, LOAD_NoWarn);
			if (!Mesh)
			{
				UE_LOG(LogMJ, Warning, TEXT("RockBake: missing mesh %s"), *Name);
				continue;
			}
			FRkMesh Item;
			Item.Name = Name;
			Item.Mesh = Mesh;
			Item.Box = Mesh->GetBounds().GetBox();
			const int32 Id = Meshes.Add(Item);
			const bool bBroken = Name.Contains(TEXT("_Broken_")) || Name.Contains(TEXT("_Chip_"));
			if (bBroken)
			{
				ChipIds.Add(Id);
			}
			else if (Name == TEXT("SM_Rock_C") || Name == TEXT("SM_Rock_Boulder"))
			{
				BigIds.Add(Id);
				MedIds.Add(Id);
			}
			else if (Name == TEXT("SM_Rock_Block") || Name == TEXT("SM_Rock_Layered") || Name == TEXT("SM_Rock_Slab"))
			{
				BigIds.Add(Id);
				MedIds.Add(Id);
			}
			else if (Name == TEXT("SM_Rock_Pebble") || Name == TEXT("SM_Rock_Shard"))
			{
				SmallIds.Add(Id);
				GravelIds.Add(Id);
			}
			else if (Name == TEXT("SM_Rock_A"))
			{
				MedIds.Add(Id);
				SmallIds.Add(Id);
				GravelIds.Add(Id);
			}
			else
			{
				MedIds.Add(Id);
			}
			if (MatParams.IsEmpty())
			{
				if (UMaterialInterface* Mat = Mesh->GetMaterial(0))
				{
					TArray<FMaterialParameterInfo> Infos;
					TArray<FGuid> Ids;
					Mat->GetAllVectorParameterInfo(Infos, Ids);
					for (const FMaterialParameterInfo& Info : Infos)
					{
						MatParams += Info.Name.ToString() + TEXT(" ");
					}
				}
			}
		}
		UE_LOG(LogMJ, Log, TEXT("RockBake: meshes %d (big-pool %d, med %d, small %d, chip %d)"), Meshes.Num(), BigIds.Num(), MedIds.Num(), SmallIds.Num(), ChipIds.Num());
		if (!MatParams.IsEmpty())
		{
			UE_LOG(LogMJ, Log, TEXT("RockBake: vector params on first rock material: %s"), *MatParams);
		}
	}

	bool RkLoadClear(const TSharedPtr<FJsonObject>& Site, FRkClear& Clear, int32& Seed)
	{
		Seed = 11;
		Clear.OuterM = 465.f;
		float ClearM = 13.f;
		float PadEx = 130.f;
		const TSharedPtr<FJsonObject>* Rocks = nullptr;
		if (Site->TryGetObjectField(TEXT("rocks"), Rocks) && Rocks && (*Rocks).IsValid())
		{
			double Number = 0.0;
			if ((*Rocks)->TryGetNumberField(TEXT("seed"), Number)) Seed = (int32)Number;
			if ((*Rocks)->TryGetNumberField(TEXT("outer"), Number)) Clear.OuterM = (float)Number;
			if ((*Rocks)->TryGetNumberField(TEXT("clear"), Number)) ClearM = (float)Number;
		}
		const TSharedPtr<FJsonObject>* City = nullptr;
		if (Site->TryGetObjectField(TEXT("cityPlan"), City) && City && (*City).IsValid())
		{
			const TSharedPtr<FJsonObject>* Safety = nullptr;
			double Number = 0.0;
			if ((*City)->TryGetObjectField(TEXT("safety"), Safety) && Safety && (*Safety)->TryGetNumberField(TEXT("padExclusionM"), Number))
			{
				PadEx = (float)Number;
			}
			const TArray<TSharedPtr<FJsonValue>>* Parcels = nullptr;
			if ((*City)->TryGetArrayField(TEXT("parcels"), Parcels))
			{
				for (const TSharedPtr<FJsonValue>& Value : *Parcels)
				{
					const TSharedPtr<FJsonObject> P = Value.IsValid() ? Value->AsObject() : nullptr;
					if (!P.IsValid()) continue;
					double X = 0, Y = 0, W = 0, H = 0, Yaw = 0, Tier = 9;
					P->TryGetNumberField(TEXT("x"), X);
					P->TryGetNumberField(TEXT("y"), Y);
					P->TryGetNumberField(TEXT("w"), W);
					P->TryGetNumberField(TEXT("h"), H);
					P->TryGetNumberField(TEXT("yaw"), Yaw);
					P->TryGetNumberField(TEXT("tier"), Tier);
					bool bUnder = false;
					P->TryGetBoolField(TEXT("underground"), bUnder);
					FString Type, Shape;
					P->TryGetStringField(TEXT("type"), Type);
					P->TryGetStringField(TEXT("shape"), Shape);
					if (Type == TEXT("pad"))
					{
						Clear.Disks.Add({ (float)X, (float)Y, PadEx });
						continue;
					}
					if (Type == TEXT("drill") || Type == TEXT("ice_station"))
					{
						Clear.Disks.Add({ (float)X, (float)Y, (float)FMath::Max(W, H) * 0.5f + ClearM });
					}
					if (bUnder || Tier > 1.0) continue;
					const float HalfE = (float)W * 0.5f + ParcelMarginM;
					const float HalfN = (float)H * 0.5f + ParcelMarginM;
					if (Shape == TEXT("rect"))
					{
						Clear.Rects.Add({ (float)X, (float)Y, (float)Yaw, HalfN, HalfE });
					}
					else
					{
						Clear.Disks.Add({ (float)X, (float)Y, FMath::Max(HalfE, HalfN) });
					}
				}
			}
			const TArray<TSharedPtr<FJsonValue>>* Lines = nullptr;
			if ((*City)->TryGetArrayField(TEXT("lines"), Lines))
			{
				for (const TSharedPtr<FJsonValue>& Value : *Lines)
				{
					const TSharedPtr<FJsonObject> Line = Value.IsValid() ? Value->AsObject() : nullptr;
					if (!Line.IsValid()) continue;
					FString Kind;
					if (!Line->TryGetStringField(TEXT("kind"), Kind) || Kind != TEXT("road")) continue;
					const TArray<TSharedPtr<FJsonValue>>* Points = nullptr;
					if (!Line->TryGetArrayField(TEXT("points"), Points) || Points->Num() < 2) continue;
					auto At = [&](int32 Which, float& Ox, float& Oy)
					{
						const TArray<TSharedPtr<FJsonValue>>& Pair = (*Points)[Which]->AsArray();
						Ox = Pair.Num() > 0 ? (float)Pair[0]->AsNumber() : 0.f;
						Oy = Pair.Num() > 1 ? (float)Pair[1]->AsNumber() : 0.f;
					};
					for (int32 Step = 1; Step < Points->Num(); ++Step)
					{
						if ((*Points)[Step - 1]->Type != EJson::Array || (*Points)[Step]->Type != EJson::Array) continue;
						float X0, Y0, X1, Y1;
						At(Step - 1, X0, Y0);
						At(Step, X1, Y1);
						Clear.Segs.Add({ X0, Y0, X1, Y1, RoadHalfM });
					}
				}
			}
		}
		const TArray<TSharedPtr<FJsonValue>>* Things = nullptr;
		if (Site->TryGetArrayField(TEXT("things"), Things))
		{
			for (const TSharedPtr<FJsonValue>& Value : *Things)
			{
				const TSharedPtr<FJsonObject> Obj = Value.IsValid() ? Value->AsObject() : nullptr;
				if (!Obj.IsValid()) continue;
				FString Parent;
				if (Obj->TryGetStringField(TEXT("parent"), Parent) && !Parent.IsEmpty()) continue;
				double X = 0, Y = 0;
				if (!Obj->TryGetNumberField(TEXT("x"), X) || !Obj->TryGetNumberField(TEXT("y"), Y)) continue;
				Clear.Disks.Add({ (float)X, (float)Y, ClearM });
			}
		}
		const TArray<TSharedPtr<FJsonValue>>* Robots = nullptr;
		if (Site->TryGetArrayField(TEXT("robots"), Robots))
		{
			for (const TSharedPtr<FJsonValue>& Value : *Robots)
			{
				const TSharedPtr<FJsonObject> Obj = Value.IsValid() ? Value->AsObject() : nullptr;
				if (!Obj.IsValid()) continue;
				double X = 0, Y = 0;
				Obj->TryGetNumberField(TEXT("x"), X);
				Obj->TryGetNumberField(TEXT("y"), Y);
				Clear.Disks.Add({ (float)X, (float)Y, RobotClearM });
			}
		}
		UE_LOG(LogMJ, Log, TEXT("RockBake: clear disks %d, rects %d, road segments %d, outer %.0f m, seed %d"), Clear.Disks.Num(), Clear.Rects.Num(), Clear.Segs.Num(), Clear.OuterM, Seed);
		return true;
	}

	int32 RkPick(const TArray<int32>& Pool, int32& Cursor, FRandomStream& Stream)
	{
		if (Pool.Num() == 0) return INDEX_NONE;
		const int32 Step = Cursor++;
		if ((Step % 3) != 2)
		{
			return Pool[Step % Pool.Num()];
		}
		return Pool[Stream.RandRange(0, Pool.Num() - 1)];
	}

	float RkUniform(const FString& MeshName, ERkKind Kind, FRandomStream& Stream)
	{
		if (Kind == ERkKind::Big)
		{
			if (MeshName == TEXT("SM_Rock_C") || MeshName == TEXT("SM_Rock_Boulder")) return Stream.FRandRange(1.15f, 1.7f);
			if (MeshName == TEXT("SM_Rock_Block")) return Stream.FRandRange(1.45f, 2.05f);
			return Stream.FRandRange(1.2f, 1.75f);
		}
		if (Kind == ERkKind::Medium) return Stream.FRandRange(0.82f, 1.28f);
		if (Kind == ERkKind::Chip) return Stream.FRandRange(0.6f, 1.05f);
		if (Kind == ERkKind::Gravel) return Stream.FRandRange(0.05f, 0.20f);
		if (MeshName == TEXT("SM_Rock_A")) return Stream.FRandRange(0.34f, 0.62f);
		if (MeshName == TEXT("SM_Rock_Pebble")) return Stream.FRandRange(0.8f, 1.4f);
		return Stream.FRandRange(0.55f, 1.05f);
	}

	FVector RkAxis(FRandomStream& Stream, float Uniform)
	{
		return FVector(
			Uniform * Stream.FRandRange(1.f - AxisJitter, 1.f + AxisJitter),
			Uniform * Stream.FRandRange(1.f - AxisJitter, 1.f + AxisJitter),
			Uniform * Stream.FRandRange(1.f - AxisJitter, 1.f + AxisJitter));
	}

	FRotator RkRot(ERkKind Kind, FRandomStream& Stream)
	{
		if (Kind == ERkKind::Big)
		{
			return FRotator(Stream.FRandRange(-28.f, 28.f), Stream.FRandRange(0.f, 360.f), Stream.FRandRange(-28.f, 28.f));
		}
		if (Kind == ERkKind::Medium)
		{
			return FRotator(Stream.FRandRange(-40.f, 40.f), Stream.FRandRange(0.f, 360.f), Stream.FRandRange(-40.f, 40.f));
		}
		return FRotator(Stream.FRandRange(-180.f, 180.f), Stream.FRandRange(0.f, 360.f), Stream.FRandRange(-180.f, 180.f));
	}

	float RkBury(ERkKind Kind, FRandomStream& Stream)
	{
		switch (Kind)
		{
		case ERkKind::Big: return Stream.FRandRange(0.18f, 0.50f);
		case ERkKind::Medium: return Stream.FRandRange(0.05f, 0.22f);
		case ERkKind::Chip: return Stream.FRandRange(0.f, 0.10f);
		case ERkKind::Gravel: return Stream.FRandRange(0.15f, 0.45f);
		default: return Stream.FRandRange(0.f, 0.12f);
		}
	}

	bool RkAddRock(TArray<FRkRock>& Rocks, const TArray<FRkMesh>& Meshes, ALandscapeProxy* Ground, int32 Seed, FRandomStream& Stream,
		int32 MeshId, ERkKind Kind, int32 Group, float Xcm, float Ycm, float BottomLift, const FVector& Push, bool bAnchor, bool bHeap, const FRkClear& Clear)
	{
		if (!Meshes.IsValidIndex(MeshId) || !Meshes[MeshId].Mesh) return false;
		if (RkBlocked(Clear, Xcm * 0.01f, Ycm * 0.01f)) return false;
		float Gz = 0.f;
		if (!RkGround(Ground, Xcm, Ycm, Gz, nullptr)) return false;
		const FRkMesh& Mesh = Meshes[MeshId];
		const FVector Scale = RkAxis(Stream, RkUniform(Mesh.Name, Kind, Stream));
		FRkRock Rock;
		Rock.MeshId = MeshId;
		Rock.Kind = Kind;
		Rock.Group = Group;
		Rock.OwnBury = RkBury(Kind, Stream);
		Rock.bAnchor = bAnchor;
		Rock.bHeap = bHeap;
		Rock.Push = Push;
		Rock.SpawnX = Xcm;
		Rock.SpawnY = Ycm;
		Rock.Xf = RkSeat(Mesh, RkRot(Kind, Stream), Scale, Xcm, Ycm, Gz + DropCm + BottomLift);
		RkZoneTint(Xcm * 0.01f, Ycm * 0.01f, Seed, Rock.Tint, Rock.Dust, Rock.Warm);
		Rocks.Add(Rock);
		return true;
	}

	FName RkTintParam(UMaterialInterface* Mat)
	{
		if (!Mat) return NAME_None;
		TArray<FMaterialParameterInfo> Infos;
		TArray<FGuid> Ids;
		Mat->GetAllVectorParameterInfo(Infos, Ids);
		for (const FMaterialParameterInfo& Info : Infos)
		{
			const FString N = Info.Name.ToString();
			if (N.Equals(TEXT("Tint"), ESearchCase::IgnoreCase) || N.Equals(TEXT("Color"), ESearchCase::IgnoreCase)
				|| N.Equals(TEXT("BaseColor"), ESearchCase::IgnoreCase) || N.Equals(TEXT("Albedo"), ESearchCase::IgnoreCase)
				|| N.Equals(TEXT("RockColor"), ESearchCase::IgnoreCase))
			{
				return Info.Name;
			}
		}
		return NAME_None;
	}
}

struct FMJRockBakeJob
{
	enum class EPhase : uint8 { Wait, Sim, Shot, Done };

	void Tick(AMJRockBake& Actor, float Dt);
	bool Begin(AMJRockBake& Actor);
	void BuildLayout(ALandscapeProxy* Ground);
	void OpenBatch(AMJRockBake& Actor);
	void CloseBatch();
	void Wrap(AMJRockBake& Actor);
	void Shoot(AMJRockBake& Actor);
	void Fail(AMJRockBake& Actor, const FString& Why);
	void WriteStatus(const FString& Line) const;

	EPhase Phase = EPhase::Wait;
	float Age = 0.f;
	float BatchAge = 0.f;
	float RestAge = 0.f;
	int32 SimFrom = 0;
	int32 SimTo = 0;
	int32 Batches = 0;
	int32 Seed = 11;
	int32 Clusters = 0;
	int32 Heaps = 0;
	int32 Isolated = 0;
	int32 Reseats = 0;
	int32 AwakeAtFreeze = 0;
	int32 ShotGroup = 0;
	float ShotBest = TNumericLimits<float>::Max();
	bool bShotAt = false;
	FVector ShotAt = FVector::ZeroVector;
	FString Reason;
	FString MatParams;
	FString TintParam;
	float OuterM = 465.f;
	bool bOldGravity = false;
	float OldGravityZ = -980.f;
	float OldDilation = 1.f;
	ALandscapeProxy* Ground = nullptr;
	AActor* OldField = nullptr;
	UPhysicalMaterial* Phys = nullptr;
	MJRockBake_NS::FRkClear Clear;
	TArray<MJRockBake_NS::FRkMesh> Meshes;
	TArray<int32> BigIds, MedIds, SmallIds, ChipIds, GravelIds;
	TArray<MJRockBake_NS::FRkRock> Rocks;
	TArray<MJRockBake_NS::FRkRock> Gravel;
	TArray<UStaticMeshComponent*> Bodies;
	FRandomStream Stream;
};

void FMJRockBakeJob::WriteStatus(const FString& Line) const
{
	const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("../Validation/2026-11-15"));
	IFileManager::Get().MakeDirectory(*Dir, true);
	FFileHelper::SaveStringToFile(Line, *(Dir / TEXT("rocks_counts.txt")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	UE_LOG(LogMJ, Log, TEXT("RockBake: %s"), *Line);
}

void FMJRockBakeJob::Fail(AMJRockBake& Actor, const FString& Why)
{
	Reason = Why;
	WriteStatus(FString::Printf(TEXT("RED %s\n"), *Why));
	Phase = EPhase::Done;
	if (Actor.GetWorld() && Actor.GetWorld()->WorldType != EWorldType::PIE)
	{
		FPlatformMisc::RequestExit(false);
	}
}

bool FMJRockBakeJob::Begin(AMJRockBake& Actor)
{
	UWorld* World = Actor.GetWorld();
	if (!World) return false;
	for (TActorIterator<ALandscapeProxy> It(World); It; ++It)
	{
		Ground = *It;
		break;
	}
	if (!Ground)
	{
		if (Age > 3.f) Fail(Actor, TEXT("no landscape"));
		return false;
	}
	if (AMJGameMode* Mode = World->GetAuthGameMode<AMJGameMode>())
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (Mode->IsRock(*It))
			{
				OldField = *It;
				OldField->SetActorEnableCollision(false);
				OldField->SetActorHiddenInGame(true);
				break;
			}
		}
	}
	const TSharedPtr<FJsonObject> Site = MJ::ReadJsonFile(MJ::DataDir() / TEXT("Site.json"));
	if (!Site.IsValid())
	{
		Fail(Actor, TEXT("Site.json missing"));
		return false;
	}
	MJRockBake_NS::RkLoadClear(Site, Clear, Seed);
	OuterM = Clear.OuterM;
	MJRockBake_NS::RkLoadMeshes(Meshes, BigIds, MedIds, SmallIds, ChipIds, GravelIds, MatParams);
	if (BigIds.Num() == 0 || MedIds.Num() == 0)
	{
		Fail(Actor, TEXT("rock meshes failed to load"));
		return false;
	}
	if (AWorldSettings* Settings = World->GetWorldSettings())
	{
		bOldGravity = Settings->bGlobalGravitySet;
		OldGravityZ = Settings->GlobalGravityZ;
		OldDilation = Settings->TimeDilation;
		Settings->bGlobalGravitySet = true;
		Settings->GlobalGravityZ = -MJRockBake_NS::MarsGCm;
		Settings->TimeDilation = 2.f;
		UE_LOG(LogMJ, Log, TEXT("RockBake: gravity Z now %.1f (Mars)"), World->GetGravityZ());
	}
	Phys = NewObject<UPhysicalMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	Phys->Friction = 0.95f;
	Phys->StaticFriction = 0.95f;
	Phys->Restitution = 0.02f;
	Phys->SleepLinearVelocityThreshold = 12.f;
	Phys->SleepAngularVelocityThreshold = 8.f;
	Stream.Initialize(Seed);
	BuildLayout(Ground);
	if (Rocks.Num() == 0)
	{
		Fail(Actor, TEXT("layout placed nothing"));
		return false;
	}
	UE_LOG(LogMJ, Log, TEXT("RockBake: layout %d rocks, %d clusters, %d isolated, %d heaps"), Rocks.Num(), Clusters, Isolated, Heaps);
	OpenBatch(Actor);
	Phase = EPhase::Sim;
	return true;
}

void FMJRockBakeJob::BuildLayout(ALandscapeProxy* Land)
{
	using namespace MJRockBake_NS;
	TArray<FVector2D> Centers;
	int32 BigCursor = 0, MedCursor = 0, SmallCursor = 0, ChipCursor = 0;
	auto PlaceCluster = [&](float Xm, float Ym, int32 Group)
	{
		float Gz = 0.f;
		FVector Normal = FVector::UpVector;
		if (!RkGround(Land, Xm * 100.f, Ym * 100.f, Gz, &Normal)) return false;
		const int32 BigId = RkPick(BigIds, BigCursor, Stream);
		if (BigId == INDEX_NONE) return false;
		const int32 Before = Rocks.Num();
		if (!RkAddRock(Rocks, Meshes, Land, Seed, Stream, BigId, ERkKind::Big, Group, Xm * 100.f, Ym * 100.f, 0.f, FVector::ZeroVector, true, false, Clear))
		{
			return false;
		}
		const float Here = FVector2D::DistSquared(FVector2D(Xm, Ym), FVector2D(ShotNearX, ShotNearY));
		if (Here < ShotBest)
		{
			ShotBest = Here;
			ShotGroup = Group;
		}
		const FVector BigScale = Rocks.Last().Xf.GetScale3D();
		const float BigR = RkRadiusCm(Meshes[BigId], BigScale);
		FVector2D Down(-Normal.X, -Normal.Y);
		if (Down.SizeSquared() < 0.0004f)
		{
			const float Ang = Stream.FRandRange(0.f, 2.f * PI);
			Down = FVector2D(FMath::Cos(Ang), FMath::Sin(Ang));
		}
		else
		{
			Down = Down.GetSafeNormal();
		}
		const float DownAng = FMath::Atan2(Down.Y, Down.X);
		const int32 MedN = Stream.RandRange(2, 4);
		TArray<float> MedAngs;
		for (int32 n = 0; n < MedN; ++n)
		{
			float Ang = Stream.FRandRange(0.f, 2.f * PI);
			for (int32 Try = 0; Try < 6; ++Try)
			{
				bool bClose = false;
				for (float Other : MedAngs)
				{
					float D = FMath::Abs(FMath::FindDeltaAngleRadians(Ang, Other));
					if (D < 0.55f) { bClose = true; break; }
				}
				if (!bClose) break;
				Ang = Stream.FRandRange(0.f, 2.f * PI);
			}
			MedAngs.Add(Ang);
			const int32 Mid = RkPick(MedIds, MedCursor, Stream);
			if (Mid == INDEX_NONE) continue;
			const FVector Scale = RkAxis(Stream, RkUniform(Meshes[Mid].Name, ERkKind::Medium, Stream));
			const float MedR = RkRadiusCm(Meshes[Mid], Scale);
			const float Dist = BigR + MedR * Stream.FRandRange(0.90f, 1.02f);
			const float Xcm = Xm * 100.f + FMath::Cos(Ang) * Dist;
			const float Ycm = Ym * 100.f + FMath::Sin(Ang) * Dist;
			const FVector Push(-FMath::Cos(Ang) * 40.f, -FMath::Sin(Ang) * 40.f, 0.f);
			// Scale was rolled for the radius; RkAddRock rolls scale again. That is extra variety, the gap stays in the same band.
			RkAddRock(Rocks, Meshes, Land, Seed, Stream, Mid, ERkKind::Medium, Group, Xcm, Ycm, -10.f, Push, false, false, Clear);
		}
		const int32 SmallN = Stream.RandRange(3, 6);
		for (int32 n = 0; n < SmallN; ++n)
		{
			const int32 Sid = RkPick(SmallIds, SmallCursor, Stream);
			if (Sid == INDEX_NONE) continue;
			const float Ang = (MedAngs.Num() > 0 ? MedAngs[n % MedAngs.Num()] : 0.f) + Stream.FRandRange(0.35f, 0.9f);
			const FVector Scale = RkAxis(Stream, RkUniform(Meshes[Sid].Name, ERkKind::Small, Stream));
			const float SmallR = RkRadiusCm(Meshes[Sid], Scale);
			const float Dist = BigR + SmallR * Stream.FRandRange(0.72f, 0.96f);
			const float Xcm = Xm * 100.f + FMath::Cos(Ang) * Dist;
			const float Ycm = Ym * 100.f + FMath::Sin(Ang) * Dist;
			const FVector Push(-FMath::Cos(Ang) * 25.f, -FMath::Sin(Ang) * 25.f, 0.f);
			RkAddRock(Rocks, Meshes, Land, Seed, Stream, Sid, ERkKind::Small, Group, Xcm, Ycm, -30.f, Push, false, false, Clear);
		}
		const int32 ChipN = Stream.RandRange(2, 5);
		for (int32 n = 0; n < ChipN; ++n)
		{
			const int32 Cid = RkPick(ChipIds, ChipCursor, Stream);
			if (Cid == INDEX_NONE) continue;
			const float Ang = DownAng + Stream.FRandRange(-0.95f, 0.95f);
			const FVector Scale = RkAxis(Stream, RkUniform(Meshes[Cid].Name, ERkKind::Chip, Stream));
			const float ChipR = RkRadiusCm(Meshes[Cid], Scale);
			const float Dist = BigR + ChipR + Stream.FRandRange(20.f, 110.f);
			const float Xcm = Xm * 100.f + FMath::Cos(Ang) * Dist;
			const float Ycm = Ym * 100.f + FMath::Sin(Ang) * Dist;
			const FVector Push(FMath::Cos(Ang) * 15.f, FMath::Sin(Ang) * 15.f, 0.f);
			RkAddRock(Rocks, Meshes, Land, Seed, Stream, Cid, ERkKind::Chip, Group, Xcm, Ycm, -15.f, Push, false, false, Clear);
		}
		if (Rocks.Num() == Before) return false;
		Centers.Add(FVector2D(Xm, Ym));
		return true;
	};

	int32 Tries = 0;
	while (Clusters < ClusterTarget && Tries < ClusterTarget * 70)
	{
		++Tries;
		const float Ang = Stream.FRandRange(0.f, 2.f * PI);
		const float Rad = OuterM * FMath::Sqrt(Stream.FRand());
		const float X = FMath::Cos(Ang) * Rad;
		const float Y = FMath::Sin(Ang) * Rad;
		const float Dense = RkFbm(X, Y, Seed + 3, 120.f);
		if (Dense < 0.36f) continue;
		if (RkBlocked(Clear, X, Y)) continue;
		const float MinD = Dense > 0.68f ? 16.f : (Dense > 0.50f ? 28.f : 52.f);
		if (!RkFar(Centers, X, Y, MinD)) continue;
		if (PlaceCluster(X, Y, Clusters + 1)) ++Clusters;
	}

	Tries = 0;
	while (Heaps < HeapTarget && Tries < HeapTarget * 40)
	{
		++Tries;
		const float Ang = Stream.FRandRange(0.f, 2.f * PI);
		const float Rad = OuterM * FMath::Sqrt(Stream.FRand());
		const float X = FMath::Cos(Ang) * Rad;
		const float Y = FMath::Sin(Ang) * Rad;
		const float Dense = RkFbm(X, Y, Seed + 3, 120.f);
		if (Dense < 0.55f) continue;
		if (RkBlocked(Clear, X, Y)) continue;
		if (!RkFar(Centers, X, Y, 14.f)) continue;
		const int32 Group = 200000 + Heaps;
		const int32 N = Stream.RandRange(8, 14);
		const bool bMedHeap = (Heaps % 2) == 0;
		int32 Made = 0;
		for (int32 n = 0; n < N; ++n)
		{
			const bool bMed = bMedHeap ? (n < N * 2 / 3) : (n < N / 3);
			const int32 MeshId = bMed ? RkPick(MedIds, MedCursor, Stream) : RkPick(SmallIds, SmallCursor, Stream);
			if (MeshId == INDEX_NONE) continue;
			const float Spin = Stream.FRandRange(0.f, 2.f * PI);
			const float Ring = (n == 0) ? 0.f : Stream.FRandRange(20.f, 170.f);
			const float Xcm = X * 100.f + FMath::Cos(Spin) * Ring;
			const float Ycm = Y * 100.f + FMath::Sin(Spin) * Ring;
			const float Lift = (float)(n / 3) * 48.f;
			const FVector Push(Stream.FRandRange(-20.f, 20.f), Stream.FRandRange(-20.f, 20.f), 0.f);
			if (RkAddRock(Rocks, Meshes, Land, Seed, Stream, MeshId, bMed ? ERkKind::Medium : ERkKind::Small, Group, Xcm, Ycm, Lift, Push, n == 0, true, Clear))
			{
				++Made;
			}
		}
		if (Made > 0)
		{
			Centers.Add(FVector2D(X, Y));
			++Heaps;
		}
	}

	int32 SandLeft = IsolatedTarget / 4;
	int32 OtherLeft = IsolatedTarget - SandLeft;
	Tries = 0;
	while ((SandLeft > 0 || OtherLeft > 0) && Tries < IsolatedTarget * 40)
	{
		++Tries;
		const float Ang = Stream.FRandRange(0.f, 2.f * PI);
		const float Rad = OuterM * FMath::Sqrt(Stream.FRand());
		const float X = FMath::Cos(Ang) * Rad;
		const float Y = FMath::Sin(Ang) * Rad;
		if (RkBlocked(Clear, X, Y)) continue;
		if (!RkFar(Centers, X, Y, 7.f)) continue;
		const float Dense = RkFbm(X, Y, Seed + 3, 120.f);
		const bool bSand = Dense < 0.36f;
		if (bSand && SandLeft <= 0) continue;
		if (!bSand && OtherLeft <= 0) continue;
		const float Roll = Stream.FRand();
		ERkKind Kind = ERkKind::Small;
		int32 MeshId = INDEX_NONE;
		if (Roll < 0.18f) { Kind = ERkKind::Big; MeshId = RkPick(BigIds, BigCursor, Stream); }
		else if (Roll < 0.55f) { Kind = ERkKind::Medium; MeshId = RkPick(MedIds, MedCursor, Stream); }
		else { MeshId = RkPick(SmallIds, SmallCursor, Stream); }
		if (MeshId == INDEX_NONE) continue;
		const int32 Group = 100000 + Isolated;
		if (!RkAddRock(Rocks, Meshes, Land, Seed, Stream, MeshId, Kind, Group, X * 100.f, Y * 100.f, 0.f, FVector::ZeroVector, Kind == ERkKind::Big, false, Clear))
		{
			continue;
		}
		Centers.Add(FVector2D(X, Y));
		if (bSand) --SandLeft; else --OtherLeft;
		++Isolated;
	}
}

void FMJRockBakeJob::OpenBatch(AMJRockBake& Actor)
{
	Bodies.Reset();
	if (SimFrom >= Rocks.Num())
	{
		Wrap(Actor);
		return;
	}
	SimTo = SimFrom;
	int32 Guard = 0;
	while (SimTo < Rocks.Num())
	{
		const int32 Group = Rocks[SimTo].Group;
		int32 Next = SimTo + 1;
		while (Next < Rocks.Num() && Rocks[Next].Group == Group) ++Next;
		const int32 Add = Next - SimTo;
		if (Guard > 0 && Guard + Add > MJRockBake_NS::BatchMax) break;
		Guard += Add;
		SimTo = Next;
		if (Guard >= MJRockBake_NS::BatchMax) break;
	}
	for (int32 i = SimFrom; i < SimTo; ++i)
	{
		MJRockBake_NS::FRkRock& Rock = Rocks[i];
		UStaticMeshComponent* Body = NewObject<UStaticMeshComponent>(&Actor);
		Body->SetStaticMesh(Meshes[Rock.MeshId].Mesh);
		Body->SetMobility(EComponentMobility::Movable);
		Body->SetCollisionProfileName(TEXT("BlockAllDynamic"));
		Body->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		Body->SetGenerateOverlapEvents(false);
		Body->SetCastShadow(false);
		Body->SetEnableGravity(true);
		Body->BodyInstance.bUseCCD = true;
		Body->BodyInstance.SetPhysMaterialOverride(Phys);
		Body->SetWorldTransform(Rock.Xf);
		Body->SetLinearDamping(0.12f);
		Body->SetAngularDamping(0.28f);
		Body->SetupAttachment(Actor.GetRootComponent());
		Body->RegisterComponent();
		const FVector SizeCm = Meshes[Rock.MeshId].Box.GetSize() * Rock.Xf.GetScale3D().GetAbs();
		const float Kg = FMath::Clamp(SizeCm.X * SizeCm.Y * SizeCm.Z * 0.45f * 2600.f / 1.0e6f, 6.f, 16000.f);
		Body->SetMassOverrideInKg(NAME_None, Kg, true);
		Body->SetSimulatePhysics(true);
		Body->SetPhysicsLinearVelocity(Rock.Push);
		Bodies.Add(Body);
	}
	BatchAge = 0.f;
	RestAge = 0.f;
	++Batches;
	UE_LOG(LogMJ, Log, TEXT("RockBake: batch %d, rocks %d-%d (%d bodies)"), Batches, SimFrom, SimTo, Bodies.Num());
}

void FMJRockBakeJob::CloseBatch()
{
	using namespace MJRockBake_NS;
	TMap<int32, float> AnchorSink;
	for (int32 i = SimFrom; i < SimTo; ++i)
	{
		const FRkRock& Rock = Rocks[i];
		if (!Rock.bAnchor) continue;
		UStaticMeshComponent* Body = Bodies.IsValidIndex(i - SimFrom) ? Bodies[i - SimFrom] : nullptr;
		const FTransform Xf = Body ? Body->GetComponentTransform() : Rock.Xf;
		const float Sink = RkHeightCm(Meshes[Rock.MeshId], Xf.GetScale3D()) * Rock.OwnBury;
		AnchorSink.Add(Rock.Group, Sink);
	}
	for (int32 i = SimFrom; i < SimTo; ++i)
	{
		FRkRock& Rock = Rocks[i];
		UStaticMeshComponent* Body = Bodies.IsValidIndex(i - SimFrom) ? Bodies[i - SimFrom] : nullptr;
		FTransform Xf = Body ? Body->GetComponentTransform() : Rock.Xf;
		float Gz = 0.f;
		const bool bGround = RkGround(Ground, Xf.GetLocation().X, Xf.GetLocation().Y, Gz, nullptr);
		const float Dx = Xf.GetLocation().X - Rock.SpawnX;
		const float Dy = Xf.GetLocation().Y - Rock.SpawnY;
		const bool bFlew = !FMath::IsFinite(Xf.GetLocation().X) || (Dx * Dx + Dy * Dy > 4000.f * 4000.f) || (bGround && Xf.GetLocation().Z < Gz - 500.f);
		const bool bInside = RkBlocked(Clear, Xf.GetLocation().X * 0.01f, Xf.GetLocation().Y * 0.01f);
		if (bFlew || bInside)
		{
			float HomeZ = 0.f;
			if (RkGround(Ground, Rock.SpawnX, Rock.SpawnY, HomeZ, nullptr))
			{
				Xf = RkSeat(Meshes[Rock.MeshId], Xf.Rotator(), Xf.GetScale3D(), Rock.SpawnX, Rock.SpawnY, HomeZ);
				Gz = HomeZ;
			}
			++Reseats;
		}
		float Sink = RkHeightCm(Meshes[Rock.MeshId], Xf.GetScale3D()) * Rock.OwnBury;
		if (Rock.bHeap || Rock.bAnchor)
		{
			if (const float* Follow = AnchorSink.Find(Rock.Group)) Sink = *Follow;
		}
		else if (bGround)
		{
			const float Bottom = RkLowestZ(Meshes[Rock.MeshId], Xf);
			if (Bottom - Gz > 40.f)
			{
				if (const float* Follow = AnchorSink.Find(Rock.Group)) Sink = *Follow;
			}
		}
		FVector Loc = Xf.GetLocation();
		Loc.Z -= Sink;
		Xf.SetLocation(Loc);
		Rock.Xf = Xf;
		if (Rock.bAnchor && Rock.Group == ShotGroup)
		{
			ShotAt = Loc + FVector(0.f, 0.f, 80.f);
			bShotAt = true;
		}
		if (Body)
		{
			const float Lin = Body->GetPhysicsLinearVelocity().Size();
			if (Lin > RestLinCm) ++AwakeAtFreeze;
			Body->DestroyComponent();
		}
	}
	Bodies.Reset();
	SimFrom = SimTo;
}

void FMJRockBakeJob::Wrap(AMJRockBake& Actor)
{
	using namespace MJRockBake_NS;
	if (AWorldSettings* Settings = Actor.GetWorld()->GetWorldSettings())
	{
		Settings->bGlobalGravitySet = bOldGravity;
		Settings->GlobalGravityZ = OldGravityZ;
		Settings->TimeDilation = OldDilation;
	}
	int32 Left = GravelTarget;
	auto Sprinkle = [&](float Xcm, float Ycm, float RadiusCm, int32 Want)
	{
		for (int32 n = 0; n < Want && Left > 0; ++n)
		{
			const int32 MeshId = GravelIds.Num() ? GravelIds[Stream.RandRange(0, GravelIds.Num() - 1)] : INDEX_NONE;
			if (MeshId == INDEX_NONE) return;
			const float Ang = Stream.FRandRange(0.f, 2.f * PI);
			const float Dist = Stream.FRandRange(40.f, RadiusCm);
			const float Px = Xcm + FMath::Cos(Ang) * Dist;
			const float Py = Ycm + FMath::Sin(Ang) * Dist;
			if (RkBlocked(Clear, Px * 0.01f, Py * 0.01f)) continue;
			float Gz = 0.f;
			if (!RkGround(Ground, Px, Py, Gz, nullptr)) continue;
			const FVector Scale = RkAxis(Stream, RkUniform(Meshes[MeshId].Name, ERkKind::Gravel, Stream));
			FRkRock Grain;
			Grain.MeshId = MeshId;
			Grain.Kind = ERkKind::Gravel;
			Grain.Group = -1;
			Grain.Xf = RkSeat(Meshes[MeshId], RkRot(ERkKind::Small, Stream), Scale, Px, Py, Gz);
			const float Sink = RkHeightCm(Meshes[MeshId], Scale) * RkBury(ERkKind::Gravel, Stream);
			FVector Loc = Grain.Xf.GetLocation();
			Loc.Z -= Sink;
			Grain.Xf.SetLocation(Loc);
			RkZoneTint(Px * 0.01f, Py * 0.01f, Seed, Grain.Tint, Grain.Dust, Grain.Warm);
			Gravel.Add(Grain);
			--Left;
		}
	};
	for (const FRkRock& Rock : Rocks)
	{
		if (Left <= 0) break;
		const float Radius = Rock.Kind == ERkKind::Big ? 520.f : (Rock.Kind == ERkKind::Medium ? 280.f : 140.f);
		const int32 Want = Rock.Kind == ERkKind::Big ? 9 : (Rock.Kind == ERkKind::Medium ? 3 : 1);
		Sprinkle(Rock.Xf.GetLocation().X, Rock.Xf.GetLocation().Y, Radius, Want);
	}
	int32 FillTries = 0;
	while (Left > 0 && FillTries < GravelTarget)
	{
		++FillTries;
		const float Ang = Stream.FRandRange(0.f, 2.f * PI);
		const float Rad = OuterM * 100.f * FMath::Sqrt(Stream.FRand());
		const float X = FMath::Cos(Ang) * Rad;
		const float Y = FMath::Sin(Ang) * Rad;
		if (RkFbm(X * 0.01f, Y * 0.01f, Seed + 3, 120.f) < 0.62f) continue;
		const int32 Before = Left;
		Sprinkle(X, Y, 180.f, 1);
		if (Left == Before) continue;
	}

	TMap<FString, int32> ByMesh;
	int32 NB = 0, NM = 0, NS = 0, NC = 0, NG = 0;
	auto Tally = [&](const FRkRock& Rock)
	{
		ByMesh.FindOrAdd(Meshes[Rock.MeshId].Name)++;
		switch (Rock.Kind)
		{
		case ERkKind::Big: ++NB; break;
		case ERkKind::Medium: ++NM; break;
		case ERkKind::Chip: ++NC; break;
		case ERkKind::Gravel: ++NG; break;
		default: ++NS; break;
		}
	};
	FString Body;
	Body.Reserve((Rocks.Num() + Gravel.Num()) * 170);
	bool bFirst = true;
	auto Emit = [&](const FRkRock& Rock)
	{
		Tally(Rock);
		const FVector Loc = Rock.Xf.GetLocation() * 0.01f;
		const FRotator Rot = Rock.Xf.Rotator();
		const FVector Sc = Rock.Xf.GetScale3D();
		if (!FMath::IsFinite(Loc.X) || !FMath::IsFinite(Loc.Z)) return;
		if (!bFirst) Body += TEXT(",\n");
		bFirst = false;
		Body += FString::Printf(TEXT("\t\t{\"m\":\"%s\",\"x\":%.3f,\"y\":%.3f,\"z\":%.3f,\"p\":%.2f,\"yaw\":%.2f,\"r\":%.2f,\"sx\":%.3f,\"sy\":%.3f,\"sz\":%.3f,\"t\":%.4f,\"d\":%.3f,\"w\":%.3f,\"k\":\"%s\",\"c\":%d}"),
			*Meshes[Rock.MeshId].Name, Loc.X, Loc.Y, Loc.Z, Rot.Pitch, Rot.Yaw, Rot.Roll, Sc.X, Sc.Y, Sc.Z, Rock.Tint, Rock.Dust, Rock.Warm, RkKindName(Rock.Kind), Rock.Group);
	};
	for (const FRkRock& Rock : Rocks) Emit(Rock);
	for (const FRkRock& Rock : Gravel) Emit(Rock);

	FString Miss;
	for (const FRkMesh& Mesh : Meshes)
	{
		if (ByMesh.FindRef(Mesh.Name) == 0) Miss += Mesh.Name + TEXT(" ");
	}
	FString MeshLine;
	TArray<FString> Keys;
	ByMesh.GetKeys(Keys);
	Keys.Sort();
	for (const FString& Key : Keys)
	{
		if (!MeshLine.IsEmpty()) MeshLine += TEXT(",");
		MeshLine += FString::Printf(TEXT("\"%s\":%d"), *Key, ByMesh[Key]);
	}
	const int32 Total = NB + NM + NS + NC + NG;
	FString Out = FString::Printf(
		TEXT("{\n\t\"version\":1,\n\t\"seed\":%d,\n\t\"gravity\":3.71,\n\t\"dropMetres\":%.1f,\n\t\"units\":\"m\",\n\t\"n\":%d,\n\t\"nBig\":%d,\n\t\"nMedium\":%d,\n\t\"nSmall\":%d,\n\t\"nChip\":%d,\n\t\"nGravel\":%d,\n\t\"nCluster\":%d,\n\t\"nHeap\":%d,\n\t\"nIsolated\":%d,\n\t\"nReseat\":%d,\n\t\"nAwakeAtFreeze\":%d,\n\t\"byMesh\":{%s},\n\t\"rocks\":[\n%s\n\t]\n}\n"),
		Seed, DropCm * 0.01f, Total, NB, NM, NS, NC, NG, Clusters, Heaps, Isolated, Reseats, AwakeAtFreeze, *MeshLine, *Body);
	const FString Path = FPaths::ConvertRelativePathToFull(MJ::DataDir() / TEXT("Rocks_baked.json"));
	if (!FFileHelper::SaveStringToFile(Out, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		Fail(Actor, TEXT("could not write Rocks_baked.json"));
		return;
	}
	UE_LOG(LogMJ, Log, TEXT("RockBake: wrote %s (%d instances, reseat %d, still moving %d)"), *Path, Total, Reseats, AwakeAtFreeze);
	if (!Miss.IsEmpty())
	{
		UE_LOG(LogMJ, Warning, TEXT("RockBake: unused meshes: %s"), *Miss);
	}

	AActor* Preview = Actor.GetWorld()->SpawnActor<AActor>();
	TArray<FVector> Skirts;
	const int32 Placed = MJPlaceBakedRocks(Actor.GetWorld(), Preview, Skirts);
	UE_LOG(LogMJ, Log, TEXT("RockBake: reader placed %d, skirts %d"), Placed, Skirts.Num());

	const int32 MedLarge = NB + NM;
	const bool bMissWhole = !Miss.IsEmpty();
	const bool bLow = MedLarge < 1000;
	FString Line = FString::Printf(TEXT("n=%d big=%d medium=%d small=%d chip=%d gravel=%d clusters=%d heaps=%d isolated=%d reseat=%d awake=%d skirts=%d path=%s unused=%s\n"),
		Total, NB, NM, NS, NC, NG, Clusters, Heaps, Isolated, Reseats, AwakeAtFreeze, Skirts.Num(), *Path, Miss.IsEmpty() ? TEXT("-") : *Miss);
	if (bMissWhole) Line = TEXT("RED unused meshes\n") + Line;
	else if (Placed <= 0) Line = TEXT("RED reader placed nothing\n") + Line;
	else if (bLow) Line = TEXT("RED fewer than 1000 medium+large\n") + Line;
	else Line = TEXT("GREEN\n") + Line;
	WriteStatus(Line);
	Reason = Line;
	Phase = EPhase::Shot;
	Age = 0.f;
}

void FMJRockBakeJob::Shoot(AMJRockBake& Actor)
{
	if (!bShotAt && Rocks.Num() > 0)
	{
		ShotAt = Rocks[0].Xf.GetLocation() + FVector(0.f, 0.f, 80.f);
		bShotAt = true;
	}
	const float EyeX = ShotAt.X - 1400.f;
	const float EyeY = ShotAt.Y - 700.f;
	float Gz = ShotAt.Z;
	MJRockBake_NS::RkGround(Ground, EyeX, EyeY, Gz, nullptr);
	const FVector Eye(EyeX, EyeY, Gz + 175.f);
	const FVector Look = ShotAt;
	UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>(Actor.GetWorld());
	Target->ClearColor = FLinearColor::Black;
	Target->RenderTargetFormat = RTF_RGBA8;
	Target->InitCustomFormat(1280, 720, PF_B8G8R8A8, false);
	Target->RenderTargetFormat = RTF_RGBA8;
	Target->UpdateResourceImmediate(true);
	USceneCaptureComponent2D* Cap = NewObject<USceneCaptureComponent2D>(&Actor);
	Cap->SetupAttachment(Actor.GetRootComponent());
	Cap->RegisterComponent();
	Cap->TextureTarget = Target;
	Cap->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;
	Cap->bCaptureEveryFrame = false;
	Cap->bCaptureOnMovement = false;
	Cap->FOVAngle = 40.f;
	Cap->PostProcessBlendWeight = 1.f;
	Cap->PostProcessSettings.bOverride_AutoExposureMethod = true;
	Cap->PostProcessSettings.AutoExposureMethod = EAutoExposureMethod::AEM_Manual;
	Cap->PostProcessSettings.bOverride_AutoExposureBias = true;
	Cap->PostProcessSettings.AutoExposureBias = 10.5f;
	if (OldField) Cap->HiddenActors.Add(OldField);
	Cap->SetWorldLocationAndRotation(Eye, (Look - Eye).Rotation());
	Cap->CaptureScene();
	const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("../Validation/2026-11-15"));
	IFileManager::Get().MakeDirectory(*Dir, true);
	UKismetRenderingLibrary::ExportRenderTarget(&Actor, Target, Dir, TEXT("rocks_cluster.png"));
	UE_LOG(LogMJ, Log, TEXT("RockBake: shot %s at (%.0f, %.0f, %.0f)"), *(Dir / TEXT("rocks_cluster.png")), Look.X, Look.Y, Look.Z);
	Phase = EPhase::Done;
	if (Actor.GetWorld()->WorldType != EWorldType::PIE)
	{
		FPlatformMisc::RequestExit(false);
	}
}

void FMJRockBakeJob::Tick(AMJRockBake& Actor, float Dt)
{
	if (Phase == EPhase::Done) return;
	Age += Dt;
	if (Phase == EPhase::Wait)
	{
		if (Age < 0.2f) return;
		Begin(Actor);
		return;
	}
	if (Phase == EPhase::Shot)
	{
		if (Age > 0.45f) Shoot(Actor);
		return;
	}
	BatchAge += FMath::Clamp(Dt, 0.f, 0.25f);
	int32 Moving = 0;
	if (BatchAge > MJRockBake_NS::FallMinSec)
	{
		for (UStaticMeshComponent* Body : Bodies)
		{
			if (!Body) continue;
			if (Body->GetPhysicsLinearVelocity().Size() > MJRockBake_NS::RestLinCm || Body->GetPhysicsAngularVelocityInDegrees().Size() > MJRockBake_NS::RestAngDeg)
			{
				++Moving;
			}
		}
	}
	else
	{
		Moving = Bodies.Num();
	}
	if (Moving == 0) RestAge += FMath::Clamp(Dt, 0.f, 0.25f);
	else RestAge = 0.f;
	const bool bRest = BatchAge > MJRockBake_NS::FallMinSec && RestAge > MJRockBake_NS::RestHoldSec;
	const bool bCap = BatchAge > MJRockBake_NS::SettleCapSec;
	if (Bodies.Num() > 0 && (bRest || bCap))
	{
		if (bCap && Moving > 0)
		{
			UE_LOG(LogMJ, Log, TEXT("RockBake: batch froze with %d still moving"), Moving);
		}
		CloseBatch();
		OpenBatch(Actor);
	}
}

namespace MJRockBake_NS
{
	int32 RkBin(float Tint)
	{
		return FMath::Clamp(FMath::RoundToInt((Tint + 0.08f) / 0.16f * 4.f), 0, 4);
	}
}

int32 MJPlaceBakedRocks(UWorld* World, AActor* Owner, TArray<FVector>& Obstacles)
{
	if (!World || !Owner) return 0;
	const FString Path = MJ::DataDir() / TEXT("Rocks_baked.json");
	const TSharedPtr<FJsonObject> Root = MJ::ReadJsonFile(Path);
	if (!Root.IsValid())
	{
		UE_LOG(LogMJ, Error, TEXT("RockBake: no %s"), *Path);
		return 0;
	}
	const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
	if (!Root->TryGetArrayField(TEXT("rocks"), List))
	{
		UE_LOG(LogMJ, Error, TEXT("RockBake: %s has no rocks"), *Path);
		return 0;
	}
	if (!Owner->GetRootComponent())
	{
		USceneComponent* RootComp = NewObject<USceneComponent>(Owner, TEXT("RockRoot"));
		RootComp->SetMobility(EComponentMobility::Static);
		Owner->SetRootComponent(RootComp);
		RootComp->RegisterComponent();
	}
	TMap<FString, UStaticMesh*> Loaded;
	TMap<FString, UHierarchicalInstancedStaticMeshComponent*> Hisms;
	TMap<FString, FName> TintOf;
	int32 Placed = 0;
	for (const TSharedPtr<FJsonValue>& Value : *List)
	{
		const TSharedPtr<FJsonObject> Obj = Value.IsValid() ? Value->AsObject() : nullptr;
		if (!Obj.IsValid()) continue;
		FString MeshName, Kind;
		if (!Obj->TryGetStringField(TEXT("m"), MeshName)) continue;
		Obj->TryGetStringField(TEXT("k"), Kind);
		double X = 0, Y = 0, Z = 0, Pitch = 0, Yaw = 0, Roll = 0, Sx = 1, Sy = 1, Sz = 1, Tint = 0, Dust = 0.5, Warm = 0;
		Obj->TryGetNumberField(TEXT("x"), X);
		Obj->TryGetNumberField(TEXT("y"), Y);
		Obj->TryGetNumberField(TEXT("z"), Z);
		Obj->TryGetNumberField(TEXT("p"), Pitch);
		Obj->TryGetNumberField(TEXT("yaw"), Yaw);
		Obj->TryGetNumberField(TEXT("r"), Roll);
		Obj->TryGetNumberField(TEXT("sx"), Sx);
		Obj->TryGetNumberField(TEXT("sy"), Sy);
		Obj->TryGetNumberField(TEXT("sz"), Sz);
		Obj->TryGetNumberField(TEXT("t"), Tint);
		Obj->TryGetNumberField(TEXT("d"), Dust);
		Obj->TryGetNumberField(TEXT("w"), Warm);
		UStaticMesh* Mesh = Loaded.FindRef(MeshName);
		if (!Mesh)
		{
			Mesh = LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("/Game/Site/Meshes/%s.%s"), *MeshName, *MeshName), nullptr, LOAD_NoWarn);
			if (!Mesh) continue;
			Loaded.Add(MeshName, Mesh);
		}
		const bool bGravel = Kind == TEXT("gravel");
		const int32 Bin = MJRockBake_NS::RkBin((float)Tint);
		FName TintName = NAME_None;
		if (const FName* Found = TintOf.Find(MeshName)) TintName = *Found;
		else
		{
			TintName = MJRockBake_NS::RkTintParam(Mesh->GetMaterial(0));
			TintOf.Add(MeshName, TintName);
		}
		const int32 UseBin = TintName.IsNone() ? 0 : Bin;
		const FString Key = FString::Printf(TEXT("%s_%d_%d"), *MeshName, UseBin, bGravel ? 1 : 0);
		UHierarchicalInstancedStaticMeshComponent* Hism = Hisms.FindRef(Key);
		if (!Hism)
		{
			Hism = NewObject<UHierarchicalInstancedStaticMeshComponent>(Owner);
			Hism->SetStaticMesh(Mesh);
			Hism->SetMobility(EComponentMobility::Static);
			Hism->SetCollisionProfileName(bGravel ? TEXT("NoCollision") : TEXT("BlockAll"));
			Hism->SetCollisionEnabled(bGravel ? ECollisionEnabled::NoCollision : ECollisionEnabled::QueryAndPhysics);
			Hism->SetCastShadow(!bGravel);
			Hism->SetGenerateOverlapEvents(false);
			Hism->SetupAttachment(Owner->GetRootComponent());
			Hism->RegisterComponent();
			Hism->SetNumCustomDataFloats(3);
			if (!TintName.IsNone())
			{
				if (UMaterialInterface* Base = Mesh->GetMaterial(0))
				{
					UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(Base, Hism);
					FLinearColor Current = FLinearColor::White;
					Base->GetVectorParameterValue(FMaterialParameterInfo(TintName), Current);
					const float Bright = 1.f + ((float)UseBin / 4.f - 0.5f) * 0.16f;
					Current *= FLinearColor(Bright, Bright, Bright, 1.f);
					Mid->SetVectorParameterValue(TintName, Current);
					Hism->SetMaterial(0, Mid);
				}
			}
			Hisms.Add(Key, Hism);
		}
		const FTransform Xf(FRotator((float)Pitch, (float)Yaw, (float)Roll), FVector((float)X, (float)Y, (float)Z) * 100.f, FVector((float)Sx, (float)Sy, (float)Sz));
		const int32 Inst = Hism->AddInstance(Xf, true);
		if (Inst == INDEX_NONE) continue;
		Hism->SetCustomDataValue(Inst, 0, (float)Tint, false);
		Hism->SetCustomDataValue(Inst, 1, (float)Dust, false);
		Hism->SetCustomDataValue(Inst, 2, (float)Warm, false);
		if (Kind == TEXT("big") || Kind == TEXT("medium"))
		{
			const FBox Box = Mesh->GetBounds().GetBox();
			const float Radius = 0.5f * FMath::Max(Box.GetSize().X * (float)FMath::Abs(Sx), Box.GetSize().Y * (float)FMath::Abs(Sy));
			const float Skirt = FMath::Max(Radius * 0.9f, (Kind == TEXT("big") ? 150.f : 90.f) * (float)FMath::Max(FMath::Abs(Sx), FMath::Abs(Sy)));
			Obstacles.Add(FVector((float)X * 100.f, (float)Y * 100.f, Skirt));
		}
		++Placed;
	}
	for (const TPair<FString, UHierarchicalInstancedStaticMeshComponent*>& Pair : Hisms)
	{
		Pair.Value->BuildTreeIfOutdated(false, true);
		Pair.Value->MarkRenderStateDirty();
	}
	UE_LOG(LogMJ, Log, TEXT("RockBake: HISM %d meshes, %d instances, %d skirts"), Hisms.Num(), Placed, Obstacles.Num());
	return Placed;
}

AMJRockBake::AMJRockBake()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bTickEvenWhenPaused = true;
	PrimaryActorTick.TickGroup = TG_PostPhysics;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

AMJRockBake::~AMJRockBake()
{
	delete Job;
	Job = nullptr;
}

void AMJRockBake::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!Job) Job = new FMJRockBakeJob();
	Job->Tick(*this, DeltaSeconds);
}

bool UMJRockBakeBoot::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	if (!World || !World->IsGameWorld()) return false;
	FString Scene;
	const bool bScene = FParse::Value(FCommandLine::Get(), TEXT("MJScene="), Scene) && Scene.Equals(TEXT("rockdrop"), ESearchCase::IgnoreCase);
	return bScene || FParse::Param(FCommandLine::Get(), TEXT("MJBakeRocks"));
}

void UMJRockBakeBoot::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	FActorSpawnParameters Params;
	Params.Name = TEXT("RockBakeRunner");
	Params.ObjectFlags = RF_Transient;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	InWorld.SpawnActor<AMJRockBake>(AMJRockBake::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, Params);
	UE_LOG(LogMJ, Log, TEXT("RockBake: runner spawned"));
}

static FAutoConsoleCommand GRkBakeCmd(
	TEXT("mj.BakeRocks"),
	TEXT("Drop rock clusters under Mars gravity and write Content/Data/Rocks_baked.json. Needs a playing world."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		UWorld* World = nullptr;
		if (GEngine)
		{
			World = GEngine->GetCurrentPlayWorld();
			if (!World)
			{
				for (const FWorldContext& Ctx : GEngine->GetWorldContexts())
				{
					if (Ctx.World() && Ctx.World()->IsGameWorld()) { World = Ctx.World(); break; }
				}
			}
		}
		if (!World)
		{
			UE_LOG(LogMJ, Warning, TEXT("RockBake: no playing world. Launch with -MJBakeRocks or -MJScene=rockdrop."));
			return;
		}
		for (TActorIterator<AMJRockBake> It(World); It; ++It) return;
		FActorSpawnParameters Params;
		Params.ObjectFlags = RF_Transient;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		World->SpawnActor<AMJRockBake>(AMJRockBake::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, Params);
	}));
