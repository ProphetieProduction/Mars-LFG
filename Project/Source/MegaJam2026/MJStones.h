// Storm stones (brief 3.2, point 8): pebbles the wind carries in a storm, hitting what stands in it.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "MJStones.generated.h"

class UStaticMesh;
class UStaticMeshComponent;

/** What a stone hit; each has its own set of sounds. */
enum class EMJStoneHit : uint8 { Suit, Helmet, Metal, Rock, Sand, Count };

/**
 * Stones of 3 to 15 cm blown in from upwind, around Elias. They fly, fall under Mars gravity, hit the ground,
 * the rocks, the truck, the hab and Elias, and bounce. Each hit is heard where it happens, with a sound picked
 * for the surface and pitched by the stone's size. Their number follows the storm and its gusts, which rise and
 * fall over minutes, with now and then a flurry. Elias is hit only out in the open: never in the truck, never
 * in a place with air. Display and sound only: no damage, no state saved.
 */
UCLASS()
class AMJStones : public AActor
{
	GENERATED_BODY()

public:
	AMJStones();
	virtual void Tick(float DeltaSeconds) override;

	/** Hits since the start, by surface (tests). */
	int32 Hits(EMJStoneHit Kind) const { return HitCount[(int32)Kind]; }
	int32 Thrown() const { return ThrownCount; }
	/** How hard it blows stones now, 0..1 (storm times gusts). */
	float Rate() const { return LastRate; }

private:
	struct FStone
	{
		FVector At = FVector::ZeroVector;
		FVector Velocity = FVector::ZeroVector;
		FRotator Spin = FRotator::ZeroRotator;
		float Size = 8.0f;   // cm
		float Age = -1.0f;   // < 0: free
		int32 Bounces = 0;
		FVector CheckedFrom = FVector::ZeroVector; // where the last collision check began (brief 3.35, P1.O5: checks run at CheckHz, not every frame)
		float CheckDt = 0.0f;                      // seconds flown since then
	};

	void Throw(const FVector& Target);
	void Hit(FStone& S, EMJStoneHit Kind, const FVector& Where, const FVector& Normal, float Speed, bool bOnTruck);
	FVector PickTarget(const FVector& Centre, bool& bAtElias);

	UPROPERTY() TArray<TObjectPtr<UStaticMesh>> Shapes;
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> Meshes;
	UPROPERTY() TArray<TWeakObjectPtr<AActor>> Nearby; // things standing near Elias that stones can hit
	TArray<FStone> Stones;
	TArray<float> ShapeSize; // each shape's own size, cm
	float Owed = 0.0f;        // stones owed to the wind
	float Time = 0.0f;
	float FlurryLeft = 0.0f;  // seconds left of a flurry
	float NearbyClock = 0.0f;
	float SoundBudget = 0.0f; // so a burst never turns into a rattle
	int32 LastVariant[(int32)EMJStoneHit::Count] = { -1, -1, -1, -1, -1 };
	int32 HitCount[(int32)EMJStoneHit::Count] = { 0, 0, 0, 0, 0 };
	int32 ThrownCount = 0;
	float LastRate = 0.0f;
};
