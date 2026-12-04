// City kits and buildings from Rodin (brief 3.35): Content/Data/CityMeshes.json maps a building type and its state
// (kit = the folded 3x2x2 m transport crate, final = the building standing) to its mesh under /Game/Art/City.
// UMJCitySubsystem puts the kits beside the hub pile: a kit of a build (Greenhouse, SolarA, ...) shows while that
// build is still Stored; a kit of a later building (reactor, comms, ...) is stock and always shows.
// Nothing else in the game changes. another agent's transport and unfolding can take meshes from MJCity::Mesh.
// Review only: -MJCityPreview stands each "final" on its cityPlan parcel (tier 2 and up); -MJCityShots also starts
// a game, takes three captures (Validation/<date>/city335_*.png) and quits.
// Game props (the art team's 15 textured Rodin models): Content/Data/Props15.json places them on the site at every new
// site (capsule, hub pile, drop pod, pipeline, ...). -MJGame15Shots starts a game, captures them (game15_*.png), quits.
#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "MJCityMeshes.generated.h"

class UStaticMesh;
class AMJThing;
class AMJGameMode;

namespace MJCity
{
	/** Asset path of a type ("reactor", "greenhouse", ...) in state kit or final, from CityMeshes.json; empty if none. */
	FString Path(const FString& Type, bool bKit);
	/** That mesh, or nullptr. */
	UStaticMesh* Mesh(const FString& Type, bool bKit);
	/** City type of a build id (Greenhouse -> greenhouse, SolarA -> solar), from CityMeshes.json "builds"; empty if none. */
	FString TypeOfBuild(const FString& BuildId);
}

UCLASS()
class UMJCitySubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	struct FYardKit
	{
		TWeakObjectPtr<AMJThing> Actor;
		int32 Build = -1; // MJIds::Builds index, or -1 for stock that always shows
	};

	void Clear();
	void DressYard(AMJGameMode& Game);
	void DressPreview(AMJGameMode& Game);
	void DressProps(AMJGameMode& Game);
	void TickShots(AMJGameMode& Game, float DeltaTime);
	AMJThing* Place(UStaticMesh* Mesh, const FName& Id, const FTransform& Where);

	TArray<FYardKit> Yard;
	TArray<TWeakObjectPtr<AMJThing>> Preview;
	TArray<TWeakObjectPtr<AMJThing>> Props;
	/** First placed instance of each prop mesh name (drop_pod, ...), and the pipeline's middle: where the shots look. */
	TMap<FString, FVector> PropAt;
	TWeakObjectPtr<AMJThing> Anchor; // the hub pile this yard was built for; a new site rebuilds it
	FVector YardCentre = FVector::ZeroVector;
	FVector PreviewCentre = FVector::ZeroVector;
	FVector ReactorAt = FVector::ZeroVector;
	float Throttle = 0.0f;
	int32 ShotStep = 0;
	float ShotClock = 0.0f;
};
