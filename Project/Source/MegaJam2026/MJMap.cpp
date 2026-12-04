// Site map (M). Navy field, faint grid, cyan and white lines: the city plan, what is already standing,
// and where Elias is. Numbers live in the named constants below, or in Site.json (cityPlan).
#include "MJMap.h"
#include "MJCore.h"
#include "MJMovie.h"
#include "MJPlayer.h"
#include "MJUi.h"
#include "MJWorld.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"

namespace
{
	// Layout, in 1080p units, and the plan's fallbacks if Site.json has no cityPlan.
	constexpr float EdgePx = 32.0f;
	constexpr float MapTopPx = 44.0f;
	constexpr float HintBandPx = 32.0f;
	constexpr float BottomPx = 16.0f;
	constexpr float LegendWPx = 268.0f;
	constexpr float LegendGapPx = 28.0f;
	constexpr float TitleSize = 22.0f;
	constexpr float LegendSize = 15.0f;
	constexpr float LabelSize = 12.0f;
	constexpr float HintSize = 14.0f;
	constexpr float LegendRowPx = 22.0f;
	constexpr float SwatchPx = 14.0f;
	constexpr float LabelOffsetPx = 8.0f;
	constexpr float LabelMinPx = 36.0f;

	constexpr float ViewMargin = 0.90f;          // share of the map square filled by the site diameter
	constexpr float GridMetres = 100.0f;
	constexpr float ScaleMetres = 100.0f;
	constexpr float ScaleInsetPx = 26.0f;
	constexpr float ScaleTickPx = 6.0f;
	constexpr float ArrowInsetPx = 34.0f;
	constexpr float NorthArrowPx = 22.0f;
	constexpr float YouArrowPx = 16.0f;
	constexpr float MarkPx = 7.0f;
	constexpr float FrameWeight = 1.25f;
	constexpr float GridWeight = 1.0f;
	constexpr float PlanWeight = 1.15f;
	constexpr float BuiltWeight = 1.75f;
	constexpr float DashOnPx = 8.0f;
	constexpr float DashOffPx = 5.0f;
	constexpr int32 RingSteps = 28;
	constexpr int32 OctagonSteps = 8;
	constexpr float OctagonCos = 0.9238795f;     // cos(22.5°): flats of an octagon sit on the lot box
	constexpr float PadRing = 0.32f;             // inner circle of a pad, share of the shorter side
	constexpr float CmPerM = 100.0f;
	constexpr float MinBuildingM = 4.0f;
	constexpr float MaxBuildingM = 70.0f;
	constexpr int32 SolidTierMax = 1;            // tier 1 is this mission; later tiers stay dashed
	constexpr int32 TierWhenMissing = 4;
	constexpr float FallbackCentreNorth = -60.0f;
	constexpr float FallbackCentreEast = 20.0f;
	constexpr float FallbackSiteRadius = 460.0f;
	constexpr float StormFromFallbackDeg = 180.0f;
	constexpr float StormRim = 0.84f;            // inner end of the storm arrow, share of the site radius
	constexpr float WashApproaching = 0.10f;
	constexpr float WashStorm = 0.22f;
	constexpr float WashAfter = 0.08f;
	constexpr float WashFromAmount = 0.16f;
	constexpr float RoadTier1Alpha = 0.45f;
	constexpr float RoadLaterAlpha = 0.24f;
	constexpr float OtherLineAlpha = 0.16f;
	constexpr float PlannedAlpha = 0.62f;
	constexpr float BuiltAlpha = 0.95f;
	constexpr float UndergroundAlpha = 0.30f;

	const FLinearColor InkWhite(0.93f, 0.96f, 0.98f, 1.0f);
	const FLinearColor InkCyan(0.40f, 0.86f, 0.96f, 1.0f);
	const FLinearColor Navy(0.012f, 0.028f, 0.062f, 0.97f);
	const FLinearColor Panel(0.02f, 0.045f, 0.086f, 0.98f);
	const FLinearColor GridInk(0.50f, 0.78f, 0.90f, 0.11f);

	bool bMapOpen = false;

	struct FPlanPoint
	{
		float North = 0.0f;
		float East = 0.0f;
	};

	struct FParcel
	{
		float North = 0.0f;
		float East = 0.0f;
		float Yaw = 0.0f;
		float W = 0.0f;
		float H = 0.0f;
		int32 Tier = TierWhenMissing;
		bool bStandIn = false;
		bool bUnderground = false;
		FString Shape;
		TArray<FString> Things;
	};

	struct FRoad
	{
		int32 Tier = TierWhenMissing;
		bool bRoad = false;
		TArray<FPlanPoint> Points;
	};

	struct FPlan
	{
		bool bReady = false;
		float CentreNorth = FallbackCentreNorth;
		float CentreEast = FallbackCentreEast;
		float SiteRadius = FallbackSiteRadius;
		float StormFromDeg = StormFromFallbackDeg;
		TArray<FParcel> Parcels;
		TArray<FRoad> Roads;
		TArray<FName> Roots;
	};

	FPlan Plan;

	struct FMapFrame
	{
		FVector2D Min = FVector2D::ZeroVector;
		FVector2D Max = FVector2D::ZeroVector;
		FVector2D Centre = FVector2D::ZeroVector;
		float CentreNorth = 0.0f;
		float CentreEast = 0.0f;
		float PxPerM = 1.0f;

		FVector2D ToPx(float North, float East) const
		{
			return Centre + FVector2D((East - CentreEast) * PxPerM, (CentreNorth - North) * PxPerM);
		}
		FVector2D ToPx(const FPlanPoint& Point) const { return ToPx(Point.North, Point.East); }
		bool Inside(const FVector2D& At) const
		{
			return At.X >= Min.X && At.X <= Max.X && At.Y >= Min.Y && At.Y <= Max.Y;
		}
	};

	FLinearColor WithAlpha(const FLinearColor& Colour, float Alpha)
	{
		return FLinearColor(Colour.R, Colour.G, Colour.B, Alpha);
	}

	int32 BuildIndexOf(const FString& Id)
	{
		for (int32 Build = 0; Build < MJIds::NumBuilds; ++Build)
		{
			if (Id == MJIds::Builds[Build].Id) { return Build; }
		}
		return INDEX_NONE;
	}

	bool ClipSegment(FVector2D& A, FVector2D& B, const FVector2D& Min, const FVector2D& Max)
	{
		const float Dx = B.X - A.X;
		const float Dy = B.Y - A.Y;
		float T0 = 0.0f;
		float T1 = 1.0f;
		const float EdgeP[4] = { -Dx, Dx, -Dy, Dy };
		const float EdgeQ[4] = { A.X - Min.X, Max.X - A.X, A.Y - Min.Y, Max.Y - A.Y };
		for (int32 Edge = 0; Edge < 4; ++Edge)
		{
			if (FMath::Abs(EdgeP[Edge]) < 0.0001f)
			{
				if (EdgeQ[Edge] < 0.0f) { return false; }
			}
			else
			{
				const float T = EdgeQ[Edge] / EdgeP[Edge];
				if (EdgeP[Edge] < 0.0f)
				{
					if (T > T1) { return false; }
					if (T > T0) { T0 = T; }
				}
				else
				{
					if (T < T0) { return false; }
					if (T < T1) { T1 = T; }
				}
			}
		}
		if (T0 > T1) { return false; }
		const FVector2D Start = A;
		A = Start + FVector2D(Dx, Dy) * T0;
		B = Start + FVector2D(Dx, Dy) * T1;
		return true;
	}

	void Solid(const FMJPainter& Q, FVector2D A, FVector2D B, const FLinearColor& Colour, float Weight, const FVector2D& Min, const FVector2D& Max)
	{
		if (!ClipSegment(A, B, Min, Max)) { return; }
		Q.Lines({ A, B }, Colour, Weight);
	}

	void Dash(const FMJPainter& Q, FVector2D A, FVector2D B, const FLinearColor& Colour, float Weight, const FVector2D& Min, const FVector2D& Max)
	{
		if (!ClipSegment(A, B, Min, Max)) { return; }
		const FVector2D Delta = B - A;
		const float Len = Delta.Size();
		if (Len < 0.5f) { return; }
		const FVector2D Step = Delta / Len;
		float Travel = 0.0f;
		while (Travel < Len)
		{
			const float End = FMath::Min(Travel + DashOnPx, Len);
			Q.Lines({ A + Step * Travel, A + Step * End }, Colour, Weight);
			Travel = End + DashOffPx;
		}
	}

	void Stroke(const FMJPainter& Q, const FMapFrame& Frame, const TArray<FPlanPoint>& Points, bool bClosed, bool bDashed, const FLinearColor& Colour, float Weight)
	{
		if (Points.Num() < 2) { return; }
		const int32 Last = bClosed ? Points.Num() : Points.Num() - 1;
		for (int32 Step = 0; Step < Last; ++Step)
		{
			const FPlanPoint& From = Points[Step];
			const FPlanPoint& Next = Points[(Step + 1) % Points.Num()];
			if (bDashed) { Dash(Q, Frame.ToPx(From), Frame.ToPx(Next), Colour, Weight, Frame.Min, Frame.Max); }
			else { Solid(Q, Frame.ToPx(From), Frame.ToPx(Next), Colour, Weight, Frame.Min, Frame.Max); }
		}
	}

	FPlanPoint Rotated(float North, float East, float YawDeg, float LocalNorth, float LocalEast)
	{
		const float Rad = FMath::DegreesToRadians(YawDeg);
		const float CosY = FMath::Cos(Rad);
		const float SinY = FMath::Sin(Rad);
		FPlanPoint Out;
		Out.North = North + LocalNorth * CosY - LocalEast * SinY;
		Out.East = East + LocalNorth * SinY + LocalEast * CosY;
		return Out;
	}

	// Screen offset of a mark: +X in the mark is forward (north at yaw 0), +Y is to the right.
	FVector2D MarkOffset(float ForwardPx, float RightPx, float YawDeg)
	{
		const float Rad = FMath::DegreesToRadians(YawDeg);
		const float North = ForwardPx * FMath::Cos(Rad) - RightPx * FMath::Sin(Rad);
		const float East = ForwardPx * FMath::Sin(Rad) + RightPx * FMath::Cos(Rad);
		return FVector2D(East, -North);
	}

	void ReadNumber(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field, float& Out)
	{
		double Number = 0.0;
		if (Obj.IsValid() && Obj->TryGetNumberField(Field, Number)) { Out = static_cast<float>(Number); }
	}

	void EnsurePlan()
	{
		if (Plan.bReady) { return; }
		Plan.bReady = true;
		const TSharedPtr<FJsonObject> Site = MJ::ReadJsonFile(MJ::DataDir() / TEXT("Site.json"));
		if (!Site.IsValid()) { return; }

		const TSharedPtr<FJsonObject>* City = nullptr;
		if (!Site->TryGetObjectField(TEXT("cityPlan"), City) || !City || !City->IsValid()) { return; }
		const TSharedPtr<FJsonObject> CityObj = *City;

		const TSharedPtr<FJsonObject>* FrameObj = nullptr;
		if (CityObj->TryGetObjectField(TEXT("frame"), FrameObj) && FrameObj && FrameObj->IsValid())
		{
			ReadNumber(*FrameObj, TEXT("siteRadius"), Plan.SiteRadius);
		}
		const TSharedPtr<FJsonObject>* CentreObj = nullptr;
		if (CityObj->TryGetObjectField(TEXT("center"), CentreObj) && CentreObj && CentreObj->IsValid())
		{
			ReadNumber(*CentreObj, TEXT("x"), Plan.CentreNorth);
			ReadNumber(*CentreObj, TEXT("y"), Plan.CentreEast);
		}
		const TSharedPtr<FJsonObject>* WindObj = nullptr;
		if (CityObj->TryGetObjectField(TEXT("wind"), WindObj) && WindObj && WindObj->IsValid())
		{
			ReadNumber(*WindObj, TEXT("stormsFromDeg"), Plan.StormFromDeg);
		}
		if (Plan.SiteRadius < 1.0f) { Plan.SiteRadius = FallbackSiteRadius; }

		const TArray<TSharedPtr<FJsonValue>>* Parcels = nullptr;
		if (CityObj->TryGetArrayField(TEXT("parcels"), Parcels) && Parcels)
		{
			for (const TSharedPtr<FJsonValue>& Value : *Parcels)
			{
				const TSharedPtr<FJsonObject> Obj = Value.IsValid() ? Value->AsObject() : nullptr;
				if (!Obj.IsValid()) { continue; }
				FParcel Lot;
				ReadNumber(Obj, TEXT("x"), Lot.North);
				ReadNumber(Obj, TEXT("y"), Lot.East);
				ReadNumber(Obj, TEXT("yaw"), Lot.Yaw);
				ReadNumber(Obj, TEXT("w"), Lot.W);
				ReadNumber(Obj, TEXT("h"), Lot.H);
				double Tier = TierWhenMissing;
				if (Obj->TryGetNumberField(TEXT("tier"), Tier)) { Lot.Tier = static_cast<int32>(Tier); }
				Obj->TryGetBoolField(TEXT("standIn"), Lot.bStandIn);
				Obj->TryGetBoolField(TEXT("underground"), Lot.bUnderground);
				Obj->TryGetStringField(TEXT("shape"), Lot.Shape);
				if (Lot.Shape.IsEmpty()) { Lot.Shape = TEXT("rect"); }
				const TArray<TSharedPtr<FJsonValue>>* ThingList = nullptr;
				if (Obj->TryGetArrayField(TEXT("things"), ThingList) && ThingList)
				{
					for (const TSharedPtr<FJsonValue>& ThingValue : *ThingList)
					{
						if (!ThingValue.IsValid()) { continue; }
						const FString ThingId = ThingValue->AsString();
						if (!ThingId.IsEmpty()) { Lot.Things.Add(ThingId); }
					}
				}
				if (Lot.W >= 1.0f && Lot.H >= 1.0f) { Plan.Parcels.Add(Lot); }
			}
		}

		const TArray<TSharedPtr<FJsonValue>>* Lines = nullptr;
		if (CityObj->TryGetArrayField(TEXT("lines"), Lines) && Lines)
		{
			for (const TSharedPtr<FJsonValue>& Value : *Lines)
			{
				const TSharedPtr<FJsonObject> Obj = Value.IsValid() ? Value->AsObject() : nullptr;
				if (!Obj.IsValid()) { continue; }
				FRoad Road;
				double Tier = TierWhenMissing;
				if (Obj->TryGetNumberField(TEXT("tier"), Tier)) { Road.Tier = static_cast<int32>(Tier); }
				FString Kind;
				Obj->TryGetStringField(TEXT("kind"), Kind);
				Road.bRoad = Kind == TEXT("road");
				const TArray<TSharedPtr<FJsonValue>>* Points = nullptr;
				if (Obj->TryGetArrayField(TEXT("points"), Points) && Points)
				{
					for (const TSharedPtr<FJsonValue>& PointValue : *Points)
					{
						if (!PointValue.IsValid()) { continue; }
						const TArray<TSharedPtr<FJsonValue>>& Pair = PointValue->AsArray();
						if (Pair.Num() < 2 || !Pair[0].IsValid() || !Pair[1].IsValid()) { continue; }
						FPlanPoint Point;
						Point.North = static_cast<float>(Pair[0]->AsNumber());
						Point.East = static_cast<float>(Pair[1]->AsNumber());
						Road.Points.Add(Point);
					}
				}
				if (Road.Points.Num() >= 2) { Plan.Roads.Add(Road); }
			}
		}

		const TArray<TSharedPtr<FJsonValue>>* Things = nullptr;
		if (Site->TryGetArrayField(TEXT("things"), Things) && Things)
		{
			for (const TSharedPtr<FJsonValue>& Value : *Things)
			{
				const TSharedPtr<FJsonObject> Obj = Value.IsValid() ? Value->AsObject() : nullptr;
				if (!Obj.IsValid()) { continue; }
				FString Parent;
				if (Obj->TryGetStringField(TEXT("parent"), Parent) && !Parent.IsEmpty()) { continue; }
				bool bStandIn = false;
				Obj->TryGetBoolField(TEXT("standIn"), bStandIn);
				if (bStandIn) { continue; }
				FString Id;
				if (!Obj->TryGetStringField(TEXT("id"), Id) || Id.IsEmpty() || Id == TEXT("Truck")) { continue; }
				Plan.Roots.Add(FName(*Id));
			}
		}
	}

	bool LotIsBuilt(const AMJGameMode* Game, const FParcel& Lot)
	{
		if (!Game || !Game->Mission || Lot.bStandIn || Lot.bUnderground || Lot.Tier > SolidTierMax) { return false; }
		bool bHasBuild = false;
		bool bBuildsUp = true;
		bool bAnything = false;
		for (const FString& Id : Lot.Things)
		{
			const int32 Build = BuildIndexOf(Id);
			if (Build != INDEX_NONE)
			{
				bHasBuild = true;
				if (!Game->Mission->Facts.IsBuilt(Build)) { bBuildsUp = false; }
			}
			else if (const AMJThing* Thing = Game->Thing(FName(*Id)))
			{
				if (!Thing->IsHidden()) { bAnything = true; }
			}
		}
		return bHasBuild ? bBuildsUp : bAnything;
	}

	void AddRect(TArray<FPlanPoint>& Out, float North, float East, float Yaw, float W, float H)
	{
		const float HalfH = H * 0.5f;
		const float HalfW = W * 0.5f;
		Out.Add(Rotated(North, East, Yaw, HalfH, -HalfW));
		Out.Add(Rotated(North, East, Yaw, HalfH, HalfW));
		Out.Add(Rotated(North, East, Yaw, -HalfH, HalfW));
		Out.Add(Rotated(North, East, Yaw, -HalfH, -HalfW));
	}

	void AddRing(TArray<FPlanPoint>& Out, float North, float East, float Radius, int32 Steps, float YawDeg)
	{
		for (int32 Step = 0; Step < Steps; ++Step)
		{
			const float Angle = FMath::DegreesToRadians(YawDeg + 360.0f * Step / static_cast<float>(Steps));
			FPlanPoint Point;
			Point.North = North + Radius * FMath::Cos(Angle);
			Point.East = East + Radius * FMath::Sin(Angle);
			Out.Add(Point);
		}
	}

	void DrawLot(const FMJPainter& Q, const FMapFrame& Frame, const FParcel& Lot, bool bSolid)
	{
		const bool bDash = !bSolid;
		const float Alpha = bSolid ? BuiltAlpha : (Lot.bUnderground ? UndergroundAlpha : PlannedAlpha);
		const FLinearColor Colour = WithAlpha(bSolid ? InkWhite : InkCyan, Alpha);
		const float Weight = bSolid ? BuiltWeight : PlanWeight;
		TArray<FPlanPoint> Points;
		if (Lot.Shape == TEXT("circle"))
		{
			AddRing(Points, Lot.North, Lot.East, 0.5f * FMath::Min(Lot.W, Lot.H), RingSteps, 0.0f);
		}
		else if (Lot.Shape == TEXT("octagon"))
		{
			const float Radius = 0.5f * FMath::Min(Lot.W, Lot.H) / OctagonCos;
			AddRing(Points, Lot.North, Lot.East, Radius, OctagonSteps, Lot.Yaw);
		}
		else
		{
			AddRect(Points, Lot.North, Lot.East, Lot.Yaw, Lot.W, Lot.H);
			if (Lot.Shape == TEXT("pad"))
			{
				Stroke(Q, Frame, Points, true, bDash, Colour, Weight);
				Points.Reset();
				AddRing(Points, Lot.North, Lot.East, PadRing * FMath::Min(Lot.W, Lot.H), RingSteps, 0.0f);
			}
		}
		Stroke(Q, Frame, Points, true, bDash, Colour, Weight);
	}

	void DrawTag(const FMJPainter& Q, const FMapFrame& Frame, const FVector2D& At, const FString& Text, const FLinearColor& Colour)
	{
		if (Text.IsEmpty() || !Frame.Inside(At)) { return; }
		const FVector2D Extent = Q.Measure(Text, 0, LabelSize);
		float X = At.X + LabelOffsetPx;
		if (X + Extent.X > Frame.Max.X - 4.0f) { X = At.X - LabelOffsetPx - Extent.X; }
		const float Y = FMath::Max(Frame.Min.Y, At.Y - Extent.Y * 0.5f);
		Q.Text(FVector2D(X, Y), Text, 0, LabelSize, Colour);
	}

	FString MarkerName(const FString& Id)
	{
		if (Id == TEXT("Capsule")) { return MJ::S(TEXT("place.capsule")); }
		if (Id == TEXT("Wreck")) { return MJ::S(TEXT("place.wreck")); }
		if (Id == TEXT("ReturnShip")) { return MJ::S(TEXT("place.returnship")); }
		if (Id == TEXT("CargoShip")) { return MJ::S(TEXT("map.ship")); }
		if (Id.StartsWith(TEXT("Rocket"))) { return MJ::S(TEXT("map.rocket")); }
		if (Id == TEXT("Probe2028")) { return MJ::S(TEXT("place.probe2028")); }
		if (Id == TEXT("Cabin")) { return MJ::S(TEXT("map.cabin")); }
		if (Id == TEXT("Drill1")) { return MJ::S(TEXT("place.drill1")); }
		if (Id == TEXT("Drill2")) { return MJ::S(TEXT("place.drill2")); }
		if (Id.StartsWith(TEXT("Drill"))) { return MJ::S(TEXT("map.drill")); }
		if (Id == TEXT("Refinery1")) { return MJ::S(TEXT("place.refinery1")); }
		if (Id == TEXT("Refinery2")) { return MJ::S(TEXT("place.refinery2")); }
		if (Id.StartsWith(TEXT("Refinery"))) { return MJ::S(TEXT("map.refinery")); }
		const FString BuildKey = FString(TEXT("build.")) + Id;
		if (MJ::Has(BuildKey)) { return MJ::S(BuildKey); }
		return FString();
	}

	enum class EMark : uint8 { None, Rocket, Ship, Capsule, Wreck, Poi, Building };

	EMark MarkOf(const FString& Id)
	{
		if (Id == TEXT("Capsule")) { return EMark::Capsule; }
		if (Id == TEXT("Wreck")) { return EMark::Wreck; }
		if (Id == TEXT("ReturnShip") || Id == TEXT("CargoShip")) { return EMark::Ship; }
		if (Id.StartsWith(TEXT("Rocket"))) { return EMark::Rocket; }
		if (Id == TEXT("Probe2028") || Id == TEXT("Cabin")) { return EMark::Poi; }
		if (Id.StartsWith(TEXT("Drill")) || Id.StartsWith(TEXT("Refinery"))) { return EMark::Poi; }
		if (BuildIndexOf(Id) != INDEX_NONE) { return EMark::Building; }
		return EMark::None;
	}

	void DrawArrowHead(const FMJPainter& Q, const FMapFrame& Frame, const FVector2D& At, float Yaw, float Length, const FLinearColor& Colour)
	{
		const FVector2D Tip = At + MarkOffset(Length, 0.0f, Yaw);
		const FVector2D Left = At + MarkOffset(-Length * 0.45f, Length * 0.38f, Yaw);
		const FVector2D Right = At + MarkOffset(-Length * 0.45f, -Length * 0.38f, Yaw);
		Solid(Q, Left, Tip, Colour, BuiltWeight, Frame.Min, Frame.Max);
		Solid(Q, Right, Tip, Colour, BuiltWeight, Frame.Min, Frame.Max);
		Solid(Q, Left, Right, Colour, BuiltWeight, Frame.Min, Frame.Max);
	}

	void DrawMark(const FMJPainter& Q, const FMapFrame& Frame, EMark Kind, const FVector2D& At, float Yaw, const FLinearColor& Colour)
	{
		if (Kind == EMark::Rocket || Kind == EMark::Ship)
		{
			DrawArrowHead(Q, Frame, At, Yaw, Kind == EMark::Ship ? MarkPx + 3.0f : MarkPx + 1.0f, Colour);
			return;
		}
		if (Kind == EMark::Capsule)
		{
			TArray<FVector2D> Poly;
			for (int32 Step = 0; Step < 12; ++Step)
			{
				const float Angle = 2.0f * PI * Step / 12.0f;
				Poly.Add(At + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * MarkPx);
			}
			for (int32 Step = 0; Step < Poly.Num(); ++Step)
			{
				Solid(Q, Poly[Step], Poly[(Step + 1) % Poly.Num()], Colour, BuiltWeight, Frame.Min, Frame.Max);
			}
			return;
		}
		if (Kind == EMark::Wreck)
		{
			Solid(Q, At + FVector2D(-MarkPx, -MarkPx), At + FVector2D(MarkPx, MarkPx), Colour, BuiltWeight, Frame.Min, Frame.Max);
			Solid(Q, At + FVector2D(-MarkPx, MarkPx), At + FVector2D(MarkPx, -MarkPx), Colour, BuiltWeight, Frame.Min, Frame.Max);
			return;
		}
		if (Kind == EMark::Poi)
		{
			TArray<FVector2D> Diamond;
			Diamond.Add(At + FVector2D(0.0f, -MarkPx));
			Diamond.Add(At + FVector2D(MarkPx, 0.0f));
			Diamond.Add(At + FVector2D(0.0f, MarkPx));
			Diamond.Add(At + FVector2D(-MarkPx, 0.0f));
			for (int32 Step = 0; Step < Diamond.Num(); ++Step)
			{
				Solid(Q, Diamond[Step], Diamond[(Step + 1) % Diamond.Num()], Colour, BuiltWeight, Frame.Min, Frame.Max);
			}
			return;
		}
		if (Kind == EMark::Building)
		{
			TArray<FVector2D> Box;
			Box.Add(At + MarkOffset(MarkPx, -MarkPx, Yaw));
			Box.Add(At + MarkOffset(MarkPx, MarkPx, Yaw));
			Box.Add(At + MarkOffset(-MarkPx, MarkPx, Yaw));
			Box.Add(At + MarkOffset(-MarkPx, -MarkPx, Yaw));
			for (int32 Step = 0; Step < Box.Num(); ++Step)
			{
				Solid(Q, Box[Step], Box[(Step + 1) % Box.Num()], Colour, BuiltWeight, Frame.Min, Frame.Max);
			}
		}
	}

	float LegendLine(const FMJPainter& Q, float X, float Y, const FString& Words, int32 Swatch)
	{
		const FVector2D At(X, Y + 4.0f);
		const FLinearColor Colour = InkCyan;
		if (Swatch == 0)
		{
			Solid(Q, At + FVector2D(2.0f, SwatchPx), At + FVector2D(SwatchPx * 0.5f, 0.0f), Colour, BuiltWeight, At, At + FVector2D(200.0f, 40.0f));
			Solid(Q, At + FVector2D(SwatchPx - 2.0f, SwatchPx), At + FVector2D(SwatchPx * 0.5f, 0.0f), Colour, BuiltWeight, At, At + FVector2D(200.0f, 40.0f));
		}
		else if (Swatch == 1)
		{
			Solid(Q, At, At + FVector2D(SwatchPx, 0.0f), Colour, BuiltWeight, At - FVector2D(2.0f, 2.0f), At + FVector2D(SwatchPx + 2.0f, SwatchPx));
			Solid(Q, At + FVector2D(SwatchPx, 0.0f), At + FVector2D(SwatchPx, SwatchPx * 0.7f), Colour, BuiltWeight, At - FVector2D(2.0f, 2.0f), At + FVector2D(SwatchPx + 2.0f, SwatchPx));
			Solid(Q, At + FVector2D(SwatchPx, SwatchPx * 0.7f), At + FVector2D(0.0f, SwatchPx * 0.7f), Colour, BuiltWeight, At - FVector2D(2.0f, 2.0f), At + FVector2D(SwatchPx + 2.0f, SwatchPx));
			Solid(Q, At + FVector2D(0.0f, SwatchPx * 0.7f), At, Colour, BuiltWeight, At - FVector2D(2.0f, 2.0f), At + FVector2D(SwatchPx + 2.0f, SwatchPx));
		}
		else if (Swatch == 2)
		{
			const FVector2D Tip = At + FVector2D(SwatchPx * 0.5f, 0.0f);
			Solid(Q, At + FVector2D(0.0f, SwatchPx), Tip, Colour, BuiltWeight, At - FVector2D(2.0f, 2.0f), At + FVector2D(SwatchPx + 4.0f, SwatchPx + 2.0f));
			Solid(Q, At + FVector2D(SwatchPx, SwatchPx), Tip, Colour, BuiltWeight, At - FVector2D(2.0f, 2.0f), At + FVector2D(SwatchPx + 4.0f, SwatchPx + 2.0f));
		}
		else if (Swatch == 3)
		{
			for (int32 Step = 0; Step < 8; ++Step)
			{
				const float A0 = 2.0f * PI * Step / 8.0f;
				const float A1 = 2.0f * PI * (Step + 1) / 8.0f;
				const FVector2D C = At + FVector2D(SwatchPx * 0.5f, SwatchPx * 0.45f);
				Solid(Q, C + FVector2D(FMath::Cos(A0), FMath::Sin(A0)) * (SwatchPx * 0.45f), C + FVector2D(FMath::Cos(A1), FMath::Sin(A1)) * (SwatchPx * 0.45f), Colour, BuiltWeight, At - FVector2D(4.0f, 4.0f), At + FVector2D(SwatchPx + 4.0f, SwatchPx + 4.0f));
			}
		}
		else if (Swatch == 4)
		{
			Solid(Q, At, At + FVector2D(SwatchPx, SwatchPx), Colour, BuiltWeight, At - FVector2D(2.0f, 2.0f), At + FVector2D(SwatchPx + 2.0f, SwatchPx + 2.0f));
			Solid(Q, At + FVector2D(0.0f, SwatchPx), At + FVector2D(SwatchPx, 0.0f), Colour, BuiltWeight, At - FVector2D(2.0f, 2.0f), At + FVector2D(SwatchPx + 2.0f, SwatchPx + 2.0f));
		}
		else if (Swatch == 5)
		{
			const FVector2D C = At + FVector2D(SwatchPx * 0.5f, SwatchPx * 0.5f);
			Solid(Q, C + FVector2D(0.0f, -SwatchPx * 0.5f), C + FVector2D(SwatchPx * 0.5f, 0.0f), Colour, BuiltWeight, At - FVector2D(2.0f, 2.0f), At + FVector2D(SwatchPx + 2.0f, SwatchPx + 2.0f));
			Solid(Q, C + FVector2D(SwatchPx * 0.5f, 0.0f), C + FVector2D(0.0f, SwatchPx * 0.5f), Colour, BuiltWeight, At - FVector2D(2.0f, 2.0f), At + FVector2D(SwatchPx + 2.0f, SwatchPx + 2.0f));
			Solid(Q, C + FVector2D(0.0f, SwatchPx * 0.5f), C + FVector2D(-SwatchPx * 0.5f, 0.0f), Colour, BuiltWeight, At - FVector2D(2.0f, 2.0f), At + FVector2D(SwatchPx + 2.0f, SwatchPx + 2.0f));
			Solid(Q, C + FVector2D(-SwatchPx * 0.5f, 0.0f), C + FVector2D(0.0f, -SwatchPx * 0.5f), Colour, BuiltWeight, At - FVector2D(2.0f, 2.0f), At + FVector2D(SwatchPx + 2.0f, SwatchPx + 2.0f));
		}
		else if (Swatch == 6)
		{
			Solid(Q, At + FVector2D(0.0f, SwatchPx * 0.45f), At + FVector2D(SwatchPx, SwatchPx * 0.45f), InkWhite, BuiltWeight, At - FVector2D(2.0f, 2.0f), At + FVector2D(SwatchPx + 2.0f, SwatchPx));
		}
		else if (Swatch == 7)
		{
			Dash(Q, At + FVector2D(0.0f, SwatchPx * 0.45f), At + FVector2D(SwatchPx + 4.0f, SwatchPx * 0.45f), InkCyan, PlanWeight, At - FVector2D(2.0f, 2.0f), At + FVector2D(SwatchPx + 8.0f, SwatchPx));
		}
		else if (Swatch == 8)
		{
			Solid(Q, At + FVector2D(0.0f, SwatchPx * 0.45f), At + FVector2D(SwatchPx, SwatchPx * 0.45f), WithAlpha(InkWhite, RoadTier1Alpha), PlanWeight, At - FVector2D(2.0f, 2.0f), At + FVector2D(SwatchPx + 2.0f, SwatchPx));
		}
		else
		{
			Q.Box(At, FVector2D(SwatchPx, SwatchPx * 0.7f), WithAlpha(InkCyan, 0.35f));
		}
		Q.Text(FVector2D(X + SwatchPx + 12.0f, Y), Words, 0, LegendSize, InkWhite);
		return Y + LegendRowPx;
	}

	void DrawScale(const FMJPainter& Q, const FMapFrame& Frame)
	{
		const float Bar = ScaleMetres * Frame.PxPerM;
		const FVector2D Origin(Frame.Min.X + ScaleInsetPx, Frame.Max.Y - ScaleInsetPx);
		const FVector2D End = Origin + FVector2D(Bar, 0.0f);
		Solid(Q, Origin, End, InkWhite, BuiltWeight, Frame.Min, Frame.Max);
		Solid(Q, Origin, Origin + FVector2D(0.0f, -ScaleTickPx), InkWhite, BuiltWeight, Frame.Min, Frame.Max);
		Solid(Q, End, End + FVector2D(0.0f, -ScaleTickPx), InkWhite, BuiltWeight, Frame.Min, Frame.Max);
		const FString Words = MJ::TF(TEXT("map.scale"), { FString::FromInt(static_cast<int32>(ScaleMetres)) }).ToString();
		Q.Text(Origin + FVector2D(0.0f, -ScaleTickPx - LabelSize - 2.0f), Words, 0, LabelSize, InkWhite);
	}

	void DrawNorth(const FMJPainter& Q, const FMapFrame& Frame)
	{
		const FVector2D Tip(Frame.Max.X - ArrowInsetPx, Frame.Min.Y + ArrowInsetPx);
		const FVector2D Base = Tip + FVector2D(0.0f, NorthArrowPx);
		Solid(Q, Base, Tip, InkWhite, BuiltWeight, Frame.Min, Frame.Max);
		Solid(Q, Tip, Tip + FVector2D(-5.0f, 7.0f), InkWhite, BuiltWeight, Frame.Min, Frame.Max);
		Solid(Q, Tip, Tip + FVector2D(5.0f, 7.0f), InkWhite, BuiltWeight, Frame.Min, Frame.Max);
		Q.Text(Tip + FVector2D(8.0f, -2.0f), MJ::S(TEXT("map.north")), 2, LegendSize, InkWhite);
	}

	void DrawStorm(const FMJPainter& Q, const FMapFrame& Frame, const AMJGameMode* Game)
	{
		const EMJWeather Weather = Game->Weather();
		const bool bOn = Weather == EMJWeather::Approaching || Weather == EMJWeather::Storm || Weather == EMJWeather::After;
		if (!bOn) { return; }
		float Wash = Weather == EMJWeather::Storm ? WashStorm : (Weather == EMJWeather::Approaching ? WashApproaching : WashAfter);
		Wash += WashFromAmount * Game->StormAmount();
		Q.Box(Frame.Min, Frame.Max - Frame.Min, WithAlpha(InkCyan, Wash));
		const float Rad = FMath::DegreesToRadians(Plan.StormFromDeg);
		const float CosA = FMath::Cos(Rad);
		const float SinA = FMath::Sin(Rad);
		const FVector2D Rim = Frame.ToPx(Plan.CentreNorth + CosA * Plan.SiteRadius, Plan.CentreEast + SinA * Plan.SiteRadius);
		const FVector2D Inward = Frame.ToPx(Plan.CentreNorth + CosA * Plan.SiteRadius * StormRim, Plan.CentreEast + SinA * Plan.SiteRadius * StormRim);
		Solid(Q, Rim, Inward, InkWhite, BuiltWeight, Frame.Min, Frame.Max);
		const FVector2D Dir = (Inward - Rim).GetSafeNormal();
		const FVector2D Side(-Dir.Y, Dir.X);
		Solid(Q, Inward, Inward - Dir * 8.0f + Side * 4.0f, InkWhite, BuiltWeight, Frame.Min, Frame.Max);
		Solid(Q, Inward, Inward - Dir * 8.0f - Side * 4.0f, InkWhite, BuiltWeight, Frame.Min, Frame.Max);
		DrawTag(Q, Frame, Inward, MJ::S(TEXT("map.storm")), InkWhite);
	}
}

void MJMap::Toggle()
{
	if (bMapOpen) { Close(); return; }
	bMapOpen = true;
	UE_LOG(LogMJ, Log, TEXT("Map: open"));
}

void MJMap::Close()
{
	if (!bMapOpen) { return; }
	bMapOpen = false;
	UE_LOG(LogMJ, Log, TEXT("Map: closed"));
}

bool MJMap::IsOpen()
{
	return bMapOpen;
}

void MJMap::Paint(const FMJPainter& P, UWorld* World)
{
	if (!bMapOpen) { return; }
	AMJGameMode* Game = World ? World->GetAuthGameMode<AMJGameMode>() : nullptr;
	if (!Game || Game->App() != EMJApp::Playing || MJMovie::IsOpen())
	{
		Close();
		return;
	}
	EnsurePlan();

	FMJPainter Q = P;
	++Q.Layer;
	Q.Box(FVector2D::ZeroVector, Q.Size, Navy);

	const float MapSide = FMath::Max(120.0f, FMath::Min(Q.Size.Y - MapTopPx - HintBandPx - BottomPx, Q.Size.X - EdgePx * 2.0f - LegendGapPx - LegendWPx));
	FMapFrame Frame;
	Frame.Min = FVector2D(EdgePx, MapTopPx);
	Frame.Max = Frame.Min + FVector2D(MapSide, MapSide);
	Frame.Centre = (Frame.Min + Frame.Max) * 0.5f;
	Frame.CentreNorth = Plan.CentreNorth;
	Frame.CentreEast = Plan.CentreEast;
	Frame.PxPerM = (MapSide * ViewMargin) / (Plan.SiteRadius * 2.0f);

	Q.Box(Frame.Min, Frame.Max - Frame.Min, Panel);

	const float HalfM = (MapSide * 0.5f) / Frame.PxPerM;
	float NorthLine = FMath::CeilToFloat((Plan.CentreNorth - HalfM) / GridMetres) * GridMetres;
	for (; NorthLine <= Plan.CentreNorth + HalfM; NorthLine += GridMetres)
	{
		const float Y = Frame.Centre.Y + (Plan.CentreNorth - NorthLine) * Frame.PxPerM;
		if (Y < Frame.Min.Y - 0.5f || Y > Frame.Max.Y + 0.5f) { continue; }
		Q.Lines({ FVector2D(Frame.Min.X, Y), FVector2D(Frame.Max.X, Y) }, GridInk, GridWeight);
	}
	float EastLine = FMath::CeilToFloat((Plan.CentreEast - HalfM) / GridMetres) * GridMetres;
	for (; EastLine <= Plan.CentreEast + HalfM; EastLine += GridMetres)
	{
		const float X = Frame.Centre.X + (EastLine - Plan.CentreEast) * Frame.PxPerM;
		if (X < Frame.Min.X - 0.5f || X > Frame.Max.X + 0.5f) { continue; }
		Q.Lines({ FVector2D(X, Frame.Min.Y), FVector2D(X, Frame.Max.Y) }, GridInk, GridWeight);
	}

	TArray<FPlanPoint> SiteRing;
	AddRing(SiteRing, Plan.CentreNorth, Plan.CentreEast, Plan.SiteRadius, RingSteps, 0.0f);
	Stroke(Q, Frame, SiteRing, true, true, WithAlpha(InkCyan, 0.35f), PlanWeight);

	for (const FRoad& Road : Plan.Roads)
	{
		const float Alpha = Road.bRoad ? (Road.Tier <= SolidTierMax ? RoadTier1Alpha : RoadLaterAlpha) : OtherLineAlpha;
		const bool bDash = !Road.bRoad || Road.Tier > SolidTierMax;
		Stroke(Q, Frame, Road.Points, false, bDash, WithAlpha(Road.bRoad ? InkWhite : InkCyan, Alpha), PlanWeight);
	}

	if (Game->Mission)
	{
		for (const FParcel& Lot : Plan.Parcels)
		{
			DrawLot(Q, Frame, Lot, LotIsBuilt(Game, Lot));
		}
	}

	Solid(Q, Frame.Min, FVector2D(Frame.Max.X, Frame.Min.Y), WithAlpha(InkCyan, 0.85f), FrameWeight, Frame.Min - FVector2D(2.0f, 2.0f), Frame.Max + FVector2D(2.0f, 2.0f));
	Solid(Q, FVector2D(Frame.Max.X, Frame.Min.Y), Frame.Max, WithAlpha(InkCyan, 0.85f), FrameWeight, Frame.Min - FVector2D(2.0f, 2.0f), Frame.Max + FVector2D(2.0f, 2.0f));
	Solid(Q, Frame.Max, FVector2D(Frame.Min.X, Frame.Max.Y), WithAlpha(InkCyan, 0.85f), FrameWeight, Frame.Min - FVector2D(2.0f, 2.0f), Frame.Max + FVector2D(2.0f, 2.0f));
	Solid(Q, FVector2D(Frame.Min.X, Frame.Max.Y), Frame.Min, WithAlpha(InkCyan, 0.85f), FrameWeight, Frame.Min - FVector2D(2.0f, 2.0f), Frame.Max + FVector2D(2.0f, 2.0f));

	DrawStorm(Q, Frame, Game);

	for (const FName& RootId : Plan.Roots)
	{
		const AMJThing* Thing = Game->Thing(RootId);
		if (!Thing || Thing->IsHidden()) { continue; }
		const FString Id = RootId.ToString();
		const EMark Kind = MarkOf(Id);
		if (Kind == EMark::None) { continue; }
		if (Kind == EMark::Building)
		{
			const int32 Build = BuildIndexOf(Id);
			if (Build == INDEX_NONE || !Game->Mission || !Game->Mission->Facts.IsBuilt(Build)) { continue; }
			const float HalfMBuilding = FMath::Clamp(Thing->Footprint() / CmPerM, MinBuildingM, MaxBuildingM * 0.5f);
			TArray<FPlanPoint> Foot;
			AddRect(Foot, Thing->GetActorLocation().X / CmPerM, Thing->GetActorLocation().Y / CmPerM, Thing->GetActorRotation().Yaw, HalfMBuilding * 2.0f, HalfMBuilding * 2.0f);
			Stroke(Q, Frame, Foot, true, false, InkWhite, BuiltWeight);
		}
		const FVector Loc = Thing->GetActorLocation();
		const FVector2D At = Frame.ToPx(Loc.X / CmPerM, Loc.Y / CmPerM);
		const FLinearColor Colour = (Kind == EMark::Building || Kind == EMark::Ship || Kind == EMark::Capsule) ? InkWhite : InkCyan;
		DrawMark(Q, Frame, Kind, At, Thing->GetActorRotation().Yaw, Colour);
		const float Wide = Kind == EMark::Building ? Thing->Footprint() / CmPerM * 2.0f * Frame.PxPerM : LabelMinPx;
		if (Kind != EMark::Building || Wide >= LabelMinPx)
		{
			DrawTag(Q, Frame, At, MarkerName(Id), Colour);
		}
	}

	if (const AMJTruck* Truck = Game->GetTruck())
	{
		const FVector Loc = Truck->GetActorLocation();
		const FVector2D At = Frame.ToPx(Loc.X / CmPerM, Loc.Y / CmPerM);
		const float Yaw = Truck->GetActorRotation().Yaw;
		TArray<FVector2D> Body;
		Body.Add(At + MarkOffset(MarkPx * 1.3f, -MarkPx * 0.7f, Yaw));
		Body.Add(At + MarkOffset(MarkPx * 1.3f, MarkPx * 0.7f, Yaw));
		Body.Add(At + MarkOffset(-MarkPx * 1.1f, MarkPx * 0.7f, Yaw));
		Body.Add(At + MarkOffset(-MarkPx * 1.1f, -MarkPx * 0.7f, Yaw));
		for (int32 Step = 0; Step < Body.Num(); ++Step)
		{
			Solid(Q, Body[Step], Body[(Step + 1) % Body.Num()], InkCyan, BuiltWeight, Frame.Min, Frame.Max);
		}
		DrawTag(Q, Frame, At, MJ::S(TEXT("map.truck")), InkCyan);
	}

	if (const AMJPlayerController* PC = Game->Player())
	{
		FVector Loc = FVector::ZeroVector;
		bool bHave = false;
		if (PC->Mode() == EMJPlayerMode::Truck && PC->DrivenTruck())
		{
			Loc = PC->DrivenTruck()->GetActorLocation();
			bHave = true;
		}
		else if (const APawn* Body = PC->GetPawn())
		{
			Loc = Body->GetActorLocation();
			bHave = true;
		}
		if (bHave)
		{
			FVector2D At = Frame.ToPx(Loc.X / CmPerM, Loc.Y / CmPerM);
			At.X = FMath::Clamp(At.X, Frame.Min.X + 10.0f, Frame.Max.X - 10.0f);
			At.Y = FMath::Clamp(At.Y, Frame.Min.Y + 10.0f, Frame.Max.Y - 10.0f);
			DrawArrowHead(Q, Frame, At, PC->GetControlRotation().Yaw, YouArrowPx, InkWhite);
			DrawTag(Q, Frame, At, MJ::S(TEXT("map.you")), InkWhite);
		}
	}

	DrawScale(Q, Frame);
	DrawNorth(Q, Frame);

	const float LegendX = Frame.Max.X + LegendGapPx;
	Q.Text(FVector2D(Frame.Min.X, 10.0f), MJ::S(TEXT("map.title")), 2, TitleSize, InkWhite);
	float LegendY = Frame.Min.Y;
	Q.Text(FVector2D(LegendX, LegendY), MJ::S(TEXT("map.legend")), 2, TitleSize, InkCyan);
	LegendY += 32.0f;
	LegendY = LegendLine(Q, LegendX, LegendY, MJ::S(TEXT("map.you")), 0);
	LegendY = LegendLine(Q, LegendX, LegendY, MJ::S(TEXT("map.truck")), 1);
	LegendY = LegendLine(Q, LegendX, LegendY, MJ::S(TEXT("map.rocket")), 2);
	LegendY = LegendLine(Q, LegendX, LegendY, MJ::S(TEXT("map.capsule")), 3);
	LegendY = LegendLine(Q, LegendX, LegendY, MJ::S(TEXT("map.wreck")), 4);
	LegendY = LegendLine(Q, LegendX, LegendY, MJ::S(TEXT("map.poi")), 5);
	LegendY = LegendLine(Q, LegendX, LegendY, MJ::S(TEXT("map.building")), 1);
	LegendY = LegendLine(Q, LegendX, LegendY, MJ::S(TEXT("map.built")), 6);
	LegendY = LegendLine(Q, LegendX, LegendY, MJ::S(TEXT("map.planned")), 7);
	LegendY = LegendLine(Q, LegendX, LegendY, MJ::S(TEXT("map.road")), 8);
	LegendLine(Q, LegendX, LegendY, MJ::S(TEXT("map.storm")), 9);

	const FString Hint = MJ::TF(TEXT("map.hint"), { MJ::KeyLabel(TEXT("Map")), MJ::KeyLabel(TEXT("Pause")) }).ToString();
	Q.Text(FVector2D(Frame.Min.X, Frame.Max.Y + 8.0f), Hint, 0, HintSize, WithAlpha(InkWhite, 0.8f));
}
