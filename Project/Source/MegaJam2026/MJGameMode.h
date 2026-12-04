// The game mode owns the application state machine, builds the site, and applies the rules of the path.
// Its code is split by subject: MJGameMode.cpp (application, site, rules), MJOps.cpp (robots, urbanisation,
// ice and fuel, charging), MJSky.cpp (time, sky, weather), MJComms.cpp (who speaks), MJAir.cpp (doors and
// pressure), MJRescue.cpp (the crate when the air runs out), MJTest.cpp (test tools).
#pragma once

#include "CoreMinimal.h"
#include "Engine/GameInstance.h"
#include "GameFramework/GameModeBase.h"
#include "MJMission.h"
#include "MJGameMode.generated.h"

/** The sun over the site (MJSky.cpp). A high northern latitude in the Martian summer, near the ice: long days and
 *  short nights (brief 3.2 point 17). One minute of play is one hour, so a sol lasts about 24 minutes. */
namespace MJSun
{
	/** Height above the horizon, in degrees: up at 3, highest at noon (58), down at 21, 10 below at midnight. */
	float Elevation(float Hour);
	/** Compass direction, in degrees: it goes all the way round in a sol, 15 degrees an hour. */
	float Azimuth(float Hour);
}

class AMJThing;
class AMJTruck;
class UMJTracks;
class AMJRobot;
class AMJFx;
class AMJStones;
class AMJCharacter;
class AMJPlayerController;
class AMJHUD;
class ACameraActor;
class ADirectionalLight;
class APostProcessVolume;
class ASkyLight;
class AExponentialHeightFog;
class UInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;
class UStaticMeshComponent;
class USceneComponent;
class FJsonObject;

/** Application state. One at a time; only AMJGameMode::SetApp writes it, and it logs each transition. */
UENUM()
enum class EMJApp : uint8 { Boot, MainMenu, Starting, Playing, Paused, Departure, Report, Intro };

/** Sleeping through the night (brief 3.3, section 27). One at a time; only AMJGameMode::SetSleep writes it.
 *  Awake -> Settling (goodnight said, the view rises out over the shelter) -> Asleep (time x10) -> Waking -> Awake. */
enum class EMJSleep : uint8 { Awake, Settling, Asleep, Waking };

/** A sealed place's door (brief 3.3, section 30). One at a time; only AMJGameMode::SetDoor writes it. */
enum class EMJDoor : uint8 { Shut, Opening, Open, Closing };

/** The crate that comes when the air runs out (brief 3.35, P4.5). One at a time; only MJRescue.cpp writes it. */
enum class EMJRescue : uint8 { None, Fall, Landed, Walk, Black, Breath };

/** Quarters hold air only while a built solar panel stands this close (brief 3.35, P4.4). Named here so the
 *  test and the door code share one figure. About 40 m to start. */
namespace MJShelter
{
	constexpr float PowerMetres = 40.0f;
	constexpr float InsideRadiusCm = 1100.0f; // the drum around the quarters pivot that counts as inside
	constexpr float InsideHeightCm = 900.0f;
	constexpr float DoorAheadCm = 1450.0f;    // the airlock, past that drum, on the building's forward axis
	constexpr float DoorUpCm = 100.0f;
	constexpr float OpenReachCm = 420.0f;     // near the door it stays open long enough to step through
}

/** A place that holds air behind its own door ("sealed" in Site.json): the capsule today, the quarters in code. MJAir.cpp. */
struct FMJSealed
{
	FName Place;                 // the thing whose inside holds air
	FName Door;                  // the thing that is its door
	float Radius = 0.0f;         // cm: the inside, a drum around the place's pivot
	float Height = 0.0f;         // cm above the place's floor
	EMJDoor State = EMJDoor::Shut;
	float Clock = 0.0f;          // seconds in the state
	bool bShutKnown = false;
	bool bNeedsPower = false;    // quarters: no air unless a built solar is within MJShelter::PowerMetres
	FTransform ShutAt;           // the door where it closes
};

/** The fuel hose. One at a time; only AMJGameMode::SetFuel writes it. */
UENUM()
enum class EMJFuel : uint8 { Idle, Filling /* refinery -> truck tank */, Pumping /* truck tank -> ship */ };

/** Weather. One at a time; only AMJGameMode::SetWeather writes it. */
UENUM()
enum class EMJWeather : uint8 { Calm, Windy, Approaching, Storm, After };

/** The weather right now, blended: the one source the sky, the dust, the sound and the walk read (Docs/CIEL-METEO.md, section 3). */
struct FMJWeatherNow
{
	float Wind = 0.12f;          // 0 still .. 1 full storm
	float WindKmh = 12.0f;
	float WindYaw = 250.0f;      // where the wind blows toward, degrees (0 north, 90 east)
	float Dust = 0.0f;           // 0 clear .. 1 full storm (the same as StormAmount)
	float VisibilityM = 4000.0f; // how far one sees, metres
	float Fury = 0.0f;           // 0 .. 1: the black storm of the evacuation's last minutes (brief 3.2, 24b)
	float Gust = 0.0f;           // 0 .. 1: the gust blowing right now, already scaled by the dust (pass 0.65b: visibility pulses)
	/** How hard the wind pushes on a walker or the truck: nothing below a fresh wind, 1 in a storm, 1.6 in the black storm. */
	float Push() const { return FMath::Clamp((Wind - 0.25f) / 0.75f, 0.0f, 1.0f) * (1.0f + 0.6f * Fury); }
	FVector WindDir() const { const float A = FMath::DegreesToRadians(WindYaw); return FVector(FMath::Cos(A), FMath::Sin(A), 0.0f); }
};

/** The voice link (radio, orbit, Garf). One at a time; only AMJGameMode::SetComm writes it. */
UENUM()
enum class EMJComm : uint8 { Silent, Speaking, AwaitingReply };

/** What must happen when the level (re)starts. */
UENUM()
enum class EMJPending : uint8 { Menu, LoadSlot };

/** What using the thing in front of the player would do. */
/** One line of the objectives on the HUD (brief 3.3): what to do now, what comes next, what else counts. */
struct FMJObjectiveLine
{
	enum class EKind : uint8 { Now, Next, Open, Done };
	EKind Kind = EKind::Now;
	FString Text;
	FString Detail;
};

/** A side mission as the Comp and the HUD show it (brief 3.3, section 25). The main mission, lift-off, is not one of
 *  these: it is always followed. Id is the side mission's bit in FMJFacts::Unpinned. */
struct FMJSideMission
{
	int32 Id = 0;
	FString Title;
	int32 Have = 0;
	int32 Of = 0;
	bool bPinned = true;
	bool Done() const { return Have >= Of; }
};

struct FMJUse
{
	bool bFound = false;
	bool bAvailable = false;
	/** Using it opens its card (an object to take, a pile to choose from) instead of acting at once. */
	bool bInspect = false;
	FText Prompt;
	float HoldSeconds = 0.0f;
};

/** One object presented to the player: a thing to take, or a kit to place. */
struct FMJCard
{
	FString Icon;     // file in Content/Data/Ui, without extension
	FText Name;
	FText Text;
	FText Detail;     // one line of figures (work time, state)
	FText Action;     // what confirming does
	bool bEnabled = true;
	bool bInfo = false; // read only: no action, the use key closes it (the Wren-28 probe)
	int32 Build = -1; // a kit to place
};

struct FMJLine
{
	FName Who;        // garf, odette, lena, hiro, amara, elias
	FText Text;
	FString Key;      // the text key: its recorded voice, when there is one
	double Time = 0.0;
	float Seconds = 4.0f;
	FName Exchange;
	bool bReply = false;       // Elias's line: said only if the player answers
	FString NoReplyKey;        // what the other side says if he does not
};

struct FMJExchange
{
	FName Id;
	FString On;       // "objective" or "event"
	FString Value;
	float Delay = 0.0f;
	TArray<FMJLine> Lines;
};

struct FMJPlace
{
	FString NameKey;
	FName ThingId;
};

/** A place where robots and trucks recharge. */
struct FMJChargePoint
{
	FVector Where = FVector::ZeroVector;
	float Rate = 0.0f;       // percent per second for a robot, now (sun and weather included)
	bool bRobotsOnly = false;
	FString NameKey;
};

/** One line of the Comp list. */
UENUM()
enum class EMJDevice : uint8 { Garf, Suit, Robot, Truck, Fuel, Ship };

struct FMJDevice
{
	EMJDevice Kind = EMJDevice::Garf;
	int32 Index = 0;
	FText Name;
	FText Status;
	bool bGrey = false;
	FString Icon;
};

UCLASS()
class UMJGameInstance : public UGameInstance
{
	GENERATED_BODY()

public:
	virtual void Init() override;

	EMJPending Pending = EMJPending::Menu;
	int32 PendingSlot = 0;
	/** -MJTest: invincible, test save slots. */
	bool bTestMode = false;
	/** -MJAuto: scripted run through the whole path with captures, then quit. */
	bool bAutoRun = false;
	/** -MJSkipMenu: straight into a new game. */
	bool bSkipMenu = false;

	// Auto-run script position (test tool); kept here so it survives a level reload.
	int32 AutoStep = 0;
	float AutoClock = 0.0f;
	double FpsSeconds = 0.0;
	int64 FpsFrames = 0;
};

/** A small thing bolted on the return ship (dish, lamp): it shakes loose at lift-off and falls. One state at a time. */
enum class EMJFall : uint8 { Held, Falling, Down };
struct FMJFaller
{
	FVector Centre = FVector::ZeroVector; // in the ship mesh frame, cm
	float Start = 0.0f;                   // seconds after ignition
	float Rest = 10.0f;                   // height of its centre once down
	EMJFall Fall = EMJFall::Held;
	FTransform From;                      // where it broke loose
	FVector Velocity = FVector::ZeroVector;
	FVector SpinAxis = FVector::UpVector;
	float Spin = 0.0f;                    // degrees per second
	float DownAt = 0.0f;                  // T when it hit the sand
	FTransform Landed;
};

/** One gold blueprint on the ground (a cityPlan parcel). Hidden until the urbanization tool is on. */
struct FMJLot
{
	FName Id;
	FName Type;
	FTransform Where;
	float WidthM = 1.0f;  // east-west, metres, before yaw
	float DepthM = 1.0f;  // north-south, metres, before yaw
	int32 Ghost = INDEX_NONE;
	int32 Occupant = -1;  // build index once a kit has claimed it
	bool bTaken = false;  // a solid thing already stands here (a drill, a ship, the hub)
	bool bDrill = false;  // ice only; never a tunnel machine
	float AreaM2() const { return WidthM * DepthM; }
};

UCLASS()
class AMJGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AMJGameMode();
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

	// ---- Application state ----
	EMJApp App() const { return AppState; }
	void NewGame();
	/** At launch: the studio ident, then the recruiting ad, then the main menu (EMJApp::Intro). Esc, Space or a click skips it, from the first launch. */
	void StartIntro();
	void LoadSlot(int32 Slot);
	bool SaveSlot(int32 Slot);
	/** Writes the auto slot (MJ_Auto) with a small "Autosave" note, when the game allows it; false otherwise. */
	bool AutoSave(const TCHAR* Why);
	static constexpr float AutoSaveEvery = 180.0f; // seconds of play between two timed autosaves
	void QuickSave();
	void QuickLoad();
	void RequestPause();
	void Resume();
	void ReturnToMenu();
	void QuitGame();
	bool CanSave() const;

	// ---- Rules ----
	FMJUse DescribeUse(AActor* Actor) const;
	void Use(AActor* Actor);
	void OnEffort(float Seconds);
	void Depart();
	bool MissionComplete() const;
	/** Cards of a thing that is inspected (an object to take, the kits of a pile). Starts its reveal. */
	TArray<FMJCard> BeginInspect(AActor* Actor);
	/** The player confirms a card. Returns the build to place in gold, or -1. */
	int32 ConfirmCard(AActor* Actor, const FMJCard& Card);
	/** A blue kit the player carries and can put down (-1 none). */
	int32 CarriedKit() const;

	// ---- Urbanisation, robots, ice and fuel (MJOps.cpp) ----
	void OrderBuild(int32 Index, const FTransform* Where = nullptr);
	/** The Transport job this robot would take: fetch a kit at its pile, or carry the one it holds onto the chosen place. */
	bool HaulFor(const AMJRobot& Robot, struct FMJHaul& Out) const;
	void ShowGhost(int32 Index, bool bShown, const FTransform* Where = nullptr, bool bValid = true);
	/** Pile open, or a kit being placed: the gold plan shows. Off hides every blueprint. Kit is the build, or -1. */
	void SetCityPlan(bool bOn, int32 Kit = -1);
	/** The parcel under the crosshair. Its sheet hides so the kit outline stands there. -1 on none. */
	void SetPlanAim(int32 Lot);
	/** Smallest free parcel of this build's type that contains At, or INDEX_NONE. */
	int32 LotUnder(int32 Build, const FVector& At) const;
	/** The parcel this gold build already calls home (its old stand), or INDEX_NONE. */
	int32 HomeLot(int32 Build) const;
	FTransform LotTransform(int32 Lot) const;
	bool CityPlanOn() const { return bCityPlan; }
	FTransform BuildTransform(int32 Index) const;
	FVector BuildLocation(int32 Index) const;
	float BuildRatio(int32 Index) const;
	AMJRobot* Robot(int32 Index) const { return Robots.IsValidIndex(Index) ? Robots[Index] : nullptr; }
	void PlanRobot(AMJRobot* Robot);
	/** An attack on a robot we control. Nothing calls this yet. From is where the threat stands. */
	void OnThreatened(AMJRobot* Robot, const FVector& From);
	/** + or − on a Comp row of that robot: the wake percent, the recharge percent, or the tactic. */
	void AdjustAgency(int32 RobotIndex, int32 Row, int32 Delta);
	/** A robot works on its task for a moment; true when that task is finished. */
	bool RobotWork(AMJRobot* Robot, float DeltaSeconds);
	void RobotDone(AMJRobot* Robot);
	/** Charges the robot; false when there is nothing to charge from here. */
	bool RobotCharge(AMJRobot* Robot, float DeltaSeconds);
	void MovePriority(int32 RobotIndex, int32 Row, int32 Direction);
	/** Ticks or unticks the priority on that row (brief 3.2 point 20): an unticked priority is ignored. */
	void TogglePriority(int32 RobotIndex, int32 Row);
	FText RobotStatus(int32 Index) const;
	FText TaskText(int32 Index) const;
	void ChargePoints(TArray<FMJChargePoint>& Out) const;
	/** Percent per second the truck gains where it stands now, and from what (text key), if anything. */
	float TruckChargeRate(FString* SourceKey = nullptr) const;
	const TArray<FVector>& Obstacles() const { return ObstacleList; } // x, y, radius
	/** How many leading entries of Obstacles() are rocks. The rest are things that stand on the site. */
	int32 RockCount() const { return RockObstacles; }
	/** Nudges a stand point out of rocks. Buildings and piles are left where they are. */
	FVector ClearOfRocks(FVector At) const;
	float GroundZ(const FVector& At) const;
	/** The ground of the site: the Landscape saved in the map (Outils/Terrain). */
	bool IsGround(const AActor* Actor) const { return Actor && Actor == Ground; }
	bool IsRock(const AActor* Actor) const { return Actor && Actor == RockField; }
	FVector PlayerLocation() const;
	EMJFuel Fuel() const { return FuelState; }
	/** The return ship's fuel port, where the truck's hose plugs in. */
	FVector ShipPort() const;
	/** Multiplies robot speed, work and production (test tool only; 1 in play). */
	float WorkScale = 1.0f;
	AMJFx* Effects() const { return Fx; }
	AMJStones* StormStones() const { return Stones; }
	/** The loose sand that takes ruts and prints (display only). */
	UMJTracks* Sand() const { return Tracks; }
	/** A boot on the sand: bLeft / bRight which foot (both for a landing), bDeep a landing or a hop rather than a step. */
	void BootPrint(const FVector& At, float Yaw, bool bLeft, bool bRight, bool bDeep) const;
	/** Share of every track the wind fills each second: slow on a calm day, seconds in a storm. */
	float SandFillRate() const;

	// ---- Time, sky, weather (MJSky.cpp) ----
	EMJWeather Weather() const { return WeatherState; }
	const FMJWeatherNow& WeatherNow() const { return WeatherValues; }
	/** Debug and intro: hold a weather state (-1 gives the weather back to the clock). Hours > 0 releases it after that long. */
	void ForceWeather(int32 State, float Hours = 0.0f);
	/** The evacuation countdown, "44:12", or empty when this game has none (brief 3.2, 24a). */
	FString EvacText() const;
	/** Minutes a new evacuation lasts (mj.EvacMinutes, else MJIds::EvacMinutes). */
	static float EvacMinutesSetting();
	/** Minutes into the evacuation when the suit's alarm (false) or its leak (true) comes (24c). */
	static float SuitWearMinutes(bool bLeak);
	/** A storm rock breaks the truck's windscreen (24d): the cab no longer holds air. Heard, said, saved. */
	void BreakWindscreen();
	/** The storm wins (24h): the window closed (false) or the suit ran dry (true). A soft ending, never a death. */
	void StormWins(bool bAir);
	/** 0 at night, 1 in full sun; storms take most of it. */
	float Sunlight() const;
	float StormAmount() const { return StormNow; }
	bool IsDark() const;
	FString ClockText() const;

	// ---- Who speaks (MJComms.cpp) ----
	EMJComm Comm() const { return CommState; }
	/** Section 34: the mood is light (the calm loop's weather: no front, no storm, not the night). */
	bool LightMood() const;
	/** 0 calm .. 1 out of breath (section 39: the run slows to a tired jog as it rises). */
	float Breath() const { return BreathEffort; }
	/** Seconds left on the dusk/night Tab reminder (0 hidden). Section 43a. */
	float LampHint() const { return LampHintTime; }
	/** Section 34: Elias says a short line of his own (a whoop, a nervous word) if nobody is talking; one of the key's
	 *  variants (.alt1 ..). False when the channel was busy and nothing was said. */
	bool Exclaim(const FString& Key);
	/** The radio: next station, or on and off (the player's keys). */
	void RadioNext();
	void RadioToggle();
	bool IsRadioMuted() const { return bRadioMuted; }
	/** Section 40a(7): a track on in the same station (+1 next, -1 back). */
	void RadioTrack(int32 Delta);
	/** "Station · Track" for a few seconds after the radio changes; false when there is nothing to show. Alpha fades it. */
	bool RadioCaption(FString& Out, float& Alpha) const;
	/** Plays the current line's recorded voice, if any, and fits the line's time to it. */
	void SpeakLine();
	void Say(const FString& Key, const TArray<FString>& Args = {});
	/** The key this mode says: arc reminder, then mode, then a crew-gone ".orbit", then one ".altN". Empty: say nothing. */
	FString ResolveSpokenKey(const FString& Key) const;
	void Event(const FString& Name);
	/** The line being said now, and how far it is (0..1). */
	bool CurrentLine(FMJLine& Out, float& Ratio) const;
	void Reply();
	void ReportToOdette();
	const TArray<FMJLine>& CompLog() const { return Log; }

	// ---- Comp ----
	void OnCompPanel(bool bOpen);
	TArray<FMJDevice> Devices() const;
	int32 CompTopicCount() const;
	FText CompTopicLabel(int32 Index) const;
	void AskComp(int32 Index);
	FText ObjectiveTitle() const;
	FText ObjectiveDetail() const;
	/** While leaving is the objective: what else the site still offers, and that it counts at the end (empty when all done). */
	FText ObjectiveExtras() const;
	/** Every objective, by priority: the one now, the required ones after it, then what else counts at the end. */
	void ObjectiveLines(TArray<FMJObjectiveLine>& Out) const;
	/** The side missions of this game (those not on the main mission's path in this mode), the most useful first. */
	TArray<FMJSideMission> SideMissions() const;
	/** Pin or unpin a side mission on the HUD (section 25). */
	void TogglePin(int32 Id);
	/** Where Comp points now. */
	bool Guidance(FVector& Location, FText& Name) const;
	/** Inside the built quarters with the door shut and power (a built solar within MJShelter::PowerMetres).
	 *  The greenhouse and the charge station do not hold air (brief 3.35, P4.4). */
	bool InShelter(const FVector& At) const;
	/** Within the capsule's walls (brief 3.3, section 24). */
	bool InCapsule(const FVector& At) const;
	/** Section 30: inside a place that holds air of its own behind a door ("sealed" in Site.json: the capsule today, the
	 *  cabin of section 35 next), its door shut for a moment: the mask may come off. The truck is its own case (HasAir). */
	bool SealedAround(const FVector& At) const;
	/** Section 30: the door of a sealed place (or the capsule's hatch) swings open; it shuts by itself once he has gone
	 *  through. The first opening of the hatch is still the mission's. */
	void OpenSealedDoor(AMJThing* Door);
	/** The door belongs to a sealed place and is shut (Use opens it). */
	bool IsSealedDoorShut(const AMJThing* Door) const;
	/** The one question "is the player inside?" (brief 3.35, P4.4): the closed cab with a whole windscreen, the closed
	 *  capsule, or the powered quarters with the door shut. Wind, dust, the storm warning, sleep and the suit all read this.
	 *  An open door or a dead panel is not inside. */
	bool Indoors() const;
	/** Section 27: the player held Reply. Inside, at night, with nothing alarming: say goodnight and fall asleep. */
	bool TrySleep();
	/** While the sun is down (about 20 h 50 to sunrise near 3 h 10): sleep is offered, and its end is the dawn alarm. */
	bool SleepHours() const;
	EMJSleep Sleep() const { return SleepState; }
	/** How much faster the storm empties the suit and the truck: 1 in calm weather, more as the storm comes (point 10). */
	float StormDrain() const;
	FText WhoWhereWhen() const;
	FString WhoWhere() const;

	UPROPERTY() TObjectPtr<UMJMission> Mission;
	bool IsTestMode() const;
	/** Section 33a: -MJDrain forces the air to be consumed even in the test modes. */
	bool ForceSuitDrain() const;
	AMJThing* Thing(FName Id) const;
	AMJTruck* GetTruck() const { return Truck; }
	AMJHUD* Hud() const;
	AMJPlayerController* Player() const;
	AMJCharacter* Body() const;

	// ---- Test support (MJTest.cpp) ----
	void TickAuto(float DeltaSeconds);
	/** The end of a test run: quit, or with -MJHandoff hand the open game to the player. */
	void EndAutoRun();
	void Capture(const FString& Name);

private:
	void SetApp(EMJApp Next);
	void SetFuel(EMJFuel Next);
	void SetWeather(EMJWeather Next);
	void SetComm(EMJComm Next);
	void SetBuild(int32 Index, EMJBuildState Next);

	void BuildEnvironment();
	void BuildSite();
	void SpawnCityPlan(const TSharedPtr<FJsonObject>& Site);
	void BuildOps();
	void BuildStars();
	void BuildSkyBodies();
	void BuildDustWall();
	void TickDustWall(float DeltaSeconds);
	void ApplySkyBodies(float Hour, float Elevation, float Storm, const FVector& Eye);
	void RefreshObstacles();
	void ScatterRocks(const TSharedPtr<FJsonObject>& Config);
	AMJThing* SpawnThing(FName Id, const FString& MeshName, const FTransform& Transform);
	UStaticMesh* FindMesh(const FString& Name) const;
	FTransform PlayerStart() const;
	void StartPlaying(bool bFromSave);
	bool WriteSave(int32 Slot, bool bAuto);
	void EnterMenu();
	void ApplyFactsToWorld();
	void ApplySave(const UMJSave* Save);
	void OnObjective(EMJObjective From, EMJObjective To);
	void TickSuit(float DeltaSeconds);
	/** Section 26: the loose objects the player walks or charges into. */
	void TickLoose(float DeltaSeconds);
	/** R2: sit on the capsule chair or lie on the bunk (Use), get up (Use again, or any step). */
	void ToggleSeat(AMJThing* Seat);
	void TickSeat(float DeltaSeconds);
	bool IsSeated() const { return SeatedOn.IsValid(); }
	TWeakObjectPtr<AMJThing> SeatedOn;
	FVector SeatReturn = FVector::ZeroVector;
	float SeatClock = 0.0f;
	/** Section 30: the sealed places and their doors (MJAir.cpp). */
	TArray<FMJSealed> Sealed;
	void TickSealed(float DeltaSeconds);
	void SetDoor(FMJSealed& Place, EMJDoor Next);
	bool InsideSealed(const FMJSealed& Place, const FVector& At) const;
	/** A built solar panel stands within MJShelter::PowerMetres of that place. */
	bool ShelterPowered(FName PlaceId) const;
	/** The quarters are not in Site.json as a sealed place: the door is spawned once the site exists. */
	void EnsureQuartersSeal();
	/** Low air: Odette, then the crate (MJRescue.cpp). At empty, the walk, never a death. */
	void NoteLowAir();
	/** One rescue line. SayAs tags every line as a goodnight; this puts it on its own exchange so sleep does not wait on it. */
	void SayRescue(FName Who, const TCHAR* Key);
	void TickRescue(float DeltaSeconds);
	bool BeginRescueDrop();
	void BeginRescueWalk();
	void EnterRescueWalk();
	void EnterRescueBlack();
	void EnterRescueBreath();
	void EndRescue();
	void PlaceRescueEar();
	FVector LooseLastVelocity = FVector::ZeroVector;
	void TickDeparture(float DeltaSeconds);
	void TickBreath(float DeltaSeconds);
	void TickLampHint(float DeltaSeconds);
	void TickListen();
	void TickAmbience(float DeltaSeconds);
	void LoadMusic();
	void TickRadio(float DeltaSeconds);
	/** The weather's music when the radio is off: five loops cross-faded on the weather and the hour (Music.json "moods"). */
	void TickMood(float DeltaSeconds);
	/** Brief 3.3: when the hub's last required piece is up, the camera circles the base for a few seconds, no HUD. */
	void StartHubShot();
	void TickHubShot(float DeltaSeconds);
	void StopMood(float FadeSeconds);
	void PlayRadioTrack();
	/** Copies station, track, mute and volume from Facts (new game defaults, or a loaded save). */
	void ApplyRadioFromFacts();
	/** Stations from Music.json. A hidden station is listed only for cassettes already found. */
	void RebuildRadioStations();
	/** Bit set, station list rebuilt. If the radio is on, it moves to that tape's track. */
	void FoundCassette(int32 Index);
	/** Title, lift-off and report music, from Music.json; empty when the track is not in the game. */
	FName MusicFor(const TCHAR* Moment, FName Fallback = NAME_None);
	/** The return ship's legs and stairs: separate things on the site, attached to the ship until lift-off. */
	void SpawnShipGround(AMJThing* Ship);
	/** Lift-off, T seconds after ignition: legs and stairs left on the ground and thrown about, things nearby shaken. */
	void BlastShipGround(float T, float DeltaSeconds);
	/** Before ignition: the truck drives itself clear of the pad. */
	void DriveTruckClear(float DeltaSeconds);
	/** After ignition: the burnt patch under the pad. */
	void BurnPad(float T);
	void TickFx(float DeltaSeconds);
	void TickTracks(float DeltaSeconds);
	void TickOps(float DeltaSeconds);
	void TickSky(float DeltaSeconds);
	void TickComms(float DeltaSeconds);
	void ApplySky();
	void LoadExchanges();
	void StartExchange(const FMJExchange& Exchange);
	void NextLine();
	void FinishRun();
	void StartDrill(int32 Index, bool bQuiet);
	void ShowBuilding(int32 Index);
	void RefreshCityPlan();
	void ReleaseLot(int32 Build);
	void BindLotsFromFacts();
	void UnearthThing(AMJThing* T);
	FVector PlaceLocation(FName ThingId) const;
	FString NearestPlaceName() const;
public:
	// The Comp's gear row names what is still missing (R9).
	FString MissingGearList() const;
private:
	bool TruckNear(const FVector& Where, float Radius) const;
	FVector RingSpot(const FVector& Centre, float Radius, int32 Slot) const;

	EMJApp AppState = EMJApp::Boot;
	EMJFuel FuelState = EMJFuel::Idle;
	EMJWeather WeatherState = EMJWeather::Calm;
	FMJWeatherNow WeatherValues;
	int32 ForcedWeather = -1;     // a state held by ForceWeather, or -1
	float ForcedHours = 0.0f;     // > 0: game hours left before the clock takes over again
	EMJComm CommState = EMJComm::Silent;
	int32 FuelRefinery = 0;
	bool bRefineryHoseSaid[2] = { false, false }; // comp.fuel.filling, once per refinery until that hose comes off

	UPROPERTY() TMap<FName, TObjectPtr<AMJThing>> Things;
	UPROPERTY() TArray<TObjectPtr<AMJThing>> Ghosts;
	TArray<int32> UnfoldStep; // per build: the unfold stage last shown, for the sound and dust of the next one
	UPROPERTY() TArray<TObjectPtr<AMJThing>> PlanGhosts; // one gold blueprint per city parcel
	UPROPERTY() TArray<TObjectPtr<AMJThing>> RoadGhosts; // flat gold strips, kind "road" only
	UPROPERTY() TArray<TObjectPtr<AMJRobot>> Robots;
	UPROPERTY() TObjectPtr<AMJTruck> Truck;
	UPROPERTY() TObjectPtr<AMJFx> Fx;
	UPROPERTY() TObjectPtr<AMJStones> Stones;
	UPROPERTY() TObjectPtr<UMJTracks> Tracks;
	float SandLiftClock = 0.0f; // sand the wind lifts off the tracks, owed
	FVector WheelLast[6];          // where each wheel of the truck last marked the sand
	bool bWheelDown[6] = { false, false, false, false, false, false };
	UPROPERTY() TObjectPtr<ACameraActor> MenuCamera;
	UPROPERTY() TObjectPtr<ACameraActor> CineCamera;
	UPROPERTY() TObjectPtr<ACameraActor> HubCamera;        // the shot of the finished hub
	UPROPERTY() TObjectPtr<AActor> HubShotReturn;          // what the player looked through before it
	float HubShotTime = -1.0f;                             // seconds into the hub shot; below 0, no shot
	FVector HubShotCentre = FVector::ZeroVector;
	float HubShotYaw = 0.0f;
	bool bHubShotPending = false;                          // waits until the player is on foot or nearly stopped

	// Sleep (section 27): MJSleep.cpp.
	void SetSleep(EMJSleep Next);
	void TickSleep(float DeltaSeconds);
	/** At nightfall, one or two of the crew wish goodnight on the radio, each in their own way. Once a sol. */
	void CrewGoodnight();
	/** A line from code for someone other than Garf, after what is already queued (no recorded voice needed). */
	void SayAs(FName Who, const FString& Key);
	EMJSleep SleepState = EMJSleep::Awake;
	float SleepClock = 0.0f;                               // real seconds in the sleep state
	bool bSleepDawn = false;                               // woken by the company alarm at dawn (not by a key or an alert)
	float SleepBlack = -1.0f;                              // section 31: real seconds since dawn began the fade to black; < 0 = not fading
	float SleepSavedMaxDilation = 20.0f;                   // the world's max time dilation, raised while the night speeds up
	int32 GoodnightSol = 0;                                // the sol the crew last said goodnight
	FVector SleepCentre = FVector::ZeroVector;             // the shelter slept in
	float SleepYaw = 0.0f;
	UPROPERTY() TObjectPtr<ACameraActor> SleepCamera;
	UPROPERTY() TObjectPtr<AActor> SleepReturn;
	UPROPERTY() TObjectPtr<AActor> RockField;
	UPROPERTY() TObjectPtr<AActor> Ground;
	UPROPERTY() TObjectPtr<ADirectionalLight> Sun;
	UPROPERTY() TObjectPtr<ADirectionalLight> FillLight;
	UPROPERTY() TObjectPtr<ADirectionalLight> NightLight;
	UPROPERTY() TObjectPtr<ASkyLight> SkyLight;
	UPROPERTY() TObjectPtr<AExponentialHeightFog> Fog;
	UPROPERTY() TObjectPtr<AActor> StarDome;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> StarMaterial;
	// The night sky's bodies (MJSky.cpp): Phobos, Deimos, the Earth, a few relay satellites.
	UPROPERTY() TObjectPtr<AActor> SkyBodies;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> Phobos;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> Deimos;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> EarthDot;
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> Satellites;
	UPROPERTY() TArray<TObjectPtr<UMaterialInstanceDynamic>> BodyMaterials; // Phobos, Deimos, Earth, satellites
	// The wall of dust that comes in from upwind before a storm (MJSky.cpp).
	UPROPERTY() TObjectPtr<AActor> DustWall;
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> DustWallPuffs;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> DustWallMaterial;      // the dark foot of the wall
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> DustWallCrownMaterial; // its towering, lighter crown (pass 0.65b)
	TArray<FVector> DustWallBaseAt, DustWallBaseScale; // each puff at rest; TickDustWall makes them billow around it
	float DustWallT = 0.0f;   // 0 far beyond the mountains .. 1 at the site
	// The level's grade (MJGameMode.cpp): exposure, vignette, grain and colour, darkened by the storm (pass 0.65b).
	UPROPERTY() TObjectPtr<APostProcessVolume> Grade;

	TArray<FMJPlace> Places;
	TArray<FVector> ObstacleList;
	int32 RockObstacles = 0;
	TArray<FTransform> BuildHome;        // where each gold build stood; a parcel of its type
	TArray<FMJLot> Lots;
	bool bCityPlan = false;
	int32 PlanKit = -1;
	int32 PlanAim = -1;
	TMap<FName, FTransform> Unburied;    // where a half-buried thing rests once dug out
	FName PinnedPlace;
	double PinnedUntil = 0.0;

	// Who speaks
	TArray<FMJExchange> Exchanges;
	TArray<FMJLine> Queue;
	TArray<FMJLine> Log;
	FMJLine Line;
	float LineClock = 0.0f;
	float ReplyClock = 0.0f;
	float ObjectiveClock = 0.0f;
	TArray<TPair<FName, float>> PendingExchanges; // id, seconds left

	// Weather and sky (display values follow the state; they are not states)
	float WeatherClock = 0.0f;
	float StormNow = 0.0f;
	float StormDust = 0.0f;
	float SkyClock = 0.0f;
	bool bWasDark = false;
	int32 EvacStage = 0;
	float GlassClock = 0.0f; // seconds of storm strong enough to break the windscreen, toward the next roll (24d) // 1 wind, 2 front, 3 storm, 4 black storm (24b); 0 before the first or with no evacuation

	// Timers of sequences (displays and scripted beats, not states).
	float StateTime = 0.0f;
	bool bOrbitReached = false; // this lift-off has raised orbit_reached; the report waits until those lines finish
	float IntroClock = 0.0f;
	int32 IntroStep = 0;
	bool bWarned25 = false;
	bool bWarned10 = false;
	float SuitBeepClock = 0.0f;                            // until the next discreet low-suit beep
	bool bTruckPlugged = false;                            // parked at a charge point
	bool bWarnedTruck = false;
	FTransform StartTransform;
	FTransform MenuCameraBase;
	FVector ShipBase = FVector::ZeroVector;
	UPROPERTY() TArray<TObjectPtr<AMJThing>> ShipGround;   // 4 legs, then the stairs
	TArray<FTransform> ShipGroundFrom;                     // where each stood at ignition
	TArray<float> ShipGroundTurn;                          // signed fall angle of each, in degrees
	UPROPERTY() TObjectPtr<AMJThing> ShipPorch;            // the porch at the hatch: falls off and rolls away
	FTransform ShipPorchFrom;
	float ShipPorchRoll = 0.0f;                            // signed: the side it rolls to
	UPROPERTY() TArray<TObjectPtr<AMJThing>> ShipFallers;
	TArray<FMJFaller> ShipFalls;
	FVector CineBase = FVector::ZeroVector;
	float BreathEffort = 0.0f;                             // 0 calm .. 1 out of breath (display: the breathing sound)
	float BreathClock = 0.0f;                              // time into the current breath
	int32 BreathVariant = 0;                               // last breath file used, so two in a row differ
	bool bBreathFalling = false;
	bool bBreathGotIn = false;                             // this cycle played the inhale, so the exhale may follow
	bool bBreathShots = false;                             // the one-shots have taken the place of A_Breath_Loop
	FName BreathCue = NAME_None;                           // last inhale or exhale cue (a scripted run logs it)
	float BreathMute = 0.0f;                               // breath stays quiet this long after Elias (43a)
	float LampHintTime = 0.0f;                             // seconds left on the Tab reminder
	int32 LampHintShows = 0;                               // 0 not yet, 1 dusk shown, 2 night shown or he answered
	float GustClock = 8.0f;                                // until the next gust
	int32 GustLast = 0;
	float BedClock = 0.0f;                                 // until the places heard are checked again
	struct FMJStation
	{
		FString Name;
		TArray<FName> Cues;
		TArray<FString> Titles;
		TArray<int32> Cassettes; // cassette bit for a Lost Tapes track, -1 on a public station
		bool bHidden = false;    // out of the N cycle until one of its cassettes is found
	};
	TArray<FMJStation> RadioStations;                      // the radio's stations (Music.json), tracks that exist only
	TMap<FString, FName> MusicMoments;                     // title, liftoff, report
	TArray<FName> MoodCues;                                // calm, tense, storm, blackstorm, night (Music.json "moods")
	TArray<float> MoodLevels;                              // each loop's level now, 0 .. 1
	int32 RadioStation = 0;
	int32 RadioIndex = 0;                                  // the track within the station
	FName RadioCue = NAME_None;                            // the song StartLoop last keyed as "Radio"
	double RadioShownAt = -100.0;                          // when the caption last changed (real seconds)
	bool bRadioMuted = false;                              // the player switched it off
	bool bRadioOn = false;                                 // a track is playing
	UPROPERTY() TObjectPtr<ACameraActor> PadCamera;       // the last look at the pad, once the ship is gone
	UPROPERTY() TObjectPtr<class UDecalComponent> Scorch;  // the burnt ground the engines leave
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> ScorchMaterial;
	FVector TruckAway = FVector::ZeroVector;              // where the truck drives itself before ignition
	float MeshYaw = 0.0f;
	float FxTruckClock = 0.0f;
	float FxDrillClock = 0.0f;
	float FxLiftClock = 0.0f;
	float OpsClock = 0.0f;
	float AutoSaveClock = 0.0f;                            // seconds of play since the last autosave

	// The crate (MJRescue.cpp). None until the air is low enough that Odette calls one.
	EMJRescue RescuePhase = EMJRescue::None;
	float RescueClock = 0.0f;
	FVector RescueLanding = FVector::ZeroVector;
	bool bRescueWalk = false;                              // the tank is empty: walk as soon as the crate is open
	bool bRescueLocked = false;                            // SetIgnoreMoveInput was counted once
	bool bRescueHit = false;
	bool bDropFallPlayed = false;                          // A_Drop_Fall once, at the start of the fall
	bool bDropInflatePlayed = false;                       // A_Drop_Inflate once, as the pod crosses 25 m
	float DropInflateAt = -1.0f;                           // RescueClock when the balloons inflated
	bool bAirEarly = false;
	bool bAirHold = false;
	bool bAirEta = false;
	int32 RescueBongs = 0;
	UPROPERTY() TObjectPtr<AActor> RescueCrate;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> RescueHull;
	UPROPERTY() TObjectPtr<USceneComponent> RescueEar;
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> RescueBalloons;
};
