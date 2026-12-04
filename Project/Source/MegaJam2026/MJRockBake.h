// Rock clusters: drop them once, under Mars gravity, and freeze the rest pose.
// The game only reads Content/Data/Rocks_baked.json (HISM, no physics at load).
// Rerun: game or editor with -MJScene=rockdrop or -MJBakeRocks, or console mj.BakeRocks.
//
// the architect, in MJGameMode.cpp — do not add this here. Include this header, and where
// ScatterRocks is called from BuildSite, spawn RockField and call MJPlaceBakedRocks.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Subsystems/WorldSubsystem.h"
#include "MJRockBake.generated.h"

struct FMJRockBakeJob;

/** Reads Rocks_baked.json and builds one HISM per mesh on Owner. No physics.
 *  Mid and big rocks append a skirt to Obstacles (x, y, radius in cm), same meaning as the old field.
 *  Returns how many instances were placed. */
int32 MJPlaceBakedRocks(UWorld* World, AActor* Owner, TArray<FVector>& Obstacles);

/** Spawned only for a bake (-MJScene=rockdrop, -MJBakeRocks, or mj.BakeRocks). Not placed in the level. */
UCLASS()
class AMJRockBake : public AActor
{
	GENERATED_BODY()
public:
	AMJRockBake();
	virtual ~AMJRockBake();
	virtual void Tick(float DeltaSeconds) override;
private:
	FMJRockBakeJob* Job = nullptr;
};

/** Starts a bake when the process was launched with -MJScene=rockdrop or -MJBakeRocks. */
UCLASS()
class UMJRockBakeBoot : public UWorldSubsystem
{
	GENERATED_BODY()
public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
};
