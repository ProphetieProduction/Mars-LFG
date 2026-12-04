// The player: first-person astronaut and the controller that reads the game actions.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "MJGameMode.h"
#include "MJPlayer.generated.h"

class UCameraComponent;
class USpringArmComponent;
class USpotLightComponent;
class AMJTruck;

/** Windscreen repair (brief 3.35, P8). Defined in MJRules.cpp. Free functions: AMJGameMode cannot gain methods in this pass. */
FMJUse DescribeGlass(const AMJGameMode* Game, const AMJTruck* Truck);
void UseGlass(AMJGameMode* Game, AMJTruck* Truck);

UCLASS()
class AMJCharacter : public ACharacter
{
	GENERATED_BODY()

public:
	AMJCharacter();
	virtual void Tick(float DeltaSeconds) override;
	virtual void Landed(const FHitResult& Hit) override;
	virtual void BeginPlay() override;

	UPROPERTY() TObjectPtr<UCameraComponent> Camera;
	UPROPERTY() TObjectPtr<USpotLightComponent> HelmetLamp;
	/** The suit's own chest light (pass 0.65b): a wide warm glow that comes on by itself in the black storm, lamp or not. */
	UPROPERTY() TObjectPtr<USpotLightComponent> SuitLight;
	/** Section 32: a small light at the wrist that lights the hands during animations; on with the helmet lamp. */
	UPROPERTY() TObjectPtr<USpotLightComponent> WristLight;
	/** The whole of Elias, head and helmet included. Never drawn in first person, but it casts his shadow (the body
	 *  seen from the eyes, GetMesh(), has no head and casts none). Same animation, run on its own: a follower would
	 *  take the first-person body's hidden head with it. */
	UPROPERTY() TObjectPtr<USkeletalMeshComponent> FullBody;

	// ---- Third person, on the mouse wheel: over his right shoulder ----
	UPROPERTY() TObjectPtr<USpringArmComponent> Boom;
	UPROPERTY() TObjectPtr<UCameraComponent> ChaseCamera;
	/** 0 in the helmet; 1.. behind his right shoulder, further at each step. */
	int32 ViewStep() const { return Step; }
	/** The view is behind him (it still is while it settles back into the helmet). */
	bool IsThirdPerson() const { return bChase; }
	/** +1 a step back, -1 a step in. From the helmet, the first step is already out of it; back in is a cut. */
	void StepView(int32 Delta);
	/** Where the view looks from and along: for aiming at things from either view. */
	void AimRay(const FRotator& View, FVector& Start, FVector& Direction) const;
	bool bSprinting = false;
	/** The step sound for what is underfoot (sand, rock, metal). */
	FName StepCue() const;
	/** The suit's fabric and joints on a strong move (jump, start of a run, hard landing). */
	void SuitMove(float Volume);
	bool bWasSprinting = false;
	/** 0 .. 1: how hard he is walking into the wind right now (the breath reads it). */
	float WindAgainst = 0.0f;
	float LastSuitMove = -10.0f;

	// ---- Sections 34 and 39: running on Mars. Mars gravity 3.71 m/s2, about 100 kg in the suit (inertia as on Earth) ----
	/** The Jump action on foot. Sprint held and going forward: a flat bound (about 40 cm up, about 1 s in the air); the press
	 *  must come within a short window of touching down to be in rhythm, which adds speed. Otherwise: the ordinary jump,
	 *  no speed gained. In the air a press is remembered only if the ground is that close (an early press is a mistake). */
	void Bound(bool bForward);
	/** 0 .. 1: the momentum built by bounds in rhythm. */
	float Elan() const { return ElanNow; }
	/** In a string of bounds (in the air from one, or just down and still in rhythm). */
	bool IsBounding() const { return bBoundAir || (bBoundChain && GroundTime < BoundWindow); }
	/** Tripped (too fast, too far down, into a rock): a moment to get back up. */
	bool IsStumbling() const { return StumbleClock > 0.0f; }
	/** Seconds from now to touching down, from the fall so far (large if the ground is not close). */
	float TimeToGround() const;
	/** Seconds of the current run (Sprint held); the breath reads it so the effort builds slowly. */
	float SprintTime() const { return SprintClock; }
	/** Front flips done (a successful bound above the flip speed has a 5 percent chance of one), and the bounds that could. */
	int32 FlipCount = 0;
	int32 FastBounds = 0;
	int32 BoundCount = 0; // bounds launched (test tool)
	bool IsFlipping() const { return bFlipping; }
	/** Seconds a bound may wait after touching down and still be in rhythm (on each side of the touch-down). */
	static constexpr float BoundWindow = 0.14f;

private:
	void Stumble(const TCHAR* Why);
	void TickBounds(float DeltaSeconds, float Speed, bool bGrounded);
	float ElanNow = 0.0f;
	bool bBoundAir = false;      // in the air from a bound (not a plain jump)
	bool bBoundChain = false;    // the last touch-down ended a bound: the next one may be in rhythm
	float GroundTime = 10.0f;    // seconds on the ground since the last touch-down
	float LandSpeed = 0.0f;      // cm/s over the ground at the last touch-down from a bound
	float BoundBuffer = 0.0f;    // seconds a press made just before touch-down is still waiting for the ground
	bool bEarlyPress = false;    // pressed too early in this flight: no buffering until he lands
	int32 BoundsInRow = 0;
	float SprintClock = 0.0f;    // seconds of the current run
	float RunNow = 0.0f;         // the run's speed cap now, cm/s (ramps up, settles down with the fatigue)
	bool bFlipping = false;
	float FlipClock = 0.0f;
	float FlipLength = 1.0f;
	float StumbleClock = 0.0f;
	float WhoopCooldown = 0.0f;
	float FearCooldown = 0.0f;
	float PrevSpeed = 0.0f;
	bool bJustLanded = false;

private:
	float StepDistance = 0.0f;
	bool bLeftFoot = false; // which boot marks the sand next
	bool bStandingPrint = false; // both boots already pressed into the sand where he stopped
	FVector WindInput = FVector::ZeroVector; // the wind's own share of the last movement input, so it is never read back as the player's intent
	/** A boot print where he stands, if it is sand underfoot. */
	void MarkSand(bool bBoth, bool bDeep);
	float BobPhase = 0.0f;
	// Camera dip on landing: a small spring (display only).
	float Dip = 0.0f;
	float DipSpeed = 0.0f;
	/** How deep the boots stand in the sand, cm (the body and the view go down by it; display only). */
	float SandSink = 0.0f;
	/** The suit has no ik_foot_* bones: the walk's foot IK (made for the engine mannequin) is switched off for it. */
	void NoMannequinFootIK(USkeletalMeshComponent* Body);
	int32 Step = 0;
	float Arm = 0.0f;     // the boom's length now, cm: eases to the step's
	bool bChase = false;  // the chase camera is the view (from the first step out until he has settled back in)
	void SetChase(bool bOn);
	void TickView(float DeltaSeconds);
public:
	float SandSinkCm() const { return SandSink; }
private:
};

/** How the player is in the world. One at a time; only AMJPlayerController::SetMode writes it. */
UENUM()
enum class EMJPlayerMode : uint8 { None, Foot, Truck, Cinematic };

/** Comp window. One owner: the player controller. */
UENUM()
enum class EMJCompState : uint8 { Closed, Open };

/** Where the keys act inside the Comp window: the list on the left, the panel on the right, or a priority being moved. */
UENUM()
enum class EMJCompFocus : uint8 { List, Panel, Grab };

/** What the player's hands are doing, on foot. One at a time; only AMJPlayerController::SetAct writes it. */
UENUM()
enum class EMJAct : uint8
{
	Free,
	Holding,      // a long action in progress
	Inspecting,   // an object, or the kits of a pile, shown on a card
	PlacingGold,  // a kit with a dedicated place: confirm it
	PlacingBlue   // a kit put down where the player likes: aim, turn, confirm
};

UCLASS()
class AMJPlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	AMJPlayerController();
	virtual void PlayerTick(float DeltaSeconds) override;

	EMJPlayerMode Mode() const { return PlayerMode; }
	void SetMode(EMJPlayerMode Next);
	EMJCompState CompState() const { return Comp; }
	void SetComp(EMJCompState Next);
	EMJAct Act() const { return ActState; }

	// ---- Comp window (read by the HUD; the mouse goes through CompPick) ----
	int32 CompDevice = 0;
	int32 CompRow = 0;
	EMJCompFocus CompFocus() const { return Focused; }
	/** 0 a device of the list, 1 a row, 2 / 3 move a priority, 4 its tick, 6 / 7 the number or the tactic. */
	void CompPick(int32 What, int32 Index);
	/** A row of Garf's pane (section 25): a side mission's pin first, then a topic to ask. */
	void GarfRow(int32 Row);
	int32 CompRows() const;

	// ---- Cards and placement (read by the HUD) ----
	TArray<FMJCard> Cards;
	int32 CardIndex = 0;
	float ActAge = 0.0f;
	/** The build being placed, or -1. */
	int32 Placing() const { return (ActState == EMJAct::PlacingGold || ActState == EMJAct::PlacingBlue) ? PlaceBuild : -1; }
	bool bPlaceValid = false;
	/** Where the outline stands (a parcel, or open ground). */
	FVector PlacePoint() const { return PlaceWhere.GetLocation(); }
	void BeginInspect(AActor* Actor);
	void BeginPlacing(int32 Build);
	void ConfirmAct();
	void CancelAct();

	/** Test tool only: the scripted run presses the accelerator. */
	float AutoThrottle = 0.0f;
	/** Test tool only: the scripted run turns the wheel, holds the brake or the boost. */
	float AutoSteer = 0.0f;
	bool AutoBrake = false;
	bool AutoBoost = false;
	/** Test tool only: the scripted run holds the Use action (edge = the frame it goes down). */
	bool AutoUse = false;
	bool AutoUseEdge = false;

	void EnterTruck(AMJTruck* Truck);
	void ExitTruck();
	AMJTruck* DrivenTruck() const { return Truck.Get(); }

	// ---- Air and the mask ----
	/** Where Elias is holds air of its own (a sealed cab today, the hab later): the mask is up and the place tops up the suit. */
	bool HasAir() const;
	/** 0 the mask is up .. 1 it is down and sealed. Down before a door opens, up once the door has shut behind him. */
	float MaskDown() const { return Mask; }
	/** A light mechanism tick beside the visor lock. VisorTickCue is the last one, so a run can log it. */
	void PlayVisorTick();
	FName VisorTickCue = NAME_None;
	int32 VisorTickLast = 0;
	/** Seen from behind (on foot or in the truck): no visor on the screen. The seal sound still plays. */
	bool ThirdPerson() const;
	/** Section 30: Use on a door with the mask off. The mask goes on first; once it is sealed the Use is made again. */
	void SealThenUse(AActor* Door);

	// Read by the HUD.
	TWeakObjectPtr<AActor> Focus;
	FText FocusPrompt;
	bool bFocusAvailable = false;
	bool bFocusInspect = false;
	float FocusHold = 0.0f;
	float HoldProgress = 0.0f; // seconds
	/** This hold started on the broken pane. Looking away must not finish it as getting into the truck. */
	bool bGlassHold = false;

	void Rumble(float Intensity, float Seconds);
	bool ActionDown(const FString& Id) const;
	bool ActionPressed(const FString& Id) const;
	/** How long Reply has been held (section 27: held, inside at night, it says goodnight and sleeps). */
	float ReplyHeld = 0.0f;
	/** Section 32: how long Lamp has been held (real seconds); 2 s switches the helmet lamp, once per press. */
	float LampHeld = 0.0f;
	/** RadioNext (N, pad DPad_Right): released before 2 s is a tap (next station); 2 s held switches the radio off or on, once per press. */
	float RadioHeld = 0.0f;
	bool bRadioTap = false;
	/** True once per tap of the radio key; cab and pocket share AMJGameMode::RadioNext. */
	bool TakeRadioTap() { const bool bTap = bRadioTap; bRadioTap = false; return bTap; }
	float PromptAge = 0.0f; // was the 2 s fade of the truck prompt; the line now stays while the truck is aimed at
	float PromptYaw = 0.0f;
	bool bHoldDone = false;   // the 2 s hold already switched the light: releasing does not open the Comp
	bool bHoldIsComp = false; // the key held is the Comp key (a tap opens it)

private:
	void TickFoot(float DeltaSeconds);
	void TickTruck(float DeltaSeconds);
	void TickComp();
	void TickFocus(float DeltaSeconds);
	void TickInspect();
	void TickPlacing(float DeltaSeconds);
	void SetAct(EMJAct Next);
	void SetCompFocus(EMJCompFocus Next);
	void Look(float DeltaSeconds, FRotator& Rotation, float PitchLimit) const;
	FVector2D MoveInput() const;

	EMJPlayerMode PlayerMode = EMJPlayerMode::None;
	EMJCompState Comp = EMJCompState::Closed;
	EMJCompFocus Focused = EMJCompFocus::List;
	EMJAct ActState = EMJAct::Free;
	TWeakObjectPtr<AMJTruck> Truck;
	TWeakObjectPtr<AActor> InspectActor;
	int32 PlaceBuild = -1;
	int32 PlaceLot = -1;
	float PlaceYaw = 0.0f;
	FTransform PlaceWhere;

	void TickMask(float DeltaSeconds);
	float Mask = 1.0f;
	float AirDelay = 0.0f;  // seconds before the place holds air: the door is still shutting
	float JumpWarnLeft = 0.0f; // seconds the "too fast to step out" warning waits for a second press (brief 3.35, P1.15)
	bool bLeaving = false;  // Use pressed in the truck (or on a sealed place's door): the mask comes down first, then the door opens
	TWeakObjectPtr<AActor> SealedUse; // section 30: the door to open once the mask is sealed
};
