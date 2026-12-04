// One sheet for every agent (robots now, people later): a passive, an ordered list of priorities, one tactic.
// The Comp draws whatever Lines() returns. MJAgency::Decide is the only place that turns a sheet into a task.
#pragma once

#include "CoreMinimal.h"
#include "MJMission.h"
#include "MJWorld.h"

/** What a robot does when it is attacked. Stored on the sheet as a byte (FMJRobotFact::Threat). */
enum class EMJThreatAct : uint8
{
	ShutDown = 0,
	ShutDownAlarm = 1, // default
	Flee = 2,
	FleeAlarm = 3
};

enum class EMJLineKind : uint8 { Passive, Priority, Tactic };

/** One row of the agent panel. The painter does not know what a robot's passive or tactic is. */
struct FMJAgencyLine
{
	EMJLineKind Kind = EMJLineKind::Priority;
	FString Tier;     // section title, set on the first row of that section
	FString TierHelp; // dim line under the title, when that section has one
	FString Text;
	FString Help;
	bool bCheck = false;
	bool bOn = true;
	bool bArrows = false;
	bool bAdjust = false; // + / − changes a number, or cycles the tactic
	int32 OrderIndex = -1; // into FMJRobotFact::Order when this row is a priority
	int32 Rank = -1;       // 1-based place in the priority list, or -1 (not drawn any more: the order reads top to bottom)
	bool bMenu = false;    // a priority row is a drop-down: it picks which priority fills this box
	bool bRange = false;   // the Recharge row: a two-handle bar (RechargeAt .. top), not a + / -
	bool bLocked = false;  // greyed: on the page, not his to move or to switch off
	EMJPriority Priority = EMJPriority::Recharge; // the priority in this box, on a priority row
	int32 WorkId = -1;     // EMJWork, when this row is a catalogue priority (a person, or a locked robot row)
};

/** Every priority the colony knows. The first four match EMJPriority, in the same order.
 *  Transport is a real task (MJBuild) but not an EMJPriority until that enum grows.
 *  From Gardening on, the work is not in the game yet: shown, never chosen. */
enum class EMJWork : uint8
{
	Recharge = 0,
	Urbanise = 1,
	Ice = 2,
	Follow = 3,
	Transport = 4,
	Gardening = 5,
	Cleaning = 6,
	Salvage = 7,
	Cutting = 8,
	Roads = 9,
	Count
};

/** The four colonists. Only Elias is on this shift; the other three are drawn locked, with their own passives. */
enum class EMJPerson : uint8 { Elias = 0, Lena, Hiro, Amara, Count };

class AMJGameMode;
class AMJPlayerController;

namespace MJAgency
{
	constexpr float WakeMin = 5.0f, WakeMax = 10.0f, WakeStep = 1.0f;
	constexpr float ChargeMin = 10.0f, ChargeMax = 90.0f, ChargeStep = 5.0f;
	constexpr float ChargeFull = 95.0f; // leaves a charger here; the passive percent is the sun wake, not this
	constexpr float ThreatCalm = 10.0f; // seconds with no new threat before a shut-down or a flee lets go
	/** Boxes a robot has to fill from the possible priorities (brief 3.35 AGENCY). The growing box system is not in this pass. */
	constexpr int32 PrioritySlots = 4;
	/** Locked rows under a robot's boxes: the five future priorities. Transport is a live order. */
	constexpr int32 LockedRows = 5;
	/** Elias's priority boxes: the five active works, one each, no duplicates. */
	constexpr int32 CrewSlots = 5;
	/** Cool Head: outside, in a storm or once the suit is at or under this, the drain is this much of the normal rate. */
	constexpr float CoolAir = 25.0f;
	constexpr float CoolMul = 0.85f;
	/** Where the panicked breath should start for him. TickBreath still uses 25 until the hook in the report. */
	constexpr float PanicAir = 15.0f;
	/** Recharge range, top end: where it leaves a charger. Not on FMJRobotFact (MJMission.h is not ours this pass): kept here, per robot index. */
	constexpr float UntilMin = 20.0f, UntilMax = 100.0f, UntilDefault = ChargeFull, RangeGap = 10.0f;
	/** Hidden rule while building: a two-robot task is only taken when a second free robot is this close to it (cm). */
	constexpr float TwoRobotReach = 4000.0f;
	/** A build with this many robot-seconds of work or more needs two robots. */
	constexpr float TwoRobotSeconds = 70.0f;

	/** Brings a loaded sheet back into range. A value already in range is kept. */
	void Clamp(FMJRobotFact& Fact);

	/** How many priority boxes this robot has: PrioritySlots, never more than it has priorities. */
	int32 SlotsOf(const FMJRobotFact& Fact);
	/** Top of the recharge range (where it leaves the charger) for that robot. UntilDefault until it is set. */
	float UntilOf(int32 RobotIndex);
	/** Sets both ends of the recharge range (Fact.RechargeAt and the top). Snaps to ChargeStep, keeps RangeGap between them. */
	void SetRange(FMJRobotFact& Fact, int32 RobotIndex, float Low, float High);
	/** Priorities that box may take: the one it has, and every one not held by another box. */
	void Available(const FMJRobotFact& Fact, int32 OrderIndex, TArray<EMJPriority>& Out);
	/** Puts that priority in that box (the two swap places in Order, so Order stays a full list). False if nothing changed. */
	bool SetSlot(FMJRobotFact& Fact, int32 OrderIndex, EMJPriority Priority);
	FString PriorityName(EMJPriority Priority);
	/** A build that needs two robots: set FJob::bNeedsTwo from this on a Build job. */
	bool BuildNeedsTwo(const FMJBuildDef& Def);

	int32 RowCount(const FMJRobotFact& Fact);
	void Lines(const FMJRobotFact& Fact, TArray<FMJAgencyLine>& Out);
	bool IsPassiveRow(int32 Row);
	bool IsPriorityRow(const FMJRobotFact& Fact, int32 Row);
	bool IsTacticRow(const FMJRobotFact& Fact, int32 Row);
	int32 OrderIndex(int32 Row);
	bool CanAdjust(const FMJRobotFact& Fact, int32 Row);
	/** One step of + or − on that row. False when the row has nothing to change, or the value is already at the end. */
	bool Adjust(FMJRobotFact& Fact, int32 Row, int32 Delta);
	EMJThreatAct ThreatOf(const FMJRobotFact& Fact);

	/** Something the agent could do, with how far away it is. The caller fills these from the world. */
	struct FJob
	{
		EMJPriority Priority = EMJPriority::Recharge;
		EMJTask Kind = EMJTask::None;
		int32 Index = 0;
		FVector Goal = FVector::ZeroVector;
		float Reach = 150.0f;
		float Seconds = 0.0f;
		float Distance = 0.0f;
		/** A two-robot task. Decide skips it unless a second free robot is within TwoRobotReach of it. */
		bool bNeedsTwo = false;
		/** Distance (cm) from the closest OTHER free robot to Goal, or negative when there is none. Filled by the caller on bNeedsTwo jobs. */
		float PartnerDistance = -1.0f;
	};

	/** What Decide chose. bHunker: hold still. bAlarm: the caller rings once. */
	struct FChoice
	{
		EMJTask Kind = EMJTask::None;
		int32 Index = 0;
		FVector Goal = FVector::ZeroVector;
		float Reach = 150.0f;
		float Seconds = 0.0f;
		bool bHunker = false;
		bool bAlarm = false;
	};

	/**
	 * The one decision, for every agent.
	 * A fresh threat is read first (the tactic). Ice already on its back is delivered next.
	 * Then the priorities, top to bottom: the first ticked one that has a job, and among those jobs the closest.
	 * A flat battery never reaches this: the caller waits on the sun until the passive percent.
	 */
	FChoice Decide(const FMJRobotFact& Fact, float Battery, bool bHasIce, const FJob* IceDrop,
		bool bThreatened, const FJob* FleeTo, const TArray<FJob>& Jobs);

	/** Transport and the five future priorities, in page order. */
	void LockedWorks(TArray<EMJWork>& Out);
	FString WorkLabel(EMJWork Work);
	FString WorkWhy(EMJWork Work);
	bool IsFuture(EMJWork Work);

	// ---- Elias's sheet (T on foot). The other three are cards, not orders. ----
	int32 CrewRows();
	void CrewLines(TArray<FMJAgencyLine>& Out);
	/** Name, role, the one excuse, and the passive rows for a locked colonist. */
	void CrewCard(EMJPerson Who, FString& Name, FString& Role, FString& Excuse, TArray<FMJAgencyLine>& Passives);
	bool CrewToggle(int32 Line);
	bool CrewMove(int32 Line, int32 Delta);
	bool CrewAdjust(int32 Line, int32 Delta);
	/** Active works this box may take. Empty when the row is not a menu. */
	void CrewChoices(int32 Line, TArray<EMJWork>& Out);
	bool CrewSet(int32 Line, EMJWork Work);

	/**
	 * Pocket Radio and Cool Head, for the colonist on the shift (Elias).
	 * Pocket: the cab's station, quieter, on foot (AMJGameMode holds the one radio). Cool Head: gives back the extra drain.
	 */
	void TickPlayed(class AMJGameMode& Game, class AMJPlayerController& PlayerController, float DeltaSeconds);
	/** Locked perk on Elias's sheet (charsel.perk.elias.1). Always on for the colonist on the shift. */
	bool HasPocketRadio();
}
