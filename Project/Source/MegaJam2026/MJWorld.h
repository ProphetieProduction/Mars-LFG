// What stands on the site: usable things, the truck, the robots, and the simple effects.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "MJWorld.generated.h"

class UStaticMeshComponent;
class USkeletalMeshComponent;
class UBoxComponent;
class UCameraComponent;
class UPointLightComponent;
class USpotLightComponent;
class UMaterialInstanceDynamic;
class AMJGameMode;

UENUM()
enum class EMJThing : uint8
{
	Scenery,
	Gear,         // Index = MJIds::Gear
	Hatch,        // capsule door
	Panel,        // loose hull plate over a piece of gear
	Drill,        // ice drill, Index = 0 / 1
	Pile,         // crates of things to build: Index 0 = hub, 1 = tunnel machine
	Building,     // Index = MJIds::Builds, hidden until built
	Refinery,     // Index = 0 / 1
	ReturnShip,   // also takes the truck's hose at its fuel port
	Recharge,     // capsule life-support port
	Lamp,         // helmet lamp, to find
	Kit,          // portable solar panels, folded: Index = MJIds::Builds
	BuriedPanels, // the panels that fed the offline robot
	Memorial,     // something to look at and leave where it is (the Wren-28 probe): a card with no "Take"
	Seat,         // R2: the chair (Index 0) or the bunk (Index 1) in the capsule: Use sits him down or lies him down, Use or a step gets him up
	Cassette      // a lost tape (Index = bit in FMJFacts::CassetteMask). Use takes it onto the radio
};

/** A mesh on the site. Scenery by default; the game mode gives it a role. Moves only through MoveTo. */
UCLASS()
class AMJThing : public AActor
{
	GENERATED_BODY()

public:
	AMJThing();
	virtual void Tick(float DeltaSeconds) override;

	UPROPERTY() TObjectPtr<USceneComponent> Root;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> Mesh;
	/** Optional turning part (drill string, cutterhead). */
	UPROPERTY() TObjectPtr<UStaticMeshComponent> Spinner;
	UPROPERTY() TObjectPtr<UPointLightComponent> Lamp;

	FName Id;
	EMJThing Kind = EMJThing::Scenery;
	int32 Index = 0;
	/** Seconds of holding the Use key; 0 = one press. */
	float HoldSeconds = 0.0f;
	bool bUsable = false;
	float SpinRate = 0.0f;
	/** The spinner turns about its own X axis instead of Z. */
	bool bSpinAboutX = false;

	void MoveTo(const FVector& Location, const FRotator& Rotation, float Seconds);
	bool IsMoving() const { return MoveTime < MoveDuration; }
	void SetShown(bool bShown);
	void AddSpinner(UStaticMesh* SpinnerMesh, const FVector& RelativeLocation);
	void SetLamp(bool bOn, const FLinearColor& Colour, const FVector& RelativeLocation, float Intensity = 6000.0f, float Radius = 1400.0f);
	/** Shows the mesh as a placement outline (gold or pale blue): no collision, one see-through material. */
	void MakeGhost(const FLinearColor& Colour);
	void SetGhostColour(const FLinearColor& Colour, float Opacity);
	/** Radius of the footprint, in centimetres. */
	float Footprint() const;

	// Brief 3.3, section 26: a small loose object lying on its own (tool kit, crate, cell, kit) is not welded to the
	// ground. Walking into it pushes it over the sand, charging into it tips it on its side; then it settles. Simple and
	// kinematic, moved only by AMJGameMode::TickLoose: no rigid body, so nothing sinks through the sand or flies off.
	bool bLoose = false;
	bool bLooseStarted = false;     // pushed at least once: lifted out of its bed of sand
	bool bToppled = false;
	FVector LooseVelocity = FVector::ZeroVector;
	FQuat LooseRest = FQuat::Identity; // the rotation it settles back to
	float LooseLean = 0.0f;            // degrees, toward the push, while it slides
	float LooseLift = 0.0f;            // how high its pivot rides over the sand (on its side, half its depth)

private:
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> GhostMaterial;
	FVector FromLocation, ToLocation;
	FQuat FromRotation, ToRotation;
	float MoveTime = 0.0f;
	float MoveDuration = 0.0f;
};

/** Truck states: one at a time, written only by AMJTruck::SetState. */
UENUM()
enum class EMJTruckState : uint8 { Dormant, Ready, Driven, Autopilot };
/** What the driver looks through: the cab, or the cameras on the nose and at the rear. One at a time, set by AMJTruck::SetView. */
enum class EMJTruckView : uint8 { Cab, Nose, Rear };
/** The windscreen wipers: parked, or one stroke up then back. Written only by AMJTruck::SetWiper. */
UENUM()
enum class EMJWiper : uint8 { Parked, Up, Down };

UCLASS()
class AMJTruck : public APawn
{
	GENERATED_BODY()

public:
	AMJTruck();
	virtual void Tick(float DeltaSeconds) override;

	UPROPERTY() TObjectPtr<UBoxComponent> Body;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> Mesh;
	UPROPERTY() TObjectPtr<UCameraComponent> Camera;
	UPROPERTY() TObjectPtr<UCameraComponent> NoseCamera;
	UPROPERTY() TObjectPtr<UCameraComponent> RearCamera;
	UPROPERTY() TObjectPtr<USpotLightComponent> Headlights;
	/** Section 40a(2): the other lights that come on with the headlights: 3 more at the front, 2 on the sides, 1 at the rear. */
	UPROPERTY() TArray<TObjectPtr<USpotLightComponent>> ExtraLights;
	bool bLightsOn = false;
	/** A soft light in the cab roof, on while the motor runs: the driver sees the dashboard and the wheel. */
	UPROPERTY() TObjectPtr<class UPointLightComponent> CabLight;
	/** The fuel hose: short rubber pieces laid end to end in the world, hidden while it is put away. */
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> Hose;
	/** The two windscreen wipers (SM_Wiper), laid on the glass and swung by TickGlass: [0] the driver's side, [1] the other. */
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> Wipers;

	/** GarfTruck concept 3 (brief 3.3, section 28): the parts around SM_GarfTruck_Body, made by BuildParts when the
	 *  body mesh is a GarfTruck. Wheels, arms and shocks: 0-2 left side front to rear, 3-5 right (as WheelAt). */
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> Wheels;
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> Arms;
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> Shocks;
	/** [0] left (driver's, -Y), [1] right. Hinged at the front. */
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> Doors;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> Glass;
	/** Query box on the panes, named GlassUse. Stays up when the mesh is hidden, so the hole can still be aimed at. Not a movement collider. */
	UPROPERTY() TObjectPtr<UBoxComponent> GlassUse;
	/** Broken pane pulled. The hole stays open, and the cab still has no air, while bWindscreenBroken is set. Not on FMJFacts. */
	bool bGlassOut = false;
	/** Carrying the spare pane from the crate by the pile. Cleared when that pane is seated. Not on FMJFacts. */
	bool bSpareGlass = false;
	/** The crate has been emptied. Stays set after the pane is seated, so a later break has no second spare. Not on FMJFacts. */
	bool bSpareTaken = false;
	/** Shows or hides the pane, the wipers, and the dust cards on the panes. GlassUse stays. */
	void ShowPane(bool bIn);
	UPROPERTY() TObjectPtr<UStaticMeshComponent> Cab;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> SteerWheel;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> WinchDrum;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> WinchChain;
	/** The body is the GarfTruck (its parts are built): the cameras, wheels and couplings use its numbers. */
	bool IsGarf() const { return bGarf; }
	/** A door opens, stays open this long, and shuts by itself (a pressurised place, section 24). Side: 0 left, 1 right. */
	void OpenDoor(int32 Side, float OpenSeconds);
	/** The door on the side of this point (0 left, 1 right). */
	int32 DoorSide(const FVector& At) const;

	/** The driver asks for a stroke of the wipers (Wipers action); one more waits if a stroke is under way. */
	void Wipe();
	EMJWiper WiperState() const { return Wiper; }
	/** 0 clean .. 1 caked: the dust on the glass, and what is left where the wipers pass. */
	float GlassDust() const { return DustOnGlass; }
	float WipedDust() const { return DustWiped; }

	EMJTruckState State() const { return TruckState; }
	/** Its motor answers Throttle and Steer: a player drives it, or the game does (Autopilot, at lift-off). */
	bool MotorOn() const { return TruckState == EMJTruckState::Driven || TruckState == EMJTruckState::Autopilot; }
	EMJTruckView View() const { return TruckView; }
	void SetView(EMJTruckView Next);
	UCameraComponent* ViewCamera() const;
	/** How far the driver may turn the view: the cab lets the head turn far, the outside cameras less. */
	float ViewYawLimit() const { return TruckView == EMJTruckView::Cab ? 115.0f : 70.0f; }
	void SetState(EMJTruckState Next);

	/** Set every frame by the player controller while driven. */
	float Throttle = 0.0f;
	float Steer = 0.0f;
	bool bBrake = false;
	/** Cab look, relative to the truck. */
	FRotator Look = FRotator::ZeroRotator;
	/** Held by the driver: more torque and 60 km/h, ramped over 1.5 s. No reserve and no cutoff (43a). */
	bool bBoost = false;
	/** Set by the game mode: battery flat (crawls). */
	bool bLimp = false;
	/** Set by the game mode: 0 empty .. 1 full fuel tank on the bed. The weight makes everything slower to start, to stop and to turn. */
	float FuelLoad = 0.0f;

	float SpeedMs() const { return Speed / 100.0f; }
	/** Below this speed (m/s) the truck counts as stopped: the way out is offered, and it can be boarded (brief 3.35, P1.15). */
	static constexpr float StoppedBelowMs = 1.5f;
	bool IsStopped() const { return FMath::Abs(SpeedMs()) < StoppedBelowMs; }
	/** Sideways speed over the ground, m/s (+ to the right): the slide. */
	float SlipMs() const { return Slip / 100.0f; }
	/** Wheels on the ground (false in the air over a bump). */
	bool OnGround() const { return bGrounded; }
	/** How deep the wheels stand in the sand, cm (average of the six; negative on berms). */
	float SandSinkCm() const { return SandSink; }
	/** 0..1 how far the continuous boost has ramped. Kept so the drift log still compiles. */
	float BoostLeft() const { return BoostBlend; }
	/** Same ramp, for the battery drain. */
	float BoostAmount() const { return BoostBlend; }
	bool Boosting() const { return bBoosting; }
	/** Body-relative point where the driver's eyes sit. The character camera is seated here (43a). */
	FVector DriverEye() const;
	/** This frame's cab shake, in the truck's axes. The driver's camera adds it. */
	FVector ViewJolt() const { return Jolt; }
	/** How hard it last came down (cm/s), given once: the game mode throws the dust. */
	float TakeLanding() { const float Hit = LandingHit; LandingHit = 0.0f; return Hit; }
	/** Degrees the view opens with speed and boost (the player controller adds it to the setting). */
	float ViewKick() const { return FovKick; }
	/** The wheel as it is turned now, -1 .. 1. */
	float Wheel() const { return SteerNow; }
	/** Where a wheel meets the ground (x, y): 0-2 left side front to rear, 3-5 right side. */
	FVector WheelAt(int32 Index) const;
	/** How much heavier than the old empty truck. Empty, fuel and the rest of the feel live in MJTruckFeel (MJWorld.cpp). */
	float Mass() const;
	/** Top speed now, cm/s: about 45 km/h, 60 while the boost is ramped up, less with a full tank. */
	static constexpr float CruiseSpeed = 1250.0f;
	float TopSpeed() const;
	/** 0..1, how hard the motor has been working lately (display, and the hum). */
	float Load() const { return MotorLoad; }
	void SnapToGround();
	FVector ExitLocation() const;
	/** The hose coupling on the tank's valve cabinet, over the tailgate. */
	FVector HoseOutlet() const;
	/** The fuel hose, from the tank's coupling to a port (the return ship's), sagging to the ground; or put away. */
	void ShowHose(bool bShown, const FVector& To = FVector::ZeroVector, const AActor* Port = nullptr);
	void SetLights(bool bOn);

private:
	EMJTruckState TruckState = EMJTruckState::Dormant;
	EMJTruckView TruckView = EMJTruckView::Cab;
	float Speed = 0.0f; // cm/s along forward
	float Slip = 0.0f;  // cm/s to the right: the tyres letting go
	float VelZ = 0.0f;  // cm/s up
	float SandSink = 0.0f;
	float WheelSink[6] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
	float LastGroundZ = 0.0f;
	bool bGrounded = true;
	bool bGroundKnown = false;
	float AirTime = 0.0f;
	float LandingHit = 0.0f;
	float BoostBlend = 0.0f; // 0 off .. 1 full, over 1.5 s either way
	bool bBoosting = false;
	float FovKick = 0.0f;
	float Shake = 0.0f;      // 0..1, the view trembling
	FVector Jolt = FVector::ZeroVector; // the shake, in truck axes, for the driver's camera
	float LeanRate = 0.0f, SquatRate = 0.0f; // the body on its springs
	float Dip = 0.0f;        // cm the body sinks on its springs after a landing
	float RiseRate = 0.0f;   // cm/s the ground under the wheels climbs, smoothed
	float SteerNow = 0.0f;
	float NextFeelLog = -1.0f; // world time of the next TruckFeel line (driven only, at most once a second)
	float MotorLoad = 0.0f;
	float LastPitch = 0.0f, LastRoll = 0.0f;   // for the springs' knocks
	float BumpCooldown = 0.0f;
	FVector HoseFrom = FVector::ZeroVector, HoseTo = FVector::ZeroVector; // the ends the hose was last laid between
	bool bWasBraking = false;
	float Lean = 0.0f;
	float Squat = 0.0f;
	float GroundHeight(const FVector& At, bool& bHit) const;

	/** GarfTruck parts (section 28): built once the body mesh is known, then posed every frame. */
	void BuildParts();
	void TickParts(float Dt, float AccelNow, float Sideways);
	bool bGarf = false;
	bool bPartsTried = false;
	float WheelSpin = 0.0f;                   // radians the wheels have turned
	float WheelTravel[6] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f }; // cm each wheel stands above (+) or below its rest on its arm
	float DoorOpen[2] = { 0.0f, 0.0f };       // 0 shut .. 1 open
	float DoorHold[2] = { 0.0f, 0.0f };       // seconds it stays open before it shuts by itself
	FVector2D ChainSwing = FVector2D::ZeroVector;     // radians: toward the front (X), toward the right (Y)
	FVector2D ChainSwingRate = FVector2D::ZeroVector;

	/** The glass:its dust builds in the wind and the storm, the wipers clear their arcs a little at each stroke. */
	void TickGlass(float Dt);
	void SetWiper(EMJWiper Next);
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> GlassMaterial;
	EMJWiper Wiper = EMJWiper::Parked;
	float WiperClock = 0.0f;      // seconds into the current half stroke
	bool bWipeWaiting = false;    // one more stroke asked for during this one
	bool bWiperHinted = false;    // the key was shown once, the first time the glass got dirty
	float DustOnGlass = 0.06f;
	float DustWiped = 0.06f;
	float CleanBefore = 0.06f, CleanAfter = 0.06f; // in the arcs, before and after the stroke under way
};

/** Robot states: one at a time, written only by AMJRobot::SetState. */
UENUM()
enum class EMJRobotState : uint8 { Offline, NoSignal, Idle, Travelling, Working, Charging, Following };

UENUM()
enum class EMJTask : uint8 { None, Charge, Fetch, Build, IceLoad, IceDrop, Follow, Flee, Haul };

struct FMJRobotTask
{
	EMJTask Kind = EMJTask::None;
	int32 Index = 0;
	FVector Goal = FVector::ZeroVector;
	float Reach = 150.0f;   // close enough, in centimetres
	float Seconds = 0.0f;   // fixed work time (loading, unpacking); builds go by their own progress
};

/** A site robot. It is given priorities, never orders: it asks the game mode what there is to do. */
UCLASS()
class AMJRobot : public AActor
{
	GENERATED_BODY()

public:
	AMJRobot();
	virtual void Tick(float DeltaSeconds) override;

	UPROPERTY() TObjectPtr<USceneComponent> Root;
	/** Humanoid body. Hidden, with no mesh, when the skeletal asset fails to load. */
	UPROPERTY() TObjectPtr<USkeletalMeshComponent> Mesh;
	/** Old SM_Robot. Shown only when the skeletal body did not load. */
	UPROPERTY() TObjectPtr<UStaticMeshComponent> Fallback;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> Arm;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> Load;
	UPROPERTY() TObjectPtr<UPointLightComponent> Lamp;

	int32 Index = 0;
	EMJRobotState State() const { return RobotState; }
	void SetState(EMJRobotState Next);
	const FMJRobotTask& Task() const { return Current; }
	/** Travel to the task's goal; work starts on arrival. */
	void SetTask(const FMJRobotTask& Next);
	/** Drop what is not committed and ask again (the player changed the priorities). */
	void Replan();
	/** Build this robot has parts for (-1 none), and whether it carries ice. */
	int32 PartsFor = -1;
	bool bHasIce = false;
	float WorkLeft = 0.0f;
	/** Seconds since OnThreatened. At or above MJAgency::ThreatCalm the tactic lets go. */
	float ThreatAgo = 1000.0f;
	FVector ThreatFrom = FVector::ZeroVector;
	/** Tactic says hold still. Idle, and it does not ask for a task until the threat is gone. */
	bool bHunker = false;
	/** The alarm for this threat has already rung. */
	bool bThreatAlarmed = false;
	void NoteThreat(const FVector& From) { ThreatFrom = From; ThreatAgo = 0.0f; }
	void ShowLoad(bool bShown);
	void Place(const FVector& Location, float Yaw, bool bLying);

private:
	void Travel(float DeltaSeconds, float Speed);
	void GoFlat(AMJGameMode* Game);
	EMJRobotState RobotState = EMJRobotState::Idle;
	FMJRobotTask Current;
	float PlanClock = 0.0f;
	float ArmPhase = 0.0f;
	float DustClock = 0.0f;
	FVector TrackLast = FVector::ZeroVector; // where its tracks last marked the sand
	bool bTrackLast = false;
	bool bLyingDown = false;
};

/** Dust puffs, sparks and the engine flame: basic shapes with the effect materials. Display only, no state. */
UCLASS()
class AMJFx : public AActor
{
	GENERATED_BODY()

public:
	AMJFx();
	virtual void Tick(float DeltaSeconds) override;

	/** A soft ball of dust that drifts, grows and fades. Sizes in centimetres. */
	/** Fall > 0: a grain of sand rather than dust, pulled down at Fall cm/s2 (Mars: 371). */
	void Puff(const FVector& At, const FVector& Velocity, float Life, float SizeFrom, float SizeTo, float Opacity, float Fall = 0.0f);
	/** A short bright point (welding, a connector closing). */
	void Spark(const FVector& At, const FVector& Velocity, float Life, float Size, const FLinearColor& Colour);
	/** Engine flame under a component; power 0 puts it out. */
	void SetFlame(USceneComponent* Under, float Power);
	/** Puffs that reach into the space around the eye in a sealed cab, and how many of those still show (tests). */
	int32 CabPuffs() const { return PuffsAtEye; }
	int32 CabPuffsShown() const { return PuffsAtEyeShown; }
	/** The dust's colour for the puffs started from now on: the sky darkens it (pass 0.65b: an unlit puff must not glow in the black storm). */
	void SetDustTint(const FLinearColor& Tint) { DustTint = Tint; }

private:
	FLinearColor DustTint = FLinearColor(0.78f, 0.52f, 0.34f);
	int32 PuffsAtEye = 0, PuffsAtEyeShown = 0;
	struct FPuff { FVector Velocity = FVector::ZeroVector; float Age = -1.0f, Life = 1.0f, From = 0.0f, To = 0.0f, Opacity = 0.0f, Fall = 0.0f; };
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> PuffMeshes;
	UPROPERTY() TArray<TObjectPtr<UMaterialInstanceDynamic>> PuffMaterials;
	TArray<FPuff> Puffs;
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> SparkMeshes;
	UPROPERTY() TArray<TObjectPtr<UMaterialInstanceDynamic>> SparkMaterials;
	TArray<FPuff> Sparks;
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> FlameMeshes;
	UPROPERTY() TArray<TObjectPtr<UMaterialInstanceDynamic>> FlameMaterials;
	UPROPERTY() TObjectPtr<UStaticMesh> Sphere;
	UPROPERTY() TObjectPtr<UStaticMesh> Cone;
	UPROPERTY() TObjectPtr<UMaterialInterface> DustMaterial;
	UPROPERTY() TObjectPtr<UMaterialInterface> GlowMaterial;
	float FlamePower = 0.0f;
};
