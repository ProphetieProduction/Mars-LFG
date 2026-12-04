// Palier-1 city (brief 3.35, P6): packed modules, one carry system, the gold plan, unfold.
// Robots: Transport brings a staged module onto the plan, then Urbanise unfolds it.
// Transport is not an EMJPriority until the architect appends it (MJMission.h is not this pass).
// See Docs/Art/Import/3.35/HOOKS-P6.md.
#pragma once

#include "CoreMinimal.h"
#include "MJMission.h"

class AMJGameMode;
class AMJRobot;
class AMJThing;
class AMJTruck;

/** What the one carry system can hold. Small things go in the arms. Large modules do not. */
enum class EMJCarryKind : uint8
{
	None,
	Module,   // a packed palier-1 building (Pack_<id>)
	SolarKit, // a folded solar kit (SolarKit0..)
	WorkLamp,
	ToolKit
};

struct FMJCarryItem
{
	EMJCarryKind Kind = EMJCarryKind::None;
	int32 Index = -1;     // build index, or solar-kit slot
	FName ThingId;        // the actor on the site, when there is one
	bool bLarge = false;  // arms refuse; truck bed, winch, or two robots
	float MassKg = 0.0f;
};

/** A haul onto a gold plan. PlanRobot turns this into a job once Transport exists. */
struct FMJHaul
{
	bool bValid = false;
	int32 Build = -1;
	FVector Goal = FVector::ZeroVector; // stand beside the packed module
	float Distance = 0.0f;              // this robot to that stand, centimetres
	bool bNeedsTwo = false;
	float PartnerDistance = -1.0f;      // closest other free robot to Goal, or negative
};

namespace MJBuild
{
	// Distances are centimetres. Masses are kilograms. Times are seconds of robot work.
	constexpr float NearSlotCm = 1200.0f;     // set the module down at most this far from its gold slot
	constexpr float HaulMaxCm = 1800.0f;      // a robot will only drag it this far onto the plan
	constexpr float OnPlanCm = 80.0f;         // close enough to count as "on the plan"
	constexpr float HaulReachCm = 160.0f;
	constexpr float HaulSeconds = 4.0f;
	constexpr float PackFootCm = 50.0f;       // longest axis of a packed module, under the 90 cm obstacle cut
	constexpr float PackPitchDeg = 72.0f;     // lying on a side, not buried
	constexpr float PackGroundGapCm = 28.0f;
	constexpr float PackBesideCm = 160.0f;    // first module, to the pile's right
	constexpr float PackSpacingCm = 130.0f;
	constexpr int32 UnfoldSteps = 4;          // panels, walls, legs, roof
	constexpr float DustChancePerSec = 5.0f;
	constexpr float HandMassKg = 25.0f;       // heavier than this is bLarge
	constexpr float ModuleMassSmallKg = 18.0f;
	constexpr float ModuleMassLargeKg = 80.0f;
	constexpr float SolarMassKg = 12.0f;
	constexpr float LampMassKg = 6.0f;
	constexpr float ToolMassKg = 4.0f;
	constexpr float CarryAheadCm = 78.0f;     // in front of the eye
	constexpr float CarryDownCm = 28.0f;
	constexpr float DropAheadCm = 110.0f;
	constexpr float DropTipDeg = 22.0f;
	constexpr int32 BedSlots = 2;
	constexpr float BedBackCm = 280.0f;
	constexpr float BedUpCm = 145.0f;
	constexpr float BedSideCm = 70.0f;
	constexpr float WinchBackCm = 460.0f;
	constexpr float WinchUpCm = 70.0f;
	constexpr int32 SolarKitCount = 5;        // 4 to 6 folded kits, once Site.json places them
	constexpr float SolarLegFoldDeg = 64.0f;  // easel fold, from the kit split (around local X)
	constexpr float SolarOpenPowers = 0.85f;  // open enough to feed the quarters
	/** Bit of FMJRobotFact::Enabled once Transport is appended before Count. Recharge 0, Urbanise 1, Ice 2, Follow 3, Transport 4. */
	constexpr uint8 TransportBit = 4;

	/** Packed-module actor id: Pack_Quarters and the rest. */
	FString PackId(int32 Build);
	FMJCarryItem MakeModule(int32 Build);
	FMJCarryItem MakeSolar(int32 Slot);
	FMJCarryItem MakeLamp(FName ThingId);
	FMJCarryItem MakeTool();

	bool IsHolding();
	FMJCarryItem Holding();
	/** Key of the last refusal (carry.large, build.tooFar, …), or empty. */
	FString Why();

	/** Hold E on a small thing. Large modules return false and set Why to carry.large. */
	bool TryPick(AMJGameMode& Game, const FMJCarryItem& Item);
	/** E again: set it on the ground. A module within NearSlotCm of its slot is staged for the gold plan. */
	bool TrySetDown(AMJGameMode& Game, const FVector& At, float YawDeg);
	/** Right click: let go, a short way ahead, tipped. */
	bool TryDrop(AMJGameMode& Game, const FVector& At, const FVector& Forward, float YawDeg);

	/** World point on the truck bed, or behind it for a winch. Slot 0 is the left side of the bed. */
	FVector BedPoint(const AMJTruck& Truck, int32 Slot);
	FVector WinchPoint(const AMJTruck& Truck);
	/** Stick a large module to the bed or the winch. It follows the truck until it is set down. */
	bool TryBed(AMJGameMode& Game, const FMJCarryItem& Item, bool bWinch);
	bool TryUnbed(AMJGameMode& Game, const FMJCarryItem& Item);

	/**
	 * Gold plan, after the module is staged near its slot.
	 * Calls OrderBuild. Does nothing for a module that is still only in the pile:
	 * the pile menu's OrderBuild (the scripted run) stays the old fetch-then-build path.
	 */
	bool TryGoldPlan(AMJGameMode& Game, int32 Build);

	/**
	 * U on something already built. Within HaulMaxCm the finished module slides to the new spot.
	 * Farther, it refuses (build.tooFar): bring it, do not teleport it.
	 * Applied on the next MJBuild::Tick, which is the only place that can write BuildHome.
	 */
	bool RequestRelocate(const AMJGameMode& Game, int32 Build, const FTransform& Where);
	/** Used by TickOps. False when nothing is waiting. */
	bool TakeRelocate(int32& Build, FTransform& Where);

	/** Set down within NearSlotCm of its gold slot, and not built yet. */
	bool IsStaged(const AMJGameMode& Game, int32 Build);
	bool IsOnPlan(const AMJGameMode& Game, int32 Build);
	/** Ordered, set down near the slot, not on the plan yet: Urbanise must not fetch it from the pile. */
	bool WaitingForHaul(const AMJGameMode& Game, int32 Build);
	/** This fetch is a Transport haul, not the old crate pickup. */
	bool IsHaul(const AMJGameMode& Game, int32 Build);
	/**
	 * The other robot on a two-robot job waits until the first is working.
	 * The first is the lowest robot index that already has this task. Alone, it does not wait.
	 */
	bool HoldsForPartner(const AMJGameMode& Game, const AMJRobot& Robot, int32 Build);

	/** The haul this free robot would take. Empty when nothing is staged off the plan. */
	bool DescribeHaul(const AMJGameMode& Game, const AMJRobot& Robot, FMJHaul& Out);
	/**
	 * needs the enum hook. False until EMJPriority::Transport exists.
	 * the architect replaces the body with: Out = EMJPriority::Transport; return true;
	 */
	bool TransportPriority(EMJPriority& Out);

	/** Spawn any Pack_* the site does not already have. Safe to call once from BuildOps. */
	void SpawnPacked(AMJGameMode& Game);
	/** Pack visibility, unfold pose, and a carried thing in front of the eye. */
	void Tick(AMJGameMode& Game, float DeltaSeconds);
	/** After ShowBuilding has set the finished mesh. Overrides the old "rise out of the ground". */
	void Sync(AMJGameMode& Game, int32 Build);
	/** While a haul fetch is underway, slide the module toward the plan. */
	void AdvanceHaul(AMJGameMode& Game, const AMJRobot& Robot);
	/** Fetch finished: the module is on the plan. */
	void OnFetched(AMJGameMode& Game, int32 Build);
	/** Sparks, dust, and one sound at each unfold step. */
	void WorkFx(AMJGameMode& Game, int32 Build, float DeltaSeconds);

	/** 0 folded, 1 open. Kits that are not in the level are ignored. */
	void SetSolarOpen(int32 Slot, float Open01);
	float SolarOpen(int32 Slot);
	/** Legs, when the imported parts are child meshes whose names contain Leg_L / Leg_R. */
	void PoseSolar(AMJThing* Kit, float Open01);
	/** An open kit within LimitCm of Hub feeds the quarters the same way a built array does. */
	bool SolarKitPowers(const AMJGameMode& Game, const FVector& Hub, float LimitCm);
}
