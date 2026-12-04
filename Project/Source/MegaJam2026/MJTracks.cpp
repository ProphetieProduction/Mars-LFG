#include "MJTracks.h"
#include "MJCore.h"
#include "Engine/World.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "LandscapeProxy.h"
#include "TextureResource.h"
#include "RenderingThread.h"
#include "RHICommandList.h"

namespace
{
	const FLinearColor Untouched(0.5f, 0.5f, 0.5f, 1.0f); // red = sand height / MaxCm

	int32 FloorDiv(int32 A, int32 B) { return A >= 0 ? A / B : -((-A + B - 1) / B); }
	int32 Wrap(int32 A, int32 N) { return ((A % N) + N) % N; }

	FIntPoint CellOf(const FVector2D& World)
	{
		return FIntPoint(FMath::FloorToInt(World.X / UMJTracks::TexelCm), FMath::FloorToInt(World.Y / UMJTracks::TexelCm));
	}
	FIntPoint TileOf(const FIntPoint& Cell)
	{
		return FIntPoint(FloorDiv(Cell.X, UMJTracks::TileCells), FloorDiv(Cell.Y, UMJTracks::TileCells));
	}
	int32 TileIndex(const FIntPoint& WorldTile)
	{
		return Wrap(WorldTile.X, UMJTracks::Tiles) + Wrap(WorldTile.Y, UMJTracks::Tiles) * UMJTracks::Tiles;
	}
	const FIntPoint Nobody(MAX_int32, MAX_int32);
}

void UMJTracks::Start(UWorld* InWorld)
{
	World = InWorld;
	Target = LoadObject<UTextureRenderTarget2D>(nullptr, TEXT("/Game/Site/Ground/RT_Tracks.RT_Tracks"));
	if (!Target)
	{
		UE_LOG(LogMJ, Error, TEXT("Tracks: the map is missing (run Outils/Terrain/make_landscape.py)"));
		return;
	}
	Height.Init(RestCm, Texels * Texels);
	Owner.Init(Nobody, Tiles * Tiles);
	Active.Init(0, Tiles * Tiles);
	Dirty.Init(0, Tiles * Tiles);
	Centre = Nobody;
	FillDebt = FillClock = 0.0f;
	Stamped = 0;
	UKismetRenderingLibrary::ClearRenderTarget2D(InWorld, Target, Untouched);
	UE_LOG(LogMJ, Log, TEXT("Tracks: %d cm of sand, a grid of %d x %d cells of %.0f cm around the camera"), (int32)RestCm, Texels, Texels, TexelCm);
}

void UMJTracks::ResetTile(int32 Index, const FIntPoint& NewOwner)
{
	if (Active[Index])
	{
		const int32 X0 = (Index % Tiles) * TileCells, Y0 = (Index / Tiles) * TileCells;
		for (int32 Y = 0; Y < TileCells; ++Y)
		{
			float* Row = &Height[(Y0 + Y) * Texels + X0];
			for (int32 X = 0; X < TileCells; ++X) { Row[X] = RestCm; }
		}
		Active[Index] = 0;
		Dirty[Index] = 1;
	}
	Owner[Index] = NewOwner;
}

float* UMJTracks::CellFor(const FIntPoint& WorldCell)
{
	const FIntPoint Tile = TileOf(WorldCell);
	const int32 Index = TileIndex(Tile);
	if (Owner[Index] != Tile) { ResetTile(Index, Tile); }
	Active[Index] = 1;
	Dirty[Index] = 1;
	return &Height[Wrap(WorldCell.Y, Texels) * Texels + Wrap(WorldCell.X, Texels)];
}

const float* UMJTracks::FindCell(const FIntPoint& WorldCell) const
{
	if (Height.Num() == 0) { return nullptr; }
	const FIntPoint Tile = TileOf(WorldCell);
	if (Owner[TileIndex(Tile)] != Tile) { return nullptr; }
	return &Height[Wrap(WorldCell.Y, Texels) * Texels + Wrap(WorldCell.X, Texels)];
}

bool UMJTracks::IsSandy(const FVector& At) const
{
	UWorld* W = World.Get();
	if (!W) { return false; }
	// Straight down to what is under it; what moves (the truck itself, a robot) is looked through, a stone is not sand.
	FCollisionQueryParams Params(TEXT("MJSandy"), false);
	for (int32 Try = 0; Try < 4; ++Try)
	{
		FHitResult Hit;
		if (!W->LineTraceSingleByObjectType(Hit, At + FVector(0, 0, 60.0f), At - FVector(0, 0, 400.0f), FCollisionObjectQueryParams(ECC_WorldStatic), Params))
		{
			return false;
		}
		const AActor* Actor = Hit.GetActor();
		if (Actor && !Actor->IsA<ALandscapeProxy>() && Hit.GetComponent() && Hit.GetComponent()->Mobility == EComponentMobility::Movable)
		{
			Params.AddIgnoredActor(Actor);
			continue;
		}
		return Actor && Actor->IsA<ALandscapeProxy>() && Hit.ImpactNormal.Z > 0.85f;
	}
	return false;
}

void UMJTracks::Dig(const FVector2D& At, float Yaw, float HalfLength, float HalfWidth, bool bRound, float DepthCm)
{
	if (!Target || Height.Num() == 0 || Centre == Nobody) { return; }
	// Only inside the grid's window around the camera (a far stamp would land on the tiles of a near place).
	const FIntPoint Here = TileOf(CellOf(At));
	if (FMath::Abs(Here.X - Centre.X) > Tiles / 2 - 2 || FMath::Abs(Here.Y - Centre.Y) > Tiles / 2 - 2) { return; }

	const FVector2D Dir(FMath::Cos(FMath::DegreesToRadians(Yaw)), FMath::Sin(FMath::DegreesToRadians(Yaw)));
	const float Reach = FMath::Sqrt(HalfLength * HalfLength + HalfWidth * HalfWidth);
	const FIntPoint Lo = CellOf(At - FVector2D(Reach, Reach)), Hi = CellOf(At + FVector2D(Reach, Reach));
	// The middle is dug (a parabola, deepest at the centre); what comes out is pushed into the rim, a berm.
	constexpr float Core = 0.62f;
	float Removed = 0.0f, Weights = 0.0f;
	TArray<TPair<float*, float>, TInlineAllocator<512>> Rim;
	for (int32 Y = Lo.Y; Y <= Hi.Y; ++Y)
	{
		for (int32 X = Lo.X; X <= Hi.X; ++X)
		{
			const FVector2D D = FVector2D((X + 0.5f) * TexelCm, (Y + 0.5f) * TexelCm) - At;
			const float Along = static_cast<float>(FVector2D::DotProduct(D, Dir)), Across = static_cast<float>(FVector2D::CrossProduct(Dir, D));
			float C;
			if (bRound) { C = FMath::Sqrt(FMath::Square(Along / HalfLength) + FMath::Square(Across / HalfWidth)); }
			else { if (FMath::Abs(Along) > HalfLength) { continue; } C = FMath::Abs(Across) / HalfWidth; }
			if (C >= 1.0f) { continue; }
			float* H = CellFor(FIntPoint(X, Y));
			if (C < Core)
			{
				const float Floor = FMath::Max(0.0f, RestCm - DepthCm * (1.0f - FMath::Square(C / Core)));
				if (*H > Floor) { Removed += *H - Floor; *H = Floor; }
			}
			else
			{
				const float W = FMath::Clamp(1.0f - FMath::Square((C - 0.8f) / 0.2f), 0.0f, 1.0f);
				if (W > 0.0f) { Rim.Emplace(H, W); Weights += W; }
			}
		}
	}
	if (Removed > 0.0f && Weights > 0.0f)
	{
		// Some of it packs down; the berm stands no higher than six tenths of the depth over the untouched sand.
		const float Cap = FMath::Min(MaxCm, RestCm + 0.6f * DepthCm), Share = Removed * 0.85f / Weights;
		for (const TPair<float*, float>& R : Rim)
		{
			*R.Key = FMath::Max(*R.Key, FMath::Min(*R.Key + Share * R.Value, Cap));
		}
	}
	++Stamped;
}

void UMJTracks::Rut(const FVector& From, const FVector& To, float WidthCm, float Depth)
{
	if (!IsSandy(To)) { return; }
	const FVector2D A(From.X, From.Y), B(To.X, To.Y), Along = B - A;
	// A little overlap, so the strips join.
	Dig((A + B) * 0.5f, FMath::RadiansToDegrees(FMath::Atan2(Along.Y, Along.X)), Along.Size() * 0.5f + 12.0f, WidthCm * 0.5f, false,
		FMath::Clamp(Depth, 0.0f, 1.0f) * RestCm);
}

void UMJTracks::Print(const FVector& At, float Yaw, float LengthCm, float WidthCm, bool bDeep)
{
	if (!IsSandy(At)) { return; }
	Dig(FVector2D(At.X, At.Y), Yaw, LengthCm * 0.5f, WidthCm * 0.5f, true, (bDeep ? 1.0f : 0.9f) * RestCm);
}

bool UMJTracks::WindPick(int32 RangeTiles, FVector2D& Out) const
{
	if (Height.Num() == 0 || Centre == Nobody) { return false; }
	// The tracks near the camera, then a few random cells in one of them.
	TArray<FIntPoint, TInlineAllocator<64>> Near;
	for (int32 Y = -RangeTiles; Y <= RangeTiles; ++Y)
	{
		for (int32 X = -RangeTiles; X <= RangeTiles; ++X)
		{
			const FIntPoint Tile = Centre + FIntPoint(X, Y);
			const int32 Index = TileIndex(Tile);
			if (Active[Index] && Owner[Index] == Tile) { Near.Add(Tile); }
		}
	}
	if (Near.Num() == 0) { return false; }
	const FIntPoint Tile = Near[FMath::RandRange(0, Near.Num() - 1)];
	for (int32 Try = 0; Try < 12; ++Try)
	{
		const FIntPoint Cell = Tile * TileCells + FIntPoint(FMath::RandRange(0, TileCells - 1), FMath::RandRange(0, TileCells - 1));
		const float* H = FindCell(Cell);
		if (H && FMath::Abs(*H - RestCm) > 1.0f)
		{
			Out = FVector2D((Cell.X + 0.5f) * TexelCm, (Cell.Y + 0.5f) * TexelCm);
			return true;
		}
	}
	return false;
}

float UMJTracks::SandAt(const FVector& At) const
{
	const float* H = FindCell(CellOf(FVector2D(At.X, At.Y)));
	return H ? *H : RestCm;
}

float UMJTracks::DepthAt(const FVector& At) const
{
	return (RestCm - SandAt(At)) / RestCm;
}

void UMJTracks::Tick(float DeltaSeconds, const FVector& Focus, float FillRate)
{
	if (!Target || Height.Num() == 0)
	{
		return;
	}
	// Follow the camera: each tile holds the part of the world, within sixteen tiles of the camera's, that falls on it.
	const FIntPoint Now = TileOf(CellOf(FVector2D(Focus.X, Focus.Y)));
	if (Now != Centre)
	{
		Centre = Now;
		const FIntPoint First = Now - FIntPoint(Tiles / 2, Tiles / 2);
		for (int32 Index = 0; Index < Tiles * Tiles; ++Index)
		{
			const FIntPoint Should(First.X + Wrap(Index % Tiles - First.X, Tiles), First.Y + Wrap(Index / Tiles - First.Y, Tiles));
			if (Owner[Index] != Should) { ResetTile(Index, Should); }
		}
	}

	// The wind fills the hollows and wears the berms down, toward untouched sand; a few times a second is enough.
	FillDebt += FMath::Max(FillRate, 0.0f) * DeltaSeconds;
	FillClock += DeltaSeconds;
	if (FillClock >= 0.2f)
	{
		const float K = 1.0f - FMath::Exp(-FillDebt);
		for (int32 Index = 0; Index < Tiles * Tiles; ++Index)
		{
			if (!Active[Index]) { continue; }
			const int32 X0 = (Index % Tiles) * TileCells, Y0 = (Index / Tiles) * TileCells;
			float Most = 0.0f;
			for (int32 Y = 0; Y < TileCells; ++Y)
			{
				float* Row = &Height[(Y0 + Y) * Texels + X0];
				for (int32 X = 0; X < TileCells; ++X)
				{
					Row[X] += (RestCm - Row[X]) * K;
					Most = FMath::Max(Most, FMath::Abs(Row[X] - RestCm));
				}
			}
			Dirty[Index] = 1;
			if (Most < 0.05f)
			{
				// Smooth again: the tile is untouched sand.
				ResetTile(Index, Owner[Index]);
			}
		}
		FillDebt = FillClock = 0.0f;
	}
	SendClock += DeltaSeconds;
	if (SendClock >= 1.0f / SendHz)
	{
		SendClock = 0.0f;
		Send();
	}
}

void UMJTracks::Send()
{
	// The tiles that changed, as half floats, written straight into the map the ground material reads.
	TArray<FFloat16> Data;
	TArray<FIntPoint> Spots;
	for (int32 Index = 0; Index < Tiles * Tiles; ++Index)
	{
		if (!Dirty[Index]) { continue; }
		Dirty[Index] = 0;
		const int32 X0 = (Index % Tiles) * TileCells, Y0 = (Index / Tiles) * TileCells;
		const int32 Base = Data.AddUninitialized(TileCells * TileCells * 4);
		FFloat16* Out = Data.GetData() + Base;
		for (int32 Y = 0; Y < TileCells; ++Y)
		{
			const float* Row = &Height[(Y0 + Y) * Texels + X0];
			for (int32 X = 0; X < TileCells; ++X)
			{
				const FFloat16 V(Row[X] / MaxCm);
				*Out++ = V; *Out++ = V; *Out++ = V; *Out++ = FFloat16(1.0f);
			}
		}
		Spots.Add(FIntPoint(X0, Y0));
	}
	if (Spots.Num() == 0) { return; }
	FTextureRenderTargetResource* Resource = Target->GameThread_GetRenderTargetResource();
	if (!Resource) { return; }
	ENQUEUE_RENDER_COMMAND(MJSandSend)([Resource, Data = MoveTemp(Data), Spots = MoveTemp(Spots)](FRHICommandListImmediate& RHICmdList)
	{
		FRHITexture* Texture = Resource->GetRenderTargetTexture();
		if (!Texture) { return; }
		constexpr int32 Tile = UMJTracks::TileCells;
		for (int32 i = 0; i < Spots.Num(); ++i)
		{
			const FUpdateTextureRegion2D Region(Spots[i].X, Spots[i].Y, 0, 0, Tile, Tile);
			RHICmdList.UpdateTexture2D(Texture, 0, Region, Tile * 4 * sizeof(FFloat16), reinterpret_cast<const uint8*>(Data.GetData() + i * Tile * Tile * 4));
		}
	});
}

// ---------------------------------------------------------------------------------------------
// What marks the sand (game mode side)

#include "MJGameMode.h"
#include "MJWorld.h"
#include "MJPlayer.h"
#include "MJUserSettings.h"
#include "Camera/PlayerCameraManager.h"

float AMJGameMode::SandFillRate() const
{
	// Calm: a track is half gone in eight minutes. Windy: in three. A storm coming: a minute and a half.
	// In the storm: six seconds, nothing left in half a minute. After it, the settling dust: under a minute.
	const FMJWeatherNow& W = WeatherNow();
	// The black storm (24b): a rut gone in a few seconds.
	return 0.0012f + 0.012f * FMath::Square(W.Wind) + 0.1f * FMath::Square(W.Dust) + 0.25f * W.Fury;
}

void AMJGameMode::BootPrint(const FVector& At, float Yaw, bool bLeft, bool bRight, bool bDeep) const
{
	if (!Tracks)
	{
		return;
	}
	const FVector Right = FRotator(0.0f, Yaw, 0.0f).RotateVector(FVector::RightVector);
	// A suit boot, about 36 by 17 cm, with its rim of pushed sand around it; toes slightly out.
	if (bLeft) { Tracks->Print(At - Right * 16.0f, Yaw - 7.0f, bDeep ? 64.0f : 58.0f, bDeep ? 32.0f : 28.0f, bDeep); }
	if (bRight) { Tracks->Print(At + Right * 16.0f, Yaw + 7.0f, bDeep ? 64.0f : 58.0f, bDeep ? 32.0f : 28.0f, bDeep); }
}

void AMJGameMode::TickTracks(float DeltaSeconds)
{
	const AMJPlayerController* PC = Player();
	if (!Tracks || !PC || !PC->PlayerCameraManager)
	{
		return;
	}
	// The truck's six wheels, each where it is on the ground. A wheel rolling straight leaves a shallow rut;
	// it digs when it turns (front axle), slides, brakes hard or spins under the boost, and with a full tank.
	if (Truck)
	{
		const bool bDown = Truck->OnGround();
		const float Roll = FMath::Abs(Truck->SpeedMs()), Slide = FMath::Min(1.0f, FMath::Abs(Truck->SlipMs()) / 3.5f);
		const FVector Ahead = FRotator(0.0f, Truck->GetActorRotation().Yaw, 0.0f).Vector();
		const bool bBraking = Truck->bBrake && Roll > 1.5f;
		for (int32 i = 0; i < 6; ++i)
		{
			const FVector At = Truck->WheelAt(i);
			if (!bDown) { bWheelDown[i] = false; continue; }
			if (!bWheelDown[i] || FVector::DistSquared2D(WheelLast[i], At) > FMath::Square(400.0f)) { WheelLast[i] = At; bWheelDown[i] = true; continue; }
			const FVector Moved = (At - WheelLast[i]) * FVector(1.0f, 1.0f, 0.0f);
			if (Moved.SizeSquared() < FMath::Square(10.0f)) { continue; }
			const bool bFront = i % 3 == 0;
			// A wheel going sideways sweeps a wider rut (36 cm of tyre, about 60 of contact length).
			const float Across = FMath::Abs(FVector::CrossProduct(Moved.GetSafeNormal(), Ahead).Z);
			const float Turning = FMath::Abs(Truck->Wheel()) * FMath::Min(1.0f, Roll / 6.0f);
			const float Depth = 0.6f + 0.18f * Truck->FuelLoad + (bFront ? 0.4f : 0.22f) * Turning + 0.45f * Slide
				+ (bBraking ? 0.4f : 0.0f) + (Truck->Boosting() && !bFront ? 0.3f : 0.0f) + FMath::FRandRange(-0.07f, 0.07f);
			Tracks->Rut(WheelLast[i], At, 58.0f + 60.0f * Across, Depth);
			// The tyre throws sand as it rolls: grains off the back of the wheel, up and behind, that fall back.
			// More with speed, a slide, the boost; only where it really dug (sand, not rock).
			FVector Contact = At;
			Contact.Z = Truck->GetActorLocation().Z - 130.0f;
			if (Fx && Tracks->SandAt(At) < UMJTracks::RestCm - 0.5f)
			{
				const float Throw = FMath::Min(1.0f, Roll / 12.0f) * (1.0f + Slide + (Truck->Boosting() ? 0.6f : 0.0f));
				const int32 Grains = FMath::FloorToInt(Throw * 22.0f * DeltaSeconds + FMath::FRand()); // about 22 a second a wheel, flat out
				const FVector Back = -Ahead * FMath::Sign(Truck->SpeedMs());
				const FVector Side = FVector::CrossProduct(FVector::UpVector, Ahead) * (i < 3 ? -1.0f : 1.0f);
				for (int32 g = 0; g < Grains; ++g)
				{
					const FVector From = Contact + Back * 40.0f + Side * FMath::FRandRange(-12.0f, 12.0f) + FVector(0, 0, 8.0f);
					const FVector Velocity = Back * Roll * 100.0f * FMath::FRandRange(0.08f, 0.3f) + Side * FMath::FRandRange(-40.0f, 90.0f)
						+ FVector(0, 0, FMath::FRandRange(140.0f, 320.0f) * (0.6f + 0.4f * Throw)) + Ahead * Truck->SpeedMs() * 100.0f * 0.85f;
					Fx->Puff(From, Velocity, FMath::FRandRange(0.6f, 0.95f), FMath::FRandRange(5.0f, 9.0f), FMath::FRandRange(9.0f, 16.0f), 0.85f, 371.0f);
					++Tracks->Thrown;
				}
			}
			WheelLast[i] = At;
		}
	}
	Tracks->Tick(DeltaSeconds, PC->PlayerCameraManager->GetCameraLocation(), SandFillRate());

	// The wind lifts sand off fresh tracks, the loose sand of the berms and the hollows first, and carries it away
	// downwind, low: a few wisps on a calm day, a steady smoke off every track in a storm (as fast as it fills them).
	const UMJUserSettings* Settings = UMJUserSettings::Get();
	if (Fx && (!Settings || Settings->MotionAllowed()))
	{
		const FMJWeatherNow& W = WeatherNow();
		SandLiftClock += DeltaSeconds * FMath::Min(30.0f, 0.3f + SandFillRate() * 260.0f);
		const FVector WindDir = W.WindDir();
		while (SandLiftClock >= 1.0f)
		{
			SandLiftClock -= 1.0f;
			FVector2D Where;
			if (!Tracks->WindPick(5, Where)) { break; }
			FVector From(Where.X, Where.Y, 0.0f);
			From.Z = GroundZ(From) + 25.0f; // a puff born lower cuts the ground with a hard edge
			const float Speed = 120.0f + 14.0f * W.WindKmh;
			Fx->Puff(From, WindDir * Speed * FMath::FRandRange(0.6f, 1.2f) + FVector(0, 0, FMath::FRandRange(10.0f, 45.0f)),
				FMath::FRandRange(1.4f, 2.2f), 18.0f, FMath::FRandRange(70.0f, 120.0f), 0.18f + 0.22f * W.Wind);
			++Tracks->Lifted;
		}
		SandLiftClock = FMath::Min(SandLiftClock, 1.0f); // nothing to lift from: do not save it up
	}
}
