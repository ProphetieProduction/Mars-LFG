#include "MJPlayer.h"
#include "Misc/App.h"
#include "MJCore.h"
#include "MJMap.h"
#include "MJMovie.h"
#include "MJAudio.h"
#include "MJGameMode.h"
#include "MJAgency.h"
#include "MJUi.h"
#include "MJUserSettings.h"
#include "MJWorld.h"
#include "MJTracks.h"
#include "Camera/CameraComponent.h"
#include "GameFramework/SpringArmComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SpotLightComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/World.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimClassInterface.h"
#include "Components/SkeletalMeshComponent.h"
#include "HAL/IConsoleManager.h"
#include "UObject/ConstructorHelpers.h"
#include "Components/BoxComponent.h"

namespace
{
	// Section 39, speeds moved up in 43a: Mars, g = 3.71 m/s2 (GravityScale 0.38 on the world's 9.8), about 100 kg in the suit.
	const float WalkSpeed = 250.0f;       // 2.5 m/s: walking without Shift (was 1.3)
	const float TrotSpeed = 312.0f;       // Shift just pressed: an easy trot, still the same share of the way from walk to the plateau...
	const float RunTop = 460.0f;          // ...rising to a run of 4.6 m/s (was 4)...
	const float RunRamp = 3.5f;           // ...in this many seconds
	const float RunTired = 290.0f;        // out of breath: a tired jog, 2.9 m/s (was 2.5)
	const float TiredEase = 62.0f;        // cm/s per second: the slow-down still takes about as long as it did
	const float JumpWarnFromMs = 5.0f;   // m/s (18 km/h): leaving the truck faster than this asks for a second press (P1.15)
	const float JumpWarnWindow = 3.0f;   // seconds the warning waits for it
	const float TiredFrom = 0.55f, TiredTo = 0.75f; // BreathEffort at which the fatigue starts, and is full

	// Bounds (Shift + Space): flat, about 40 cm up and 1 s in the air at g = 3.71.
	const float BoundMin = 330.0f;        // cm/s over the ground: a first bound
	const float BoundMax = 690.0f;        // the plateau: about a sprint on Earth (6.9 m/s)
	const float BoundUp = 175.0f;         // cm/s up: h = v2/2g = 41 cm, air time 2v/g = 0.94 s
	const float ElanGain = 0.3f;          // per bound in rhythm: 4 or 5 bounds to the plateau
	const float ElanLoss = 1.4f;          // per second standing on the ground out of rhythm
	const float BoundBufferTime = 0.14f;  // s: a press this close to touching down, still in the air, counts
	// Front flip: a successful bound above this speed, this chance. The path and the speed do not change.
	const float FlipSpeed = 550.0f;
	const float FlipChance = 0.05f;
	// A missed rhythm at speed: he may trip.
	const float MissTripSpeed = 550.0f, MissTripChance = 0.4f;
	// Stumbles: unreasonable speed, too long a fall, a slope taken too fast, a rock taken head on.
	const float StumbleRun = 900.0f;      // cm/s over the ground at the touch-down
	const float StumbleFall = 480.0f;     // cm/s down (about 3 m on Mars)
	const float StumbleSlopeRun = 700.0f, StumbleSlopeFall = 380.0f; // downhill: fast and still falling hard
	const float StumbleTime = 1.1f;       // s to get back up
	// Expressions: a whoop now and then in a light mood, nerves when it gets too fast.
	const float WhoopSpeed = 500.0f, WhoopElan = 0.45f, WhoopEvery = 25.0f, WhoopChance = 0.55f;
	const float FearSpeed = 660.0f, FearEvery = 18.0f, FearChance = 0.6f;

	// Third person (to be tuned in play): the boom's length at each wheel step, cm, and where it hangs from.
	const float ViewArms[] = { 150.0f, 250.0f, 370.0f, 500.0f };
	const FVector BoomPivot(0.0f, 0.0f, 62.0f);   // his head, from the capsule's centre
	const FVector Shoulder(0.0f, 52.0f, 20.0f);   // the view a little to the right of and above the head: he stands left of centre
	const float ArmEase = 7.0f;                   // how fast the view slides between steps (going out, and far out coming in)
	const float ArmEaseNear = 0.8f;               // coming in, right at the head: the end of the deceleration ramp
	const float ArmCreep = 6.0f;                  // cm/s: the slow last creep, so it settles instead of never quite arriving
	const float HeadlessUnder = 45.0f;            // cm: closer than this the view is inside the helmet
}

AMJCharacter::AMJCharacter()
{
	PrimaryActorTick.bCanEverTick = true;
	// The engine spawns the player at the world origin, which is now inside the ground (the Landscape is in the map
	// from the start). Always spawn: the game moves the body to the capsule right after.
	SpawnCollisionHandlingMethod = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	GetCapsuleComponent()->InitCapsuleSize(34.0f, 88.0f);
	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(GetCapsuleComponent());
	Camera->SetRelativeLocation(FVector(0.0f, 0.0f, 66.0f));
	Camera->bUsePawnControlRotation = true;
	bUseControllerRotationYaw = true;

	HelmetLamp = CreateDefaultSubobject<USpotLightComponent>(TEXT("HelmetLamp"));
	HelmetLamp->SetupAttachment(Camera);
	HelmetLamp->SetRelativeLocation(FVector(10.0f, 14.0f, 12.0f));
	HelmetLamp->SetIntensityUnits(ELightUnits::Candelas);
	HelmetLamp->SetIntensity(2600.0f);
	HelmetLamp->SetLightColor(FLinearColor(1.0f, 0.95f, 0.86f));
	HelmetLamp->SetInnerConeAngle(16.0f);
	HelmetLamp->SetOuterConeAngle(36.0f);
	HelmetLamp->SetAttenuationRadius(4200.0f);
	HelmetLamp->SetCastShadows(false);
	HelmetLamp->SetVisibility(false);

	// Pass 0.65b: the suit's chest light, on by itself in the black storm: the ground and rocks a few metres ahead stay readable.
	SuitLight = CreateDefaultSubobject<USpotLightComponent>(TEXT("SuitLight"));
	SuitLight->SetupAttachment(Camera);
	SuitLight->SetRelativeLocation(FVector(18.0f, 0.0f, -35.0f));
	SuitLight->SetRelativeRotation(FRotator(-18.0f, 0.0f, 0.0f));
	SuitLight->SetIntensityUnits(ELightUnits::Candelas);
	SuitLight->SetIntensity(450.0f);
	SuitLight->SetLightColor(FLinearColor(1.0f, 0.78f, 0.55f));
	SuitLight->SetInnerConeAngle(30.0f);
	SuitLight->SetOuterConeAngle(62.0f);
	SuitLight->SetAttenuationRadius(2200.0f);
	SuitLight->SetCastShadows(false);
	SuitLight->SetVisibility(false);

	// Section 32: a small wrist light, low and to the right of the view, that lights the hands while they work.
	WristLight = CreateDefaultSubobject<USpotLightComponent>(TEXT("WristLight"));
	WristLight->SetupAttachment(Camera);
	WristLight->SetRelativeLocation(FVector(30.0f, 22.0f, -26.0f));
	WristLight->SetRelativeRotation(FRotator(-12.0f, -8.0f, 0.0f));
	WristLight->SetIntensityUnits(ELightUnits::Candelas);
	WristLight->SetIntensity(60.0f);
	WristLight->SetLightColor(FLinearColor(1.0f, 0.95f, 0.86f));
	WristLight->SetInnerConeAngle(35.0f);
	WristLight->SetOuterConeAngle(70.0f);
	WristLight->SetAttenuationRadius(250.0f);
	WristLight->SetCastShadows(false);
	WristLight->SetVisibility(false);

	// A body: feet, hands, a shadow. The game's suit (Outils/Suit), with the engine mannequin's animations retargeted to it:
	// walk, run and jump. Set back behind the eyes (the suit is bulkier than a body), neck and helmet hidden in BeginPlay, so looking down
	// shows the chest and legs, not the inside of the helmet.
	static ConstructorHelpers::FObjectFinder<USkeletalMesh> BodyMesh(TEXT("/Game/Characters/Suit/SKM_Suit"));
	static ConstructorHelpers::FClassFinder<UAnimInstance> BodyAnim(TEXT("/Game/Characters/Suit/Anims/ABP_Unarmed_Suit"));
	if (BodyMesh.Succeeded()) { GetMesh()->SetSkeletalMesh(BodyMesh.Object); }
	if (BodyAnim.Succeeded()) { GetMesh()->SetAnimInstanceClass(BodyAnim.Class); }
	GetMesh()->SetRelativeLocationAndRotation(FVector(-24.0f, 0.0f, -88.0f), FRotator(0.0f, -90.0f, 0.0f));
	GetMesh()->SetCastShadow(false); // headless: the shadow comes from FullBody

	FullBody = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("FullBody"));
	FullBody->SetupAttachment(GetMesh()); // follows the mesh's offset and its sink into the sand
	if (BodyMesh.Succeeded()) { FullBody->SetSkeletalMesh(BodyMesh.Object); }
	if (BodyAnim.Succeeded()) { FullBody->SetAnimInstanceClass(BodyAnim.Class); }
	FullBody->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	FullBody->SetHiddenInGame(true);
	FullBody->SetCastShadow(true);
	FullBody->bCastHiddenShadow = true;
	FullBody->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones; // hidden, it still moves for its shadow

	// The view from behind: a boom from his head, a little over the right shoulder; it shortens against walls and rocks.
	Boom = CreateDefaultSubobject<USpringArmComponent>(TEXT("Boom"));
	Boom->SetupAttachment(GetCapsuleComponent());
	Boom->SetRelativeLocation(BoomPivot);
	Boom->SocketOffset = Shoulder;
	Boom->TargetArmLength = ViewArms[0];
	Boom->bUsePawnControlRotation = true;
	Boom->bDoCollisionTest = true;
	Boom->ProbeSize = 14.0f;
	Boom->bEnableCameraLag = true; // the view trails the body a touch: smooth, never sloppy
	Boom->CameraLagSpeed = 16.0f;
	Boom->CameraLagMaxDistance = 60.0f;
	ChaseCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("ChaseCamera"));
	ChaseCamera->SetupAttachment(Boom, USpringArmComponent::SocketName);
	ChaseCamera->bUsePawnControlRotation = false;
	ChaseCamera->SetAutoActivate(false);

	UCharacterMovementComponent* Move = GetCharacterMovement();
	Move->GravityScale = 0.38f;        // Mars
	Move->JumpZVelocity = 300.0f;      // a standing jump clears more than a metre, and takes its time coming down
	Move->MaxWalkSpeed = WalkSpeed;
	Move->MaxAcceleration = 1100.0f;
	Move->BrakingDecelerationWalking = 1100.0f;
	Move->BrakingDecelerationFalling = 0.0f;
	Move->AirControl = 0.4f;
	Move->MaxStepHeight = 40.0f;
	Move->SetWalkableFloorAngle(42.0f);
}

void AMJCharacter::BeginPlay()
{
	Super::BeginPlay();
	// First person: the helmet and the suit's neck ring would fill the view. Hidden from the neck up.
	GetMesh()->HideBoneByName(TEXT("neck_01"), EPhysBodyOp::PBO_None);
	// The ankles: the walk came from the engine mannequin with its blueprint, whose last step is the mannequin's foot IK
	// (a Control Rig working from ik_foot_* bones). The suit has none of those bones, and that step pinned both feet
	// turned backwards whatever the walk did. Switched off on both bodies: the feet now follow the walk itself.
	NoMannequinFootIK(GetMesh());
	NoMannequinFootIK(FullBody);
}

void AMJCharacter::NoMannequinFootIK(USkeletalMeshComponent* Body)
{
	UAnimInstance* Anim = Body ? Body->GetAnimInstance() : nullptr;
	const IAnimClassInterface* Class = Anim ? IAnimClassInterface::GetFromClass(Anim->GetClass()) : nullptr;
	if (!Class)
	{
		return;
	}
	int32 Off = 0;
	for (const FStructProperty* Node : Class->GetAnimNodeProperties())
	{
		if (!Node || !Node->Struct || Node->Struct->GetFName() != TEXT("AnimNode_ControlRig"))
		{
			continue;
		}
		void* Data = Node->ContainerPtrToValuePtr<void>(Anim);
		if (const FFloatProperty* Alpha = FindFProperty<FFloatProperty>(Node->Struct, TEXT("Alpha"))) { Alpha->SetPropertyValue_InContainer(Data, 0.0f); }
		if (const FBoolProperty* Enabled = FindFProperty<FBoolProperty>(Node->Struct, TEXT("bAlphaBoolEnabled"))) { Enabled->SetPropertyValue_InContainer(Data, false); }
		++Off;
	}
	UE_LOG(LogMJ, Log, TEXT("Suit: the mannequin's foot IK switched off on %s (%d node)"), *Body->GetName(), Off);
}

void AMJCharacter::StepView(int32 Delta)
{
	const int32 Next = FMath::Clamp(Step + Delta, 0, (int32)UE_ARRAY_COUNT(ViewArms));
	if (Next == Step)
	{
		return;
	}
	// Out of the helmet: straight to just behind the shoulder, then it settles back. Back in: TickView eases him
	// down into his own eyes, slower and slower (he sits back into his view, he does not drop into it).
	if (Step == 0 && !bChase) { Arm = ViewArms[0] * 0.75f; Boom->TargetArmLength = Arm; SetChase(true); }
	Step = Next;
}

void AMJCharacter::SetChase(bool bOn)
{
	bChase = bOn;
	Camera->SetActive(!bOn);
	ChaseCamera->SetActive(bOn);
}

void AMJCharacter::TickView(float DeltaSeconds)
{
	// The boom hangs from his eyes (with their sway and landing dip), so the way back in ends exactly there.
	Boom->SetRelativeLocation(Camera->GetRelativeLocation());
	if (bChase)
	{
		const float Target = Step > 0 ? ViewArms[Step - 1] : 0.0f;
		if (Target < Arm)
		{
			// Coming in: a deceleration ramp. Brisk far out, slower and slower near the head, a slow creep to finish.
			const float Ease = FMath::GetMappedRangeValueClamped(FVector2D(0.0f, 400.0f), FVector2D(ArmEaseNear, ArmEase), Arm);
			Arm = FMath::Max(Target, FMath::FInterpTo(Arm, Target, DeltaSeconds, Ease) - ArmCreep * DeltaSeconds);
		}
		else
		{
			Arm = FMath::FInterpTo(Arm, Target, DeltaSeconds, ArmEase);
		}
		Boom->TargetArmLength = Arm;
		// Close in, the view slides from over the shoulder to behind the eyes, and stops trailing.
		Boom->SocketOffset = Shoulder * FMath::Clamp(Arm / ViewArms[0], 0.0f, 1.0f);
		Boom->bEnableCameraLag = Arm > 80.0f;
		if (Step == 0 && Arm <= 0.5f)
		{
			SetChase(false); // settled: the helmet view takes over from the same spot
		}
	}
	// Seated in the truck the actor is hidden. A component set visible draws anyway, so both meshes stay hidden
	// until he steps out — including the frame the wheel settles into first person (43a).
	if (IsHidden())
	{
		GetMesh()->SetHiddenInGame(true, false);
		FullBody->SetHiddenInGame(true);
	}
	else if (!bChase)
	{
		GetMesh()->SetHiddenInGame(false, false);
		FullBody->SetHiddenInGame(true);
	}
	else
	{
		// The last stretch is inside the helmet: from there on it is the body seen from the eyes (no head).
		const bool bHeadless = Step == 0 && Arm < HeadlessUnder;
		GetMesh()->SetHiddenInGame(!bHeadless, false);
		FullBody->SetHiddenInGame(bHeadless);
	}
}

void AMJCharacter::AimRay(const FRotator& View, FVector& Start, FVector& Direction) const
{
	Direction = View.Vector();
	if (!bChase)
	{
		Start = Camera->GetComponentLocation();
		return;
	}
	// Along the line through the screen's centre, starting level with his head, so reach stays his own.
	const FVector From = ChaseCamera->GetComponentLocation();
	const float Ahead = FMath::Max(0.0f, static_cast<float>(FVector::DotProduct(Camera->GetComponentLocation() - From, Direction)));
	Start = From + Direction * Ahead;
}

void AMJCharacter::Landed(const FHitResult& Hit)
{
	Super::Landed(Hit);
	// The ground comes back: a soft thud, a puff under the boots, and the view dips with the knees.
	const UCharacterMovementComponent* Move = GetCharacterMovement();
	if (!Move) { return; }
	const FVector Was = Move->GetLastUpdateVelocity();
	const float Fall = static_cast<float>(FMath::Abs(Was.Z));
	const float Run = static_cast<float>(Was.Size2D());
	const bool bFromBound = bBoundAir;
	bBoundAir = false;
	bEarlyPress = false;
	bFlipping = false; // down: the body is upright again (Tick puts the mesh back)
	bJustLanded = true;
	GroundTime = 0.0f;
	// Section 34: what makes him trip. Too fast for any legs, too far a drop, or a slope going away under a fast bound.
	const FVector Floor = Hit.ImpactNormal;
	const bool bDownhill = !Was.IsNearlyZero() && FVector::DotProduct(FVector(Floor.X, Floor.Y, 0.0f), Was.GetSafeNormal2D()) > 0.12f;
	const bool bTrip = Run > StumbleRun || Fall > StumbleFall || (bDownhill && Run > StumbleSlopeRun && Fall > StumbleSlopeFall);
	if (bTrip)
	{
		Stumble(Run > StumbleRun ? TEXT("too fast") : (Fall > StumbleFall ? TEXT("too far down") : TEXT("downhill")));
	}
	else if (bFromBound)
	{
		// Down from a bound: the speed is kept for the next one, if it comes in rhythm (TickBounds takes a press made
		// just before touching down; here the movement is still falling).
		bBoundChain = true;
		LandSpeed = Run;
	}
	if (Fall < 60.0f)
	{
		return;
	}
	const float Weight = FMath::Clamp(Fall / 330.0f, 0.25f, 1.0f);
	DipSpeed -= 60.0f * Weight;
	MarkSand(Weight > 0.45f, true);
	if (!bTrip && !bFromBound && Run > RunTop + 60.0f)
	{
		// Landing at a run faster than he can run (stepping off a moving truck): the knees give, the speed goes.
		DipSpeed -= 110.0f;
		GetCharacterMovement()->Velocity *= FVector(0.25f, 0.25f, 1.0f);
		if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_Step_2"), 0.9f, 0.85f); }
	}
	if (UMJAudio* Audio = UMJAudio::Get(this))
	{
		Audio->Play(TEXT("A_Land"), 0.35f + 0.4f * Weight, FMath::FRandRange(0.92f, 1.06f));
		const FName Underfoot = StepCue();
		if (Underfoot.ToString().StartsWith(TEXT("A_StepMetal"))) { Audio->Play(Underfoot, 0.4f + 0.4f * Weight, 0.9f); }
		if (Weight > 0.6f) { SuitMove(0.7f); }
	}
	if (const AMJGameMode* Game = GetWorld()->GetAuthGameMode<AMJGameMode>())
	{
		if (Game->Effects())
		{
			const FVector Feet = GetActorLocation() - FVector(0, 0, 80.0f);
			const FVector Along = GetVelocity().GetSafeNormal2D() * 60.0f;
			for (int32 i = 0; i < 3; ++i)
			{
				Game->Effects()->Puff(Feet + FVector(FMath::FRandRange(-18.0f, 18.0f), FMath::FRandRange(-18.0f, 18.0f), 0.0f), Along + FVector(FMath::FRandRange(-35.0f, 35.0f), FMath::FRandRange(-35.0f, 35.0f), 40.0f), 1.5f, 22.0f, 110.0f + 50.0f * Weight, 0.22f);
			}
		}
	}
	StepDistance = 0.0f;
}

void AMJCharacter::MarkSand(bool bBoth, bool bDeep)
{
	const AMJGameMode* Game = GetWorld()->GetAuthGameMode<AMJGameMode>();
	const AActor* Under = GetCharacterMovement()->CurrentFloor.HitResult.GetActor();
	if (!Game || (Under && !Game->IsGround(Under)))
	{
		return; // rock or metal underfoot keeps no print
	}
	const FVector Going = GetVelocity().GetSafeNormal2D();
	const float Yaw = Going.IsNearlyZero() ? GetActorRotation().Yaw : Going.Rotation().Yaw;
	bLeftFoot = !bLeftFoot;
	Game->BootPrint(GetActorLocation(), Yaw, bBoth || bLeftFoot, bBoth || !bLeftFoot, bDeep);
}

FName AMJCharacter::StepCue() const
{
	// What is underfoot: the ground is sand, the scattered rocks are rock, everything made (ramp, hub, truck) is metal.
	const AMJGameMode* Game = GetWorld()->GetAuthGameMode<AMJGameMode>();
	const AActor* Under = GetCharacterMovement()->CurrentFloor.HitResult.GetActor();
	const int32 Variant = FMath::RandRange(1, 3);
	if (!Game || !Under || Game->IsGround(Under)) { return FName(*FString::Printf(TEXT("A_Step_%d"), FMath::RandRange(1, 4))); }
	if (Game->IsRock(Under)) { return FName(*FString::Printf(TEXT("A_StepRock_%d"), Variant)); }
	return FName(*FString::Printf(TEXT("A_StepMetal_%d"), Variant));
}

void AMJCharacter::SuitMove(float Volume)
{
	// Fabric, a joint, a small servo: only on strong moves, never twice in a short while.
	const float Now = GetWorld()->GetTimeSeconds();
	if (Now - LastSuitMove < 1.2f)
	{
		return;
	}
	LastSuitMove = Now;
	if (UMJAudio* Audio = UMJAudio::Get(this))
	{
		Audio->Play(FName(*FString::Printf(TEXT("A_Suit_Move_%d"), FMath::RandRange(1, 3))), Volume, FMath::FRandRange(0.95f, 1.05f), EMJBus::Breath);
	}
}

// ---------------------------------------------------------------------------------------------
// Sections 34 and 39: running on Mars. Bounds (Shift + Space) taken in rhythm build speed up to a plateau; a miss costs
// speed, and at speed it can trip him. The window is short on purpose (a press this close to touching down, before or after).

float AMJCharacter::TimeToGround() const
{
	const UCharacterMovementComponent* Move = GetCharacterMovement();
	if (!Move || !Move->IsFalling()) { return 0.0f; }
	FHitResult Hit;
	const float HalfHeight = GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	const FVector Start = GetActorLocation();
	UWorld* World = GetWorld();
	if (!World) { return 99.0f; }
	FCollisionQueryParams Params(TEXT("MJBoundGround"), false, this);
	if (!World->LineTraceSingleByChannel(Hit, Start, Start - FVector(0.0f, 0.0f, 600.0f), ECC_WorldStatic, Params)) { return 99.0f; }
	const float Height = FMath::Max(0.0f, static_cast<float>(Hit.Distance) - HalfHeight);
	// Height = Vz t + 0.5 G t2 with G negative; the positive root.
	const float G = World->GetGravityZ() * Move->GravityScale; // cm/s2, negative
	const float Vz = static_cast<float>(Move->Velocity.Z);
	const float Disc = Vz * Vz - 2.0f * G * Height;
	if (Disc < 0.0f || G > -1.0f) { return 99.0f; }
	return (-Vz - FMath::Sqrt(Disc)) / G;
}

void AMJCharacter::Bound(bool bForward)
{
	UCharacterMovementComponent* Move = GetCharacterMovement();
	if (IsHidden() || IsStumbling() || !Move)
	{
		return;
	}
	if (Move->IsFalling())
	{
		// In the air from a bound: a press right at the touch-down is kept for it; an early press is a mistake (nothing is
		// kept for the rest of this flight, so mashing the key never finds the window by luck).
		if (bBoundAir && bForward && !bEarlyPress)
		{
			if (TimeToGround() <= BoundBufferTime) { BoundBuffer = BoundBufferTime + 0.1f; }
			else { bEarlyPress = true; }
		}
		return;
	}
	const float Speed = GetVelocity().Size2D();
	const bool bInRhythm = bBoundChain && GroundTime <= BoundWindow;
	if (!bForward)
	{
		// Space without Shift: the ordinary jump. No speed is gained, and the string of bounds is over.
		bBoundChain = false;
		BoundsInRow = 0;
		if (CanJump()) { SuitMove(0.6f); }
		Jump();
		return;
	}
	if (bInRhythm)
	{
		ElanNow = FMath::Min(1.0f, ElanNow + ElanGain);
		++BoundsInRow;
	}
	else
	{
		// A first bound, or one out of rhythm: it starts again from what is left.
		ElanNow = FMath::Max(0.0f, ElanNow - 0.5f);
		BoundsInRow = 1;
	}
	// Along where he is going, or where he faces from a standstill; the momentum carried from the last touch-down.
	const FVector Going = Speed > 100.0f ? GetVelocity().GetSafeNormal2D() : FRotator(0.0f, GetControlRotation().Yaw, 0.0f).Vector();
	const FVector Facing = FRotator(0.0f, GetControlRotation().Yaw, 0.0f).Vector();
	// He pushes off toward where he looks, mostly: steering a string of bounds is turning the head.
	const FVector Dir = (Going * 0.45f + Facing * 0.55f).GetSafeNormal2D();
	const float Carried = bInRhythm ? FMath::Max(LandSpeed, Speed) : Speed;
	const float Across = FMath::Min(FMath::Max(Carried * 0.97f, FMath::Lerp(BoundMin, BoundMax, ElanNow)), BoundMax);
	LaunchCharacter(Dir * Across + FVector(0.0f, 0.0f, BoundUp), true, true);
	bBoundAir = true;
	++BoundCount;
	bBoundChain = false;
	bEarlyPress = false;
	BoundBuffer = 0.0f;
	MarkSand(true, true); // both boots push off
	if (UMJAudio* Audio = UMJAudio::Get(this))
	{
		Audio->Play(StepCue(), 0.6f, FMath::FRandRange(0.98f, 1.08f));
	}
	if (BoundsInRow == 2) { SuitMove(0.5f); }
	// Front flip: a good bound at speed, 5 percent. Same path, same speed; the body turns once over the flight.
	if (bInRhythm && Across > FlipSpeed)
	{
		++FastBounds;
		if (FMath::FRand() < FlipChance)
		{
			++FlipCount;
			bFlipping = true;
			FlipClock = 0.0f;
			FlipLength = 2.0f * BoundUp / FMath::Max(1.0f, -GetWorld()->GetGravityZ() * Move->GravityScale);
		}
	}
	UE_LOG(LogMJ, Verbose, TEXT("Bound: %.0f cm/s, momentum %.2f, %d in a row%s%s"), Across, ElanNow, BoundsInRow, bInRhythm ? TEXT(" (in rhythm)") : TEXT(""), bFlipping ? TEXT(" FRONT FLIP") : TEXT(""));

	// What he says, sometimes: a whoop when the going is good and the day is calm, nerves when it gets too fast.
	if (AMJGameMode* Game = GetWorld()->GetAuthGameMode<AMJGameMode>())
	{
		if (Across >= FearSpeed && FearCooldown <= 0.0f)
		{
			FearCooldown = FearEvery;
			if (FMath::FRand() < FearChance) { Game->Exclaim(TEXT("elias.run.fast")); }
		}
		else if (BoundsInRow >= 3 && ElanNow >= WhoopElan && Across >= WhoopSpeed && WhoopCooldown <= 0.0f && Game->LightMood())
		{
			WhoopCooldown = WhoopEvery;
			if (FMath::FRand() < WhoopChance) { Game->Exclaim(TEXT("elias.run.whoop")); }
		}
	}
}

void AMJCharacter::Stumble(const TCHAR* Why)
{
	if (IsStumbling())
	{
		return;
	}
	UE_LOG(LogMJ, Log, TEXT("Stumble (%s) at %.0f cm/s, momentum %.2f"), Why, GetVelocity().Size2D(), ElanNow);
	StumbleClock = StumbleTime;
	ElanNow = 0.0f;
	BoundsInRow = 0;
	bBoundChain = false;
	bBoundAir = false;
	BoundBuffer = 0.0f;
	// The knees go, the hands catch him, the speed is gone. No harm done.
	DipSpeed -= 170.0f;
	GetCharacterMovement()->Velocity *= FVector(0.2f, 0.2f, 1.0f);
	MarkSand(true, true);
	if (UMJAudio* Audio = UMJAudio::Get(this))
	{
		Audio->Play(TEXT("A_Land"), 0.9f, 0.8f);
		Audio->Play(TEXT("A_Step_2"), 0.9f, 0.8f);
	}
	LastSuitMove = -10.0f;
	SuitMove(0.9f);
	if (AMJGameMode* Game = GetWorld()->GetAuthGameMode<AMJGameMode>())
	{
		Game->Exclaim(TEXT("elias.run.trip"));
		if (Game->Effects())
		{
			const FVector Feet = GetActorLocation() - FVector(0, 0, 80.0f);
			for (int32 i = 0; i < 5; ++i)
			{
				Game->Effects()->Puff(Feet + FVector(FMath::FRandRange(-30.0f, 30.0f), FMath::FRandRange(-30.0f, 30.0f), 0.0f), FVector(FMath::FRandRange(-60.0f, 60.0f), FMath::FRandRange(-60.0f, 60.0f), 60.0f), 1.8f, 26.0f, 180.0f, 0.25f);
			}
		}
	}
	if (AMJPlayerController* PC = Cast<AMJPlayerController>(GetController())) { PC->Rumble(0.6f, 0.3f); }
}

void AMJCharacter::TickBounds(float DeltaSeconds, float Speed, bool bGrounded)
{
	UCharacterMovementComponent* Move = GetCharacterMovement();
	WhoopCooldown = FMath::Max(0.0f, WhoopCooldown - DeltaSeconds);
	FearCooldown = FMath::Max(0.0f, FearCooldown - DeltaSeconds);
	const bool bLandedNow = bJustLanded;
	bJustLanded = false;

	if (StumbleClock > 0.0f)
	{
		// Getting back up: slow for a moment, no bounding.
		StumbleClock = FMath::Max(0.0f, StumbleClock - DeltaSeconds);
		Move->MaxWalkSpeed *= FMath::Lerp(1.0f, 0.25f, StumbleClock / StumbleTime);
	}

	if (bGrounded)
	{
		GroundTime += DeltaSeconds;
		// A press made in the air just before touching down: the bound goes now, in rhythm.
		if (BoundBuffer > 0.0f && bBoundChain)
		{
			BoundBuffer = 0.0f;
			Bound(true);
			return;
		}
		BoundBuffer = 0.0f;
		if (bBoundChain && GroundTime <= BoundWindow)
		{
			// Between two bounds the boots do not brake: the speed waits for the next push.
			Move->MaxWalkSpeed = FMath::Max(Move->MaxWalkSpeed, LandSpeed);
		}
		else
		{
			// The window closed with no press: the rhythm is missed. Physics punishes (the boots brake, momentum is lost); at
			// speed, with Shift still held, he may trip. Nothing piles up.
			if (bBoundChain)
			{
				UE_LOG(LogMJ, Log, TEXT("Bound: rhythm missed at %.0f cm/s"), LandSpeed);
				ElanNow = FMath::Max(0.0f, ElanNow - 0.5f);
				if (LandSpeed >= MissTripSpeed && bSprinting && FMath::FRand() < MissTripChance) { Stumble(TEXT("missed the rhythm")); }
			}
			bBoundChain = false;
			BoundsInRow = 0;
			ElanNow = FMath::Max(0.0f, ElanNow - ElanLoss * DeltaSeconds);
		}
	}
	else
	{
		BoundBuffer = FMath::Max(0.0f, BoundBuffer - DeltaSeconds);
	}

	// Into a rock (or anything) head on, fast: most of the speed gone in one frame, and not from touching down.
	if (!bLandedNow && !IsStumbling() && PrevSpeed > 480.0f && Speed < PrevSpeed * 0.45f && (bBoundAir || IsBounding()))
	{
		Stumble(TEXT("hit something"));
	}
	PrevSpeed = Speed;
}

void AMJCharacter::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	// Hidden (in the truck, before the hatch, at lift-off): no shadow left behind either.
	if (FullBody->CastShadow == IsHidden()) { FullBody->SetCastShadow(!IsHidden()); }
	if (bSprinting && !bWasSprinting) { SuitMove(0.6f); }
	bWasSprinting = bSprinting;
	const UMJUserSettings* Settings = UMJUserSettings::Get();
	UCharacterMovementComponent* Move = GetCharacterMovement();
	// Section 43a: walking is 2.5 m/s. Shift held is a ramp: an easy trot, then a run up to 4.6 m/s over 3.5 s. As the breath
	// builds (BreathEffort) the cap eases down, gently, to a tired jog of 2.9 m/s. Letting go of Shift starts again. The bounds are unchanged.
	if (!bSprinting) { SprintClock = 0.0f; RunNow = WalkSpeed; }
	else { SprintClock += DeltaSeconds; }
	if (bSprinting)
	{
		const float Ramp = FMath::SmoothStep(0.0f, 1.0f, FMath::Clamp(SprintClock / RunRamp, 0.0f, 1.0f));
		float Wanted = FMath::Lerp(TrotSpeed, RunTop, Ramp);
		if (const AMJGameMode* BreathGame = GetWorld()->GetAuthGameMode<AMJGameMode>())
		{
			const float Tired = FMath::SmoothStep(0.0f, 1.0f, FMath::Clamp((BreathGame->Breath() - TiredFrom) / (TiredTo - TiredFrom), 0.0f, 1.0f));
			Wanted = FMath::Min(Wanted, FMath::Lerp(RunTop, RunTired, Tired));
		}
		RunNow = RunNow < WalkSpeed ? WalkSpeed : RunNow;
		RunNow = Wanted >= RunNow ? Wanted : FMath::FInterpConstantTo(RunNow, Wanted, DeltaSeconds, TiredEase);
	}
	Move->MaxWalkSpeed = bSprinting ? RunNow : WalkSpeed;
	// The wind (Docs/CIEL-METEO.md, section 5): Mars air pushes little, but here a storm is felt. A cheat, on purpose.
	// Pass 0.65: a person braces against the wind. The walker has its own curve (the truck keeps FMJWeatherNow::Push):
	// nothing until the wind is a storm you can see (Wind 0.55, the dust wall's front only grazes it), 1 in the storm,
	// 1.6 in the black storm. The direction is the player's intent (the movement input), never the velocity: with no
	// input the wind does nothing at all, so there is no drift once the keys are let go.
	if (const AMJGameMode* WindGame = GetWorld()->GetAuthGameMode<AMJGameMode>())
	{
		const FMJWeatherNow& W = WindGame->WeatherNow();
		// Section 24: inside (the capsule, a hub shelter) the wind does not push at all.
		const float Push = WindGame->Indoors() ? 0.0f : FMath::Clamp((W.Wind - 0.55f) / 0.45f, 0.0f, 1.0f) * (1.0f + 0.6f * W.Fury);
		// The input not consumed yet this frame, else the one consumed last frame without the wind's own share.
		FVector Raw = GetPendingMovementInputVector();
		if (Raw.SizeSquared2D() < 0.01f) { Raw = GetLastMovementInputVector() - WindInput; }
		WindInput = FVector::ZeroVector;
		const FVector Intent = Raw.SizeSquared2D() < 0.01f ? FVector::ZeroVector : Raw.GetSafeNormal2D();
		const FVector WindDir = W.WindDir();
		const float Along = Intent.IsNearlyZero() ? 0.0f : static_cast<float>(FVector::DotProduct(Intent, WindDir)); // -1 straight into the wind
		if (Push > 0.0f && !Intent.IsNearlyZero())
		{
			// Headwind slows the walk (never below 45 percent), a tailwind helps a little.
			Move->MaxWalkSpeed *= Along < 0.0f ? FMath::Max(0.45f, 1.0f - 0.38f * Push * -Along) : 1.0f + 0.08f * Push * Along;
			// A small push sideways, only while walking, capped: the player always goes where he aims, a little off.
			const FVector Side = WindDir - Intent * Along;
			if (Move->IsMovingOnGround() && !Side.IsNearlyZero())
			{
				WindInput = Side * FMath::Min(0.1f * Push, 0.15f);
				AddMovementInput(WindInput);
			}
		}
		WindAgainst = Intent.IsNearlyZero() ? 0.0f : Push * FMath::Max(0.0f, -Along);
	}

	const float Speed = GetVelocity().Size2D();
	const bool bGrounded = Move->IsMovingOnGround();
	const bool bWalking = bGrounded && Speed > 40.0f;
	TickBounds(DeltaSeconds, Speed, bGrounded);

	// Section 39: Shift alone no longer hops. Bounds are Shift + Space (see Bound).

	// Stopped on the ground: both boots settle into the sand where he stands, once.
	if (bGrounded && Speed < 15.0f)
	{
		if (!bStandingPrint) { bStandingPrint = true; MarkSand(true, false); }
	}
	else if (Speed > 40.0f)
	{
		bStandingPrint = false;
	}

	if (bWalking && !bSprinting)
	{
		StepDistance += Speed * DeltaSeconds;
		if (StepDistance > 87.0f * (bLeftFoot ? 1.0f : 2.0f) && StepDistance - Speed * DeltaSeconds <= 87.0f * (bLeftFoot ? 1.0f : 2.0f))
		{
			MarkSand(false, false); // a boot down every half stride, left then right
		}
		if (StepDistance > 175.0f)
		{
			StepDistance = 0.0f;
			if (UMJAudio* Audio = UMJAudio::Get(this))
			{
				Audio->Play(StepCue(), 0.55f, FMath::FRandRange(0.94f, 1.06f));
			}
		}
		BobPhase += Speed * DeltaSeconds * 0.017f;
	}

	// View: a slow sway when walking, a dip and recovery on each landing.
	const bool bMotion = Settings && Settings->bCameraShake && Settings->MotionAllowed();
	DipSpeed += (-Dip * 90.0f - DipSpeed * 11.0f) * DeltaSeconds;
	Dip = FMath::Clamp(Dip + DipSpeed * DeltaSeconds, -14.0f, 6.0f);
	// The boots stand in the sand, not on the hard ground: in his own prints, in a rut, he is lower by what is dug.
	{
		float Target = 0.0f;
		const AMJGameMode* SandGame = GetWorld()->GetAuthGameMode<AMJGameMode>();
		if (SandGame && SandGame->Sand() && Move->IsMovingOnGround() && SandGame->IsGround(Move->CurrentFloor.HitResult.GetActor()))
		{
			const FVector Side = GetActorRightVector() * 16.0f;
			Target = UMJTracks::RestCm - 0.5f * (SandGame->Sand()->SandAt(GetActorLocation() - Side) + SandGame->Sand()->SandAt(GetActorLocation() + Side));
		}
		SandSink = FMath::FInterpTo(SandSink, Target, DeltaSeconds, 8.0f);
		// Section 39: a front flip is a procedural turn of the whole body about the capsule's centre over the flight.
		FVector MeshAt(-24.0f, 0.0f, -88.0f - SandSink);
		FRotator MeshTurn(0.0f, -90.0f, 0.0f);
		if (bFlipping)
		{
			FlipClock += DeltaSeconds;
			const float Turn = 360.0f * FMath::Clamp(FlipClock / FlipLength, 0.0f, 1.0f);
			const FQuat Pitch(FVector::RightVector, FMath::DegreesToRadians(Turn)); // forward: the head goes down and over
			MeshAt = Pitch.RotateVector(MeshAt);
			MeshTurn = (Pitch * MeshTurn.Quaternion()).Rotator();
		}
		GetMesh()->SetRelativeLocationAndRotation(MeshAt, MeshTurn);
	}
	const float TargetZ = 66.0f - SandSink + (bMotion ? Dip + (bWalking && !bSprinting ? FMath::Sin(BobPhase) * 2.6f : 0.0f) : 0.0f);
	FVector Relative = Camera->GetRelativeLocation();
	Relative.Z = FMath::FInterpTo(Relative.Z, TargetZ, DeltaSeconds, 14.0f);
	// Section 43a: one camera. In the truck the same view gets the truck's speed kick and its shake.
	float Kick = 0.0f;
	FVector Jolt = FVector::ZeroVector;
	if (const AMJPlayerController* PC = Cast<AMJPlayerController>(GetController()))
	{
		if (PC->Mode() == EMJPlayerMode::Truck)
		{
			if (const AMJTruck* Driven = PC->DrivenTruck())
			{
				Kick = Driven->ViewKick();
				Jolt = Driven->ViewJolt();
			}
		}
	}
	Relative.X = Jolt.X;
	Relative.Y = Jolt.Y;
	Relative.Z += Jolt.Z;
	Camera->SetRelativeLocation(Relative);
	if (Settings)
	{
		const float Fov = FMath::Min(Settings->FieldOfView + Kick, 125.0f);
		Camera->SetFieldOfView(Fov);
		ChaseCamera->SetFieldOfView(Fov);
	}
	TickView(DeltaSeconds);

	// The helmet lamp (43a): only when he switched it on. Never by itself at night or in the storm.
	// The suit's chest light still comes on by itself in the black storm.
	bool bLight = false;
	bool bSuitLight = false;
	if (const AMJGameMode* Game = GetWorld()->GetAuthGameMode<AMJGameMode>())
	{
		if (Game->Mission && Game->App() == EMJApp::Playing)
		{
			const bool bBlack = Game->WeatherNow().Fury > 0.25f;
			bLight = Game->Mission->Facts.bLampOn && (Game->IsDark() || Game->StormAmount() > 0.5f) && !IsHidden();
			bSuitLight = bBlack && !IsHidden();
		}
	}
	if (HelmetLamp->IsVisible() != bLight) { HelmetLamp->SetVisibility(bLight); }
	if (SuitLight->IsVisible() != bSuitLight) { SuitLight->SetVisibility(bSuitLight); }
	if (WristLight->IsVisible() != bLight) { WristLight->SetVisibility(bLight); }
}

// ---------------------------------------------------------------------------------------------

AMJPlayerController::AMJPlayerController()
{
	bShowMouseCursor = false;
}

void AMJPlayerController::SetMode(EMJPlayerMode Next)
{
	if (Next == PlayerMode)
	{
		return;
	}
	UE_LOG(LogMJ, Log, TEXT("Player mode: %d -> %d"), (int32)PlayerMode, (int32)Next);
	PlayerMode = Next;
	SetAct(EMJAct::Free);
	Focus.Reset();
	FocusPrompt = FText::GetEmpty();
	if (Next != EMJPlayerMode::Foot && Next != EMJPlayerMode::Truck)
	{
		SetComp(EMJCompState::Closed);
	}
}

void AMJPlayerController::SetComp(EMJCompState Next)
{
	if (Next == Comp)
	{
		return;
	}
	UE_LOG(LogMJ, Log, TEXT("Comp panel: %s"), Next == EMJCompState::Open ? TEXT("Closed -> Open") : TEXT("Open -> Closed"));
	Comp = Next;
	CompRow = 0;
	SetCompFocus(EMJCompFocus::List);
	if (Next == EMJCompState::Open) { SetAct(EMJAct::Free); }
	if (UMJAudio* Audio = UMJAudio::Get(this))
	{
		Audio->Play(Next == EMJCompState::Open ? TEXT("A_Comp_Open") : TEXT("A_Comp_Close"), 0.7f);
	}
	if (AMJGameMode* Game = GetWorld()->GetAuthGameMode<AMJGameMode>())
	{
		Game->OnCompPanel(Next == EMJCompState::Open);
		// The Comp window takes the mouse while it is open.
		if (AMJHUD* Hud = Game->Hud()) { Hud->SetPointer(Next == EMJCompState::Open); }
	}
}

void AMJPlayerController::SetCompFocus(EMJCompFocus Next)
{
	if (Next != Focused)
	{
		UE_LOG(LogMJ, Verbose, TEXT("Comp focus: %d -> %d"), (int32)Focused, (int32)Next);
		Focused = Next;
	}
}

void AMJPlayerController::SetAct(EMJAct Next)
{
	if (Next == ActState)
	{
		return;
	}
	UE_LOG(LogMJ, Log, TEXT("Act: %d -> %d"), (int32)ActState, (int32)Next);
	const EMJAct Previous = ActState;
	ActState = Next;
	ActAge = 0.0f;
	HoldProgress = 0.0f;
	if (UMJAudio* Audio = UMJAudio::Get(this))
	{
		if (Next == EMJAct::Holding) { Audio->StartLoop(TEXT("A_Hold_Loop"), EMJBus::Sfx, 0.5f); }
		else if (Previous == EMJAct::Holding) { Audio->StopLoop(TEXT("A_Hold_Loop"), 0.15f); }
		if (Next == EMJAct::Inspecting) { Audio->Play(TEXT("A_Comp_Open"), 0.6f, 1.2f); }
	}
	if (Next == EMJAct::Free || Next == EMJAct::Holding)
	{
		Cards.Reset();
		InspectActor.Reset();
		PlaceBuild = -1;
		PlaceLot = -1;
		if (UWorld* PlayWorld = GetWorld())
		{
			if (AMJGameMode* Game = PlayWorld->GetAuthGameMode<AMJGameMode>())
			{
				Game->SetCityPlan(false);
			}
		}
	}
}

bool AMJPlayerController::ActionDown(const FString& Id) const
{
	if (AutoUse && Id == TEXT("Use")) { return true; }
	for (const bool bPad : { false, true })
	{
		for (const FKey& Key : MJ::Keys(Id, bPad))
		{
			if (Key.IsValid() && IsInputKeyDown(Key)) { return true; }
		}
	}
	return false;
}

bool AMJPlayerController::ActionPressed(const FString& Id) const
{
	if (AutoUseEdge && Id == TEXT("Use")) { return true; }
	for (const bool bPad : { false, true })
	{
		for (const FKey& Key : MJ::Keys(Id, bPad))
		{
			if (Key.IsValid() && WasInputKeyJustPressed(Key))
			{
				MJ::NoteDevice(bPad);
				return true;
			}
		}
	}
	return false;
}

void AMJPlayerController::Rumble(float Intensity, float Seconds)
{
	const UMJUserSettings* Settings = UMJUserSettings::Get();
	if (Settings && Settings->bVibration)
	{
		PlayDynamicForceFeedback(Intensity, Seconds, true, true, true, true);
	}
}

FVector2D AMJPlayerController::MoveInput() const
{
	FVector2D Out;
	Out.X = (ActionDown(TEXT("MoveRight")) ? 1.0f : 0.0f) - (ActionDown(TEXT("MoveLeft")) ? 1.0f : 0.0f);
	Out.Y = (ActionDown(TEXT("MoveForward")) ? 1.0f : 0.0f) - (ActionDown(TEXT("MoveBack")) ? 1.0f : 0.0f);
	const float PadX = GetInputAnalogKeyState(MJ::Axis(TEXT("MoveX")));
	const float PadY = GetInputAnalogKeyState(MJ::Axis(TEXT("MoveY")));
	if (FMath::Abs(PadX) > 0.2f) { Out.X += PadX; MJ::NoteDevice(true); }
	if (FMath::Abs(PadY) > 0.2f) { Out.Y += PadY; MJ::NoteDevice(true); }
	Out.X = FMath::Clamp(Out.X, -1.0, 1.0);
	Out.Y = FMath::Clamp(Out.Y, -1.0, 1.0);
	return Out;
}

void AMJPlayerController::Look(float DeltaSeconds, FRotator& Rotation, float PitchLimit) const
{
	const UMJUserSettings* Settings = UMJUserSettings::Get();
	const float MouseSens = Settings ? Settings->MouseSensitivity : 1.0f;
	const float PadSens = Settings ? Settings->GamepadSensitivity : 1.0f;
	const float Invert = (Settings && Settings->bInvertY) ? -1.0f : 1.0f;

	float MouseX = 0.0f, MouseY = 0.0f;
	GetInputMouseDelta(MouseX, MouseY);
	if (!FMath::IsNearlyZero(MouseX) || !FMath::IsNearlyZero(MouseY))
	{
		MJ::NoteDevice(false);
	}
	float Yaw = MouseX * 2.2f * MouseSens;
	float Pitch = MouseY * 2.2f * MouseSens * Invert;

	const float PadX = GetInputAnalogKeyState(MJ::Axis(TEXT("LookX")));
	const float PadY = GetInputAnalogKeyState(MJ::Axis(TEXT("LookY")));
	if (FMath::Abs(PadX) > 0.15f) { Yaw += PadX * 160.0f * PadSens * DeltaSeconds; }
	if (FMath::Abs(PadY) > 0.15f) { Pitch += PadY * 110.0f * PadSens * Invert * DeltaSeconds; }

	Rotation.Yaw += Yaw;
	Rotation.Pitch = FMath::Clamp(FRotator::NormalizeAxis(Rotation.Pitch) + Pitch, -PitchLimit, PitchLimit);
	Rotation.Roll = 0.0f;
}

// ---------------------------------------------------------------------------------------------
// Air and the mask: up where there is air, down where there is none. Nothing else decides it.

namespace
{
	// Development: mj.Windscreen 1 breaks the truck's windscreen (the cab loses its air), 0 mends it. The storm's rock comes later (24d).
	FAutoConsoleCommandWithWorldAndArgs GWindscreenCommand(
		TEXT("mj.Windscreen"),
		TEXT("1 breaks the truck's windscreen (the cab no longer holds air), 0 mends it."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			AMJGameMode* Game = World ? World->GetAuthGameMode<AMJGameMode>() : nullptr;
			if (Game && Game->Mission && Args.Num() > 0)
			{
				if (FCString::Atoi(*Args[0]) != 0) { Game->BreakWindscreen(); } // as the storm does it (24d): heard and said
				else
				{
					Game->Mission->Facts.bWindscreenBroken = false;
					if (AMJTruck* Cab = Game->GetTruck())
					{
						Cab->bGlassOut = false;
						Cab->ShowPane(true);
					}
				}
				UE_LOG(LogMJ, Log, TEXT("Windscreen: %s"), Game->Mission->Facts.bWindscreenBroken ? TEXT("broken") : TEXT("whole"));
			}
		}));
}

bool AMJPlayerController::ThirdPerson() const
{
	// The chase camera is the view, on foot and in the truck (43a). The visor on the screen follows this.
	const AMJCharacter* Body = Cast<AMJCharacter>(GetPawn());
	return Body && Body->IsThirdPerson();
}

bool AMJPlayerController::HasAir() const
{
	// Section 30: anywhere sealed. The truck is its own case (its door is part of entering and leaving); on foot, a place
	// marked "sealed" in Site.json whose door has been shut a moment (the capsule today). Never while the mask is being
	// put back on to go out.
	if (bLeaving || AirDelay > 0.0f)
	{
		return false;
	}
	const AMJGameMode* Game = GetWorld()->GetAuthGameMode<AMJGameMode>();
	if (!Game || !Game->Mission)
	{
		return false;
	}
	if (PlayerMode == EMJPlayerMode::Truck)
	{
		return Truck.IsValid() && !Game->Mission->Facts.bWindscreenBroken;
	}
	const APawn* Body = GetPawn();
	return PlayerMode == EMJPlayerMode::Foot && Body && !Body->IsHidden() && Game->SealedAround(Body->GetActorLocation());
}

void AMJPlayerController::SealThenUse(AActor* Door)
{
	SealedUse = Door;
	bLeaving = true; // the mask comes down; PlayerTick makes the Use again once it is sealed
}

void AMJPlayerController::PlayVisorTick()
{
	UMJAudio* VisorAudio = UMJAudio::Get(this);
	if (!VisorAudio)
	{
		return;
	}
	int32 TickIndex = FMath::RandRange(1, 3);
	if (TickIndex == VisorTickLast) { TickIndex = TickIndex % 3 + 1; }
	VisorTickLast = TickIndex;
	VisorTickCue = FName(*FString::Printf(TEXT("A_Visor_Tick_%d"), TickIndex));
	VisorAudio->Play(VisorTickCue, 0.32f);
}

void AMJPlayerController::TickMask(float DeltaSeconds)
{
	AirDelay = FMath::Max(0.0f, AirDelay - DeltaSeconds);
	const float Was = Mask;
	Mask = FMath::FInterpConstantTo(Mask, HasAir() ? 0.0f : 1.0f, DeltaSeconds, 1.0f / 0.45f);
	if (Was != Mask && (Was == 0.0f || Was == 1.0f))
	{
		// It starts moving: a soft unlock going up, the seal going down.
		if (UMJAudio* Audio = UMJAudio::Get(this))
		{
			if (Was == 1.0f) { Audio->Play(TEXT("A_Visor_Open"), 0.7f); }
			else if (Was == 0.0f) { Audio->Play(TEXT("A_Visor_Lock"), 0.7f); PlayVisorTick(); }
		}
	}
}

void AMJPlayerController::PlayerTick(float DeltaSeconds)
{
	Super::PlayerTick(DeltaSeconds);
	TickMask(FMath::Min(DeltaSeconds, 0.1f));
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	AMJGameMode* Game = World->GetAuthGameMode<AMJGameMode>();
	if (!Game || !Game->Mission || Game->App() != EMJApp::Playing)
	{
		MJMap::Close();
		return;
	}
	if (PlayerMode != EMJPlayerMode::Foot && PlayerMode != EMJPlayerMode::Truck)
	{
		MJMap::Close();
		return;
	}
	// Section 30: a door asked for with the mask off. Once the mask is sealed, the Use is made again and the door opens.
	if (SealedUse.IsValid() && PlayerMode == EMJPlayerMode::Foot)
	{
		bLeaving = true;
		if (Mask >= 1.0f)
		{
			AActor* Door = SealedUse.Get();
			SealedUse.Reset();
			bLeaving = false;
			Game->Use(Door);
		}
	}
	else if (SealedUse.IsValid() || (bLeaving && PlayerMode == EMJPlayerMode::Foot))
	{
		SealedUse.Reset();
		bLeaving = false;
	}
	ActAge += DeltaSeconds;
	const bool bBusy = ActState == EMJAct::Inspecting || ActState == EMJAct::PlacingGold || ActState == EMJAct::PlacingBlue;

	// Suit-page rebind owns the pressed key until it comes back up. The Comp toggle fires on release of a short
	// press, and Escape is Pause, so neither may see this press. Tick order does not matter: the row stays armed
	// until the HUD consumes the key, and the key stays swallowed until it is up.
	const AMJHUD* Hud = Cast<AMJHUD>(GetHUD());
	const bool bSuitKey = Hud && Hud->SuitRebindBlocks(this);
	if (bSuitKey)
	{
		LampHeld = 0.0f;
		bHoldDone = false;
		bHoldIsComp = false;
	}

	// M is the site map. A film already consumed the key (MJMovie keeps M as the magnifier); do not open the map then.
	if (MJMovie::IsOpen())
	{
		if (MJMap::IsOpen()) { MJMap::Close(); }
	}
	else if (!bSuitKey && ActionPressed(TEXT("Map")))
	{
		if (!MJMap::IsOpen() && Comp == EMJCompState::Open) { SetComp(EMJCompState::Closed); }
		MJMap::Toggle();
		return;
	}
	else if (!bSuitKey && MJMap::IsOpen() && ActionPressed(TEXT("Pause")))
	{
		MJMap::Close();
		return;
	}
	if (MJMap::IsOpen())
	{
		// The world keeps running. New walking and driving wait, the same way the Comp does, so the truck does not roll off blind.
		if (AMJCharacter* Walker = Cast<AMJCharacter>(GetPawn())) { Walker->bSprinting = false; }
		if (AMJTruck* Driven = Truck.Get())
		{
			Driven->Throttle = 0.0f;
			Driven->Steer = 0.0f;
			Driven->bBrake = true;
		}
		return;
	}

	if (!bSuitKey && ActionPressed(TEXT("Pause")))
	{
		// Escape first backs out of what is open.
		if (bBusy) { CancelAct(); }
		else if (Comp == EMJCompState::Open) { SetComp(EMJCompState::Closed); }
		else { Game->RequestPause(); }
		return;
	}
	// Section 40a(1): Tab (the Comp key) pressed and released opens or closes the Comp. Held for 2 s it switches a light and
	// opens nothing: the helmet lamp on foot, the truck's lights in the truck. (The gamepad's lamp button only does the hold.)
	if (!bSuitKey)
	{
		const bool bCompDown = ActionDown(TEXT("Comp")) && !bBusy;
		const bool bLampPad = ActionDown(TEXT("Lamp")) && Comp != EMJCompState::Open;
		if (bCompDown || bLampPad)
		{
			bHoldIsComp = bCompDown;
			const float Was = LampHeld;
			LampHeld += FApp::GetDeltaTime(); // real time, whatever the world's pace
			if (Was < 2.0f && LampHeld >= 2.0f && Comp != EMJCompState::Open)
			{
				bHoldDone = true;
				if (Mode() == EMJPlayerMode::Truck)
				{
					Game->Mission->Facts.bTruckLights = !Game->Mission->Facts.bTruckLights;
					if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_Lamp"), 0.8f, Game->Mission->Facts.bTruckLights ? 1.0f : 0.85f); }
				}
				else
				{
					Game->Mission->Facts.bLampOn = !Game->Mission->Facts.bLampOn;
					if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_Lamp"), 0.8f, Game->Mission->Facts.bLampOn ? 1.0f : 0.85f); }
				}
			}
		}
		else
		{
			const bool bTap = LampHeld > 0.0f && !bHoldDone && bHoldIsComp && LampHeld < 2.0f;
			LampHeld = 0.0f;
			bHoldDone = false;
			if (bTap && !bBusy)
			{
				SetComp(Comp == EMJCompState::Open ? EMJCompState::Closed : EMJCompState::Open);
				return;
			}
		}
	}
	if (!bSuitKey && ActionPressed(TEXT("QuickSave"))) { Game->QuickSave(); }
	if (!bSuitKey && ActionPressed(TEXT("QuickLoad"))) { Game->QuickLoad(); return; }
	if (!bSuitKey && ActionPressed(TEXT("Reply")) && Game->Comm() == EMJComm::AwaitingReply) { Game->Reply(); }
	// Section 27: R alone is the usual answer; R held (0.8 s), inside at night, says goodnight and goes to sleep.
	if (!bSuitKey && ActionDown(TEXT("Reply")) && Comp != EMJCompState::Open && !bBusy)
	{
		const float Was = ReplyHeld;
		ReplyHeld += FApp::GetDeltaTime(); // real time, whatever the world's pace
		if (Was < 0.8f && ReplyHeld >= 0.8f) { Game->TrySleep(); }
	}
	else
	{
		ReplyHeld = 0.0f;
	}
	// Radio key (N, pad DPad_Right): a tap is the next station; held 2 s switches the radio off, held 2 s again switches it back on.
	bRadioTap = false;
	if (!bSuitKey && ActionDown(TEXT("RadioNext")))
	{
		const float WasRadio = RadioHeld;
		RadioHeld += FApp::GetDeltaTime(); // real time, whatever the world's pace
		if (WasRadio < 2.0f && RadioHeld >= 2.0f) { Game->RadioToggle(); }
	}
	else
	{
		bRadioTap = RadioHeld > 0.0f && RadioHeld < 2.0f;
		RadioHeld = 0.0f;
	}
	if (TakeRadioTap()) { Game->RadioNext(); } // cab and pocket share the one radio

	if (Comp == EMJCompState::Open)
	{
		if (!bSuitKey) { TickComp(); }
		if (AMJCharacter* Body = Cast<AMJCharacter>(GetPawn())) { Body->bSprinting = false; }
		if (AMJTruck* Driven = Truck.Get()) { Driven->Throttle = 0.0f; Driven->Steer = 0.0f; Driven->bBrake = true; }
		return;
	}

	if (PlayerMode == EMJPlayerMode::Truck)
	{
		TickTruck(DeltaSeconds);
		return;
	}
	if (ActState == EMJAct::Inspecting)
	{
		// The card has the player's attention: he stands still while he reads it.
		if (AMJCharacter* Body = Cast<AMJCharacter>(GetPawn())) { Body->bSprinting = false; }
		TickInspect();
		return;
	}
	TickFoot(DeltaSeconds);
	// The wheel: a step back out of the helmet, or in. While an outline is placed, holding R makes the wheel turn it instead (Prophete, 14 nov.).
	const bool bPlacingNow = ActState == EMJAct::PlacingGold || ActState == EMJAct::PlacingBlue;
	if (ActState == EMJAct::Free || (bPlacingNow && !ActionDown(TEXT("Reply"))))
	{
		if (AMJCharacter* Body = Cast<AMJCharacter>(GetPawn()))
		{
			if (ActionPressed(TEXT("ViewFarther"))) { Body->StepView(1); UE_LOG(LogMJ, Log, TEXT("View: a step back (input), step %d"), Body->ViewStep()); }
			if (ActionPressed(TEXT("ViewCloser"))) { Body->StepView(-1); UE_LOG(LogMJ, Log, TEXT("View: a step in (input), step %d"), Body->ViewStep()); }
		}
	}
	if (ActState == EMJAct::PlacingGold || ActState == EMJAct::PlacingBlue)
	{
		TickPlacing(DeltaSeconds);
	}
	else
	{
		TickFocus(DeltaSeconds);
		if (ActState == EMJAct::Free && ActionPressed(TEXT("Deploy")))
		{
			const int32 Kit = Game->CarriedKit();
			if (Kit >= 0) { BeginPlacing(Kit); }
		}
	}
}

// ---------------------------------------------------------------------------------------------
// Comp window

int32 AMJPlayerController::CompRows() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return 0;
	}
	const AMJGameMode* Game = World->GetAuthGameMode<AMJGameMode>();
	if (!Game)
	{
		return 0;
	}
	const TArray<FMJDevice> Devices = Game->Devices();
	if (!Devices.IsValidIndex(CompDevice))
	{
		return 0;
	}
	const FMJDevice& Device = Devices[CompDevice];
	if (Device.Kind == EMJDevice::Garf) { return Game->SideMissions().Num() + Game->CompTopicCount(); }
	if (Device.Kind == EMJDevice::Robot && !Device.bGrey && Game->Mission && Game->Mission->Facts.Robots.IsValidIndex(Device.Index))
	{
		return MJAgency::RowCount(Game->Mission->Facts.Robots[Device.Index]);
	}
	return 0;
}

void AMJPlayerController::CompPick(int32 What, int32 Index)
{
	AMJGameMode* Game = GetWorld()->GetAuthGameMode<AMJGameMode>();
	if (Comp != EMJCompState::Open || !Game)
	{
		return;
	}
	UMJAudio* Audio = UMJAudio::Get(this);
	const TArray<FMJDevice> Devices = Game->Devices();
	if (What == 0 && Devices.IsValidIndex(Index))
	{
		CompDevice = Index;
		CompRow = 0;
		SetCompFocus(EMJCompFocus::List);
		if (Audio) { Audio->Play(TEXT("A_UI_Click"), 0.7f); }
		return;
	}
	if (!Devices.IsValidIndex(CompDevice) || Index < 0 || Index >= CompRows())
	{
		return;
	}
	const FMJDevice& Device = Devices[CompDevice];
	if (Device.Kind == EMJDevice::Garf && (What == 1 || What == 5))
	{
		CompRow = Index;
		SetCompFocus(EMJCompFocus::Panel);
		GarfRow(Index);
	}
	else if (What == 1)
	{
		CompRow = Index;
		SetCompFocus(EMJCompFocus::Panel);
		if (Audio) { Audio->Play(TEXT("A_UI_Click"), 0.7f); }
	}
	else if (Device.Kind == EMJDevice::Robot && (What == 6 || What == 7))
	{
		Game->AdjustAgency(Device.Index, Index, What == 7 ? 1 : -1);
		CompRow = Index;
		SetCompFocus(EMJCompFocus::Panel);
	}
	else if (Device.Kind == EMJDevice::Robot && What == 4)
	{
		if (Game->Mission && Game->Mission->Facts.Robots.IsValidIndex(Device.Index))
		{
			const FMJRobotFact& Fact = Game->Mission->Facts.Robots[Device.Index];
			if (MJAgency::IsPriorityRow(Fact, Index))
			{
				Game->TogglePriority(Device.Index, MJAgency::OrderIndex(Index));
			}
		}
		CompRow = Index;
		SetCompFocus(EMJCompFocus::Panel);
	}
	else if (Device.Kind == EMJDevice::Robot && (What == 2 || What == 3))
	{
		const int32 Direction = What == 2 ? -1 : 1;
		if (Game->Mission && Game->Mission->Facts.Robots.IsValidIndex(Device.Index) && MJAgency::IsPriorityRow(Game->Mission->Facts.Robots[Device.Index], Index))
		{
			Game->MovePriority(Device.Index, MJAgency::OrderIndex(Index), Direction);
			CompRow = FMath::Clamp(Index + Direction, 0, CompRows() - 1);
		}
		else
		{
			CompRow = Index;
		}
		SetCompFocus(EMJCompFocus::Panel);
	}
}

void AMJPlayerController::GarfRow(int32 Row)
{
	AMJGameMode* Game = GetWorld()->GetAuthGameMode<AMJGameMode>();
	if (!Game)
	{
		return;
	}
	const TArray<FMJSideMission> Sides = Game->SideMissions();
	if (Sides.IsValidIndex(Row))
	{
		Game->TogglePin(Sides[Row].Id);
		return;
	}
	if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_Comp_Confirm"), 0.7f); }
	Game->AskComp(Row - Sides.Num());
}

void AMJPlayerController::TickComp()
{
	// Menu navigation is the interface convention (arrows, Enter, Escape, A, B): it stays in code.
	AMJGameMode* Game = GetWorld()->GetAuthGameMode<AMJGameMode>();
	UMJAudio* Audio = UMJAudio::Get(this);
	const TArray<FMJDevice> Devices = Game->Devices();
	CompDevice = FMath::Clamp(CompDevice, 0, Devices.Num() - 1);
	const int32 Rows = CompRows();
	const FMJRobotFact* Sheet = nullptr;
	if (Game->Mission && Devices.IsValidIndex(CompDevice) && Devices[CompDevice].Kind == EMJDevice::Robot && Game->Mission->Facts.Robots.IsValidIndex(Devices[CompDevice].Index))
	{
		Sheet = &Game->Mission->Facts.Robots[Devices[CompDevice].Index];
	}
	const bool bUp = WasInputKeyJustPressed(EKeys::Up) || WasInputKeyJustPressed(EKeys::Gamepad_DPad_Up) || WasInputKeyJustPressed(EKeys::Gamepad_LeftStick_Up);
	const bool bDown = WasInputKeyJustPressed(EKeys::Down) || WasInputKeyJustPressed(EKeys::Gamepad_DPad_Down) || WasInputKeyJustPressed(EKeys::Gamepad_LeftStick_Down);
	const bool bLeft = WasInputKeyJustPressed(EKeys::Left) || WasInputKeyJustPressed(EKeys::Gamepad_DPad_Left) || WasInputKeyJustPressed(EKeys::Gamepad_LeftStick_Left);
	const bool bRight = WasInputKeyJustPressed(EKeys::Right) || WasInputKeyJustPressed(EKeys::Gamepad_DPad_Right) || WasInputKeyJustPressed(EKeys::Gamepad_LeftStick_Right);
	const bool bEnter = WasInputKeyJustPressed(EKeys::Enter) || WasInputKeyJustPressed(EKeys::Gamepad_FaceButton_Bottom);
	const bool bBack = WasInputKeyJustPressed(EKeys::Gamepad_FaceButton_Right);
	const int32 Step = bDown ? 1 : (bUp ? -1 : 0);

	switch (Focused)
	{
	case EMJCompFocus::List:
		if (Step != 0)
		{
			CompDevice = (CompDevice + Step + Devices.Num()) % Devices.Num();
			CompRow = 0;
			if (Audio) { Audio->Play(TEXT("A_UI_Hover"), 0.6f); }
		}
		if ((bRight || bEnter) && Rows > 0)
		{
			SetCompFocus(EMJCompFocus::Panel);
			if (Audio) { Audio->Play(TEXT("A_UI_Click"), 0.7f); }
		}
		if (bBack) { SetComp(EMJCompState::Closed); }
		break;

	case EMJCompFocus::Panel:
		if (Rows == 0) { SetCompFocus(EMJCompFocus::List); break; }
		if (Step != 0)
		{
			CompRow = (CompRow + Step + Rows) % Rows;
			if (Audio) { Audio->Play(TEXT("A_UI_Hover"), 0.6f); }
		}
		if (bEnter)
		{
			if (Audio) { Audio->Play(TEXT("A_UI_Click"), 0.7f); }
			if (Devices[CompDevice].Kind == EMJDevice::Garf) { GarfRow(CompRow); }
			else if (Sheet && MJAgency::IsPriorityRow(*Sheet, CompRow)) { SetCompFocus(EMJCompFocus::Grab); }
			else if (Sheet && MJAgency::CanAdjust(*Sheet, CompRow)) { Game->AdjustAgency(Devices[CompDevice].Index, CompRow, 1); }
		}
		// Space, or the left face button: tick a priority, or cycle the tactic.
		if ((WasInputKeyJustPressed(EKeys::SpaceBar) || WasInputKeyJustPressed(EKeys::Gamepad_FaceButton_Left)) && Sheet)
		{
			if (MJAgency::IsPriorityRow(*Sheet, CompRow)) { Game->TogglePriority(Devices[CompDevice].Index, MJAgency::OrderIndex(CompRow)); }
			else if (MJAgency::IsTacticRow(*Sheet, CompRow)) { Game->AdjustAgency(Devices[CompDevice].Index, CompRow, 1); }
		}
		if (Sheet && MJAgency::CanAdjust(*Sheet, CompRow))
		{
			const bool bPlus = WasInputKeyJustPressed(EKeys::Add) || WasInputKeyJustPressed(EKeys::Equals) || WasInputKeyJustPressed(EKeys::Gamepad_RightShoulder) || bRight;
			const bool bMinus = WasInputKeyJustPressed(EKeys::Subtract) || WasInputKeyJustPressed(EKeys::Hyphen) || WasInputKeyJustPressed(EKeys::Gamepad_LeftShoulder);
			if (bPlus) { Game->AdjustAgency(Devices[CompDevice].Index, CompRow, 1); }
			else if (bMinus) { Game->AdjustAgency(Devices[CompDevice].Index, CompRow, -1); }
		}
		if (bLeft || bBack) { SetCompFocus(EMJCompFocus::List); }
		break;

	case EMJCompFocus::Grab:
		if (Step != 0 && Sheet && MJAgency::IsPriorityRow(*Sheet, CompRow) && MJAgency::IsPriorityRow(*Sheet, CompRow + Step))
		{
			Game->MovePriority(Devices[CompDevice].Index, MJAgency::OrderIndex(CompRow), Step);
			CompRow += Step;
		}
		if (bEnter || bLeft || bBack)
		{
			SetCompFocus(EMJCompFocus::Panel);
			if (Audio) { Audio->Play(TEXT("A_UI_Click"), 0.7f); }
		}
		break;
	}
}

// ---------------------------------------------------------------------------------------------
// On foot

void AMJPlayerController::TickFoot(float DeltaSeconds)
{
	AMJCharacter* Body = Cast<AMJCharacter>(GetPawn());
	if (!Body)
	{
		return;
	}
	FRotator Rotation = GetControlRotation();
	Look(DeltaSeconds, Rotation, 85.0f);
	SetControlRotation(Rotation);

	const FVector2D Move = MoveInput();
	const FRotator YawOnly(0.0f, Rotation.Yaw, 0.0f);
	Body->AddMovementInput(YawOnly.Vector(), Move.Y);
	Body->AddMovementInput(YawOnly.RotateVector(FVector::RightVector), Move.X);
	Body->bSprinting = ActionDown(TEXT("Sprint")) && Move.Y > 0.1f;
	if (ActionPressed(TEXT("Jump")))
	{
		// Section 39: Shift + Space going forward is a bound (in rhythm they build speed); Space alone is the ordinary jump.
		Body->Bound(Body->bSprinting);
	}
}

void AMJPlayerController::TickFocus(float DeltaSeconds)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	AMJGameMode* Game = World->GetAuthGameMode<AMJGameMode>();
	AMJCharacter* Body = Cast<AMJCharacter>(GetPawn());
	if (!Game || !Body)
	{
		return;
	}
	FVector Start, Aim;
	Body->AimRay(GetControlRotation(), Start, Aim); // from the helmet, or along the centre of the view from behind
	const FVector End = Start + Aim * 340.0f;

	FCollisionQueryParams Params(TEXT("MJFocus"), true, Body);
	FHitResult Hit;
	AActor* Seen = nullptr;
	if (GetWorld()->LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, Params))
	{
		Seen = Hit.GetActor();
	}
	FMJUse Use = Game->DescribeUse(Seen);
	if (!Use.bFound)
	{
		// A wider pass, so small gear does not need a pixel-perfect aim.
		if (GetWorld()->SweepSingleByChannel(Hit, Start, End, FQuat::Identity, ECC_Visibility, FCollisionShape::MakeSphere(28.0f), Params))
		{
			Seen = Hit.GetActor();
			Use = Game->DescribeUse(Seen);
		}
	}

	// The body box covers the panes, so the trace above hits the hull. Ignore that box and keep the hit only when it
	// lands on the front of GlassUse: a look through the door continues into the cab and must still offer "drive".
	bool bGlassAim = false;
	if (Game->Mission && Game->Mission->Facts.bWindscreenBroken)
	{
		const bool bTruckHit = Cast<AMJTruck>(Seen) != nullptr;
		if (bTruckHit || !Use.bFound)
		{
			AMJTruck* Cab = bTruckHit ? Cast<AMJTruck>(Seen) : Game->GetTruck();
			if (Cab && Cab->GlassUse)
			{
				FCollisionQueryParams GlassParams(TEXT("MJGlassAim"), true, Body);
				if (Cab->Body) { GlassParams.AddIgnoredComponent(Cab->Body.Get()); }
				FHitResult GlassHit;
				if (World->LineTraceSingleByChannel(GlassHit, Start, End, ECC_Visibility, GlassParams) && GlassHit.GetComponent() == Cab->GlassUse.Get())
				{
					const FVector BoxNormal = Cab->GlassUse->GetComponentTransform().InverseTransformVectorNoScale(GlassHit.ImpactNormal);
					const bool bCloserThing = Use.bFound && !bTruckHit && Hit.bBlockingHit && Hit.Distance + 1.0f < GlassHit.Distance;
					if (BoxNormal.X > 0.7f && !bCloserThing)
					{
						Seen = Cab;
						Use = DescribeGlass(Game, Cab);
						bGlassAim = Use.bFound;
					}
				}
			}
		}
	}

	if (!Use.bFound)
	{
		Focus.Reset();
		FocusPrompt = FText::GetEmpty();
		bFocusAvailable = false;
		SetAct(EMJAct::Free);
		return;
	}
	if (Focus.Get() != Seen)
	{
		SetAct(EMJAct::Free);
	}
	// A repair hold that slips off the pane must not finish as "get in". Other holds (putting the truck in service) stay.
	if (ActState == EMJAct::Holding && bGlassHold && !bGlassAim)
	{
		bGlassHold = false;
		SetAct(EMJAct::Free);
	}
	Focus = Seen;
	FocusPrompt = Use.Prompt;
	bFocusAvailable = Use.bAvailable;
	bFocusInspect = Use.bInspect;
	// The truck line stays while the crosshair is on it: "Drive", or why it cannot be boarded.
	// It used to leave after 2 s of standing still, which left the door with nothing on screen.
	PromptAge = 0.0f;
	FocusHold = Use.bInspect ? 0.0f : Use.HoldSeconds;
	if (!Use.bAvailable)
	{
		SetAct(EMJAct::Free);
		return;
	}

	const UMJUserSettings* Settings = UMJUserSettings::Get();
	const bool bToggle = Settings && Settings->bHoldToggle;
	if (Use.bInspect)
	{
		if (ActionPressed(TEXT("Use"))) { BeginInspect(Seen); }
		return;
	}
	if (Use.HoldSeconds <= 0.0f)
	{
		if (ActionPressed(TEXT("Use")))
		{
			if (bGlassAim) { UseGlass(Game, Cast<AMJTruck>(Seen)); }
			else { Game->Use(Seen); }
		}
		return;
	}
	if (ActState == EMJAct::Free)
	{
		if (ActionPressed(TEXT("Use")))
		{
			bGlassHold = bGlassAim;
			SetAct(EMJAct::Holding);
		}
		return;
	}
	// Holding: keeps going while the key is held, or on its own if "press once" is chosen.
	if (!bToggle && !ActionDown(TEXT("Use")))
	{
		SetAct(EMJAct::Free);
		return;
	}
	if (bToggle && ActionPressed(TEXT("Use")))
	{
		SetAct(EMJAct::Free);
		return;
	}
	HoldProgress += DeltaSeconds;
	Game->OnEffort(DeltaSeconds);
	if (HoldProgress >= Use.HoldSeconds)
	{
		SetAct(EMJAct::Free);
		bGlassHold = false;
		Rumble(0.5f, 0.2f);
		if (bGlassAim) { UseGlass(Game, Cast<AMJTruck>(Seen)); }
		else { Game->Use(Seen); }
	}
}

// ---------------------------------------------------------------------------------------------
// Cards and placement

void AMJPlayerController::BeginInspect(AActor* Actor)
{
	UWorld* World = GetWorld();
	AMJGameMode* Game = World ? World->GetAuthGameMode<AMJGameMode>() : nullptr;
	if (!Game)
	{
		return;
	}
	TArray<FMJCard> Found = Game->BeginInspect(Actor);
	if (Found.Num() == 0)
	{
		return;
	}
	SetAct(EMJAct::Inspecting);
	Cards = MoveTemp(Found);
	InspectActor = Actor;
	// Start on the first card that can be confirmed.
	CardIndex = 0;
	for (int32 i = 0; i < Cards.Num(); ++i)
	{
		if (Cards[i].bEnabled) { CardIndex = i; break; }
	}
	FocusPrompt = FText::GetEmpty();
}

void AMJPlayerController::TickInspect()
{
	UMJAudio* Audio = UMJAudio::Get(this);
	const bool bPrevious = WasInputKeyJustPressed(EKeys::Left) || WasInputKeyJustPressed(EKeys::Up) || WasInputKeyJustPressed(EKeys::Gamepad_DPad_Left) || WasInputKeyJustPressed(EKeys::Gamepad_LeftStick_Left);
	const bool bNext = WasInputKeyJustPressed(EKeys::Right) || WasInputKeyJustPressed(EKeys::Down) || WasInputKeyJustPressed(EKeys::Gamepad_DPad_Right) || WasInputKeyJustPressed(EKeys::Gamepad_LeftStick_Right);
	if (Cards.Num() > 1 && (bPrevious || bNext))
	{
		CardIndex = (CardIndex + (bNext ? 1 : Cards.Num() - 1)) % Cards.Num();
		ActAge = 0.25f; // the new card slides in, briefly
		if (Audio) { Audio->Play(TEXT("A_UI_Hover"), 0.6f); }
	}
	if (ActAge > 0.2f && (ActionPressed(TEXT("Use")) || WasInputKeyJustPressed(EKeys::Enter) || WasInputKeyJustPressed(EKeys::Gamepad_FaceButton_Bottom)))
	{
		ConfirmAct();
	}
	else if (WasInputKeyJustPressed(EKeys::Gamepad_FaceButton_Right))
	{
		CancelAct();
	}
}

void AMJPlayerController::BeginPlacing(int32 Build)
{
	if (Build < 0 || Build >= MJIds::NumBuilds)
	{
		return;
	}
	const bool bGold = MJIds::Builds[Build].bGold;
	SetAct(bGold ? EMJAct::PlacingGold : EMJAct::PlacingBlue);
	PlaceBuild = Build;
	PlaceLot = -1;
	PlaceYaw = GetControlRotation().Yaw + 180.0f; // panels face the player to begin with
	bPlaceValid = bGold;
	if (UWorld* PlayWorld = GetWorld())
	{
		if (AMJGameMode* Game = PlayWorld->GetAuthGameMode<AMJGameMode>())
		{
			Game->SetCityPlan(true, Build);
			if (bGold)
			{
				PlaceLot = Game->HomeLot(Build);
				if (PlaceLot >= 0) { PlaceWhere = Game->LotTransform(PlaceLot); }
			}
			Game->SetPlanAim(PlaceLot);
		}
	}
	if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_UI_Click"), 0.7f, 1.2f); }
}

void AMJPlayerController::TickPlacing(float DeltaSeconds)
{
	UWorld* World = GetWorld();
	AMJGameMode* Game = World ? World->GetAuthGameMode<AMJGameMode>() : nullptr;
	AMJCharacter* Body = Cast<AMJCharacter>(GetPawn());
	if (!Game || !Body || PlaceBuild < 0)
	{
		SetAct(EMJAct::Free);
		return;
	}
	FocusPrompt = FText::GetEmpty();
	if (ActState == EMJAct::PlacingGold)
	{
		// A long look picks any free parcel of this kit. A miss keeps the home parcel, so one confirm still builds.
		FVector Start, Aim;
		Body->AimRay(GetControlRotation(), Start, Aim);
		const FVector End = Start + Aim * 40000.0f;
		FCollisionQueryParams Params(TEXT("MJPlace"), true, Body);
		FHitResult Hit;
		const bool bHit = GetWorld()->LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, Params);
		PlaceLot = Game->LotUnder(PlaceBuild, bHit ? Hit.ImpactPoint : End);
		if (PlaceLot < 0)
		{
			PlaceLot = Game->HomeLot(PlaceBuild);
		}
		if (PlaceLot >= 0)
		{
			PlaceWhere = Game->LotTransform(PlaceLot);
		}
		bPlaceValid = true;
		Game->SetPlanAim(PlaceLot);
		Game->ShowGhost(PlaceBuild, true, PlaceLot >= 0 ? &PlaceWhere : nullptr, true);
	}
	else
	{
		// Pale blue: the outline follows the aim on the ground; the wheel turns it.
		const bool bWheelTurns = ActionDown(TEXT("Reply")) || IsInputKeyDown(EKeys::Gamepad_LeftTrigger) || IsInputKeyDown(EKeys::Gamepad_RightTrigger); // hold R, then the wheel turns; without R it zooms
		const float Turn = bWheelTurns ? (ActionPressed(TEXT("RotateRight")) ? 1.0f : 0.0f) - (ActionPressed(TEXT("RotateLeft")) ? 1.0f : 0.0f) : 0.0f;
		PlaceYaw += Turn * 15.0f;
		if (!FMath::IsNearlyZero(Turn))
		{
			if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_UI_Hover"), 0.5f); }
		}
		FVector Start, Aim;
		Body->AimRay(GetControlRotation(), Start, Aim);
		const FVector End = Start + Aim * 1400.0f;
		FCollisionQueryParams Params(TEXT("MJPlace"), true, Body);
		FHitResult Hit;
		bool bGround = GetWorld()->LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, Params);
		FVector At = bGround ? Hit.ImpactPoint : End;
		if (!bGround)
		{
			At.Z = Game->GroundZ(At);
		}
		// Open, level ground only, with room around it.
		bPlaceValid = bGround && Game->IsGround(Hit.GetActor()) && Hit.ImpactNormal.Z > 0.93f && FVector::Dist2D(At, Start) > 220.0f;
		if (bPlaceValid)
		{
			FHitResult Block;
			bPlaceValid = !GetWorld()->SweepSingleByChannel(Block, At + FVector(0, 0, 160.0f), At + FVector(0, 0, 161.0f), FQuat::Identity, ECC_Visibility, FCollisionShape::MakeSphere(120.0f), Params);
		}
		// A solar kit can also take a free solar parcel under the aim. Open ground stays valid.
		PlaceLot = bGround ? Game->LotUnder(PlaceBuild, At) : INDEX_NONE;
		if (PlaceLot >= 0)
		{
			PlaceWhere = Game->LotTransform(PlaceLot);
			bPlaceValid = true;
		}
		else
		{
			PlaceWhere = FTransform(FRotator(0.0f, PlaceYaw, 0.0f), At);
		}
		Game->SetPlanAim(PlaceLot);
		Game->ShowGhost(PlaceBuild, true, &PlaceWhere, bPlaceValid);
	}
	if (ActAge > 0.2f && (WasInputKeyJustPressed(EKeys::LeftMouseButton) || ActionPressed(TEXT("Use")))) // a blueprint is put down with a click (Prophete, 14 nov.); Use stays for the gamepad
	{
		ConfirmAct();
	}
}

void AMJPlayerController::ConfirmAct()
{
	UWorld* World = GetWorld();
	AMJGameMode* Game = World ? World->GetAuthGameMode<AMJGameMode>() : nullptr;
	if (!Game)
	{
		return;
	}
	UMJAudio* Audio = UMJAudio::Get(this);
	switch (ActState)
	{
	case EMJAct::Inspecting:
	{
		if (!Cards.IsValidIndex(CardIndex) || !Cards[CardIndex].bEnabled)
		{
			if (Audio) { Audio->Play(TEXT("A_UI_Back"), 0.6f); }
			if (Cards.IsValidIndex(CardIndex) && Cards[CardIndex].bInfo) { SetAct(EMJAct::Free); } // a read-only card: the use key closes it
			return;
		}
		const int32 Build = Game->ConfirmCard(InspectActor.Get(), Cards[CardIndex]);
		if (Build >= 0) { BeginPlacing(Build); }
		else { SetAct(EMJAct::Free); }
		break;
	}
	case EMJAct::PlacingGold:
		if (PlaceLot >= 0) { Game->OrderBuild(PlaceBuild, &PlaceWhere); }
		else { Game->OrderBuild(PlaceBuild); }
		SetAct(EMJAct::Free);
		break;
	case EMJAct::PlacingBlue:
		if (PlaceLot < 0 && !bPlaceValid)
		{
			if (Audio) { Audio->Play(TEXT("A_UI_Error"), 0.7f); }
			return;
		}
		Game->OrderBuild(PlaceBuild, &PlaceWhere);
		SetAct(EMJAct::Free);
		break;
	default:
		break;
	}
}

void AMJPlayerController::CancelAct()
{
	if (ActState == EMJAct::Inspecting || ActState == EMJAct::PlacingGold || ActState == EMJAct::PlacingBlue)
	{
		UWorld* World = GetWorld();
		AMJGameMode* Game = World ? World->GetAuthGameMode<AMJGameMode>() : nullptr;
		if (Game && PlaceBuild >= 0) { Game->ShowGhost(PlaceBuild, false); }
		if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_UI_Back"), 0.7f); }
		SetAct(EMJAct::Free);
	}
}

// ---------------------------------------------------------------------------------------------
// Truck

void AMJPlayerController::TickTruck(float DeltaSeconds)
{
	AMJTruck* Driven = Truck.Get();
	if (!Driven)
	{
		SetMode(EMJPlayerMode::Foot);
		return;
	}
	// Section 43a: the same wheel as on foot. Back steps out of the helmet, forward comes back in. No loop, no nose camera.
	// A key shared with the wipers (gamepad down) wipes and does not also zoom.
	if (Comp == EMJCompState::Closed)
	{
		if (AMJCharacter* Rider = Cast<AMJCharacter>(GetPawn()))
		{
			if (ActionPressed(TEXT("ViewFarther")) && !ActionPressed(TEXT("Wipers"))) { Rider->StepView(1); }
			if (ActionPressed(TEXT("ViewCloser"))) { Rider->StepView(-1); }
		}
	}
	// Section 40a(7): the radio. Right / Left arrows: next / previous track; Up / Down arrows: the volume (the radio's own).
	if (Comp == EMJCompState::Closed)
	{
		AMJGameMode* RadioGame = GetWorld()->GetAuthGameMode<AMJGameMode>();
		if (RadioGame && WasInputKeyJustPressed(EKeys::Right)) { RadioGame->RadioTrack(1); }
		if (RadioGame && WasInputKeyJustPressed(EKeys::Left)) { RadioGame->RadioTrack(-1); }
		if (UMJAudio* RadioAudio = UMJAudio::Get(this))
		{
			const float Step = (IsInputKeyDown(EKeys::Up) ? 1.0f : 0.0f) - (IsInputKeyDown(EKeys::Down) ? 1.0f : 0.0f);
			if (Step != 0.0f)
			{
				RadioAudio->RadioGain = FMath::Clamp(RadioAudio->RadioGain + Step * 0.5f * DeltaSeconds, 0.0f, 1.0f);
			}
		}
	}
	// The windscreen wipers: one stroke a press (brief 3.2, point 9).
	if (Comp == EMJCompState::Closed && ActionPressed(TEXT("Wipers")))
	{
		Driven->Wipe();
	}
	// Same look range as on foot, so getting in does not clamp the view he already had.
	Look(DeltaSeconds, Driven->Look, 85.0f);
	Driven->Look.Yaw = FRotator::NormalizeAxis(Driven->Look.Yaw);
	// The one camera is his. It follows the control rotation, so that rotation is the truck's heading plus where he looks.
	SetControlRotation(FRotator(Driven->Look.Pitch, Driven->GetActorRotation().Yaw + Driven->Look.Yaw, 0.0f));
	if (AMJCharacter* Rider = Cast<AMJCharacter>(GetPawn()))
	{
		// Stay seated at the cab eye. His own yaw would fight the attachment.
		Rider->bUseControllerRotationYaw = false;
		Rider->Boom->bDoCollisionTest = false; // the cab would otherwise pull the chase camera back to his eyes
		Rider->SetActorRelativeLocation(Driven->DriverEye() - FVector(0.0f, 0.0f, 66.0f));
		Rider->SetActorRelativeRotation(FRotator::ZeroRotator);
	}

	const FVector2D Move = MoveInput();
	Driven->Throttle = FMath::Clamp((float)Move.Y + AutoThrottle, -1.0f, 1.0f);
	Driven->Steer = FMath::Clamp((float)Move.X + AutoSteer, -1.0f, 1.0f);
	Driven->bBrake = ActionDown(TEXT("Brake")) || AutoBrake;
	Driven->bBoost = ActionDown(TEXT("Boost")) || AutoBoost;
	if (const UMJUserSettings* Settings = UMJUserSettings::Get())
	{
		// The view opens a little with speed and the boost (not with reduced motion: the truck gives 0 then).
		Driven->ViewCamera()->SetFieldOfView(FMath::Min(Settings->FieldOfView + Driven->ViewKick(), 125.0f));
	}

	// Stopped: the way out, with the key. Rolling: "stop to get out", no key (the brake does that).
	// Brief 3.35, P1.15: at speed the first press only warns; a second press within JumpWarnWindow jumps.
	const bool bStopped = Driven->IsStopped();
	const bool bFast = FMath::Abs(Driven->SpeedMs()) >= JumpWarnFromMs;
	JumpWarnLeft = FMath::Max(0.0f, JumpWarnLeft - DeltaSeconds);
	FocusPrompt = bStopped ? MJ::T(TEXT("use.truck.exit")) : (JumpWarnLeft > 0.0f ? MJ::T(TEXT("use.truck.jump")) : MJ::T(TEXT("use.truck.stop")));
	bFocusAvailable = bStopped || JumpWarnLeft > 0.0f;
	bFocusInspect = false;
	FocusHold = 0.0f;
	// The mask comes down first; the door opens only once it is sealed.
	if (ActionPressed(TEXT("Use")))
	{
		if (bFast && JumpWarnLeft <= 0.0f)
		{
			JumpWarnLeft = JumpWarnWindow;
			if (AMJHUD* H = Cast<AMJHUD>(GetHUD())) { H->Toast(MJ::T(TEXT("truck.jump.warn"))); }
			if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_UI_Error"), 0.7f); }
		}
		else
		{
			JumpWarnLeft = 0.0f;
			bLeaving = true;
		}
	}
	if (bLeaving && Mask >= 1.0f)
	{
		ExitTruck();
	}
}

void AMJPlayerController::EnterTruck(AMJTruck* InTruck)
{
	AMJCharacter* Body = Cast<AMJCharacter>(GetPawn());
	if (!InTruck || !Body)
	{
		return;
	}
	Truck = InTruck;
	// The GarfTruck's door on his side swings open and shuts behind him (shut by 0.75 s, with the sound at 0.7 s).
	InTruck->OpenDoor(InTruck->DoorSide(Body->GetActorLocation()), 0.4f);
	Body->SetActorEnableCollision(false);
	Body->SetActorHiddenInGame(true);
	Body->GetCharacterMovement()->DisableMovement();
	Body->AttachToActor(InTruck, FAttachmentTransformRules::SnapToTargetNotIncludingScale);
	// Section 43a: keep the camera he had. The pawn sits so that camera is at the driver's eyes. No blend, no reset of the wheel step.
	const FRotator Control = GetControlRotation();
	const float TruckYaw = InTruck->GetActorRotation().Yaw;
	InTruck->Look = FRotator(FMath::Clamp(FRotator::NormalizeAxis(Control.Pitch), -85.0f, 85.0f), FRotator::NormalizeAxis(Control.Yaw - TruckYaw), 0.0f);
	Body->bUseControllerRotationYaw = false;
	Body->Boom->bDoCollisionTest = false;
	Body->SetActorRelativeLocation(InTruck->DriverEye() - FVector(0.0f, 0.0f, 66.0f));
	Body->SetActorRelativeRotation(FRotator::ZeroRotator);
	InTruck->SetState(EMJTruckState::Driven);
	bLeaving = false;
	AirDelay = 0.9f; // the door shuts at 0.7 s; the mask lifts after that
	if (GetViewTarget() != Body) { SetViewTarget(Body); }
	SetMode(EMJPlayerMode::Truck);
	if (AMJGameMode* Game = GetWorld()->GetAuthGameMode<AMJGameMode>()) { Game->Event(TEXT("truck_in")); } // the radio's truck exchange, once (24g)
	// The door opens, shuts behind him, the belt clicks.
	if (UMJAudio* Audio = UMJAudio::Get(this))
	{
		Audio->Play(TEXT("A_Truck_Door_Open"), 0.8f, 1.0f, EMJBus::Sfx);
		TWeakObjectPtr<UMJAudio> Weak(Audio);
		FTimerHandle Shut, Belt;
		GetWorldTimerManager().SetTimer(Shut, [Weak]() { if (Weak.IsValid()) { Weak->Play(TEXT("A_Truck_Door_Close"), 0.9f, 1.0f, EMJBus::Sfx); } }, 0.7f, false);
		GetWorldTimerManager().SetTimer(Belt, [Weak]() { if (Weak.IsValid()) { Weak->Play(TEXT("A_Truck_Belt"), 0.8f, 1.0f, EMJBus::Sfx); } }, 1.3f, false);
	}
}

namespace
{
	// A step out of the cab: on the sand, not inside a rock or a wall, not under the ground.
	// ExitLocation tries the two doors, then a point 250 cm above the pivot. Its sweep misses a rock
	// when the trace starts inside the rock, and it never tries behind the tail. The box is 280 x 120.
	FVector ExitStand(const AMJTruck* Truck, const AMJGameMode* Game, const AActor* Rider)
	{
		if (!Truck)
		{
			return FVector::ZeroVector;
		}
		UWorld* World = Truck->GetWorld();
		if (!World)
		{
			return Truck->GetActorLocation();
		}
		const float Half = 88.0f;
		const float Radius = 34.0f;
		const FVector Air = Truck->GetActorLocation() + FVector(0.0f, 0.0f, 250.0f);
		const FVector Offered = Truck->ExitLocation();

		auto Blocked = [&](const FVector& Centre) -> bool
		{
			FCollisionQueryParams Params(TEXT("MJExitClear"), false, Truck);
			if (Rider) { Params.AddIgnoredActor(Rider); }
			const FCollisionShape Capsule = FCollisionShape::MakeCapsule(Radius, Half);
			FHitResult Hit;
			// A nudge, not a drop. A sweep down onto the sand hits the ground and would refuse every spot.
			const bool bSweep = World->SweepSingleByChannel(Hit, Centre, Centre + FVector(0.0f, 0.0f, 1.0f), FQuat::Identity, ECC_WorldStatic, Capsule, Params);
			const bool bInside = World->OverlapBlockingTestByChannel(Centre, FQuat::Identity, ECC_WorldStatic, Capsule, Params);
			return bSweep || bInside;
		};
		auto InCab = [&](const FVector& WorldPoint) -> bool
		{
			const FVector Local = Truck->GetActorTransform().InverseTransformPosition(WorldPoint);
			return FMath::Abs(Local.X) < 330.0f && FMath::Abs(Local.Y) < 180.0f;
		};
		auto TrySpot = [&](const FVector& At, FVector& Out) -> bool
		{
			FCollisionQueryParams Params(TEXT("MJExitGround"), false, Truck);
			if (Rider) { Params.AddIgnoredActor(Rider); }
			FHitResult Ground;
			if (!World->LineTraceSingleByChannel(Ground, At + FVector(0.0f, 0.0f, 450.0f), At - FVector(0.0f, 0.0f, 900.0f), ECC_WorldStatic, Params))
			{
				return false;
			}
			if (Ground.ImpactNormal.Z < 0.55f)
			{
				return false;
			}
			// Same clearance as ExitLocation (centre about 12 cm above a capsule of this half-height).
			const FVector Centre(Ground.ImpactPoint.X, Ground.ImpactPoint.Y, Ground.ImpactPoint.Z + Half + 12.0f);
			if (InCab(Centre) || Blocked(Centre))
			{
				return false;
			}
			if (Game)
			{
				const float Sand = Game->GroundZ(Centre);
				if (Centre.Z - Half < Sand - 20.0f)
				{
					return false;
				}
				if (FVector::Dist2D(Game->ClearOfRocks(Centre), Centre) > 20.0f)
				{
					return false;
				}
			}
			Out = Centre;
			return true;
		};

		FVector Found;
		if (FVector::DistSquared(Offered, Air) > 4.0f && TrySpot(Offered, Found))
		{
			return Found;
		}
		// Door sides, a step further out, then behind the tail.
		const FVector Local[] = {
			FVector(145.0f, -250.0f, 0.0f),
			FVector(145.0f, 250.0f, 0.0f),
			FVector(145.0f, -370.0f, 0.0f),
			FVector(145.0f, 370.0f, 0.0f),
			FVector(-480.0f, -210.0f, 0.0f),
			FVector(-480.0f, 210.0f, 0.0f),
			FVector(-540.0f, 0.0f, 0.0f),
		};
		for (const FVector& Spot : Local)
		{
			if (TrySpot(Truck->GetActorTransform().TransformPosition(Spot), Found))
			{
				UE_LOG(LogMJ, Log, TEXT("Exit: door side blocked, placed %.0f cm from the door query"), FVector::Dist2D(Found, Offered));
				return Found;
			}
		}
		UE_LOG(LogMJ, Log, TEXT("Exit: no clear side or rear, keeping the door query (%.0f, %.0f, %.0f)"), Offered.X, Offered.Y, Offered.Z);
		return Offered;
	}
}

void AMJPlayerController::ExitTruck()
{
	AMJTruck* Driven = Truck.Get();
	AMJCharacter* Body = Cast<AMJCharacter>(GetPawn());
	if (!Driven || !Body)
	{
		return;
	}
	bLeaving = false;
	Mask = 1.0f; // never outside without it (the scripted run calls this directly)
	const float Speed = Driven->SpeedMs() * 100.0f; // cm/s
	const bool bRolling = FMath::Abs(Speed) >= 150.0f;
	// The belt lets go, the door opens; at rest he shuts it behind him.
	if (UMJAudio* Audio = UMJAudio::Get(this))
	{
		Audio->Play(TEXT("A_Truck_Belt"), 0.6f, 1.15f, EMJBus::Sfx);
		Audio->Play(TEXT("A_Truck_Door_Open"), 0.8f, 1.05f, EMJBus::Sfx);
		if (!bRolling)
		{
			TWeakObjectPtr<AMJTruck> WeakTruck(Driven);
			TWeakObjectPtr<UMJAudio> Weak(Audio);
			FTimerHandle Shut;
			GetWorldTimerManager().SetTimer(Shut, [Weak, WeakTruck]() { if (Weak.IsValid() && WeakTruck.IsValid()) { Weak->PlayAt(TEXT("A_Truck_Door_Close"), WeakTruck->GetActorLocation(), 0.9f); } }, 0.9f, false);
		}
	}
	Driven->SetState(EMJTruckState::Ready);
	if (bRolling)
	{
		Driven->bBrake = false; // nobody at the wheel: it rolls on and slows down by itself
	}
	AMJGameMode* Game = GetWorld() ? GetWorld()->GetAuthGameMode<AMJGameMode>() : nullptr;
	const FVector Out = ExitStand(Driven, Game, Body);
	// The door on the side he steps out swings open; it shuts by itself (by 0.9 s, with the sound), later if he jumped.
	Driven->OpenDoor(Driven->DoorSide(Out), bRolling ? 1.5f : 0.55f);
	const FRotator Kept(Driven->Look.Pitch, Driven->GetActorRotation().Yaw + Driven->Look.Yaw, 0.0f);
	Body->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
	Body->SetActorLocation(Out);
	Body->SetActorRotation(FRotator(0.0f, Kept.Yaw, 0.0f));
	Body->SetActorEnableCollision(true);
	Body->SetActorHiddenInGame(false);
	Body->bUseControllerRotationYaw = true;
	Body->Boom->bDoCollisionTest = true;
	Body->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
	if (bRolling)
	{
		// Stepped down from a moving truck: the door opens, a step out, still carried along by the truck.
		// He lands running and stumbles (AMJCharacter::Landed).
		FVector Side = Out - Driven->GetActorLocation();
		Side.Z = 0.0f;
		Body->LaunchCharacter(Side.GetSafeNormal() * 110.0f + Driven->GetActorForwardVector() * Speed * 0.85f + FVector(0.0f, 0.0f, 70.0f), true, true);
		UE_LOG(LogMJ, Log, TEXT("Jumped out of the truck at %.0f km/h"), FMath::Abs(Speed) * 0.036f);
		if (Game) { Game->Event(TEXT("truck_jump")); }
	}
	SetControlRotation(Kept);
	if (GetViewTarget() != Body) { SetViewTarget(Body); }
	Truck.Reset();
	SetMode(EMJPlayerMode::Foot);
}
