#include "MJWorld.h"
#include "MJCore.h"
#include "MJAgency.h"
#include "MJAudio.h"
#include "MJGameMode.h"
#include "MJTracks.h"
#include "MJUserSettings.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "MJRobotAnim.h"
#include "Components/BoxComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Camera/CameraComponent.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MJPlayer.h"
#include "MJUi.h"
#include "Camera/PlayerCameraManager.h"
#include "HAL/IConsoleManager.h"
#include "Dom/JsonObject.h"
#include "Math/RotationMatrix.h"

AMJThing::AMJThing()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	// The actor frame is the asset's own frame (+X forward); the mesh child carries any import-axis fix.
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Root->SetMobility(EComponentMobility::Movable);
	RootComponent = Root;
	Mesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Mesh"));
	Mesh->SetMobility(EComponentMobility::Movable);
	Mesh->SetCollisionProfileName(TEXT("BlockAll"));
	Mesh->SetupAttachment(Root);
}

void AMJThing::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	bool bBusy = false;
	if (MoveTime < MoveDuration)
	{
		MoveTime = FMath::Min(MoveTime + DeltaSeconds, MoveDuration);
		const float Alpha = FMath::InterpEaseInOut(0.0f, 1.0f, MoveTime / MoveDuration, 2.0f);
		SetActorLocationAndRotation(FMath::Lerp(FromLocation, ToLocation, Alpha), FQuat::Slerp(FromRotation, ToRotation, Alpha));
		bBusy = true;
	}
	if (Spinner && !FMath::IsNearlyZero(SpinRate))
	{
		Spinner->AddLocalRotation(bSpinAboutX ? FRotator(0.0f, 0.0f, SpinRate * DeltaSeconds) : FRotator(0.0f, SpinRate * DeltaSeconds, 0.0f));
		bBusy = true;
	}
	if (!bBusy)
	{
		SetActorTickEnabled(false);
	}
}

void AMJThing::MoveTo(const FVector& Location, const FRotator& Rotation, float Seconds)
{
	FromLocation = GetActorLocation();
	FromRotation = GetActorQuat();
	ToLocation = Location;
	ToRotation = Rotation.Quaternion();
	MoveTime = 0.0f;
	MoveDuration = FMath::Max(Seconds, 0.01f);
	SetActorTickEnabled(true);
}

void AMJThing::SetShown(bool bShown)
{
	SetActorHiddenInGame(!bShown);
	SetActorEnableCollision(bShown && !GhostMaterial);
}

void AMJThing::AddSpinner(UStaticMesh* SpinnerMesh, const FVector& RelativeLocation)
{
	if (!SpinnerMesh)
	{
		return;
	}
	Spinner = NewObject<UStaticMeshComponent>(this, TEXT("Spinner"));
	Spinner->SetMobility(EComponentMobility::Movable);
	Spinner->SetStaticMesh(SpinnerMesh);
	Spinner->SetupAttachment(Root);
	Spinner->SetRelativeLocation(RelativeLocation);
	Spinner->SetRelativeRotation(Mesh->GetRelativeRotation());
	Spinner->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Spinner->RegisterComponent();
}

void AMJThing::SetLamp(bool bOn, const FLinearColor& Colour, const FVector& RelativeLocation, float Intensity, float Radius)
{
	if (!Lamp)
	{
		Lamp = NewObject<UPointLightComponent>(this, TEXT("Lamp"));
		Lamp->SetMobility(EComponentMobility::Movable);
		Lamp->SetupAttachment(Root);
		Lamp->SetRelativeLocation(RelativeLocation);
		Lamp->SetAttenuationRadius(Radius);
		Lamp->SetCastShadows(false);
		Lamp->RegisterComponent();
	}
	Lamp->SetLightColor(Colour);
	Lamp->SetIntensity(bOn ? Intensity : 0.0f);
	Lamp->SetVisibility(bOn);
}

void AMJThing::MakeGhost(const FLinearColor& Colour)
{
	UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Site/Fx/M_Ghost.M_Ghost"));
	if (!Base)
	{
		UE_LOG(LogMJ, Error, TEXT("Ghost material not found"));
		return;
	}
	GhostMaterial = UMaterialInstanceDynamic::Create(Base, this);
	for (UStaticMeshComponent* Part : { Mesh.Get(), Spinner.Get() })
	{
		if (!Part) { continue; }
		for (int32 i = 0; i < Part->GetNumMaterials(); ++i) { Part->SetMaterial(i, GhostMaterial); }
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetCastShadow(false);
	}
	SetGhostColour(Colour, 0.5f);
}

void AMJThing::SetGhostColour(const FLinearColor& Colour, float Opacity)
{
	if (GhostMaterial)
	{
		GhostMaterial->SetVectorParameterValue(TEXT("Colour"), Colour);
		GhostMaterial->SetScalarParameterValue(TEXT("Opacity"), Opacity);
	}
}

float AMJThing::Footprint() const
{
	FVector Origin, Extent;
	GetActorBounds(false, Origin, Extent, false);
	return FMath::Max(Extent.X, Extent.Y);
}

// ---------------------------------------------------------------------------------------------
// Truck: a work vehicle with weight. It turns on a real radius; taken too fast, a turn becomes a slide that can be
// held and steered. It leaves the ground over a crest and comes down on its springs. Fuel in the tank makes it
// slower to start, to stop and to turn, and makes it swing. Still our own simple motion, not a physics vehicle.

AMJTruck::AMJTruck()
{
	PrimaryActorTick.bCanEverTick = true;
	Body = CreateDefaultSubobject<UBoxComponent>(TEXT("Body"));
	Body->SetBoxExtent(FVector(255.0f, 118.0f, 85.0f));
	Body->SetCollisionProfileName(TEXT("BlockAll"));
	RootComponent = Body;

	Mesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Mesh"));
	Mesh->SetupAttachment(Body);
	Mesh->SetRelativeLocation(FVector(0.0f, 0.0f, -130.0f)); // box centre rides 1.3 m above the wheels' contact
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(Body);
	// The driver's eyes, in the seat on the door side (Outils/Blender/assets_vehicles.py, cab_interior, DRIVER_Y):
	// the dashboard and the wheel in front, the windscreen above them.
	Camera->SetRelativeLocation(FVector(138.0f, -50.0f, 50.0f));
	Camera->bUsePawnControlRotation = false;

	// Outside cameras, clear of the body: on the nose above the bumper, and at the top of the tailgate looking back.
	NoseCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("NoseCamera"));
	NoseCamera->SetupAttachment(Body);
	NoseCamera->SetRelativeLocation(FVector(282.0f, 0.0f, -22.0f));
	NoseCamera->bUsePawnControlRotation = false;
	NoseCamera->bAutoActivate = false;
	RearCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("RearCamera"));
	RearCamera->SetupAttachment(Body);
	RearCamera->SetRelativeLocation(FVector(-286.0f, 0.0f, 12.0f)); // behind the tailgate: the tank and its valve cabinet stay out of view
	RearCamera->SetRelativeRotation(FRotator(0.0f, 180.0f, 0.0f));
	RearCamera->bUsePawnControlRotation = false;
	RearCamera->bAutoActivate = false;

	Headlights = CreateDefaultSubobject<USpotLightComponent>(TEXT("Headlights"));
	Headlights->SetupAttachment(Body);
	Headlights->SetRelativeLocation(FVector(280.0f, 0.0f, -8.0f));
	Headlights->SetRelativeRotation(FRotator(-7.0f, 0.0f, 0.0f));
	Headlights->SetIntensityUnits(ELightUnits::Candelas);
	Headlights->SetIntensity(5200.0f);
	Headlights->SetLightColor(FLinearColor(1.0f, 0.93f, 0.8f));
	Headlights->SetOuterConeAngle(42.0f);
	Headlights->SetInnerConeAngle(20.0f);
	Headlights->SetAttenuationRadius(7000.0f);
	Headlights->SetCastShadows(false);
	// Not in the translucency lighting volume (brief 3.2, point 6): that grid is coarse, and lights a metre ahead of the
	// windscreen filled its cells, so the whole glass glowed white at night and bands slid over it as the truck rolled.
	Headlights->SetAffectTranslucentLighting(false);
	Headlights->SetVisibility(false);

	// Section 40a(2): four lights at the front (this one and three more), two on the sides, one at the rear; they come on together.
	// The front beams are a little weaker and aimed lower, at the ground, so they do not dazzle at night.
	Headlights->SetIntensity(3000.0f);
	Headlights->SetRelativeRotation(FRotator(-16.0f, -9.0f, 0.0f));
	{
		struct FLightSpec { FVector At; FRotator Aim; float Candela; float Outer; float Radius; FLinearColor Colour; };
		const FLightSpec Specs[] = {
			{ FVector(262.0f,  45.0f, 30.0f), FRotator(-13.0f,  3.0f, 0.0f), 3000.0f, 42.0f, 7000.0f, FLinearColor(1.0f, 0.93f, 0.8f) },
			{ FVector(262.0f, -45.0f, 30.0f), FRotator(-13.0f, -3.0f, 0.0f), 3000.0f, 42.0f, 7000.0f, FLinearColor(1.0f, 0.93f, 0.8f) },
			{ FVector(262.0f,  80.0f, 30.0f), FRotator(-16.0f,  9.0f, 0.0f), 2400.0f, 50.0f, 5000.0f, FLinearColor(1.0f, 0.93f, 0.8f) },
			{ FVector(60.0f,  122.0f, 60.0f), FRotator(-28.0f, 90.0f, 0.0f), 1100.0f, 62.0f, 1800.0f, FLinearColor(1.0f, 0.88f, 0.7f) },
			{ FVector(60.0f, -122.0f, 60.0f), FRotator(-28.0f, -90.0f, 0.0f), 1100.0f, 62.0f, 1800.0f, FLinearColor(1.0f, 0.88f, 0.7f) },
			{ FVector(-284.0f, 0.0f, 40.0f), FRotator(-22.0f, 180.0f, 0.0f), 1000.0f, 60.0f, 2200.0f, FLinearColor(1.0f, 0.35f, 0.25f) },
		};
		int32 n = 0;
		for (const FLightSpec& S : Specs)
		{
			USpotLightComponent* L = CreateDefaultSubobject<USpotLightComponent>(*FString::Printf(TEXT("ExtraLight%d"), n++));
			L->SetupAttachment(Body);
			L->SetRelativeLocationAndRotation(S.At, S.Aim);
			L->SetIntensityUnits(ELightUnits::Candelas);
			L->SetIntensity(S.Candela);
			L->SetLightColor(S.Colour);
			L->SetOuterConeAngle(S.Outer);
			L->SetInnerConeAngle(S.Outer * 0.5f);
			L->SetAttenuationRadius(S.Radius);
			L->SetCastShadows(false);
			L->SetAffectTranslucentLighting(false);
			L->SetVisibility(false);
			ExtraLights.Add(L);
		}
	}

	CabLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("CabLight"));
	CabLight->SetupAttachment(Body);
	CabLight->SetRelativeLocation(FVector(150.0f, 0.0f, 70.0f)); // under the roof lining, between the seats
	CabLight->SetIntensityUnits(ELightUnits::Candelas);
	CabLight->SetIntensity(13.0f); // P1.11: was 7 cd; the dark-metal roof lining reflects little, see the agency notes
	CabLight->SetLightColor(FLinearColor(1.0f, 0.9f, 0.78f));
	CabLight->SetAttenuationRadius(260.0f);
	CabLight->SetCastShadows(false);
	CabLight->SetVisibility(false);

	for (int32 i = 0; i < 20; ++i)
	{
		UStaticMeshComponent* Piece = CreateDefaultSubobject<UStaticMeshComponent>(*FString::Printf(TEXT("Hose%d"), i));
		Piece->SetupAttachment(Body);
		Piece->SetUsingAbsoluteLocation(true);
		Piece->SetUsingAbsoluteRotation(true);
		Piece->SetUsingAbsoluteScale(true);
		Piece->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Piece->SetHiddenInGame(true);
		Hose.Add(Piece);
	}

	// The wipers ride on the body's mesh (its springs and lean); TickGlass lays them on the windscreen.
	for (int32 i = 0; i < 2; ++i)
	{
		UStaticMeshComponent* Arm = CreateDefaultSubobject<UStaticMeshComponent>(*FString::Printf(TEXT("Wiper%d"), i));
		Arm->SetupAttachment(Mesh);
		Arm->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Arm->SetCastShadow(false);
		Wipers.Add(Arm);
	}
}

void AMJTruck::SetState(EMJTruckState Next)
{
	if (Next == TruckState)
	{
		return;
	}
	UE_LOG(LogMJ, Log, TEXT("Truck: %d -> %d"), (int32)TruckState, (int32)Next);
	TruckState = Next;
	CabLight->SetVisibility(MotorOn() || bLightsOn);
	if (!MotorOn())
	{
		SetView(EMJTruckView::Cab);
		Throttle = 0.0f;
		Steer = 0.0f;
		bBrake = true;
		bBoost = false;
	}
	UMJAudio* Audio = UMJAudio::Get(this);
	if (Audio)
	{
		if (MotorOn())
		{
			Audio->Play(TEXT("A_Truck_Start"), 0.8f);
			Audio->StartLoop(TEXT("A_Truck_Loop"), EMJBus::Sfx, 0.5f);
		}
		else
		{
			// Left rolling with nobody at the wheel: the motor winds down with the truck, it stops when the truck does.
			if (FMath::Abs(Speed) < 150.0f) { Audio->StopLoop(TEXT("A_Truck_Loop")); }
		}
	}
}

void AMJTruck::SetLights(bool bOn)
{
	// Section 40a(2): all together, front, sides and rear, and the cab stays lit: from outside, the truck can be seen.
	bLightsOn = bOn;
	if (Headlights->IsVisible() != bOn) { Headlights->SetVisibility(bOn); }
	for (USpotLightComponent* L : ExtraLights) { if (L && L->IsVisible() != bOn) { L->SetVisibility(bOn); } }
	const bool bCab = bOn || MotorOn();
	if (CabLight->IsVisible() != bCab) { CabLight->SetVisibility(bCab); }
}

float AMJTruck::TopSpeed() const
{
	// About 45 km/h, 60 on the boost, a little less with a full tank; a crawl on a flat battery; the old 30 when the game drives.
	if (bLimp) { return 170.0f; }
	if (TruckState == EMJTruckState::Autopilot) { return 840.0f; }
	// 60 km/h on a full ramp, eased in with BoostBlend. A full tank still trims a little off the top.
	const float Cap = FMath::Lerp(CruiseSpeed, 1667.0f, BoostBlend);
	return Cap * (1.0f - 0.08f * FMath::Clamp(FuelLoad, 0.0f, 1.0f));
}

// ---------------------------------------------------------------------------------------------
// GarfTruck concept 3 (brief 3.3, section 28). Every number is from Docs/Art/Import/GarfTruck/parts.json (cm, Unreal
// axes, origin on the ground under the vehicle's centre: the frame of the Mesh component), or measured on the shell
// in the editor (the cab). The Mesh rides 130 cm under the Body box's centre, so Body-relative Z = ground Z - 130.
namespace MJGarf
{
	const TCHAR* const Path = TEXT("/Game/Site/Meshes/");
	// Wheels: 0-2 left (-Y) front, middle, rear; 3-5 right. The front and rear axles steer, the rear the other way.
	const float AxleX[3] = { 178.3f, -95.5f, -211.0f };
	constexpr float WheelY = 103.5f, WheelZ = 57.0f, WheelRadius = 57.0f;
	const float SteerDeg[3] = { 28.0f, 0.0f, -16.0f };
	// The springs' travel shown on the arms: up into the arch, down when the wheel hangs in the air.
	constexpr float TravelUp = 18.0f, TravelDown = 20.0f, DroopInAir = 14.0f;
	// Arms swing about X from the chassis side; the wheel sits 53.5 cm out from the pivot.
	constexpr float ArmY = 50.0f, ArmZ = 60.0f, ArmReach = WheelY - ArmY;
	// Shocks: top mount fixed on the chassis, the lower mount rides on the arm 6 cm out and 6 cm up from its pivot.
	constexpr float ShockX = 16.0f, ShockTopY = 60.0f, ShockTopZ = 116.0f, ShockLength = 50.0f;
	const FVector2D ShockOnArm(6.0f, 6.0f);
	// Doors: hinge at the front of the opening, open 75 degrees outward.
	const FVector Hinge(180.5f, 90.5f, 158.5f);
	constexpr float DoorOpenDeg = 75.0f, DoorTime = 0.35f;
	// Cab fittings (Outils/Blender/assets_garftruck.py): the wheel's hub, its column leaning 32 degrees up toward the driver.
	const FVector SteerHub(131.0f, -50.0f, 199.5f);
	constexpr float SteerPitch = -32.0f, SteerLockDeg = 200.0f;
	// Winch: drum on the bumper, chain and hook hanging from the fairlead, swinging like a pendulum (Mars).
	const FVector Drum(265.5f, 0.0f, 133.5f), Fairlead(285.0f, 0.0f, 121.5f);
	constexpr float ChainLength = 48.7f, ChainDamp = 1.1f, ChainMax = 1.0f;
	// Wipers: pivots at the foot of each pane, the blade along the pivot's Z, laid on the glass (pitch 29.2), swung
	// about the glass normal. Parked out toward the pillar, one stroke of 95 degrees in toward the middle bar.
	const FVector WiperPivot(233.5f, 35.0f, 203.0f);
	// Aim volume over the two panes. Their corners are in TickGlass: X 171..218, Y -87..87, Z 206..245 (mesh cm).
	// Full size; the box component takes half. (233.5, 0, 150) at 20 x 90 x 40 sits in front of and below that glass.
	const FVector GlassAimCentre(194.5f, 0.0f, 225.5f);
	const FVector GlassAimSize(90.0f, 200.0f, 80.0f);
	constexpr float WiperPitch = 29.2f, WiperParkDeg = 70.0f;
	// Cameras and lights, Body-relative. The eye sits as high over the new floor (147.5) as it did over the old one.
	const FVector CabEye(93.0f, -50.0f, 102.0f), NoseEye(-340.0f, 0.0f, 330.0f), RearEye(-292.0f, 0.0f, 30.0f);
	const FVector HeadlightsAt(262.0f, -80.0f, 30.0f), CabLightAt(110.0f, 0.0f, 125.0f);
	// The hose coupling on the driver's side of the tank (HOSE_OUT_L).
	const FVector HoseOut(-16.5f, -103.0f, 184.0f - 130.0f);
	// Collision box: the old one, made as long and as wide as the new body (its height is unchanged).
	const FVector BoxExtent(280.0f, 120.0f, 85.0f);
}

// The drive, tuned together (brief 3.35, P2): mass, centre of gravity, springs and torque. One place.
// Autopilot (lift-off) keeps AutoAccel / AutoBrake and does not spin, climb or bounce.
namespace MJTruckFeel
{
	// Relative to the old empty truck (1). Half again as heavy, and the tank still adds the old 0.7. Full is 2.2.
	constexpr float MassEmpty = 1.50f, MassPerFuel = 0.70f;

	// What the motor asks for, cm/s², before the mass. Grip is still under that at a standstill, so the tyres spin,
	// then the sand hooks. Empty: about 2 s to 20 km/h and 5 s to cruise. A full tank falls off the grip and is slower.
	constexpr float TorqueRest = 480.0f, TorqueBoost = 1280.0f, PullRest = 1.40f, PullTop = 0.50f;
	constexpr float GripLoose = 230.0f, GripHook = 320.0f, GripHookSpeed = 450.0f, GripBoost = 1.35f;
	constexpr float SpinShow = 0.55f, SpinSlip = 1.9f; // extra cm/s of wheel spin per cm/s² the motor is over the sand

	// Player brakes. BrakeMass is the mass exponent: empty stops from cruise in ~2.4 s, a full tank in ~2.6 s.
	constexpr float Brake = 620.0f, BrakeMass = 0.43f, Coast = 85.0f;
	constexpr float AutoAccel = 260.0f, AutoBrake = 820.0f;
	// Lateral, cm/s², on the old empty mass. A full-lock cruise turn asks ~870; this stays above that. The handbrake keeps 0.4 of it.
	constexpr float SideHold = 1400.0f;
	// FInterpTo rates. Autopilot keeps the old one. Driven is most of the way to the lock inside a quarter second.
	constexpr float SteerAuto = 3.5f, SteerDriven = 14.0f;

	// Fuel sway only, then a higher centre of gravity. The hard clamps are the "it never rolls over".
	constexpr float Cog = 1.65f, FuelSway = 0.35f;
	constexpr float LeanDiv = 120.0f, LeanSlipDiv = 200.0f, LeanMax = 6.0f, LeanHard = 7.0f;
	constexpr float SquatDiv = 105.0f, SquatUp = 4.0f, SquatDown = -4.8f, SquatHard = 6.0f;
	constexpr float SpringHz = 1.15f, DampEmpty = 0.60f, DampFull = 0.40f;
	constexpr float TravelPerDeg = 1.15f; // cm of wheel travel for each degree of squat or lean

	// A lip this tall (cm), a step ahead, is climbed. Taller is a stop. The box bottom sits about 45 cm up.
	constexpr float LipAhead = 270.0f, ClimbMin = 10.0f, ClimbMax = 115.0f, Scrape = 0.07f;
	constexpr float RideClear = 92.0f;     // actor Z above the lip: the box (bottom at actor Z - 85) clears
	constexpr float BounceBack = 0.35f, ReboundMax = 280.0f, BounceHop = 220.0f, HopClear = 20.0f;
	constexpr float HitShake = 700.0f, HitNick = 450.0f, RockNick = 4.0f;

	// Forward motor, deeper than before. Reverse keeps its own pitch (P1.2). Gravel follows the speed.
	constexpr float PitchFloor = 0.32f, PitchRev = 0.22f, PitchLoad = 0.10f, PitchAir = 0.10f, PitchBoost = 0.10f;
	constexpr float VolBase = 0.48f, VolRev = 0.28f, VolLoad = 0.28f, VolBoost = 0.40f;
	constexpr float GravelVol = 0.55f, GravelPitch = 0.85f, RoadVol = 0.22f;

	// Rack of bottles, mesh space (cm): origin on the ground under the truck. Driver's side is -Y.
	// X 80 is aft of the door (the hinge is at 180). Y -260 is about 1.6 m outside the wheel line.
	const FVector O2RackLocal(80.0f, -260.0f, 2.0f);
}

float AMJTruck::Mass() const
{
	return MJTruckFeel::MassEmpty + MJTruckFeel::MassPerFuel * FMath::Clamp(FuelLoad, 0.0f, 1.0f);
}

FVector AMJTruck::DriverEye() const
{
	return bGarf ? MJGarf::CabEye : FVector(138.0f, -50.0f, 50.0f);
}

FVector AMJTruck::WheelAt(int32 Index) const
{
	// Outils/Blender/assets_vehicles.py: axles AX at 1.75, -0.45 and -1.75 m, half-width WY 0.98 m; the GarfTruck's in MJGarf.
	static const float Axles[] = { 175.0f, -45.0f, -175.0f };
	const FRotator Flat(0.0f, GetActorRotation().Yaw, 0.0f);
	const float X = bGarf ? MJGarf::AxleX[Index % 3] : Axles[Index % 3];
	const float Y = bGarf ? MJGarf::WheelY : 98.0f;
	return GetActorLocation() + Flat.RotateVector(FVector(X, Index < 3 ? -Y : Y, 0.0f));
}

FVector AMJTruck::HoseOutlet() const
{
	// Outils/Blender/assets_vehicles.py, HOSE_OUT (-2.68, 0.25, 1.62) m on the mesh: Unreal's Y is Blender's -Y, the mesh rides 1.3 m under the box.
	return GetActorTransform().TransformPosition(bGarf ? MJGarf::HoseOut : FVector(-268.0f, -25.0f, 32.0f));
}

void AMJTruck::BuildParts()
{
	bPartsTried = true;
	const UStaticMesh* BodyMesh = Mesh->GetStaticMesh();
	if (!BodyMesh || !BodyMesh->GetName().Contains(TEXT("GarfTruck")))
	{
		return; // the old SM_Truck: everything is in its one mesh
	}
	using namespace MJGarf;
	auto LoadPart = [](const TCHAR* Name) { return LoadObject<UStaticMesh>(nullptr, *(FString(Path) + Name + TEXT(".") + Name)); };
	auto Part = [this](const TCHAR* Name, UStaticMesh* PartMesh, const FVector& At, bool bShadow) -> UStaticMeshComponent*
	{
		UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this, Name);
		C->SetMobility(EComponentMobility::Movable);
		C->SetStaticMesh(PartMesh);
		C->SetupAttachment(Mesh);
		C->SetRelativeLocation(At);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetCastShadow(bShadow);
		C->RegisterComponent();
		return C;
	};
	UStaticMesh* WheelMesh = LoadPart(TEXT("SM_GarfTruck_Wheel"));
	UStaticMesh* ArmMesh[2] = { LoadPart(TEXT("SM_GarfTruck_Arm_L")), LoadPart(TEXT("SM_GarfTruck_Arm_R")) };
	UStaticMesh* ShockMesh[2] = { LoadPart(TEXT("SM_GarfTruck_Shock_L")), LoadPart(TEXT("SM_GarfTruck_Shock_R")) };
	UStaticMesh* DoorMesh[2] = { LoadPart(TEXT("SM_GarfTruck_Door_L")), LoadPart(TEXT("SM_GarfTruck_Door_R")) };
	if (!WheelMesh || !ArmMesh[0] || !ArmMesh[1] || !ShockMesh[0] || !ShockMesh[1] || !DoorMesh[0] || !DoorMesh[1])
	{
		UE_LOG(LogMJ, Error, TEXT("GarfTruck: a part mesh is missing under %s"), Path);
		return;
	}
	for (int32 i = 0; i < 6; ++i)
	{
		const int32 Side = i < 3 ? 0 : 1;
		const float S = Side == 0 ? -1.0f : 1.0f;
		const float X = AxleX[i % 3];
		Wheels.Add(Part(*FString::Printf(TEXT("GarfWheel%d"), i), WheelMesh, FVector(X, S * WheelY, WheelZ), true));
		Arms.Add(Part(*FString::Printf(TEXT("GarfArm%d"), i), ArmMesh[Side], FVector(X, S * ArmY, ArmZ), true));
		Shocks.Add(Part(*FString::Printf(TEXT("GarfShock%d"), i), ShockMesh[Side], FVector(X + ShockX, S * ShockTopY, ShockTopZ), true));
	}
	for (int32 Side = 0; Side < 2; ++Side)
	{
		Doors.Add(Part(*FString::Printf(TEXT("GarfDoor%d"), Side), DoorMesh[Side], FVector(Hinge.X, (Side == 0 ? -1.0f : 1.0f) * Hinge.Y, Hinge.Z), true));
	}
	Glass = Part(TEXT("GarfGlass"), LoadPart(TEXT("SM_GarfTruck_Glass")), FVector::ZeroVector, false);
	// The body box covers the panes (mesh Z 206 is body Z 76; the box runs to body Z 85, and out to mesh X 280).
	// A look-trace hits the hull. GlassUse is query-only on Visibility, so a second trace that ignores Body can find the glass.
	GlassUse = NewObject<UBoxComponent>(this, TEXT("GlassUse"));
	GlassUse->SetMobility(EComponentMobility::Movable);
	GlassUse->SetupAttachment(Mesh);
	GlassUse->SetRelativeLocation(GlassAimCentre);
	GlassUse->SetBoxExtent(GlassAimSize * 0.5f);
	GlassUse->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	GlassUse->SetCollisionResponseToAllChannels(ECR_Ignore);
	GlassUse->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
	GlassUse->SetGenerateOverlapEvents(false);
	GlassUse->RegisterComponent();
	Cab = Part(TEXT("GarfCab"), LoadPart(TEXT("SM_GarfTruck_Cab")), FVector::ZeroVector, true);
	SteerWheel = Part(TEXT("GarfSteer"), LoadPart(TEXT("SM_GarfTruck_Steer")), SteerHub, true);
	SteerWheel->SetRelativeRotation(FRotator(SteerPitch, 0.0f, 0.0f).Quaternion() * FQuat(FVector::ForwardVector, PI)); // section 40a(9): turned 180 degrees about its own axis
	WinchDrum = Part(TEXT("GarfDrum"), LoadPart(TEXT("SM_GarfTruck_Winch_Drum")), Drum, true);
	WinchChain = Part(TEXT("GarfChain"), LoadPart(TEXT("SM_GarfTruck_Winch_Chain")), Fairlead, true);
	if (UStaticMesh* Blade = LoadPart(TEXT("SM_GarfTruck_Wiper")))
	{
		for (UStaticMeshComponent* Arm : Wipers) { Arm->SetStaticMesh(Blade); }
	}

	Body->SetBoxExtent(BoxExtent);
	Camera->SetRelativeLocation(CabEye);
	NoseCamera->SetRelativeLocation(NoseEye);
	RearCamera->SetRelativeLocation(RearEye);
	Headlights->SetRelativeLocation(HeadlightsAt);
	CabLight->SetRelativeLocation(CabLightAt);
	bGarf = true;
	UE_LOG(LogMJ, Log, TEXT("GarfTruck: parts built (6 wheels, arms, shocks, 2 doors, glass, cab, steering wheel, winch, glass aim)"));

	// Four bottles in the rack, parented on the truck mesh so they ride through a drive and a jump. No collision.
	if (UWorld* World = GetWorld())
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		if (AActor* Rack = World->SpawnActor<AActor>(AActor::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, Params))
		{
			USceneComponent* Anchor = NewObject<USceneComponent>(Rack, TEXT("O2Rack"));
			Anchor->SetMobility(EComponentMobility::Movable);
			Rack->SetRootComponent(Anchor);
			Anchor->RegisterComponent();
			// O2RackLocal is mesh space. The shell (Mesh) pitches and jumps; the actor root is the box, 130 cm up.
			// Fixed in the world (0.69 fix): placed once at the truck's rack spot, never attached, so it stays put when the truck drives off.
			const FVector RackWorld = Mesh->GetComponentTransform().TransformPosition(MJTruckFeel::O2RackLocal);
			Rack->SetActorLocationAndRotation(RackWorld, FRotator(0.0f, Mesh->GetComponentRotation().Yaw, 0.0f));
			Rack->Tags.Add(TEXT("O2Rack"));
			UStaticMesh* RackMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Site/Meshes/SM_O2Rack.SM_O2Rack"), nullptr, LOAD_NoWarn);
			UStaticMesh* TankMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Site/Meshes/SM_O2Tank.SM_O2Tank"), nullptr, LOAD_NoWarn);
			auto AddMesh = [Rack, Anchor](const TCHAR* Name, UStaticMesh* Shape, const FVector& Local)
			{
				UStaticMeshComponent* Piece = NewObject<UStaticMeshComponent>(Rack, Name);
				Piece->SetMobility(EComponentMobility::Movable);
				Piece->SetStaticMesh(Shape);
				Piece->SetupAttachment(Anchor);
				Piece->SetRelativeLocation(Local);
				Piece->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				Piece->RegisterComponent();
				return Piece;
			};
			AddMesh(TEXT("O2RackMesh"), RackMesh, FVector::ZeroVector);
			// Four pencil bottles in the rack's bays. The rack pivot is its bottom centre; the cradles sit about 18 cm up.
			const FVector Bays[4] = {
				FVector(-14.0f, -16.0f, 18.0f), FVector(14.0f, -16.0f, 18.0f),
				FVector(-14.0f, 16.0f, 18.0f), FVector(14.0f, 16.0f, 18.0f)
			};
			for (int32 i = 0; i < 4; ++i)
			{
				AddMesh(*FString::Printf(TEXT("O2Tank%d"), i), TankMesh, Bays[i]);
			}
			Rack->SetActorEnableCollision(false);
			UE_LOG(LogMJ, Log, TEXT("O2 rack fixed in the world, placed from truck mesh local cm %s (world %s, tag O2Rack, no collision, rack %s, tanks %s)"),
				*MJTruckFeel::O2RackLocal.ToCompactString(), *Rack->GetActorLocation().ToCompactString(),
				RackMesh ? TEXT("SM_O2Rack") : TEXT("MISSING"), TankMesh ? TEXT("SM_O2Tank x4") : TEXT("MISSING"));
		}
	}
}

void AMJTruck::ShowPane(bool bIn)
{
	if (Glass) { Glass->SetVisibility(bIn); }
	for (UStaticMeshComponent* Arm : Wipers)
	{
		if (Arm) { Arm->SetVisibility(bIn); }
	}
	// Dust cards sit on the panes (TickGlass). Portholes and the door glass stay: they are not this pane.
	TArray<UStaticMeshComponent*> DustCards;
	GetComponents(DustCards);
	for (UStaticMeshComponent* Card : DustCards)
	{
		if (Card && Card->ComponentHasTag(TEXT("MJDustPane"))) { Card->SetVisibility(bIn); }
	}
}

void AMJTruck::OpenDoor(int32 Side, float OpenSeconds)
{
	const int32 S = FMath::Clamp(Side, 0, 1);
	DoorHold[S] = FMath::Max(DoorHold[S], OpenSeconds);
}

int32 AMJTruck::DoorSide(const FVector& At) const
{
	return FVector::DotProduct(At - GetActorLocation(), GetActorRightVector()) > 0.0f ? 1 : 0;
}

void AMJTruck::TickParts(float Dt, float AccelNow, float Sideways)
{
	using namespace MJGarf;
	// Rolling: the tyres turn by the distance covered. At a launch the motor asks for more than the sand holds,
	// and that surplus is extra spin (it fades once the truck is rolling). In the air they keep turning as they were.
	float Extra = 0.0f;
	if (bGrounded && TruckState != EMJTruckState::Autopilot && Throttle > 0.05f && !bBrake && Speed > -30.0f)
	{
		const float Cap = FMath::Max(TopSpeed(), 1.0f);
		const float Pull = FMath::Lerp(MJTruckFeel::PullRest, MJTruckFeel::PullTop, FMath::Clamp(FMath::Abs(Speed) / Cap, 0.0f, 1.0f));
		const float Asked = FMath::Lerp(MJTruckFeel::TorqueRest * Pull, MJTruckFeel::TorqueBoost, BoostBlend) / Mass();
		const float GripNow = FMath::Lerp(MJTruckFeel::GripLoose, MJTruckFeel::GripHook, FMath::Clamp(FMath::Abs(Speed) / MJTruckFeel::GripHookSpeed, 0.0f, 1.0f))
			* FMath::Lerp(1.0f, MJTruckFeel::GripBoost, BoostBlend);
		const float Show = FMath::Clamp(1.0f - FMath::Abs(Speed) / (MJTruckFeel::GripHookSpeed * 1.6f), 0.0f, 1.0f);
		Extra = MJTruckFeel::SpinShow * MJTruckFeel::SpinSlip * FMath::Max(0.0f, Asked - GripNow) * Show;
	}
	WheelSpin = FMath::Fmod(WheelSpin + (Speed + Extra) * Dt / WheelRadius, 2.0f * PI);

	// Each wheel looks for the ground under it (the sand it stands in counts), within its springs' travel.
	const FTransform MeshFrame = Mesh->GetComponentTransform();
	for (int32 i = 0; i < Wheels.Num(); ++i)
	{
		const float S = i < 3 ? -1.0f : 1.0f;
		const FVector Rest(AxleX[i % 3], S * WheelY, WheelZ);
		float Target = -DroopInAir;
		if (bGrounded)
		{
			bool bHit = false;
			const FVector World = MeshFrame.TransformPosition(Rest);
			const float Ground = GroundHeight(World, bHit) - WheelSink[i];
			if (bHit)
			{
				const FVector Local = MeshFrame.InverseTransformPosition(FVector(World.X, World.Y, Ground + WheelRadius));
				Target = Local.Z - WheelZ;
			}
			// Nose up (positive squat): the front hangs, the rear is driven up into the arch. A right turn (positive lean) loads the left side.
			if ((i % 3) == 0) { Target -= Squat * MJTruckFeel::TravelPerDeg; }
			if ((i % 3) == 2) { Target += Squat * MJTruckFeel::TravelPerDeg; }
			Target += (i < 3 ? Lean : -Lean) * MJTruckFeel::TravelPerDeg;
		}
		WheelTravel[i] = FMath::FInterpTo(WheelTravel[i], FMath::Clamp(Target, -TravelDown, TravelUp), Dt, bGrounded ? 25.0f : 6.0f);
		const float Travel = WheelTravel[i];

		// The wheel: steered on the front and rear axles, its own spin; the right-hand ones are the same mesh turned round.
		const float Yaw = SteerDeg[i % 3] * SteerNow + (S > 0.0f ? 180.0f : 0.0f);
		const float Spin = S > 0.0f ? -WheelSpin : WheelSpin;
		Wheels[i]->SetRelativeLocationAndRotation(Rest + FVector(0.0f, 0.0f, Travel),
			FQuat(FVector::UpVector, FMath::DegreesToRadians(Yaw)) * FQuat(FVector::RightVector, Spin));

		// The arm follows the wheel up and down; the shock is aimed from its top mount at the arm's tab.
		const float Swing = FMath::Asin(FMath::Clamp(Travel / ArmReach, -0.9f, 0.9f));
		const FQuat ArmTurn(FVector::ForwardVector, S < 0.0f ? -Swing : Swing);
		Arms[i]->SetRelativeRotation(ArmTurn);
		const FVector ArmPivot(AxleX[i % 3], S * ArmY, ArmZ);
		const FVector Tab = ArmPivot + ArmTurn.RotateVector(FVector(ShockX, S * ShockOnArm.X, ShockOnArm.Y));
		const FVector Top(AxleX[i % 3] + ShockX, S * ShockTopY, ShockTopZ);
		const FVector Along = Top - Tab;
		Shocks[i]->SetRelativeRotation(FRotationMatrix::MakeFromZ(Along.GetSafeNormal()).Rotator());
		Shocks[i]->SetRelativeScale3D(FVector(1.0f, 1.0f, FMath::Clamp((float)Along.Size() / ShockLength, 0.6f, 1.4f)));
	}

	// The steering wheel turns with the front wheels (clockwise, seen by the driver, to go right).
	if (SteerWheel)
	{
		SteerWheel->SetRelativeRotation(FRotator(SteerPitch, 0.0f, 0.0f).Quaternion() * FQuat(FVector::ForwardVector, FMath::DegreesToRadians(180.0f - SteerLockDeg * SteerNow)));
	}

	// The doors: open while they are held open, then they shut by themselves.
	for (int32 Side = 0; Side < Doors.Num(); ++Side)
	{
		DoorHold[Side] = FMath::Max(0.0f, DoorHold[Side] - Dt);
		DoorOpen[Side] = FMath::FInterpConstantTo(DoorOpen[Side], DoorHold[Side] > 0.0f ? 1.0f : 0.0f, Dt, 1.0f / DoorTime);
		const float Eased = FMath::InterpEaseInOut(0.0f, 1.0f, DoorOpen[Side], 2.0f);
		Doors[Side]->SetRelativeRotation(FRotator(0.0f, (Side == 0 ? 1.0f : -1.0f) * DoorOpenDeg * Eased, 0.0f));
	}

	// The winch chain: a pendulum on Mars. It swings back when the truck pulls away, out of a turn, and jumps on landings.
	if (WinchChain)
	{
		const float Omega2 = 371.0f / ChainLength;
		const FVector2D Push(-AccelNow / ChainLength, -Sideways / ChainLength);
		ChainSwingRate += (Push - ChainSwing * Omega2 - ChainSwingRate * ChainDamp) * Dt;
		ChainSwing += ChainSwingRate * Dt;
		ChainSwing.X = FMath::Clamp(ChainSwing.X, -(double)ChainMax, (double)ChainMax);
		ChainSwing.Y = FMath::Clamp(ChainSwing.Y, -(double)ChainMax, (double)ChainMax);
		// The hook hangs along -Z: toward the front is a turn about Y the negative way, toward the right one about X.
		WinchChain->SetRelativeRotation(FQuat(FVector::ForwardVector, ChainSwing.Y) * FQuat(FVector::RightVector, -ChainSwing.X));
	}
}

void AMJTruck::ShowHose(bool bShown, const FVector& To, const AActor* Port)
{
	if (!bShown)
	{
		for (UStaticMeshComponent* Piece : Hose) { if (!Piece->bHiddenInGame) { Piece->SetHiddenInGame(true); } }
		return;
	}
	if (!Hose[0]->GetStaticMesh())
	{
		UStaticMesh* Cylinder = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
		const int32 Slot = Mesh->GetMaterialIndex(TEXT("M_Rubber"));
		// The old SM_Truck has a rubber slot; the GarfTruck's body has not: the shared rubber, then.
		UMaterialInterface* Rubber = Slot != INDEX_NONE ? Mesh->GetMaterial(Slot) : LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Site/Shared/Materials/M_Rubber.M_Rubber"));
		if (!Rubber) { Rubber = Mesh->GetMaterial(0); }
		for (UStaticMeshComponent* Piece : Hose)
		{
			Piece->SetStaticMesh(Cylinder);
			Piece->SetMaterial(0, Rubber);
		}
	}
	// A hanging hose: it leaves the coupling, sags, and lies on the sand where it is long enough to reach it.
	const FVector From = HoseOutlet();
	if (!Hose[0]->bHiddenInGame && From.Equals(HoseFrom, 1.0f) && To.Equals(HoseTo, 1.0f))
	{
		return; // laid already, and neither end has moved
	}
	HoseFrom = From;
	HoseTo = To;
	const int32 N = Hose.Num();
	const float Span = FVector::Dist(From, To);
	const float Sag = FMath::Clamp(Span * 0.35f, 40.0f, 600.0f);
	FCollisionQueryParams Params(TEXT("MJHose"), true, this);
	if (Port) { Params.AddIgnoredActor(Port); }
	TArray<FVector> Points;
	for (int32 i = 0; i <= N; ++i)
	{
		const float U = (float)i / N;
		const FVector Line = FMath::Lerp(From, To, U);
		FVector P = Line;
		P.Z -= Sag * 4.0f * U * (1.0f - U);
		FHitResult Hit;
		if (i > 0 && i < N && GetWorld()->LineTraceSingleByChannel(Hit, Line + FVector(0, 0, 300.0f), Line - FVector(0, 0, 1500.0f), ECC_WorldStatic, Params))
		{
			P.Z = FMath::Max(P.Z, Hit.ImpactPoint.Z + 5.0f);
		}
		Points.Add(P);
	}
	for (int32 i = 0; i < N; ++i)
	{
		const FVector Dir = Points[i + 1] - Points[i];
		const float Length = Dir.Size() + 3.0f; // a little overlap, so the joints do not open
		UStaticMeshComponent* Piece = Hose[i];
		Piece->SetWorldLocationAndRotation((Points[i] + Points[i + 1]) * 0.5f, FRotationMatrix::MakeFromZ(Dir.GetSafeNormal()).Rotator());
		Piece->SetWorldScale3D(FVector(0.09f, 0.09f, Length / 100.0f)); // 9 cm across
		if (Piece->bHiddenInGame) { Piece->SetHiddenInGame(false); }
	}
}

float AMJTruck::GroundHeight(const FVector& At, bool& bHit) const
{
	FHitResult Hit;
	FCollisionQueryParams Params(TEXT("MJTruckGround"), true, this);
	// Far down: a truck high over a crest must still find the ground it will fall to.
	bHit = GetWorld()->LineTraceSingleByChannel(Hit, At + FVector(0, 0, 400.0f), At - FVector(0, 0, 20000.0f), ECC_WorldStatic, Params);
	return bHit ? Hit.ImpactPoint.Z : At.Z;
}

void AMJTruck::SnapToGround()
{
	bool bHit = false;
	const float Z = GroundHeight(GetActorLocation(), bHit);
	if (bHit)
	{
		FVector Location = GetActorLocation();
		Location.Z = Z + 130.0f;
		SetActorLocation(Location);
		VelZ = 0.0f;
		bGrounded = true;
		AirTime = 0.0f;
	}
}

FVector AMJTruck::ExitLocation() const
{
	// Step out beside the cab, on whichever side is free.
	for (const float Side : { -1.0f, 1.0f })
	{
		// The GarfTruck's doors are further forward (x 110-180): he steps out beside his door.
		const FVector Candidate = GetActorLocation() + GetActorRightVector() * Side * 230.0f + GetActorForwardVector() * (bGarf ? 145.0f : 60.0f);
		bool bHit = false;
		const float Z = GroundHeight(Candidate, bHit);
		FHitResult Block;
		FCollisionQueryParams Params(TEXT("MJTruckExit"), false, this);
		const FVector Stand(Candidate.X, Candidate.Y, Z + 100.0f);
		if (bHit && !GetWorld()->SweepSingleByChannel(Block, Stand, Stand + FVector(0, 0, 1), FQuat::Identity, ECC_WorldStatic, FCollisionShape::MakeCapsule(34.0f, 88.0f), Params))
		{
			return Stand;
		}
	}
	return GetActorLocation() + FVector(0, 0, 250.0f);
}

namespace
{
	UStaticMesh* LoadSiteMesh(const FString& Name)
	{
		if (Name.IsEmpty())
		{
			return nullptr;
		}
		// Same rule as AMJGameMode::FindMesh: 335/SM_Name -> /Game/Site/Meshes/335/SM_Name.SM_Name.
		FString Asset = Name;
		int32 Slash = INDEX_NONE;
		if (Name.FindLastChar(TEXT('/'), Slash))
		{
			Asset = Name.Mid(Slash + 1);
		}
		int32 Dot = INDEX_NONE;
		if (Asset.FindChar(TEXT('.'), Dot))
		{
			Asset = Asset.Left(Dot);
		}
		const FString Path = FString::Printf(TEXT("/Game/Site/Meshes/%s.%s"), *Name, *Asset);
		return LoadObject<UStaticMesh>(nullptr, *Path, nullptr, LOAD_NoWarn);
	}

	// meshFallback in Site.json: the old mesh when a 335 one did not load. Once the thing list exists.
	void ApplySiteMeshFallbacks(UWorld* World)
	{
		static TWeakObjectPtr<UWorld> DoneFor;
		if (!World || DoneFor.Get() == World)
		{
			return;
		}
		AMJGameMode* Game = World->GetAuthGameMode<AMJGameMode>();
		if (!Game || !Game->Thing(TEXT("PortableB")))
		{
			return;
		}
		const TSharedPtr<FJsonObject> Site = MJ::ReadJsonFile(MJ::DataDir() / TEXT("Site.json"));
		const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
		if (!Site.IsValid() || !Site->TryGetArrayField(TEXT("things"), List))
		{
			return;
		}
		for (const TSharedPtr<FJsonValue>& Value : *List)
		{
			if (!Value.IsValid())
			{
				continue;
			}
			const TSharedPtr<FJsonObject> Obj = Value->AsObject();
			if (!Obj.IsValid())
			{
				continue;
			}
			FString Id;
			if (!Obj->TryGetStringField(TEXT("id"), Id) || Id.IsEmpty())
			{
				continue;
			}
			FString MeshFrom, MeshName;
			const bool bFrom = Obj->TryGetStringField(TEXT("meshFrom"), MeshFrom) && !MeshFrom.IsEmpty();
			const bool bMesh = Obj->TryGetStringField(TEXT("mesh"), MeshName) && !MeshName.IsEmpty();
			if (!bFrom && !bMesh)
			{
				continue;
			}
			AMJThing* Thing = Game->Thing(FName(*Id));
			if (!Thing || !Thing->Mesh || Thing->Mesh->GetStaticMesh())
			{
				continue;
			}
			FString Fallback;
			const bool bFallback = Obj->TryGetStringField(TEXT("meshFallback"), Fallback) && !Fallback.IsEmpty();
			UStaticMesh* Old = bFallback ? LoadSiteMesh(Fallback) : nullptr;
			if (Old)
			{
				Thing->Mesh->SetStaticMesh(Old);
				UE_LOG(LogMJ, Warning, TEXT("%s: new mesh failed, using %s"), *Id, *Fallback);
			}
			else if (bFallback)
			{
				UE_LOG(LogMJ, Warning, TEXT("%s: new mesh failed, fallback %s missing"), *Id, *Fallback);
			}
			else
			{
				UE_LOG(LogMJ, Warning, TEXT("%s: new mesh failed, no fallback"), *Id);
			}
		}
		DoneFor = World;
	}
}

void AMJTruck::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	ApplySiteMeshFallbacks(GetWorld());

	const float Dt = FMath::Min(DeltaSeconds, 0.05f);
	if (!bPartsTried && Mesh->GetStaticMesh()) { BuildParts(); }
	TickGlass(Dt);
	const float M = Mass();
	// At lift-off the game drives it clear of the pad: the old steady pace, and it never slides.
	const bool bAuto = TruckState == EMJTruckState::Autopilot;
	UMJAudio* Audio = UMJAudio::Get(this);

	// Section 43a: Shift held ramps the boost up over 1.5 s, and back down when it is let go. No reserve, no cutoff.
	const bool bWantBoost = TruckState == EMJTruckState::Driven && bBoost && !bLimp && !bBrake && Throttle > 0.3f && Speed > -50.0f;
	BoostBlend = FMath::FInterpConstantTo(BoostBlend, bWantBoost ? 1.0f : 0.0f, Dt, 1.0f / 1.5f);
	bBoosting = BoostBlend > 0.02f;

	const float MaxForward = TopSpeed(), MaxReverse = FMath::Min(400.0f, MaxForward);
	// A loaded tank is slow to start and slow to stop. The motor pulls hardest from rest. The boost adds torque as it ramps.
	// The sand holds less than the motor asks, so a launch is grip, not the full torque: the wheels spin (TickParts) and the nose lifts.
	const float Pull = FMath::Lerp(MJTruckFeel::PullRest, MJTruckFeel::PullTop, FMath::Clamp(FMath::Abs(Speed) / FMath::Max(MaxForward, 1.0f), 0.0f, 1.0f));
	float Accel = bAuto ? MJTruckFeel::AutoAccel : FMath::Lerp(MJTruckFeel::TorqueRest * Pull, MJTruckFeel::TorqueBoost, BoostBlend) / M;
	if (!bAuto && bGrounded)
	{
		const float GripNow = FMath::Lerp(MJTruckFeel::GripLoose, MJTruckFeel::GripHook, FMath::Clamp(FMath::Abs(Speed) / MJTruckFeel::GripHookSpeed, 0.0f, 1.0f))
			* FMath::Lerp(1.0f, MJTruckFeel::GripBoost, BoostBlend);
		Accel = FMath::Min(Accel, GripNow);
	}
	// Brakes held with the wheel turned: less stopping, more turning (the rear comes round).
	const float Coast = MotorOn() ? MJTruckFeel::Coast : 260.0f, BrakeRate = bAuto ? MJTruckFeel::AutoBrake : MJTruckFeel::Brake / FMath::Pow(M, MJTruckFeel::BrakeMass) * (bBrake ? 1.0f - 0.5f * FMath::Abs(SteerNow) : 1.0f);
	const float Before = Speed;
	const bool bPowered = MotorOn() && !bBrake && FMath::Abs(Throttle) > 0.05f;
	if (!bGrounded)
	{
		// In the air the wheels turn in nothing: the truck keeps what it had.
		Speed -= Speed * 0.04f * Dt;
	}
	else if (bPowered)
	{
		// Pushing against the current motion brakes first.
		const float Rate = (Speed * Throttle < 0.0f) ? BrakeRate : Accel;
		Speed = FMath::Clamp(Speed + Throttle * Rate * Dt, -MaxReverse, FMath::Max(MaxForward, Speed - BrakeRate * 0.5f * Dt));
	}
	else
	{
		const float Drop = (bBrake ? BrakeRate : Coast) * Dt;
		Speed = FMath::Abs(Speed) <= Drop ? 0.0f : Speed - FMath::Sign(Speed) * Drop;
	}
	const float LoadTarget = FMath::Lerp(bPowered ? FMath::Abs(Throttle) : 0.0f, 1.0f, BoostBlend);
	MotorLoad = FMath::FInterpTo(MotorLoad, LoadTarget, Dt, FMath::Lerp(0.8f, 4.0f, BoostBlend));
	// The wheel is turned, not snapped. Lift-off keeps the slow autopilot rate; driven, most of the lock is in before a quarter second.
	SteerNow = FMath::FInterpTo(SteerNow, MotorOn() ? Steer : 0.0f, Dt, (bAuto ? MJTruckFeel::SteerAuto : MJTruckFeel::SteerDriven) / FMath::Sqrt(M));

	float YawRate = 0.0f;
	const bool bMoving = !FMath::IsNearlyZero(Speed) || !FMath::IsNearlyZero(Slip) || !bGrounded;
	if (bMoving)
	{
		// A turning circle of about 8 m at low speed. The nose turns; the weight wants to go on straight, and what
		// the tyres cannot hold becomes a slide (Slip). Held brakes let the rear go; a full tank lets go sooner.
		const bool bHandbrake = bBrake && MotorOn() && !bAuto;
		YawRate = SteerNow * FMath::Min(bAuto ? 34.0f : 40.0f, FMath::RadiansToDegrees(FMath::Abs(Speed) / 800.0f)) * FMath::Sign(Speed);
		if (bHandbrake && Speed > 300.0f) { YawRate *= 1.3f; }
		if (!bGrounded) { YawRate *= 0.25f; }
		else if (Speed > 100.0f)
		{
			// The nose comes back toward where the truck is really going: the slide can be held, and it ends by itself.
			YawRate += FMath::RadiansToDegrees(FMath::Atan2(Slip, Speed)) * (bHandbrake ? 0.25f : 0.9f);
		}
		FRotator Rotation = GetActorRotation();
		Rotation.Yaw += YawRate * Dt;
		// The same motion over the ground, seen from the new heading.
		{
			const float Turn = FMath::DegreesToRadians(YawRate * Dt);
			const float C = FMath::Cos(Turn), S = FMath::Sin(Turn);
			const float Ahead = Speed * C + Slip * S, Side = -Speed * S + Slip * C;
			Speed = Ahead;
			Slip = Side;
		}
		if (bAuto)
		{
			Slip = 0.0f;
		}
		else if (bGrounded)
		{
			// Enough to hold a full-lock cruise turn. Mass still trims it. The handbrake (0.4) is what lets the rear step out.
			const float Hold = (bHandbrake ? 0.4f : FMath::Lerp(1.0f, 0.8f, BoostBlend)) * MJTruckFeel::SideHold * MJTruckFeel::MassEmpty / M;
			const float Bite = (bHandbrake ? 0.5f : 1.2f) / FMath::Sqrt(M / MJTruckFeel::MassEmpty);
			const float Drop = (Hold + Bite * FMath::Abs(Slip)) * Dt;
			// Sliding costs speed.
			const float Scrub = FMath::Min(FMath::Abs(Speed), 0.3f * FMath::Abs(Slip) * Dt);
			Speed -= FMath::Sign(Speed) * Scrub;
			Slip = FMath::Abs(Slip) <= Drop ? 0.0f : Slip - FMath::Sign(Slip) * Drop;
		}

		FVector Location = GetActorLocation();
		const FVector Forward = FRotator(0.0f, Rotation.Yaw, 0.0f).Vector();
		const FVector Right = FRotator(0.0f, Rotation.Yaw, 0.0f).RotateVector(FVector::RightVector);
		FHitResult Hit;
		SetActorRotation(Rotation);
		const FVector Step = (Forward * Speed + Right * Slip) * Dt;
		AddActorWorldOffset(Step, true, &Hit);
		float RockHop = 0.0f;
		if (Hit.bBlockingHit && Hit.ImpactNormal.Z > 0.6f)
		{
			// The belly touched the ground (a crest, a landing): the ground is not an obstacle, the springs deal with it below.
			AddActorWorldOffset(Step * (1.0f - Hit.Time), false);
		}
		else if (Hit.bBlockingHit)
		{
			// A steep face. A lip the wheels can reach is climbed (speed kept, a scrape). Taller, it stops the truck.
			// Lift-off keeps the old soft bump: the pad must not bounce the autopilot.
			const FVector Normal = FVector(Hit.ImpactNormal.X, Hit.ImpactNormal.Y, 0.0f).GetSafeNormal();
			FVector Motion = Forward * Speed + Right * Slip;
			const float Into = Normal.IsNearlyZero() ? 0.0f : FVector::DotProduct(Motion, Normal);
			bool bUnder = false, bLip = false;
			const float UnderZ = GroundHeight(Location, bUnder);
			const float LipZ = GroundHeight(Location + Forward * MJTruckFeel::LipAhead, bLip);
			const float Rise = (bUnder && bLip) ? LipZ - UnderZ : 9999.0f;
			const bool bClimb = !bAuto && bGrounded && Speed > 80.0f && Rise >= MJTruckFeel::ClimbMin && Rise <= MJTruckFeel::ClimbMax;
			if (bClimb)
			{
				Speed *= (1.0f - MJTruckFeel::Scrape);
				FVector Rest = Step * (1.0f - Hit.Time);
				if (!Normal.IsNearlyZero() && Into < 0.0f) { Rest -= Normal * FVector::DotProduct(Rest, Normal); }
				AddActorWorldOffset(Rest, false);
				FVector Lifted = GetActorLocation();
				const float Need = LipZ + MJTruckFeel::RideClear;
				if (Lifted.Z < Need) { Lifted.Z = Need; SetActorLocation(Lifted); }
				if (BumpCooldown <= 0.0f)
				{
					BumpCooldown = 0.28f;
					Shake = FMath::Min(1.0f, Shake + 0.18f);
					if (Audio) { Audio->Play(FName(*FString::Printf(TEXT("A_Stone_Rock_%d"), FMath::RandRange(1, 5))), 0.45f, FMath::FRandRange(0.9f, 1.05f), EMJBus::Sfx); }
				}
			}
			else if (Normal.IsNearlyZero()) { Speed *= -0.12f; Slip *= 0.3f; }
			else if (Into < 0.0f)
			{
				if (bAuto)
				{
					Motion -= Normal * Into * 1.12f;
				}
				else
				{
					// Shed what was digging into the face, then a short rebound, capped, so a big rock stops the truck.
					Motion -= Normal * Into;
					if (Into < -250.0f)
					{
						Motion += Normal * FMath::Min(-Into * MJTruckFeel::BounceBack, MJTruckFeel::ReboundMax);
					}
				}
				Speed = FVector::DotProduct(Motion, Forward);
				Slip = FVector::DotProduct(Motion, Right) * 0.5f;
				if (Into < -250.0f && BumpCooldown <= 0.0f)
				{
					BumpCooldown = 0.5f;
					Shake = FMath::Min(1.0f, Shake - Into / MJTruckFeel::HitShake);
					SquatRate -= FMath::Min(-Into * 0.02f, 12.0f);
					if (!bAuto && Into < -MJTruckFeel::HitNick)
					{
						RockHop = MJTruckFeel::BounceHop;
						SquatRate -= FMath::Min(-Into * 0.03f, 16.0f);
						if (AMJGameMode* Mode = GetWorld()->GetAuthGameMode<AMJGameMode>())
						{
							if (Mode->Mission)
							{
								Mode->Mission->Facts.TruckCharge = FMath::Max(0.0f, Mode->Mission->Facts.TruckCharge - MJTruckFeel::RockNick);
								UE_LOG(LogMJ, Log, TEXT("Truck hit a face at %.0f cm/s, battery now %.0f"), -Into, Mode->Mission->Facts.TruckCharge);
							}
						}
					}
					if (Audio) { Audio->Play(FName(*FString::Printf(TEXT("A_Truck_Bump_%d"), FMath::RandRange(1, 3))), FMath::Clamp(-Into / 900.0f, 0.4f, 1.0f), 0.8f, EMJBus::Sfx); }
				}
			}
		}

		// The ground under it: height from the centre, pitch and roll from the four corners.
		Location = GetActorLocation();
		bool bC = false, bF = false, bB = false, bL = false, bR = false;
		// The wheels stand in the sand, not on the hard ground under it: each sinks by what is dug under it
		// (and rides up on a berm). Wheels 0-2 left, 3-5 right; front, middle, rear.
		float Sink[6] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
		if (const AMJGameMode* SandGame = GetWorld()->GetAuthGameMode<AMJGameMode>())
		{
			if (const UMJTracks* Sand = SandGame->Sand())
			{
				// The tyres and springs take a rut or a berm over a moment, not in one frame.
				for (int32 i = 0; i < 6; ++i) { WheelSink[i] = FMath::FInterpTo(WheelSink[i], UMJTracks::RestCm - Sand->SandAt(WheelAt(i)), Dt, 10.0f); Sink[i] = WheelSink[i]; }
			}
		}
		const float SinkAll = (Sink[0] + Sink[1] + Sink[2] + Sink[3] + Sink[4] + Sink[5]) / 6.0f;
		const float ZC = GroundHeight(Location, bC) - SinkAll;
		const float ZF = GroundHeight(Location + Forward * 200.0f, bF) - (Sink[0] + Sink[3]) * 0.5f;
		const float ZB = GroundHeight(Location - Forward * 200.0f, bB) - (Sink[2] + Sink[5]) * 0.5f;
		const float ZL = GroundHeight(Location - Right * 100.0f, bL) - (Sink[0] + Sink[1] + Sink[2]) / 3.0f;
		const float ZR = GroundHeight(Location + Right * 100.0f, bR) - (Sink[3] + Sink[4] + Sink[5]) / 3.0f;
		SandSink = SinkAll;
		if (bC && bF && bB && bL && bR)
		{
			const float Gravity = 371.0f; // Mars
			const float GroundZ = (ZC + (ZF + ZB) * 0.5f) * 0.5f + 130.0f;
			// Placed somewhere else since the last look (a save, a test): start again from here.
			if (!bGroundKnown || FMath::Abs(GroundZ - LastGroundZ) > 60.0f || Location.Z < GroundZ - 80.0f)
			{
				bGroundKnown = true;
				LastGroundZ = GroundZ;
				RiseRate = 0.0f;
				if (bGrounded || Location.Z < GroundZ) { Location.Z = GroundZ; VelZ = 0.0f; bGrounded = true; AirTime = 0.0f; }
			}
			RiseRate = FMath::FInterpTo(RiseRate, FMath::Clamp((GroundZ - LastGroundZ) / FMath::Max(Dt, 0.001f), -700.0f, 700.0f), Dt, 10.0f);
			LastGroundZ = GroundZ;

			// The truck has its own height and its own vertical speed. The ground can only push it up:
			// over a crest taken fast, the ground falls away quicker than Mars pulls, and the truck flies.
			VelZ -= Gravity * Dt;
			Location.Z += VelZ * Dt;
			if (Location.Z <= GroundZ)
			{
				const float Closing = RiseRate - VelZ;
				if (AirTime > 0.18f && Closing > 60.0f)
				{
					// Down again: the springs take it, the body dips, a knock by how hard.
					LandingHit = Closing;
					// The winch chain jumps on its hook (GarfTruck).
					ChainSwingRate += FVector2D(FMath::FRandRange(-1.0f, 1.0f), FMath::FRandRange(-1.0f, 1.0f)) * FMath::Min(Closing / 150.0f, 3.0f);
					Dip = FMath::Min(Dip + Closing * 0.03f * FMath::Sqrt(M), 16.0f);
					SquatRate -= FMath::Min(Closing * 0.05f, 14.0f) * M;
					Shake = FMath::Min(1.0f, Shake + Closing / 380.0f);
					Speed *= 1.0f - FMath::Min(0.12f, Closing / 5000.0f);
					if (Audio)
					{
						Audio->Play(FName(*FString::Printf(TEXT("A_Truck_Bump_%d"), FMath::RandRange(1, 3))), FMath::Clamp(Closing / 320.0f, 0.4f, 1.0f), FMath::FRandRange(0.8f, 0.95f) / FMath::Sqrt(M), EMJBus::Sfx);
					}
					BumpCooldown = 0.5f;
					UE_LOG(LogMJ, Verbose, TEXT("Truck landed after %.2f s in the air, %.0f cm/s"), AirTime, Closing);
				}
				// The springs: the body comes up to the ground's height quickly, not at once.
				Location.Z = FMath::Max(Location.Z, FMath::FInterpTo(Location.Z, GroundZ, Dt, 22.0f));
				if (GroundZ - Location.Z > 12.0f) { Location.Z = GroundZ - 12.0f; }
				VelZ = FMath::Min(RiseRate, 520.0f);
				bGrounded = true;
				AirTime = 0.0f;
			}
			else
			{
				// A hand's width of daylight still counts as rolling (the springs reach down).
				// Rolling, it reaches further down: its own wheels digging in drop the sand under it by a few centimetres.
				bGrounded = Location.Z - GroundZ < (bGrounded ? 12.0f : 5.0f);
				AirTime = bGrounded ? 0.0f : AirTime + Dt;
			}

			if (bGrounded)
			{
				const float TargetPitch = FMath::RadiansToDegrees(FMath::Atan2(ZF - ZB, 400.0f));
				const float TargetRoll = FMath::RadiansToDegrees(FMath::Atan2(ZL - ZR, 200.0f));
				Rotation.Pitch = FMath::FInterpTo(Rotation.Pitch, FMath::Clamp(TargetPitch, -25.0f, 25.0f), Dt, 5.0f);
				Rotation.Roll = FMath::FInterpTo(Rotation.Roll, FMath::Clamp(TargetRoll, -20.0f, 20.0f), Dt, 5.0f);
			}
			else
			{
				// In the air the nose follows the arc, slowly; a heavy tail drops first.
				const float Arc = FMath::RadiansToDegrees(FMath::Atan2(VelZ, FMath::Max(FMath::Abs(Speed), 300.0f)));
				Rotation.Pitch = FMath::FInterpTo(Rotation.Pitch, FMath::Clamp(Arc * 0.6f + 3.0f * FMath::Clamp(FuelLoad, 0.0f, 1.0f), -16.0f, 16.0f), Dt, 1.3f);
				Rotation.Roll = FMath::FInterpTo(Rotation.Roll, 0.0f, Dt, 0.8f);
			}
			SetActorLocationAndRotation(Location, Rotation);
		}
		else
		{
			// Not all the ground is found under it (an edge, a hole): it does not hang there, it keeps falling.
			const float Gravity = 371.0f; // Mars
			bGroundKnown = false;
			RiseRate = 0.0f;
			VelZ -= Gravity * Dt;
			Location.Z += VelZ * Dt;
			bGrounded = false;
			AirTime += Dt;
			if (bC && Location.Z <= ZC + 130.0f)
			{
				// The centre found the ground: it rests there.
				Location.Z = ZC + 130.0f;
				VelZ = 0.0f;
				bGrounded = true;
				AirTime = 0.0f;
			}
			SetActorLocationAndRotation(Location, Rotation);
		}
		// A hard face: leave the ground for one hop. Done after the ground solve, which would otherwise cancel it.
		if (RockHop > 0.0f)
		{
			FVector Up = GetActorLocation();
			Up.Z += MJTruckFeel::HopClear;
			VelZ = RockHop;
			bGrounded = false;
			AirTime = 0.05f;
			SetActorLocation(Up);
		}
	}
	else
	{
		bGroundKnown = false;
		RiseRate = 0.0f;
		VelZ = 0.0f;
	}

	// Once a second while someone is driving, so a play-test can be read off the log.
	if (TruckState == EMJTruckState::Driven)
	{
		const float Now = GetWorld()->GetTimeSeconds();
		if (Now >= NextFeelLog)
		{
			NextFeelLog = Now + 1.0f;
			UE_LOG(LogMJ, Log, TEXT("TruckFeel: %.1f km/h throttle %.2f steer %.2f yaw %.1f deg/s slip %.0f grounded %d fuel %.2f"),
				Speed * 0.036f, Throttle, SteerNow, YawRate, Slip, bGrounded ? 1 : 0, FuelLoad);
		}
	}

	// The body works on its springs: it leans out of a turn and squats under power or brakes. With fuel in the
	// tank it swings wider and takes longer to settle.
	const UMJUserSettings* Settings = UMJUserSettings::Get();
	const bool bMotion = !Settings || Settings->MotionAllowed();
	const float Ratio = FMath::Min(FMath::Abs(Speed) / CruiseSpeed, 1.5f);
	const float AccelNow = Dt > 0.0f ? (Speed - Before) / Dt : 0.0f;
	// The wind: the cab rocks in the gusts (more when it rolls), and the course drifts a little downwind.
	float WindLean = 0.0f;
	if (const AMJGameMode* WindGame = GetWorld()->GetAuthGameMode<AMJGameMode>())
	{
		const FMJWeatherNow& W = WindGame->WeatherNow();
		const float Push = W.Push();
		if (Push > 0.0f)
		{
			const FVector Right = GetActorRightVector();
			const float Side = FVector::DotProduct(W.WindDir(), Right); // + wind from the left, pushing right
			const float T = GetWorld()->GetTimeSeconds();
			const float Gust = 0.6f + 0.4f * FMath::Sin(T * 1.3f) * FMath::Sin(T * 0.47f + 1.0f);
			WindLean = Push * Gust * (1.6f * Side + 0.5f * FMath::Sin(T * 5.1f)) * (0.5f + 0.5f * FMath::Min(1.0f, Ratio * 2.0f));
			if (!FMath::IsNearlyZero(Speed))
			{
				AddActorWorldOffset(Right * Side * Push * Gust * 35.0f * Dt, true);
			}
		}
	}
	{
		// Sway is the fuel only, times a higher centre of gravity. (M - 1) would count the new empty mass as a half tank.
		const float Sway = MJTruckFeel::Cog * (1.0f + MJTruckFeel::FuelSway * FMath::Clamp(FuelLoad, 0.0f, 1.0f));
		const float Sideways = bGrounded ? FMath::DegreesToRadians(YawRate) * Speed : 0.0f; // cm/s2 toward the inside of the turn
		const float LeanTarget = bMotion ? FMath::Clamp((Sideways / MJTruckFeel::LeanDiv + Slip / MJTruckFeel::LeanSlipDiv) * Sway, -MJTruckFeel::LeanMax, MJTruckFeel::LeanMax) + WindLean : 0.0f;
		const float SquatTarget = bMotion ? FMath::Clamp(AccelNow / MJTruckFeel::SquatDiv * Sway, MJTruckFeel::SquatDown, MJTruckFeel::SquatUp) : 0.0f;
		// Heavy, and it settles: a launch still lifts the nose and a stop still dives it. The clamps stop a roll-over.
		const float Omega = 2.0f * PI * MJTruckFeel::SpringHz / FMath::Sqrt(M);
		const float Damp = FMath::Lerp(MJTruckFeel::DampEmpty, MJTruckFeel::DampFull, FMath::Clamp(FuelLoad, 0.0f, 1.0f));
		LeanRate += (Omega * Omega * (LeanTarget - Lean) - 2.0f * Damp * Omega * LeanRate) * Dt;
		Lean = FMath::Clamp(Lean + LeanRate * Dt, -MJTruckFeel::LeanHard, MJTruckFeel::LeanHard);
		SquatRate += (Omega * Omega * (SquatTarget - Squat) - 2.0f * Damp * Omega * SquatRate) * Dt;
		Squat = FMath::Clamp(Squat + SquatRate * Dt, -MJTruckFeel::SquatHard, MJTruckFeel::SquatHard);
		Dip = FMath::FInterpTo(Dip, 0.0f, Dt, 5.0f / FMath::Sqrt(M));
	}
	const float Yaw = Mesh->GetRelativeRotation().Yaw;
	Mesh->SetRelativeRotation(FRotator(Squat, Yaw, Lean));
	Mesh->SetRelativeLocation(FVector(0.0f, 0.0f, -130.0f - (bMotion ? Dip : 0.0f)));
	if (bGarf)
	{
		// The GarfTruck's wheels, arms, doors, steering wheel and winch chain follow what was just worked out.
		TickParts(Dt, AccelNow, bGrounded ? FMath::DegreesToRadians(YawRate) * Speed : 0.0f);
	}

	// The view: it opens a little with speed and with the boost, and trembles when the truck works hard.
	const float Slide = FMath::Min(1.0f, FMath::Abs(Slip) / 450.0f);
	FovKick = FMath::FInterpTo(FovKick, bMotion ? 5.0f * FMath::Square(FMath::Min(Ratio, 1.0f)) + 5.0f * BoostBlend : 0.0f, Dt, 3.0f);
	Shake = FMath::FInterpTo(Shake, bGrounded ? 0.22f * FMath::Square(Ratio) + 0.5f * Slide + 0.25f * BoostBlend : 0.0f, Dt, 4.0f);
	{
		static const FVector Seats[] = { FVector(138.0f, -50.0f, 50.0f), FVector(282.0f, 0.0f, -22.0f), FVector(-286.0f, 0.0f, 12.0f) }; // cab, nose, rear (the constructor)
		FVector Tremble = FVector::ZeroVector;
		if (bMotion && (!Settings || Settings->bCameraShake) && Shake > 0.01f)
		{
			const float T = GetWorld()->GetTimeSeconds();
			Tremble = FVector(0.0f, FMath::Sin(T * 61.0f) * FMath::Sin(T * 17.3f), FMath::Sin(T * 83.0f + 1.0f) * FMath::Sin(T * 23.1f)) * Shake * 1.4f;
		}
		static const FVector GarfSeats[] = { MJGarf::CabEye, MJGarf::NoseEye, MJGarf::RearEye };
		Jolt = Tremble;
		ViewCamera()->SetRelativeLocation((bGarf ? GarfSeats : Seats)[(int32)TruckView] + Tremble);
	}

	// The driver's look turns whichever camera is in use; the rear one faces back.
	ViewCamera()->SetRelativeRotation(TruckView == EMJTruckView::Rear ? FRotator(Look.Pitch, 180.0f + Look.Yaw, 0.0f) : (TruckView == EMJTruckView::Nose && bGarf ? FRotator(Look.Pitch - 11.0f, Look.Yaw, 0.0f) : Look)); // the chase view looks a little down at the truck
	if (Audio)
	{
		const float Rev = FMath::Min(Ratio, 1.4f);
		const bool bReversing = Speed < -20.0f;
		if (MotorOn())
		{
			if (bReversing)
			{
				// Section 43a: reverse is the motor turning the other way, deeper, and nothing else.
				const float Back = FMath::Clamp(FMath::Abs(Speed) / 400.0f, 0.0f, 1.0f);
				Audio->SetLoopPitch(TEXT("A_Truck_Loop"), 0.32f + 0.18f * Back);
				Audio->SetLoopVolume(TEXT("A_Truck_Loop"), 0.55f + 0.25f * Back);
			}
			else
			{
				// Deeper again (P2.4): a big motor, and the boost drops it further and pushes it louder.
				Audio->SetLoopPitch(TEXT("A_Truck_Loop"), MJTruckFeel::PitchFloor + MJTruckFeel::PitchRev * Rev + MJTruckFeel::PitchLoad * MotorLoad + (bGrounded ? 0.0f : MJTruckFeel::PitchAir) - MJTruckFeel::PitchBoost * BoostBlend);
				Audio->SetLoopVolume(TEXT("A_Truck_Loop"), MJTruckFeel::VolBase + MJTruckFeel::VolRev * Rev + MJTruckFeel::VolLoad * MotorLoad + MJTruckFeel::VolBoost * BoostBlend);
			}
		}
		else if (bMoving)
		{
			Audio->SetLoopPitch(TEXT("A_Truck_Loop"), 0.55f + 0.5f * Rev);
			Audio->SetLoopVolume(TEXT("A_Truck_Loop"), 0.12f + 0.4f * FMath::Min(Rev, 1.0f));
		}
		else if (!FMath::IsNearlyZero(Before))
		{
			Audio->StopLoop(TEXT("A_Truck_Loop")); // it has just come to rest
		}

		// Gravel and rock under the wheels, forward only, following the speed. The cue may not exist yet:
		// StartLoop does nothing until the architect makes A_Gravel_Loop. Reverse has no grit (43a).
		if (Speed > 30.0f && bGrounded)
		{
			const float G = FMath::Clamp(FMath::Abs(Speed) / CruiseSpeed, 0.0f, 1.4f);
			Audio->StartLoop(TEXT("A_Gravel_Loop"), EMJBus::Sfx, MJTruckFeel::GravelVol * G);
			Audio->SetLoopPitch(TEXT("A_Gravel_Loop"), MJTruckFeel::GravelPitch + 0.35f * G);
		}
		else if (Audio->IsLooping(TEXT("A_Gravel_Loop")))
		{
			Audio->StopLoop(TEXT("A_Gravel_Loop"), 0.25f);
		}
		// The old tyre loop stays, quieter, so a missing gravel cue is not silence. Reverse still has neither.
		if (Speed > 30.0f)
		{
			Audio->StartLoop(TEXT("A_Truck_Road"), EMJBus::Sfx, bGrounded ? 0.04f + MJTruckFeel::RoadVol * FMath::Min(Rev, 1.2f) : 0.02f);
			Audio->SetLoopPitch(TEXT("A_Truck_Road"), 0.8f + 0.4f * Rev);
		}
		else if (Audio->IsLooping(TEXT("A_Truck_Road")))
		{
			Audio->StopLoop(TEXT("A_Truck_Road"), 0.3f);
		}
		// The slide: the same sand, torn sideways (the road sound again, higher and harsher).
		static const FName SlipLoop(TEXT("TruckSlip"));
		const bool bSlipHeard = Audio->IsLooping(SlipLoop);
		if (bGrounded && FMath::Abs(Slip) > (bSlipHeard ? 25.0f : 70.0f))
		{
			Audio->StartLoop(TEXT("A_Truck_Road"), EMJBus::Sfx, 0.15f + 0.75f * Slide, nullptr, SlipLoop);
			Audio->SetLoopPitch(SlipLoop, 1.5f + 0.35f * Slide);
		}
		else if (bSlipHeard)
		{
			Audio->StopLoop(SlipLoop, 0.25f);
		}
		// The springs knock when the body pitches or rolls fast over a bump.
		const FRotator Now = GetActorRotation();
		const float Swing = Dt > 0.0f ? (FMath::Abs(Now.Pitch - LastPitch) + FMath::Abs(Now.Roll - LastRoll)) / Dt : 0.0f;
		LastPitch = Now.Pitch;
		LastRoll = Now.Roll;
		BumpCooldown -= Dt;
		if (bGrounded && Swing > 9.0f && FMath::Abs(Speed) > 150.0f && BumpCooldown <= 0.0f)
		{
			BumpCooldown = FMath::FRandRange(0.35f, 0.7f);
			Audio->Play(FName(*FString::Printf(TEXT("A_Truck_Bump_%d"), FMath::RandRange(1, 3))), FMath::Clamp(Swing / 30.0f, 0.3f, 1.0f), FMath::FRandRange(0.9f, 1.1f), EMJBus::Sfx);
		}
		// Braking at speed: the callipers bite.
		const bool bBraking = MotorOn() && (bBrake || (FMath::Abs(Throttle) > 0.05f && Speed * Throttle < 0.0f));
		if (bBraking && !bWasBraking && FMath::Abs(Speed) > 200.0f) { Audio->Play(TEXT("A_Truck_Brake"), 0.4f + 0.5f * FMath::Min(Ratio, 1.0f), 1.0f, EMJBus::Sfx); }
		bWasBraking = bBraking;
		// The old reverse cue (beep over a rattle) stays stopped. Reverse is the motor alone.
		if (Audio->IsLooping(TEXT("A_Truck_Reverse"))) { Audio->StopLoop(TEXT("A_Truck_Reverse"), 0.1f); }
	}
}

// ---------------------------------------------------------------------------------------------
// Robot

namespace
{
	// robotMesh is a package path (/Game/Robot/Humanoid/SK_RobotHumanoid) or a bare asset name in that folder.
	USkeletalMesh* LoadHumanoid(const FString& Named)
	{
		FString Path = Named.StartsWith(TEXT("/")) ? Named : TEXT("/Game/Robot/Humanoid/") + Named;
		int32 Dot = INDEX_NONE;
		if (!Path.FindChar(TEXT('.'), Dot))
		{
			FString Asset = Path;
			int32 Slash = INDEX_NONE;
			if (Asset.FindLastChar(TEXT('/'), Slash))
			{
				Asset = Asset.Mid(Slash + 1);
			}
			Path = FString::Printf(TEXT("%s.%s"), *Path, *Asset);
		}
		return LoadObject<USkeletalMesh>(nullptr, *Path, nullptr, LOAD_NoWarn);
	}
}

AMJRobot::AMJRobot()
{
	PrimaryActorTick.bCanEverTick = true;
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Root->SetMobility(EComponentMobility::Movable);
	RootComponent = Root;
	auto Part = [this](const TCHAR* Name, const TCHAR* MeshName)
	{
		UStaticMeshComponent* Component = CreateDefaultSubobject<UStaticMeshComponent>(Name);
		Component->SetMobility(EComponentMobility::Movable);
		Component->SetupAttachment(Root);
		Component->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("/Game/Site/Meshes/%s.%s"), MeshName, MeshName), nullptr, LOAD_NoWarn));
		// Seen by the player's aim, but never in the way of feet or wheels.
		Component->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Component->SetCollisionResponseToAllChannels(ECR_Ignore);
		return Component;
	};
	// The body name lives in Site.json (robotMesh). The humanoid is not under /Game/Site/Meshes.
	FString BodyMesh = TEXT("/Game/Robot/Humanoid/SK_RobotHumanoid");
	if (const TSharedPtr<FJsonObject> Site = MJ::ReadJsonFile(MJ::DataDir() / TEXT("Site.json")))
	{
		FString Named;
		if (Site->TryGetStringField(TEXT("robotMesh"), Named) && !Named.IsEmpty())
		{
			BodyMesh = Named;
		}
	}
	Mesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Mesh"));
	Mesh->SetMobility(EComponentMobility::Movable);
	Mesh->SetupAttachment(Root);
	// The imported mesh faces +Y (arms along X). The actor moves along +X, same fix as the suit.
	Mesh->SetRelativeRotation(FRotator(0.0f, -90.0f, 0.0f));
	Mesh->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Mesh->SetCollisionResponseToAllChannels(ECR_Ignore);
	Mesh->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
	Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	Mesh->SetAnimationMode(EAnimationMode::AnimationSingleNode);
	Fallback = Part(TEXT("Fallback"), TEXT("SM_Robot"));
	Fallback->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
	if (USkeletalMesh* Human = LoadHumanoid(BodyMesh))
	{
		Mesh->SetSkeletalMeshAsset(Human);
		Fallback->SetVisibility(false);
		Fallback->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		UE_LOG(LogMJ, Log, TEXT("Robot body: %s"), *Human->GetPathName());
	}
	else
	{
		Mesh->SetVisibility(false);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		UE_LOG(LogMJ, Warning, TEXT("Robot body: skeletal mesh missing (%s), using SM_Robot"), *BodyMesh);
	}
	Arm = Part(TEXT("Arm"), TEXT("SM_RobotArm"));
	Arm->SetRelativeLocation(FVector(15.0f, 0.0f, 105.0f));
	Load = Part(TEXT("Load"), TEXT("SM_IceCrate"));
	Load->SetRelativeLocation(Mesh->GetSkeletalMeshAsset() ? FVector(35.0f, 0.0f, 95.0f) : FVector(-35.0f, 0.0f, 78.0f));
	Load->SetVisibility(false);
	if (Mesh->GetSkeletalMeshAsset())
	{
		Arm->SetVisibility(false); // the humanoid has its own arms; the old arm is the tracked-robot fallback
	}
	Lamp = CreateDefaultSubobject<UPointLightComponent>(TEXT("Lamp"));
	Lamp->SetupAttachment(Root);
	Lamp->SetRelativeLocation(FVector(40.0f, 0.0f, 150.0f));
	Lamp->SetIntensity(2600.0f);
	Lamp->SetAttenuationRadius(900.0f);
	Lamp->SetLightColor(FLinearColor(1.0f, 0.86f, 0.62f));
	Lamp->SetCastShadows(false);
	Lamp->SetVisibility(false);
}

void AMJRobot::SetState(EMJRobotState Next)
{
	if (Next == RobotState)
	{
		return;
	}
	UE_LOG(LogMJ, Log, TEXT("Robot %c: %d -> %d (task %d/%d)"), TEXT('A') + Index, (int32)RobotState, (int32)Next, (int32)Current.Kind, Current.Index);
	RobotState = Next;
	PlanClock = 0.0f;
	if (UMJAudio* Audio = UMJAudio::Get(this))
	{
		const FName MoveKey(*FString::Printf(TEXT("RobotMove%d"), Index));
		const FName WorkKey(*FString::Printf(TEXT("RobotWork%d"), Index));
		if (Next == EMJRobotState::Travelling || Next == EMJRobotState::Following) { Audio->StartLoop(TEXT("A_Robot_Loop"), EMJBus::Sfx, 0.5f, Root, MoveKey); }
		else { Audio->StopLoop(MoveKey, 0.3f); }
		if (Next == EMJRobotState::Working) { Audio->StartLoop(TEXT("A_Robot_Work"), EMJBus::Sfx, 0.7f, Root, WorkKey); }
		else { Audio->StopLoop(WorkKey, 0.3f); }
	}
}

void AMJRobot::SetTask(const FMJRobotTask& Next)
{
	FMJRobotTask Use = Next;
	// A stand point that landed in a rock is stepped out of it. Follow tracks the player, who moves.
	if (Use.Kind != EMJTask::None && Use.Kind != EMJTask::Follow)
	{
		if (UWorld* World = GetWorld())
		{
			if (AMJGameMode* Game = World->GetAuthGameMode<AMJGameMode>())
			{
				Use.Goal = Game->ClearOfRocks(Use.Goal);
			}
		}
	}
	const bool bSame = Use.Kind == Current.Kind && Use.Index == Current.Index;
	Current = Use;
	if (Next.Kind == EMJTask::None)
	{
		SetState(EMJRobotState::Idle);
	}
	else if (Next.Kind == EMJTask::Follow)
	{
		SetState(EMJRobotState::Following);
	}
	else if (!bSame || RobotState != EMJRobotState::Travelling)
	{
		SetState(EMJRobotState::Travelling);
	}
}

void AMJRobot::Replan()
{
	// A flat battery and a live threat are not interrupted by a change of priorities. The next decision reads the new list.
	if (AMJGameMode* Game = GetWorld() ? GetWorld()->GetAuthGameMode<AMJGameMode>() : nullptr)
	{
		if (Game->Mission && Game->Mission->Facts.Robots.IsValidIndex(Index) && Game->Mission->Facts.Robots[Index].bFlat)
		{
			return;
		}
	}
	if (ThreatAgo < MJAgency::ThreatCalm)
	{
		return;
	}
	// Work in hand is finished first; a robot on the way, or with nothing to do, asks again at once.
	if (RobotState == EMJRobotState::Idle || RobotState == EMJRobotState::Following || (RobotState == EMJRobotState::Travelling && !bHasIce))
	{
		Current = FMJRobotTask();
		SetState(EMJRobotState::Idle);
		PlanClock = 0.0f;
	}
}

void AMJRobot::ShowLoad(bool bShown)
{
	Load->SetVisibility(bShown);
}

void AMJRobot::Place(const FVector& Location, float Yaw, bool bLying)
{
	bLyingDown = bLying;
	// The tracked body is tipped into the sand. The humanoid plays AS_Dying instead, so it stays upright.
	const bool bHuman = Mesh && Mesh->GetSkeletalMeshAsset();
	const bool bTip = bLying && !bHuman;
	SetActorLocationAndRotation(Location + FVector(0.0f, 0.0f, bTip ? 2.0f : 0.0f), FRotator(0.0f, Yaw, bTip ? 84.0f : 0.0f));
}

namespace
{
	/** Per robot, remembered across frames so the way round a rock does not flip every frame. Not a class member: no new UHT field. */
	struct FRobotSteer
	{
		int32 Block = INDEX_NONE;
		int8 Side = 0; // +1 pass to the left of the obstacle, -1 to the right
		float Aim = 0.0f;
		bool bAim = false;
	};

	/** Rocks grouped by 20 m cells. Rebuilt when the site is new, then a frame only reads the cells near the robot. */
	struct FRockGrid
	{
		const AMJGameMode* Owner = nullptr;
		int32 Rocks = -1;
		float Cell = 2000.0f;
		TMap<uint64, TArray<int32>> Cells;
	};

	FRobotSteer RobotSteer[MJIds::NumRobots];
	FRockGrid RockGrid;

	uint64 RockCellKey(int32 X, int32 Y)
	{
		return ((uint64)(uint32)X << 32) | (uint32)Y;
	}
}

void AMJRobot::Travel(float DeltaSeconds, float Speed)
{
	AMJGameMode* Game = GetWorld()->GetAuthGameMode<AMJGameMode>();
	FVector Here = GetActorLocation();
	const FVector2D Here2(Here.X, Here.Y);
	const FVector2D Goal2(Current.Goal.X, Current.Goal.Y);
	FVector2D To = Goal2 - Here2;
	const float Distance = To.Size();
	if (Distance < 1.0f)
	{
		return;
	}
	FVector2D Dir = To / Distance;
	FRobotSteer& Mem = RobotSteer[FMath::Clamp(Index, 0, MJIds::NumRobots - 1)];

	const int32 Rocks = Game->RockCount();
	const TArray<FVector>& Blocks = Game->Obstacles();
	// A new play has a new game mode. The previous play's heading must not carry over.
	if (RockGrid.Owner != Game)
	{
		for (FRobotSteer& Each : RobotSteer) { Each = FRobotSteer(); }
		RockGrid.Owner = Game;
		RockGrid.Rocks = -1;
	}
	if (RockGrid.Rocks != Rocks)
	{
		RockGrid.Cells.Reset();
		RockGrid.Rocks = Rocks;
		for (int32 i = 0; i < Rocks && i < Blocks.Num(); ++i)
		{
			const int32 Cx = FMath::FloorToInt(Blocks[i].X / RockGrid.Cell);
			const int32 Cy = FMath::FloorToInt(Blocks[i].Y / RockGrid.Cell);
			RockGrid.Cells.FindOrAdd(RockCellKey(Cx, Cy)).Add(i);
		}
	}

	// Rocks near the body and along the next stretch of the path. Buildings stay in the list: there are few of them.
	TArray<int32> Near;
	{
		const float Look = FMath::Min(Distance, 2400.0f);
		const FVector2D Ahead = Here2 + Dir * Look;
		const float Margin = 400.0f;
		const int32 X0 = FMath::FloorToInt((FMath::Min(Here2.X, Ahead.X) - Margin) / RockGrid.Cell);
		const int32 X1 = FMath::FloorToInt((FMath::Max(Here2.X, Ahead.X) + Margin) / RockGrid.Cell);
		const int32 Y0 = FMath::FloorToInt((FMath::Min(Here2.Y, Ahead.Y) - Margin) / RockGrid.Cell);
		const int32 Y1 = FMath::FloorToInt((FMath::Max(Here2.Y, Ahead.Y) + Margin) / RockGrid.Cell);
		for (int32 X = X0; X <= X1; ++X)
		{
			for (int32 Y = Y0; Y <= Y1; ++Y)
			{
				if (const TArray<int32>* Cell = RockGrid.Cells.Find(RockCellKey(X, Y)))
				{
					Near.Append(*Cell);
				}
			}
		}
		for (int32 i = Rocks; i < Blocks.Num(); ++i)
		{
			Near.Add(i);
		}
	}

	// Go round what stands in the way. The side, and which rock, stay put until the choice is clearly wrong.
	bool bInside = false;
	float Deepest = 0.0f;
	int32 Best = INDEX_NONE;
	float BestAlong = Distance;
	float BestSide = 0.0f;
	FVector2D BestCentre = FVector2D::ZeroVector;
	float BestRadius = 0.0f;
	int32 Held = INDEX_NONE;
	float HeldAlong = 0.0f;
	float HeldSide = 0.0f;
	FVector2D HeldCentre = FVector2D::ZeroVector;
	float HeldRadius = 0.0f;
	for (const int32 i : Near)
	{
		if (!Blocks.IsValidIndex(i))
		{
			continue;
		}
		const FVector& Obstacle = Blocks[i];
		const FVector2D Centre(Obstacle.X, Obstacle.Y);
		const float Radius = Obstacle.Z + 90.0f;
		if (FVector2D::DistSquared(Goal2, Centre) < FMath::Square(Radius))
		{
			continue; // the goal is at that thing: no way round it
		}
		const FVector2D ToCentre = Centre - Here2;
		const float Dist2 = ToCentre.SizeSquared();
		if (Dist2 < FMath::Square(Radius))
		{
			const float Pen = Radius - FMath::Sqrt(Dist2);
			if (Pen > Deepest)
			{
				Deepest = Pen;
				bInside = true;
				Dir = (-ToCentre.GetSafeNormal() + (To / Distance) * 0.5f).GetSafeNormal();
			}
			continue;
		}
		const float Along = FVector2D::DotProduct(ToCentre, To / Distance);
		const float Side = (To.X * ToCentre.Y - To.Y * ToCentre.X) / Distance;
		if (Along > 0.0f && Along < Distance && FMath::Abs(Side) < Radius)
		{
			if (i == Mem.Block)
			{
				Held = i; HeldAlong = Along; HeldSide = Side; HeldCentre = Centre; HeldRadius = Radius;
			}
			if (Along < BestAlong)
			{
				Best = i; BestAlong = Along; BestSide = Side; BestCentre = Centre; BestRadius = Radius;
			}
		}
	}

	if (!bInside && Best != INDEX_NONE)
	{
		int32 BlockIndex = Best;
		float BlockSide = BestSide;
		FVector2D Centre = BestCentre;
		float Radius = BestRadius;
		// Keep the rock we were already passing if it is still in the way and not much farther.
		if (Held != INDEX_NONE && Held != Best && HeldAlong < BestAlong + 150.0f)
		{
			BlockIndex = Held; BlockSide = HeldSide; Centre = HeldCentre; Radius = HeldRadius;
		}
		// Side > 0: the obstacle is to the left of the line, so the open side is to the right.
		int8 Want = BlockSide > 0.0f ? (int8)-1 : (int8)1;
		if (Mem.Block == BlockIndex && Mem.Side != 0 && FMath::Abs(BlockSide) < 70.0f)
		{
			Want = Mem.Side;
		}
		Mem.Block = BlockIndex;
		Mem.Side = Want;
		const FVector2D Left(-To.Y / Distance, To.X / Distance);
		const FVector2D Edge = Centre + Left * (float)Mem.Side * (Radius + 60.0f);
		Dir = (Edge - Here2).GetSafeNormal();
	}

	// The heading turns with the body. The step uses that heading, so a flipped choice cannot yank it sideways in one frame.
	const float Desired = FMath::RadiansToDegrees(FMath::Atan2(Dir.Y, Dir.X));
	if (!Mem.bAim)
	{
		Mem.Aim = GetActorRotation().Yaw;
		Mem.bAim = true;
	}
	Mem.Aim = FMath::FixedTurn(Mem.Aim, Desired, 220.0f * DeltaSeconds);
	const float AimRad = FMath::DegreesToRadians(Mem.Aim);
	Dir = FVector2D(FMath::Cos(AimRad), FMath::Sin(AimRad));

	const float Step = FMath::Min(Speed * DeltaSeconds, Distance);
	Here.X += Dir.X * Step;
	Here.Y += Dir.Y * Step;
	// Rocks are solid. Ease out of one instead of jumping to its rim.
	{
		float Budget = 140.0f * DeltaSeconds;
		for (const int32 i : Near)
		{
			if (Budget <= 0.0f || i >= Rocks || !Blocks.IsValidIndex(i))
			{
				continue;
			}
			const FVector& Block = Blocks[i];
			const float Radius = Block.Z + 70.0f;
			const FVector2D Out(Here.X - Block.X, Here.Y - Block.Y);
			const float Dist = Out.Size();
			if (Dist < Radius)
			{
				const FVector2D Normal = Dist > 1.0f ? Out / Dist : Dir;
				const float Push = FMath::Min(Radius - Dist, Budget);
				Here.X += Normal.X * Push;
				Here.Y += Normal.Y * Push;
				Budget -= Push;
			}
		}
	}
	const float Ground = Game->GroundZ(Here);
	Here.Z = FMath::FInterpTo(Here.Z, Ground, DeltaSeconds, 12.0f);
	// Pitch and roll follow the ground. Two more heights, a stride apart, give the slope.
	const FVector Fwd(Dir.X, Dir.Y, 0.0f);
	const FVector Right = FVector::CrossProduct(FVector::UpVector, Fwd);
	const float Span = 90.0f;
	const float Zf = Game->GroundZ(Here + Fwd * Span);
	const float Zr = Game->GroundZ(Here + Right * Span);
	FVector Up = Fwd * ((Ground - Zf) / Span) + Right * ((Ground - Zr) / Span) + FVector::UpVector;
	Up = Up.GetSafeNormal();
	FVector Face = FVector::VectorPlaneProject(Fwd, Up).GetSafeNormal();
	if (Face.IsNearlyZero()) { Face = Fwd; }
	const FRotator Grounded = FRotationMatrix::MakeFromXZ(Face, Up).Rotator();
	FRotator Rotation = GetActorRotation();
	Rotation.Yaw = Mem.Aim;
	Rotation.Pitch = FMath::FixedTurn(Rotation.Pitch, Grounded.Pitch, 70.0f * DeltaSeconds);
	Rotation.Roll = FMath::FixedTurn(Rotation.Roll, Grounded.Roll, 70.0f * DeltaSeconds);
	SetActorLocationAndRotation(Here, Rotation);

	// Its two tracks leave a faint pair of ruts in the loose sand.
	if (UMJTracks* Sand = Game->Sand())
	{
		if (!bTrackLast || FVector::DistSquared2D(TrackLast, Here) > FMath::Square(300.0f)) { TrackLast = Here; bTrackLast = true; }
		else if (FVector::DistSquared2D(TrackLast, Here) > FMath::Square(18.0f))
		{
			const FVector Side = FVector::CrossProduct(FVector::UpVector, (Here - TrackLast).GetSafeNormal2D()) * 38.0f;
			Sand->Rut(TrackLast + Side, Here + Side, 38.0f, 0.34f);
			Sand->Rut(TrackLast - Side, Here - Side, 38.0f, 0.34f);
			TrackLast = Here;
		}
	}

	// A little dust behind the tracks.
	DustClock += DeltaSeconds;
	if (DustClock > 0.22f && Game->Effects())
	{
		DustClock = 0.0f;
		Game->Effects()->Puff(Here - GetActorForwardVector() * 55.0f + FVector(0, 0, 12.0f), FVector(FMath::FRandRange(-25.0f, 25.0f), FMath::FRandRange(-25.0f, 25.0f), 30.0f), 1.3f, 28.0f, 130.0f, 0.2f);
	}
}

void AMJRobot::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	AMJGameMode* Game = GetWorld()->GetAuthGameMode<AMJGameMode>();
	if (!Game || Game->App() != EMJApp::Playing || !Game->Mission || !Game->Mission->Facts.Robots.IsValidIndex(Index))
	{
		MJRobotAnim::Update(Mesh, Index, bLyingDown ? EMJRobotState::Offline : RobotState, DeltaSeconds, 0.0f, bLyingDown ? 0.0f : 100.0f, false, bLyingDown, bLyingDown);
		return;
	}
	FMJRobotFact& Fact = Game->Mission->Facts.Robots[Index];
	const float Scale = Game->WorkScale;
	const float Speed = 430.0f * Scale * (bHasIce || PartsFor >= 0 ? 0.88f : 1.0f);
	float ArmTarget = -18.0f; // folded
	float Moved = 0.0f; // cm/s the body actually covered this frame
	if (ThreatAgo < 1000.0f) { ThreatAgo += DeltaSeconds; }

	// Flat: no crawl. The sun alone, up to the passive percent, then the list as it stands now.
	bool bHold = false;
	if (Fact.bFlat && Fact.Link == 2)
	{
		bHold = true;
		Fact.Battery = FMath::Min(Fact.WakeAt, Fact.Battery + 0.3f * Game->Sunlight() * DeltaSeconds);
		if (Fact.Battery >= Fact.WakeAt - 0.01f)
		{
			Fact.bFlat = false;
			Fact.Battery = FMath::Max(Fact.Battery, Fact.WakeAt);
			bHold = false;
			bHunker = false;
			bThreatAlarmed = false;
			ThreatAgo = MJAgency::ThreatCalm;
			Current = FMJRobotTask();
			SetState(EMJRobotState::Idle);
			Game->PlanRobot(this);
		}
	}

	if (!bHold)
	{
		switch (RobotState)
		{
		case EMJRobotState::Offline:
		case EMJRobotState::NoSignal:
			Lamp->SetVisibility(false);
			MJRobotAnim::Update(Mesh, Index, RobotState, DeltaSeconds, 0.0f, Fact.Battery, bHasIce || PartsFor >= 0, Fact.bFlat, bLyingDown);
			return;

		case EMJRobotState::Idle:
			if (bHunker)
			{
				if (ThreatAgo >= MJAgency::ThreatCalm)
				{
					bHunker = false;
					bThreatAlarmed = false;
					Game->PlanRobot(this);
				}
				break;
			}
			PlanClock -= DeltaSeconds;
			if (PlanClock <= 0.0f)
			{
				PlanClock = 1.5f;
				Game->PlanRobot(this);
			}
			break;

		case EMJRobotState::Travelling:
			if (Current.Kind == EMJTask::Flee && ThreatAgo >= MJAgency::ThreatCalm)
			{
				bThreatAlarmed = false;
				Current = FMJRobotTask();
				SetState(EMJRobotState::Idle);
				Game->PlanRobot(this);
				break;
			}
			{
				const bool bGoing = Current.Kind != EMJTask::Flee || FVector::Dist2D(GetActorLocation(), Current.Goal) > Current.Reach;
				if (bGoing)
				{
					Fact.Battery -= 0.2f * DeltaSeconds;
					if (Fact.Battery <= 0.0f) { break; }
					{
						const FVector From = GetActorLocation();
						Travel(DeltaSeconds, Speed);
						Moved = DeltaSeconds > 0.0f ? FVector::Dist2D(From, GetActorLocation()) / DeltaSeconds : 0.0f;
					}
				}
			}
			if (Current.Kind != EMJTask::Flee && FVector::Dist2D(GetActorLocation(), Current.Goal) <= Current.Reach)
			{
				WorkLeft = Current.Seconds;
				SetState(Current.Kind == EMJTask::Charge ? EMJRobotState::Charging : EMJRobotState::Working);
			}
			break;

		case EMJRobotState::Following:
		{
			Current.Goal = Game->PlayerLocation();
			if (FVector::Dist2D(GetActorLocation(), Current.Goal) > Current.Reach)
			{
				Fact.Battery -= 0.2f * DeltaSeconds;
				if (Fact.Battery > 0.0f)
				{
					const FVector From = GetActorLocation();
					Travel(DeltaSeconds, Speed * 1.25f);
					Moved = DeltaSeconds > 0.0f ? FVector::Dist2D(From, GetActorLocation()) / DeltaSeconds : 0.0f;
				}
			}
			PlanClock += DeltaSeconds;
			if (PlanClock >= 2.5f)
			{
				PlanClock = 0.0f;
				Game->PlanRobot(this); // something ranked higher may have turned up
			}
			break;
		}

		case EMJRobotState::Working:
		{
			Fact.Battery -= 0.14f * DeltaSeconds;
			if (Fact.Battery <= 0.0f) { break; }
			ArmPhase += DeltaSeconds * 5.5f;
			ArmTarget = 14.0f + 16.0f * FMath::Sin(ArmPhase) + 5.0f * FMath::Sin(ArmPhase * 2.7f);
			// Face the work.
			const FVector Look = Current.Kind == EMJTask::Build ? Game->BuildLocation(Current.Index) : Current.Goal;
			if (FVector::Dist2D(Look, GetActorLocation()) > 30.0f)
			{
				FRotator Rotation = GetActorRotation();
				Rotation.Yaw = FMath::FixedTurn(Rotation.Yaw, (Look - GetActorLocation()).Rotation().Yaw, 160.0f * DeltaSeconds);
				SetActorRotation(Rotation);
			}
			if (Game->RobotWork(this, DeltaSeconds))
			{
				Game->RobotDone(this);
			}
			break;
		}

		case EMJRobotState::Charging:
		{
			const bool bFed = Game->RobotCharge(this, DeltaSeconds);
			const float Until = MJAgency::UntilOf(Index);
			if (Fact.Battery > Until) { Fact.Battery = Until; }
			if (!bFed || Fact.Battery >= Until - 0.01f)
			{
				Current = FMJRobotTask();
				SetState(EMJRobotState::Idle);
			}
			break;
		}
		}

		if (Fact.Link == 2 && Fact.Battery <= 0.0f && !Fact.bFlat)
		{
			GoFlat(Game);
		}
	}
	Fact.Battery = FMath::Clamp(Fact.Battery, 0.0f, 100.0f);
	Fact.Location = GetActorLocation();
	Fact.Yaw = GetActorRotation().Yaw;
	Fact.bPlaced = true;

	FRotator ArmRotation = Arm->GetRelativeRotation();
	ArmRotation.Pitch = FMath::FInterpTo(ArmRotation.Pitch, ArmTarget, DeltaSeconds, 9.0f);
	Arm->SetRelativeRotation(ArmRotation);
	const bool bLight = Game->IsDark() && !Fact.bFlat && !bHunker;
	if (Lamp->IsVisible() != bLight) { Lamp->SetVisibility(bLight); }
	MJRobotAnim::Update(Mesh, Index, RobotState, DeltaSeconds, Moved, Fact.Battery, bHasIce || PartsFor >= 0, Fact.bFlat, bLyingDown);
}

void AMJRobot::GoFlat(AMJGameMode* Game)
{
	if (!Game || !Game->Mission || !Game->Mission->Facts.Robots.IsValidIndex(Index))
	{
		return;
	}
	FMJRobotFact& Fact = Game->Mission->Facts.Robots[Index];
	if (Fact.bFlat || Fact.Link != 2)
	{
		return;
	}
	Fact.Battery = 0.0f;
	Fact.bFlat = true;
	bHunker = false;
	bThreatAlarmed = false;
	ThreatAgo = MJAgency::ThreatCalm;
	SetTask(FMJRobotTask());
	if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_Warn")); }
	Game->Say(TEXT("comp.robot.flat"), { MJ::RobotNumber(Index) });
	UE_LOG(LogMJ, Log, TEXT("Robot %s offline: battery at 0"), *MJ::RobotNumber(Index));
}

// ---------------------------------------------------------------------------------------------
// Effects

AMJFx::AMJFx()
{
	PrimaryActorTick.bCanEverTick = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent->SetMobility(EComponentMobility::Movable);
	Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	Cone = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cone.Cone"));
	DustMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Site/Fx/M_Dust.M_Dust"));
	GlowMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Site/Fx/M_Glow.M_Glow"));
}

static UStaticMeshComponent* MakeFxMesh(AActor* Owner, UStaticMesh* Shape)
{
	UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Owner);
	Mesh->SetMobility(EComponentMobility::Movable);
	Mesh->SetStaticMesh(Shape);
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->SetCastShadow(false);
	Mesh->SetVisibility(false);
	Mesh->SetupAttachment(Owner->GetRootComponent());
	Mesh->RegisterComponent();
	return Mesh;
}

void AMJFx::Puff(const FVector& At, const FVector& Velocity, float Life, float SizeFrom, float SizeTo, float Opacity, float Fall)
{
	if (!Sphere || !DustMaterial)
	{
		return;
	}
	int32 Index = Puffs.IndexOfByPredicate([](const FPuff& P) { return P.Age < 0.0f; });
	if (Index == INDEX_NONE)
	{
		// Epic and above keep the old ceiling. High is 300, everything under that (and a custom mix) is 150.
		int32 Cap = 150;
		if (const UMJUserSettings* Settings = UMJUserSettings::Get())
		{
			const int32 Quality = Settings->GetOverallScalabilityLevel();
			Cap = Quality >= 3 ? 450 : (Quality == 2 ? 300 : 150);
		}
		if (Puffs.Num() >= Cap)
		{
			return; // enough dust in the air
		}
		Index = Puffs.AddDefaulted();
		UStaticMeshComponent* Mesh = MakeFxMesh(this, Sphere);
		UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(DustMaterial, this);
		Mesh->SetMaterial(0, Material);
		PuffMeshes.Add(Mesh);
		PuffMaterials.Add(Material);
	}
	FPuff& P = Puffs[Index];
	P.Velocity = Velocity; P.Age = 0.0f; P.Life = Life; P.From = SizeFrom; P.To = SizeTo; P.Opacity = Opacity; P.Fall = Fall;
	PuffMeshes[Index]->SetWorldLocation(At);
	PuffMeshes[Index]->SetWorldScale3D(FVector(SizeFrom / 100.0f));
	PuffMaterials[Index]->SetScalarParameterValue(TEXT("Opacity"), 0.0f);
	PuffMaterials[Index]->SetVectorParameterValue(TEXT("Colour"), DustTint);
	PuffMeshes[Index]->SetVisibility(true);
}

void AMJFx::Spark(const FVector& At, const FVector& Velocity, float Life, float Size, const FLinearColor& Colour)
{
	if (!Sphere || !GlowMaterial)
	{
		return;
	}
	int32 Index = Sparks.IndexOfByPredicate([](const FPuff& P) { return P.Age < 0.0f; });
	if (Index == INDEX_NONE)
	{
		if (Sparks.Num() >= 60)
		{
			return;
		}
		Index = Sparks.AddDefaulted();
		UStaticMeshComponent* Mesh = MakeFxMesh(this, Sphere);
		UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(GlowMaterial, this);
		Mesh->SetMaterial(0, Material);
		SparkMeshes.Add(Mesh);
		SparkMaterials.Add(Material);
	}
	FPuff& P = Sparks[Index];
	P.Velocity = Velocity; P.Age = 0.0f; P.Life = Life; P.From = Size; P.To = Size * 0.3f; P.Opacity = 1.0f;
	SparkMaterials[Index]->SetVectorParameterValue(TEXT("Colour"), Colour);
	SparkMeshes[Index]->SetWorldLocation(At);
	SparkMeshes[Index]->SetWorldScale3D(FVector(Size / 100.0f));
	SparkMeshes[Index]->SetVisibility(true);
}

void AMJFx::SetFlame(USceneComponent* Under, float Power)
{
	if (!Cone || !GlowMaterial)
	{
		return;
	}
	if (FlameMeshes.Num() == 0)
	{
		for (int32 i = 0; i < 2; ++i)
		{
			UStaticMeshComponent* Mesh = MakeFxMesh(this, Cone);
			UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(GlowMaterial, this);
			Material->SetVectorParameterValue(TEXT("Colour"), i == 0 ? FLinearColor(1.0f, 0.5f, 0.2f) : FLinearColor(0.75f, 0.85f, 1.0f));
			Mesh->SetMaterial(0, Material);
			FlameMeshes.Add(Mesh);
			FlameMaterials.Add(Material);
		}
	}
	FlamePower = Under ? FMath::Clamp(Power, 0.0f, 1.0f) : 0.0f;
	for (UStaticMeshComponent* Mesh : FlameMeshes)
	{
		if (Under && Mesh->GetAttachParent() != Under)
		{
			Mesh->AttachToComponent(Under, FAttachmentTransformRules::SnapToTargetNotIncludingScale);
		}
		Mesh->SetVisibility(FlamePower > 0.0f);
	}
}

namespace
{
	// Development: mj.CabDust 1 lets the dust through the sealed cab again (the old look), to compare.
	TAutoConsoleVariable<int32> CVarCabDust(TEXT("mj.CabDust"), 0, TEXT("1 lets storm dust drift through the sealed truck cab (before the fix), 0 keeps it outside the glass."));
}

void AMJFx::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	// A sealed cab keeps the dust outside: the puffs are world balls metres wide, and without this they drift
	// straight through the truck and fill the cab around the eye. A broken windscreen lets them in again.
	bool bSealed = false;
	FVector Eye = FVector::ZeroVector;
	const AMJPlayerController* PC = Cast<AMJPlayerController>(GetWorld()->GetFirstPlayerController());
	const AMJGameMode* Game = GetWorld()->GetAuthGameMode<AMJGameMode>();
	if (PC && PC->PlayerCameraManager && PC->Mode() == EMJPlayerMode::Truck && Game && Game->Mission && !Game->Mission->Facts.bWindscreenBroken)
	{
		bSealed = true;
		Eye = PC->PlayerCameraManager->GetCameraLocation();
	}
	const bool bLetIn = CVarCabDust.GetValueOnGameThread() != 0;
	const float Inside = 190.0f, Clear = 340.0f; // cm from the eye to the nearest edge of a puff: the cab, then the glass and the bonnet
	PuffsAtEye = 0;
	PuffsAtEyeShown = 0;
	for (int32 i = 0; i < Puffs.Num(); ++i)
	{
		FPuff& P = Puffs[i];
		if (P.Age < 0.0f)
		{
			continue;
		}
		P.Age += DeltaSeconds;
		if (P.Age >= P.Life)
		{
			P.Age = -1.0f;
			PuffMeshes[i]->SetVisibility(false);
			continue;
		}
		const float T = P.Age / P.Life;
		if (P.Fall > 0.0f) { P.Velocity.Z -= P.Fall * DeltaSeconds; } // a grain flies and falls back
		else { P.Velocity *= FMath::Exp(-1.2f * DeltaSeconds); } // thin air, but the dust still slows
		PuffMeshes[i]->AddWorldOffset(P.Velocity * DeltaSeconds);
		const float Size = FMath::Lerp(P.From, P.To, FMath::Sqrt(T));
		PuffMeshes[i]->SetWorldScale3D(FVector(Size / 100.0f));
		// Quick in, slow out.
		float Opacity = P.Opacity * FMath::Min(T * 8.0f, 1.0f) * FMath::Square(1.0f - T);
		if (bSealed)
		{
			const float Gap = FVector::Dist(PuffMeshes[i]->GetComponentLocation(), Eye) - 0.5f * Size;
			if (Gap < Inside) { ++PuffsAtEye; }
			if (!bLetIn) { Opacity *= FMath::SmoothStep(Inside, Clear, Gap); }
			if (Gap < Inside && Opacity > 0.005f) { ++PuffsAtEyeShown; }
		}
		PuffMaterials[i]->SetScalarParameterValue(TEXT("Opacity"), Opacity);
	}
	for (int32 i = 0; i < Sparks.Num(); ++i)
	{
		FPuff& P = Sparks[i];
		if (P.Age < 0.0f)
		{
			continue;
		}
		P.Age += DeltaSeconds;
		if (P.Age >= P.Life)
		{
			P.Age = -1.0f;
			SparkMeshes[i]->SetVisibility(false);
			continue;
		}
		const float T = P.Age / P.Life;
		P.Velocity.Z -= 370.0f * DeltaSeconds; // Mars gravity
		SparkMeshes[i]->AddWorldOffset(P.Velocity * DeltaSeconds);
		SparkMeshes[i]->SetWorldScale3D(FVector(FMath::Lerp(P.From, P.To, T) / 100.0f));
		SparkMaterials[i]->SetScalarParameterValue(TEXT("Intensity"), 30.0f * (1.0f - T));
	}
	if (FlamePower > 0.0f)
	{
		const UMJUserSettings* Settings = UMJUserSettings::Get();
		const float Time = GetWorld()->GetTimeSeconds();
		const float Flicker = (Settings && !Settings->MotionAllowed()) ? 1.0f : 1.0f + 0.06f * FMath::Sin(Time * 47.0f) + 0.04f * FMath::Sin(Time * 113.0f);
		for (int32 i = 0; i < FlameMeshes.Num(); ++i)
		{
			// The basic cone is 100 high and 100 wide, point up: turned over, the point trails below the engines.
			const float Length = (i == 0 ? 3000.0f : 1500.0f) * FlamePower * Flicker;
			const float Width = (i == 0 ? 560.0f : 300.0f);
			FlameMeshes[i]->SetRelativeScale3D(FVector(Width / 100.0f, Width / 100.0f, Length / 100.0f));
			FlameMeshes[i]->SetRelativeLocationAndRotation(FVector(0.0f, 0.0f, 120.0f - Length * 0.5f), FRotator(180.0f, 0.0f, 0.0f));
			FlameMaterials[i]->SetScalarParameterValue(TEXT("Intensity"), (i == 0 ? 5.0f : 16.0f) * FlamePower * Flicker);
		}
	}
}

void AMJTruck::SetView(EMJTruckView Next)
{
	if (Next == TruckView)
	{
		return;
	}
	UE_LOG(LogMJ, Log, TEXT("Truck view: %d -> %d"), (int32)TruckView, (int32)Next);
	TruckView = Next;
	// The view target uses the first active camera: only one is active at a time.
	Camera->SetActive(Next == EMJTruckView::Cab);
	NoseCamera->SetActive(Next == EMJTruckView::Nose);
	RearCamera->SetActive(Next == EMJTruckView::Rear);
	Look = FRotator::ZeroRotator;
}

// ---------------------------------------------------------------------------------------------
// The truck's glass and its wipers (brief 3.2, point 9). The glass slot of SM_Truck (windscreen and side windows) gets
// M_TruckGlass (Outils/Truck/make_truck_glass.py), which finds the windscreen on the mesh by its plane and shows the
// dust: everywhere the same, except in the two arcs the wipers clear. All the numbers are here.
namespace MJGlass
{
	// The windscreen on the mesh, cm (Outils/Blender/assets_vehicles.py, SM_Truck: bottom edge x 2.60, z 1.42 m,
	// raked back to x 2.08, z 2.20; Unreal's Y is Blender's -Y). Up the glass, and out of it.
	const FVector Edge(260.0f, 0.0f, 142.0f);
	const FVector Up(-0.5547f, 0.0f, 0.8321f);
	const FVector Out(0.8321f, 0.0f, 0.5547f);
	// The wipers, mirror images either side of the middle bar: pivot 14 cm off the middle, 7 cm up the glass; the blade
	// wipes 14 to 72 cm from it (SM_Wiper); parked flat toward the edge, it swings 95 degrees up, never over the bar.
	constexpr float PivotY = 14.0f, PivotS = 7.0f, Rin = 14.0f, Rout = 72.0f, SweepDeg = 95.0f;
	constexpr float Lift = 2.9f;          // cm above the edge's plane: the blade rests on the glass's outer face
	constexpr float UpTime = 0.6f, DownTime = 0.6f, Turn = 0.06f; // seconds; A_Wiper is cut to the same stroke
	// The dust, 0 clean .. 1 caked. Calm: a light film. It builds toward the storm's dust (full storm: from the film to
	// caked in about 40 s), sheds very slowly once the wind drops, and comes back slowly where the wipers have been
	// (full storm: back to the rest in about two minutes). Each stroke keeps this much of what was in its arcs.
	// Less on the glass at the start. A stroke keeps little, so the arcs actually clear. FilmGain is how that reads on M_DustWall.
	constexpr float Calm = 0.04f, Build = 0.02f, Shed = 0.002f, Return = 0.006f, Keeps = 0.12f;
	constexpr float HintAt = 0.5f;       // the first time the glass is this dirty in the cab, the key is shown
	constexpr float FilmGain = 2.2f, PortOf = 0.35f;
	constexpr float DustRin = 2.0f, DustRout = 48.0f; // the Garf blade is about 46 cm, not the old 72
	constexpr int32 Across = 7, UpCount = 4;
	constexpr float CellCm = 13.0f, CellOverlap = 1.15f, FilmLift = 1.5f;
}

void AMJTruck::Wipe()
{
	if (!MotorOn())
	{
		return;
	}
	if (Wiper == EMJWiper::Parked) { SetWiper(EMJWiper::Up); }
	else { bWipeWaiting = true; }
}

void AMJTruck::SetWiper(EMJWiper Next)
{
	if (Next == Wiper)
	{
		return;
	}
	static const TCHAR* Names[] = { TEXT("Parked"), TEXT("Up"), TEXT("Down") };
	UE_LOG(LogMJ, Log, TEXT("Wipers: %s -> %s (dust %.2f, in the arcs %.2f)"), Names[(int32)Wiper], Names[(int32)Next], DustOnGlass, DustWiped);
	if (Next == EMJWiper::Up)
	{
		CleanBefore = DustWiped;
		CleanAfter = DustWiped * MJGlass::Keeps;
		if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_Wiper"), 0.55f, FMath::FRandRange(0.97f, 1.03f), EMJBus::Sfx); }
	}
	else if (Next == EMJWiper::Parked)
	{
		DustWiped = FMath::Min(DustWiped, CleanAfter);
	}
	Wiper = Next;
	WiperClock = 0.0f;
}

void AMJTruck::TickGlass(float Dt)
{
	using namespace MJGlass;
	// The GarfTruck's glass is its own mesh, plain tinted glass for now: the dust and the wiped arcs are drawn only on
	// the old SM_Truck's windscreen (M_TruckGlass knows that glass's plane). Its blades are set by BuildParts.
	if (!GlassMaterial && Mesh->GetStaticMesh() && bPartsTried && !bGarf)
	{
		const int32 Slot = Mesh->GetMaterialIndex(TEXT("M_Glass"));
		UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Site/Fx/M_TruckGlass.M_TruckGlass"));
		if (Slot != INDEX_NONE && Base)
		{
			GlassMaterial = Mesh->CreateDynamicMaterialInstance(Slot, Base);
			GlassMaterial->SetScalarParameterValue(TEXT("PivotY"), PivotY);
			GlassMaterial->SetScalarParameterValue(TEXT("PivotS"), PivotS);
			GlassMaterial->SetScalarParameterValue(TEXT("Rin"), Rin);
			GlassMaterial->SetScalarParameterValue(TEXT("Rout"), Rout);
			GlassMaterial->SetScalarParameterValue(TEXT("SweepDeg"), SweepDeg);
		}
		if (UStaticMesh* Blade = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Site/Meshes/SM_Wiper.SM_Wiper")))
		{
			for (UStaticMeshComponent* Arm : Wipers) { Arm->SetStaticMesh(Blade); }
		}
	}

	// The dust follows the weather.
	const AMJGameMode* Game = GetWorld()->GetAuthGameMode<AMJGameMode>();
	const float Storm = Game ? FMath::Clamp(Game->WeatherNow().Dust, 0.0f, 1.0f) : 0.0f;
	const float Settle = Calm + (1.0f - Calm) * Storm;
	DustOnGlass = Settle > DustOnGlass ? FMath::Min(Settle, DustOnGlass + Build * Storm * Dt) : FMath::Max(Settle, DustOnGlass - Shed * Dt);
	if (Wiper == EMJWiper::Parked) { DustWiped = FMath::Min(DustOnGlass, DustWiped + Return * Storm * Dt); }
	DustWiped = FMath::Min(DustWiped, DustOnGlass);

	// The stroke: up, a short turn at the top, back down; one more if it was asked for meanwhile.
	WiperClock += Dt;
	float Swing = 0.0f; // 0 parked .. 1 at the top
	if (Wiper == EMJWiper::Up)
	{
		Swing = FMath::SmoothStep(0.0f, 1.0f, FMath::Min(WiperClock / UpTime, 1.0f));
		if (WiperClock >= UpTime + Turn) { SetWiper(EMJWiper::Down); }
	}
	else if (Wiper == EMJWiper::Down)
	{
		Swing = 1.0f - FMath::SmoothStep(0.0f, 1.0f, FMath::Min(WiperClock / DownTime, 1.0f));
		if (WiperClock >= DownTime)
		{
			Swing = 0.0f;
			SetWiper(EMJWiper::Parked);
			if (bWipeWaiting && MotorOn()) { bWipeWaiting = false; SetWiper(EMJWiper::Up); }
			bWipeWaiting = false;
		}
	}

	// Each blade on its pivot, flat on the glass, at the angle of the stroke (mirror images either side).
	const float Angle = FMath::DegreesToRadians(SweepDeg * Swing);
	if (bGarf)
	{
		// GarfTruck: each blade on its own pane, parked out toward the pillar, one stroke in toward the middle bar.
		for (int32 i = 0; i < Wipers.Num(); ++i)
		{
			const float Side = i == 0 ? -1.0f : 1.0f; // [0] on the driver's side (-Y)
			const float Roll = -Side * (MJGarf::WiperParkDeg - SweepDeg * Swing);
			Wipers[i]->SetRelativeLocationAndRotation(FVector(MJGarf::WiperPivot.X, Side * MJGarf::WiperPivot.Y, MJGarf::WiperPivot.Z),
				FRotator(MJGarf::WiperPitch, 0.0f, 0.0f).Quaternion() * FQuat(FVector::ForwardVector, FMath::DegreesToRadians(Roll)));
		}
	}
	for (int32 i = 0; i < Wipers.Num() && !bGarf; ++i)
	{
		const float Side = i == 0 ? -1.0f : 1.0f; // [0] on the driver's side (-Y)
		const FVector Pivot = Edge + Up * PivotS + FVector(0.0f, Side * PivotY, 0.0f) + Out * Lift;
		const FVector Along = FVector(0.0f, Side, 0.0f) * FMath::Cos(Angle) + Up * FMath::Sin(Angle);
		Wipers[i]->SetRelativeLocationAndRotation(Pivot, FRotationMatrix::MakeFromXZ(Along, Out).Rotator());
	}

	// GarfTruck glass is plain M_Glass: the dust shader knows only the old windscreen. A film of soft cards sits on the
	// panes. The blade clears the cards it passes. The portholes take a lighter film and are never wiped.
	if (bGarf && Mesh)
	{
		TArray<UStaticMeshComponent*> Meshes;
		GetComponents(Meshes);
		UMaterialInstanceDynamic* FilmMid = nullptr;
		UMaterialInstanceDynamic* ArcMid = nullptr;
		UMaterialInstanceDynamic* SweptMid = nullptr;
		UMaterialInstanceDynamic* PortMid = nullptr;
		bool bFilm = false;
		for (UStaticMeshComponent* C : Meshes)
		{
			if (!C) { continue; }
			if (C->ComponentHasTag(TEXT("MJDustPane"))) { bFilm = true; }
			if (C->ComponentHasTag(TEXT("MJDustFilm")) && !FilmMid) { FilmMid = Cast<UMaterialInstanceDynamic>(C->GetMaterial(0)); }
			if (C->ComponentHasTag(TEXT("MJDustArc")) && !ArcMid) { ArcMid = Cast<UMaterialInstanceDynamic>(C->GetMaterial(0)); }
			if (C->ComponentHasTag(TEXT("MJDustSwept")) && !SweptMid) { SweptMid = Cast<UMaterialInstanceDynamic>(C->GetMaterial(0)); }
			if (C->ComponentHasTag(TEXT("MJDustPort")) && !PortMid) { PortMid = Cast<UMaterialInstanceDynamic>(C->GetMaterial(0)); }
		}
		if (!bFilm)
		{
			UStaticMesh* Plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
			UMaterialInterface* DustMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Site/Fx/M_DustWall.M_DustWall"));
			if (Plane && DustMat)
			{
				auto Mid = [this, DustMat]()
				{
					UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(DustMat, this);
					M->SetVectorParameterValue(TEXT("Colour"), FLinearColor(0.45f, 0.26f, 0.14f));
					M->SetScalarParameterValue(TEXT("Opacity"), 0.0f);
					return M;
				};
				FilmMid = Mid();
				ArcMid = Mid();
				SweptMid = Mid();
				PortMid = Mid();
				const FVector Outward = FRotator(MJGarf::WiperPitch, 0.0f, 0.0f).RotateVector(FVector::ForwardVector);
				const FRotator FaceCab = FRotationMatrix::MakeFromZ(-Outward).Rotator();
				const FVector CellScale(CellCm / 100.0f * CellOverlap, CellCm / 100.0f * CellOverlap, 1.0f);
				auto Card = [Plane](AActor* CardOwner, USceneComponent* Parent, const TCHAR* Name, const FVector& At, const FRotator& Face, const FVector& Scale, UMaterialInstanceDynamic* Mat, const TCHAR* Kind)
				{
					UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(CardOwner, Name);
					C->SetMobility(EComponentMobility::Movable);
					C->SetStaticMesh(Plane);
					C->SetMaterial(0, Mat);
					C->SetupAttachment(Parent);
					C->SetRelativeLocationAndRotation(At, Face);
					C->SetRelativeScale3D(Scale);
					C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
					C->SetCastShadow(false);
					C->SetVisibleInRayTracing(false);
					C->bAffectDistanceFieldLighting = false;
					C->SetAffectDynamicIndirectLighting(false);
					C->ComponentTags.Add(Kind);
					C->RegisterComponent();
					return C;
				};
				// The two windscreens, corners measured on GarfTruck_concept3_split.glb (mesh space, cm).
				const FVector Left[4] = { FVector(214.6f, -66.1f, 205.8f), FVector(216.6f, -5.5f, 209.1f), FVector(173.4f, -87.2f, 240.7f), FVector(200.0f, -5.5f, 244.9f) };
				const FVector Right[4] = { FVector(213.9f, 66.1f, 205.8f), FVector(217.8f, 5.5f, 209.1f), FVector(171.3f, 87.2f, 240.7f), FVector(198.5f, 5.5f, 244.9f) };
				const FVector* Panes[2] = { Left, Right };
				int32 n = 0;
				for (int32 Pane = 0; Pane < 2; ++Pane)
				{
					for (int32 Y = 0; Y < Across; ++Y)
					{
						for (int32 Z = 0; Z < UpCount; ++Z)
						{
							const float U = (Y + 0.5f) / Across, V = (Z + 0.5f) / UpCount;
							const FVector Bottom = FMath::Lerp(Panes[Pane][0], Panes[Pane][1], U);
							const FVector Top = FMath::Lerp(Panes[Pane][2], Panes[Pane][3], U);
							const FVector At = FMath::Lerp(Bottom, Top, V) + Outward * FilmLift;
							Card(this, Mesh, *FString::Printf(TEXT("DustPane%d"), n++), At, FaceCab, CellScale, FilmMid, TEXT("MJDustPane"));
						}
					}
				}
				// One hidden card carries each shared material, so a later frame can find it. The panes start on the film.
				Card(this, Mesh, TEXT("DustFilmHold"), FVector(200.0f, 0.0f, 218.0f), FaceCab, FVector(0.01f), FilmMid, TEXT("MJDustFilm"))->SetHiddenInGame(true);
				Card(this, Mesh, TEXT("DustArcHold"), FVector(200.0f, 0.0f, 220.0f), FaceCab, FVector(0.01f), ArcMid, TEXT("MJDustArc"))->SetHiddenInGame(true);
				Card(this, Mesh, TEXT("DustSweptHold"), FVector(200.0f, 0.0f, 222.0f), FaceCab, FVector(0.01f), SweptMid, TEXT("MJDustSwept"))->SetHiddenInGame(true);
				const FVector PortScale(0.10f, 0.10f, 1.0f);
				auto Port = [&](USceneComponent* Parent, const TCHAR* Name, const FVector& At, const FVector& Inward)
				{
					Card(this, Parent, Name, At, FRotationMatrix::MakeFromZ(Inward).Rotator(), PortScale, PortMid, TEXT("MJDustPort"));
				};
				// Rear side portholes on the glass mesh, and the door portholes in each door's frame. Less dust, never wiped.
				Port(Mesh, TEXT("DustRearL"), FVector(68.0f, -85.6f, 226.5f), FVector(0.0f, 1.0f, 0.0f));
				Port(Mesh, TEXT("DustRearR"), FVector(68.0f, 85.6f, 226.5f), FVector(0.0f, -1.0f, 0.0f));
				if (Doors.Num() >= 2)
				{
					Port(Doors[0], TEXT("DustDoorL"), FVector(-33.0f, 1.5f, 68.0f), FVector(0.0f, 1.0f, 0.0f));
					Port(Doors[1], TEXT("DustDoorR"), FVector(-33.0f, -1.5f, 68.0f), FVector(0.0f, -1.0f, 0.0f));
				}
				UE_LOG(LogMJ, Log, TEXT("GarfTruck: dust film on the windscreen (%d cards), portholes lighter"), n);
			}
			else
			{
				static bool bWarned = false;
				if (!bWarned) { bWarned = true; UE_LOG(LogMJ, Warning, TEXT("GarfTruck: dust film skipped, plane or M_DustWall missing")); }
			}
		}
		if (FilmMid && ArcMid && SweptMid && PortMid)
		{
			auto Op = [](float Dust) { return FMath::Clamp(Dust * FilmGain, 0.0f, 0.92f); };
			FilmMid->SetScalarParameterValue(TEXT("Opacity"), Op(DustOnGlass));
			PortMid->SetScalarParameterValue(TEXT("Opacity"), Op(DustOnGlass) * PortOf);
			ArcMid->SetScalarParameterValue(TEXT("Opacity"), Op(Wiper == EMJWiper::Up ? CleanBefore : DustWiped));
			SweptMid->SetScalarParameterValue(TEXT("Opacity"), Op(Wiper == EMJWiper::Parked ? DustWiped : CleanAfter));
			const FVector Outward = FRotator(MJGarf::WiperPitch, 0.0f, 0.0f).RotateVector(FVector::ForwardVector);
			const FVector UpGlass = FRotator(MJGarf::WiperPitch, 0.0f, 0.0f).RotateVector(FVector::UpVector);
			const float Blade = MJGarf::WiperParkDeg - SweepDeg * Swing;
			for (UStaticMeshComponent* C : Meshes)
			{
				if (!C || !C->ComponentHasTag(TEXT("MJDustPane"))) { continue; }
				// Cards spawned after the pane came out would otherwise sit in the hole until the next ShowPane.
				if (bGlassOut) { C->SetVisibility(false); continue; }
				if (!C->IsVisible()) { C->SetVisibility(true); }
				const FVector At = C->GetRelativeLocation();
				const bool bLeft = At.Y < 0.0f;
				const FVector Pivot(MJGarf::WiperPivot.X, (bLeft ? -1.0f : 1.0f) * MJGarf::WiperPivot.Y, MJGarf::WiperPivot.Z);
				const FVector Rel = At - Pivot;
				const float U = FVector::DotProduct(Rel, FVector::RightVector);
				const float V = FVector::DotProduct(Rel, UpGlass);
				const float Radius = FMath::Sqrt(U * U + V * V);
				const float CellAngle = FMath::RadiansToDegrees(FMath::Atan2(bLeft ? -U : U, V));
				const bool bIn = Radius >= DustRin && Radius <= DustRout && CellAngle >= -(SweepDeg - MJGarf::WiperParkDeg) && CellAngle <= MJGarf::WiperParkDeg;
				const bool bPassed = bIn && (Wiper != EMJWiper::Up || CellAngle >= Blade);
				UMaterialInterface* Use = !bIn ? FilmMid : (bPassed ? SweptMid : ArcMid);
				if (C->GetMaterial(0) != Use) { C->SetMaterial(0, Use); }
			}
		}
	}

	if (GlassMaterial)
	{
		const bool bStroke = Wiper != EMJWiper::Parked;
		GlassMaterial->SetScalarParameterValue(TEXT("Dust"), DustOnGlass);
		GlassMaterial->SetScalarParameterValue(TEXT("CleanOld"), bStroke ? CleanBefore : DustWiped);
		GlassMaterial->SetScalarParameterValue(TEXT("CleanNew"), bStroke ? CleanAfter : DustWiped);
		GlassMaterial->SetScalarParameterValue(TEXT("Swept"), Wiper == EMJWiper::Up ? Swing : 1.0f);
	}

	// The first time the glass gets dirty with Elias at the wheel, looking through it: which key wipes it.
	if (!bWiperHinted && TruckState == EMJTruckState::Driven && TruckView == EMJTruckView::Cab && DustOnGlass >= HintAt)
	{
		bWiperHinted = true;
		if (Game) { if (AMJHUD* Hud = Game->Hud()) { Hud->Toast(MJ::TF(TEXT("hud.truck.wipers"), { MJ::KeyLabel(TEXT("Wipers")) })); } }
	}
}

UCameraComponent* AMJTruck::ViewCamera() const
{
	return TruckView == EMJTruckView::Nose ? NoseCamera.Get() : (TruckView == EMJTruckView::Rear ? RearCamera.Get() : Camera.Get());
}
