// The loose sand: a real layer, 10 cm of it over the hard ground, that the truck's wheels, the boots and the
// robots' tracks dig into. A grid of sand heights on the CPU, 2048 x 2048 cells of 5 cm around the camera, wrapped
// over the world (a cell is world / 5 cm, modulo 2048), in tiles of 64 x 64 that are given back to untouched sand
// when the camera brings another part of the world onto them. What is dug out is pushed into a berm on each side.
// The wind fills it all back toward 10 cm, slowly, a storm fast. The grid feeds the map the ground material reads
// (/Game/Site/Ground/RT_Tracks, red = sand height / 20 cm, only the tiles that changed are sent), and the material
// carves it into the ground by Nanite tessellation. At rest the sand's top is the landscape's own surface: the hard
// ground is 10 cm below it. Sandy: the landscape, where it is not steep.
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "MJTracks.generated.h"

class UTextureRenderTarget2D;

UCLASS()
class UMJTracks : public UObject
{
	GENERATED_BODY()

public:
	/** Finds the map, fills the grid with untouched sand. */
	void Start(UWorld* InWorld);
	/** Once a frame: follow the camera, let the wind fill (FillRate = share filled per second), send what changed. */
	void Tick(float DeltaSeconds, const FVector& Focus, float FillRate);
	/** A stretch of rut between two points on the ground. Depth 0..1 (1 = down to the hard ground, 10 cm). */
	void Rut(const FVector& From, const FVector& To, float WidthCm, float Depth);
	/** One print (a boot, a wheel coming down): an oval, long along Yaw. bDeep: a landing rather than a step. */
	void Print(const FVector& At, float Yaw, float LengthCm, float WidthCm, bool bDeep);
	/** How deep the sand is dug at a point, 0..1 of its 10 cm (negative on a berm). */
	float DepthAt(const FVector& At) const;
	/** Sand height at a point, cm over the hard ground (10 untouched; also where the grid does not reach). */
	float SandAt(const FVector& At) const;
	/** A random point of fresh track (a hollow or a berm, at least 1 cm off untouched) within RangeTiles tiles of the camera,
	 *  for the wind to lift sand from; false if the few tries found none. */
	bool WindPick(int32 RangeTiles, FVector2D& Out) const;
	/** Sand lifted by the wind and grains thrown by the wheels since the start (test support). */
	int32 Lifted = 0, Thrown = 0;
	/** Stamps taken since the start (test support). */
	int32 Stamped = 0;

	static constexpr int32 Texels = 2048;      // cells a side; Outils/Terrain/make_landscape.py, TRACK_SIZE
	static constexpr float TexelCm = 5.0f;     // TRACK_SPAN / TRACK_SIZE
	static constexpr float RestCm = 10.0f;     // untouched sand over the hard ground
	static constexpr float MaxCm = 20.0f;      // the map's range (make_landscape.py, TRACK_DEPTH = 10 either way)
	static constexpr int32 TileCells = 64;     // a tile: 3.2 m
	static constexpr float SendHz = 15.0f;     // the changed tiles go to the GPU this often, not every frame (changes pile up in between)
	static constexpr int32 Tiles = Texels / TileCells;

private:
	/** A cell of the world (5 cm), and the tile it is stored in, made ready for it (cleared if it held another place). */
	float* CellFor(const FIntPoint& WorldCell);
	const float* FindCell(const FIntPoint& WorldCell) const;
	void ResetTile(int32 Index, const FIntPoint& NewOwner);
	/** The shape: Across(local) gives the distance from the middle, 0 at the centre, 1 at the outer edge of the berm. */
	void Dig(const FVector2D& At, float Yaw, float HalfLength, float HalfWidth, bool bRound, float DepthCm);
	/** Sand here at all: on the landscape, not too steep. */
	bool IsSandy(const FVector& At) const;
	void Send();

	UPROPERTY() TObjectPtr<UTextureRenderTarget2D> Target;
	TWeakObjectPtr<UWorld> World;
	TArray<float> Height;                // Texels x Texels, cm
	TArray<FIntPoint> Owner;             // per tile: the world tile it holds
	TArray<uint8> Active;                // per tile: not all at rest (the wind works on it)
	TArray<uint8> Dirty;                 // per tile: changed since last sent
	FIntPoint Centre = FIntPoint(MAX_int32, MAX_int32);
	float FillDebt = 0.0f, FillClock = 0.0f;
	float SendClock = 0.0f;              // seconds since the changed tiles last went to the GPU (brief 3.35, P1.O5)
};
