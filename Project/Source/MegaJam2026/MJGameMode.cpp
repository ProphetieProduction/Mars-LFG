#include "MJGameMode.h"
#include "HAL/IConsoleManager.h"
#include "MJTracks.h"
#include "MJCore.h"
#include "MJAudio.h"
#include "MJPlayer.h"
#include "MJUi.h"
#include "MJUserSettings.h"
#include "MJWorld.h"
#include "MJStones.h"
#include "MJRockBake.h"
#include "MJAgency.h"
#include "MJCityAudit.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "LandscapeProxy.h"
#include "Components/DecalComponent.h"
#include "Engine/DecalActor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace MJSuitAir
{
	constexpr float Full = 100.0f;
	constexpr float RechargePerSecond = 0.8f; // what the closed cab already put back; a pressurised room does the same
	constexpr float CalmPerSecond = 0.07f;    // outside, before the storm, the effort and the mode
	constexpr float EffortWeight = 1.6f;      // a hard breath multiplies the calm rate by 1 + this
}

// ---------------------------------------------------------------------------------------------

void UMJGameInstance::Init()
{
	Super::Init();
	bTestMode = FParse::Param(FCommandLine::Get(), TEXT("MJTest"));
	bAutoRun = FParse::Param(FCommandLine::Get(), TEXT("MJAuto"));
	bSkipMenu = FParse::Param(FCommandLine::Get(), TEXT("MJSkipMenu"));
	if (bAutoRun)
	{
		bTestMode = true;
		FParse::Value(FCommandLine::Get(), TEXT("MJAutoStep="), AutoStep);
	}
	// Tests never write to the player's saves.
	MJSaves::UseTestSlots(bTestMode);
	GAreScreenMessagesEnabled = false; // no engine debug text over the game
	MJ::LoadTexts();
	MJ::LoadInput();
	if (UMJUserSettings* Settings = UMJUserSettings::Get())
	{
		Settings->ApplyCustom();
	}
	UE_LOG(LogMJ, Log, TEXT("Game instance ready (test mode: %s, auto run: %s)"), bTestMode ? TEXT("on") : TEXT("off"), bAutoRun ? TEXT("on") : TEXT("off"));
}

// ---------------------------------------------------------------------------------------------

AMJGameMode::AMJGameMode()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bTickEvenWhenPaused = true;
	DefaultPawnClass = AMJCharacter::StaticClass();
	PlayerControllerClass = AMJPlayerController::StaticClass();
	HUDClass = AMJHUD::StaticClass();
}

AMJHUD* AMJGameMode::Hud() const
{
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	return PC ? Cast<AMJHUD>(PC->GetHUD()) : nullptr;
}

AMJPlayerController* AMJGameMode::Player() const
{
	return Cast<AMJPlayerController>(GetWorld()->GetFirstPlayerController());
}

AMJCharacter* AMJGameMode::Body() const
{
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	return PC ? Cast<AMJCharacter>(PC->GetPawn()) : nullptr;
}

bool AMJGameMode::IsTestMode() const
{
	const UMJGameInstance* Instance = GetGameInstance<UMJGameInstance>();
	return Instance && Instance->bTestMode;
}

bool AMJGameMode::ForceSuitDrain() const
{
	// Section 33a: the test modes (-MJTest, -MJAuto) skip the air's consumption; -MJDrain puts it back so a scripted run can watch it fall.
	static const bool bForce = FParse::Param(FCommandLine::Get(), TEXT("MJDrain"));
	return bForce;
}

AMJThing* AMJGameMode::Thing(FName Id) const
{
	const TObjectPtr<AMJThing>* Found = Things.Find(Id);
	return Found ? Found->Get() : nullptr;
}

void AMJGameMode::SetApp(EMJApp Next)
{
	if (Next == AppState)
	{
		return;
	}
	UE_LOG(LogMJ, Log, TEXT("App: %d -> %d"), (int32)AppState, (int32)Next);
	AppState = Next;
	StateTime = 0.0f;
	if (Next == EMJApp::Departure) { bOrbitReached = false; }
}

// ---------------------------------------------------------------------------------------------
// Building the world

void AMJGameMode::BeginPlay()
{
	Super::BeginPlay();
	UE_LOG(LogMJ, Log, TEXT("Mars LFG version %s"), *MJ::Version());
	UE_LOG(LogMJ, Log, TEXT("Saves in %s"), *MJSaves::Folder());
	Mission = NewObject<UMJMission>(this);
	Mission->OnObjectiveChanged.AddUObject(this, &AMJGameMode::OnObjective);

	BuildEnvironment();
	for (TActorIterator<ALandscapeProxy> It(GetWorld()); It; ++It)
	{
		Ground = *It;
		break;
	}
	UE_LOG(LogMJ, Log, TEXT("Ground: %s"), Ground ? *Ground->GetName() : TEXT("none, the map has no landscape"));
	BuildSite();

	if (AMJCharacter* Pawn = Body())
	{
		Pawn->SetActorHiddenInGame(true);
		Pawn->SetActorEnableCollision(false);
		Pawn->GetCharacterMovement()->DisableMovement();
	}

	UMJGameInstance* Instance = GetGameInstance<UMJGameInstance>();
	const EMJPending Pending = Instance ? Instance->Pending : EMJPending::Menu;
	if (Instance)
	{
		Instance->Pending = EMJPending::Menu;
	}
	if (Pending == EMJPending::LoadSlot)
	{
		if (const UMJSave* Save = MJSaves::Load(Instance->PendingSlot))
		{
			if (AMJHUD* H = Hud()) { H->SetFade(1.0f); }
			ApplySave(Save);
			StartPlaying(true);
			return;
		}
	}
	// At launch only (not on a return to the menu): the studio ident and the ad, then the menu. Never in the scripted
	// runs, straight-into-a-game launches or Play In Editor (there: console mj.Intro); -MJIntro forces it, -MJNoIntro skips it.
	static bool bIntroPlayed = false;
	const bool bTool = Instance && (Instance->bAutoRun || Instance->bSkipMenu);
	const bool bWantIntro = FParse::Param(FCommandLine::Get(), TEXT("MJIntro")) || (!bTool && !GIsEditor && !FParse::Param(FCommandLine::Get(), TEXT("MJNoIntro")));
	if (!bIntroPlayed && bWantIntro)
	{
		bIntroPlayed = true;
		StartIntro();
		return;
	}
	bIntroPlayed = true;
	EnterMenu();
	if (Instance && Instance->bSkipMenu && !Instance->bAutoRun)
	{
		Instance->bSkipMenu = false;
		NewGame();
	}
}

void AMJGameMode::BuildEnvironment()
{
	UWorld* World = GetWorld();

	// Sun: low and warm, so the site reads in long shadows.
	Sun = World->SpawnActorDeferred<ADirectionalLight>(ADirectionalLight::StaticClass(), FTransform(FRotator(-30.0f, 62.0f, 0.0f)));
	if (Sun)
	{
		UDirectionalLightComponent* Light = Cast<UDirectionalLightComponent>(Sun->GetLightComponent());
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetIntensity(5.5f);
		Light->SetLightColor(FLinearColor(1.0f, 0.86f, 0.72f));
		Light->SetAtmosphereSunLight(true);
		Light->SetLightSourceAngle(0.35f); // the sun is smaller from Mars
		Light->SetCastShadows(true);
		Light->DynamicShadowDistanceMovableLight = 30000.0f;
		Sun->FinishSpawning(FTransform(FRotator(-30.0f, 62.0f, 0.0f)));
	}

	// Sky: thin air full of fine dust. Little blue scattering, a lot of tan haze.
	if (AActor* Sky = World->SpawnActor<AActor>(AActor::StaticClass()))
	{
		USkyAtmosphereComponent* Atmosphere = NewObject<USkyAtmosphereComponent>(Sky, TEXT("Atmosphere"));
		Sky->SetRootComponent(Atmosphere);
		// Mars (Docs/CIEL-METEO.md, section 2): the dust makes the day sky caramel and rose-beige, and scatters
		// blue light forward, so around a low sun the sky turns blue. Air thinner and higher than Earth's.
		Atmosphere->SetRayleighScatteringScale(0.016f);
		Atmosphere->SetRayleighScattering(FLinearColor(1.0f, 0.6f, 0.4f));
		Atmosphere->SetRayleighExponentialDistribution(11.0f);
		Atmosphere->SetMieScatteringScale(0.015f);
		Atmosphere->SetMieScattering(FLinearColor(0.5f, 0.66f, 1.0f));
		Atmosphere->SetMieAbsorptionScale(0.01f);
		Atmosphere->SetMieAbsorption(FLinearColor(0.2f, 0.42f, 0.8f));
		Atmosphere->SetMieAnisotropy(0.88f);
		Atmosphere->SetMieExponentialDistribution(3.0f);
		Atmosphere->SetOtherAbsorptionScale(0.0f);
		Atmosphere->RegisterComponent();
	}

	SkyLight = World->SpawnActorDeferred<ASkyLight>(ASkyLight::StaticClass(), FTransform::Identity);
	if (SkyLight)
	{
		USkyLightComponent* Light = SkyLight->GetLightComponent();
		Light->SetMobility(EComponentMobility::Movable);
		Light->bRealTimeCapture = true;
		Light->SetIntensity(2.6f);
		SkyLight->FinishSpawning(FTransform::Identity);
		Light->RecaptureSky();
	}

	// Ground bounce: a soft, shadowless fill from below the horizon line, so shaded sides keep their detail.
	FillLight = World->SpawnActorDeferred<ADirectionalLight>(ADirectionalLight::StaticClass(), FTransform(FRotator(18.0f, 242.0f, 0.0f)));
	if (ADirectionalLight* Fill = FillLight)
	{
		ULightComponent* Light = Fill->GetLightComponent();
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetIntensity(1.9f);
		Light->SetLightColor(FLinearColor(1.0f, 0.62f, 0.42f));
		Light->SetCastShadows(false);
		Fill->FinishSpawning(FTransform(FRotator(18.0f, 242.0f, 0.0f)));
	}

	// Starlight: a faint, shadowless light from above for the night.
	NightLight = World->SpawnActorDeferred<ADirectionalLight>(ADirectionalLight::StaticClass(), FTransform(FRotator(-80.0f, 120.0f, 0.0f)));
	if (NightLight)
	{
		ULightComponent* Light = NightLight->GetLightComponent();
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetIntensity(0.0f);
		Light->SetLightColor(FLinearColor(0.55f, 0.66f, 1.0f));
		Light->SetCastShadows(false);
		NightLight->FinishSpawning(FTransform(FRotator(-80.0f, 120.0f, 0.0f)));
	}

	Fog = World->SpawnActor<AExponentialHeightFog>();
	if (Fog)
	{
		UExponentialHeightFogComponent* Haze = Fog->GetComponent();
		Haze->SetFogDensity(0.012f);
		Haze->SetFogHeightFalloff(0.06f);
		Haze->SetFogInscatteringColor(FLinearColor(0.62f, 0.38f, 0.24f));
		Haze->SetStartDistance(1500.0f);
		Haze->SetFogMaxOpacity(0.85f);
	}

	Grade = World->SpawnActor<APostProcessVolume>();
	if (APostProcessVolume* Post = Grade)
	{
		Post->bUnbound = true;
		FPostProcessSettings& S = Post->Settings;
		S.bOverride_AutoExposureMinBrightness = true; S.AutoExposureMinBrightness = 0.45f;
		S.bOverride_AutoExposureMaxBrightness = true; S.AutoExposureMaxBrightness = 2.2f;
		S.bOverride_AutoExposureBias = true; S.AutoExposureBias = 0.3f;
		S.bOverride_BloomIntensity = true; S.BloomIntensity = 0.35f;
		S.bOverride_VignetteIntensity = true; S.VignetteIntensity = 0.38f;
		S.bOverride_ColorSaturation = true; S.ColorSaturation = FVector4(1.04f, 1.0f, 0.98f, 1.0f);
		S.bOverride_ColorContrast = true; S.ColorContrast = FVector4(1.05f, 1.05f, 1.05f, 1.0f);
		S.bOverride_FilmToe = true; S.FilmToe = 0.6f;
		S.bOverride_MotionBlurAmount = true; S.MotionBlurAmount = 0.0f;
		// Driven by the storm in ApplySky (pass 0.65b); these are the clear-weather values.
		S.bOverride_FilmGrainIntensity = true; S.FilmGrainIntensity = 0.0f;
	}
	BuildStars();
	ApplySky();
}

UStaticMesh* AMJGameMode::FindMesh(const FString& Name) const
{
	// A flat name is /Game/Site/Meshes/SM_WreckBottom.SM_WreckBottom.
	// A subfolder name (335/SM_Quarters_v2) must not repeat the folder after the dot.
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
	UStaticMesh* Found = LoadObject<UStaticMesh>(nullptr, *Path, nullptr, LOAD_NoWarn);
	if (!Found)
	{
		UE_LOG(LogMJ, Error, TEXT("Mesh not found: %s"), *Path);
	}
	return Found;
}

AMJThing* AMJGameMode::SpawnThing(FName Id, const FString& MeshName, const FTransform& Transform)
{
	AMJThing* NewThing = GetWorld()->SpawnActor<AMJThing>(AMJThing::StaticClass(), Transform);
	if (NewThing)
	{
		NewThing->Id = Id;
		NewThing->Mesh->SetRelativeRotation(FRotator(0.0f, MeshYaw, 0.0f));
		// An empty name keeps the slot (the actor, the id) and draws nothing. FindMesh would log a miss.
		if (!MeshName.IsEmpty())
		{
			NewThing->Mesh->SetStaticMesh(FindMesh(MeshName));
		}
		NewThing->SetActorScale3D(Transform.GetScale3D());
		Things.Add(Id, NewThing);
	}
	return NewThing;
}

float AMJGameMode::GroundZ(const FVector& At) const
{
	if (Ground)
	{
		FHitResult Hit;
		FCollisionQueryParams Params(TEXT("MJGround"), true);
		if (Ground->ActorLineTraceSingle(Hit, FVector(At.X, At.Y, 40000.0f), FVector(At.X, At.Y, -40000.0f), ECC_WorldStatic, Params))
		{
			return Hit.ImpactPoint.Z;
		}
	}
	return 0.0f;
}

void AMJGameMode::BuildSite()
{
	LoadExchanges();
	LoadMusic();
	Fx = GetWorld()->SpawnActor<AMJFx>();
	Stones = GetWorld()->SpawnActor<AMJStones>();
	Tracks = NewObject<UMJTracks>(this);
	Tracks->Start(GetWorld());
	const TSharedPtr<FJsonObject> Site = MJ::ReadJsonFile(MJ::DataDir() / TEXT("Site.json"));
	if (!Site.IsValid())
	{
		return;
	}
	MeshYaw = Site->GetNumberField(TEXT("meshYaw"));

	// Offsets are written in the asset's own frame, in metres: x forward, y left, z up.
	auto LocalOffset = [](const TSharedPtr<FJsonObject>& Obj)
	{
		return FVector(Obj->GetNumberField(TEXT("lx")) * 100.0, -Obj->GetNumberField(TEXT("ly")) * 100.0, Obj->GetNumberField(TEXT("lz")) * 100.0);
	};

	const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
	if (Site->TryGetArrayField(TEXT("things"), List))
	{
		for (const TSharedPtr<FJsonValue>& Value : *List)
		{
			const TSharedPtr<FJsonObject> Obj = Value->AsObject();
			const FName Id(*Obj->GetStringField(TEXT("id")));
			FString MeshName;
			Obj->TryGetStringField(TEXT("mesh"), MeshName);
			// meshFrom names one entry of meshPaths, so a future portal or battery mesh is one string.
			FString MeshFrom;
			if (Obj->TryGetStringField(TEXT("meshFrom"), MeshFrom) && !MeshFrom.IsEmpty())
			{
				const TSharedPtr<FJsonObject>* Paths = nullptr;
				FString Resolved;
				if (Site->TryGetObjectField(TEXT("meshPaths"), Paths) && (*Paths)->TryGetStringField(MeshFrom, Resolved))
				{
					MeshName = Resolved;
				}
			}
			double Scale = 1.0;
			Obj->TryGetNumberField(TEXT("scale"), Scale);

			FTransform Transform;
			FString ParentId;
			if (Obj->TryGetStringField(TEXT("parent"), ParentId) && Thing(*ParentId))
			{
				const FTransform Parent = Thing(*ParentId)->GetActorTransform();
				double LocalYaw = 0.0;
				Obj->TryGetNumberField(TEXT("yaw"), LocalYaw);
				Transform = FTransform(FRotator(0.0f, LocalYaw, 0.0f), LocalOffset(Obj)) * Parent;
				bool bGround = false;
				if (Obj->TryGetBoolField(TEXT("ground"), bGround) && bGround)
				{
					// Placed relative to its parent, but resting on the ground.
					FVector Location = Transform.GetLocation();
					Location.Z = GroundZ(Location) + Obj->GetNumberField(TEXT("lz")) * 100.0;
					double Pitch = 0.0;
					Obj->TryGetNumberField(TEXT("pitch"), Pitch);
					Transform = FTransform(FRotator(Pitch, Transform.Rotator().Yaw, 0.0f), Location);
				}
			}
			else
			{
				FVector Location(Obj->GetNumberField(TEXT("x")) * 100.0, Obj->GetNumberField(TEXT("y")) * 100.0, 0.0);
				double Z = 0.0, Yaw = 0.0, Pitch = 0.0, Roll = 0.0;
				Obj->TryGetNumberField(TEXT("z"), Z);
				Obj->TryGetNumberField(TEXT("yaw"), Yaw);
				Obj->TryGetNumberField(TEXT("pitch"), Pitch);
				Obj->TryGetNumberField(TEXT("roll"), Roll);
				bool bGround = true;
				Obj->TryGetBoolField(TEXT("ground"), bGround);
				Location.Z = (bGround ? GroundZ(Location) : 0.0f) + Z * 100.0;
				Transform = FTransform(FRotator(Pitch, Yaw, Roll), Location);
			}
			Transform.SetScale3D(FVector(Scale));

			// Half buried: the thing sits lower and askew until it is dug out; where it will rest is kept.
			double Bury = 0.0, Tilt = 0.0;
			if (Obj->TryGetNumberField(TEXT("bury"), Bury))
			{
				Obj->TryGetNumberField(TEXT("tilt"), Tilt);
				Unburied.Add(Id, Transform);
				Transform.AddToTranslation(FVector(0.0, 0.0, -Bury * 100.0));
				Transform.ConcatenateRotation(FRotator(Tilt, 0.0f, Tilt * 0.6f).Quaternion());
			}

			if (Id == TEXT("Truck"))
			{
				Truck = GetWorld()->SpawnActor<AMJTruck>(AMJTruck::StaticClass(), FTransform(Transform.GetRotation(), Transform.GetLocation() + FVector(0, 0, 130.0f)));
				if (Truck)
				{
					Truck->Mesh->SetStaticMesh(FindMesh(MeshName));
					Truck->Mesh->SetRelativeRotation(FRotator(0.0f, MeshYaw, 0.0f));
					Truck->SnapToGround();
				}
				continue;
			}
			// The eight tunnel mouths are gold blueprints. A tunnel kit claims one parcel; they are not solid stands.
			if (Id.ToString().StartsWith(TEXT("City_TB-")))
			{
				continue;
			}
			SpawnThing(Id, MeshName, Transform);

			// Section 30: a place that holds air behind its own door ("sealed": door id, inside radius and height, metres).
			const TSharedPtr<FJsonObject>* SealedObj = nullptr;
			if (Obj->TryGetObjectField(TEXT("sealed"), SealedObj) && SealedObj && SealedObj->IsValid())
			{
				FMJSealed Place;
				Place.Place = Id;
				Place.Door = FName(*(*SealedObj)->GetStringField(TEXT("door")));
				Place.Radius = (*SealedObj)->GetNumberField(TEXT("radius")) * 100.0f;
				Place.Height = (*SealedObj)->GetNumberField(TEXT("height")) * 100.0f;
				Sealed.Add(Place);
			}
		}
	}

	// Roles.
	auto Assign = [this](const TCHAR* Id, EMJThing Kind, int32 Index, float Hold, bool bUsable)
	{
		if (AMJThing* T = Thing(Id))
		{
			T->Kind = Kind; T->Index = Index; T->HoldSeconds = Hold; T->bUsable = bUsable;
		}
	};
	const FLinearColor Warm(1.0f, 0.86f, 0.62f);
	Assign(TEXT("Capsule"), EMJThing::Recharge, 0, 2.0f, true);
	if (AMJThing* Capsule = Thing(TEXT("Capsule")))
	{
		// Cabin light.
		Capsule->SetLamp(true, FLinearColor(1.0f, 0.93f, 0.82f), FVector(0.0f, 0.0f, 337.0f), 900.0f, 420.0f); // R2: the nose's floor is 1 m up
	}
	Assign(TEXT("Hatch"), EMJThing::Hatch, 0, 0.0f, true);
	Assign(TEXT("CapsuleChair"), EMJThing::Seat, 0, 0.0f, true);
	Assign(TEXT("CapsuleBunk"), EMJThing::Seat, 1, 0.0f, true);
	Assign(TEXT("Panel"), EMJThing::Panel, 0, 2.5f, true);
	for (int32 i = 0; i < 4; ++i)
	{
		Assign(*FString::Printf(TEXT("Gear_%s"), MJIds::Gear[i]), EMJThing::Gear, i, 0.0f, true);
	}
	Assign(TEXT("HelmetLamp"), EMJThing::Lamp, 0, 0.0f, true);
	for (int32 i = 0; i < 3; ++i)
	{
		Assign(*FString::Printf(TEXT("Cassette%d"), i + 1), EMJThing::Cassette, i, 0.0f, true);
	}
	Assign(TEXT("Probe2028"), EMJThing::Memorial, 0, 0.0f, true);
	Assign(TEXT("BuriedPanels"), EMJThing::BuriedPanels, 0, 4.0f, true);
	UStaticMesh* DrillHead = FindMesh(TEXT("SM_DrillHead"));
	double SpinnerZ = 5.6;
	Site->TryGetNumberField(TEXT("drillHeadZ"), SpinnerZ);
	for (int32 i = 0; i < 2; ++i)
	{
		const FString Id = FString::Printf(TEXT("Drill%d"), i + 1);
		Assign(*Id, EMJThing::Drill, i, 3.0f, true);
		if (AMJThing* Drill = Thing(*Id))
		{
			Drill->AddSpinner(DrillHead, FVector(0.0f, 0.0f, SpinnerZ * 100.0));
		}
		Assign(*FString::Printf(TEXT("Refinery%d"), i + 1), EMJThing::Refinery, i, 0.0f, true);
	}
	Assign(TEXT("HubPile"), EMJThing::Pile, 0, 0.0f, true);
	Assign(TEXT("TunnelCrates"), EMJThing::Pile, 1, 0.0f, true);
	BuildHome.SetNum(MJIds::NumBuilds);
	for (int32 i = 0; i < MJIds::NumBuilds; ++i)
	{
		Assign(MJIds::Builds[i].Id, EMJThing::Building, i, 2.0f, false);
		if (AMJThing* Building = Thing(MJIds::Builds[i].Id))
		{
			BuildHome[i] = Building->GetActorTransform();
			Building->SetShown(false);
		}
		Assign(*FString::Printf(TEXT("Kit_%s"), MJIds::Builds[i].Id), EMJThing::Kit, i, 0.0f, true);
	}
	Assign(TEXT("ReturnShip"), EMJThing::ReturnShip, 0, 0.0f, true);
	if (AMJThing* Ship = Thing(TEXT("ReturnShip")))
	{
		ShipBase = Ship->GetActorLocation();
		SpawnShipGround(Ship);
	}
	// Work lights, so the site still reads at night.
	if (AMJThing* Pile = Thing(TEXT("HubPile"))) { Pile->SetLamp(true, Warm, FVector(0.0f, 0.0f, 420.0f), 9000.0f, 2200.0f); }
	if (AMJThing* Cargo = Thing(TEXT("CargoShip"))) { Cargo->SetLamp(true, Warm, FVector(700.0f, 0.0f, 600.0f), 16000.0f, 3200.0f); }
	if (AMJThing* Field = Thing(TEXT("FieldCharger"))) { Field->SetLamp(true, Warm, FVector(0.0f, 0.0f, 380.0f), 5000.0f, 1600.0f); }
	// Section 26: the small loose things lying on their own can be pushed over or tipped. Not the drill control
	// (an objective piece; it now sits on the ground where the ramp used to hold it), not the scenery, the hub kits or the big pieces.
	for (const TPair<FName, TObjectPtr<AMJThing>>& Each : Things)
	{
		AMJThing* T = Each.Value;
		const bool bSmall = T && (T->Kind == EMJThing::Gear || T->Kind == EMJThing::Lamp || T->Kind == EMJThing::Cassette || (T->Kind == EMJThing::Kit && T->Id.ToString().StartsWith(TEXT("Kit_Portable"))));
		if (bSmall && T->Id != TEXT("Gear_DrillControl"))
		{
			T->bLoose = true;
			T->LooseRest = T->GetActorQuat();
		}
	}

	Places = {
		{ TEXT("place.capsule"), TEXT("Capsule") },
		{ TEXT("place.wreck"), TEXT("Wreck") },
		{ TEXT("place.truck"), TEXT("Truck") },
		{ TEXT("place.drill1"), TEXT("Drill1") },
		{ TEXT("place.drill2"), TEXT("Drill2") },
		{ TEXT("place.refinery1"), TEXT("Refinery1") },
		{ TEXT("place.refinery2"), TEXT("Refinery2") },
		{ TEXT("place.fieldcharger"), TEXT("FieldCharger") },
		{ TEXT("place.hub"), TEXT("HubPile") },
		{ TEXT("place.returnship"), TEXT("ReturnShip") },
		{ TEXT("place.tunnel"), TEXT("TunnelCrates") },
	};

	// Player start, inside the capsule.
	const TSharedPtr<FJsonObject>* Start = nullptr;
	if (Site->TryGetObjectField(TEXT("player"), Start) && Thing(TEXT("Capsule")))
	{
		double Yaw = 0.0;
		(*Start)->TryGetNumberField(TEXT("yaw"), Yaw);
		StartTransform = FTransform(FRotator(0.0f, Yaw, 0.0f), LocalOffset(*Start)) * Thing(TEXT("Capsule"))->GetActorTransform();
	}

	auto MakeCamera = [this, Site](const TCHAR* Field) -> ACameraActor*
	{
		const TSharedPtr<FJsonObject>* Cam = nullptr;
		if (!Site->TryGetObjectField(Field, Cam))
		{
			return nullptr;
		}
		FVector From((*Cam)->GetNumberField(TEXT("x")) * 100.0, (*Cam)->GetNumberField(TEXT("y")) * 100.0, 0.0);
		From.Z = GroundZ(From) + (*Cam)->GetNumberField(TEXT("h")) * 100.0;
		FVector To((*Cam)->GetNumberField(TEXT("tx")) * 100.0, (*Cam)->GetNumberField(TEXT("ty")) * 100.0, 0.0);
		To.Z = GroundZ(To) + (*Cam)->GetNumberField(TEXT("th")) * 100.0;
		ACameraActor* Camera = GetWorld()->SpawnActor<ACameraActor>(From, (To - From).Rotation());
		if (Camera)
		{
			double Fov = 60.0;
			(*Cam)->TryGetNumberField(TEXT("fov"), Fov);
			Camera->GetCameraComponent()->SetFieldOfView(Fov);
			Camera->GetCameraComponent()->bConstrainAspectRatio = false;
		}
		return Camera;
	};
	MenuCamera = MakeCamera(TEXT("menuCamera"));
	CineCamera = MakeCamera(TEXT("cineCamera"));
	if (MenuCamera)
	{
		MenuCameraBase = MenuCamera->GetActorTransform();
	}

	// 3.35: the rocks are the frozen drop in Content/Data/Rocks_baked.json, one HISM per mesh, no physics at load.
	RockField = GetWorld()->SpawnActor<AActor>();
	if (RockField) { MJPlaceBakedRocks(GetWorld(), RockField, ObstacleList); }
	RockObstacles = ObstacleList.Num();
	BuildOps();
	RefreshObstacles();
	EnsureQuartersSeal();
	SpawnCityPlan(Site);
	UE_LOG(LogMJ, Log, TEXT("Site built: %d thing(s), %d robot(s), %d obstacle(s)"), Things.Num(), Robots.Num(), ObstacleList.Num());
}

/** Whole rocks and the broken/chip pieces imported beside them. Missing files are skipped. */
static void MJRockNames(TArray<FString>& Out)
{
	static const TCHAR* Whole[] = {
		TEXT("SM_Rock_A"), TEXT("SM_Rock_B"), TEXT("SM_Rock_C"),
		TEXT("SM_Rock_Block"), TEXT("SM_Rock_Boulder"), TEXT("SM_Rock_Layered"),
		TEXT("SM_Rock_Slab"), TEXT("SM_Rock_Pebble"), TEXT("SM_Rock_Shard"), TEXT("SM_Rock_Ventifact"),
	};
	for (const TCHAR* Name : Whole)
	{
		Out.Add(Name);
	}
	// Fractured set: three broken pieces each; C and Boulder also have a third chip. Pebble, Shard and Ventifact were not fractured.
	static const TCHAR* Bases[] = { TEXT("A"), TEXT("B"), TEXT("C"), TEXT("Block"), TEXT("Boulder"), TEXT("Layered"), TEXT("Slab") };
	for (const TCHAR* Base : Bases)
	{
		for (int32 i = 1; i <= 3; ++i)
		{
			const TCHAR* N = i == 1 ? TEXT("01") : (i == 2 ? TEXT("02") : TEXT("03"));
			Out.Add(FString::Printf(TEXT("SM_Rock_%s_Broken_%s"), Base, N));
		}
		const int32 Chips = (FCString::Strcmp(Base, TEXT("C")) == 0 || FCString::Strcmp(Base, TEXT("Boulder")) == 0) ? 3 : 2;
		for (int32 i = 1; i <= Chips; ++i)
		{
			const TCHAR* N = i == 1 ? TEXT("01") : (i == 2 ? TEXT("02") : TEXT("03"));
			Out.Add(FString::Printf(TEXT("SM_Rock_%s_Chip_%s"), Base, N));
		}
	}
}

void AMJGameMode::ScatterRocks(const TSharedPtr<FJsonObject>& Config)
{
	RockField = GetWorld()->SpawnActor<AActor>(AActor::StaticClass());
	if (!RockField)
	{
		return;
	}
	USceneComponent* Root = NewObject<USceneComponent>(RockField, TEXT("Root"));
	Root->SetMobility(EComponentMobility::Static);
	RockField->SetRootComponent(Root);
	Root->RegisterComponent();

	// Same three sizes as before (small is driven over, mid and big get a skirt). The new shapes only add variety inside a size.
	struct FFieldRock { UStaticMesh* Mesh = nullptr; int32 Class = 0; };
	TArray<FFieldRock> Fields;
	TArray<int32> ByClass[3];
	TArray<FString> Names;
	MJRockNames(Names);
	for (const FString& Name : Names)
	{
		UStaticMesh* RockMesh = LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("/Game/Site/Meshes/%s.%s"), *Name, *Name), nullptr, LOAD_NoWarn);
		if (!RockMesh)
		{
			continue;
		}
		const float Span = 2.0f * RockMesh->GetBounds().BoxExtent.GetMax();
		const int32 Class = Span < 130.0f ? 0 : (Span < 200.0f ? 1 : 2);
		ByClass[Class].Add(Fields.Add({ RockMesh, Class }));
	}
	if (Fields.Num() == 0)
	{
		return;
	}
	UE_LOG(LogMJ, Log, TEXT("Rock meshes: %d (%d small, %d mid, %d big)"), Fields.Num(), ByClass[0].Num(), ByClass[1].Num(), ByClass[2].Num());

	// Keep the working areas and the straight runs between them clear.
	TArray<FVector> Clear;
	for (const auto& Pair : Things)
	{
		Clear.Add(Pair.Value->GetActorLocation());
	}
	if (Truck) { Clear.Add(Truck->GetActorLocation()); }

	FRandomStream Random((int32)Config->GetNumberField(TEXT("seed")));
	const int32 Count = (int32)Config->GetNumberField(TEXT("count"));
	const float Outer = Config->GetNumberField(TEXT("outer")) * 100.0f;
	const float ClearRadius = Config->GetNumberField(TEXT("clear")) * 100.0f;
	int32 Placed = 0;
	for (int32 Try = 0; Try < Count * 6 && Placed < Count; ++Try)
	{
		const float Angle = Random.FRandRange(0.0f, 2.0f * PI);
		const float Radius = Outer * FMath::Sqrt(Random.FRand());
		FVector At(FMath::Cos(Angle) * Radius, FMath::Sin(Angle) * Radius, 0.0f);
		bool bFree = true;
		for (const FVector& Spot : Clear)
		{
			if (FVector::DistSquared2D(Spot, At) < FMath::Square(ClearRadius)) { bFree = false; break; }
		}
		if (!bFree)
		{
			continue;
		}
		// Mostly small stones, a few big ones. Which shape inside that size comes from Pick, so the positions stay on this stream.
		const float Pick = Random.FRand();
		const int32 SizeClass = Pick < 0.55f ? 0 : (Pick < 0.88f ? 1 : 2);
		int32 PoolClass = SizeClass;
		if (ByClass[PoolClass].Num() == 0)
		{
			PoolClass = ByClass[0].Num() > 0 ? 0 : (ByClass[1].Num() > 0 ? 1 : 2);
		}
		const TArray<int32>& Pool = ByClass[PoolClass];
		const int32 Variant = FMath::Clamp((int32)(FMath::Frac(Pick * 12.9898f) * (float)Pool.Num()), 0, Pool.Num() - 1);
		const int32 Which = Pool[Variant];
		const float Scale = Random.FRandRange(0.5f, 1.5f);
		const FRotator Rotation(Random.FRandRange(-8.0f, 8.0f), Random.FRandRange(0.0f, 360.0f), Random.FRandRange(-8.0f, 8.0f));
		// Seat the rock: look at the ground under the rim of its base, once tilted, and lower it until the
		// highest point of that rim is in the sand, then a little more. A rock no longer shows daylight under one side.
		{
			const FBoxSphereBounds Bounds = Fields[Which].Mesh->GetBounds();
			const FVector Lo = Bounds.Origin - Bounds.BoxExtent;
			const FTransform Pose(Rotation, FVector(At.X, At.Y, 0.0f), FVector(Scale));
			float Lift = -BIG_NUMBER;
			for (int32 k = 0; k < 10; ++k)
			{
				const float A = 2.0f * PI * k / 10.0f;
				const FVector Rim = Pose.TransformPosition(FVector(Bounds.Origin.X + 0.8f * Bounds.BoxExtent.X * FMath::Cos(A),
					Bounds.Origin.Y + 0.8f * Bounds.BoxExtent.Y * FMath::Sin(A), Lo.Z));
				Lift = FMath::Max(Lift, Rim.Z - GroundZ(Rim));
			}
			At.Z = -Lift - 0.08f * Bounds.BoxExtent.Z * 2.0f * Scale;
		}
		UStaticMeshComponent* Rock = NewObject<UStaticMeshComponent>(RockField);
		Rock->SetStaticMesh(Fields[Which].Mesh);
		Rock->SetMobility(EComponentMobility::Static);
		Rock->SetCollisionProfileName(TEXT("BlockAll"));
		Rock->SetupAttachment(Root);
		Rock->SetWorldTransform(FTransform(Rotation, At, FVector(Scale)));
		Rock->RegisterComponent();
		if (SizeClass >= 1)
		{
			// The big rocks and the mid-sized ones. Pebbles are driven over. This is a skirt, not a mesh fit.
			const float Skirt = (SizeClass == 2 ? 150.0f : 90.0f) * Scale;
			ObstacleList.Add(FVector(At.X, At.Y, Skirt));
		}
		++Placed;
	}
	UE_LOG(LogMJ, Log, TEXT("Rocks placed: %d"), Placed);
}

// ---------------------------------------------------------------------------------------------
// Application flow

void AMJGameMode::EnterMenu()
{
	SetApp(EMJApp::MainMenu);
	if (AMJPlayerController* PC = Player())
	{
		PC->SetMode(EMJPlayerMode::None);
		if (MenuCamera) { PC->SetViewTarget(MenuCamera); }
	}
	StopMood(1.0f);
	if (UMJAudio* Audio = UMJAudio::Get(this))
	{
		if (bRadioOn) { Audio->StopLoop(TEXT("Radio"), 1.0f); bRadioOn = false; RadioCue = NAME_None; }
		Audio->StartLoop(MusicFor(TEXT("title"), TEXT("A_Music_Menu")), EMJBus::Music, 0.9f, nullptr, TEXT("A_Music_Menu"));
		Audio->StartLoop(TEXT("A_Amb_Mars"), EMJBus::Ambience, 0.35f);
	}
	if (AMJHUD* H = Hud())
	{
		H->SetHudVisible(false);
		H->OpenMain();
		H->FadeTo(0.0f, 1.2f);
	}
}

void AMJGameMode::StartIntro()
{
	AMJHUD* H = Hud();
	if (!H)
	{
		EnterMenu();
		return;
	}
	SetApp(EMJApp::Intro);
	if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->StopAllLoops(); }
	H->CloseAll();
	H->SetHudVisible(false);
	H->SetFade(1.0f);
	// Always skippable (Esc, Space or a click), the first launch too: brief 0.64 took the "watch it once" lock away.
	TWeakObjectPtr<AMJGameMode> Self(this);
	H->OpenMovie({ TEXT("Prophetie.mp4"), TEXT("garfield_ad_v7_1080p_web.mp4") }, MJMovie::EUse::Boot, true, [Self](bool)
	{
		if (AMJGameMode* Game = Self.Get())
		{
			if (Game->AppState == EMJApp::Intro) { Game->EnterMenu(); }
		}
	});
}

static TAutoConsoleVariable<int32> CVarArrivalStorm(TEXT("mj.ArrivalStorm"), 0, TEXT("1: a new game starts in a dust storm (an intro option; off by default)."));

void AMJGameMode::NewGame()
{
	if (AppState != EMJApp::MainMenu)
	{
		return;
	}
	UE_LOG(LogMJ, Log, TEXT("New game"));
	Mission->Begin();
	if (const UMJUserSettings* Settings = UMJUserSettings::Get())
	{
		Mission->Facts.Mode = FMath::Clamp(Settings->Difficulty, 0, 2);
		Mission->Facts.TruckCharge = MJIds::TruckStart(Settings->Difficulty);
	}
	// The evacuation countdown (24a): Extreme only; its length from -MJEvacMinutes=, else mj.EvacMinutes, else the constant.
	float EvacMinutes = EvacMinutesSetting();
	FParse::Value(FCommandLine::Get(), TEXT("MJEvacMinutes="), EvacMinutes);
	Mission->Facts.EvacLeft = MJIds::EvacOn(Mission->Facts.Mode) ? FMath::Max(EvacMinutes, 0.1f) * 60.0f : -1.0f;
	Mission->Facts.EvacTotal = FMath::Max(Mission->Facts.EvacLeft, 0.0f);
	// The truck was repaired days ago (24f): ready from the start, no gear hunt needed to drive it.
	Mission->Facts.bTruckReady = true;
	// Fuel (24e): the ship nearly full, the refineries as the days of work left them (empty in Exploration).
	Mission->Facts.ShipFuel = MJIds::ShipTank - FMath::RoundToFloat(FMath::FRandRange(MJIds::ShipShortMin, MJIds::ShipShortMax));
	Mission->Facts.RefineryFuel[0] = MJIds::RefineryStart[Mission->Facts.Mode][0];
	Mission->Facts.RefineryFuel[1] = MJIds::RefineryStart[Mission->Facts.Mode][1];
	Mission->Facts.ShipStart = Mission->Facts.ShipFuel;
	UE_LOG(LogMJ, Log, TEXT("Fuel at start: ship %.0f of %.0f, refineries %.0f and %.0f"), Mission->Facts.ShipFuel, MJIds::ShipTank, Mission->Facts.RefineryFuel[0], Mission->Facts.RefineryFuel[1]);
	ApplyRadioFromFacts();
	ForceWeather(-1);
	if (FParse::Param(FCommandLine::Get(), TEXT("MJArrivalStorm")) || CVarArrivalStorm.GetValueOnGameThread() > 0)
	{
		// A storm at arrival: it is already blowing when the capsule opens, and passes in about an hour and a half.
		ForceWeather((int32)EMJWeather::Storm, 1.5f);
		StormNow = 0.8f;
	}
	ApplyFactsToWorld();
	IntroStep = 0;
	IntroClock = 0.0f;
	StartPlaying(false);
}

void AMJGameMode::StartPlaying(bool bFromSave)
{
	SetApp(EMJApp::Starting);
	if (bFromSave)
	{
		IntroStep = 100;
	}
	if (AMJHUD* H = Hud())
	{
		H->CloseAll();
		H->FadeTo(1.0f, 0.6f);
	}
}

void AMJGameMode::RequestPause()
{
	if (AppState != EMJApp::Playing)
	{
		return;
	}
	SetApp(EMJApp::Paused);
	UGameplayStatics::SetGamePaused(this, true);
	if (AMJHUD* H = Hud()) { H->OpenPause(); }
}

void AMJGameMode::Resume()
{
	if (AppState != EMJApp::Paused)
	{
		return;
	}
	UGameplayStatics::SetGamePaused(this, false);
	if (AMJHUD* H = Hud()) { H->CloseAll(); }
	SetApp(EMJApp::Playing);
}

void AMJGameMode::ReturnToMenu()
{
	UGameplayStatics::SetGamePaused(this, false);
	if (UMJGameInstance* Instance = GetGameInstance<UMJGameInstance>())
	{
		Instance->Pending = EMJPending::Menu;
	}
	if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->StopAllLoops(); }
	UGameplayStatics::OpenLevel(this, FName(*UGameplayStatics::GetCurrentLevelName(this)));
}

void AMJGameMode::QuitGame()
{
	UKismetSystemLibrary::QuitGame(this, GetWorld()->GetFirstPlayerController(), EQuitPreference::Quit, false);
}

bool AMJGameMode::CanSave() const
{
	return (AppState == EMJApp::Playing || AppState == EMJApp::Paused) && Mission->Objective() != EMJObjective::Report;
}

bool AMJGameMode::SaveSlot(int32 Slot)
{
	return WriteSave(Slot, false);
}

bool AMJGameMode::AutoSave(const TCHAR* Why)
{
	// Never in a film, a menu or a screen over the game, nor once the mission is ending; and not before Comp is linked
	// (objective 1 replays its intro only on a new game). Retried at the next frame while it cannot be written.
	const AMJHUD* H = Hud();
	if (AppState != EMJApp::Playing || !CanSave() || Mission->Facts.Ending != 0 || (int32)Mission->Objective() < (int32)EMJObjective::ExitSite || (H && H->HasScreens()))
	{
		return false;
	}
	UE_LOG(LogMJ, Log, TEXT("Autosave (%s)"), Why);
	AutoSaveClock = 0.0f;
	return WriteSave(MJSaves::AutoSlot, true);
}

bool AMJGameMode::WriteSave(int32 Slot, bool bAuto)
{
	if (!CanSave())
	{
		return false;
	}
	UMJSave* Save = NewObject<UMJSave>(this);
	Save->When = FDateTime::Now();
	Save->WhoWhere = WhoWhere();
	Save->Objective = Mission->Objective();
	Mission->Facts.RadioStation = RadioStation;
	Mission->Facts.RadioIndex = RadioIndex;
	Mission->Facts.bRadioMuted = bRadioMuted;
	if (const UMJAudio* Audio = UMJAudio::Get(this)) { Mission->Facts.RadioGain = Audio->RadioGain; }
	Save->Facts = Mission->Facts;
	const AMJPlayerController* PC = Player();
	Save->bDriving = PC && PC->Mode() == EMJPlayerMode::Truck;
	if (const AMJCharacter* Pawn = Body())
	{
		Save->PlayerLocation = Pawn->GetActorLocation();
		Save->PlayerRotation = PC ? PC->GetControlRotation() : FRotator::ZeroRotator;
	}
	if (Truck)
	{
		Save->TruckTransform = Truck->GetActorTransform();
		if (Save->bDriving) { Save->PlayerLocation = Truck->ExitLocation(); }
	}
	const bool bOk = MJSaves::Write(Slot, Save);
	if (AMJHUD* H = Hud())
	{
		H->Toast(MJ::T(!bOk ? TEXT("toast.savefailed") : (bAuto ? TEXT("toast.autosaved") : TEXT("toast.saved"))));
	}
	return bOk;
}

void AMJGameMode::QuickSave()
{
	if (AppState == EMJApp::Playing) { SaveSlot(0); }
}

void AMJGameMode::QuickLoad()
{
	if (AppState == EMJApp::Playing && MJSaves::Exists(0)) { LoadSlot(0); }
}

void AMJGameMode::LoadSlot(int32 Slot)
{
	const UMJSave* Save = MJSaves::Load(Slot);
	if (!Save)
	{
		return;
	}
	UE_LOG(LogMJ, Log, TEXT("Load slot %d"), Slot);
	if (AppState == EMJApp::MainMenu)
	{
		// The world is untouched: apply the save in place.
		ApplySave(Save);
		StartPlaying(true);
		return;
	}
	// The world has been played in: restart the level and apply the save there.
	UGameplayStatics::SetGamePaused(this, false);
	if (UMJGameInstance* Instance = GetGameInstance<UMJGameInstance>())
	{
		Instance->Pending = EMJPending::LoadSlot;
		Instance->PendingSlot = Slot;
	}
	if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->StopAllLoops(); }
	UGameplayStatics::OpenLevel(this, FName(*UGameplayStatics::GetCurrentLevelName(this)));
}

void AMJGameMode::ApplySave(const UMJSave* Save)
{
	Mission->Restore(Save->Objective, Save->Facts);
	ApplyRadioFromFacts();
	StartTransform = FTransform(FRotator(0.0f, Save->PlayerRotation.Yaw, 0.0f), Save->PlayerLocation);
	if (Truck)
	{
		Truck->SetActorTransform(Save->TruckTransform);
		// A slot saved mid-jump must not leave it hanging: back on the ground under it.
		Truck->SnapToGround();
	}
	// Old slots may still hold a trailer and its hitch: the tank is on the truck now, only its fuel counts.
	ApplyFactsToWorld();
}

void AMJGameMode::ApplyFactsToWorld()
{
	const FMJFacts& F = Mission->Facts;
	if (AMJThing* Hatch = Thing(TEXT("Hatch")))
	{
		// Section 30: the hatch of a sealed capsule is a door again (shut, opened with Use, shuts by itself). Without the
		// "sealed" entry in Site.json, the old way: once opened, it is gone.
		const bool bDoor = Sealed.ContainsByPredicate([](const FMJSealed& S) { return S.Door == TEXT("Hatch"); });
		for (FMJSealed& Place : Sealed)
		{
			if (Place.bShutKnown && Place.State != EMJDoor::Shut) { SetDoor(Place, EMJDoor::Shut); } // a load, a new game: doors shut
		}
		if (F.bHatchOpen && !bDoor) { Hatch->SetShown(false); Hatch->bUsable = false; }
	}
	if (AMJThing* Panel = Thing(TEXT("Panel")))
	{
		if (F.bPanelMoved)
		{
			Panel->SetActorLocation(Panel->GetActorLocation() + Panel->GetActorRightVector() * 260.0f);
			Panel->AddActorWorldRotation(FRotator(0.0f, 35.0f, 0.0f));
			Panel->bUsable = false;
		}
	}
	for (int32 i = 0; i < 4; ++i)
	{
		if (AMJThing* Gear = Thing(*FString::Printf(TEXT("Gear_%s"), MJIds::Gear[i])))
		{
			if (F.HasGear(i)) { Gear->SetShown(false); Gear->bUsable = false; }
		}
	}
	if (Truck && F.bTruckReady)
	{
		Truck->SetState(EMJTruckState::Ready);
	}
	for (int32 i = 0; i < 2; ++i)
	{
		if (F.HasDrill(i)) { StartDrill(i, true); }
	}
	for (int32 i = 0; i < MJIds::NumBuilds; ++i)
	{
		ShowBuilding(i);
		if (!MJIds::Builds[i].bGold && F.Builds[i].State >= EMJBuildState::Ordered)
		{
			if (AMJThing* Building = Thing(MJIds::Builds[i].Id)) { Building->SetActorTransform(F.Builds[i].Where); }
		}
	}
	BindLotsFromFacts();
	if (AMJThing* Lamp = Thing(TEXT("HelmetLamp")))
	{
		if (F.bLamp) { Lamp->SetShown(false); Lamp->bUsable = false; }
	}
	for (int32 i = 0; i < 3; ++i)
	{
		if (AMJThing* Tape = Thing(*FString::Printf(TEXT("Cassette%d"), i + 1)))
		{
			if (F.CassetteMask & (uint8)(1u << i)) { Tape->SetShown(false); Tape->bUsable = false; }
		}
	}
	if (AMJThing* Panels = Thing(TEXT("BuriedPanels")))
	{
		if (F.bPanelsDug)
		{
			if (const FTransform* Up = Unburied.Find(TEXT("BuriedPanels"))) { Panels->SetActorTransform(*Up); }
			Panels->bUsable = false;
		}
	}
	// Robots: where they were, and in the state their link allows. Their tasks are planned again.
	for (int32 i = 0; i < Robots.Num(); ++i)
	{
		AMJRobot* Each = Robots[i];
		const FMJRobotFact& Fact = F.Robots[i];
		if (Fact.bPlaced) { Each->Place(Fact.Location, Fact.Yaw, false); }
		if (Fact.Link == 0) { Each->Place(Each->GetActorLocation(), Each->GetActorRotation().Yaw, true); }
		Each->SetState(Fact.Link == 0 ? EMJRobotState::Offline : (Fact.Link == 1 ? EMJRobotState::NoSignal : EMJRobotState::Idle));
	}
	RefreshObstacles();
}

// ---------------------------------------------------------------------------------------------
// Tick

void AMJGameMode::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	StateTime += DeltaSeconds;
	TickSleep(DeltaSeconds); // section 27, MJSleep.cpp
	AMJHUD* H = Hud();
	AMJPlayerController* PC = Player();
	const UMJUserSettings* Settings = UMJUserSettings::Get();

	switch (AppState)
	{
	case EMJApp::MainMenu:
		if (MenuCamera && Settings && Settings->MotionAllowed())
		{
			// A slow drift, so the backdrop is alive.
			FRotator Rotation = MenuCameraBase.Rotator();
			Rotation.Yaw += FMath::Sin(GetWorld()->GetRealTimeSeconds() * 0.12f) * 2.5f;
			MenuCamera->SetActorRotation(Rotation);
		}
		break;

	case EMJApp::Starting:
		if (StateTime > 0.75f && H && PC)
		{
			if (AMJCharacter* Pawn = Body())
			{
				Pawn->SetActorLocationAndRotation(StartTransform.GetLocation(), StartTransform.GetRotation());
				Pawn->SetActorHiddenInGame(false);
				Pawn->SetActorEnableCollision(true);
				Pawn->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
				PC->SetControlRotation(StartTransform.Rotator());
				PC->SetViewTarget(Pawn);
			}
			PC->SetMode(EMJPlayerMode::Foot);
			if (UMJAudio* Audio = UMJAudio::Get(this))
			{
				Audio->StopLoop(TEXT("A_Music_Menu"), 1.5f);
				Audio->StartLoop(TEXT("A_Amb_Mars"), EMJBus::Ambience, 0.8f);
				// Inside the helmet (TickListen): the outside comes through muffled, and you hear yourself breathe (TickBreath).
				Audio->Play(TEXT("A_Visor_Lock"), 0.8f);
				PC->PlayVisorTick();
			}
			H->SetHudVisible(true);
			H->FadeTo(0.0f, 1.4f);
			SetApp(EMJApp::Playing);
			if (Mission->Objective() == EMJObjective::LinkComp)
			{
				PC->SetComp(EMJCompState::Open);
			}
		}
		break;

	case EMJApp::Playing:
		if (Mission->Objective() == EMJObjective::LinkComp && IntroStep < 100)
		{
			// Objective 1: Comp speaks first.
			IntroClock += DeltaSeconds;
			static const float Times[] = { 1.2f, 6.0f, 11.0f, 16.0f };
			if (IntroStep < 4 && IntroClock >= Times[IntroStep])
			{
				Say(FString::Printf(TEXT("comp.intro.%d"), IntroStep + 1), { FString::FromInt(FMath::RoundToInt(Mission->Facts.Suit)) });
				++IntroStep;
			}
			if (IntroStep >= 4 && IntroClock > 21.0f)
			{
				Mission->Facts.bCompLinked = true;
				Mission->Advance();
			}
		}
		if (Mission->Objective() == EMJObjective::ExitSite && Mission->Facts.bHatchOpen)
		{
			const AMJThing* Capsule = Thing(TEXT("Capsule"));
			const AMJCharacter* Pawn = Body();
			if (Capsule && Pawn && FVector::Dist2D(Capsule->GetActorLocation(), Pawn->GetActorLocation()) > 550.0f)
			{
				Mission->Facts.bExited = true;
				Mission->Advance();
			}
		}
		TickSealed(DeltaSeconds); // section 30: the sealed places' doors, before the suit asks whether there is air
		TickSuit(DeltaSeconds);
		TickLoose(DeltaSeconds);
		TickSeat(DeltaSeconds);
		TickBreath(DeltaSeconds);
		TickLampHint(DeltaSeconds);
		TickAmbience(DeltaSeconds);
		TickRadio(DeltaSeconds);
		TickHubShot(DeltaSeconds);
		TickFx(DeltaSeconds);
		TickTracks(DeltaSeconds);
		TickOps(DeltaSeconds);
		TickSky(DeltaSeconds);
		TickComms(DeltaSeconds);
		TickRescue(DeltaSeconds); // after the sky, so the ear whistle is not the storm's loop
		// Every 3 minutes of play, in the auto slot, so a crash never sends the player back to the start.
		AutoSaveClock += DeltaSeconds;
		if (AutoSaveClock >= AutoSaveEvery) { AutoSave(TEXT("timer")); }
		break;

	case EMJApp::Departure:
		if (bRadioOn) { if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->StopLoop(TEXT("Radio"), 2.0f); } bRadioOn = false; RadioCue = NAME_None; }
		StopMood(2.0f);
		TickDeparture(DeltaSeconds);
		TickFx(DeltaSeconds);
		TickTracks(DeltaSeconds);
		break;

	default:
		break;
	}

	TickListen();

	if (const UMJGameInstance* Instance = GetGameInstance<UMJGameInstance>())
	{
		if (Instance->bAutoRun) { TickAuto(DeltaSeconds); }
	}
	// -MJCityAudit only. -MJAuto and the other scenes are unchanged when the flag is absent.
	if (FParse::Param(FCommandLine::Get(), TEXT("MJCityAudit")))
	{
		MJCityAudit::Tick(this, DeltaSeconds);
	}
}

void AMJGameMode::TickSuit(float DeltaSeconds)
{
	FMJFacts& F = Mission->Facts;
	const AMJPlayerController* PC = Player();
	const AMJCharacter* Pawn = Body();
	const UMJUserSettings* Settings = UMJUserSettings::Get();
	if (!PC || !Pawn || Mission->Objective() == EMJObjective::Report)
	{
		return;
	}
	if (Indoors())
	{
		// Pressurised: the closed cab, the closed capsule, or powered quarters. No drain, the tank fills.
		F.Suit = FMath::Min(MJSuitAir::Full, F.Suit + MJSuitAir::RechargePerSecond * DeltaSeconds);
	}
	else if (!IsTestMode() || ForceSuitDrain())
	{
		// Outside, or in a shell that does not hold air. Time costs a little; effort costs more; the storm much more.
		float Rate = MJSuitAir::CalmPerSecond * StormDrain();
		// Section 34: the air follows the effort (the breathing), not only the run key: a string of bounds costs, a stroll little.
		Rate *= 1.0f + MJSuitAir::EffortWeight * FMath::Clamp(BreathEffort, 0.0f, 1.0f);
		if (F.bSuitLeak) { Rate += MJIds::SuitLeakRate; } // the leak (24c): a real threat, not decor
		F.Suit = FMath::Max(0.0f, F.Suit - Rate * (Settings ? Settings->SuitDrainScale() : 1.0f) * DeltaSeconds);
	}

	if (F.Suit > 30.0f) { bWarned25 = false; }
	if (F.Suit > 14.0f) { bWarned10 = false; }
	SuitBeepClock -= DeltaSeconds;
	if (F.Suit <= 25.0f && bWarned25 && SuitBeepClock <= 0.0f)
	{
		SuitBeepClock = F.Suit <= 10.0f ? 20.0f : 45.0f;
		if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_Suit_Low"), 0.7f); }
	}
	if (F.Suit <= 25.0f && !bWarned25)
	{
		bWarned25 = true;
		SuitBeepClock = 45.0f;
		if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_Suit_Low"), 0.8f); }
		Say(TEXT("comp.suit.low"), { FString::FromInt(FMath::RoundToInt(F.Suit)) });
	}
	if (F.Suit <= 10.0f && !bWarned10)
	{
		bWarned10 = true;
		if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_Warn")); }
		Say(TEXT("comp.suit.critical"), { FString::FromInt(FMath::RoundToInt(F.Suit)) });
	}
	NoteLowAir();
}

void AMJGameMode::StormWins(bool bAir)
{
	// Brief 3.2: not a death. A fade, Odette's last line, Elias shelters where he is, the ship stays, the report.
	// An empty tank no longer comes here. MJRescue.cpp calls this only when the crate actor cannot be spawned.
	if (AppState != EMJApp::Playing)
	{
		return;
	}
	FMJFacts& F = Mission->Facts;
	F.bSurvived = false;
	F.Ending = bAir ? 3 : 2;
	UE_LOG(LogMJ, Log, TEXT("The storm wins: %s"), bAir ? TEXT("the suit ran dry") : TEXT("the window closed"));
	Queue.Reset();
	PendingExchanges.Reset();
	SetComm(EMJComm::Silent);
	SetFuel(EMJFuel::Idle);
	// Brief 3.35, P1.15: the cinematic has no helmet in it: no breath, no whistle in the joints.
	if (UMJAudio* Audio = UMJAudio::Get(this))
	{
		Audio->StopLoop(TEXT("A_Helmet_Whistle"), 0.4f);
		Audio->StopLoop(TEXT("A_Breath_Loop"), 0.4f);
	}
	SetApp(EMJApp::Departure);
	StateTime = 100.0f; // straight to the closing fade
	if (AMJHUD* H = Hud()) { H->FadeTo(1.0f, 2.5f); }
}

bool AMJGameMode::InShelter(const FVector& At) const
{
	// Powered quarters with the door shut. Not the greenhouse, not the charge station, not an open shell.
	return SealedAround(At) && !InCapsule(At);
}

bool AMJGameMode::InCapsule(const FVector& At) const
{
	// R2: the capsule is the ejected nose (SM_NoseEjected); its volume is its own "sealed" entry in Site.json (radius,
	// height), the same one the air uses, not a number of its own.
	for (const FMJSealed& Place : Sealed)
	{
		if (Place.Place == TEXT("Capsule"))
		{
			return Thing(TEXT("Capsule")) && InsideSealed(Place, At);
		}
	}
	return false;
}

bool AMJGameMode::Indoors() const
{
	const AMJPlayerController* PC = Player();
	if (!PC)
	{
		return false;
	}
	// Closed cab, windscreen whole. A broken windscreen is not inside.
	if (PC->Mode() == EMJPlayerMode::Truck)
	{
		return PC->HasAir();
	}
	const APawn* Pawn = PC->GetPawn();
	if (PC->Mode() != EMJPlayerMode::Foot || !Pawn || Pawn->IsHidden())
	{
		return false;
	}
	// Closed capsule, or built quarters, door shut, solar in range. HasAir waits out the same door.
	return SealedAround(Pawn->GetActorLocation());
}

void AMJGameMode::TickLoose(float DeltaSeconds)
{
	// Brief 3.3, section 26. The object blocks the body (its mesh collides as before), so the walker's own velocity drops
	// to nothing on contact: what pushes is his intent (the movement input) while he leans on it, and what tips it over
	// is the speed he had the frame before he hit it.
	const AMJPlayerController* PC = Player();
	const AMJCharacter* Pawn = Body();
	const bool bWalker = PC && Pawn && PC->Mode() == EMJPlayerMode::Foot && !Pawn->IsHidden() && DeltaSeconds > 0.0f;
	const FVector PawnAt = bWalker ? Pawn->GetActorLocation() : FVector::ZeroVector;
	const FVector Intent = bWalker ? Pawn->GetLastMovementInputVector().GetSafeNormal2D() : FVector::ZeroVector;
	const float Reach = bWalker ? Pawn->GetCapsuleComponent()->GetScaledCapsuleRadius() + 14.0f : 0.0f;
	const float WalkSpeed = bWalker ? Pawn->GetCharacterMovement()->MaxWalkSpeed : 0.0f;
	const FVector Was = LooseLastVelocity;
	LooseLastVelocity = bWalker ? Pawn->GetVelocity() * FVector(1.0f, 1.0f, 0.0f) : FVector::ZeroVector;
	UMJAudio* Audio = UMJAudio::Get(this);

	for (const TPair<FName, TObjectPtr<AMJThing>>& Each : Things)
	{
		AMJThing* T = Each.Value;
		if (!T || !T->bLoose || T->IsHidden() || T->IsMoving())
		{
			continue;
		}
		// The power cell lies under the hull plate until the plate is moved: it cannot be shoved out from under it.
		if (T->Kind == EMJThing::Gear && T->Index == 2 && !Mission->Facts.bPanelMoved)
		{
			continue;
		}
		FVector At = T->GetActorLocation();
		const FVector Between = (At - PawnAt) * FVector(1.0f, 1.0f, 0.0f);
		const float Distance = Between.Size();
		const FVector Away = Distance > 1.0f ? Between / Distance : FVector::ZeroVector;
		bool bPushed = false;
		if (bWalker && Distance < T->Footprint() + Reach && FMath::Abs(PawnAt.Z - At.Z) < 220.0f)
		{
			const float Toward = FVector::DotProduct(Intent, Away);
			const float Hit = FVector::DotProduct(Was, Away);
			// Charging into it (a lope): it goes over on its side, unless it is flat (a folded kit, the lamp).
			FVector Origin, Extent;
			T->GetActorBounds(true, Origin, Extent);
			const bool bTall = Extent.Z * 2.0f >= 0.55f * FMath::Min(Extent.X, Extent.Y) * 2.0f && T->Kind != EMJThing::Lamp && T->Kind != EMJThing::Kit && T->Kind != EMJThing::Cassette;
			if (!T->bToppled && bTall && Hit > 420.0f && T->Mesh && T->Mesh->GetStaticMesh())
			{
				// Over one of its own bottom edges, the one that faces the run. Worked from its own box, stood upright
				// first (the half-buried tilt belongs to the sand): tipped over a world axis and sized by its world
				// bounds, a crate set askew came down on a corner, 73 cm up in the air (14 nov.).
				const FVector Scale = T->GetActorScale3D();
				const FBox Box = T->Mesh->GetStaticMesh()->GetBoundingBox().TransformBy(T->Mesh->GetRelativeTransform());
				const FVector C = Box.GetCenter() * Scale;  // the box's centre and half sizes, from the pivot, in its own axes
				const FVector E = Box.GetExtent() * Scale;
				const FQuat Upright = FRotator(0.0f, T->GetActorRotation().Yaw, 0.0f).Quaternion();
				const FVector Fwd = Upright.GetForwardVector();
				const FVector Right = Upright.GetRightVector();
				const float OnFwd = FVector::DotProduct(Away, Fwd);
				const float OnRight = FVector::DotProduct(Away, Right);
				const bool bAlongFwd = FMath::Abs(OnFwd) >= FMath::Abs(OnRight);
				const FVector Side = bAlongFwd ? Fwd * (OnFwd >= 0.0f ? 1.0f : -1.0f) : Right * (OnRight >= 0.0f ? 1.0f : -1.0f);
				const float Depth = bAlongFwd ? E.X : E.Y;
				const FVector Axis = FVector::CrossProduct(FVector::UpVector, Side).GetSafeNormal();
				FQuat Turn(Axis, HALF_PI);
				if (FVector::DotProduct(Turn.RotateVector(FVector::UpVector), Side) < 0.0f) { Turn = FQuat(Axis, -HALF_PI); }
				const FQuat ToRotation = Turn * Upright;
				// Over the edge, the centre travels its half depth plus its half height, and comes down on a face.
				const FVector CentreNow = T->GetActorLocation() + T->GetActorQuat().RotateVector(C);
				const FVector CentreTo = CentreNow + Side * (Depth + E.Z);
				const FVector Lean = ToRotation.RotateVector(C);
				const float Below = FMath::Abs(ToRotation.RotateVector(FVector(E.X, 0.0f, 0.0f)).Z)
					+ FMath::Abs(ToRotation.RotateVector(FVector(0.0f, E.Y, 0.0f)).Z)
					+ FMath::Abs(ToRotation.RotateVector(FVector(0.0f, 0.0f, E.Z)).Z);
				T->LooseLift = Below - Lean.Z;  // the pivot over the sand, with the lowest face on it
				FVector To = CentreTo - Lean;
				To.Z = GroundZ(CentreTo) + T->LooseLift;
				T->MoveTo(To + Side * 10.0f, ToRotation.Rotator(), 0.42f);
				T->LooseRest = ToRotation;
				T->bToppled = true;
				T->bLooseStarted = true;
				T->LooseVelocity = Side * Hit * 0.25f;
				if (Audio) { Audio->PlayAt(TEXT("A_Land"), At, 0.8f); }
				UE_LOG(LogMJ, Log, TEXT("Loose: %s tipped over (hit at %.0f cm/s)"), *T->Id.ToString(), Hit);
				continue;
			}
			if (Toward > 0.3f)
			{
				// Leaning on it: it slides ahead of him at a little under walking pace (heavy on sand).
				const float Pace = WalkSpeed * 0.7f * Toward;
				T->LooseVelocity = FMath::Lerp(T->LooseVelocity, Away * Pace, FMath::Min(1.0f, DeltaSeconds * 10.0f));
				bPushed = true;
				if (!T->bLooseStarted)
				{
					T->bLooseStarted = true;
					if (Audio) { Audio->PlayAt(TEXT("A_StepRock_1"), At, 0.6f); }
					UE_LOG(LogMJ, Log, TEXT("Loose: %s pushed"), *T->Id.ToString());
				}
			}
		}
		const float Speed = T->LooseVelocity.Size();
		if (!bPushed && Speed < 1.0f && T->LooseLean < 0.05f)
		{
			continue;
		}
		// Sand drags hard: it stops a moment after he lets go.
		if (!bPushed) { T->LooseVelocity *= FMath::Exp(-6.0f * DeltaSeconds); }
		At += T->LooseVelocity * DeltaSeconds;
		// Out of its bed of sand once moved, it rides on the ground.
		const float FloorZ = GroundZ(At);
		At.Z = FMath::FInterpTo(At.Z, FloorZ + T->LooseLift, DeltaSeconds, 8.0f);
		// It leans a little toward the push while it slides, then sits back.
		T->LooseLean = FMath::FInterpTo(T->LooseLean, FMath::Min(9.0f, Speed / 25.0f), DeltaSeconds, 6.0f);
		FQuat Rotation = T->LooseRest;
		if (Speed > 1.0f)
		{
			const FVector Axis = FVector::CrossProduct(FVector::UpVector, T->LooseVelocity / Speed).GetSafeNormal();
			Rotation = FQuat(Axis, FMath::DegreesToRadians(T->LooseLean)) * T->LooseRest;
		}
		else
		{
			Rotation = FQuat::Slerp(T->GetActorQuat(), T->LooseRest, FMath::Min(1.0f, DeltaSeconds * 6.0f));
			T->LooseLean = FMath::FInterpTo(T->LooseLean, 0.0f, DeltaSeconds, 6.0f);
		}
		T->SetActorLocationAndRotation(At, Rotation);
	}
}

float AMJGameMode::StormDrain() const
{
	// P4.3: TickSky writes Facts.StormDrainMul from Storm.json (1 outside a storm, the row's drain at full storm).
	if (!Mission)
	{
		return 1.0f;
	}
	return FMath::Max(1.0f, Mission->Facts.StormDrainMul);
}

void AMJGameMode::OnEffort(float Seconds)
{
	if (!IsTestMode())
	{
		const UMJUserSettings* Settings = UMJUserSettings::Get();
		Mission->Facts.Suit = FMath::Max(0.5f, Mission->Facts.Suit - 0.5f * (Settings ? Settings->SuitDrainScale() : 1.0f) * Seconds);
	}
}

void AMJGameMode::Depart()
{
	if (AppState != EMJApp::Playing || !Mission->Facts.bRefuelled)
	{
		return;
	}
	Mission->Facts.bDeparted = true;
	Mission->Facts.Ending = 1;
	Queue.Reset();
	PendingExchanges.Reset();
	SetComm(EMJComm::Silent);
	SetFuel(EMJFuel::Idle);
	SetApp(EMJApp::Departure);
	if (AMJPlayerController* PC = Player()) { PC->SetMode(EMJPlayerMode::Cinematic); }
	if (AMJHUD* H = Hud())
	{
		H->CloseAll();
		H->SetHudVisible(false); // outside view: cinematic only, no HUD
		H->FadeTo(1.0f, 0.5f);
	}
}

namespace
{
	// Shapes of the return ship's ground parts, in cm, in the mesh frame (Outils/Blender/assets_ships.py).
	const float LaunchIgnite = 11.0f;                // seconds into the departure: the engines light
	const float OrbitClear = 0.6f;                   // s: lift the closing black so the orbit subtitles can be read
	const FVector LegHinge(245.0f, 0.0f, 530.0f);     // LEG_HINGE, on the diagonal
	const FVector LegFoot(290.0f, 0.0f, -530.0f);     // the foot pad, from the hinge
	const FVector StairFoot(825.0f, 0.0f, 0.0f);      // the stairs' foot, from the ship origin
	const FVector StairTop(377.0f, 0.0f, 405.0f);     // the stairs' top, at the porch
	const float LegFall = 118.0f;                     // a leg ends lying on its side, outward
	const float StairFall = 40.0f;                    // the stairs' top drops to the sand
	const FVector PorchCentre(300.0f, 0.0f, 290.0f);  // the porch's platform, from the ship origin
	const float PorchRest = 117.0f;                   // the platform's height once upside down on its rails

	/** Pose of a part turned by Degrees about a world axis through Pivot. */
	FTransform TurnAbout(const FTransform& From, const FVector& Pivot, const FVector& Axis, float Degrees)
	{
		const FQuat Q(Axis, FMath::DegreesToRadians(Degrees));
		return FTransform(Q * From.GetRotation(), Pivot + Q.RotateVector(From.GetLocation() - Pivot), From.GetScale3D());
	}
}

void AMJGameMode::SpawnShipGround(AMJThing* Ship)
{
	const FTransform ShipPose = Ship->GetActorTransform();
	const FRotator MeshTurn(0.0f, MeshYaw, 0.0f);
	for (int32 i = 0; i < 4; ++i)
	{
		const float Diagonal = 45.0f + 90.0f * i;
		const FVector Hinge = FRotator(0.0f, Diagonal + MeshYaw, 0.0f).RotateVector(LegHinge);
		const FTransform Pose = FTransform(FRotator(0.0f, Diagonal, 0.0f), Hinge) * ShipPose;
		if (AMJThing* Leg = SpawnThing(*FString::Printf(TEXT("ShipLeg%d"), i), TEXT("SM_ShipLeg"), Pose))
		{
			Leg->AttachToActor(Ship, FAttachmentTransformRules::KeepWorldTransform);
			ShipGround.Add(Leg);
		}
	}
	if (AMJThing* Stair = SpawnThing(TEXT("ShipStair"), TEXT("SM_ShipStair"), ShipPose))
	{
		Stair->AttachToActor(Ship, FAttachmentTransformRules::KeepWorldTransform);
		ShipGround.Add(Stair);
	}
	ShipPorch = SpawnThing(TEXT("ShipPorch"), TEXT("SM_ShipPorch"), ShipPose);
	if (ShipPorch)
	{
		ShipPorch->AttachToActor(Ship, FAttachmentTransformRules::KeepWorldTransform);
	}
	// Bolted-on things that have no business going to space: they shake loose and fall.
	struct FBolted { const TCHAR* Id; const TCHAR* Mesh; FVector Centre; float Start; float Rest; };
	const FBolted Bolted[] = {
		{ TEXT("ShipLamp"), TEXT("SM_ShipLamp"), FVector(254.0f, 0.0f, 525.0f), 0.2f, 8.0f },
		{ TEXT("ShipDish"), TEXT("SM_ShipDish"), FVector(-276.0f, 137.0f, 1240.0f), 0.55f, 30.0f },
	};
	for (const FBolted& B : Bolted)
	{
		if (AMJThing* Bit = SpawnThing(B.Id, B.Mesh, ShipPose))
		{
			Bit->AttachToActor(Ship, FAttachmentTransformRules::KeepWorldTransform);
			ShipFallers.Add(Bit);
			FMJFaller& F = ShipFalls.AddDefaulted_GetRef();
			F.Centre = B.Centre;
			F.Start = B.Start;
			F.Rest = B.Rest;
		}
	}
}

void AMJGameMode::BlastShipGround(float T, float DeltaSeconds)
{
	const float Before = T - DeltaSeconds;
	auto Crossed = [&](float At) { return Before < At && T >= At; };
	const FRotator MeshTurn(0.0f, MeshYaw, 0.0f);
	auto Outward = [&](const FVector& At) { FVector O = At - ShipBase; O.Z = 0.0f; return O.GetSafeNormal(); };

	// Ignition: everything that stood on the ground stays there. Which way each part falls is worked out once.
	if (Crossed(0.0f) || ShipGroundFrom.Num() != ShipGround.Num())
	{
		ShipGroundFrom.Reset();
		ShipGroundTurn.Reset();
		for (int32 i = 0; i < ShipGround.Num(); ++i)
		{
			AMJThing* Part = ShipGround[i];
			Part->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
			const FTransform From = Part->GetActorTransform();
			const bool bLeg = i < 4;
			const FVector Pivot = From.TransformPosition(MeshTurn.RotateVector(bLeg ? LegFoot : StairFoot));
			const FVector Axis = From.TransformVectorNoScale(MeshTurn.RotateVector(FVector::YAxisVector));
			const FVector Top = From.TransformPosition(bLeg ? FVector::ZeroVector : MeshTurn.RotateVector(StairTop));
			const float Angle = bLeg ? LegFall : StairFall;
			// A leg's top swings outward; the stairs' top drops.
			const FVector Moved = FQuat(Axis, FMath::DegreesToRadians(Angle)).RotateVector(Top - Pivot) + Pivot;
			const bool bPositive = bLeg ? FVector::DotProduct(Moved - Top, Outward(Pivot)) > 0.0f : Moved.Z < Top.Z;
			ShipGroundFrom.Add(From);
			ShipGroundTurn.Add(bPositive ? Angle : -Angle);
		}
	}

	for (int32 i = 0; i < ShipGround.Num(); ++i)
	{
		const bool bLeg = i < 4;
		const float Start = bLeg ? 0.15f + 0.13f * i : 0.45f;
		const float Length = bLeg ? 1.3f : 0.8f;
		const float U = FMath::Clamp((T - Start) / Length, 0.0f, 1.0f);
		const FTransform& From = ShipGroundFrom[i];
		const FVector Pivot = From.TransformPosition(MeshTurn.RotateVector(bLeg ? LegFoot : StairFoot));
		const FVector Axis = From.TransformVectorNoScale(MeshTurn.RotateVector(FVector::YAxisVector));
		FTransform Pose = TurnAbout(From, Pivot, Axis, ShipGroundTurn[i] * U * U); // falls faster and faster
		Pose.AddToTranslation(Outward(Pivot) * (bLeg ? 140.0f : 60.0f) * U);      // pushed out by the blast
		ShipGround[i]->SetActorTransform(Pose);
		if (Crossed(Start + Length) && Fx)
		{
			// It hits the sand.
			if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_Clang"), bLeg ? 0.55f : 0.7f, FMath::FRandRange(0.85f, 1.1f)); }
			const FVector Hit = Pose.TransformPosition(bLeg ? FVector::ZeroVector : MeshTurn.RotateVector(StairTop));
			for (int32 k = 0; k < 6; ++k)
			{
				FVector At = FMath::Lerp(Pivot, Hit, k / 5.0f);
				At.Z = GroundZ(At) + 40.0f;
				Fx->Puff(At, FVector(FMath::FRandRange(-120.0f, 120.0f), FMath::FRandRange(-120.0f, 120.0f), 90.0f), 2.4f, 120.0f, 520.0f, 0.5f);
			}
		}
	}

	// The porch: it falls off the hatch, lands on its edge and rolls over once, to the ship's right.
	if (ShipPorch)
	{
		const FVector Centre = MeshTurn.RotateVector(PorchCentre); // in the porch's own frame
		if (Crossed(0.0f) || ShipPorchRoll == 0.0f)
		{
			ShipPorch->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
			ShipPorchFrom = ShipPorch->GetActorTransform();
			const FVector Side = ShipPorchFrom.GetRotation().GetRightVector();
			const FVector Along = ShipPorchFrom.GetRotation().GetForwardVector();
			const FVector TopMoves = FQuat(Along, FMath::DegreesToRadians(10.0f)).RotateVector(FVector::UpVector);
			ShipPorchRoll = FVector::DotProduct(TopMoves, Side) > 0.0f ? 1.0f : -1.0f;
		}
		const FQuat Rot0 = ShipPorchFrom.GetRotation();
		const FVector Side = Rot0.GetRightVector();
		const FVector Along = Rot0.GetForwardVector();
		const FVector C0 = ShipPorchFrom.TransformPosition(Centre);
		const float Tau = FMath::Max(T - 0.25f, 0.0f);
		const float FallTime = 0.95f, RollTime = 1.6f;
		FVector C = C0;
		float Roll = 0.0f, Drift = 0.0f;
		if (Tau < FallTime)
		{
			const float F = Tau / FallTime;
			FVector Land = C0 + Side * 120.0f;
			Land.Z = GroundZ(Land) + PorchRest;
			C = FMath::Lerp(C0, Land, F);
			C.Z = C0.Z + (Land.Z - C0.Z) * F * F;                  // falls faster and faster
			Roll = 70.0f * F * F;
		}
		else
		{
			const float U = FMath::Clamp((Tau - FallTime) / RollTime, 0.0f, 1.0f);
			const float S = 1.0f - (1.0f - U) * (1.0f - U);        // slows down as it settles
			C = C0 + Side * (120.0f + 140.0f * S);
			C.Z = GroundZ(C) + PorchRest + 45.0f * FMath::Sin(PI * S); // up over its edge, then down
			Roll = 70.0f + 110.0f * S;                              // ends upside down, rails on the sand
			Drift = 18.0f * S;
		}
		const FQuat Q = FQuat(FVector::UpVector, FMath::DegreesToRadians(Drift)) * FQuat(Along, FMath::DegreesToRadians(Roll * ShipPorchRoll)) * Rot0;
		ShipPorch->SetActorTransform(FTransform(Q, C - Q.RotateVector(Centre)));
		if (Fx && (Crossed(0.25f + FallTime) || Crossed(0.25f + FallTime + 0.8f)))
		{
			if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_Clang"), 0.6f, FMath::FRandRange(0.95f, 1.15f)); }
			for (int32 k = 0; k < 8; ++k)
			{
				FVector At = C + FMath::VRand() * FVector(150.0f, 150.0f, 0.0f);
				At.Z = GroundZ(At) + 40.0f;
				Fx->Puff(At, Side * 160.0f + FVector(FMath::FRandRange(-100.0f, 100.0f), FMath::FRandRange(-100.0f, 100.0f), 80.0f), 2.2f, 120.0f, 480.0f, 0.5f);
			}
		}
	}

	// Bolted-on things: carried up a little, then they break loose, tumble down and settle on the sand.
	const float Gravity = 371.0f; // Mars, cm/s2
	for (int32 i = 0; i < ShipFallers.Num() && i < ShipFalls.Num(); ++i)
	{
		AMJThing* Bit = ShipFallers[i];
		FMJFaller& F = ShipFalls[i];
		const FVector Centre = MeshTurn.RotateVector(F.Centre);
		if (F.Fall == EMJFall::Held && T >= F.Start)
		{
			Bit->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
			F.From = Bit->GetActorTransform();
			const FVector Out = Outward(F.From.TransformPosition(Centre));
			F.Velocity = Out * FMath::FRandRange(220.0f, 320.0f) + FVector(0.0f, 0.0f, 380.0f * F.Start + 60.0f); // the ship's own climb, and a kick
			F.SpinAxis = FVector::CrossProduct(Out, FVector::UpVector).GetSafeNormal();
			F.Spin = FMath::FRandRange(260.0f, 420.0f);
			F.Fall = EMJFall::Falling;
		}
		if (F.Fall == EMJFall::Falling)
		{
			const float Tau = T - F.Start;
			FVector C = F.From.TransformPosition(Centre) + F.Velocity * Tau + FVector(0.0f, 0.0f, -0.5f * Gravity * Tau * Tau);
			const FQuat Q = FQuat(F.SpinAxis, FMath::DegreesToRadians(F.Spin * Tau)) * F.From.GetRotation();
			const float Floor = GroundZ(C) + F.Rest;
			if (C.Z <= Floor && Tau > 0.1f)
			{
				C.Z = Floor;
				F.Landed = FTransform(Q, C - Q.RotateVector(Centre));
				F.DownAt = T;
				F.Fall = EMJFall::Down;
				if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_Clang"), 0.4f, FMath::FRandRange(1.15f, 1.4f)); }
				if (Fx)
				{
					for (int32 k = 0; k < 6; ++k)
					{
						FVector At = C + FMath::VRand() * FVector(90.0f, 90.0f, 0.0f);
						At.Z = GroundZ(At) + 30.0f;
						Fx->Puff(At, FVector(FMath::FRandRange(-90.0f, 90.0f), FMath::FRandRange(-90.0f, 90.0f), 70.0f), 1.8f, 80.0f, 320.0f, 0.5f);
					}
				}
			}
			Bit->SetActorTransform(FTransform(Q, C - Q.RotateVector(Centre)));
		}
		if (F.Fall == EMJFall::Down)
		{
			// It rocks back onto its base and slides a little before it stops.
			const float U = FMath::Clamp((T - F.DownAt) / 0.45f, 0.0f, 1.0f);
			const FQuat From = F.Landed.GetRotation();
			const FQuat Flat = FRotator(0.0f, From.Rotator().Yaw, 0.0f).Quaternion(); // upright as it was bolted, turned at random
			const FQuat Q = FQuat::Slerp(From, Flat, U * U);
			FVector C = F.Landed.TransformPosition(Centre) + FVector(F.Velocity.X, F.Velocity.Y, 0.0f).GetSafeNormal() * 50.0f * (1.0f - (1.0f - U) * (1.0f - U));
			C.Z = GroundZ(C) + F.Rest;
			Bit->SetActorTransform(FTransform(Q, C - Q.RotateVector(Centre)));
		}
	}
}

void AMJGameMode::DriveTruckClear(float DeltaSeconds)
{
	if (!Truck || Truck->State() != EMJTruckState::Autopilot)
	{
		return;
	}
	FVector To = TruckAway - Truck->GetActorLocation();
	To.Z = 0.0f;
	const float Turn = FRotator::NormalizeAxis(To.Rotation().Yaw - Truck->GetActorRotation().Yaw);
	if (To.Size() < 500.0f || StateTime > LaunchIgnite - 1.5f)
	{
		Truck->SetState(EMJTruckState::Ready); // parked, brakes on
		return;
	}
	Truck->bBrake = false;
	if (FMath::Abs(Turn) > 115.0f)
	{
		// Facing the ship: back away while turning, then go.
		Truck->Throttle = -0.6f;
		Truck->Steer = -FMath::Sign(Turn);
	}
	else
	{
		Truck->Throttle = 0.75f;
		Truck->Steer = FMath::Clamp(Turn / 35.0f, -1.0f, 1.0f);
	}
}

void AMJGameMode::TickDeparture(float DeltaSeconds)
{
	AMJHUD* H = Hud();
	AMJPlayerController* PC = Player();
	AMJThing* Ship = Thing(TEXT("ReturnShip"));
	const float Previous = StateTime - DeltaSeconds;
	auto Crossed = [&](float At) { return Previous < At && StateTime >= At; };
	auto Speak = [&](const TCHAR* Who, const TCHAR* Key)
	{
		FString Resolved;
		if (Key)
		{
			Resolved = ResolveSpokenKey(Key);
			if (Resolved.IsEmpty()) { return; }
		}
		if (H) { H->SetCineLine(FName(Who), Key ? MJ::T(Resolved) : FText::GetEmpty()); }
		if (Key)
		{
			if (UMJAudio* Audio = UMJAudio::Get(this))
			{
				Audio->Play(TEXT("A_Comp_Line"), 0.6f);
				const UMJUserSettings* Settings = UMJUserSettings::Get();
				Audio->PlayVoice(Settings ? Settings->Language : TEXT("en"), Resolved, FCString::Stricmp(Who, TEXT("elias")) == 0);
			}
		}
	};

	// bOrbitReached keeps this branch past the usual end, so a long orbit call is not cut off by the soft-ending path.
	if (StateTime < 100.0f || bOrbitReached)
	{
		// ---- Before ignition: the truck clears the pad, Odette gives the go, Garf counts down.
		if (Crossed(0.6f) && PC)
		{
			if (AMJCharacter* Pawn = Body()) { Pawn->SetActorHiddenInGame(true); Pawn->SetActorEnableCollision(false); }
			if (CineCamera) { PC->SetViewTarget(CineCamera); CineBase = CineCamera->GetActorLocation(); }
			if (H) { H->FadeTo(0.0f, 1.0f); }
			if (Truck && Truck->State() != EMJTruckState::Dormant && FVector::Dist2D(Truck->GetActorLocation(), ShipBase) < 4500.0f)
			{
				FVector Away = Truck->GetActorLocation() - ShipBase;
				Away.Z = 0.0f;
				TruckAway = ShipBase + Away.GetSafeNormal() * 7000.0f;
				Truck->SetState(EMJTruckState::Autopilot);
			}
		}
		DriveTruckClear(DeltaSeconds);
		const bool bTruckMoving = Truck && Truck->State() == EMJTruckState::Autopilot;
		if (Crossed(1.0f) && bTruckMoving) { Speak(TEXT("garf"), TEXT("launch.truck")); }
		if (Crossed(3.2f)) { Speak(TEXT("odette"), TEXT("launch.go")); }
		if (Crossed(6.3f)) { Speak(TEXT("elias"), TEXT("launch.ready")); }
		// The ship's door opens as he boards and shuts behind him; a beep with each count, a higher one at the go (P1.8).
		if (Crossed(0.2f)) { if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->PlayAt(TEXT("A_Rocket_Door_Open"), ShipBase + FVector(0.0f, 0.0f, 300.0f), 0.9f); } }
		if (Crossed(2.4f)) { if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->PlayAt(TEXT("A_Rocket_Door_Close"), ShipBase + FVector(0.0f, 0.0f, 300.0f), 0.9f); } }
		for (int32 Count = 3; Count >= 1; --Count) { if (Crossed(LaunchIgnite - Count)) { if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_Countdown_Beep"), 0.7f); } } }
		if (Crossed(LaunchIgnite)) { if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_Countdown_Beep_Go"), 0.8f); } }
		if (Crossed(LaunchIgnite - 3.0f)) { Speak(TEXT("garf"), TEXT("launch.3")); }
		if (Crossed(LaunchIgnite - 2.0f)) { Speak(TEXT("garf"), TEXT("launch.2")); }
		if (Crossed(LaunchIgnite - 1.0f)) { Speak(TEXT("garf"), TEXT("launch.1")); }
		if (Crossed(LaunchIgnite - 0.4f)) { if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_Launch"), 1.0f); } }
		if (Crossed(LaunchIgnite)) { Speak(TEXT("garf"), TEXT("launch.ignition")); }
		// Brief 3.3: the lift-off music (52 s) starts with the engines, not 7 s later, so it carries the climb and then the
		// report (which keeps it and does not start its own music over it); the fal rumble holds under the climb.
		if (Crossed(LaunchIgnite + 0.6f))
		{
			const FName Theme = MusicFor(TEXT("liftoff"));
			if (UMJAudio* Audio = UMJAudio::Get(this); Audio && !Theme.IsNone()) { Audio->StartLoop(Theme, EMJBus::Moment, 0.9f, nullptr, TEXT("Liftoff")); }
		}
		if (Crossed(LaunchIgnite)) { if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->StartLoop(TEXT("A_Launch_Rumble"), EMJBus::Moment, 0.8f); } }
		if (Crossed(LaunchIgnite + 11.4f)) { if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->StopLoop(TEXT("A_Launch_Rumble"), 1.4f); } }
		if (Crossed(LaunchIgnite + 1.6f)) { Speak(TEXT("garf"), nullptr); }
		if (CineCamera && StateTime < LaunchIgnite)
		{
			// Watch the truck go, then settle on the ship for the count.
			FVector Look = Ship ? ShipBase + FVector(0.0f, 0.0f, 900.0f) : CineCamera->GetActorLocation() + CineCamera->GetActorForwardVector();
			if (bTruckMoving && StateTime < LaunchIgnite - 3.5f) { Look = FMath::Lerp(Look, Truck->GetActorLocation(), 0.45f); }
			CineCamera->SetActorRotation(FMath::RInterpTo(CineCamera->GetActorRotation(), (Look - CineCamera->GetActorLocation()).Rotation(), DeltaSeconds, 0.9f));
		}

		// ---- Ignition and climb.
		if (Ship && StateTime > LaunchIgnite)
		{
			const float T = StateTime - LaunchIgnite;
			Ship->SetActorLocation(ShipBase + FVector(0.0f, 0.0f, 0.5f * 380.0f * T * T));
			Ship->SetLamp(true, FLinearColor(1.0f, 0.62f, 0.3f), FVector(0.0f, 0.0f, -150.0f));
			BlastShipGround(T, DeltaSeconds);
			BurnPad(T);
			// The ground shakes under the camera: hard at ignition, fading as the ship climbs.
			const UMJUserSettings* Settings = UMJUserSettings::Get();
			if (CineCamera && Settings && Settings->bCameraShake && Settings->MotionAllowed())
			{
				const float Strength = FMath::Clamp(T / 0.3f, 0.0f, 1.0f) * FMath::Clamp(1.0f - (T - 1.0f) / 5.0f, 0.0f, 1.0f);
				CineCamera->SetActorLocation(CineBase + FMath::VRand() * 9.0f * Strength);
			}
			if (CineCamera)
			{
				const FRotator Aim = (Ship->GetActorLocation() + FVector(0, 0, 900.0f) - CineCamera->GetActorLocation()).Rotation();
				CineCamera->SetActorRotation(FMath::RInterpTo(CineCamera->GetActorRotation(), Aim, DeltaSeconds, 1.5f));
			}
			if (Crossed(LaunchIgnite + 0.1f) && PC) { PC->Rumble(0.8f, 3.0f); }

			// ---- The last look: the pad, what was left there, the dust settling.
			if (Crossed(LaunchIgnite + 6.6f) && H) { H->FadeTo(1.0f, 0.35f); }
			if (Crossed(LaunchIgnite + 7.0f) && PC)
			{
				FVector Side = (CineCamera ? CineBase : ShipBase + FVector(3000.0f, 0.0f, 0.0f)) - ShipBase;
				Side.Z = 0.0f;
				FVector At = ShipBase + Side.GetSafeNormal() * 2600.0f;
				At.Z = GroundZ(At) + 240.0f;
				if (!PadCamera) { PadCamera = GetWorld()->SpawnActor<ACameraActor>(); }
				if (PadCamera)
				{
					PadCamera->GetCameraComponent()->SetFieldOfView(55.0f);
					PadCamera->SetActorLocationAndRotation(At, (ShipBase + FVector(0.0f, 0.0f, 120.0f) - At).Rotation());
					PC->SetViewTarget(PadCamera);
				}
				if (H) { H->FadeTo(0.0f, 0.6f); }
			}
			if (PadCamera && StateTime > LaunchIgnite + 7.0f)
			{
				// A slow push in.
				const FVector Toward = (ShipBase - PadCamera->GetActorLocation()).GetSafeNormal2D();
				PadCamera->AddActorWorldOffset(Toward * 45.0f * DeltaSeconds);
			}
		}
		if (Crossed(LaunchIgnite + 11.4f) && H) { H->FadeTo(1.0f, 1.2f); }
		if (StateTime >= LaunchIgnite + 12.8f)
		{
			// TickComms does not run in Departure, and the HUD is hidden: the film subtitle carries the orbit lines.
			if (!bOrbitReached)
			{
				bOrbitReached = true;
				Event(TEXT("orbit_reached"));
				// The fade paints over the film subtitles. Lift it for the orbit call; the report follows those lines.
				if (H) { H->FadeTo(0.0f, OrbitClear); }
			}
			TickComms(DeltaSeconds);
			const FName OrbitId(TEXT("orbit_reached"));
			bool bBusy = false;
			for (const TPair<FName, float>& Pair : PendingExchanges)
			{
				if (Pair.Key == OrbitId) { bBusy = true; break; }
			}
			if (!bBusy && CommState != EMJComm::Silent && Line.Exchange == OrbitId) { bBusy = true; }
			if (!bBusy)
			{
				for (const FMJLine& Item : Queue) { if (Item.Exchange == OrbitId) { bBusy = true; break; } }
			}
			if (bBusy)
			{
				if (H && CommState == EMJComm::Speaking && Line.Exchange == OrbitId) { H->SetCineLine(Line.Who, Line.Text); }
			}
			else
			{
				if (H) { H->SetCineLine(NAME_None, FText::GetEmpty()); }
				FinishRun();
			}
		}
	}
	else
	{
		// The storm won (24h): Odette's last line over the fade, then the report.
		const bool bStorm = Mission->Facts.Ending >= 2;
		if (bStorm && Crossed(100.6f)) { Speak(TEXT("odette"), Mission->Facts.Ending == 3 ? TEXT("evac.lost.air") : TEXT("evac.lost.window")); }
		if (StateTime >= (bStorm ? 107.0f : 102.4f))
		{
			if (H) { H->SetCineLine(NAME_None, FText::GetEmpty()); }
			FinishRun();
		}
	}
}

void AMJGameMode::BurnPad(float T)
{
	// The engines scorch the sand under the pad: it darkens over the first seconds and stays.
	UMaterialInterface* Burn = Scorch ? nullptr : LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Site/Fx/M_Scorch.M_Scorch"));
	if (!Scorch && Burn)
	{
		if (!ScorchMaterial) { ScorchMaterial = UMaterialInstanceDynamic::Create(Burn, this); }
		// Its own actor in the world: a component on the game mode would never show (the game mode is hidden).
		UWorld* World = GetWorld();
		if (World && ScorchMaterial)
		{
			if (ADecalActor* Patch = World->SpawnActor<ADecalActor>(FVector(ShipBase.X, ShipBase.Y, GroundZ(ShipBase)), FRotator(-90.0f, 0.0f, 0.0f)))
			{
				if (UDecalComponent* Decal = Patch->GetDecal())
				{
					Scorch = Decal;
					Decal->SetDecalMaterial(ScorchMaterial);
					Decal->DecalSize = FVector(400.0f, 1400.0f, 1400.0f);
					Decal->SetFadeScreenSize(0.0f);
					Decal->MarkRenderStateDirty();
				}
				else
				{
					Patch->Destroy();
				}
			}
		}
	}
	if (ScorchMaterial)
	{
		ScorchMaterial->SetScalarParameterValue(TEXT("Opacity"), 0.95f * FMath::Clamp(T / 2.5f, 0.0f, 1.0f));
	}
}

void AMJGameMode::TickFx(float DeltaSeconds)
{
	if (!Fx)
	{
		return;
	}
	auto Around = [](float Radius) { const float A = FMath::FRandRange(0.0f, 2.0f * PI); return FVector(FMath::Cos(A), FMath::Sin(A), 0.0f) * Radius; };

	// Dust thrown by the truck's wheels: more with speed, bigger and carried sideways in a slide, a burst when it comes down.
	if (Truck)
	{
		const float Roll = FMath::Abs(Truck->SpeedMs()), Slide = FMath::Abs(Truck->SlipMs());
		const FVector Ahead = Truck->GetActorForwardVector(), Right = Truck->GetActorRightVector();
		const float Landing = Truck->TakeLanding();
		if (Landing > 0.0f)
		{
			const float Size = FMath::Clamp(Landing / 250.0f, 0.6f, 1.6f);
			for (int32 i = 0; i < 6; ++i)
			{
				FVector At = Truck->GetActorLocation() + Ahead * (i < 3 ? 175.0f : -175.0f) + Right * (i % 3 - 1) * 100.0f;
				At.Z = GroundZ(At) + 25.0f;
				Fx->Puff(At, FVector(0.0f, 0.0f, 50.0f) + Around(170.0f * Size), 2.2f, 90.0f, 420.0f * Size, 0.36f);
				// Each wheel punches the sand where it comes down.
				if (Tracks) { Tracks->Print(Truck->WheelAt(i), Truck->GetActorRotation().Yaw, 95.0f + 25.0f * Size, 70.0f, true); }
			}
		}
		if (Truck->OnGround() && (Roll > 2.0f || Slide > 1.0f))
		{
			FxTruckClock += DeltaSeconds;
			if (FxTruckClock > FMath::Lerp(0.07f, 0.03f, FMath::Min(1.0f, (Roll + 2.0f * Slide) / 17.0f)))
			{
				FxTruckClock = 0.0f;
				const float Side = FMath::RandBool() ? 105.0f : -105.0f;
				const float Big = 1.0f + FMath::Min(1.2f, Slide / 4.0f) + (Truck->Boosting() ? 0.4f : 0.0f);
				FVector At = Truck->GetActorLocation() - Ahead * 210.0f * FMath::Sign(Truck->SpeedMs()) + Right * Side;
				At.Z = GroundZ(At) + 25.0f;
				Fx->Puff(At, FVector(0.0f, 0.0f, 70.0f) + Around(60.0f) + Right * Truck->SlipMs() * 35.0f, 1.6f + 0.4f * (Big - 1.0f), 70.0f * Big, 330.0f * Big, FMath::Min(0.5f, 0.3f * Big));
			}
		}
	}

	// Dust lifted where the running drills bite.
	FxDrillClock += DeltaSeconds;
	if (FxDrillClock > 0.22f)
	{
		FxDrillClock = 0.0f;
		for (int32 i = 0; i < 2; ++i)
		{
			const AMJThing* Drill = Thing(*FString::Printf(TEXT("Drill%d"), i + 1));
			if (Drill && Mission->Facts.HasDrill(i))
			{
				FVector At = Drill->GetActorLocation() + Around(FMath::FRandRange(20.0f, 70.0f));
				At.Z = GroundZ(At) + 20.0f;
				Fx->Puff(At, FVector(0.0f, 0.0f, 45.0f) + Around(70.0f), 2.2f, 50.0f, 240.0f, 0.22f);
			}
		}
	}

	// Lift-off: the flame, and the ground dust it blows outward while the ship is still low.
	if (AppState == EMJApp::Departure && StateTime < 100.0f)
	{
		AMJThing* Ship = Thing(TEXT("ReturnShip"));
		const float Previous = StateTime - DeltaSeconds;
		if (Ship && StateTime > LaunchIgnite - 0.6f)
		{
			Fx->SetFlame(Ship->GetRootComponent(), (StateTime - LaunchIgnite + 0.6f) / 0.9f);
			// Ignition: a ring of dust thrown out flat along the ground.
			if (Previous < LaunchIgnite + 0.05f && StateTime >= LaunchIgnite + 0.05f)
			{
				for (int32 k = 0; k < 64; ++k)
				{
					const float A = 2.0f * PI * k / 64.0f;
					const FVector Out(FMath::Cos(A), FMath::Sin(A), 0.0f);
					FVector At = ShipBase + Out * 350.0f;
					At.Z = GroundZ(At) + 50.0f;
					Fx->Puff(At, Out * FMath::FRandRange(2000.0f, 2800.0f) + FVector(0.0f, 0.0f, 60.0f), 3.6f, 300.0f, 1700.0f, 0.6f);
				}
			}
			// While the ship is low, the blast keeps blowing dust outward.
			const float Height = Ship->GetActorLocation().Z - ShipBase.Z;
			if (Height < 7000.0f)
			{
				FxLiftClock += DeltaSeconds;
				while (FxLiftClock > 0.02f)
				{
					FxLiftClock -= 0.02f;
					const FVector Out = Around(1.0f);
					FVector At = ShipBase + Out * FMath::FRandRange(150.0f, 620.0f);
					At.Z = GroundZ(At) + 60.0f;
					Fx->Puff(At, Out * FMath::FRandRange(900.0f, 1900.0f) + FVector(0.0f, 0.0f, FMath::FRandRange(40.0f, 260.0f)), 3.4f, 320.0f, 1600.0f, 0.6f);
				}
			}
			// Afterwards, a cloud hangs over the pad and settles slowly.
			else if (StateTime < LaunchIgnite + 10.0f)
			{
				FxLiftClock += DeltaSeconds;
				while (FxLiftClock > 0.1f)
				{
					FxLiftClock -= 0.1f;
					const FVector Out = Around(1.0f);
					FVector At = ShipBase + Out * FMath::FRandRange(500.0f, 2400.0f);
					At.Z = GroundZ(At) + FMath::FRandRange(150.0f, 500.0f);
					Fx->Puff(At, Out * 70.0f + FVector(0.0f, 0.0f, 25.0f), 6.0f, 900.0f, 2600.0f, 0.32f);
				}
			}
		}
	}
}

void AMJGameMode::FinishRun()
{
	if (Fx) { Fx->SetFlame(nullptr, 0.0f); }
	Mission->Advance(); // -> Report
	SetApp(EMJApp::Report);
	if (AMJPlayerController* PC = Player())
	{
		PC->SetMode(EMJPlayerMode::None);
		if (MenuCamera) { PC->SetViewTarget(MenuCamera); }
	}
	if (AMJThing* Ship = Thing(TEXT("ReturnShip")))
	{
		if (Mission->Facts.bDeparted) { Ship->SetShown(false); }
	}
	if (UMJAudio* Audio = UMJAudio::Get(this))
	{
		const bool bLiftoffMusic = Audio->IsSounding(TEXT("Liftoff"));
		Audio->StopAllLoops(bLiftoffMusic ? FName(TEXT("Liftoff")) : NAME_None);
		Audio->SetListen(EMJListen::Free, true); // out of the helmet
		if (!bLiftoffMusic) { Audio->StartLoop(MusicFor(TEXT("report"), TEXT("A_Music_Menu")), EMJBus::Music, 0.9f, nullptr, TEXT("A_Music_Menu")); }
		Audio->StartLoop(TEXT("A_Amb_Mars"), EMJBus::Ambience, 0.35f);
	}
	if (AMJHUD* H = Hud())
	{
		H->SetHudVisible(false);
		H->OpenReport();
		H->FadeTo(0.0f, 1.5f);
	}
}

void AMJGameMode::OnObjective(EMJObjective From, EMJObjective To)
{
	ObjectiveClock = 0.0f;
	// What the others say when this objective is reached.
	for (const FMJExchange& Exchange : Exchanges)
	{
		if (Exchange.On == TEXT("objective") && Exchange.Value == FString::FromInt((int32)To) && !Mission->Facts.Heard.Contains(Exchange.Id))
		{
			PendingExchanges.Add(TPair<FName, float>(Exchange.Id, Exchange.Delay));
		}
	}
	if (From == EMJObjective::None)
	{
		return; // fresh start or restored save: nothing to announce
	}
	switch (To)
	{
	case EMJObjective::ExitSite: Say(TEXT("comp.o2")); break;
	case EMJObjective::Gear: Say(TEXT("comp.o3")); break;
	case EMJObjective::Truck: Say(TEXT("comp.o4")); break;
	case EMJObjective::Drills: Say(TEXT("comp.o5")); break;
	case EMJObjective::Hub: Say(TEXT("comp.o6")); break;
	case EMJObjective::Depart: Say(TEXT("comp.o7")); break;
	default: break;
	}
	// Step save, in its own slot (not F5's), from the first objective done (Comp linked) on.
	if ((int32)To >= (int32)EMJObjective::ExitSite && To != EMJObjective::Report)
	{
		if (!AutoSave(TEXT("objective"))) { AutoSaveClock = AutoSaveEvery; } // a screen is up: written as soon as it closes
	}
}

FString AMJGameMode::NearestPlaceName() const
{
	const AMJPlayerController* PC = Player();
	const AMJCharacter* Pawn = Body();
	FVector Here = Pawn ? Pawn->GetActorLocation() : FVector::ZeroVector;
	if (PC && PC->Mode() == EMJPlayerMode::Truck && Truck) { Here = Truck->GetActorLocation(); }
	float Best = 6000.0f; // beyond 60 m of everything, it is just the site
	FString Name;
	for (const FMJPlace& Place : Places)
	{
		const float Distance = FVector::Dist2D(Here, PlaceLocation(Place.ThingId));
		if (Distance < Best)
		{
			Best = Distance;
			Name = MJ::S(Place.NameKey);
		}
	}
	return Name;
}

FString AMJGameMode::WhoWhere() const
{
	const FString Near = NearestPlaceName();
	const FString Where = Near.IsEmpty() ? MJ::S(TEXT("where.site")) : MJ::S(TEXT("where.site")) + TEXT(", ") + Near;
	return MJ::S(TEXT("who.elias")) + TEXT(" · ") + Where;
}

FText AMJGameMode::WhoWhereWhen() const
{
	return FText::FromString(WhoWhere() + TEXT(" · ") + MJ::S(TEXT("when.2033")));
}

void AMJGameMode::RebuildRadioStations()
{
	// Music.json "stations". A hidden station (Lost Tapes) is absent until one of its cassettes is found.
	// A cue that is not in the game is skipped with no log. Public stations ignore the cassette field.
	RadioStations.Reset();
	UMJAudio* Audio = UMJAudio::Get(this);
	const TSharedPtr<FJsonObject> Music = MJ::ReadJsonFile(MJ::DataDir() / TEXT("Music.json"));
	if (!Audio || !Music.IsValid())
	{
		return;
	}
	const uint8 Mask = Mission ? Mission->Facts.CassetteMask : 0;
	const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
	if (!Music->TryGetArrayField(TEXT("stations"), List))
	{
		return;
	}
	for (const TSharedPtr<FJsonValue>& StationValue : *List)
	{
		const TSharedPtr<FJsonObject> StationObject = StationValue->AsObject();
		const TArray<TSharedPtr<FJsonValue>>* TrackList = nullptr;
		if (!StationObject.IsValid() || !StationObject->TryGetArrayField(TEXT("tracks"), TrackList))
		{
			continue;
		}
		bool bHiddenStation = false;
		StationObject->TryGetBoolField(TEXT("hidden"), bHiddenStation);
		FMJStation Station;
		Station.Name = StationObject->GetStringField(TEXT("name"));
		Station.bHidden = bHiddenStation;
		for (const TSharedPtr<FJsonValue>& Value : *TrackList)
		{
			const TSharedPtr<FJsonObject> Track = Value->AsObject();
			if (!Track.IsValid())
			{
				continue;
			}
			FString CueName;
			if (!Track->TryGetStringField(TEXT("cue"), CueName) || CueName.IsEmpty())
			{
				continue;
			}
			const FName Cue(*CueName);
			if (!Audio->Has(Cue))
			{
				continue;
			}
			int32 Cassette = -1;
			double CassetteNumber = 0.0;
			if (Track->TryGetNumberField(TEXT("cassette"), CassetteNumber))
			{
				Cassette = (int32)CassetteNumber;
			}
			if (bHiddenStation && (Cassette < 0 || Cassette > 7 || ((Mask >> Cassette) & 1) == 0))
			{
				continue;
			}
			FString Title;
			Track->TryGetStringField(TEXT("title"), Title);
			Station.Cues.Add(Cue);
			Station.Titles.Add(Title);
			Station.Cassettes.Add(Cassette);
		}
		if (Station.Cues.Num() > 0)
		{
			RadioStations.Add(MoveTemp(Station));
		}
	}
}

void AMJGameMode::FoundCassette(int32 Index)
{
	if (!Mission || Index < 0 || Index > 7)
	{
		return;
	}
	const uint8 Bit = (uint8)(1u << Index);
	if (Mission->Facts.CassetteMask & Bit)
	{
		return;
	}
	Mission->Facts.CassetteMask |= Bit;
	UMJAudio* Audio = UMJAudio::Get(this);
	const bool bOn = !bRadioMuted && (bRadioOn || (Audio && (Audio->IsSounding(TEXT("Radio")) || Audio->IsLooping(TEXT("Radio")))));
	RebuildRadioStations();
	if (!bOn)
	{
		return;
	}
	for (int32 s = 0; s < RadioStations.Num(); ++s)
	{
		const FMJStation& Station = RadioStations[s];
		if (!Station.bHidden)
		{
			continue;
		}
		for (int32 t = 0; t < Station.Cassettes.Num(); ++t)
		{
			if (Station.Cassettes[t] == Index)
			{
				RadioStation = s;
				RadioIndex = t;
				PlayRadioTrack();
				return;
			}
		}
	}
}

void AMJGameMode::LoadMusic()
{
	// Music.json: the radio playlist and the music of the moments. A track not in the game is left out quietly.
	UMJAudio* Audio = UMJAudio::Get(this);
	const TSharedPtr<FJsonObject> Music = MJ::ReadJsonFile(MJ::DataDir() / TEXT("Music.json"));
	if (!Audio || !Music.IsValid())
	{
		return;
	}
	// Public stations, plus a hidden one once a cassette is found. A missing cue is left out quietly.
	RebuildRadioStations();
	MoodCues.Reset();
	MoodLevels.Reset();
	const TSharedPtr<FJsonObject>* Moods = nullptr;
	if (Music->TryGetObjectField(TEXT("moods"), Moods))
	{
		for (const TCHAR* Mood : { TEXT("calm"), TEXT("tense"), TEXT("storm"), TEXT("blackstorm"), TEXT("night") })
		{
			FString Cue;
			(*Moods)->TryGetStringField(Mood, Cue);
			MoodCues.Add(!Cue.IsEmpty() && Audio->Has(FName(*Cue)) ? FName(*Cue) : NAME_None);
			MoodLevels.Add(0.0f);
		}
	}
	const TSharedPtr<FJsonObject>* Moments = nullptr;
	if (Music->TryGetObjectField(TEXT("moments"), Moments))
	{
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : (*Moments)->Values)
		{
			const FName Cue(*Pair.Value->AsString());
			if (Audio->Has(Cue)) { MusicMoments.Add(Pair.Key, Cue); }
		}
	}
	UE_LOG(LogMJ, Log, TEXT("Music: %d radio stations, %d moments, %d moods"), RadioStations.Num(), MusicMoments.Num(), MoodCues.Num());
}

FName AMJGameMode::MusicFor(const TCHAR* Moment, FName Fallback)
{
	const FName* Cue = MusicMoments.Find(Moment);
	return Cue ? *Cue : Fallback;
}

void AMJGameMode::ApplyRadioFromFacts()
{
	if (!Mission)
	{
		return;
	}
	RadioStation = Mission->Facts.RadioStation;
	RadioIndex = Mission->Facts.RadioIndex;
	bRadioMuted = Mission->Facts.bRadioMuted;
	bRadioOn = false;
	RadioCue = NAME_None;
	// The cassette mask decides whether Lost Tapes is in the list. An index from a save whose station is gone starts over.
	RebuildRadioStations();
	if (!RadioStations.IsValidIndex(RadioStation))
	{
		RadioStation = 0;
		RadioIndex = 0;
	}
	else if (!RadioStations[RadioStation].Cues.IsValidIndex(RadioIndex))
	{
		RadioIndex = 0;
	}
	if (UMJAudio* Audio = UMJAudio::Get(this))
	{
		Audio->RadioGain = FMath::Clamp(Mission->Facts.RadioGain, 0.0f, 1.0f);
		if (Audio->IsLooping(TEXT("Radio"))) { Audio->StopLoop(TEXT("Radio"), 0.2f); }
		if (Audio->IsLooping(TEXT("Pocket"))) { Audio->StopLoop(TEXT("Pocket"), 0.2f); }
	}
}

void AMJGameMode::TickRadio(float DeltaSeconds)
{
	// One radio: the station's tracks one after another, then the station again, unless the player switched it off.
	// Cab at 0.55, pocket (Elias's locked perk) at 0.38 on foot. Same station, same track, same key "Radio".
	// Heard through the listening state. When it is off, the weather's music plays instead (TickMood).
	TickMood(DeltaSeconds);
	UMJAudio* Audio = UMJAudio::Get(this);
	if (!Audio || RadioStations.Num() == 0)
	{
		return;
	}
	if (Audio->IsLooping(TEXT("Pocket"))) { Audio->StopLoop(TEXT("Pocket"), 0.4f); }
	const AMJPlayerController* RadioPC = Player();
	const bool bTruck = RadioPC && RadioPC->Mode() == EMJPlayerMode::Truck;
	const bool bFoot = RadioPC && RadioPC->Mode() == EMJPlayerMode::Foot;
	const bool bHear = !bRadioMuted && (bTruck || (bFoot && MJAgency::HasPocketRadio()));
	if (!bHear)
	{
		if (bRadioOn || Audio->IsLooping(TEXT("Radio")))
		{
			Audio->StopLoop(TEXT("Radio"), 1.5f);
			bRadioOn = false;
			RadioCue = NAME_None;
		}
		return;
	}
	const bool bHeard = Audio->IsSounding(TEXT("Radio"));
	const double Age = FPlatformTime::Seconds() - RadioShownAt;
	if (bHeard)
	{
		PlayRadioTrack();
		return;
	}
	if (bRadioOn && Age < 1.0)
	{
		return;
	}
	if (bRadioOn)
	{
		RadioIndex = RadioIndex + 1;
	}
	PlayRadioTrack();
}

void AMJGameMode::PlayRadioTrack()
{
	UMJAudio* Audio = UMJAudio::Get(this);
	if (!Audio || RadioStations.Num() == 0)
	{
		return;
	}
	// A station that left the list (an old save, or Lost Tapes with no cassette) starts again at the first one.
	if (!RadioStations.IsValidIndex(RadioStation))
	{
		RadioStation = 0;
		RadioIndex = 0;
	}
	const FMJStation& Station = RadioStations[RadioStation];
	if (Station.Cues.Num() == 0)
	{
		return;
	}
	RadioIndex = (RadioIndex % Station.Cues.Num() + Station.Cues.Num()) % Station.Cues.Num();
	const FName Cue = Station.Cues[RadioIndex];
	const AMJPlayerController* RadioPC = Player();
	const bool bTruck = RadioPC && RadioPC->Mode() == EMJPlayerMode::Truck;
	const float Vol = bTruck ? 0.55f : 0.38f;
	const bool bContinue = (RadioCue == Cue) && Audio->IsSounding(TEXT("Radio"));
	Audio->StartLoop(Cue, EMJBus::Radio, Vol, nullptr, TEXT("Radio"));
	RadioCue = Cue;
	bRadioOn = Audio->IsLooping(TEXT("Radio")) || Audio->IsSounding(TEXT("Radio"));
	if (!bContinue)
	{
		RadioShownAt = FPlatformTime::Seconds();
		UE_LOG(LogMJ, Log, TEXT("Radio: %s, %s"), *Station.Name, *Station.Titles[RadioIndex]);
	}
}

void AMJGameMode::RadioNext()
{
	// The next station, from its first track. A tap while it is off switches it back on, same station and track.
	if (RadioStations.Num() == 0)
	{
		return;
	}
	UMJAudio* Audio = UMJAudio::Get(this);
	const bool bWasOn = !bRadioMuted && (bRadioOn || (Audio && Audio->IsSounding(TEXT("Radio"))));
	bRadioMuted = false;
	if (bWasOn)
	{
		RadioStation = (RadioStation + 1) % RadioStations.Num();
		RadioIndex = 0;
	}
	PlayRadioTrack();
}

void AMJGameMode::RadioTrack(int32 Delta)
{
	if (RadioStations.Num() == 0)
	{
		return;
	}
	bRadioMuted = false;
	const int32 Count = RadioStations[FMath::Clamp(RadioStation, 0, RadioStations.Num() - 1)].Cues.Num();
	if (Count == 0) { return; }
	RadioIndex = ((RadioIndex + Delta) % Count + Count) % Count;
	PlayRadioTrack();
}

void AMJGameMode::RadioToggle()
{
	UMJAudio* Audio = UMJAudio::Get(this);
	if (!Audio || RadioStations.Num() == 0)
	{
		return;
	}
	bRadioMuted = !bRadioMuted;
	if (bRadioMuted)
	{
		Audio->StopLoop(TEXT("Radio"), 0.6f);
		if (Audio->IsLooping(TEXT("Pocket"))) { Audio->StopLoop(TEXT("Pocket"), 0.4f); }
		bRadioOn = false;
		RadioCue = NAME_None;
	}
	RadioShownAt = FPlatformTime::Seconds();
	UE_LOG(LogMJ, Log, TEXT("Radio: %s"), bRadioMuted ? TEXT("off") : TEXT("on"));
}

bool AMJGameMode::RadioCaption(FString& Out, float& Alpha) const
{
	// A few seconds after each change, in the cab and on foot. Volume is shown in the truck.
	const double Age = FPlatformTime::Seconds() - RadioShownAt;
	const AMJPlayerController* StayPC = Player();
	// Section 40a(7): while the radio plays in the truck, the caption stays up (with its volume).
	const bool bStays = bRadioOn && !bRadioMuted && StayPC && StayPC->Mode() == EMJPlayerMode::Truck;
	if (RadioStations.Num() == 0 || (!bStays && Age > 5.0))
	{
		return false;
	}
	Alpha = bStays ? 0.9f : FMath::Clamp((float)(5.0 - Age), 0.0f, 1.0f) * FMath::Clamp((float)Age * 4.0f, 0.0f, 1.0f);
	if (bRadioMuted)
	{
		Out = MJ::S(TEXT("hud.radio.off"));
		return true;
	}
	const FMJStation& Station = RadioStations[FMath::Clamp(RadioStation, 0, RadioStations.Num() - 1)];
	if (Station.Titles.Num() == 0)
	{
		return false;
	}
	Out = Station.Name + TEXT("  ·  ") + Station.Titles[FMath::Clamp(RadioIndex, 0, Station.Titles.Num() - 1)];
	const AMJPlayerController* CapPC = Player();
	if (CapPC && CapPC->Mode() == EMJPlayerMode::Truck)
	{
		if (const UMJAudio* RadioAudio = UMJAudio::Get(this)) { Out += FString::Printf(TEXT("  ·  vol %d"), FMath::RoundToInt(RadioAudio->RadioGain * 100.0f)); }
	}
	return true;
}

void AMJGameMode::StopMood(float FadeSeconds)
{
	UMJAudio* Audio = UMJAudio::Get(this);
	for (int32 i = 0; i < MoodCues.Num(); ++i)
	{
		if (Audio && !MoodCues[i].IsNone() && Audio->IsLooping(MoodCues[i])) { Audio->StopLoop(MoodCues[i], FadeSeconds); }
		MoodLevels[i] = 0.0f;
	}
}

void AMJGameMode::TickMood(float DeltaSeconds)
{
	// Brief 3.3: never a full silence with the radio off. One of five loops is chosen from the weather and the hour, and
	// the loops cross-fade over about six seconds; with the radio on, they all fade out under it.
	UMJAudio* Audio = UMJAudio::Get(this);
	if (!Audio || MoodCues.Num() < 5)
	{
		return;
	}
	enum { MoodCalm, MoodTense, MoodStorm, MoodBlack, MoodNight };
	int32 Want = MoodCalm;
	if (WeatherValues.Fury > 0.05f || EvacStage >= 4) { Want = MoodBlack; }
	else if (WeatherState == EMJWeather::Storm || StormNow >= 0.6f) { Want = MoodStorm; }
	else if (WeatherState == EMJWeather::Approaching || StormNow >= 0.25f) { Want = MoodTense; }
	else if (IsDark()) { Want = MoodNight; }
	const bool bQuiet = bRadioOn && !bRadioMuted;
	for (int32 i = 0; i < MoodCues.Num(); ++i)
	{
		if (MoodCues[i].IsNone())
		{
			continue;
		}
		const float Target = (!bQuiet && i == Want) ? 1.0f : 0.0f;
		MoodLevels[i] = FMath::FInterpConstantTo(MoodLevels[i], Target, DeltaSeconds, 1.0f / 6.0f);
		if (MoodLevels[i] > 0.001f)
		{
			Audio->StartLoop(MoodCues[i], EMJBus::Music, 0.6f * MoodLevels[i]); // starts it, or sets its level
		}
		else if (Audio->IsLooping(MoodCues[i]))
		{
			Audio->StopLoop(MoodCues[i], 0.2f);
		}
	}
}

void AMJGameMode::TickListen()
{
	// Where the player hears from, decided here only; the mix itself lives in UMJAudio (Docs/BANDE-SON.md, section 1).
	UMJAudio* Audio = UMJAudio::Get(this);
	const AMJPlayerController* PC = Player();
	if (!Audio)
	{
		return;
	}
	if (AppState == EMJApp::Playing || AppState == EMJApp::Departure)
	{
		const EMJPlayerMode Mode = PC ? PC->Mode() : EMJPlayerMode::Foot;
		// In the cab, the mask decides: up, the cab is heard almost as on Earth; down, through the helmet.
		const EMJListen InCab = (PC && PC->MaskDown() < 0.5f) ? EMJListen::CabVisorOpen : EMJListen::Cab;
		// Behind him (the mouse wheel) the view is out of the helmet, and so is the ear.
		const bool bBehind = Mode == EMJPlayerMode::Cinematic || (PC && PC->ThirdPerson());
		// With the windscreen gone (24d) the cab is open to the storm: heard through the helmet, as outside.
		const bool bOpenCab = Mission && Mission->Facts.bWindscreenBroken;
		// Chase in the truck is outside the helmet too (43a). First person in the cab keeps the cab mix.
		EMJListen Listen = bBehind ? EMJListen::ThirdPerson : EMJListen::Helmet;
		if (Mode == EMJPlayerMode::Truck && !bBehind)
		{
			Listen = bOpenCab ? EMJListen::Helmet : InCab;
		}
		Audio->SetListen(Listen);
		Audio->SetSpeaking(CommState == EMJComm::Speaking);
		// Lift-off: the roar covers everything; after it, a silence (the world comes back only slowly).
		Audio->SetHush(AppState == EMJApp::Departure && StateTime > 10.6f ? 0.85f : 0.0f);
	}
	else if (AppState != EMJApp::Paused)
	{
		Audio->SetListen(EMJListen::Free);
		Audio->SetSpeaking(false);
		Audio->SetHush(MJMovie::IsOpen() ? 1.0f : 0.0f); // a film in the player: the menu music steps back under it
	}
}

void AMJGameMode::TickBreath(float DeltaSeconds)
{
	// The breath in the helmet follows a continuous effort: walking, running, jumping, digging, a low suit.
	// It climbs within a couple of seconds and comes down slowly. Each breath is an inhale then an exhale.
	UMJAudio* Audio = UMJAudio::Get(this);
	const AMJCharacter* Pawn = Body();
	const AMJPlayerController* PC = Player();
	if (!Audio || !Pawn || !PC)
	{
		return;
	}
	const bool bFoot = PC->Mode() == EMJPlayerMode::Foot;
	const float Speed = Pawn->GetVelocity().Size2D();
	float Target = 0.0f;
	if (bFoot)
	{
		Target += 0.4f * FMath::Clamp(Speed / 450.0f, 0.0f, 1.0f);
		Target += 0.35f * Pawn->WindAgainst; // into the wind, every step costs more
		// Section 39: a run is work that builds: slow at first, then the breath is heavy and the run settles to a tired jog.
		if (Pawn->bSprinting && Speed > 150.0f) { Target += 0.15f + 0.4f * FMath::Clamp((Pawn->SprintTime() - 2.0f) / 6.0f, 0.0f, 1.0f); }
		if (Pawn->IsBounding()) { Target += 0.25f + 0.2f * Pawn->Elan(); } // section 34: bounds are work, but a rhythm, not a gasp
		if (PC->Act() == EMJAct::Holding) { Target += 0.35f; }
	}
	if (Mission->Facts.Suit < MJAgency::PanicAir) { Target += 0.15f; } // Cool Head: Elias panics later
	Target = FMath::Min(Target, 1.0f);
	// A jump costs a little breath, the landing a little more.
	const UCharacterMovementComponent* Move = Pawn->GetCharacterMovement();
	const bool bFalling = bFoot && Move && Move->IsFalling();
	if (bFalling && !bBreathFalling && Pawn->GetVelocity().Z > 100.0f && !Pawn->IsBounding()) { BreathEffort = FMath::Min(1.0f, BreathEffort + 0.12f); }
	if (!bFalling && bBreathFalling) { BreathEffort = FMath::Min(1.0f, BreathEffort + 0.05f); }
	bBreathFalling = bFalling;
	if (Target > BreathEffort) { BreathEffort = FMath::Min(Target, BreathEffort + (Target - BreathEffort) * FMath::Min(1.0f, DeltaSeconds * 0.6f) + 0.02f * DeltaSeconds); }
	else { BreathEffort = FMath::Max(Target, BreathEffort - 0.06f * DeltaSeconds); }

	// Only inside the closed helmet. The recorded breaths replace A_Breath_Loop (never started; StormWins
	// only stops it) and the old regulator click, so the same breath is not played twice.
	const bool bHelmSealed = PC->MaskDown() >= 0.99f;
	if (!bHelmSealed)
	{
		BreathClock = 0.0f;
		bBreathGotIn = false;
		return;
	}
	if (!bBreathShots)
	{
		bBreathShots = true;
		Audio->StopLoop(TEXT("A_Breath_Loop"), 0.25f);
	}

	// Quiet for the whole of Elias's line, and 0.3 s after it. Under the voices: the cue itself is already
	// quiet, and the gain stays under the voice bus.
	const bool bElias = CommState == EMJComm::Speaking && Line.Who == TEXT("elias");
	if (bElias) { BreathMute = 0.3f; }
	else { BreathMute = FMath::Max(0.0f, BreathMute - DeltaSeconds); }
	const bool bMute = bElias || BreathMute > 0.0f;
	// The gap follows the effort. A storm shortens it too, without changing how fast the suit empties.
	const float Strain = FMath::Min(1.0f, BreathEffort + 0.35f * FMath::Clamp(StormAmount(), 0.0f, 1.0f));
	const float Period = FMath::Lerp(4.4f, 2.2f, Strain);
	const float OutAt = FMath::Lerp(1.05f, 0.58f, Strain);
	const float Before = BreathClock;
	BreathClock += DeltaSeconds;
	auto PlayBreathShot = [&](bool bInhale)
	{
		int32 Which = FMath::RandRange(1, 3);
		if (Which == BreathVariant) { Which = Which % 3 + 1; }
		BreathVariant = Which;
		const bool bHardBreath = Strain >= 0.55f;
		const TCHAR* Kind = bHardBreath ? (bInhale ? TEXT("HardIn") : TEXT("HardOut")) : (bInhale ? TEXT("In") : TEXT("Out"));
		BreathCue = FName(*FString::Printf(TEXT("A_Breath_%s_%d"), Kind, Which));
		Audio->Play(BreathCue, FMath::Lerp(0.42f, 0.56f, Strain), 1.0f, EMJBus::Breath);
	};
	if (!bMute && Before == 0.0f)
	{
		PlayBreathShot(true);
		bBreathGotIn = true;
	}
	if (!bMute && bBreathGotIn && Before < OutAt && BreathClock >= OutAt)
	{
		PlayBreathShot(false);
		bBreathGotIn = false;
	}
	if (BreathClock >= Period)
	{
		BreathClock = 0.0f;
		bBreathGotIn = false;
	}
}

void AMJGameMode::TickLampHint(float DeltaSeconds)
{
	// Section 43a: at dusk a Tab key blinks until he holds Tab or 20 s pass. Once more if night comes and the lamp is still off.
	if (!Mission)
	{
		return;
	}
	const float Hour = Mission->Facts.Hour;
	const float Elev = MJSun::Elevation(Hour);
	const bool bEvening = Hour >= 12.0f && Hour < 24.0f;
	const bool bDusk = bEvening && Elev <= 8.0f && Elev >= -4.0f;
	if (Hour < 10.0f && Elev > 10.0f)
	{
		LampHintShows = 0; // a new morning: tonight can remind him again
	}
	const AMJPlayerController* PC = Player();
	// In the truck Tab holds the truck lights, not the helmet lamp. The reminder waits until he is on foot.
	if (!PC || PC->Mode() != EMJPlayerMode::Foot)
	{
		return;
	}
	if (Mission->Facts.bLampOn)
	{
		LampHintTime = 0.0f;
		if (LampHintShows < 2 && (bDusk || (bEvening && IsDark()))) { LampHintShows = 2; }
	}
	else if (LampHintTime <= 0.0f)
	{
		if (bDusk && LampHintShows == 0)
		{
			LampHintTime = 20.0f;
			LampHintShows = 1;
		}
		else if (bEvening && IsDark() && LampHintShows == 1)
		{
			LampHintTime = 20.0f;
			LampHintShows = 2;
		}
	}
	else if (PC && PC->LampHeld >= 0.35f)
	{
		LampHintTime = 0.0f; // holding Tab, not a tap that only opens the Comp
	}
	else
	{
		LampHintTime = FMath::Max(0.0f, LampHintTime - DeltaSeconds);
	}
}

void AMJGameMode::TickAmbience(float DeltaSeconds)
{
	// The wind's gusts, the sand on the visor, and the places that can be heard (Docs/BANDE-SON.md, section 3).
	UMJAudio* Audio = UMJAudio::Get(this);
	const AMJPlayerController* PC = Player();
	if (!Audio)
	{
		return;
	}
	GustClock -= DeltaSeconds;
	if (GustClock <= 0.0f)
	{
		int32 Index = FMath::RandRange(1, 3);
		if (Index == GustLast) { Index = Index % 3 + 1; }
		GustLast = Index;
		const bool bInside = Indoors(); // section 24: inside, a gust is only a muffled thump on the walls
		const float Strength = FMath::Lerp(0.35f, 0.95f, FMath::Max(StormNow, WeatherValues.Wind)) * FMath::FRandRange(0.8f, 1.1f) * (bInside ? 0.3f : 1.0f);
		Audio->Play(FName(*FString::Printf(TEXT("A_Amb_Gust_%d"), Index)), Strength, FMath::FRandRange(0.9f, 1.08f), EMJBus::Ambience);
		if ((!PC || PC->Mode() != EMJPlayerMode::Truck) && !bInside)
		{
			// In the open the sand reaches the visor; in the cab or the capsule it does not.
			Audio->Play(FName(*FString::Printf(TEXT("A_Helmet_Sand_%d"), Index)), 0.5f + 0.5f * StormNow, FMath::FRandRange(0.95f, 1.05f), EMJBus::Breath);
		}
		// The windier, the more often: a gust every half minute or so on a calm day, every few seconds in a storm.
		const float Often = FMath::Max(StormNow, WeatherValues.Wind);
		GustClock = FMath::FRandRange(FMath::Lerp(18.0f, 4.0f, Often), FMath::Lerp(45.0f, 10.0f, Often));
	}
	if (Audio->IsLooping(TEXT("A_Amb_Mars")))
	{
		Audio->SetLoopVolume(TEXT("A_Amb_Mars"), 0.55f + 0.45f * WeatherValues.Wind);
	}

	BedClock -= DeltaSeconds;
	if (BedClock > 0.0f)
	{
		return;
	}
	BedClock = 1.0f;
	// Places: the hub hums, panels and batteries crackle, the tunnel machine works far off. Built ones only.
	struct FBed { const TCHAR* Id; int32 Build; const TCHAR* Cue; float Volume; float Radius; };
	static const FBed Beds[] = {
		{ TEXT("HubPile"),       -1,                   TEXT("A_Amb_Hub"),      0.7f,  6000.0f },
		{ TEXT("Quarters"),      MJIds::Quarters,      TEXT("A_Amb_Hub"),      0.6f,  5000.0f },
		{ TEXT("Greenhouse"),    MJIds::Greenhouse,    TEXT("A_Amb_Hub"),      0.45f, 4000.0f },
		{ TEXT("SolarA"),        MJIds::SolarA,        TEXT("A_Amb_Electric"), 0.6f,  2500.0f },
		{ TEXT("SolarB"),        MJIds::SolarB,        TEXT("A_Amb_Electric"), 0.6f,  2500.0f },
		{ TEXT("PortableA"),     MJIds::PortableA,     TEXT("A_Amb_Electric"), 0.45f, 1800.0f },
		{ TEXT("PortableB"),     MJIds::PortableB,     TEXT("A_Amb_Electric"), 0.45f, 1800.0f },
		{ TEXT("ChargeStation"), MJIds::ChargeStation, TEXT("A_Amb_Electric"), 0.7f,  2500.0f },
		{ TEXT("TunnelMachine"), MJIds::TunnelMachine, TEXT("A_Amb_Machines"), 0.8f,  15000.0f },
	};
	for (const FBed& Bed : Beds)
	{
		const FName Key(*FString::Printf(TEXT("Bed_%s"), Bed.Id));
		AMJThing* Where = Thing(Bed.Id);
		const bool bOn = Where && (Bed.Build < 0 || Mission->Facts.IsBuilt(Bed.Build));
		if (bOn && !Audio->IsLooping(Key)) { Audio->StartLoop(Bed.Cue, EMJBus::Sfx, Bed.Volume, Where->GetRootComponent(), Key, Bed.Radius); }
		else if (!bOn && Audio->IsLooping(Key)) { Audio->StopLoop(Key, 1.0f); }
	}
}

void AMJGameMode::StartHubShot()
{
	// The hub used to finish as five or six small things in a plain of sand: the reward did not show. A slow circle around
	// the base, from the player's side, about 50 m out and 16 m up, then back to the player.
	AMJPlayerController* PC = Player();
	if (!PC || HubShotTime >= 0.0f || AppState != EMJApp::Playing || !Mission)
	{
		return;
	}
	// A rescue or a night's sleep already owns the view. The shot's ResetIgnoreMoveInput would hand control back in the middle.
	if (RescuePhase != EMJRescue::None || SleepState != EMJSleep::Awake)
	{
		bHubShotPending = true;
		return;
	}
	// Never take the view from a moving driver: wait until he is on foot or the truck has nearly stopped.
	const AMJTruck* Driven = PC->Mode() == EMJPlayerMode::Truck ? PC->DrivenTruck() : nullptr;
	if ((PC->Mode() != EMJPlayerMode::Foot && PC->Mode() != EMJPlayerMode::Truck) || (Driven && Driven->GetVelocity().Size() > 300.0f))
	{
		bHubShotPending = true;
		return;
	}
	bHubShotPending = false;
	FVector Sum = FVector::ZeroVector;
	int32 Count = 0;
	for (int32 i = 0; i < MJIds::NumBuilds; ++i)
	{
		if (MJIds::Builds[i].bGold && Mission->Facts.IsBuilt(i)) { Sum += BuildLocation(i); ++Count; }
	}
	if (Count == 0)
	{
		return;
	}
	HubShotCentre = Sum / Count;
	const FVector From = PC->GetPawn() ? PC->GetPawn()->GetActorLocation() : HubShotCentre - FVector(5000.0f, 0.0f, 0.0f);
	HubShotYaw = FMath::RadiansToDegrees(FMath::Atan2(From.Y - HubShotCentre.Y, From.X - HubShotCentre.X));
	if (!HubCamera)
	{
		HubCamera = GetWorld()->SpawnActor<ACameraActor>(HubShotCentre, FRotator::ZeroRotator);
		if (HubCamera)
		{
			HubCamera->GetCameraComponent()->SetFieldOfView(62.0f);
			HubCamera->GetCameraComponent()->bConstrainAspectRatio = false;
		}
	}
	if (!HubCamera)
	{
		return;
	}
	HubShotTime = 0.0f;
	TickHubShot(0.0f);
	HubShotReturn = PC->GetViewTarget();
	PC->SetIgnoreMoveInput(true);
	PC->SetIgnoreLookInput(true);
	PC->SetViewTargetWithBlend(HubCamera, 1.2f, VTBlend_EaseInOut, 2.0f);
	if (AMJHUD* H = Hud()) { H->SetHudVisible(false); } // outside view: cinematic only, no HUD
	UE_LOG(LogMJ, Log, TEXT("HubShot: start (%d pieces)"), Count);
}

void AMJGameMode::TickHubShot(float DeltaSeconds)
{
	if (bHubShotPending && HubShotTime < 0.0f) { StartHubShot(); }
	if (HubShotTime < 0.0f || !HubCamera)
	{
		return;
	}
	const float Length = 7.0f;
	HubShotTime += DeltaSeconds;
	const float T = FMath::Clamp(HubShotTime / Length, 0.0f, 1.0f);
	const float Yaw = FMath::DegreesToRadians(HubShotYaw + 40.0f * T);
	const float Radius = FMath::Lerp(5600.0f, 4400.0f, T);
	FVector At = HubShotCentre + FVector(FMath::Cos(Yaw), FMath::Sin(Yaw), 0.0f) * Radius;
	At.Z = GroundZ(At) + FMath::Lerp(1800.0f, 1300.0f, T);
	const FVector Look = HubShotCentre + FVector(0.0f, 0.0f, GroundZ(HubShotCentre) - HubShotCentre.Z + 350.0f);
	HubCamera->SetActorLocationAndRotation(At, (Look - At).Rotation());
	if (HubShotTime >= Length)
	{
		HubShotTime = -1.0f;
		if (AMJPlayerController* PC = Player())
		{
			PC->SetViewTargetWithBlend(HubShotReturn ? HubShotReturn.Get() : PC->GetPawn(), 1.0f, VTBlend_EaseInOut, 2.0f);
			PC->ResetIgnoreMoveInput();
			PC->ResetIgnoreLookInput();
		}
		if (AMJHUD* H = Hud()) { H->SetHudVisible(true); }
		HubShotReturn = nullptr;
		UE_LOG(LogMJ, Log, TEXT("HubShot: end"));
	}
}

// R2: the chair and the bunk in the capsule. Use sits him down (or lies him on the bunk): the body is set on the seat,
// collision off, the eye lowered; Use again or any step puts him back where he stood.
void AMJGameMode::ToggleSeat(AMJThing* Seat)
{
	AMJCharacter* Pawn = Body();
	AMJPlayerController* PC = Player();
	if (!Pawn || !PC)
	{
		return;
	}
	UCharacterMovementComponent* Move = Pawn->GetCharacterMovement();
	if (SeatedOn.IsValid())
	{
		Pawn->SetActorLocation(SeatReturn);
		Pawn->SetActorEnableCollision(true);
		if (Move) { Move->SetMovementMode(MOVE_Walking); }
		UE_LOG(LogMJ, Log, TEXT("Seat: up from %s"), *SeatedOn->Id.ToString());
		SeatedOn = nullptr;
		return;
	}
	if (!Seat || PC->Mode() != EMJPlayerMode::Foot)
	{
		return;
	}
	const bool bBunk = Seat->Index == 1;
	FVector Origin, Extent;
	Seat->GetActorBounds(true, Origin, Extent);
	SeatReturn = Pawn->GetActorLocation();
	SeatedOn = Seat;
	SeatClock = 0.0f;
	Pawn->SetActorEnableCollision(false);
	if (Move) { Move->StopMovementImmediately(); Move->SetMovementMode(MOVE_None); }
	// The body's centre over the seat: on the chair the eye ends up ~1.1 m over the floor, on the bunk ~0.75 m.
	const float FloorZ = Origin.Z - Extent.Z; // the foot of the chair or the bunk is the floor
	const float Half = Pawn->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	Pawn->SetActorLocation(FVector(Origin.X, Origin.Y, FloorZ + Half - (bBunk ? 80.0f : 40.0f)));
	if (bBunk) { PC->SetControlRotation(FRotator(25.0f, PC->GetControlRotation().Yaw, 0.0f)); }
	UE_LOG(LogMJ, Log, TEXT("Seat: %s on %s"), bBunk ? TEXT("lying") : TEXT("sitting"), *Seat->Id.ToString());
}

void AMJGameMode::TickSeat(float DeltaSeconds)
{
	if (!SeatedOn.IsValid())
	{
		return;
	}
	SeatClock += DeltaSeconds;
	const AMJPlayerController* PC = Player();
	const AMJCharacter* Pawn = Body();
	// A step gets him up (after a moment, so the key that sat him down does not), so does leaving foot mode.
	if (!PC || !Pawn || PC->Mode() != EMJPlayerMode::Foot || (SeatClock > 0.5f && Pawn->GetLastMovementInputVector().SizeSquared() > 0.25f))
	{
		ToggleSeat(nullptr);
	}
}