// Mission: the objective state machine (script, objectives 1 to 8), the facts it rests on, and saves.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/SaveGame.h"
#include "MJMission.generated.h"

/** One objective at a time. Only UMJMission::SetObjective writes it, and it logs each transition. */
UENUM()
enum class EMJObjective : uint8
{
	None,
	LinkComp,   // 1
	ExitSite,   // 2
	Gear,       // 3
	Truck,      // 4
	Drills,     // 5
	Hub,        // 6
	Depart,     // 7
	Report      // 8
};

/** Where a thing to build stands. One at a time per build; only AMJGameMode::SetBuild writes it. */
UENUM()
enum class EMJBuildState : uint8
{
	Stored,   // in its pile (gold), or lying on the site to be found (blue)
	Carried,  // blue only: the kit is with Elias
	Ordered,  // placement confirmed: the robots unpack and install
	Built
};

/** What a robot can be set to do. The player orders these; the robot chooses how. */
UENUM()
enum class EMJPriority : uint8 { Recharge, Urbanise, Ice, Follow, Transport, Count };

struct FMJBuildDef
{
	const TCHAR* Id;       // thing id on the site, and text key suffix
	const TCHAR* Mesh;
	const TCHAR* Pile;     // where the parts are (gold); empty for a kit placed by the player (blue)
	float Seconds;         // robot-seconds of work
	bool bGold;            // a parcel of its type (gold) or free ground (pale blue)
	bool bSolar;           // charges robots and trucks from the sun
	bool bRequired;        // counts for objective 6
};

namespace MJIds
{
	// Gear (objective 3)
	inline const TCHAR* Gear[4] = { TEXT("ToolKit"), TEXT("SupplyCrate"), TEXT("PowerCell"), TEXT("DrillControl") };

	enum { Greenhouse, SolarA, Quarters, SolarB, ChargeStation, TunnelMachine, PortableA, PortableB, NumBuilds };
	inline const FMJBuildDef Builds[NumBuilds] = {
		{ TEXT("Greenhouse"),    TEXT("SM_Greenhouse"),    TEXT("HubPile"),      80.0f,  true,  false, true  },
		{ TEXT("SolarA"),        TEXT("SM_SolarArray"),    TEXT("HubPile"),      55.0f,  true,  true,  true  },
		{ TEXT("Quarters"),      TEXT("SM_Quarters"),      TEXT("HubPile"),      70.0f,  true,  false, true  },
		{ TEXT("SolarB"),        TEXT("SM_SolarArray"),    TEXT("HubPile"),      55.0f,  true,  true,  false },
		{ TEXT("ChargeStation"), TEXT("SM_ChargeStation"), TEXT("HubPile"),      30.0f,  true,  false, false },
		{ TEXT("TunnelMachine"), TEXT("SM_TunnelMachine"), TEXT("TunnelCrates"), 200.0f, true,  false, false },
		{ TEXT("PortableA"),     TEXT("SM_PortablePanel"), TEXT(""),             18.0f,  false, true,  false },
		{ TEXT("PortableB"),     TEXT("SM_PortablePanel"), TEXT(""),             18.0f,  false, true,  false },
	};

	/** cityPlan parcel type this kit can take. Drills are not a kit. A tunnel machine is only tbm_portal. */
	inline const TCHAR* LotType(int32 BuildIndex)
	{
		switch (BuildIndex)
		{
		case Greenhouse: return TEXT("greenhouse");
		case SolarA: case SolarB: case PortableA: case PortableB: return TEXT("solar");
		case Quarters: return TEXT("quarters");
		case ChargeStation: return TEXT("charge");
		case TunnelMachine: return TEXT("tbm_portal");
		default: return TEXT("");
		}
	}

	// The truck's battery (brief 3.2, point 1). Same truck and same battery in every mode; only the charge at wake-up
	// changes (the cabin charger only had the night's leftovers). Starting points, tuned by play: change them here only.
	constexpr float TruckReserve = 1.6f;                                // the bigger battery: driving spends its percent this many times slower
	inline const float TruckStartCharge[3] = { 50.0f, 25.0f, 100.0f };  // Exploration, Survie, Extreme (UMJUserSettings::Difficulty 0, 1, 2)
	inline float TruckStart(int32 Difficulty) { return TruckStartCharge[FMath::Clamp(Difficulty, 0, 2)]; }
	// Extreme still arms an internal countdown (NewGame, mj.EvacMinutes / -MJEvacMinutes=). P4a: it never ends the
	// game and is never shown. Storm delay, intensity and speed live in Content/Data/Storm.json (MJSky.cpp).
	// These constants are the fallback if that file is missing (old Extreme stages, minutes of play).
	constexpr float EvacMinutes = 12.0f;                                // internal Extreme clock length, seconds of play / 60
	constexpr float EvacFrontAt = 0.0f;                                 // fallback stage 2: the front (the dust wall)
	constexpr float EvacStormAt = 3.0f;                                 // fallback stage 3: the storm is on the site
	constexpr float EvacBlackAt = 6.0f;                                 // fallback stage 4: the black storm
	constexpr float BulletinSeconds = 210.0f;                          // Odette's weather bulletin, seconds of play, in Exploration and Survival (point 23)
	constexpr float BulletinSecondsExtreme = 100.0f;                   // in Extreme, before the storm hits ("watch the sky to the west"); scaled with the countdown
	constexpr float SuitAlarmMinutes = 3.0f;                            // fallback: outdoor storm seconds / 60 for the suit's alarm (P4.6); mj.SuitAlarmMinutes / -MJSuitAlarmMinutes=
	constexpr float SuitLeakMinutes = 5.5f;                             // fallback: outdoor storm seconds / 60 for the leak
	constexpr float SuitLeakRate = 0.1f;                                // what the leak adds to the suit's drain, per second (before the mode's scale)
	// The windscreen (24d, Prophete's precision): a scheduled event, not a hazard at any time. Once the storm is strong
	// enough (in practice the black storm, so Extreme), each minute one chance in three that a rock comes straight at the
	// passenger seat and breaks it.
	constexpr float GlassFuryFrom = 0.5f;
	constexpr float GlassChancePerMinute = 1.0f / 3.0f;
	inline bool EvacOn(int32 Difficulty) { return Difficulty == 2; }
	constexpr float FieldChargeRate = 2.2f;                             // the charger left in the refinery yard (brief 3.2 point 2), two panels, in full sun; nothing at night
	constexpr float CabinChargeRate = 0.15f;                            // the cabin's small fixed panel, in full sun (a portable panel gives 2.2): it trickles, it does not fill

	constexpr int32 NumRobots = 3;
	// Fuel (brief 3.2, 24e): credible, with margin. The return ship has been fuelled for days; a new game finds it short
	// by ShipShortMin..ShipShortMax. One tour of both refineries fills the truck's tank (the name TrailerTank stays),
	// which covers any shortfall: a judge never fails by two units.
	constexpr float ShipTank = 2000.0f;
	constexpr float TrailerTank = 120.0f;
	constexpr float RefineryTank = 100.0f;
	constexpr float ShipShortMin = 91.0f, ShipShortMax = 108.0f;
	static_assert(TrailerTank >= ShipShortMax, "a full truck tank must cover the ship's shortfall at the start");
	// The refineries' fuel at a new game, by mode: Exploration starts them empty (the whole fuel, ice and robot chain
	// takes you round every place, point 23); the other modes find what the days of work left (24e).
	inline const float RefineryStart[3][2] = { { 0.0f, 0.0f }, { 70.0f, 50.0f }, { 70.0f, 50.0f } };
	constexpr float FuelPerIce = 10.0f;
	constexpr float TruckIceRoom = 4.0f;
	constexpr float DrillIceRoom = 6.0f;
}

USTRUCT()
struct FMJBuildFact
{
	GENERATED_BODY()
	UPROPERTY() EMJBuildState State = EMJBuildState::Stored;
	UPROPERTY() float Progress = 0.0f;                    // robot-seconds done
	UPROPERTY() FTransform Where = FTransform::Identity;  // where it was ordered: a parcel, or free ground
	UPROPERTY() int32 Parcel = -1;                        // city-plan slot, or -1 (an old save, or free ground)
};

USTRUCT()
struct FMJRobotFact
{
	GENERATED_BODY()
	/** 0 offline (needs repair), 1 no signal (out of range), 2 on the network. */
	UPROPERTY() uint8 Link = 2;
	UPROPERTY() float Battery = 80.0f;
	UPROPERTY() TArray<EMJPriority> Order;
	/** Which priorities are ticked, one bit per EMJPriority (brief 3.2 point 20). An unticked one is greyed in the Comp
	 *  and ignored. Staying with Elias starts unticked: a robot does its work and recharges, it does not tag along. */
	UPROPERTY() uint8 Enabled = 0x17; // Recharge, Urbanise, Ice, Transport
	bool IsOn(EMJPriority Priority) const { return ((Enabled >> (uint8)Priority) & 1) != 0; }
	UPROPERTY() FVector Location = FVector::ZeroVector;
	UPROPERTY() float Yaw = 0.0f;
	UPROPERTY() bool bPlaced = false; // Location / Yaw are valid (a saved game)
	/** Passive: after a flat battery, the sun wakes it at this percent (5 to 10). */
	UPROPERTY() float WakeAt = 5.0f;
	/** Recharge priority: go to a charger at or below this (10 to 90, step 5). It leaves at 95. */
	UPROPERTY() float RechargeAt = 30.0f;
	/** EMJThreatAct. 1 is shut down and alarm, the default. */
	UPROPERTY() uint8 Threat = 1;
	/** Battery hit zero. It does not move; the sun brings it up to WakeAt, then the list is read again. */
	UPROPERTY() bool bFlat = false;
};

/** Facts of the run. Plain data: the objective is derived from them through explicit transitions. */
USTRUCT()
struct FMJFacts
{
	GENERATED_BODY()

	UPROPERTY() bool bCompLinked = false;
	UPROPERTY() bool bHatchOpen = false;
	UPROPERTY() bool bExited = false;
	UPROPERTY() bool bPanelMoved = false;
	UPROPERTY() uint8 GearMask = 0;   // one bit per MJIds::Gear entry
	UPROPERTY() bool bTruckReady = false;
	UPROPERTY() uint8 DrillMask = 0;  // bit 0 = ice drill 1, bit 1 = ice drill 2
	UPROPERTY() bool bRefuelled = false;
	UPROPERTY() bool bDeparted = false;
	UPROPERTY() bool bSurvived = true;
	UPROPERTY() float Suit = 86.0f;
	UPROPERTY() int32 Mode = 1;           // the difficulty this game was started in: 0 Exploration, 1 Survie, 2 Extreme
	UPROPERTY() float EvacLeft = -1.0f;   // Extreme internal clock, seconds; below 0, this game has none. Never shown, never ends the game (P4a)
	UPROPERTY() float EvacTotal = 0.0f;   // the countdown's length at the start, seconds
	UPROPERTY() bool bSuitAlarm = false;  // the suit's alarm has gone off (24c / P4.6)
	UPROPERTY() bool bSuitLeak = false;   // and it leaks: the suit empties faster outside a place with air
	UPROPERTY() float StormExposure = 0.0f; // seconds on foot, outside, in Storm weather (P4.6); alarm and leak read this
	UPROPERTY() float StormDrainMul = 1.0f; // live air-drain multiplier TickSky writes from Storm.json (P4.3); StormDrain() should return it
	UPROPERTY() float PlaySeconds = 0.0f;  // time in play this game (24h: the score sheet, the fastest departure)
	UPROPERTY() float ShipStart = 0.0f;    // the ship's fuel at the start (24h: what was delivered)
	UPROPERTY() uint8 RefineryVisits = 0;  // one bit per refinery the truck's tank was filled at (24h)
	UPROPERTY() uint8 Ending = 0;          // 0 playing, 1 the ship left, 2 unused (old window close, P4a never writes it), 3 the suit ran dry (24h)
	UPROPERTY() uint8 Unpinned = 0;        // brief 3.3 section 25: one bit per side mission taken off the HUD (see MJIds side missions)
	bool Evacuating() const { return EvacLeft >= 0.0f; }

	// Found objects
	UPROPERTY() bool bLamp = false;       // helmet lamp found
	UPROPERTY() bool bLampOn = false;     // switched on by holding Tab (43a: never on by itself)
	UPROPERTY() bool bTruckLights = true; // section 40a: the truck lights (Tab held 2 s in the truck); they come on when it is dark
	UPROPERTY() bool bPanelsDug = false;  // the buried panels of the offline robot
	UPROPERTY() int32 RadioStation = 0;   // cab and pocket share this playlist
	UPROPERTY() int32 RadioIndex = 0;     // track within the station
	UPROPERTY() bool bRadioMuted = false; // the player switched it off
	UPROPERTY() float RadioGain = 0.8f;   // 0..1, on top of the music slider (UMJAudio::RadioGain)
	UPROPERTY() uint8 CassetteMask = 0;   // one bit per lost tape found (Lost Tapes). 0 on a new game and on an old save

	// Time and weather
	UPROPERTY() float Hour = 8.5f;        // local hour, 0..24; one minute of play is one hour
	UPROPERTY() int32 Sol = 1;

	// Truck, trailer, ice and fuel
	UPROPERTY() float TruckCharge = 58.0f;
	UPROPERTY() bool bWindscreenBroken = false; // the cab no longer holds air (a scheduled storm event, 24d)
	UPROPERTY() bool bTrailerHitched = false;
	UPROPERTY() float TrailerFuel = 0.0f;
	UPROPERTY() float TruckIce = 0.0f;
	UPROPERTY() float DrillIce[2] = { 0.0f, 0.0f };
	UPROPERTY() float RefineryIce[2] = { 0.0f, 0.0f };
	UPROPERTY() float RefineryFuel[2] = { 30.0f, 0.0f }; // the earlier uncrewed trip left a little in refinery 1
	UPROPERTY() float ShipFuel = 0.0f;

	UPROPERTY() TArray<FMJBuildFact> Builds;
	UPROPERTY() TArray<FMJRobotFact> Robots;
	UPROPERTY() TArray<FName> Heard; // exchanges already played
	/** P9: Lena, Hiro and Amara have launched. Saved with the rest of the run. */
	UPROPERTY() bool bCrewGone = false;
	/** Absolute hour (Sol * 24 + Hour) when the mission was cut. Below 0, not yet. */
	UPROPERTY() float CutHour = -1.0f;
	/** Short calls after the fourth overstay step, one per 24 site hours. Not blocked by Heard. */
	UPROPERTY() int32 OverstayRelances = 0;

	void Init();
	bool HasGear(int32 i) const { return (GearMask >> i) & 1; }
	bool HasDrill(int32 i) const { return (DrillMask >> i) & 1; }
	int32 GearCount() const { return FMath::CountBits(GearMask); }
	int32 DrillCount() const { return FMath::CountBits(DrillMask); }
	bool IsBuilt(int32 i) const { return Builds.IsValidIndex(i) && Builds[i].State == EMJBuildState::Built; }
	EMJBuildState BuildState(int32 i) const { return Builds.IsValidIndex(i) ? Builds[i].State : EMJBuildState::Stored; }
	/** Required hub modules built (objective 6). */
	int32 HubCount() const;
	int32 BuiltCount() const;
	int32 RobotsOnline() const;
	float FuelMade() const { return RefineryFuel[0] + RefineryFuel[1] + TrailerFuel + ShipFuel; }
};

UCLASS()
class UMJSave : public USaveGame
{
	GENERATED_BODY()

public:
	UPROPERTY() FDateTime When;
	/** The game version that wrote it (brief 0.64): a save of another version is ignored, never offered or loaded. */
	UPROPERTY() FString Version;
	UPROPERTY() FString WhoWhere;
	UPROPERTY() EMJObjective Objective = EMJObjective::None;
	UPROPERTY() FMJFacts Facts;
	UPROPERTY() FVector PlayerLocation = FVector::ZeroVector;
	UPROPERTY() FRotator PlayerRotation = FRotator::ZeroRotator;
	UPROPERTY() FTransform TruckTransform;
	UPROPERTY() FTransform TrailerTransform;
	UPROPERTY() bool bDriving = false;
};

/** Save slots. 0 = quick (F5, F9), 1..3 = manual, 4 = automatic (step saves and every 3 minutes of play).
 *  Tests use their own slot names. Only saves written by this game version count (Exists, Load, MostRecent, Any). */
namespace MJSaves
{
	constexpr int32 QuickSlot = 0;
	constexpr int32 NumManual = 3;
	constexpr int32 AutoSlot = 4;
	constexpr int32 NumSlots = 5;
	void UseTestSlots(bool bTest);
	bool UsingTestSlots();
	FString SlotName(int32 Index);
	bool Exists(int32 Index);
	UMJSave* Load(int32 Index);
	bool Write(int32 Index, UMJSave* Save);
	void Delete(int32 Index);
	/** -1 if none. */
	int32 MostRecent();
	bool Any();
	/** Where the saves are written (a Shipping build: AppData\Local\MegaJam2026\Saved\SaveGames). */
	FString Folder();
	/** "date — who · where" or an "empty" label. */
	FText Describe(int32 Index);
}

DECLARE_MULTICAST_DELEGATE_TwoParams(FMJObjectiveChanged, EMJObjective /*From*/, EMJObjective /*To*/);

UCLASS()
class UMJMission : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY() FMJFacts Facts;
	FMJObjectiveChanged OnObjectiveChanged;

	EMJObjective Objective() const { return Current; }
	void Begin();
	void Restore(EMJObjective Saved, const FMJFacts& SavedFacts);
	/** Call after any fact changes: moves to the objective the facts call for. */
	void Advance();
	static bool CanTransition(EMJObjective From, EMJObjective To);
	static int32 Number(EMJObjective O) { return (int32)O; }
	/** The objective's number as shown on screen, for the path this mode takes (brief 3.2, 24f). */
	static int32 Shown(EMJObjective Objective, int32 Mode);

private:
	void SetObjective(EMJObjective Next);
	EMJObjective Wanted() const;
	EMJObjective Current = EMJObjective::None;
};
