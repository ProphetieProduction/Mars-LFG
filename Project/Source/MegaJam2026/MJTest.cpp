// Test tooling: the scripted run (-MJAuto) that plays the whole path and takes the validation captures,
// and the automated tests. Capture and test tools are exempt from the state-machine rule (gabarit, section 4).
#include "MJGameMode.h"
#include "MJCore.h"
#include "MJPlayer.h"
#include "MJAgency.h"
#include "MJUi.h"
#include "MJMovie.h"
#include "MJWorld.h"
#include "MJStones.h"
#include "MJAudio.h"
#include "Camera/CameraComponent.h"
#include "Camera/CameraActor.h"
#include "MJTracks.h"
#include "Components/SpotLightComponent.h"
#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"
#include "MJUserSettings.h"
#include "Misc/AutomationTest.h"
#include "Kismet/GameplayStatics.h"
#include "Algo/IndexOf.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "HAL/FileManager.h"
#include "UnrealClient.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/DirectionalLight.h"
#include "Animation/SkeletalMeshActor.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "Components/SkeletalMeshComponent.h"

void AMJGameMode::Capture(const FString& Name)
{
	const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("..") / TEXT("Validation") / FDateTime::Now().ToString(TEXT("%Y-%m-%d")));
	IFileManager::Get().MakeDirectory(*Dir, true);
	const FString File = Dir / (Name + TEXT(".png"));
	FScreenshotRequest::RequestScreenshot(File, true, false);
	UE_LOG(LogMJ, Log, TEXT("Capture: %s"), *File);
}

/** Changes settings one by one and checks that something observable follows. Nothing is saved; the player's file is reloaded after. */
static void CheckSettings(AMJGameMode* GameMode)
{
	UMJUserSettings* S = UMJUserSettings::Get();
	UMJAudio* Audio = UMJAudio::Get(GameMode);
	if (!S || !Audio)
	{
		return;
	}
	int32 Done = 0, Passed = 0;
	auto Check = [&](const TCHAR* Name, bool bOk)
	{
		++Done;
		if (bOk) { ++Passed; }
		else { UE_LOG(LogMJ, Warning, TEXT("AutoRun: setting without visible effect: %s"), Name); }
	};
	auto Int = [](const TCHAR* Name) { const IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(Name); return V ? V->GetInt() : -999; };
	auto Float = [](const TCHAR* Name) { const IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(Name); return V ? V->GetFloat() : -999.0f; };

	S->Language = TEXT("fr"); S->ApplyCustom();
	Check(TEXT("language fr"), MJ::S(TEXT("menu.new")) == TEXT("Nouvelle partie"));
	S->Language = TEXT("en"); S->ApplyCustom();
	Check(TEXT("language en"), MJ::S(TEXT("menu.new")) == TEXT("New game"));

	S->MasterVolume = 1.0f; S->MusicVolume = 1.0f; S->AmbienceVolume = 1.0f; S->ApplyCustom();
	const float MusicFull = Audio->LoopVolumeNow(TEXT("A_Music_Menu"));
	const float AmbFull = Audio->LoopVolumeNow(TEXT("A_Amb_Mars"));
	S->MusicVolume = 0.25f; S->ApplyCustom();
	Check(TEXT("music volume"), MusicFull > 0.0f && FMath::IsNearlyEqual(Audio->LoopVolumeNow(TEXT("A_Music_Menu")), MusicFull * 0.25f, 0.01f));
	S->AmbienceVolume = 0.5f; S->ApplyCustom();
	Check(TEXT("ambience volume"), AmbFull > 0.0f && FMath::IsNearlyEqual(Audio->LoopVolumeNow(TEXT("A_Amb_Mars")), AmbFull * 0.5f, 0.01f));
	S->MasterVolume = 0.5f; S->ApplyCustom();
	Check(TEXT("master volume"), FMath::IsNearlyEqual(Audio->LoopVolumeNow(TEXT("A_Music_Menu")), MusicFull * 0.125f, 0.01f));
	Audio->StartLoop(TEXT("A_Radio_Static"), EMJBus::Voice, 0.3f, nullptr, TEXT("TestVoice"));
	S->VoiceVolume = 1.0f; S->ApplyCustom();
	const float VoiceFull = Audio->LoopVolumeNow(TEXT("TestVoice"));
	S->VoiceVolume = 0.5f; S->ApplyCustom();
	Check(TEXT("voice volume"), VoiceFull > 0.0f && FMath::IsNearlyEqual(Audio->LoopVolumeNow(TEXT("TestVoice")), VoiceFull * 0.5f, 0.01f));
	Audio->StopLoop(TEXT("TestVoice"), 0.05f);

	S->Gamma = 2.6f; S->ApplyCustom();
	Check(TEXT("gamma"), GEngine && FMath::IsNearlyEqual(GEngine->DisplayGamma, 2.6f, 0.01f));
	S->AntiAliasing = 2; S->ApplyCustom();
	Check(TEXT("anti-aliasing TAA"), Int(TEXT("r.AntiAliasingMethod")) == 2);
	S->AntiAliasing = 1; S->ApplyCustom();
	Check(TEXT("anti-aliasing FXAA"), Int(TEXT("r.AntiAliasingMethod")) == 1);
	S->RenderScale = 70; S->ApplyCustom();
	Check(TEXT("render scale 70"), FMath::IsNearlyEqual(Float(TEXT("r.ScreenPercentage")), 70.0f, 0.5f));
	S->RenderScale = 0; S->ApplyCustom();
	Check(TEXT("render scale auto"), FMath::IsNearlyEqual(Float(TEXT("r.ScreenPercentage")), 0.0f, 0.5f));

	S->SetVSyncEnabled(true); S->ApplyNonResolutionSettings();
	Check(TEXT("vertical sync on"), Int(TEXT("r.VSync")) == 1);
	S->SetVSyncEnabled(false); S->ApplyNonResolutionSettings();
	Check(TEXT("vertical sync off"), Int(TEXT("r.VSync")) == 0);
	S->SetFrameRateLimit(60.0f); S->ApplyNonResolutionSettings();
	Check(TEXT("frame rate limit"), FMath::IsNearlyEqual(Float(TEXT("t.MaxFPS")), 60.0f, 0.5f));
	S->SetOverallScalabilityLevel(0); S->ApplyNonResolutionSettings();
	const int32 LowShadows = Int(TEXT("sg.ShadowQuality"));
	S->SetOverallScalabilityLevel(3); S->ApplyNonResolutionSettings();
	Check(TEXT("graphics quality"), LowShadows == 0 && Int(TEXT("sg.ShadowQuality")) == 3);

	S->Difficulty = 0; const float Gentle = S->SuitDrainScale();
	S->Difficulty = 2;
	Check(TEXT("difficulty"), Gentle < 1.0f && S->SuitDrainScale() > 1.0f);
	Check(TEXT("truck start charge"), MJIds::TruckStart(0) == 50.0f && MJIds::TruckStart(1) == 25.0f && MJIds::TruckStart(2) == 100.0f);
	S->TextSize = 2; const float Large = S->TextScale();
	S->TextSize = 0;
	Check(TEXT("text size"), Large > 1.0f && S->TextScale() < 1.0f);
	S->bReduceMotion = true;
	Check(TEXT("reduce motion"), !S->MotionAllowed());

	// Back to what the player had.
	S->LoadSettings(true);
	S->ApplyNonResolutionSettings();
	UE_LOG(LogMJ, Log, TEXT("AutoRun: settings check: %d of %d effects confirmed"), Passed, Done);
}

static FVector AutoFrom = FVector::ZeroVector;
static int32 AutoSub = 0;
static int32 StormClockWas = 1; // scene "stormclock": the player's difficulty, put back at the end
static float StormClockMaxFpsWas = -1.0f; // scene "stormclock": t.MaxFPS and r.VSync, put back at the end
static int32 StormClockVSyncWas = -1;
static FName R10HeardBreath = NAME_None;
static FName R10HeardTick = NAME_None;

void AMJGameMode::TickAuto(float DeltaSeconds)
{
	UMJGameInstance* Instance = GetGameInstance<UMJGameInstance>();
	AMJHUD* H = Hud();
	AMJPlayerController* PC = Player();
	AMJCharacter* Pawn = Body();
	if (!Instance || !H || !PC || !Pawn)
	{
		return;
	}
	const float Real = FMath::Min((float)FApp::GetDeltaTime(), 0.2f);
	Instance->AutoClock += Real;
	if (AppState == EMJApp::Playing)
	{
		Instance->FpsSeconds += FApp::GetDeltaTime();
		++Instance->FpsFrames;
	}
	int32& Step = Instance->AutoStep;
	int32 StopAt = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("MJAutoStop="), StopAt) && Step >= StopAt)
	{
		EndAutoRun();
		return;
	}
	float& Clock = Instance->AutoClock;
	auto Next = [&]() { ++Step; Clock = 0.0f; AutoSub = 0; };
	auto After = [&](float Seconds) { return Clock >= Seconds; };

	// Stand a few metres from a thing, looking at it.
	auto StandBy = [&](const FVector& Target, float Distance, float YawFrom)
	{
		const FVector Offset = FRotator(0.0f, YawFrom, 0.0f).Vector() * Distance;
		FVector At = Target + Offset;
		At.Z = GroundZ(At) + 100.0f;
		if (PC->Mode() == EMJPlayerMode::Truck) { PC->ExitTruck(); }
		Pawn->SetActorLocation(At);
		Pawn->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
		PC->SetControlRotation((Target + FVector(0, 0, 60.0f) - (At + FVector(0, 0, 66.0f))).Rotation());
	};
	auto ThingAt = [&](const TCHAR* Id) { const AMJThing* T = Thing(Id); return T ? T->GetActorLocation() : FVector::ZeroVector; };

	// Use a thing the way a player does: find a place to stand within reach, aim at it, press the Use action and hold it
	// until the game reacts. Falls back to a direct call (with a warning) so the run can go on and the failure is visible.
	static int32 ReachTry = 0, ReachPhase = 0;
	int32& Sub = AutoSub;
	static float ReachClock = 0.0f;
	static FVector ReachAim = FVector::ZeroVector;
	auto ReachUse = [&](AActor* A, TFunctionRef<bool()> Done, bool bPlace = true) -> bool
	{
		auto Finish = [&]() { PC->AutoUse = false; PC->AutoUseEdge = false; ReachTry = 0; ReachPhase = 0; ReachClock = 0.0f; return true; };
		if (!A) { return Finish(); }
		if (ReachPhase == 0)
		{
			if (ReachTry >= 12)
			{
				UE_LOG(LogMJ, Warning, TEXT("AutoRun: reach: %s could NOT be used by aiming; direct call instead"), *A->GetName());
				Use(A);
				return Finish();
			}
			FVector Origin, Extent;
			A->GetActorBounds(true, Origin, Extent);
			if (PC->Mode() == EMJPlayerMode::Truck) { PC->ExitTruck(); }
			if (!bPlace)
			{
				ReachAim = Origin;
				ReachTry = 11; // one try only, from where the player stands
			}
			else
			{
				FVector Centre = Origin;
				if (Extent.Z > 100.0f) { Centre.Z = GroundZ(Origin) + 120.0f; }
				// Aim at what shows above the sand. A half-buried thing that the default height misses (under the sand,
				// or over its top): aim low in what shows, where it is solid.
				const float Sand = GroundZ(Origin);
				const float Top = Origin.Z + Extent.Z;
				if (Top > Sand + 20.0f && (Centre.Z < Sand + 10.0f || Centre.Z > Top - 10.0f)) { Centre.Z = Sand + 0.35f * (Top - Sand); }
				const FVector Dir = FRotator(0.0f, ReachTry * 30.0f, 0.0f).Vector();
				const float Radius = FVector2D(Extent.X, Extent.Y).Size();
				FHitResult Hit;
				FCollisionQueryParams Query(TEXT("MJAutoReach"), true, Pawn);
				const bool bHit = GetWorld()->LineTraceSingleByChannel(Hit, Centre + Dir * (Radius + 400.0f), Centre - Dir * Radius, ECC_Visibility, Query);
				if (!bHit || Hit.GetActor() != A) { ++ReachTry; return false; }
				FVector Stand = Hit.ImpactPoint + Dir * 150.0f;
				FHitResult Floor;
				if (!GetWorld()->LineTraceSingleByChannel(Floor, Stand + FVector(0, 0, 150.0f), Stand - FVector(0, 0, 1500.0f), ECC_Visibility, Query)) { ++ReachTry; return false; }
				Stand.Z = Floor.ImpactPoint.Z + 92.0f;
				FHitResult Body;
				if (GetWorld()->SweepSingleByChannel(Body, Stand + FVector(0, 0, 4.0f), Stand + FVector(0, 0, 5.0f), FQuat::Identity, ECC_Pawn, FCollisionShape::MakeCapsule(34.0f, 88.0f), Query)) { ++ReachTry; return false; }
				ReachAim = Hit.ImpactPoint;
				Pawn->SetActorLocation(Stand);
				Pawn->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
			}
			ReachPhase = 1;
			ReachClock = 0.0f;
			return false;
		}
		ReachClock += Real;
		PC->SetControlRotation((ReachAim - Pawn->Camera->GetComponentLocation()).Rotation());
		if (ReachPhase == 1)
		{
			if (ReachClock > 0.25f && PC->Focus.Get() == A && PC->bFocusAvailable)
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: reach: %s in focus (try %d, %.0f cm away), pressing Use"), *A->GetName(), ReachTry, FVector::Dist(ReachAim, Pawn->Camera->GetComponentLocation()));
				PC->AutoUse = true;
				PC->AutoUseEdge = true;
				ReachPhase = 2;
				ReachClock = 0.0f;
			}
			else if (ReachClock > 0.7f) { ++ReachTry; ReachPhase = 0; }
			return false;
		}
		PC->AutoUseEdge = false;
		if (Done())
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: reach: %s used by aim and key (%.1f s)"), *A->GetName(), ReachClock);
			return Finish();
		}
		if (ReachClock > 8.0f)
		{
			UE_LOG(LogMJ, Warning, TEXT("AutoRun: reach: %s in focus but the key did nothing; direct call instead"), *A->GetName());
			Use(A);
			return Finish();
		}
		return false;
	};
	const FMJFacts& F = Mission->Facts;
	// An object is looked at, then taken from its card, as a player does: Use opens the card, a confirmation takes it.
	auto Take = [&](const TCHAR* Id)
	{
		AMJThing* T = Thing(Id);
		return ReachUse(T, [&]()
		{
			if (PC->Act() == EMJAct::Inspecting && PC->ActAge > 0.5f) { PC->ConfirmAct(); }
			return !T->bUsable;
		});
	};
	// Park the truck somewhere (the scripted run does not drive the long legs).
	auto ParkTruck = [&](const FVector& Near, float Distance, float YawFrom)
	{
		if (PC->Mode() == EMJPlayerMode::Truck) { PC->ExitTruck(); }
		FVector At = Near + FRotator(0.0f, YawFrom, 0.0f).Vector() * Distance;
		At.Z = GroundZ(At) + 130.0f;
		Truck->SetActorLocationAndRotation(At, FRotator(0.0f, YawFrom + 90.0f, 0.0f));
		Truck->SnapToGround();
	};
	auto Robots3 = [&]() { return F.RobotsOnline(); };
	auto LogR9 = [&](const TCHAR* R9Where)
	{
		UE_LOG(LogMJ, Log, TEXT("AutoRun: r9 %s: gear %d / 4 missing [%s], truck battery %d %%, tank %d / %d, ship %d / %d (%d%%)"),
			R9Where,
			F.GearCount(),
			*MissingGearList(),
			MJStyle::Whole(F.TruckCharge),
			MJStyle::Whole(F.TrailerFuel), MJStyle::Whole(MJIds::TrailerTank),
			MJStyle::Whole(F.ShipFuel), MJStyle::Whole(MJIds::ShipTank),
			MJStyle::TankPercent(F.ShipFuel, MJIds::ShipTank));
	};

	if (Step >= 800 && Step < 810)
	{
		if (!BreathCue.IsNone() && BreathCue != R10HeardBreath)
		{
			R10HeardBreath = BreathCue;
			UE_LOG(LogMJ, Log, TEXT("AutoRun: r10 breath %s"), *BreathCue.ToString());
		}
		if (!PC->VisorTickCue.IsNone() && PC->VisorTickCue != R10HeardTick)
		{
			R10HeardTick = PC->VisorTickCue;
			UE_LOG(LogMJ, Log, TEXT("AutoRun: r10 visor tick %s"), *PC->VisorTickCue.ToString());
		}
	}

	switch (Step)
	{
	case 0:
		if (AppState == EMJApp::MainMenu && After(5.0f))
		{
			// -MJScene=<name>: go straight to one moment of the game, for a quick look at a change there.
			FString Scene;
			static const TCHAR* Scenes[] = { TEXT("liftoff"), TEXT("drive"), TEXT("body"), TEXT("listen"), TEXT("breath"), TEXT("voice"), TEXT("sky"), TEXT("weather"), TEXT("wind"), TEXT("fuel"), TEXT("-"), TEXT("drift"), TEXT("sand"), TEXT("mask"), TEXT("view"), TEXT("ankles"), TEXT("sidestep"), TEXT("cabstorm"), TEXT("stones"), TEXT("wipers"), TEXT("shelter"), TEXT("missions"), TEXT("loose"), TEXT("sleep"), TEXT("bounds"), TEXT("helmet"), TEXT("rescue") }; // steps 300, 310, ... rescue is 560
			const bool bScene = FParse::Value(FCommandLine::Get(), TEXT("MJScene="), Scene);
			// Scene "player": the video player from the Credits page, no game started (step 600).
			if (bScene && Scene == TEXT("player")) { Step = 600; Clock = 0.0f; Sub = 0; break; }
			if (bScene && Scene == TEXT("endfilm")) { Step = 610; Clock = 0.0f; Sub = 0; break; }
			if (bScene && Scene == TEXT("bootkeys")) { Step = 620; Clock = 0.0f; Sub = 0; break; }
			if (bScene && Scene == TEXT("credsweep")) { Step = 630; Clock = 0.0f; Sub = 0; break; }
			if (bScene && Scene == TEXT("launch")) { Step = 640; Clock = 0.0f; Sub = 0; break; }
			if (bScene && Scene == TEXT("stormclock")) { Step = 650; Clock = 0.0f; Sub = 0; break; }
			if (bScene && Scene == TEXT("integ335")) { NewGame(); Step = 660; Clock = 0.0f; Sub = 0; break; }
			if (bScene && Scene == TEXT("r2")) { NewGame(); Step = 680; Clock = 0.0f; Sub = 0; break; }
			if (bScene && Scene == TEXT("r2walk")) { NewGame(); Step = 700; Clock = 0.0f; Sub = 0; break; }
			if (bScene && Scene == TEXT("r3")) { NewGame(); Step = 720; Clock = 0.0f; Sub = 0; break; }
			if (bScene && Scene == TEXT("r8")) { NewGame(); Step = 740; Clock = 0.0f; Sub = 0; break; }
			if (bScene && Scene == TEXT("r8b")) { NewGame(); Step = 742; Clock = 0.0f; Sub = 0; break; }
			if (bScene && Scene == TEXT("r4")) { NewGame(); Step = 760; Clock = 0.0f; Sub = 0; break; }
			if (bScene && Scene == TEXT("r9")) { NewGame(); Step = 780; Clock = 0.0f; Sub = 0; break; }
			if (bScene && Scene == TEXT("truckshots")) { NewGame(); Step = 820; Clock = 0.0f; Sub = 0; break; }
			if (bScene && Scene == TEXT("r10")) { NewGame(); R10HeardBreath = NAME_None; R10HeardTick = NAME_None; Step = 800; Clock = 0.0f; Sub = 0; break; }
			const int32 SceneIndex = bScene ? Algo::IndexOf(Scenes, Scene) : INDEX_NONE;
			if (SceneIndex != INDEX_NONE) { NewGame(); Step = 300 + 10 * SceneIndex; Clock = 0.0f; Sub = 0; break; }
			Capture(TEXT("01_menu_main"));
			Next();
		}
		break;
	case 1: if (After(0.5f)) { H->OpenSettings(EMJSettingsTab::Language); Next(); } break;
	case 2: case 3: case 4: case 5: case 6: case 7: case 8:
		if (After(0.9f))
		{
			static const TCHAR* Names[] = { TEXT("language"), TEXT("controls"), TEXT("keys"), TEXT("audio"), TEXT("video"), TEXT("game"), TEXT("accessibility") };
			Capture(FString::Printf(TEXT("02_settings_%d_%s"), Step - 1, Names[Step - 2]));
			Next();
		}
		else if (Clock - Real <= 0.0f && Step > 2)
		{
			H->SelectTab(Step - 2);
		}
		break;
	case 9: if (After(0.5f)) { H->Back(); CheckSettings(this); H->OpenCredits(); Next(); } break;
	case 10: if (After(1.0f)) { Capture(TEXT("03_credits")); Next(); } break;
	case 11:
		// New game asks for the mode: each card lit in turn, then the one from the settings (unchanged) starts the game.
		if (Sub == 0 && After(0.5f)) { H->Back(); H->OpenNewGame(); Sub = 1; Clock = 0.0f; }
		else if (Sub >= 1 && Sub <= 3 && After(1.0f))
		{
			H->Hover(Sub - 1, 0);
			if (Clock >= 1.6f) { Capture(FString::Printf(TEXT("03b_newgame_mode_%d"), Sub)); ++Sub; Clock = 0.0f; }
		}
		else if (Sub == 4 && After(0.5f))
		{
			const int32 Mode = UMJUserSettings::Get()->Difficulty;
			H->Hover(Mode, 0);
			H->Activate();
			UE_LOG(LogMJ, Log, TEXT("AutoRun: new game in mode %d, truck battery %.0f %%"), Mode, F.TruckCharge);
			Next();
		}
		break;
	case 12: if (After(0.35f)) { Capture(TEXT("04_transition_a")); Next(); } break;
	case 13: if (After(0.9f)) { Capture(TEXT("04_transition_b")); Next(); } break;
	case 14: if (After(1.6f)) { Capture(TEXT("04_transition_c")); Next(); } break;
	case 15: if (AppState == EMJApp::Playing && After(4.0f)) { Capture(TEXT("05_objective1_comp")); Next(); } break;
	case 16: if (After(0.5f)) { PC->SetComp(EMJCompState::Closed); UMJUserSettings::Get()->FieldOfView = 105.0f; Next(); } break;
	case 17: if (After(1.0f)) { UE_LOG(LogMJ, Log, TEXT("AutoRun: field of view setting reaches the camera: %s"), FMath::IsNearlyEqual(Pawn->Camera->FieldOfView, 105.0f, 0.1f) ? TEXT("yes") : TEXT("NO")); UMJUserSettings::Get()->LoadSettings(true); PC->SetControlRotation(FRotator(-5.0f, Pawn->GetActorRotation().Yaw, 0.0f)); Capture(TEXT("05_capsule_porthole")); Next(); } break;
	case 18: if (After(0.6f) && ReachUse(Thing(TEXT("Hatch")), [&]() { return F.bHatchOpen; }, false)) { Next(); } break;
	case 19:
		if (After(2.2f))
		{
			const AMJThing* Capsule = Thing(TEXT("Capsule"));
			PC->SetControlRotation(Capsule->GetActorRotation());
			Capture(TEXT("06_objective2_hatch_open"));
			Next();
		}
		break;
	case 20:
	{
		// Walk out through the doorway on foot, as a player would: proves the way out is physically open.
		const AMJThing* Capsule = Thing(TEXT("Capsule"));
		if (!Mission->Facts.bExited && !After(12.0f))
		{
			PC->SetControlRotation(Capsule->GetActorRotation());
			Pawn->AddMovementInput(Capsule->GetActorForwardVector(), 1.0f);
		}
		else
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: walked out of the capsule: %s (%.1f s)"), Mission->Facts.bExited ? TEXT("yes") : TEXT("NO"), Clock);
			StandBy(ThingAt(TEXT("Wreck")), 3600.0f, Capsule->GetActorRotation().Yaw + 60.0f);
			Next();
		}
		break;
	}
	case 21: if (After(2.0f)) { Capture(TEXT("06_objective2_site")); Next(); } break;
	case 22:
	{
		// The Mars lope: hurry for three seconds and count the hops (time off the ground).
		static float Air = 0.0f; static FVector From;
		if (Sub == 0) { From = Pawn->GetActorLocation(); Air = 0.0f; Sub = 1; }
		PC->SetControlRotation(FRotator(0.0f, 100.0f, 0.0f));
		Pawn->bSprinting = true;
		Pawn->AddMovementInput(FRotator(0.0f, 100.0f, 0.0f).Vector(), 1.0f);
		if (Pawn->GetCharacterMovement()->IsFalling()) { Air += Real; }
		if (Sub == 1 && After(1.6f)) { Capture(TEXT("06_lope")); Sub = 2; }
		if (After(3.0f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: lope: %.1f m in 3 s, %.0f %% of it off the ground"), FVector::Dist2D(From, Pawn->GetActorLocation()) / 100.0f, Air / 3.0f * 100.0f);
			Pawn->bSprinting = false;
			StandBy(ThingAt(TEXT("Gear_ToolKit")), 260.0f, 200.0f);
			Next();
		}
		break;
	}
	case 23:
		if (After(1.2f))
		{
			if (Sub == 0) { Capture(TEXT("07_objective3_gear_buried")); Sub = 1; }
			else if (Sub == 1)
			{
				// Open the card and photograph it before taking the object.
				AMJThing* Kit = Thing(TEXT("Gear_ToolKit"));
				if (ReachUse(Kit, [&]() { return PC->Act() == EMJAct::Inspecting && PC->ActAge > 0.8f; })) { Capture(TEXT("07_objective3_card")); Sub = 2; Clock = 1.2f; }
			}
			else if (Sub == 2) { if (After(1.8f)) { PC->ConfirmAct(); Sub = 3; } }
			else if (Take(TEXT("Gear_SupplyCrate"))) { Next(); }
		}
		break;
	case 24: if (After(0.5f)) { StandBy(ThingAt(TEXT("Panel")), 380.0f, 60.0f); Next(); } break;
	case 25:
		if (After(1.2f))
		{
			if (Sub == 0) { Capture(TEXT("07_objective3_panel")); Sub = 1; }
			else if (ReachUse(Thing(TEXT("Panel")), [&]() { return F.bPanelMoved; })) { StandBy(ThingAt(TEXT("Panel")), 380.0f, 60.0f); Next(); }
		}
		break;
	case 26: if (After(2.4f) && Take(TEXT("Gear_PowerCell"))) { Next(); } break;
	case 27: if (After(0.5f)) { StandBy(ThingAt(TEXT("Gear_DrillControl")), 480.0f, 160.0f); Next(); } break;
	case 28:
		if (After(1.2f))
		{
			if (Sub == 0) { Capture(TEXT("07_objective3_ramp")); Sub = 1; }
			else if (Take(TEXT("Gear_DrillControl"))) { Next(); }
		}
		break;
	case 29: if (After(0.6f) && Take(TEXT("HelmetLamp"))) { UE_LOG(LogMJ, Log, TEXT("AutoRun: helmet lamp found: %s"), F.bLamp ? TEXT("yes") : TEXT("NO")); Next(); } break;
	case 30: if (After(0.6f) && Take(TEXT("Kit_PortableA"))) { UE_LOG(LogMJ, Log, TEXT("AutoRun: portable kit carried: %s"), CarriedKit() >= 0 ? TEXT("yes") : TEXT("NO")); Next(); } break;
	case 31:
		// Pale-blue placement: outline on open ground, turned, confirmed. A robot will unfold it there.
		if (Sub == 0 && After(0.8f))
		{
			StandBy(ThingAt(TEXT("Wreck")) + FVector(-3000.0f, 3600.0f, 0.0f), 600.0f, 0.0f);
			PC->SetControlRotation(FRotator(-22.0f, 200.0f, 0.0f));
			Sub = 1; Clock = 0.0f;
		}
		else if (Sub == 1 && After(1.0f)) { PC->SetControlRotation(FRotator(-22.0f, 200.0f, 0.0f)); PC->BeginPlacing(CarriedKit()); Sub = 2; Clock = 0.0f; }
		else if (Sub == 2 && After(1.0f))
		{
			if (const AMJThing* Ghost = Ghosts[MJIds::PortableA])
			{
				FVector O, E; Ghost->GetActorBounds(false, O, E, false);
				UE_LOG(LogMJ, Log, TEXT("AutoRun: blue outline: hidden %d, at %s, extent %s, %.0f cm from the eye, mesh %s"), Ghost->IsHidden() ? 1 : 0, *O.ToCompactString(), *E.ToCompactString(), FVector::Dist(O, Pawn->Camera->GetComponentLocation()), *GetNameSafe(Ghost->Mesh->GetStaticMesh()));
			}
			else { UE_LOG(LogMJ, Warning, TEXT("AutoRun: blue outline was never created")); }
			Capture(TEXT("08_blue_placement")); Sub = 3; Clock = 0.0f;
		}
		else if (Sub == 3 && After(0.6f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: blue placement valid: %s"), PC->bPlaceValid ? TEXT("yes") : TEXT("NO"));
			PC->ConfirmAct();
			UE_LOG(LogMJ, Log, TEXT("AutoRun: portable panels ordered: %s"), F.BuildState(MJIds::PortableA) == EMJBuildState::Ordered ? TEXT("yes") : TEXT("NO"));
			Next();
		}
		break;
	case 32: if (After(0.5f)) { StandBy(Truck->GetActorLocation(), 900.0f, 250.0f); Next(); } break;
	case 33:
		if (After(1.2f))
		{
			if (Sub == 0) { Capture(TEXT("08_objective4_truck")); Sub = 1; }
			else if (ReachUse(Truck, [&]() { return F.bTruckReady; })) { Next(); }
		}
		break;
	case 34: if (After(1.0f) && ReachUse(Truck, [&]() { return PC->Mode() == EMJPlayerMode::Truck; })) { PC->AutoThrottle = 1.0f; AutoFrom = Truck->GetActorLocation(); Next(); } break;
	case 35:
		if (After(5.0f))
		{
			Capture(TEXT("08_objective4_driving"));
			UE_LOG(LogMJ, Log, TEXT("AutoRun: truck drove %.1f m in 5 s, now at %.0f km/h, battery %.0f %%"), FVector::Dist(AutoFrom, Truck->GetActorLocation()) / 100.0f, Truck->SpeedMs() * 3.6f, F.TruckCharge);
			PC->AutoThrottle = 0.0f;
			Next();
		}
		break;
	case 36: if (After(2.5f)) { RequestPause(); Next(); } break;
	case 37: if (After(1.0f)) { Capture(TEXT("09_pause")); SaveSlot(1); Next(); } break;
	case 38: if (After(0.6f)) { Resume(); Next(); } break;
	case 39: if (After(0.5f)) { Next(); LoadSlot(1); } break; // reloads the level: proves a game can be resumed
	case 40:
		if (AppState == EMJApp::Playing && After(4.0f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: resumed: gear %d, lamp %s, portable panels state %d"), F.GearCount(), F.bLamp ? TEXT("yes") : TEXT("no"), (int32)F.BuildState(MJIds::PortableA));
			Capture(TEXT("10_resumed_from_save"));
			WorkScale = 6.0f; // the scripted run does not wait a real half hour for the robots
			Next();
		}
		break;
	case 41: if (After(0.5f)) { ParkTruck(ThingAt(TEXT("Drill1")), 1500.0f, 200.0f); StandBy(ThingAt(TEXT("Drill1")), 1100.0f, 170.0f); Next(); } break;
	case 42: if (After(1.0f) && ReachUse(Thing(TEXT("Drill1")), [&]() { return F.HasDrill(0); })) { StandBy(ThingAt(TEXT("Drill1")), 1100.0f, 170.0f); Next(); } break;
	case 43:
		if (After(1.5f))
		{
			if (Sub == 0) { Capture(TEXT("11_objective5_drill1")); Sub = 1; }
			else if (ReachUse(Thing(TEXT("Drill2")), [&]() { return F.HasDrill(1); })) { StandBy(ThingAt(TEXT("Drill2")), 1100.0f, 190.0f); Next(); }
		}
		break;
	case 44: if (After(1.5f)) { Capture(TEXT("11_objective5_drill2")); Next(); } break;
	case 45:
		// Robot B waits out of range at refinery 1: coming near puts it on the network.
		if (Sub == 0 && After(0.5f)) { StandBy(Robot(1)->GetActorLocation(), 500.0f, 200.0f); Sub = 1; Clock = 0.0f; }
		else if (Sub == 1 && After(2.0f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: robot B joined on approach: %s (online %d)"), F.Robots[1].Link == 2 ? TEXT("yes") : TEXT("NO"), Robots3());
			Capture(TEXT("11_refinery_robot_b"));
			Next();
		}
		break;
	case 46: if (After(0.5f)) { StandBy(ThingAt(TEXT("HubPile")), 1300.0f, 100.0f); Next(); } break;
	case 47:
		if (After(1.2f))
		{
			if (Sub == 0) { Capture(TEXT("12_objective6_pile")); Sub = 1; }
			else if (ReachUse(Thing(TEXT("HubPile")), [&]() { return PC->Act() == EMJAct::Inspecting && PC->ActAge > 0.8f; })) { Next(); }
		}
		break;
	case 48: if (After(0.6f)) { Capture(TEXT("12_objective6_kit_card")); Next(); } break;
	case 49: if (After(0.8f)) { PC->CardIndex = 0; PC->ConfirmAct(); PC->SetControlRotation((BuildLocation(MJIds::Greenhouse) - Pawn->GetActorLocation()).Rotation()); Next(); } break;
	case 50:
		if (After(1.2f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: gold placement open: %s"), PC->Act() == EMJAct::PlacingGold ? TEXT("yes") : TEXT("NO"));
			Capture(TEXT("12_objective6_gold_place"));
			Next();
		}
		break;
	case 51:
		if (After(0.8f))
		{
			PC->ConfirmAct();
			UE_LOG(LogMJ, Log, TEXT("AutoRun: greenhouse ordered at its gold place: %s"), F.BuildState(MJIds::Greenhouse) == EMJBuildState::Ordered ? TEXT("yes") : TEXT("NO"));
			// The other kits: placed by direct call (the card and the gold confirmation are proven above).
			for (const int32 Build : { MJIds::SolarA, MJIds::Quarters, MJIds::SolarB, MJIds::ChargeStation }) { OrderBuild(Build); }
			Next();
		}
		break;
	case 52:
		// The Comp window: a robot's priorities, moved by the keys' own entry point.
		if (Sub == 0 && After(1.0f)) { PC->SetComp(EMJCompState::Open); PC->CompPick(0, 2); Sub = 1; Clock = 0.0f; }
		else if (Sub == 1 && After(1.2f)) { Capture(TEXT("12_comp_robot")); Sub = 2; Clock = 0.0f; }
		else if (Sub == 2 && After(0.5f))
		{
			const EMJPriority Was = F.Robots[0].Order[1];
			PC->CompPick(3, 2); // second priority is sheet row 2 (the passive is row 0), one step down
			UE_LOG(LogMJ, Log, TEXT("AutoRun: priority moved in the Comp: %s"), F.Robots[0].Order[2] == Was ? TEXT("yes") : TEXT("NO"));
			PC->CompPick(2, 3); // and back up
			PC->CompPick(0, 1);
			Sub = 3; Clock = 0.0f;
		}
		else if (Sub == 3 && After(0.8f)) { Capture(TEXT("12_comp_suit")); PC->CompPick(0, 5); Sub = 4; Clock = 0.0f; }
		else if (Sub == 4 && After(0.8f)) { Capture(TEXT("12_comp_truck")); PC->CompPick(0, 6); Sub = 5; Clock = 0.0f; }
		else if (Sub == 5 && After(0.8f)) { Capture(TEXT("12_comp_fuel")); PC->CompPick(0, 0); PC->CompPick(1, 1); Sub = 6; Clock = 0.0f; }
		else if (Sub == 6 && After(1.5f)) { Capture(TEXT("12_comp_garf_report")); PC->SetComp(EMJCompState::Closed); Next(); }
		break;
	case 53:
		// Watch the robots build: a capture while the work is under way, then wait for the three hub modules.
		if (Sub == 0 && After(6.0f)) { StandBy(BuildLocation(MJIds::Greenhouse), 1500.0f, 60.0f); Sub = 1; Clock = 0.0f; }
		else if (Sub == 1 && After(3.0f)) { Capture(TEXT("12_objective6_robots_building")); Sub = 2; Clock = 0.0f; }
		else if (Sub == 2 && (F.HubCount() == 3 || After(240.0f)))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: hub modules built by the robots: %d of 3 (%.0f s at work scale %.0f)"), F.HubCount(), Clock, WorkScale);
			StandBy(ThingAt(TEXT("HubPile")), 5200.0f, 20.0f);
			Next();
		}
		break;
	case 54: if (After(1.5f)) { Capture(TEXT("12_objective6_hub_built")); Next(); } break;
	case 55:
		// The robot that went dark: dig its panels out, restart it.
		if (Sub == 0 && After(0.5f)) { StandBy(Robot(2)->GetActorLocation(), 600.0f, 300.0f); Sub = 1; Clock = 0.0f; }
		else if (Sub == 1 && After(1.5f)) { Capture(TEXT("13_robot_offline")); Sub = 2; }
		else if (Sub == 2) { if (ReachUse(Thing(TEXT("BuriedPanels")), [&]() { return F.bPanelsDug; })) { Sub = 3; Clock = 0.0f; } }
		else if (Sub == 3 && After(2.8f)) { if (ReachUse(Robot(2), [&]() { return F.Robots[2].Link == 2; })) { Sub = 4; Clock = 0.0f; } }
		else if (Sub == 4 && After(1.5f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: offline robot restarted: %s (online %d of 3)"), F.Robots[2].Link == 2 ? TEXT("yes") : TEXT("NO"), Robots3());
			Capture(TEXT("13_robot_restarted"));
			Next();
		}
		break;
	case 56:
		// Night, with the lamp found; then the storm. The clock is set by hand for the captures.
		if (Sub == 0 && After(0.5f)) { StandBy(ThingAt(TEXT("HubPile")), 2200.0f, 40.0f); Mission->Facts.Hour = 21.5f; Sub = 1; Clock = 0.0f; }
		else if (Sub == 1 && After(4.0f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: night: dark %s, helmet lamp lit %s"), IsDark() ? TEXT("yes") : TEXT("NO"), Pawn->HelmetLamp->IsVisible() ? TEXT("yes") : TEXT("NO"));
			Capture(TEXT("13_night_lamp"));
			Sub = 2; Clock = 0.0f;
		}
		else if (Sub == 2 && After(0.5f)) { Mission->Facts.Hour = 12.5f; Mission->Facts.Sol = 1; Sub = 3; Clock = 0.0f; }
		else if (Sub == 3 && After(1.0f)) { Mission->Facts.Hour = 13.25f; Sub = 4; Clock = 0.0f; }   // warning
		else if (Sub == 4 && After(1.0f)) { Mission->Facts.Hour = 15.7f; Sub = 5; Clock = 0.0f; }    // storm (sol 1 begins between 13.2 and 15.6)
		else if (Sub == 5 && After(14.0f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: storm: weather state %d, strength %.2f, sunlight %.2f"), (int32)WeatherState, StormNow, Sunlight());
			Capture(TEXT("13_storm"));
			Sub = 6; Clock = 0.0f;
		}
		else if (Sub == 6 && After(0.6f)) { Mission->Facts.Hour = 9.5f; Mission->Facts.Sol = 2; Next(); }
		break;
	case 57:
		// Fuel: runs with the truck's tank between the richer refinery and the ship until it is full.
		if (Sub == 0 && After(1.0f)) { Sub = 2; Clock = 0.0f; }
		else if (Sub == 2 && After(1.0f))
		{
			if (F.bRefuelled) { Next(); break; }
			const int32 Richer = F.RefineryFuel[0] >= F.RefineryFuel[1] ? 0 : 1;
			if (F.RefineryFuel[Richer] < 10.0f && F.TrailerFuel < 1.0f) { break; } // wait for the robots' ice to become fuel
			AutoSub = 3 + Richer;
			AMJThing* Plant = Thing(Richer == 0 ? TEXT("Refinery1") : TEXT("Refinery2"));
			ParkTruck(Plant->GetActorLocation() - Plant->GetActorForwardVector() * 300.0f, 1500.0f, 90.0f);
			StandBy(Plant->GetActorLocation() - Plant->GetActorForwardVector() * 650.0f, 500.0f, 180.0f);
			Clock = 0.0f;
		}
		else if ((Sub == 3 || Sub == 4) && After(1.5f))
		{
			AMJThing* Plant = Thing(Sub == 3 ? TEXT("Refinery1") : TEXT("Refinery2"));
			if (F.TrailerFuel >= MJIds::TrailerTank - 0.5f || ReachUse(Plant, [&]() { return FuelState == EMJFuel::Filling || F.TrailerFuel >= 1.0f; })) { Sub = 5; Clock = 0.0f; }
		}
		else if (Sub == 5 && After(2.0f))
		{
			static bool bShot = false;
			if (!bShot) { Capture(TEXT("14_refinery_filling")); bShot = true; }
			if (FuelState == EMJFuel::Idle)
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: truck tank filled to %.0f; refineries %.0f and %.0f"), F.TrailerFuel, F.RefineryFuel[0], F.RefineryFuel[1]);
				ParkTruck(ShipPort(), 900.0f, -100.0f);
				StandBy(ThingAt(TEXT("ReturnShip")), 1200.0f, -60.0f);
				Sub = 6; Clock = 0.0f;
			}
		}
		else if (Sub == 6 && After(1.5f)) { if (ReachUse(Thing(TEXT("ReturnShip")), [&]() { return FuelState == EMJFuel::Pumping || F.bRefuelled; })) { Sub = 7; Clock = 0.0f; } }
		else if (Sub == 7 && After(2.0f))
		{
			static bool bShot = false;
			if (!bShot) { Capture(TEXT("14_ship_fuelling")); bShot = true; }
			if (FuelState == EMJFuel::Idle)
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: ship holds %.0f of %.0f after this run"), F.ShipFuel, MJIds::ShipTank);
				Sub = 2; Clock = 0.0f;
			}
		}
		if (After(400.0f)) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: fuel runs did not finish (ship %.0f); filling directly"), F.ShipFuel); Mission->Facts.ShipFuel = MJIds::ShipTank; Mission->Facts.bRefuelled = true; Mission->Advance(); Next(); }
		break;
	case 58: if (After(1.0f)) { StandBy(ThingAt(TEXT("ReturnShip")), 2600.0f, 20.0f); Next(); } break;
	case 59:
		if (After(1.5f))
		{
			if (Sub == 0) { Capture(TEXT("15_objective7_ship")); Sub = 1; }
			else if (ReachUse(Thing(TEXT("ReturnShip")), [&]() { return AppState == EMJApp::Departure; })) { Next(); }
		}
		break;
	case 60:
		if (Sub == 0 && After(12.6f)) { Capture(TEXT("15_objective7_liftoff")); Sub = 1; }
		if (Sub == 1 && After(13.8f)) { Capture(TEXT("15_objective7_legs_falling")); Sub = 2; }
		if (After(14.9f)) { Capture(TEXT("15_objective7_departure")); Next(); }
		break;
	case 61: if (AppState == EMJApp::Report) { Next(); } break;
	case 62: if (After(3.5f)) { Capture(TEXT("16_objective8_report")); Next(); } break;
	case 63:
		if (After(1.0f))
		{
			const double Fps = Instance->FpsSeconds > 0.0 ? Instance->FpsFrames / Instance->FpsSeconds : 0.0;
			UE_LOG(LogMJ, Log, TEXT("AutoRun: average %.1f fps over %.0f s of play"), Fps, Instance->FpsSeconds);
			UE_LOG(LogMJ, Log, TEXT("AutoRun: complete"));
			Next();
			EndAutoRun();
		}
		break;
	// Scene "body": outside on foot; standing, walking and jumping, looking ahead and down. Captures scene_body_*.
	case 320:
		if (AppState == EMJApp::Playing && After(3.0f))
		{
			PC->SetComp(EMJCompState::Closed);
			const AMJThing* Capsule = Thing(TEXT("Capsule"));
			FVector At = Capsule->GetActorLocation() + Capsule->GetActorForwardVector() * 900.0f;
			At.Z = GroundZ(At) + 100.0f;
			Pawn->SetActorLocation(At);
			Next();
		}
		break;
	case 321:
	{
		// The last shot turns his back to the sun and looks at his shadow on the sand: it has a head.
		static const float Shots[] = { 2.0f, 3.5f, 5.5f, 7.0f, 8.6f, 11.5f };
		static const float Pitches[] = { 0.0f, -55.0f, -45.0f, -80.0f, -10.0f, -38.0f };
		static const TCHAR* Names[] = { TEXT("ahead"), TEXT("down"), TEXT("walking_down"), TEXT("feet"), TEXT("jump"), TEXT("shadow_has_a_head") };
		const int32 Count = UE_ARRAY_COUNT(Shots);
		const float ShadowYaw = Sun ? Sun->GetActorForwardVector().Rotation().Yaw : 200.0f;
		if (Sub < Count) { PC->SetControlRotation(FRotator(Pitches[Sub], Sub == 5 ? ShadowYaw : 200.0f, 0.0f)); }
		if (Sub == 2 || Sub == 3) { Pawn->AddMovementInput(FRotator(0.0f, 200.0f, 0.0f).Vector(), 1.0f); }
		if (Sub == 4 && After(8.0f) && Pawn->GetCharacterMovement()->IsMovingOnGround()) { Pawn->Jump(); }
		if (Sub < Count && After(Shots[Sub])) { Capture(*FString::Printf(TEXT("scene_body_%d_%s"), Sub + 1, Names[Sub])); ++Sub; }
		if (Sub == Count) { EndAutoRun(); }
		break;
	}
	// Scene "drive": in the driver's seat, rolling; looks ahead, left, right, down. Captures scene_drive_*.
	case 310:
		if (AppState == EMJApp::Playing && After(3.0f) && Truck)
		{
			Mission->Facts.bTruckReady = true; // in service, as after objective 4
			PC->SetComp(EMJCompState::Closed);
			Truck->SetState(EMJTruckState::Ready);
			PC->EnterTruck(Truck);
			PC->AutoThrottle = 0.6f;
			Next();
		}
		break;
	case 311:
	{
		// Cab looks, then the nose and rear cameras, then Elias jumps out at speed and the truck rolls on alone.
		static const float Shots[] = { 3.0f, 4.5f, 6.0f, 7.5f, 9.0f, 10.5f, 10.9f, 11.6f, 17.0f };
		static const FRotator Looks[] = { FRotator(0, 0, 0), FRotator(-5, -75, 0), FRotator(-5, 75, 0), FRotator(-30, 0, 0), FRotator(-10, 0, 0), FRotator(-15, 30, 0) };
		static const TCHAR* Names[] = { TEXT("ahead"), TEXT("left"), TEXT("right"), TEXT("down"), TEXT("nose"), TEXT("rear"), TEXT("jump"), TEXT("jump_air"), TEXT("truck_stopped") };
		const int32 Count = UE_ARRAY_COUNT(Shots);
		if (Sub == 4 && Truck->View() != EMJTruckView::Nose) { Truck->SetView(EMJTruckView::Nose); }
		if (Sub == 5 && Truck->View() != EMJTruckView::Rear) { Truck->SetView(EMJTruckView::Rear); }
		if (Sub < 6) { Truck->Look = Looks[Sub]; }
		if (Sub == 6 && PC->Mode() == EMJPlayerMode::Truck)
		{
			Truck->SetView(EMJTruckView::Cab);
			PC->AutoThrottle = 0.0f;
			PC->ExitTruck(); // as if Use were pressed while rolling
			PC->SetControlRotation(Truck->GetActorRotation());
		}
		if (Sub < Count && After(Shots[Sub]))
		{
			if (Sub == Count - 1) { UE_LOG(LogMJ, Log, TEXT("AutoRun: truck after the jump: %.1f km/h, %.0f m from where Elias jumped"), FMath::Abs(Truck->SpeedMs()) * 3.6f, FVector::Dist2D(Truck->GetActorLocation(), Pawn->GetActorLocation()) / 100.0f); }
			Capture(*FString::Printf(TEXT("scene_drive_%d_%s"), Sub + 1, Names[Sub]));
			++Sub;
		}
		if (Sub == Count) { EndAutoRun(); }
		break;
	}
	// Scene "listen": the listening state follows the player (helmet, cab, helmet again) and the music steps back under a voice.
	case 330:
	case 331:
	case 332:
	{
		UMJAudio* Audio = UMJAudio::Get(this);
		const float Wait = Step == 330 ? 4.0f : 2.5f;
		if (!Audio || AppState != EMJApp::Playing || !After(Wait))
		{
			break;
		}
		// In the sealed cab the mask is up by now: the open cab mix.
		const TCHAR* Want = Step == 331 ? TEXT("CabVisorOpen") : TEXT("Helmet");
		const EMJListen WantState = Step == 331 ? EMJListen::CabVisorOpen : EMJListen::Helmet;
		const FMJBusMix Music = Audio->MixNow(EMJBus::Music), Amb = Audio->MixNow(EMJBus::Ambience), Sfx = Audio->MixNow(EMJBus::Sfx), Radio = Audio->MixNow(EMJBus::Radio);
		UE_LOG(LogMJ, Log, TEXT("AutoRun: listen %s (want %s) | music gain %.2f duck %.2f | radio gain %.2f | ambience LP %.0f Hz | world LP %.0f Hz | speaking %d"),
			Audio->Listen() == WantState ? TEXT("ok") : TEXT("WRONG"), Want, Music.Gain, Audio->DuckNow(EMJBus::Music), Radio.Gain, Amb.LowPassHz, Sfx.LowPassHz, Audio->IsSpeaking() ? 1 : 0);
		if (Audio->Listen() != WantState) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: listening state is not %s"), Want); }
		if (Audio->IsSpeaking() && Audio->DuckNow(EMJBus::Music) > 0.6f) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: music does not step back under the voice")); }
		if (Step == 330)
		{
			Mission->Facts.bTruckReady = true;
			PC->SetComp(EMJCompState::Closed);
			if (Truck) { Truck->SetState(EMJTruckState::Ready); PC->EnterTruck(Truck); }
			Next();
		}
		else if (Step == 331)
		{
			if (Amb.LowPassHz < 4000.0f || Radio.Gain < 1.05f) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: open cab mix not reached")); }
			PC->ExitTruck();
			Next();
		}
		else
		{
			EndAutoRun();
		}
		break;
	}
	// Scene "breath": calm, then a hard run, then the slow way back down; a gust; the hub heard from where it is.
	case 340:
		if (AppState == EMJApp::Playing && After(6.0f))
		{
			PC->SetComp(EMJCompState::Closed);
			UE_LOG(LogMJ, Log, TEXT("AutoRun: breath at rest: effort %.2f"), BreathEffort);
			if (BreathEffort > 0.2f) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: out of breath at rest")); }
			GustClock = 0.0f; // a gust now
			StandBy(ThingAt(TEXT("Wreck")), 3600.0f, 0.0f); // out in the open, room to run
			Next();
		}
		break;
	case 341:
		PC->SetControlRotation(FRotator(0.0f, 100.0f, 0.0f));
		Pawn->bSprinting = true;
		Pawn->AddMovementInput(FRotator(0.0f, 100.0f, 0.0f).Vector(), 1.0f);
		if (After(10.0f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: breath after a 10 s run: effort %.2f (%s)"), BreathEffort, BreathEffort > 0.55f ? TEXT("hard") : TEXT("calm"));
			if (BreathEffort < 0.55f) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: a hard run does not make him breathe hard")); }
			Pawn->bSprinting = false;
			Next();
		}
		break;
	case 342:
		if (After(8.0f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: breath 8 s after stopping: effort %.2f"), BreathEffort);
			if (BreathEffort < 0.15f) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: the breath comes back down too fast")); }
			StandBy(ThingAt(TEXT("HubPile")), 1500.0f, 0.0f);
			Next();
		}
		break;
	case 343:
		if (After(3.0f))
		{
			UMJAudio* Audio = UMJAudio::Get(this);
			const bool bHub = Audio && Audio->IsLooping(TEXT("Bed_HubPile"));
			UE_LOG(LogMJ, Log, TEXT("AutoRun: hub heard: %s"), bHub ? TEXT("yes") : TEXT("no"));
			if (!bHub) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: the hub makes no sound")); }
			EndAutoRun();
		}
		break;
	// Scene "voice": the welcome exchange, spoken, with Elias's reply; the music steps back under it.
	case 350:
		if (AppState == EMJApp::Playing && After(3.0f))
		{
			Queue.Reset();
			for (const FMJExchange& Exchange : Exchanges)
			{
				if (Exchange.Id == TEXT("welcome")) { StartExchange(Exchange); }
			}
			NextLine();
			Next();
		}
		break;
	case 351:
	{
		if (CommState == EMJComm::AwaitingReply) { Reply(); }
		static double Logged = -1.0;
		if (CommState == EMJComm::Speaking && Line.Time != Logged)
		{
			Logged = Line.Time;
			UMJAudio* Audio = UMJAudio::Get(this);
			UE_LOG(LogMJ, Log, TEXT("AutoRun: voice: %s says %s for %.1f s, music duck %.2f"), *Line.Who.ToString(), *Line.Key, Line.Seconds, Audio ? Audio->DuckNow(EMJBus::Music) : -1.0f);
		}
		if (After(90.0f) || (CommState == EMJComm::Silent && Queue.Num() == 0 && After(5.0f))) { EndAutoRun(); }
		break;
	}
	// Scene "sky": the sky at set hours, clear weather, toward the sun and away from it. Captures scene_sky_*.
	// -MJSkyTag=<word> adds a word to the names (before / after).
	case 360:
		if (AppState == EMJApp::Playing && After(3.0f))
		{
			PC->SetComp(EMJCompState::Closed);
			StandBy(ThingAt(TEXT("Wreck")), 4200.0f, 0.0f);
			Next();
		}
		break;
	case 361:
	{
		struct FShot { float Hour; bool bToSun; const TCHAR* Name; };
		static const FShot Shots[] = {
			{ 10.0f, true, TEXT("10h_sun") }, { 12.5f, false, TEXT("12h_away") }, { 16.5f, true, TEXT("16h_sun") },
			{ 20.6f, true, TEXT("2036_sun") }, { 21.1f, true, TEXT("2106_dusk") }, { 21.6f, false, TEXT("2136_away") },
			{ 3.05f, true, TEXT("0303_dawn") }, { 0.0f, false, TEXT("00h_night") }, { 0.0f, true, TEXT("00h_night_up") },
			{ 21.8f, false, TEXT("2148_earth") }, { 0.0f, false, TEXT("00h_phobos") },
		};
		const int32 Count = UE_ARRAY_COUNT(Shots);
		if (Sub >= Count) { EndAutoRun(); break; }
		const FShot& Shot = Shots[Sub];
		Mission->Facts.Hour = Shot.Hour;
		if (ForcedWeather != (int32)EMJWeather::Calm) { ForceWeather((int32)EMJWeather::Calm); }
		StormNow = 0.0f;
		ApplySky();
		const float Elevation = MJSun::Elevation(Shot.Hour);
		const float Azimuth = MJSun::Azimuth(Shot.Hour);
		const bool bUp = FCString::Strstr(Shot.Name, TEXT("_up")) != nullptr;
		const bool bEarth = FCString::Strstr(Shot.Name, TEXT("earth")) != nullptr, bPhobos = FCString::Strstr(Shot.Name, TEXT("phobos")) != nullptr;
		if (bEarth) { PC->SetControlRotation(FRotator(10.0f, Azimuth + 188.0f, 0.0f)); }
		else if (bPhobos) { PC->SetControlRotation(FRotator(22.0f, 121.0f, 0.0f)); }
		else PC->SetControlRotation(bUp ? FRotator(70.0f, 0.0f, 0.0f) : (Shot.bToSun ? FRotator(FMath::Clamp(Elevation, 2.0f, 60.0f) * 0.85f, Azimuth + 180.0f, 0.0f) : FRotator(12.0f, Azimuth, 0.0f)));
		if (After(2.5f + 2.5f * Sub))
		{
			FString Tag;
			FParse::Value(FCommandLine::Get(), TEXT("MJSkyTag="), Tag);
			Capture(*FString::Printf(TEXT("scene_sky_%s%s%s"), Shot.Name, Tag.IsEmpty() ? TEXT("") : TEXT("_"), *Tag));
			++Sub;
		}
		break;
	}
	// Scene "weather": each state held in turn (the first through the console command), its values once settled. Captures scene_weather_*.
	case 370:
		if (AppState == EMJApp::Playing && After(3.0f))
		{
			PC->SetComp(EMJCompState::Closed);
			StandBy(ThingAt(TEXT("Wreck")), 4200.0f, 0.0f);
			Mission->Facts.Hour = 11.0f;
			if (GEngine) { GEngine->Exec(GetWorld(), TEXT("mj.Weather 0")); }
			Next();
		}
		break;
	case 371:
	{
		static const TCHAR* Names[] = { TEXT("calm"), TEXT("windy"), TEXT("approaching"), TEXT("storm"), TEXT("after") };
		Mission->Facts.Hour = 11.0f; // daylight throughout
		PC->SetControlRotation(FRotator(6.0f, WeatherValues.WindYaw + 180.0f, 0.0f)); // facing upwind, where the storm comes from
		if (After(18.0f))
		{
			const FMJWeatherNow& W = WeatherValues;
			UE_LOG(LogMJ, Log, TEXT("AutoRun: weather %s (state %d): wind %.2f (%.0f km/h toward %.0f deg), dust %.2f, visibility %.0f m"),
				Names[Sub], (int32)WeatherState, W.Wind, W.WindKmh, W.WindYaw, W.Dust, W.VisibilityM);
			if ((int32)WeatherState != Sub) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: weather state not held")); }
			if (H) { UE_LOG(LogMJ, Log, TEXT("AutoRun: visor: dust film %.2f"), H->GritAmount()); }
			Capture(*FString::Printf(TEXT("scene_weather_%d_%s"), Sub, Names[Sub]));
			++Sub;
			Clock = 0.0f;
			if (Sub < 5) { ForceWeather(Sub); } else { ForceWeather(-1); EndAutoRun(); }
		}
		break;
	}
	// Scene "wind": a storm; walk into the wind, then with it, then the same in calm; then drive across the wind.
	case 380:
		if (AppState == EMJApp::Playing && After(3.0f))
		{
			PC->SetComp(EMJCompState::Closed);
			StandBy(ThingAt(TEXT("Wreck")), 4200.0f, 0.0f);
			ForceWeather((int32)EMJWeather::Storm);
			StormNow = 1.0f;
			WeatherValues.Wind = 1.0f;
			Next();
		}
		break;
	case 381:
	{
		// Six spells of 4 s: storm into the wind, with it, across it, then standing still (pass 0.65: no input, no drift),
		// then calm into, calm with. Average speed of the last 2 s of each; across, how far off the aim; standing, the drift.
		static FVector From;
		static const TCHAR* Names[] = { TEXT("storm, into the wind"), TEXT("storm, with the wind"), TEXT("storm, across the wind"), TEXT("storm, standing still"), TEXT("calm, into"), TEXT("calm, with") };
		static const float Off[] = { 180.0f, 0.0f, 90.0f, 0.0f, 180.0f, 0.0f };
		if (Sub >= 6)
		{
			Next();
			break;
		}
		const float Yaw = WeatherValues.WindYaw + Off[Sub];
		const FVector Aim = FRotator(0.0f, Yaw, 0.0f).Vector();
		PC->SetControlRotation(FRotator(0.0f, Yaw, 0.0f));
		if (Sub != 3) { Pawn->AddMovementInput(Aim, 1.0f); }
		if (After(2.0f) && From.IsZero()) { From = Pawn->GetActorLocation(); }
		if (After(4.0f))
		{
			if (Sub == 3) { Capture(TEXT("scene_wind_standing_storm")); }
			const FVector Moved = (Pawn->GetActorLocation() - From) * FVector(1.0f, 1.0f, 0.0f);
			const float OffAim = FMath::RadiansToDegrees(FMath::Atan2(FVector::DotProduct(Moved, FVector::CrossProduct(FVector::UpVector, Aim)), FVector::DotProduct(Moved, Aim)));
			UE_LOG(LogMJ, Log, TEXT("AutoRun: wind walk, %s: %.0f cm/s, %.1f deg off the aim, breath effort %.2f, wind against %.2f"),
				Names[Sub], Moved.Size() / 2.0f, Sub == 3 ? 0.0f : OffAim, BreathEffort, Pawn->WindAgainst);
			if (Sub == 3) { UE_LOG(LogMJ, Log, TEXT("AutoRun: wind: standing still in the storm drifted %.1f cm in 2 s (%s)"), Moved.Size(), Moved.Size() < 5.0f ? TEXT("no drift") : TEXT("DRIFT")); }
			From = FVector::ZeroVector;
			++Sub;
			Clock = 0.0f;
			// The calm walks: set here, on the change, not on the first frame after it (a slow frame skipped it).
			if (Sub == 4) { ForceWeather((int32)EMJWeather::Calm); StormNow = 0.0f; WeatherValues.Wind = 0.12f; WeatherValues.Fury = 0.0f; }
		}
		break;
	}
	case 382:
		if (After(1.0f) && Truck)
		{
			ForceWeather((int32)EMJWeather::Storm);
			StormNow = 1.0f;
			WeatherValues.Wind = 1.0f;
			Mission->Facts.bTruckReady = true;
			Truck->SetState(EMJTruckState::Ready);
			PC->EnterTruck(Truck);
			PC->AutoThrottle = 0.5f;
			Next();
		}
		break;
	case 383:
	{
		static FVector Start; static FVector Ahead;
		if (Sub == 0) { Start = Truck->GetActorLocation(); Ahead = Truck->GetActorForwardVector(); Sub = 1; }
		if (After(8.0f))
		{
			const FVector Moved = Truck->GetActorLocation() - Start;
			const float Sideways = FVector::DotProduct(Moved, FVector::CrossProduct(FVector::UpVector, Ahead).GetSafeNormal2D());
			UE_LOG(LogMJ, Log, TEXT("AutoRun: truck in a storm: %.0f m ahead, %.1f m pushed sideways"), FVector::DotProduct(Moved, Ahead) / 100.0f, Sideways / 100.0f);
			Capture(TEXT("scene_wind_truck"));
			PC->AutoThrottle = 0.0f;
			ForceWeather(-1);
			Next();
		}
		break;
	}
	case 384:
	{
		if (After(1.0f)) { EndAutoRun(); }
		break;
	}
	// Scene "fuel": the truck, its tank full, parked by the return ship; the hose plugged into the ship's port, the pumping to the end.
	case 390:
		if (AppState == EMJApp::Playing && After(3.0f) && Truck)
		{
			Mission->Facts.bTruckReady = true;
			Mission->Facts.TrailerFuel = MJIds::TrailerTank;
			PC->SetComp(EMJCompState::Closed);
			// Tailgate toward the port, about nine metres out, as a player would back up to it.
			const FVector Port = ShipPort();
			FVector At = Port + FVector(-150.0f, -950.0f, 0.0f);
			At.Z = GroundZ(At) + 130.0f;
			Truck->SetActorLocationAndRotation(At, FRotator(0.0f, -100.0f, 0.0f));
			Truck->SnapToGround();
			Truck->SetState(EMJTruckState::Ready);
			StandBy(Truck->GetActorLocation(), 1100.0f, 150.0f);
			Next();
		}
		break;
	// Each look: move, wait, then capture in a step of its own (a capture is taken at the end of the frame).
	case 391: if (After(1.5f)) { Capture(TEXT("scene_fuel_1_truck_tank")); Next(); } break;
	case 392: if (After(0.5f)) { StandBy(Truck->GetActorLocation(), 950.0f, Truck->GetActorRotation().Yaw + 180.0f + 40.0f); Next(); } break;
	case 393: if (After(1.0f)) { Capture(TEXT("scene_fuel_2_truck_rear")); Next(); } break;
	case 394: if (After(0.5f)) { StandBy(ThingAt(TEXT("ReturnShip")), 1200.0f, -60.0f); Next(); } break;
	case 395: if (After(0.5f)) { if (ReachUse(Thing(TEXT("ReturnShip")), [&]() { return FuelState == EMJFuel::Pumping; })) { Next(); } } break;
	case 396:
		if (After(1.0f))
		{
			// From the side away from the ship, the whole hose: tailgate, sag, port.
			const FVector Mid = (Truck->HoseOutlet() + ShipPort()) * 0.5f;
			FVector Side = FVector::CrossProduct(ShipPort() - Truck->HoseOutlet(), FVector::UpVector).GetSafeNormal2D();
			if (FVector::DotProduct(Side, Mid - ShipBase) < 0.0f) { Side = -Side; }
			StandBy(Mid, 1300.0f, Side.Rotation().Yaw);
			UE_LOG(LogMJ, Log, TEXT("AutoRun: fuel: pumping, tank %.1f, ship %.1f"), F.TrailerFuel, F.ShipFuel);
			Next();
		}
		break;
	case 397: if (After(1.0f)) { Capture(TEXT("scene_fuel_3_hose_to_ship")); Next(); } break;
	case 398: if (After(0.3f)) { StandBy(Truck->HoseOutlet(), 420.0f, Truck->GetActorRotation().Yaw + 180.0f - 35.0f); Next(); } break;
	case 399: if (After(0.8f)) { Capture(TEXT("scene_fuel_4_coupling")); Next(); } break;
	case 400:
		if (FuelState == EMJFuel::Idle)
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: fuel: done, tank %.1f, ship %.1f, hose %s"), F.TrailerFuel, F.ShipFuel, Truck->Hose[0]->bHiddenInGame ? TEXT("put away") : TEXT("STILL OUT"));
			Next();
		}
		else if (After(20.0f)) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: fuel: pumping did not end (tank %.1f, ship %.1f)"), F.TrailerFuel, F.ShipFuel); Next(); }
		break;
	case 401: if (After(1.0f)) { Capture(TEXT("scene_fuel_5_after")); EndAutoRun(); } break;
	// Scene "drift": the new driving, timed and seen from outside. Twice: tank empty, then full. Each time: from rest to
	// full speed, the boost, a full-lock turn at speed (the slide), a brake turn, a hard stop. Any time in the air is logged
	// and caught once. Captures scene_drift_*.
	case 410:
		if (AppState == EMJApp::Playing && After(3.0f) && Truck)
		{
			Mission->Facts.bTruckReady = true;
			PC->SetComp(EMJCompState::Closed);
			Sub = 0;
			Next();
		}
		break;
	case 411:
	{
		if (Sub >= 200) { Next(); Sub = 200; break; }
		static FVector From; static float T40 = 0.0f, MaxSlip = 0.0f, MaxAir = 0.0f, Air = 0.0f, MaxSpeed = 0.0f, BrakeFromSpeed = 0.0f; static FVector BrakeFrom; static bool bAirShot = false, bStopped = false;
		static TWeakObjectPtr<ACameraActor> Eye;
		const int32 Pass = Sub / 100, Beat = Sub % 100; // pass 0 empty, 1 full, 2 the jump
		const TCHAR* Tag = Pass == 0 ? TEXT("empty") : (Pass == 1 ? TEXT("full") : TEXT("jump"));
		auto Outside = [&](float AheadM, float SideM, float UpM)
		{
			// A fixed eye beside the truck's path, looking at it.
			if (!Eye.IsValid()) { Eye = GetWorld()->SpawnActor<ACameraActor>(); Eye->GetCameraComponent()->bConstrainAspectRatio = false; Eye->GetCameraComponent()->SetFieldOfView(70.0f); }
			FVector At = Truck->GetActorLocation() + Truck->GetActorForwardVector() * AheadM * 100.0f + Truck->GetActorRightVector() * SideM * 100.0f;
			At.Z = GroundZ(At) + UpM * 100.0f;
			Eye->SetActorLocation(At);
			PC->SetViewTarget(Eye.Get());
		};
		if (Eye.IsValid() && PC->GetViewTarget() == Eye.Get()) { Eye->SetActorRotation((Truck->GetActorLocation() - Eye->GetActorLocation()).Rotation()); }
		if (Beat > 0)
		{
			MaxSlip = FMath::Max(MaxSlip, FMath::Abs(Truck->SlipMs()));
			MaxSpeed = FMath::Max(MaxSpeed, Truck->SpeedMs());
			Air = Truck->OnGround() ? 0.0f : Air + DeltaSeconds;
			MaxAir = FMath::Max(MaxAir, Air);
			if (!bAirShot && Air > 0.3f) { bAirShot = true; Capture(FString::Printf(TEXT("scene_drift_air_%s"), Tag)); }
		}
		switch (Beat)
		{
		case 0:
		{
			// On the open ground between the hub and the drills, facing the drills.
			const FVector A = ThingAt(TEXT("HubPile")), B = (ThingAt(TEXT("Drill1")) + ThingAt(TEXT("Drill2"))) * 0.5f;
			const FVector Dir = (B - A).GetSafeNormal2D();
			if (PC->Mode() == EMJPlayerMode::Truck) { PC->ExitTruck(); }
			FVector At = A + Dir * 6000.0f;
			At.Z = GroundZ(At) + 130.0f;
			// The figures are about the truck, not about the stones in its way: for this scene it passes through them.
			if (RockField) { RockField->SetActorEnableCollision(false); }
			Truck->SetActorLocationAndRotation(At, FRotator(0.0f, Dir.Rotation().Yaw, 0.0f));
			Truck->SnapToGround();
			Truck->SetState(EMJTruckState::Ready);
			Mission->Facts.TrailerFuel = Pass == 0 ? 0.0f : MJIds::TrailerTank;
			Mission->Facts.TruckCharge = 100.0f;
			PC->EnterTruck(Truck);
			PC->AutoThrottle = 0.0f; PC->AutoSteer = 0.0f; PC->AutoBrake = true; PC->AutoBoost = false;
			T40 = 0.0f; MaxSlip = 0.0f; MaxAir = 0.0f; MaxSpeed = 0.0f; bStopped = false;
			Sub = Pass * 100 + 1; Clock = 0.0f;
			break;
		}
		case 1: // from rest
			if (After(1.5f)) { PC->AutoBrake = false; PC->AutoThrottle = 1.0f; From = Truck->GetActorLocation(); Sub++; Clock = 0.0f; }
			break;
		case 2:
			if (T40 <= 0.0f && Truck->SpeedMs() * 3.6f >= 40.0f) { T40 = Clock; }
			if (After(4.5f))
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: drift %s: 0 to 40 km/h in %.1f s; %.0f km/h and %.0f m after 4.5 s"), Tag, T40, Truck->SpeedMs() * 3.6f, FVector::Dist2D(From, Truck->GetActorLocation()) / 100.0f);
				Capture(FString::Printf(TEXT("scene_drift_1_speed_%s"), Tag));
				PC->AutoBoost = true;
				Sub++; Clock = 0.0f;
			}
			break;
		case 3: // boost
			if (After(1.6f))
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: drift %s: boost: %.0f km/h, reserve %.2f, view opened %.1f deg"), Tag, Truck->SpeedMs() * 3.6f, Truck->BoostLeft(), Truck->ViewKick());
				Capture(FString::Printf(TEXT("scene_drift_2_boost_%s"), Tag));
				Sub++; Clock = 0.0f;
			}
			break;
		case 4: // back to cruise, then the eye goes outside and the wheel goes hard over
			if (After(0.3f)) { PC->AutoBoost = false; }
			if (After(1.8f)) { Outside(31.0f, 17.0f, 1.8f); MaxSlip = 0.0f; PC->AutoSteer = 1.0f; Sub++; Clock = 0.0f; }
			break;
		case 5:
			if (After(1.25f))
			{
				Capture(FString::Printf(TEXT("scene_drift_3_turn_%s"), Tag));
				Sub++; Clock = 0.0f;
			}
			break;
		case 6:
			if (After(1.2f))
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: drift %s: full-lock turn at speed: slide up to %.1f m/s, still %.0f km/h"), Tag, MaxSlip, Truck->SpeedMs() * 3.6f);
				PC->AutoSteer = 0.0f; MaxSlip = 0.0f;
				Sub++; Clock = 0.0f;
			}
			break;
		case 7: // straight again, then a brake turn the other way
			if (After(2.2f)) { Outside(22.0f, -10.0f, 1.3f); PC->AutoSteer = -1.0f; PC->AutoBrake = true; Sub++; Clock = 0.0f; }
			break;
		case 8:
			if (After(0.75f)) { Capture(FString::Printf(TEXT("scene_drift_4_braketurn_%s"), Tag)); Sub++; Clock = 0.0f; }
			break;
		case 9:
			if (After(1.2f))
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: drift %s: brake turn: slide up to %.1f m/s"), Tag, MaxSlip);
				PC->AutoSteer = 0.0f; PC->AutoBrake = false;
				PC->SetViewTarget(Truck);
				Sub++; Clock = 0.0f;
			}
			break;
		case 10: // up to speed, then a hard stop in a straight line
			if (After(4.0f)) { BrakeFrom = Truck->GetActorLocation(); BrakeFromSpeed = Truck->SpeedMs(); PC->AutoThrottle = 0.0f; PC->AutoBrake = true; Sub++; Clock = 0.0f; }
			break;
		case 11:
			if (!bStopped && FMath::Abs(Truck->SpeedMs()) < 0.1f)
			{
				bStopped = true;
				UE_LOG(LogMJ, Log, TEXT("AutoRun: drift %s: hard stop from %.0f km/h in %.1f m, %.1f s; longest time in the air %.2f s; top speed %.0f km/h"), Tag, BrakeFromSpeed * 3.6f, FVector::Dist2D(BrakeFrom, Truck->GetActorLocation()) / 100.0f, Clock, MaxAir, MaxSpeed * 3.6f);
			}
			if (After(3.5f))
			{
				PC->AutoBrake = false;
				Sub = Pass == 0 ? 100 : 200;
				Clock = 0.0f;
			}
			break;
		}
		break;
	}
	case 412:
	{
		// The jump: the sharpest crest on the site that has a clear run-up, taken flat out with the boost at the end.
		static FVector Crest, Dir; static float Air = 0.0f, MaxAir = 0.0f; static int32 Shots = 0;
		static TWeakObjectPtr<ACameraActor> Eye;
		if (Sub == 200)
		{
			float Best = 0.0f;
			for (float X = -30000.0f; X <= 30000.0f; X += 3000.0f)
			{
				for (float Y = -30000.0f; Y <= 30000.0f; Y += 3000.0f)
				{
					for (int32 Heading = 0; Heading < 8; ++Heading)
					{
						const FVector D = FRotator(0.0f, 45.0f * Heading, 0.0f).Vector();
						float Z[64];
						for (int32 i = 0; i < 64; ++i) { Z[i] = GroundZ(FVector(X, Y, 0.0f) + D * (i * 200.0f)); }
						for (int32 i = 45; i < 58; ++i)
						{
							const float Up = (Z[i] - Z[i - 3]) / 600.0f, Then = (Z[i + 3] - Z[i]) / 600.0f;
							const float RunUp = FMath::Abs(Z[i - 3] - Z[5]) / 8000.0f; // a gentle way in
							const float Score = Up > 0.0f ? (Up - Then) - RunUp : 0.0f;
							if (Score > Best) { Best = Score; Crest = FVector(X, Y, 0.0f) + D * (i * 200.0f); Dir = D; }
						}
					}
				}
			}
			UE_LOG(LogMJ, Log, TEXT("AutoRun: drift jump: crest at %.0f, %.0f m (score %.2f)"), Crest.X / 100.0f, Crest.Y / 100.0f, Best);
			if (PC->Mode() == EMJPlayerMode::Truck) { PC->ExitTruck(); }
			FVector At = Crest - Dir * 8500.0f;
			At.Z = GroundZ(At) + 130.0f;
			Truck->SetActorLocationAndRotation(At, FRotator(0.0f, Dir.Rotation().Yaw, 0.0f));
			Truck->SnapToGround();
			Truck->SetState(EMJTruckState::Ready);
			Mission->Facts.TrailerFuel = 0.0f;
			PC->EnterTruck(Truck);
			PC->AutoThrottle = 1.0f; PC->AutoSteer = 0.0f; PC->AutoBrake = false; PC->AutoBoost = false;
			Eye = GetWorld()->SpawnActor<ACameraActor>();
			Eye->GetCameraComponent()->bConstrainAspectRatio = false;
			Eye->GetCameraComponent()->SetFieldOfView(60.0f);
			FVector See = Crest + Dir * 1500.0f + FVector::CrossProduct(FVector::UpVector, Dir) * 1500.0f;
			See.Z = GroundZ(See) + 160.0f;
			Eye->SetActorLocation(See);
			Air = MaxAir = 0.0f; Shots = 0;
			Sub = 201; Clock = 0.0f;
			break;
		}
		const float ToCrest = FVector::DotProduct(Crest - Truck->GetActorLocation(), Dir);
		if (ToCrest < 4500.0f) { PC->AutoBoost = true; }
		if (ToCrest < 3000.0f && Eye.IsValid())
		{
			if (PC->GetViewTarget() != Eye.Get()) { PC->SetViewTarget(Eye.Get()); }
			Eye->SetActorRotation((Truck->GetActorLocation() - Eye->GetActorLocation()).Rotation());
		}
		Air = Truck->OnGround() ? 0.0f : Air + DeltaSeconds;
		MaxAir = FMath::Max(MaxAir, Air);
		if (Shots == 0 && Air > 0.25f) { Shots = 1; Capture(TEXT("scene_drift_5_air")); UE_LOG(LogMJ, Log, TEXT("AutoRun: drift jump: off the ground at %.0f km/h"), Truck->SpeedMs() * 3.6f); }
		if (Shots == 1 && Air > 0.7f) { Shots = 2; Capture(TEXT("scene_drift_6_air_later")); }
		if (Shots >= 1 && Shots < 3 && Truck->OnGround() && Air == 0.0f && Clock > 0.0f) { Shots = 3; Clock = 0.0f; }
		if ((Shots == 3 && After(0.25f)) || ToCrest < -9000.0f || After(25.0f))
		{
			if (Shots == 3) { Capture(TEXT("scene_drift_7_landed")); UE_LOG(LogMJ, Log, TEXT("AutoRun: drift jump: rolling on at %.0f km/h after the landing"), Truck->SpeedMs() * 3.6f); }
			UE_LOG(LogMJ, Log, TEXT("AutoRun: drift jump: longest time in the air %.2f s"), MaxAir);
			PC->AutoThrottle = 0.0f; PC->AutoBoost = false; PC->AutoBrake = true;
			if (RockField) { RockField->SetActorEnableCollision(true); }
			Sub = 0;
			Next();
		}
		break;
	}
	case 413:
		if (After(2.5f))
		{
			// The drop: lifted 25 m over the ground (far beyond the old reach of its ground traces), it must fall back.
			PC->SetViewTarget(Truck); PC->AutoBrake = false; PC->AutoThrottle = 0.6f; // rolling, as after a crest
			FVector At = Truck->GetActorLocation();
			At.Z = GroundZ(At) + 130.0f + 2500.0f;
			Truck->SetActorLocation(At);
			Sub = 0; Clock = 0.0f;
			Next();
		}
		break;
	case 414:
		if (Sub == 0 && After(1.0f)) { Capture(TEXT("scene_drift_8_drop_falling")); Sub = 1; }
		if (After(6.0f))
		{
			const float Above = Truck->GetActorLocation().Z - GroundZ(Truck->GetActorLocation()) - 130.0f;
			UE_LOG(LogMJ, Log, TEXT("AutoRun: drift drop: after 6 s, %.0f cm over its ride height, on the ground %d"), Above, Truck->OnGround() ? 1 : 0);
			if (!Truck->OnGround() || Above > 30.0f) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: drift drop: the truck is still hanging in the air")); }
			Capture(TEXT("scene_drift_9_drop_landed"));
			PC->AutoThrottle = 0.0f; PC->AutoBrake = true;
			EndAutoRun();
		}
		break;
	// Scene "sand": the loose sand. A tight turn, a hard stop, a line of boot prints, then the same ruts before and after
	// a storm. Each seen from a fixed eye close to the ground, and the depth of the map read back. Captures scene_sand_*.
	case 420:
		if (AppState == EMJApp::Playing && After(3.0f) && Truck && Tracks)
		{
			Mission->Facts.bTruckReady = true;
			PC->SetComp(EMJCompState::Closed);
			ForceWeather((int32)EMJWeather::Calm);
			Sub = 0;
			Next();
		}
		break;
	case 421:
	{
		static FVector TurnAt, BrakeAt, RutAt, WalkFrom, Dir; static FRotator BrakeFacing; static float Fresh = 0.0f;
		static TWeakObjectPtr<ACameraActor> Eye;
		// The deepest point within a hand of a place (a single texel may sit on a berm).
		auto Deepest = [&](const FVector& At)
		{
			float Most = -1.0f;
			for (int32 X = -3; X <= 3; ++X) { for (int32 Y = -3; Y <= 3; ++Y) { Most = FMath::Max(Most, Tracks->DepthAt(At + FVector(X * 5.0f, Y * 5.0f, 0.0f))); } }
			return Most;
		};
		auto Look = [&](const FVector& Target, const FVector& From, float UpCm)
		{
			if (!Eye.IsValid()) { Eye = GetWorld()->SpawnActor<ACameraActor>(); Eye->GetCameraComponent()->bConstrainAspectRatio = false; Eye->GetCameraComponent()->SetFieldOfView(60.0f); }
			FVector At = From;
			At.Z = GroundZ(At) + UpCm;
			FVector To = Target;
			To.Z = GroundZ(To);
			Eye->SetActorLocationAndRotation(At, (To - At).Rotation());
			PC->SetViewTarget(Eye.Get());
		};
		switch (Sub)
		{
		case 0:
		{
			const FVector A = ThingAt(TEXT("HubPile")), B = (ThingAt(TEXT("Drill1")) + ThingAt(TEXT("Drill2"))) * 0.5f;
			Dir = (B - A).GetSafeNormal2D();
			if (PC->Mode() == EMJPlayerMode::Truck) { PC->ExitTruck(); }
			FVector At = A + Dir * 6000.0f;
			At.Z = GroundZ(At) + 130.0f;
			if (RockField) { RockField->SetActorEnableCollision(false); }
			Truck->SetActorLocationAndRotation(At, FRotator(0.0f, Dir.Rotation().Yaw, 0.0f));
			Truck->SnapToGround();
			Truck->SetState(EMJTruckState::Ready);
			Mission->Facts.TrailerFuel = 0.0f;
			PC->EnterTruck(Truck);
			PC->AutoThrottle = 1.0f; PC->AutoSteer = 0.0f; PC->AutoBrake = false;
			Sub = 1; Clock = 0.0f;
			break;
		}
		case 1: // up to 30 km/h, then the wheel hard over
			if (After(2.3f)) { PC->AutoSteer = 1.0f; TurnAt = Truck->GetActorLocation(); Sub = 2; Clock = 0.0f; }
			break;
		case 2:
			if (After(1.2f) && RutAt.IsZero()) { RutAt = Truck->WheelAt(3); }
			if (After(2.6f)) { PC->AutoThrottle = 0.0f; PC->AutoSteer = 0.0f; PC->AutoBrake = true; Sub = 3; Clock = 0.0f; }
			break;
		case 3:
			if (After(2.5f))
			{
				// From outside the curve, low, across the ruts.
				// Low, along the ruts, from where the turn began.
				Look(RutAt, TurnAt - Dir * 150.0f, 150.0f);
				UE_LOG(LogMJ, Log, TEXT("AutoRun: sand: tight turn: %d stamps so far, rut %.2f deep under the inside front wheel's path (0 untouched, 1 = 10 cm, down to the hard ground)"), Tracks->Stamped, Deepest(RutAt));
				if (Deepest(RutAt) < 0.15f) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: sand: no rut where the truck turned")); }
			}
		else if (Sub == 40 && After(0.2f)) { Truck->Look = FRotator(-4, -70, 0); Sub = 4; Clock = 0.0f; }
		else if (false)
		{
			}
			break;
		case 4: if (After(1.0f)) { Capture(TEXT("scene_sand_1_tight_turn")); Sub = 5; Clock = 0.0f; } break;
		case 5:
			if (After(0.4f))
			{
				// The same turn from above.
				Look(RutAt, RutAt - Dir * 420.0f, 520.0f);
				Sub = 6; Clock = 0.0f;
			}
			break;
		case 6: if (After(1.0f)) { Capture(TEXT("scene_sand_1b_tight_turn_above")); Sub = 7; Clock = 0.0f; } break;
		case 7: // straight, flat out, then everything on the brakes
			if (After(0.4f)) { PC->SetViewTarget(Truck); PC->AutoBrake = false; PC->AutoThrottle = 1.0f; Sub = 8; Clock = 0.0f; }
			break;
		case 8:
			if (After(2.6f) && !After(2.65f))
			{
				// Flat out on the sand: the wheels throw it. Seen from the side, a little ahead, low.
				const FVector Ahead = FRotator(0.0f, Truck->GetActorRotation().Yaw, 0.0f).Vector(), Side = FVector::CrossProduct(FVector::UpVector, Ahead);
				Look(Truck->GetActorLocation() - Ahead * 150.0f, Truck->GetActorLocation() + Ahead * 200.0f + Side * 900.0f, 60.0f);
				Clock = 2.65f;
			}
			if (After(2.75f) && !After(2.8f)) { Capture(TEXT("scene_sand_2a_wheels_throw_sand")); UE_LOG(LogMJ, Log, TEXT("AutoRun: sand: %d grains thrown by the wheels so far"), Tracks->Thrown); Clock = 2.8f; }
			if (After(3.4f)) { BrakeAt = Truck->GetActorLocation(); BrakeFacing = Truck->GetActorRotation(); PC->AutoThrottle = 0.0f; PC->AutoBrake = true; Sub = 9; Clock = 0.0f; }
			break;
		case 9:
			if (After(2.6f))
			{
				const FVector Fwd = FRotator(0.0f, BrakeFacing.Yaw, 0.0f).Vector(), Right = FRotator(0.0f, BrakeFacing.Yaw, 0.0f).RotateVector(FVector::RightVector);
				RutAt = BrakeAt + Fwd * 300.0f + Right * 98.0f; // a right-hand wheel's line, three metres into the braking
				const FVector Free = BrakeAt - Fwd * 600.0f + Right * 98.0f; // the same line before the brakes went on
				UE_LOG(LogMJ, Log, TEXT("AutoRun: sand: hard stop: rut %.2f deep rolling, %.2f deep under braking; the truck stopped %.1f m on"), Tracks->DepthAt(Free), Tracks->DepthAt(RutAt), FVector::Dist2D(BrakeAt, Truck->GetActorLocation()) / 100.0f);
				{
					// Across the braking rut: the profile, from 70 cm on one side to 70 on the other (sand height, cm).
					FString Profile; float Low = 99.0f, High = 0.0f;
					for (int32 k = -14; k <= 14; ++k)
					{
						const float Sand = Tracks->SandAt(RutAt + Right * (k * 5.0f));
						Low = FMath::Min(Low, Sand); High = FMath::Max(High, Sand);
						if (k % 2 == 0) { Profile += FString::Printf(TEXT(" %.1f"), Sand); }
					}
					UE_LOG(LogMJ, Log, TEXT("AutoRun: sand: across the braking rut (cm of sand, 10 untouched):%s; bottom %.1f, berm %.1f"), *Profile, Low, High);
					if (High < 11.0f) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: sand: no berm beside the rut")); }
				}
				Look(BrakeAt + Fwd * 150.0f, BrakeAt - Fwd * 500.0f + Right * 430.0f, 160.0f);
				Sub = 10; Clock = 0.0f;
			}
			break;
		case 10:
			if (After(1.0f))
			{
				Capture(TEXT("scene_sand_2_braking"));
				// Grazing: an eye 25 cm over the sand, beside the braking ruts, looking along and across them.
				const FVector Fwd = FRotator(0.0f, BrakeFacing.Yaw, 0.0f).Vector(), Right = FRotator(0.0f, BrakeFacing.Yaw, 0.0f).RotateVector(FVector::RightVector);
				Look(RutAt + Fwd * 150.0f - Right * 98.0f, RutAt - Fwd * 250.0f + Right * 260.0f, 25.0f);
				Sub = 20; Clock = 0.0f;
			}
			break;
		case 20:
			if (After(1.0f))
			{
				Capture(TEXT("scene_sand_2b_braking_grazing"));
				// The truck in its own ruts: a rear wheel, from 25 cm over the sand beside it.
				const FVector Fwd = FRotator(0.0f, Truck->GetActorRotation().Yaw, 0.0f).Vector(), Right = FRotator(0.0f, Truck->GetActorRotation().Yaw, 0.0f).RotateVector(FVector::RightVector);
				const FVector Wheel = Truck->WheelAt(5);
				UE_LOG(LogMJ, Log, TEXT("AutoRun: sand: the truck stands %.1f cm deep in the sand (wheel 5 on %.1f cm of sand)"), Truck->SandSinkCm(), Tracks->SandAt(Wheel));
				if (Truck->SandSinkCm() < 2.0f) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: sand: the truck does not sink into the sand")); }
				Look(Wheel - Fwd * 40.0f, Wheel + Right * 330.0f - Fwd * 160.0f, 25.0f);
				Sub = 24; Clock = 0.0f;
			}
			break;
		case 24: if (After(1.0f)) { Capture(TEXT("scene_sand_2c_truck_in_the_sand")); Sub = 11; Clock = 0.0f; } break;
		case 11: // on foot: a line of steps away from the truck, then look back at them
			if (After(0.4f))
			{
				PC->AutoBrake = false;
				PC->ExitTruck();
				WalkFrom = Pawn->GetActorLocation();
				// The robot that follows Elias rolls over his prints (as it should): for this look, the robots stay where they are.
				for (AMJRobot* Robot : Robots) { if (Robot) { Robot->SetActorTickEnabled(false); } }
				Sub = 12; Clock = 0.0f;
			}
			break;
		case 12:
		{
			// Straight away from the truck, out of its shadow.
			static FVector Away;
			if (!After(0.05f)) { Away = ((Pawn->GetActorLocation() - Truck->GetActorLocation()) * FVector(1.0f, 1.0f, 0.0f)).GetSafeNormal(); }
			PC->SetControlRotation(FRotator(-10.0f, Away.Rotation().Yaw, 0.0f));
			if (After(1.0f) && !After(6.0f)) { Pawn->AddMovementInput(Away, 1.0f); }
			if (After(7.0f))
			{
				PC->SetControlRotation(FRotator(-32.0f, Away.Rotation().Yaw + 180.0f, 0.0f));
				UE_LOG(LogMJ, Log, TEXT("AutoRun: sand: walked %.1f m; %d stamps so far; a print %.2f deep behind him"), FVector::Dist2D(WalkFrom, Pawn->GetActorLocation()) / 100.0f, Tracks->Stamped,
					FMath::Max3(Deepest(Pawn->GetActorLocation() - Away * 150.0f), Deepest(Pawn->GetActorLocation() - Away * 180.0f), Deepest(Pawn->GetActorLocation() - Away * 210.0f)));
				if (FMath::Max3(Deepest(Pawn->GetActorLocation() - Away * 150.0f), Deepest(Pawn->GetActorLocation() - Away * 180.0f), Deepest(Pawn->GetActorLocation() - Away * 210.0f)) < 0.15f) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: sand: no boot print behind him")); }
				Sub = 13; Clock = 0.0f;
			}
			break;
		}
		case 13:
			if (After(1.0f))
			{
				Capture(TEXT("scene_sand_3_footprints"));
				// Standing still: his boots in the sand, from 25 cm over it, beside him.
				UE_LOG(LogMJ, Log, TEXT("AutoRun: sand: Elias stands %.1f cm deep in the sand"), Pawn->SandSinkCm());
				if (Pawn->SandSinkCm() < 2.0f) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: sand: Elias does not sink into the sand")); }
				const FVector Feet = Pawn->GetActorLocation();
				Look(Feet, Feet + Pawn->GetActorRightVector() * 240.0f + Pawn->GetActorForwardVector() * 60.0f, 25.0f);
				Sub = 25; Clock = 0.0f;
			}
			break;
		case 25: if (After(1.0f)) { Capture(TEXT("scene_sand_3c_boots_in_the_sand")); Sub = 14; Clock = 0.0f; } break;
		case 14:
			if (After(0.4f))
			{
				// The prints from the side, close to the ground.
				const FVector Mid = FMath::Lerp(WalkFrom, Pawn->GetActorLocation(), 0.7f);
				Look(Mid, Mid + FVector::CrossProduct(FVector::UpVector, (Pawn->GetActorLocation() - WalkFrom).GetSafeNormal2D()) * 260.0f, 130.0f);
				Sub = 15; Clock = 0.0f;
			}
			break;
		case 15: if (After(1.0f)) { Capture(TEXT("scene_sand_3b_footprints_close")); Sub = 16; Clock = 0.0f; } break;
		case 16: // the braking ruts again, then a storm over them
			if (After(0.4f))
			{
				const FVector Fwd = FRotator(0.0f, BrakeFacing.Yaw, 0.0f).Vector(), Right = FRotator(0.0f, BrakeFacing.Yaw, 0.0f).RotateVector(FVector::RightVector);
				// The truck out of the way of the eyes (it moves without digging: a jump that far is not a wheel's track).
				UE_LOG(LogMJ, Log, TEXT("AutoRun: sand: the truck is %.1f m from where it braked; moved 20 m on for the look at the ruts"), FVector::Dist2D(Truck->GetActorLocation(), BrakeAt) / 100.0f);
				Truck->SetActorLocation(Truck->GetActorLocation() + Fwd * 2000.0f);
				Truck->SnapToGround();
				for (AMJRobot* Robot : Robots)
				{
					if (Robot && FVector::Dist2D(Robot->GetActorLocation(), BrakeAt) < 1500.0f)
					{
						UE_LOG(LogMJ, Log, TEXT("AutoRun: sand: a robot %.1f m from the ruts, moved away for the look"), FVector::Dist2D(Robot->GetActorLocation(), BrakeAt) / 100.0f);
						Robot->SetActorLocation(Robot->GetActorLocation() - Right * 2500.0f);
					}
				}
				Look(BrakeAt + Fwd * 150.0f, BrakeAt - Fwd * 500.0f + Right * 430.0f, 160.0f);
				Sub = 17; Clock = 0.0f;
			}
			break;
		case 17:
			if (After(1.0f))
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: sand: before the storm: rut %.2f deep; the wind fills %.2f %% a second"), Tracks->DepthAt(RutAt), SandFillRate() * 100.0f);
				Capture(TEXT("scene_sand_4_before_storm"));
				// The fresh rut, grazing: an eye 25 cm over the sand beside it.
				const FVector Fwd = FRotator(0.0f, BrakeFacing.Yaw, 0.0f).Vector(), Right = FRotator(0.0f, BrakeFacing.Yaw, 0.0f).RotateVector(FVector::RightVector);
				Look(RutAt + Fwd * 150.0f - Right * 98.0f, RutAt - Fwd * 250.0f + Right * 260.0f, 25.0f);
				Sub = 23; Clock = 0.0f;
			}
			break;
		case 23:
			if (After(1.0f))
			{
				Capture(TEXT("scene_sand_4b_fresh_rut_grazing"));
				Fresh = Tracks->DepthAt(RutAt);
				ForceWeather((int32)EMJWeather::Storm);
				StormNow = 1.0f;
				WeatherValues.Wind = 1.0f;
				Sub = 18; Clock = 0.0f;
			}
			break;
		case 18:
			if (After(2.0f) && !After(2.05f)) { Capture(TEXT("scene_sand_4c_wind_lifts_sand")); UE_LOG(LogMJ, Log, TEXT("AutoRun: sand: 2 s of storm: %d puffs of sand lifted off the tracks so far"), Tracks->Lifted); Clock = 2.05f; }
			// Until the wind has filled half of it; then the storm lets go at once (test only), to see it in the same light.
			if (Tracks->DepthAt(RutAt) <= Fresh * 0.5f || After(20.0f))
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: sand: %.1f s of storm: rut %.2f deep (was %.2f); the wind fills %.1f %% a second"), Clock, Tracks->DepthAt(RutAt), Fresh, SandFillRate() * 100.0f);
				ForceWeather((int32)EMJWeather::Calm);
				StormNow = 0.0f;
				WeatherValues.Wind = 0.12f;
				Sub = 21; Clock = 0.0f;
			}
			break;
		case 21:
			if (After(4.0f))
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: sand: half filled, in calm air: rut %.2f deep"), Tracks->DepthAt(RutAt));
				Capture(TEXT("scene_sand_5_half_filled_grazing"));
				ForceWeather((int32)EMJWeather::Storm);
				StormNow = 1.0f;
				WeatherValues.Wind = 1.0f;
				Sub = 22; Clock = 0.0f;
			}
			break;
		case 22:
			if (After(8.0f) && !After(8.1f)) { Capture(TEXT("scene_sand_5b_in_the_storm")); Clock = 8.1f; }
			if (After(25.0f))
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: sand: 25 s more of storm: rut %.2f deep"), Tracks->DepthAt(RutAt));
				if (Tracks->DepthAt(RutAt) > 0.08f) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: sand: the storm did not erase the rut")); }
				ForceWeather((int32)EMJWeather::Calm);
				StormNow = 0.0f;
				WeatherValues.Wind = 0.12f;
				Sub = 19; Clock = 0.0f;
			}
			break;
		case 19:
			if (After(4.0f))
			{
				Capture(TEXT("scene_sand_6_after_storm"));
				UE_LOG(LogMJ, Log, TEXT("AutoRun: sand: in all, %d grains thrown by the wheels, %d puffs of sand lifted by the wind"), Tracks->Thrown, Tracks->Lifted);
				if (Tracks->Thrown == 0 || Tracks->Lifted == 0) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: sand: no sand thrown or lifted")); }
				ForceWeather(-1);
				if (RockField) { RockField->SetActorEnableCollision(true); }
				for (AMJRobot* Robot : Robots) { if (Robot) { Robot->SetActorTickEnabled(true); } }
				Sub = 0;
				Next();
			}
			break;
		}
		break;
	}
	case 422: if (After(1.0f)) { PC->SetViewTarget(Pawn); EndAutoRun(); } break;
	// Scene "view": on foot, the wheel steps the view back out of the helmet to 5 m, he walks, then steps back in. Captures scene_view_*.
	case 440:
		if (AppState == EMJApp::Playing && After(3.0f))
		{
			PC->SetComp(EMJCompState::Closed);
			const AMJThing* Capsule = Thing(TEXT("Capsule"));
			FVector At = Capsule->GetActorLocation() + Capsule->GetActorForwardVector() * 900.0f;
			At.Z = GroundZ(At) + 100.0f;
			Pawn->SetActorLocation(At);
			PC->SetControlRotation(FRotator(-8.0f, 200.0f, 0.0f));
			Sub = 0;
			Next();
		}
		break;
	case 441:
	{
		// Each entry: when (s after the previous), the wheel (+1 back, -1 in, 0 none), walk or not, a capture name.
		struct FShot { float Wait; int32 Wheel; bool bWalk; const TCHAR* Name; };
		static const FShot Shots[] = {
			{ 2.0f,  0, false, TEXT("0_helmet") },
			{ 0.1f,  1, false, TEXT("1a_first_step_at_once") },
			{ 1.2f,  0, false, TEXT("1b_close") },
			{ 1.2f,  1, false, TEXT("2_step2") },
			{ 1.2f,  1, false, TEXT("3_step3") },
			{ 1.5f,  1, false, TEXT("4_step4_5m") },
			{ 2.0f,  0, true,  TEXT("5_walking_5m") },
			{ 1.2f, -1, false, TEXT("6_back_to_step3") },
			{ 1.2f, -1, false, TEXT("7_back_to_step2") },
			{ 1.2f, -1, false, TEXT("8_back_to_close") },
			{ 0.7f, -1, false, TEXT("9a_settling_in") },
			{ 3.0f,  0, false, TEXT("9b_back_in_the_helmet") } };
		const int32 Count = UE_ARRAY_COUNT(Shots);
		// How long the way back in takes, from the last wheel step to the helmet view.
		static float Settling = -1.0f;
		if (Sub == 0) { Settling = -1.0f; }
		if (Pawn->ViewStep() == 0 && Pawn->IsThirdPerson()) { Settling = FMath::Max(0.0f, Settling) + Real; }
		else if (Settling > 0.0f && Pawn->ViewStep() == 0) { UE_LOG(LogMJ, Log, TEXT("AutoRun: view: settled back into the helmet in %.2f s"), Settling); Settling = -2.0f; }
		// The wheel turns as the shot begins; the capture comes after its wait.
		static int32 Turned = -1;
		if (Sub == 0 && Clock < 0.05f) { Turned = -1; }
		if (Sub < Count && Turned != Sub) { if (Shots[Sub].Wheel != 0) { Pawn->StepView(Shots[Sub].Wheel); } Turned = Sub; }
		if (Sub < Count && Shots[Sub].bWalk) { Pawn->AddMovementInput(FRotator(0.0f, 200.0f, 0.0f).Vector(), 1.0f); }
		if (Sub < Count && After(Shots[Sub].Wait))
		{
			const FVector Eye = Pawn->IsThirdPerson() ? Pawn->ChaseCamera->GetComponentLocation() : Pawn->Camera->GetComponentLocation();
			UE_LOG(LogMJ, Log, TEXT("AutoRun: view %s: step %d, %.0f cm from the head, third person %s, visor %s"), Shots[Sub].Name, Pawn->ViewStep(),
				FVector::Dist(Eye, Pawn->Camera->GetComponentLocation()), PC->ThirdPerson() ? TEXT("yes") : TEXT("no"), PC->ThirdPerson() ? TEXT("off") : TEXT("on"));
			Capture(*FString::Printf(TEXT("scene_view_%s"), Shots[Sub].Name));
			++Sub;
			Clock = 0.0f;
		}
		if (Sub == Count) { EndAutoRun(); }
		break;
	}
	// Scene "ankles": a camera low by his feet, standing (front, side, back), then walking and running beside him. Captures scene_ankles_*.
	case 450:
		if (AppState == EMJApp::Playing && After(3.0f))
		{
			PC->SetComp(EMJCompState::Closed);
			const AMJThing* Capsule = Thing(TEXT("Capsule"));
			FVector At = Capsule->GetActorLocation() + Capsule->GetActorForwardVector() * 900.0f;
			At.Z = GroundZ(At) + 100.0f;
			Pawn->SetActorLocation(At);
			PC->SetControlRotation(FRotator(0.0f, 200.0f, 0.0f));
			Pawn->StepView(1); // the whole body shown
			Sub = 0;
			Next();
		}
		break;
	case 451:
	{
		static TWeakObjectPtr<ACameraActor> Eye;
		if (!Eye.IsValid()) { Eye = GetWorld()->SpawnActor<ACameraActor>(); Eye->GetCameraComponent()->bConstrainAspectRatio = false; Eye->GetCameraComponent()->SetFieldOfView(40.0f); }
		const FRotator Facing(0.0f, 200.0f, 0.0f);
		const FVector Fwd = Facing.Vector(), Right = FVector::CrossProduct(FVector::UpVector, Fwd);
		// Where the boots are: the capsule's bottom.
		const FVector Feet = Pawn->GetActorLocation() - FVector(0.0f, 0.0f, 80.0f);
		auto Aim = [&](const FVector& From, float UpCm)
		{
			Eye->SetActorLocation(From);
			Eye->SetActorRotation(((Feet + FVector(0, 0, UpCm)) - From).Rotation());
			if (PC->GetViewTarget() != Eye.Get()) { PC->SetViewTarget(Eye.Get()); }
		};
		struct FShot { float Wait; int32 Where; float Walk; const TCHAR* Name; }; // Where: 0 front, 1 side, 2 back, 3 front-quarter high
		static const FShot Shots[] = {
			{ 2.0f, 0, 0.0f, TEXT("1_standing_front") },
			{ 1.0f, 1, 0.0f, TEXT("2_standing_side") },
			{ 1.0f, 2, 0.0f, TEXT("3_standing_back") },
			{ 1.0f, 3, 0.0f, TEXT("4_standing_legs") },
			{ 1.6f, 1, 0.5f, TEXT("5_walking_side") },
			{ 0.4f, 1, 0.5f, TEXT("6_walking_side_b") },
			{ 1.0f, 0, 0.5f, TEXT("7_walking_front") },
			{ 1.6f, 1, 1.0f, TEXT("8_running_side") },
			{ 0.3f, 1, 1.0f, TEXT("9_running_side_b") },
			// Diagnosis: the suit with no animation (its rest pose), then the engine's mannequin, same idle, beside him.
			{ 2.0f, 1, 0.0f, TEXT("10_suit_idle_no_blueprint_side") },
			{ 0.8f, 0, 0.0f, TEXT("11_suit_idle_no_blueprint_front") },
			{ 2.0f, 1, 0.0f, TEXT("12_mannequin_idle_side") },
			{ 0.8f, 0, 0.0f, TEXT("13_mannequin_idle_front") } };
		const int32 Count = UE_ARRAY_COUNT(Shots);
		static TWeakObjectPtr<ASkeletalMeshActor> Manny;
		// The retargeted idle played straight on the suit, without its animation blueprint: is the blueprint what turns the feet?
		static bool bDirect = false;
		if (Sub == 0) { bDirect = false; }
		if (Sub == 9 && !bDirect)
		{
			bDirect = true;
			UAnimSequence* Idle = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Characters/Suit/Anims/MM_Idle_Suit.MM_Idle_Suit"));
			if (Idle) { Pawn->FullBody->PlayAnimation(Idle, true); }
			UE_LOG(LogMJ, Log, TEXT("AutoRun: ankles: idle played without the blueprint: %s"), Idle ? TEXT("yes") : TEXT("MISSING"));
		}
		if (Sub == 11 && !Manny.IsValid())
		{
			// Where Elias stands, him hidden; facing the same way.
			USkeletalMesh* MannyMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"));
			UClass* MannyAnim = LoadClass<UAnimInstance>(nullptr, TEXT("/Game/Characters/Mannequins/Anims/Unarmed/ABP_Unarmed.ABP_Unarmed_C"));
			Manny = GetWorld()->SpawnActor<ASkeletalMeshActor>(Pawn->FullBody->GetComponentLocation() - FRotator(0.0f, 200.0f, 0.0f).Vector() * 90.0f, Pawn->FullBody->GetComponentRotation()); // a step ahead of him, so neither hides the other
			if (Manny.IsValid() && MannyMesh)
			{
				Manny->GetSkeletalMeshComponent()->SetSkeletalMesh(MannyMesh);
				if (MannyAnim) { Manny->GetSkeletalMeshComponent()->SetAnimInstanceClass(MannyAnim); }
				Pawn->FullBody->SetHiddenInGame(true);
				Pawn->GetMesh()->SetHiddenInGame(true, false);
			}
			UE_LOG(LogMJ, Log, TEXT("AutoRun: ankles: mannequin %s, its idle %s"), MannyMesh ? TEXT("found") : TEXT("MISSING"), MannyAnim ? TEXT("found") : TEXT("MISSING"));
		}
		// Measured, not judged by eye: where each foot points (foot bone -> ball bone), in the mesh's own frame, and how
		// far each foot bone is turned from its rest pose. Same numbers for the mannequin: its feet are the reference.
		auto MeasureFeet = [&](USkeletalMeshComponent* Mesh, const TCHAR* Who)
		{
			if (!Mesh || !Mesh->GetSkeletalMeshAsset()) { return; }
			const FReferenceSkeleton& Ref = Mesh->GetSkeletalMeshAsset()->GetRefSkeleton();
			auto RefComponent = [&](int32 Bone)
			{
				FTransform T = FTransform::Identity;
				for (int32 B = Bone; B != INDEX_NONE; B = Ref.GetParentIndex(B)) { T = T * Ref.GetRefBonePose()[B]; }
				return T;
			};
			// The stance: how far apart the ankles stand, against how far apart the hips are.
			{
				const float Ankles = FVector::Dist2D(Mesh->GetSocketLocation(TEXT("foot_l")), Mesh->GetSocketLocation(TEXT("foot_r")));
				const float Hips = FVector::Dist2D(Mesh->GetSocketLocation(TEXT("thigh_l")), Mesh->GetSocketLocation(TEXT("thigh_r")));
				UE_LOG(LogMJ, Log, TEXT("AutoRun: ankles: %s stance: ankles %.1f cm apart, hips %.1f cm, ratio %.2f"), Who, Ankles, Hips, Hips > 0.0f ? Ankles / Hips : 0.0f);
			}
			for (const TCHAR* Side : { TEXT("l"), TEXT("r") })
			{
				const FName Foot(*FString::Printf(TEXT("foot_%s"), Side)), Ball(*FString::Printf(TEXT("ball_%s"), Side)), Calf(*FString::Printf(TEXT("calf_%s"), Side));
				const int32 FootI = Ref.FindBoneIndex(Foot), BallI = Ref.FindBoneIndex(Ball);
				if (FootI == INDEX_NONE || BallI == INDEX_NONE) { UE_LOG(LogMJ, Log, TEXT("AutoRun: ankles: %s has no %s / %s"), Who, *Foot.ToString(), *Ball.ToString()); continue; }
				const FTransform FootNow = Mesh->GetSocketTransform(Foot, RTS_Component), BallNow = Mesh->GetSocketTransform(Ball, RTS_Component), CalfNow = Mesh->GetSocketTransform(Calf, RTS_Component);
				const FVector Toe = (BallNow.GetLocation() - FootNow.GetLocation()).GetSafeNormal();
				const FVector RefToe = (RefComponent(BallI).GetLocation() - RefComponent(FootI).GetLocation()).GetSafeNormal();
				const FVector Shin = (FootNow.GetLocation() - CalfNow.GetLocation()).GetSafeNormal();
				const float Turned = FMath::RadiansToDegrees(FootNow.GetRotation().AngularDistance(RefComponent(FootI).GetRotation()));
				UE_LOG(LogMJ, Log, TEXT("AutoRun: ankles: %s foot_%s toe now (%.2f %.2f %.2f) yaw %.0f pitch %.0f | rest (%.2f %.2f %.2f) yaw %.0f | shin (%.2f %.2f %.2f) | foot turned %.0f deg from rest"),
					Who, Side, Toe.X, Toe.Y, Toe.Z, Toe.Rotation().Yaw, Toe.Rotation().Pitch, RefToe.X, RefToe.Y, RefToe.Z, RefToe.Rotation().Yaw, Shin.X, Shin.Y, Shin.Z, Turned);
			}
		};
		static int32 Measured = 0;
		if (Sub == 0) { Measured = 0; }
		auto Once = [&](int32 Bit) { const bool bFirst = !(Measured & (1 << Bit)); Measured |= 1 << Bit; return bFirst; };
		if (Sub == 3 && Once(0)) { MeasureFeet(Pawn->FullBody, TEXT("suit idle")); }
		if (Sub == 6 && Once(1)) { MeasureFeet(Pawn->FullBody, TEXT("suit walking")); }
		if (Sub == 10 && Once(3)) { MeasureFeet(Pawn->FullBody, TEXT("suit idle, no blueprint")); }
		if (Sub == 11 && Clock > 1.5f && Manny.IsValid() && Once(2)) { MeasureFeet(Manny->GetSkeletalMeshComponent(), TEXT("mannequin idle")); }
		if (Sub < Count)
		{
			const FShot& S = Shots[Sub];
			Pawn->bSprinting = S.Walk > 0.75f;
			if (S.Walk > 0.0f) { Pawn->AddMovementInput(Fwd, S.Walk); }
			const FVector Offsets[] = { Fwd * 170.0f + FVector(0, 0, 10), Right * 170.0f + FVector(0, 0, 10), -Fwd * 170.0f + FVector(0, 0, 10), Fwd * 160.0f + Right * 120.0f + FVector(0, 0, 90) };
			Aim(Feet + Offsets[S.Where], S.Where == 3 ? 45.0f : 8.0f);
			if (After(S.Wait)) { Capture(*FString::Printf(TEXT("scene_ankles_%s"), S.Name)); ++Sub; Clock = 0.0f; }
		}
		if (Sub == Count) { Pawn->bSprinting = false; PC->SetViewTarget(Pawn); EndAutoRun(); }
		break;
	}
	// Scene "sidestep": seen from behind, Elias steps left, then right; the left step must read as forward, like the right.
	case 460:
		if (AppState == EMJApp::Playing && After(3.0f))
		{
			PC->SetComp(EMJCompState::Closed);
			const AMJThing* Capsule = Thing(TEXT("Capsule"));
			FVector At = Capsule->GetActorLocation() + Capsule->GetActorForwardVector() * 900.0f;
			At.Z = GroundZ(At) + 100.0f;
			Pawn->SetActorLocation(At);
			PC->SetControlRotation(FRotator(-12.0f, 200.0f, 0.0f));
			Pawn->StepView(1);
			Pawn->StepView(1); // 2.5 m behind
			Sub = 0;
			Next();
		}
		break;
	case 461:
	{
		static const float Shots[] = { 1.2f, 0.35f, 0.35f, 0.35f, 1.6f, 0.35f, 0.35f, 0.35f };
		static const TCHAR* Names[] = { TEXT("1_left_a"), TEXT("2_left_b"), TEXT("3_left_c"), TEXT("4_left_d"), TEXT("5_right_a"), TEXT("6_right_b"), TEXT("7_right_c"), TEXT("8_right_d") };
		const int32 Count = UE_ARRAY_COUNT(Shots);
		const FVector Side = FVector::CrossProduct(FVector::UpVector, FRotator(0.0f, 200.0f, 0.0f).Vector());
		if (Sub < Count) { Pawn->AddMovementInput(Sub < 4 ? -Side : Side, 1.0f); PC->SetControlRotation(FRotator(-12.0f, 200.0f, 0.0f)); }
		if (Sub < Count && After(Shots[Sub])) { Capture(*FString::Printf(TEXT("scene_sidestep_%s"), Names[Sub])); ++Sub; Clock = 0.0f; }
		if (Sub == Count) { EndAutoRun(); }
		break;
	}
	// Scene "mask": a storm. Into the truck: the door shuts, the mask lifts. Use: the mask comes down, then the door opens.
	// Then the windscreen broken: back in, the mask stays down and the cab gives no air. Captures scene_mask_*.
	case 430:
		if (AppState == EMJApp::Playing && After(3.0f) && Truck)
		{
			Mission->Facts.bTruckReady = true;
			Mission->Facts.bWindscreenBroken = false;
			PC->SetComp(EMJCompState::Closed);
			ForceWeather((int32)EMJWeather::Storm);
			Sub = 0;
			Next();
		}
		break;
	case 431:
	{
		static float SuitAt = 0.0f;
		const UMJAudio* Audio = UMJAudio::Get(this);
		const TCHAR* ListenName = Audio ? (Audio->Listen() == EMJListen::CabVisorOpen ? TEXT("CabVisorOpen") : (Audio->Listen() == EMJListen::Cab ? TEXT("Cab") : TEXT("Helmet"))) : TEXT("-");
		auto Note = [&](const TCHAR* What)
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: mask %s: mode %s, mask %.2f, air %s, listen %s, suit %.1f, dust film %.2f"), What,
				PC->Mode() == EMJPlayerMode::Truck ? TEXT("truck") : TEXT("foot"), PC->MaskDown(), PC->HasAir() ? TEXT("yes") : TEXT("no"), ListenName, Mission->Facts.Suit, H->GritAmount());
		};
		PC->AutoUseEdge = false;
		if (Sub == 0 && After(4.0f)) { Capture(TEXT("scene_mask_0_outside_storm")); Note(TEXT("outside")); Truck->SetState(EMJTruckState::Ready); PC->EnterTruck(Truck); Truck->Look = FRotator(-12, 0, 0); Sub = 1; Clock = 0.0f; }
		else if (Sub == 1 && After(0.4f)) { Capture(TEXT("scene_mask_1_door_shutting")); Note(TEXT("door shutting")); Sub = 2; Clock = 0.0f; }
		else if (Sub == 2 && After(0.75f)) { Capture(TEXT("scene_mask_2_lifting")); Note(TEXT("lifting")); Sub = 3; Clock = 0.0f; }
		else if (Sub == 3 && After(2.0f)) { Capture(TEXT("scene_mask_3_up_in_cab")); Note(TEXT("up")); SuitAt = Mission->Facts.Suit; Sub = 4; Clock = 0.0f; }
		else if (Sub == 4 && After(2.0f))
		{
			if (Mission->Facts.Suit <= SuitAt) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: the cab does not top up the suit")); }
			PC->AutoUseEdge = true; // Use: leave
			Sub = 5; Clock = 0.0f;
		}
		else if (Sub == 5 && After(0.25f)) { Capture(TEXT("scene_mask_4_lowering_before_door")); Note(TEXT("lowering")); if (PC->Mode() != EMJPlayerMode::Truck) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: out before the mask came down")); } Sub = 6; Clock = 0.0f; }
		else if (Sub == 6 && After(1.5f)) { Capture(TEXT("scene_mask_5_out_again")); Note(TEXT("out")); Mission->Facts.bWindscreenBroken = true; Truck->SetState(EMJTruckState::Ready); PC->EnterTruck(Truck); Truck->Look = FRotator(-12, 0, 0); Sub = 7; Clock = 0.0f; }
		else if (Sub == 7 && After(1.0f)) { SuitAt = Mission->Facts.Suit; Sub = 8; Clock = 0.0f; }
		else if (Sub == 8 && After(3.0f))
		{
			Capture(TEXT("scene_mask_6_broken_glass_mask_stays"));
			Note(TEXT("broken glass"));
			if (PC->HasAir() || PC->MaskDown() < 1.0f) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: the broken cab still holds air")); }
			if (Mission->Facts.Suit > SuitAt) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: the broken cab still tops up the suit")); }
			Mission->Facts.bWindscreenBroken = false;
			Sub = 9; Clock = 0.0f;
		}
		else if (Sub == 9 && After(2.0f)) { Note(TEXT("mended")); EndAutoRun(); }
		break;
	}
	// Scene "cabstorm" (point 4): a full storm, in the truck. The dust let through the cab as before (mj.CabDust 1),
	// then kept outside the glass; then the windscreen broken, the dust comes in. Captures scene_cabstorm_*.
	case 470:
		if (AppState == EMJApp::Playing && After(3.0f) && Truck)
		{
			Mission->Facts.bTruckReady = true;
			Mission->Facts.bWindscreenBroken = false;
			PC->SetComp(EMJCompState::Closed);
			ForceWeather((int32)EMJWeather::Storm);
			Sub = 0;
			Next();
		}
		break;
	case 471:
	{
		IConsoleVariable* CabDust = IConsoleManager::Get().FindConsoleVariable(TEXT("mj.CabDust"));
		const AMJFx* Dust = Fx.Get();
		auto Note = [&](const TCHAR* What)
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: cabstorm %s: storm %.2f, mask %.2f, dust puffs at the eye %d, shown %d, whistle %s"), What, StormAmount(), PC->MaskDown(),
				Dust ? Dust->CabPuffs() : -1, Dust ? Dust->CabPuffsShown() : -1, UMJAudio::Get(this) && UMJAudio::Get(this)->IsLooping(TEXT("A_Helmet_Whistle")) ? TEXT("on") : TEXT("off"));
		};
		PC->AutoUseEdge = false;
		// The storm builds for about 17 s; wait it out on foot, facing upwind (the visor takes the storm full on: no marks on it).
		if (Sub == 0) { PC->SetControlRotation(FRotator(6.0f, WeatherValues.WindYaw + 180.0f, 0.0f)); }
		if (Sub == 0 && After(18.0f)) { Capture(TEXT("scene_cabstorm_0_outside")); Note(TEXT("outside")); Sub = 42; Clock = 0.0f; }
		else if (Sub == 42 && After(0.2f)) { if (CabDust) { CabDust->Set(1); } Truck->SetState(EMJTruckState::Ready); PC->EnterTruck(Truck); Truck->Look = FRotator(-6, 0, 0); Sub = 1; Clock = 0.0f; }
		else if (Sub == 1 && After(5.0f)) { Capture(TEXT("scene_cabstorm_1_before_dust_in_cab")); Note(TEXT("before")); if (CabDust) { CabDust->Set(0); } Sub = 2; Clock = 0.0f; }
		else if (Sub == 2 && After(1.0f)) { Note(TEXT("after 1 s")); Sub = 3; Clock = 0.0f; }
		else if (Sub == 3 && After(3.0f))
		{
			Capture(TEXT("scene_cabstorm_2_after_dust_outside"));
			Note(TEXT("after"));
			if (Dust && Dust->CabPuffsShown() > 0) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: dust still shows inside the sealed cab")); }
			Sub = 40; Clock = 0.0f; // the capture is taken at the end of the frame: turn the head on the next one
		}
		else if (Sub == 40 && After(0.2f)) { Truck->Look = FRotator(-4, -70, 0); Sub = 4; Clock = 0.0f; }
		else if (Sub == 4 && After(2.0f)) { Capture(TEXT("scene_cabstorm_3_after_side_window")); Note(TEXT("side")); Sub = 41; Clock = 0.0f; }
		else if (Sub == 41 && After(0.2f)) { Truck->Look = FRotator(-6, 0, 0); Mission->Facts.bWindscreenBroken = true; Sub = 5; Clock = 0.0f; }
		else if (Sub == 5 && After(4.0f)) { Capture(TEXT("scene_cabstorm_4_broken_glass_dust_in")); Note(TEXT("broken glass")); Mission->Facts.bWindscreenBroken = false; Sub = 6; Clock = 0.0f; }
		else if (Sub == 6 && After(2.0f)) { Note(TEXT("mended")); EndAutoRun(); }
		break;
	}
	// Scene "stones" (point 8): a full storm by the capsule, on foot, for a minute at real speed, the hits counted by
	// surface every 10 s; then 20 s in the truck (no hit on Elias); then out again and the game handed over. Captures scene_stones_*.
	case 480:
		if (AppState == EMJApp::Playing && After(3.0f) && Truck)
		{
			Mission->Facts.bTruckReady = true;
			PC->SetComp(EMJCompState::Closed);
			ForceWeather((int32)EMJWeather::Storm);
			StandBy(ThingAt(TEXT("Capsule")), 650.0f, WeatherValues.WindYaw + 180.0f); // upwind of the capsule, facing it
			Sub = 0;
			Next();
		}
		break;
	case 481:
	{
		const AMJStones* S = Stones.Get();
		auto Note = [&](const TCHAR* What)
		{
			if (!S) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: stones: none")); return; }
			const UMJAudio* Audio = UMJAudio::Get(this);
			const int32 Ear = Audio ? (int32)Audio->Listen() : -1;
			static const TCHAR* Ears[] = { TEXT("Free"), TEXT("Helmet"), TEXT("ThirdPerson"), TEXT("Cab"), TEXT("CabVisorOpen") };
			UE_LOG(LogMJ, Log, TEXT("AutoRun: stones %s: storm %.2f, rate %.2f, thrown %d; hits suit %d, helmet %d, metal %d, rock %d, sand %d; mode %s, view %s, listen %s"), What, StormAmount(), S->Rate(), S->Thrown(),
				S->Hits(EMJStoneHit::Suit), S->Hits(EMJStoneHit::Helmet), S->Hits(EMJStoneHit::Metal), S->Hits(EMJStoneHit::Rock), S->Hits(EMJStoneHit::Sand), PC->Mode() == EMJPlayerMode::Truck ? TEXT("truck") : TEXT("foot"),
				PC->ThirdPerson() ? TEXT("behind") : TEXT("eyes"), Ear >= 0 && Ear < 5 ? Ears[Ear] : TEXT("-"));
		};
		static int32 OnElias = 0;
		static float RampClock = 0.0f;
		PC->AutoUseEdge = false;
		// While the storm builds (about 17 s), the rate every 2 s: nothing at first, then a fast climb.
		if (Sub < 2) { RampClock += GetWorld()->GetDeltaSeconds(); if (RampClock >= 2.0f) { RampClock = 0.0f; if (S) { UE_LOG(LogMJ, Log, TEXT("AutoRun: stones ramp: storm %.2f, strength %.2f, rate %.2f"), StormAmount(), S->Rate(), S->Rate()); } } }
		if (Sub < 6 && After(10.0f))
		{
			Note(*FString::Printf(TEXT("on foot %d s"), 10 * (Sub + 1)));
			if (Sub == 1) { Capture(TEXT("scene_stones_1_on_foot_by_the_capsule")); }
			if (Sub == 3) { PC->SetControlRotation(FRotator(-4.0f, WeatherValues.WindYaw + 90.0f, 0.0f)); Capture(TEXT("scene_stones_2_across_the_wind")); }
			if (Sub == 3) { Pawn->StepView(+2); }  // 40 to 60 s: seen from behind, out of the helmet
			if (Sub == 5) { Pawn->StepView(-9); }  // back into the helmet before the truck
			++Sub; Clock = 0.0f;
		}
		else if (Sub == 6 && After(2.5f)) { if (S) { OnElias = S->Hits(EMJStoneHit::Suit) + S->Hits(EMJStoneHit::Helmet); } Truck->SetState(EMJTruckState::Ready); PC->EnterTruck(Truck); Sub = 7; Clock = 0.0f; }
		else if (Sub == 7 && After(20.0f))
		{
			Note(TEXT("after 20 s in the truck"));
			Capture(TEXT("scene_stones_3_in_the_truck"));
			if (S && S->Hits(EMJStoneHit::Suit) + S->Hits(EMJStoneHit::Helmet) > OnElias) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: a stone hit Elias in the truck")); }
			PC->AutoUseEdge = true; // Use: out again
			Sub = 8; Clock = 0.0f;
		}
		else if (Sub == 8 && After(3.0f)) { Note(TEXT("out again")); EndAutoRun(); }
		break;
	}
	// Scene "wipers" (point 9): in the cab, the glass on a calm day; then a full storm caking it; one stroke of the
	// wipers (caught half way), three, then driving with the storm on the glass, and the dust coming back over a minute.
	// Captures scene_wipers_*.
	case 490:
		if (AppState == EMJApp::Playing && After(3.0f) && Truck)
		{
			Mission->Facts.bTruckReady = true;
			Mission->Facts.bWindscreenBroken = false;
			PC->SetComp(EMJCompState::Closed);
			ForceWeather((int32)EMJWeather::Calm);
			Truck->SetState(EMJTruckState::Ready);
			PC->EnterTruck(Truck);
			Sub = 0;
			Next();
		}
		break;
	case 491:
	{
		auto Note = [&](const TCHAR* What)
		{
			static const TCHAR* States[] = { TEXT("parked"), TEXT("up"), TEXT("down") };
			UE_LOG(LogMJ, Log, TEXT("AutoRun: wipers %s: storm %.2f, dust on the glass %.2f, in the arcs %.2f, wipers %s, speed %.1f m/s"), What, StormAmount(),
				Truck->GlassDust(), Truck->WipedDust(), States[(int32)Truck->WiperState()], Truck->SpeedMs());
		};
		auto Press = [&]() { Truck->Wipe(); }; // what the Wipers action does (the key itself is checked by hand)
		PC->AutoUseEdge = false;
		Truck->Look = FRotator(-8.0f, 0.0f, 0.0f);
		if (Sub == 0 && After(4.0f)) { Capture(TEXT("scene_wipers_0_calm")); Note(TEXT("calm")); ForceWeather((int32)EMJWeather::Storm); Sub = 1; Clock = 0.0f; }
		else if (Sub == 1 && After(50.0f)) { Capture(TEXT("scene_wipers_1_storm_caked")); Note(TEXT("caked")); Sub = 2; Clock = 0.0f; }
		else if (Sub == 2 && After(0.3f)) { Press(); Sub = 3; Clock = 0.0f; }
		else if (Sub == 3 && After(0.38f)) { Capture(TEXT("scene_wipers_2_half_way_up")); Note(TEXT("half way up")); Sub = 4; Clock = 0.0f; }
		else if (Sub == 4 && After(1.5f)) { Capture(TEXT("scene_wipers_3_after_one")); Note(TEXT("after one")); Press(); Sub = 5; Clock = 0.0f; }
		else if (Sub == 5 && After(0.3f)) { Press(); Sub = 6; Clock = 0.0f; } // asked during the stroke: it follows on
		else if (Sub == 6 && After(3.0f)) { Capture(TEXT("scene_wipers_4_after_three")); Note(TEXT("after three")); Sub = 7; Clock = 0.0f; }
		else if (Sub == 7) { PC->AutoThrottle = 0.7f; if (After(6.0f)) { Capture(TEXT("scene_wipers_5_driving")); Note(TEXT("driving")); Sub = 8; Clock = 0.0f; } }
		else if (Sub == 8) { PC->AutoThrottle = 0.0f; if (After(60.0f)) { Capture(TEXT("scene_wipers_6_a_minute_later")); Note(TEXT("a minute later")); Sub = 9; Clock = 0.0f; } }
		else if (Sub == 9 && After(0.3f)) { Press(); Sub = 10; Clock = 0.0f; }
		else if (Sub == 10 && After(2.0f)) { Note(TEXT("wiped again")); EndAutoRun(); }
		break;
	}
	// Scene "shelter" (brief 3.3, section 24): a storm, standing in the capsule, then walking into the wind there; then out
	// through the hatch and the same outside. Logs inside or not, the wind's push, the dust on the visor. scene_shelter_*.
	case 500:
		if (AppState == EMJApp::Playing && After(3.0f))
		{
			PC->SetComp(EMJCompState::Closed);
			ForceWeather((int32)EMJWeather::Storm);
			StormNow = 1.0f;
			WeatherValues.Wind = 1.0f;
			Sub = 0;
			Next();
		}
		break;
	case 501:
	{
		static FVector From;
		auto Note = [&](const TCHAR* Where)
		{
			const FVector Moved = (Pawn->GetActorLocation() - From) * FVector(1.0f, 1.0f, 0.0f);
			UE_LOG(LogMJ, Log, TEXT("AutoRun: shelter, %s: indoors %s, in capsule %s, mask %.2f, wind against %.2f, moved %.0f cm, dust on the visor %.2f, storm %.2f"),
				Where, Indoors() ? TEXT("yes") : TEXT("no"), InCapsule(Pawn->GetActorLocation()) ? TEXT("yes") : TEXT("no"), PC->MaskDown(), Pawn->WindAgainst, Moved.Size(), H ? H->GritAmount() : -1.0f, StormAmount());
		};
		const AMJThing* Capsule = Thing(TEXT("Capsule"));
		static float SuitHeld = 0.0f;
		// Hold him on the quarters pivot. A storm would shove him out of the drum before the door seals.
		auto HoldInside = [&]()
		{
			AMJThing* Room = Thing(TEXT("Quarters"));
			if (!Room)
			{
				return;
			}
			const FVector Spot = Room->GetActorTransform().TransformPosition(FVector(0.0f, 0.0f, 150.0f));
			Pawn->SetActorLocation(Spot);
			Pawn->SetActorEnableCollision(false);
			if (UCharacterMovementComponent* Hold = Pawn->GetCharacterMovement())
			{
				Hold->SetMovementMode(MOVE_Flying);
				Hold->Velocity = FVector::ZeroVector;
			}
			PC->SetControlRotation(FRotator(-8.0f, Room->GetActorRotation().Yaw, 0.0f));
		};
		if (Sub == 0 && After(6.0f)) { From = Pawn->GetActorLocation(); PC->SetControlRotation(FRotator(-3.0f, WeatherValues.WindYaw + 180.0f, 0.0f)); Sub = 1; Clock = 0.0f; }
		else if (Sub == 1)
		{
			// Pushing upwind against the wall for 3 s: the wind must add nothing (wind against 0).
			Pawn->AddMovementInput(FRotator(0.0f, WeatherValues.WindYaw + 180.0f, 0.0f).Vector(), 1.0f);
			if (After(3.0f)) { Capture(TEXT("scene_shelter_0_capsule_storm_upwind")); Note(TEXT("capsule, walking upwind")); Sub = 2; Clock = 0.0f; }
		}
		else if (Sub == 2)
		{
			if (Capsule) { PC->SetControlRotation(FRotator(-4.0f, Capsule->GetActorRotation().Yaw, 0.0f)); }
			if (After(1.0f)) { Capture(TEXT("scene_shelter_1_capsule_storm_hatch")); Note(TEXT("capsule, toward the hatch")); Sub = 3; Clock = 0.0f; }
		}
		else if (Sub == 3 && ReachUse(Thing(TEXT("Hatch")), [&]() { return Mission->Facts.bHatchOpen; }, false)) { Sub = 4; Clock = 0.0f; }
		else if (Sub == 4 && Capsule)
		{
			// Out through the doorway, then 10 m on.
			const FVector Out = Capsule->GetActorLocation() + Capsule->GetActorForwardVector() * 1200.0f;
			PC->SetControlRotation((Out - Pawn->GetActorLocation()).Rotation());
			Pawn->AddMovementInput((Out - Pawn->GetActorLocation()).GetSafeNormal2D(), 1.0f);
			if (FVector::Dist2D(Pawn->GetActorLocation(), Out) < 150.0f || After(14.0f)) { Note(TEXT("outside, arrived")); From = FVector::ZeroVector; Sub = 5; Clock = 0.0f; }
		}
		else if (Sub == 5)
		{
			// Walking into the wind outside: the push is back.
			const FVector Aim = FRotator(0.0f, WeatherValues.WindYaw + 180.0f, 0.0f).Vector();
			PC->SetControlRotation(FRotator(-3.0f, WeatherValues.WindYaw + 180.0f, 0.0f));
			Pawn->AddMovementInput(Aim, 1.0f);
			if (After(1.0f) && From.IsZero()) { From = Pawn->GetActorLocation(); }
			if (After(4.0f)) { Capture(TEXT("scene_shelter_2_outside_storm")); Note(TEXT("outside, into the wind")); Sub = 6; Clock = 0.0f; }
		}
		else if (Sub == 6)
		{
			// Built quarters, and a built solar moved to half the power distance (20 m of 40).
			SetBuild(MJIds::Quarters, EMJBuildState::Built);
			SetBuild(MJIds::SolarA, EMJBuildState::Built);
			AMJThing* Room = Thing(TEXT("Quarters"));
			AMJThing* Panel = Thing(TEXT("SolarA"));
			if (Room && Panel)
			{
				Panel->SetActorLocation(Room->GetActorLocation() + Room->GetActorRightVector() * (MJShelter::PowerMetres * 50.0f));
			}
			Mission->Facts.Suit = 50.0f;
			SuitHeld = 50.0f;
			HoldInside();
			Sub = 7;
			Clock = 0.0f;
		}
		else if (Sub == 7)
		{
			HoldInside();
			if (After(2.5f))
			{
				AMJThing* Room = Thing(TEXT("Quarters"));
				AMJThing* Panel = Thing(TEXT("SolarA"));
				const float Metres = (Room && Panel) ? FVector::Dist2D(Room->GetActorLocation(), Panel->GetActorLocation()) / 100.0f : -1.0f;
				const float AirNow = Mission->Facts.Suit;
				UE_LOG(LogMJ, Log, TEXT("AutoRun: shelter, quarters powered: indoors %s, sealed %s, mask %.2f, suit %.1f (was %.1f), panel %.0f m, power %s"),
					Indoors() ? TEXT("yes") : TEXT("no"), SealedAround(Pawn->GetActorLocation()) ? TEXT("yes") : TEXT("no"),
					PC->MaskDown(), AirNow, SuitHeld, Metres, ShelterPowered(FName(TEXT("Quarters"))) ? TEXT("yes") : TEXT("no"));
				if (PC->MaskDown() > 0.2f || AirNow < SuitHeld + 0.4f || !Indoors())
				{
					UE_LOG(LogMJ, Warning, TEXT("AutoRun: shelter: powered quarters did not raise the mask or fill the tank"));
				}
				Capture(TEXT("scene_shelter_3_quarters_powered"));
				if (Room && Panel)
				{
					Panel->SetActorLocation(Room->GetActorLocation() + Room->GetActorRightVector() * (MJShelter::PowerMetres * 100.0f * 2.0f));
				}
				SuitHeld = Mission->Facts.Suit;
				Sub = 8;
				Clock = 0.0f;
			}
		}
		else if (Sub == 8)
		{
			HoldInside();
			if (After(2.0f))
			{
				AMJThing* Room = Thing(TEXT("Quarters"));
				AMJThing* Panel = Thing(TEXT("SolarA"));
				const float Metres = (Room && Panel) ? FVector::Dist2D(Room->GetActorLocation(), Panel->GetActorLocation()) / 100.0f : -1.0f;
				const float AirNow = Mission->Facts.Suit;
				const float Rose = AirNow - SuitHeld;
				UE_LOG(LogMJ, Log, TEXT("AutoRun: shelter, quarters unpowered: indoors %s, sealed %s, mask %.2f, suit %.1f (rose %.2f), panel %.0f m, power %s"),
					Indoors() ? TEXT("yes") : TEXT("no"), SealedAround(Pawn->GetActorLocation()) ? TEXT("yes") : TEXT("no"),
					PC->MaskDown(), AirNow, Rose, Metres, ShelterPowered(FName(TEXT("Quarters"))) ? TEXT("yes") : TEXT("no"));
				if (PC->MaskDown() < 0.8f || Indoors() || Rose > 0.2f)
				{
					UE_LOG(LogMJ, Warning, TEXT("AutoRun: shelter: quarters still hold air with the panel too far"));
				}
				Capture(TEXT("scene_shelter_4_quarters_unpowered"));
				Pawn->SetActorEnableCollision(true);
				if (UCharacterMovementComponent* Hold = Pawn->GetCharacterMovement())
				{
					Hold->SetMovementMode(MOVE_Walking);
				}
				EndAutoRun();
			}
		}
		break;
	}
	// Scene "missions" (brief 3.3, section 25): at the fuel step, on foot 60 m from the truck the guidance points at the
	// truck; at the wheel, at the refinery. Then the Comp's missions, a side mission unpinned, the HUD without it.
	case 510:
		if (AppState == EMJApp::Playing && After(3.0f) && Truck)
		{
			FMJFacts& MF = Mission->Facts;
			MF.bCompLinked = true; MF.bHatchOpen = true; MF.bExited = true; MF.bTruckReady = true;
			for (int32 i = 0; i < 8 && Mission->Objective() != EMJObjective::Depart; ++i) { Mission->Advance(); }
			ApplyFactsToWorld();
			Truck->SetState(EMJTruckState::Ready);
			PC->SetComp(EMJCompState::Closed);
			StandBy(Truck->GetActorLocation(), 6000.0f, 0.0f);
			UE_LOG(LogMJ, Log, TEXT("AutoRun: missions: objective %d, mode %d"), (int32)Mission->Objective(), MF.Mode);
			Next();
		}
		break;
	case 511: case 513:
		if (After(2.0f))
		{
			FVector Where; FText Name;
			const bool bGuide = Guidance(Where, Name);
			const bool bAtTruck = Truck && FVector::Dist2D(Where, Truck->GetActorLocation()) < 100.0f;
			UE_LOG(LogMJ, Log, TEXT("AutoRun: missions, %s: guidance %s -> %s (%s)"), Step == 511 ? TEXT("on foot, 60 m off") : TEXT("at the wheel"),
				bGuide ? TEXT("yes") : TEXT("no"), *Name.ToString(), bAtTruck ? TEXT("the truck") : TEXT("not the truck"));
			Capture(Step == 511 ? TEXT("scene_missions_0_on_foot_points_truck") : TEXT("scene_missions_1_in_truck_points_refinery"));
			Next();
		}
		break;
	case 512: if (After(0.5f)) { StandBy(Truck->GetActorLocation(), 400.0f, 90.0f); PC->EnterTruck(Truck); Next(); } break;
	case 514: if (After(0.5f)) { PC->ExitTruck(); PC->CompDevice = 0; PC->SetComp(EMJCompState::Open); Next(); } break;
	case 515: if (After(2.0f)) { Capture(TEXT("scene_missions_2_comp")); Next(); } break;
	case 516:
		if (After(0.5f))
		{
			PC->CompPick(5, 1); // the pin of the second side mission, as a click on it
			UE_LOG(LogMJ, Log, TEXT("AutoRun: missions: side mission 1 pinned after the click: %s"), SideMissions().IsValidIndex(1) && !SideMissions()[1].bPinned ? TEXT("no (unpinned, good)") : TEXT("YES (no change)"));
			Next();
		}
		break;
	case 517: if (After(0.8f)) { Capture(TEXT("scene_missions_3_comp_unpinned")); PC->SetComp(EMJCompState::Closed); Next(); } break;
	case 518:
		if (After(1.5f))
		{
			TArray<FMJObjectiveLine> Lines;
			ObjectiveLines(Lines);
			UE_LOG(LogMJ, Log, TEXT("AutoRun: missions: %d lines on the HUD after unpinning"), Lines.Num());
			Capture(TEXT("scene_missions_4_hud_unpinned"));
			EndAutoRun();
		}
		break;
	// Scene "loose" (brief 3.3, section 26): walk into the tool kit and push it over the sand; run into the supply crate
	// and tip it on its side; then pick the tool kit up as usual. Logs how far each moved. scene_loose_*.
	case 520:
		if (AppState == EMJApp::Playing && After(3.0f))
		{
			PC->SetComp(EMJCompState::Closed);
			FMJFacts& MF = Mission->Facts;
			MF.bCompLinked = true; MF.bHatchOpen = true; MF.bExited = true;
			for (int32 i = 0; i < 8 && Mission->Objective() == EMJObjective::LinkComp; ++i) { Mission->Advance(); }
			ApplyFactsToWorld();
			StandBy(ThingAt(TEXT("Gear_ToolKit")), 450.0f, 30.0f);
			Sub = 0;
			Next();
		}
		break;
	case 521:
	{
		static FVector KitFrom, CrateFrom;
		AMJThing* Kit = Thing(TEXT("Gear_ToolKit"));
		AMJThing* Crate = Thing(TEXT("Gear_SupplyCrate"));
		if (!Kit || !Crate) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: loose: tool kit or crate missing")); EndAutoRun(); break; }
		if (Sub == 0 && After(1.5f)) { KitFrom = Kit->GetActorLocation(); Capture(TEXT("scene_loose_0_toolkit_before")); Sub = 1; Clock = 0.0f; }
		else if (Sub == 1)
		{
			// Walk into it and keep leaning for 3 s.
			const FVector Aim = (Kit->GetActorLocation() - Pawn->GetActorLocation()).GetSafeNormal2D();
			PC->SetControlRotation(FRotator(-25.0f, Aim.Rotation().Yaw, 0.0f));
			Pawn->bSprinting = false;
			Pawn->AddMovementInput(Aim, 1.0f);
			if (After(4.5f))
			{
				Capture(TEXT("scene_loose_1_toolkit_pushed"));
				UE_LOG(LogMJ, Log, TEXT("AutoRun: loose: tool kit pushed %.0f cm, %.0f cm above the sand, tipped %s"),
					FVector::Dist2D(KitFrom, Kit->GetActorLocation()), Kit->GetActorLocation().Z - GroundZ(Kit->GetActorLocation()), Kit->bToppled ? TEXT("yes") : TEXT("no"));
				StandBy(ThingAt(TEXT("Gear_SupplyCrate")), 900.0f, 200.0f);
				Sub = 2; Clock = 0.0f;
			}
		}
		else if (Sub == 2 && After(1.0f)) { CrateFrom = Crate->GetActorLocation(); Sub = 3; Clock = 0.0f; }
		else if (Sub == 3)
		{
			// Lope straight into it.
			const FVector Aim = (Crate->GetActorLocation() - Pawn->GetActorLocation()).GetSafeNormal2D();
			PC->SetControlRotation(FRotator(-20.0f, Aim.Rotation().Yaw, 0.0f));
			Pawn->bSprinting = true;
			Pawn->AddMovementInput(Aim, 1.0f);
			if (Crate->bToppled || After(5.0f)) { Pawn->bSprinting = false; Sub = 4; Clock = 0.0f; }
		}
		else if (Sub == 4 && After(1.5f))
		{
			StandBy(Crate->GetActorLocation(), 380.0f, 120.0f);
			Sub = 5; Clock = 0.0f;
		}
		else if (Sub == 5 && After(1.0f))
		{
			Capture(TEXT("scene_loose_2_crate_tipped"));
			UE_LOG(LogMJ, Log, TEXT("AutoRun: loose: crate moved %.0f cm, tipped %s, %.0f cm above the sand"),
				FVector::Dist2D(CrateFrom, Crate->GetActorLocation()), Crate->bToppled ? TEXT("yes") : TEXT("NO"), Crate->GetActorLocation().Z - GroundZ(Crate->GetActorLocation()));
			Sub = 6; Clock = 0.0f;
		}
		else if (Sub == 6 && Take(TEXT("Gear_ToolKit")))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: loose: tool kit picked up after the push: %s"), Mission->Facts.HasGear(0) ? TEXT("yes") : TEXT("NO"));
			EndAutoRun();
		}
		break;
	}
	// Scene "bounds" (brief 3.3, section 34): out in the open, calm. 10 s of a plain run, then 10 s of bounds taken in
	// rhythm (pressed as the boots touch), each measured; then two trips: dropped from 7 m, and touching down far too fast.
	// Captures scene_bounds_*.
	case 540:
		if (AppState == EMJApp::Playing && After(5.0f))
		{
			PC->SetComp(EMJCompState::Closed);
			FMJFacts& MF = Mission->Facts;
			MF.EvacLeft = -1.0f; MF.bSuitLeak = false; MF.Suit = 95.0f; MF.Hour = 11.0f;
			ForceWeather((int32)EMJWeather::Calm);
			StormNow = 0.0f;
			Queue.Reset();
			StandBy(ThingAt(TEXT("Wreck")), 3600.0f, 0.0f); // room to run
			Next();
		}
		break;
	// Section 39 measurements. All on a long flat run-up, calm, heading 100 degrees, speeds in cm/s over the ground.
	// 541 walk (no Shift) then a Space without Shift (no gain); 543 the run: ramp, peak, fatigue; 545 bounds in rhythm
	// (auto-timed to the touch-down): the plateau; 547 a missed rhythm; 548 100 bounds counted for front flips.
	case 541:
	{
		static FVector From;
		if (Sub == 0)
		{
			PC->SetControlRotation(FRotator(0.0f, 100.0f, 0.0f));
			Pawn->AddMovementInput(FRotator(0.0f, 100.0f, 0.0f).Vector(), 1.0f);
			Pawn->bSprinting = false;
			if (After(4.0f))
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: speed: walk (no Shift): %.0f cm/s (%.2f m/s), target 130"), Pawn->GetVelocity().Size2D(), Pawn->GetVelocity().Size2D() / 100.0f);
				Pawn->Bound(false); // Space without Shift
				Sub = 1; Clock = 0.0f;
			}
		}
		else
		{
			PC->SetControlRotation(FRotator(0.0f, 100.0f, 0.0f));
			Pawn->AddMovementInput(FRotator(0.0f, 100.0f, 0.0f).Vector(), 1.0f);
			static float Top = 0.0f;
			if (Clock < 0.05f) { Top = 0.0f; }
			Top = FMath::Max(Top, Pawn->GetVelocity().Size2D());
			if (After(2.5f))
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: speed: Space without Shift while walking: top %.0f cm/s (no gain over 130 expected)"), Top);
				if (Top > 150.0f) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: a plain jump gains speed")); }
				Next();
			}
		}
		break;
	}
	case 542:
	case 544:
	case 546:
		if (After(3.0f)) { Pawn->bSprinting = false; Next(); } // stand and breathe a moment
		break;
	case 543:
	{
		// The run, Shift held 14 s: the ramp (samples at 1, 2, 3.5 s), the peak, then the fatigue (at 8, 11, 14 s).
		PC->SetControlRotation(FRotator(0.0f, 100.0f, 0.0f));
		Pawn->AddMovementInput(FRotator(0.0f, 100.0f, 0.0f).Vector(), 1.0f);
		Pawn->bSprinting = true;
		static int32 Logged = 0;
		static float Peak = 0.0f;
		if (Clock < 0.05f) { Logged = 0; Peak = 0.0f; }
		Peak = FMath::Max(Peak, Pawn->GetVelocity().Size2D());
		static const float At[] = { 1.0f, 2.0f, 3.5f, 5.0f, 8.0f, 11.0f, 14.0f };
		if (Logged < 7 && After(At[Logged]))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: speed: run at %.1f s: %.0f cm/s (%.2f m/s), breath %.2f, peak %.0f"), At[Logged], Pawn->GetVelocity().Size2D(), Pawn->GetVelocity().Size2D() / 100.0f, BreathEffort, Peak);
			++Logged;
		}
		if (After(14.0f)) { Pawn->bSprinting = false; Next(); }
		break;
	}
	case 545:
	case 548:
	{
		// Bounds in rhythm, pressed as the boots touch (the way a good player does). 545: 14 s, the plateau. 548: 100 bounds.
		static FVector From;
		static int32 Bounds = 0;
		static float Top = 0.0f;
		const bool bCount = Step == 548;
		if (Clock < 0.05f) { From = Pawn->GetActorLocation(); Bounds = 0; Top = 0.0f; Pawn->FlipCount = 0; Pawn->FastBounds = 0; Pawn->BoundCount = 0; }
		PC->SetControlRotation(FRotator(0.0f, 100.0f, 0.0f));
		Pawn->AddMovementInput(FRotator(0.0f, 100.0f, 0.0f).Vector(), 1.0f);
		Pawn->bSprinting = true;
		const UCharacterMovementComponent* TMove = Pawn->GetCharacterMovement();
		if (!Pawn->IsStumbling())
		{
			const bool bPress = TMove->IsMovingOnGround() ? true : (Pawn->TimeToGround() < 0.06f);
			if (bPress && (Pawn->IsBounding() || TMove->IsMovingOnGround() || Pawn->GetVelocity().Z < 0.0f)) { Pawn->Bound(true); }
		}
		Top = FMath::Max(Top, Pawn->GetVelocity().Size2D());
		if (FVector::Dist2D(Pawn->GetActorLocation(), From) > 2800.0f)
		{
			// Out of room: back to the start, still bounding.
			FVector Back = From; Back.Z = GroundZ(Back) + 100.0f;
			const FVector Keep = Pawn->GetVelocity();
			Pawn->SetActorLocation(Back);
			Pawn->GetCharacterMovement()->Velocity = Keep;
		}
		if (!bCount && After(5.0f) && !After(5.05f)) { Capture(TEXT("scene_bounds_mid")); }
		Bounds = Pawn->BoundCount;
		const bool bDone = bCount ? (Bounds >= 100 || After(240.0f)) : After(14.0f);
		if (bDone)
		{
			if (bCount)
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: bounds: %d bounds counted, %d at speed above 5.5 m/s, front flips %d (5 percent of the fast ones expected: about %.1f), top %.0f cm/s"),
					Bounds, Pawn->FastBounds, Pawn->FlipCount, Pawn->FastBounds * 0.05f, Top);
			}
			else
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: bounds: in rhythm for 14 s: top speed %.0f cm/s (%.2f m/s), momentum %.2f, stumbling %s, breath %.2f"),
					Top, Top / 100.0f, Pawn->Elan(), Pawn->IsStumbling() ? TEXT("yes") : TEXT("no"), BreathEffort);
			}
			Pawn->bSprinting = false;
			Next();
		}
		break;
	}
	case 547:
	{
		// A missed rhythm: bound to the plateau, then stop pressing with Shift held. Speed lost 1 s after the last touch-down.
		static float TopSeen = 0.0f;
		PC->SetControlRotation(FRotator(0.0f, 100.0f, 0.0f));
		Pawn->AddMovementInput(FRotator(0.0f, 100.0f, 0.0f).Vector(), 1.0f);
		Pawn->bSprinting = true;
		const UCharacterMovementComponent* TMove = Pawn->GetCharacterMovement();
		if (Sub == 0)
		{
			if (Clock < 0.05f) { TopSeen = 0.0f; }
			if (!Pawn->IsStumbling() && (TMove->IsMovingOnGround() || Pawn->TimeToGround() < 0.06f)) { Pawn->Bound(true); }
			TopSeen = FMath::Max(TopSeen, Pawn->GetVelocity().Size2D());
			if (TopSeen > 640.0f && TMove->IsMovingOnGround()) { Sub = 1; Clock = 0.0f; } // last touch-down at the plateau: do not press
			else if (After(20.0f)) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: miss test: never reached the plateau (%.0f)"), TopSeen); Next(); }
		}
		else if (After(1.0f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: speed: after a missed rhythm (1 s): %.0f cm/s from %.0f, stumbling %s (40 percent at that speed)"),
				Pawn->GetVelocity().Size2D(), TopSeen, Pawn->IsStumbling() ? TEXT("yes") : TEXT("no"));
			Pawn->bSprinting = false;
			Next();
		}
		break;
	}
	case 549:
		if (Sub == 0 && After(2.0f))
		{
			// Dropped from 7 m: about 720 cm/s down on Mars at the touch-down, over the 480 that trips him.
			FVector At = Pawn->GetActorLocation();
			At.Z = GroundZ(At) + 700.0f;
			Pawn->SetActorLocation(At);
			Pawn->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
			Sub = 1; Clock = 0.0f;
		}
		else if (Sub == 1 && Pawn->GetCharacterMovement()->IsMovingOnGround())
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: bounds: dropped from 7 m: stumbles %s"), Pawn->IsStumbling() ? TEXT("yes (good)") : TEXT("NO"));
			if (!Pawn->IsStumbling()) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: a 7 m drop does not trip him")); }
			Capture(TEXT("scene_bounds_trip_drop"));
			Sub = 2; Clock = 0.0f;
		}
		else if (Sub == 2 && After(2.0f))
		{
			// Thrown forward much faster than any bound (a slope's worth): he trips at the touch-down.
			Pawn->LaunchCharacter(FRotator(0.0f, 100.0f, 0.0f).Vector() * 1400.0f + FVector(0.0f, 0.0f, 150.0f), true, true);
			Sub = 3; Clock = 0.0f;
		}
		else if (Sub == 3 && After(0.3f) && Pawn->GetCharacterMovement()->IsMovingOnGround())
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: bounds: down at 50 km/h: stumbles %s"), Pawn->IsStumbling() ? TEXT("yes (good)") : TEXT("NO"));
			if (!Pawn->IsStumbling()) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: touching down far too fast does not trip him")); }
			Capture(TEXT("scene_bounds_trip_fast"));
			Sub = 4; Clock = 0.0f;
		}
		else if (Sub == 4 && After(2.0f)) { EndAutoRun(); }
		else if (After(12.0f)) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: bounds: trip test timed out")); EndAutoRun(); }
		break;
	// Scene "helmet" (brief 3.3, section 30): in the capsule, hatch shut: the mask is off. Use on the hatch: the mask goes
	// on, then the hatch opens. Outside: it shuts by itself. Back inside, hatch shut: the mask comes off. Then the truck:
	// in (the door shuts, then the mask lifts), out (the mask first, then the door). Captures scene_helmet_*.
	case 550:
		PC->AutoUseEdge = false;
		if (AppState == EMJApp::Playing && After(4.0f))
		{
			PC->SetComp(EMJCompState::Closed);
			FMJFacts& MF = Mission->Facts;
			MF.EvacLeft = -1.0f; MF.bSuitLeak = false; MF.Hour = 11.0f;
			MF.bCompLinked = true; MF.bTruckReady = true;
			ForceWeather((int32)EMJWeather::Calm);
			StormNow = 0.0f;
			Queue.Reset();
			if (const AMJThing* Capsule = Thing(TEXT("Capsule"))) { Pawn->SetActorLocation(Capsule->GetActorLocation() + FVector(0.0f, 0.0f, 100.0f)); }
			Sub = 0;
			Next();
		}
		break;
	case 551:
	{
		PC->AutoUseEdge = false;
		AMJThing* Hatch = Thing(TEXT("Hatch"));
		if (Sub == 0 && After(2.0f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: helmet: in the capsule, hatch shut: mask %.2f (0 = off), air %s"), PC->MaskDown(), PC->HasAir() ? TEXT("yes") : TEXT("no"));
			if (PC->MaskDown() > 0.0f) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: the mask stays on in the sealed capsule")); }
			Capture(TEXT("scene_helmet_capsule_in"));
			Use(Hatch); // what Use on the hatch does
			Sub = 1; Clock = 0.0f;
		}
		else if (Sub == 1 && After(0.2f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: helmet: 0.2 s after Use: mask %.2f, hatch shut %s (should be: going on, yes)"), PC->MaskDown(), IsSealedDoorShut(Hatch) ? TEXT("yes") : TEXT("no"));
			if (!IsSealedDoorShut(Hatch)) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: the hatch opened before the mask was on")); }
			Sub = 2; Clock = 0.0f;
		}
		else if (Sub == 2 && After(1.0f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: helmet: 1.2 s after Use: mask %.2f, hatch shut %s (should be: on, no)"), PC->MaskDown(), IsSealedDoorShut(Hatch) ? TEXT("yes") : TEXT("no"));
			if (IsSealedDoorShut(Hatch) || PC->MaskDown() < 1.0f) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: mask on, then hatch open: not in that order")); }
			Capture(TEXT("scene_helmet_capsule_open"));
			StandBy(ThingAt(TEXT("Capsule")), 700.0f, 0.0f); // out through it
			Sub = 3; Clock = 0.0f;
		}
		else if (Sub == 3 && After(4.5f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: helmet: outside 4.5 s: hatch shut %s (should shut by itself), mask %.2f"), IsSealedDoorShut(Hatch) ? TEXT("yes") : TEXT("no"), PC->MaskDown());
			if (!IsSealedDoorShut(Hatch)) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: the hatch did not shut behind him")); }
			if (const AMJThing* Capsule = Thing(TEXT("Capsule"))) { Pawn->SetActorLocation(Capsule->GetActorLocation() + FVector(0.0f, 0.0f, 100.0f)); }
			Sub = 4; Clock = 0.0f;
		}
		else if (Sub == 4 && After(1.5f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: helmet: back inside, hatch shut: mask %.2f (0 = off)"), PC->MaskDown());
			if (PC->MaskDown() > 0.0f) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: the mask stays on back in the capsule")); }
			if (Truck)
			{
				StandBy(Truck->GetActorLocation(), 300.0f, Truck->GetActorRotation().Yaw - 90.0f);
				Truck->SetState(EMJTruckState::Ready);
			}
			Sub = 5; Clock = 0.0f;
		}
		else if (Sub == 5 && After(1.5f) && Truck)
		{
			PC->EnterTruck(Truck);
			Sub = 6; Clock = 0.0f;
		}
		else if (Sub == 6 && After(0.5f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: helmet: truck, 0.5 s in: mask %.2f (should still be on)"), PC->MaskDown());
			if (PC->MaskDown() < 1.0f) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: the mask lifts before the truck's door is shut")); }
			Sub = 7; Clock = 0.0f;
		}
		else if (Sub == 7 && After(1.5f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: helmet: truck, 2 s in: mask %.2f (0 = off)"), PC->MaskDown());
			if (PC->MaskDown() > 0.0f) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: the mask stays on in the sealed truck")); }
			Capture(TEXT("scene_helmet_truck_in"));
			PC->AutoUseEdge = true; // Use: leave
			Sub = 8; Clock = 0.0f;
		}
		else if (Sub == 8 && After(0.2f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: helmet: truck, 0.2 s after Use: still in %s, mask %.2f (should be: yes, going on)"), PC->Mode() == EMJPlayerMode::Truck ? TEXT("yes") : TEXT("no"), PC->MaskDown());
			Sub = 9; Clock = 0.0f;
		}
		else if (Sub == 9 && After(1.0f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: helmet: truck, 1.2 s after Use: on foot %s, mask %.2f"), PC->Mode() == EMJPlayerMode::Foot ? TEXT("yes") : TEXT("no"), PC->MaskDown());
			if (PC->Mode() != EMJPlayerMode::Foot) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: did not get out of the truck")); }
			Capture(TEXT("scene_helmet_truck_out"));
			Sub = 10; Clock = 0.0f;
		}
		else if (Sub == 10 && After(1.5f)) { EndAutoRun(); }
		break;
	}
	// Scene "sleep" (brief 3.3, section 27): 21 h 30, calm, standing in the capsule. Holding R outdoors first does nothing,
	// nor inside at 19 h with the sun still up; inside after dark it says goodnight and sleeps (what the held key calls;
	// the key itself is checked by hand). The night goes by at x10, seen from outside, until Garf's alarm at sunrise
	// (about 3 h 10: sleep follows the sun, Prophete, 14 nov.). Captures before, during and after. scene_sleep_*.
	case 530:
		if (AppState == EMJApp::Playing && After(3.0f))
		{
			PC->SetComp(EMJCompState::Closed);
			FMJFacts& MF = Mission->Facts;
			MF.EvacLeft = -1.0f; MF.bSuitLeak = false; MF.Suit = 90.0f; MF.Hour = 21.5f; // dark by the sun from about 20 h 50
			ForceWeather((int32)EMJWeather::Calm);
			StormNow = 0.0f;
			Queue.Reset();
			Sub = 0;
			Next();
		}
		break;
	case 531:
	{
		const FMJFacts& MF = Mission->Facts;
		if (Sub == 0 && After(4.0f))
		{
			// Outside (a few metres from the capsule): R held must not put him to sleep.
			StandBy(ThingAt(TEXT("Capsule")), 900.0f, 0.0f);
			Sub = 1; Clock = 0.0f;
			UE_LOG(LogMJ, Log, TEXT("AutoRun: sleep: going outside to test"));
		}
		else if (Sub == 1 && After(1.0f))
		{
			const bool bSlept = TrySleep();
			UE_LOG(LogMJ, Log, TEXT("AutoRun: sleep: outside at %.1f h, indoors %s: sleeps %s"), MF.Hour, Indoors() ? TEXT("yes") : TEXT("no"), bSlept ? TEXT("YES (wrong)") : TEXT("no (good)"));
			if (const AMJThing* Capsule = Thing(TEXT("Capsule"))) { Pawn->SetActorLocation(Capsule->GetActorLocation() + FVector(0.0f, 0.0f, 100.0f)); }
			Sub = 2; Clock = 0.0f;
		}
		else if (Sub == 2 && After(1.5f))
		{
			// Inside, but the sun still up (19 h): no sleep. Then back to the night.
			const float Night = Mission->Facts.Hour;
			Mission->Facts.Hour = 19.0f;
			const bool bByDay = TrySleep();
			UE_LOG(LogMJ, Log, TEXT("AutoRun: sleep: in the capsule at 19.0 h, sun %.1f degrees: sleeps %s"), MJSun::Elevation(19.0f), bByDay ? TEXT("YES (wrong)") : TEXT("no (good)"));
			Mission->Facts.Hour = Night;
			if (bByDay) { EndAutoRun(); break; }
			Capture(TEXT("scene_sleep_0_before_21h"));
			const bool bSlept = TrySleep();
			UE_LOG(LogMJ, Log, TEXT("AutoRun: sleep: in the capsule at %.1f h, indoors %s: sleeps %s"), MF.Hour, Indoors() ? TEXT("yes") : TEXT("no"), bSlept ? TEXT("yes") : TEXT("NO"));
			if (!bSlept) { EndAutoRun(); break; }
			Sub = 3; Clock = 0.0f;
		}
		else if (Sub == 3 && After(5.0f)) { Capture(TEXT("scene_sleep_1_settling")); Sub = 4; Clock = 0.0f; }
		else if (Sub == 4 && SleepState == EMJSleep::Asleep && MF.Hour >= 0.0f && MF.Hour < 1.0f) { Capture(TEXT("scene_sleep_2_asleep_midnight")); UE_LOG(LogMJ, Log, TEXT("AutoRun: sleep: midnight after %.0f s real"), Clock); Sub = 5; }
		else if (Sub == 5 && SleepState == EMJSleep::Asleep && MF.Hour >= 2.0f && MF.Hour < 3.0f) { Capture(TEXT("scene_sleep_3_asleep_2h")); Sub = 6; }
		else if (Sub == 6 && SleepState == EMJSleep::Waking) { UE_LOG(LogMJ, Log, TEXT("AutoRun: sleep: waking at %.2f h, sun %.1f degrees (sunrise: about 1), by the dawn alarm %s, %.0f s real since asleep"), MF.Hour, MJSun::Elevation(MF.Hour), bSleepDawn ? TEXT("yes") : TEXT("NO"), Clock); Sub = 7; Clock = 0.0f; }
		else if (Sub == 7 && SleepState == EMJSleep::Awake && After(2.5f))
		{
			Capture(TEXT("scene_sleep_4_awake_dawn"));
			UE_LOG(LogMJ, Log, TEXT("AutoRun: sleep: awake at %.2f h, time dilation %.1f, suit %.0f"), MF.Hour, UGameplayStatics::GetGlobalTimeDilation(this), MF.Suit);
			EndAutoRun();
		}
		else if (Sub >= 4 && Sub < 7 && Clock > 240.0f) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: sleep: no dawn after 4 min")); EndAutoRun(); }
		break;
	}
	// Scene "rescue" (brief 3.35, P4.5). Outside, the tank is walked down: Odette warns, a crate falls, he is walked to
	// it, the view goes black, one breath, the air is back. Captures scene_rescue_*. Step 560 (appended scene index 26).
	case 560:
	{
		if (AppState == EMJApp::Playing && After(3.0f))
		{
			PC->SetComp(EMJCompState::Closed);
			if (PC->Mode() == EMJPlayerMode::Truck) { PC->ExitTruck(); }
			const AMJThing* Pod = Thing(TEXT("Capsule"));
			FVector Stand = Pod ? Pod->GetActorLocation() + Pod->GetActorForwardVector() * 800.0f : Pawn->GetActorLocation();
			Stand.Z = GroundZ(Stand) + 92.0f;
			Pawn->SetActorLocation(Stand);
			Pawn->SetActorRotation(FRotator(0.0f, 0.0f, 0.0f));
			PC->SetControlRotation(FRotator(-6.0f, 0.0f, 0.0f));
			if (UCharacterMovementComponent* Hold = Pawn->GetCharacterMovement())
			{
				Hold->SetMovementMode(MOVE_Walking);
				Hold->Velocity = FVector::ZeroVector;
			}
			Mission->Facts.Suit = 70.0f;
			Queue.Reset();
			UE_LOG(LogMJ, Log, TEXT("AutoRun: rescue: outside, suit %.0f, indoors %s"), Mission->Facts.Suit, Indoors() ? TEXT("yes") : TEXT("no"));
			if (Indoors()) { UE_LOG(LogMJ, Warning, TEXT("AutoRun: rescue: still indoors, the tank will refill")); }
			Sub = 0;
			Next();
		}
		break;
	}
	case 561:
	{
		auto LookAt = [&](const FVector& Target, float Pitch)
		{
			const FVector Eye = Pawn->GetActorLocation() + FVector(0.0f, 0.0f, 66.0f);
			FRotator Look = (Target - Eye).Rotation();
			Look.Pitch = Pitch;
			Look.Roll = 0.0f;
			PC->SetControlRotation(Look);
		};
		if (Sub == 0 && After(0.4f))
		{
			Mission->Facts.Suit = 36.0f;
			Sub = 1;
			Clock = 0.0f;
		}
		else if (Sub == 1 && After(1.2f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: rescue warn: suit %.0f, phase %d"), Mission->Facts.Suit, (int32)RescuePhase);
			Capture(TEXT("scene_rescue_0_warn"));
			Mission->Facts.Suit = 20.0f;
			Sub = 2;
			Clock = 0.0f;
		}
		else if (Sub == 2 && After(1.2f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: rescue hold: suit %.0f, phase %d"), Mission->Facts.Suit, (int32)RescuePhase);
			Capture(TEXT("scene_rescue_1_hold"));
			Mission->Facts.Suit = 10.0f;
			PC->SetControlRotation(FRotator(-35.0f, 0.0f, 0.0f));
			Sub = 3;
			Clock = 0.0f;
		}
		else if (Sub == 3 && After(1.2f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: rescue inbound: suit %.0f, phase %d, crate %s"), Mission->Facts.Suit, (int32)RescuePhase, RescueCrate ? TEXT("yes") : TEXT("no"));
			Capture(TEXT("scene_rescue_2_inbound"));
			Sub = 4;
			Clock = 0.0f;
		}
		else if (Sub == 4)
		{
			if (RescuePhase == EMJRescue::Landed || RescuePhase == EMJRescue::Walk)
			{
				LookAt(RescueLanding + FVector(0.0f, 0.0f, 80.0f), 0.0f);
				UE_LOG(LogMJ, Log, TEXT("AutoRun: rescue open: phase %d, landing %.0f m"), (int32)RescuePhase, FVector::Dist2D(Pawn->GetActorLocation(), RescueLanding) / 100.0f);
				Capture(TEXT("scene_rescue_3_open"));
				Mission->Facts.Suit = 0.0f;
				Sub = 5;
				Clock = 0.0f;
			}
			else if (After(20.0f))
			{
				UE_LOG(LogMJ, Warning, TEXT("AutoRun: rescue: crate did not land (phase %d)"), (int32)RescuePhase);
				EndAutoRun();
			}
		}
		else if (Sub == 5)
		{
			LookAt(RescueLanding + FVector(0.0f, 0.0f, 60.0f), -4.0f);
			// The lid waits OpenSeconds (1.4 s) after landing, then he walks. Capture a couple of seconds into that walk.
			if (RescuePhase == EMJRescue::Walk && After(3.5f))
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: rescue walk: suit %.0f, %.0f m out"), Mission->Facts.Suit, FVector::Dist2D(Pawn->GetActorLocation(), RescueLanding) / 100.0f);
				Capture(TEXT("scene_rescue_4_walk"));
				Sub = 6;
				Clock = 0.0f;
			}
			else if (After(45.0f))
			{
				UE_LOG(LogMJ, Warning, TEXT("AutoRun: rescue: walk did not start (phase %d)"), (int32)RescuePhase);
				EndAutoRun();
			}
		}
		else if (Sub == 6)
		{
			if (RescuePhase == EMJRescue::Black && RescueClock >= 1.2f)
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: rescue black: fade %.2f"), H->FadeAlpha());
				Capture(TEXT("scene_rescue_5_black"));
				Sub = 7;
				Clock = 0.0f;
			}
			else if (RescuePhase == EMJRescue::Breath || RescuePhase == EMJRescue::None)
			{
				UE_LOG(LogMJ, Warning, TEXT("AutoRun: rescue: black step missed (phase %d)"), (int32)RescuePhase);
				Capture(TEXT("scene_rescue_5_black"));
				Sub = 7;
				Clock = 0.0f;
			}
			else if (After(40.0f))
			{
				UE_LOG(LogMJ, Warning, TEXT("AutoRun: rescue: no fade (phase %d)"), (int32)RescuePhase);
				EndAutoRun();
			}
		}
		else if (Sub == 7)
		{
			if (RescuePhase == EMJRescue::None && Mission->Facts.Suit >= 50.0f)
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: rescue breath: suit %.0f, phase none, play continues"), Mission->Facts.Suit);
				Capture(TEXT("scene_rescue_6_breath"));
				EndAutoRun();
			}
			else if (After(12.0f))
			{
				UE_LOG(LogMJ, Warning, TEXT("AutoRun: rescue: air did not come back (phase %d, suit %.0f)"), (int32)RescuePhase, Mission->Facts.Suit);
				Capture(TEXT("scene_rescue_6_breath"));
				EndAutoRun();
			}
		}
		break;
	}
	// Scene "player": the ad in the video player, opened from the Credits page; x1, x0.5 with the magnifier, x2 with
	// the magnifier, paused; then Esc must bring back the Credits page. Captures scene_player_*.
	case 600:
		if (After(0.5f)) { H->OpenCredits(); Next(); }
		break;
	case 601:
		if (After(1.0f)) { H->OpenMovie({ TEXT("garfield_ad_v7_1080p_web.mp4") }, MJMovie::EUse::Player, true, nullptr); Sub = 0; Next(); }
		break;
	case 602:
	{
		auto Note = [&](const TCHAR* What)
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: player %s: state %d, x%.1f, magnifier %s, top %s"), What, (int32)MJMovie::State(), MJMovie::Rate(), MJMovie::LensOn() ? TEXT("on") : TEXT("off"), *H->TopId().ToString());
		};
		// A capture is taken at the end of the frame: the next change waits a beat after it (odd Sub).
		if (Sub == 0 && MJMovie::State() == MJMovie::EState::Playing && After(3.0f)) { Capture(TEXT("scene_player_1_x1")); Note(TEXT("x1")); Sub = 1; Clock = 0.0f; }
		else if (Sub == 1 && After(0.3f)) { MJMovie::SetForTest(0.5f, true, FVector2D(760.0, 420.0), false); Sub = 2; Clock = 0.0f; }
		else if (Sub == 2 && After(3.0f)) { Capture(TEXT("scene_player_2_half_magnifier")); Note(TEXT("x0.5")); Sub = 3; Clock = 0.0f; }
		else if (Sub == 3 && After(0.3f)) { MJMovie::SetForTest(2.0f, true, FVector2D(1180.0, 520.0), false); Sub = 4; Clock = 0.0f; }
		else if (Sub == 4 && After(3.0f)) { Capture(TEXT("scene_player_3_double_magnifier")); Note(TEXT("x2")); Sub = 5; Clock = 0.0f; }
		else if (Sub == 5 && After(0.3f)) { MJMovie::Key(EKeys::SpaceBar, false); Sub = 6; Clock = 0.0f; }
		else if (Sub == 6 && After(1.0f)) { Capture(TEXT("scene_player_4_paused")); Note(TEXT("paused")); Sub = 7; Clock = 0.0f; }
		else if (Sub == 7 && After(0.3f)) { MJMovie::Key(EKeys::Escape, false); Sub = 8; Clock = 0.0f; }
		else if (Sub == 8 && After(1.0f))
		{
			Capture(TEXT("scene_player_5_back_to_credits"));
			Note(TEXT("after Esc"));
			UE_LOG(LogMJ, Log, TEXT("AutoRun: player: Esc back to the Credits page: %s"), !MJMovie::IsOpen() && H->TopId() == FName(TEXT("Credits")) ? TEXT("yes") : TEXT("NO"));
			Sub = 9; Clock = 0.0f;
		}
		else if (Sub == 9 && After(1.0f)) { EndAutoRun(); }
		break;
	}
	// Scene "credsweep": the credits film from the Credits page, one capture every 7 s to the end (to find the dream/grant
	// scene and its caption). Captures scene_credsweep_<seconds>.
	case 630:
		if (After(0.5f)) { H->OpenCredits(); Next(); }
		break;
	case 631:
		if (After(1.0f)) { H->OpenMovie({ TEXT("credits_v3_1080p_web.mp4") }, MJMovie::EUse::Player, true, nullptr); Next(); }
		break;
	case 632:
		if (MJMovie::State() == MJMovie::EState::Playing || MJMovie::State() == MJMovie::EState::Paused)
		{
			if (Sub == 0) { Clock = 0.0f; Sub = 1; }
			const int32 Index = Sub - 1;
			static float SweepFrom = -1.0f, SweepStep = 7.0f;
			if (SweepFrom < 0.0f) { SweepFrom = 3.0f; FParse::Value(FCommandLine::Get(), TEXT("MJSweepFrom="), SweepFrom); FParse::Value(FCommandLine::Get(), TEXT("MJSweepStep="), SweepStep); }
			if (Sub >= 1 && After(SweepStep * Index + SweepFrom) && Index < 17)
			{
				Capture(FString::Printf(TEXT("scene_credsweep_%03d"), FMath::RoundToInt(Index * SweepStep + SweepFrom)));
				++Sub;
			}
			if (Sub > 17) { Next(); }
		}
		else if (Sub > 0) { EndAutoRun(); } // the film ended by itself
		break;
	case 633: if (After(1.0f)) { MJMovie::Close(true); EndAutoRun(); } break;
	// Scene "launch": the launch films, skippable from the first launch (brief 0.64): the ident with its "Esc to skip"
	// hint, Space skips both films straight to the menu; a second launch, Esc does the same. Captures scene_launch_*.
	case 640:
		if (After(0.5f)) { StartIntro(); Next(); }
		break;
	case 641:
		if (MJMovie::IsOpen() && MJMovie::Index() == 0 && MJMovie::State() == MJMovie::EState::Playing && After(3.0f)) { Capture(TEXT("scene_launch_1_ident_skip_hint")); Next(); }
		break;
	case 642:
		if (After(0.3f)) { MJMovie::Key(EKeys::SpaceBar, false); Next(); }
		break;
	case 643:
		if (After(1.5f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: launch: first launch, Space skips both films straight to the menu: %s"), AppState == EMJApp::MainMenu && !MJMovie::IsOpen() ? TEXT("yes") : TEXT("NO"));
			Capture(TEXT("scene_launch_2_after_space_menu"));
			StartIntro();
			Next();
		}
		break;
	case 644:
		if (MJMovie::IsOpen() && MJMovie::State() == MJMovie::EState::Playing && After(2.0f)) { MJMovie::Key(EKeys::Escape, false); Next(); }
		break;
	case 645:
		if (After(1.5f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: launch: second launch, Esc skips both films straight to the menu: %s"), AppState == EMJApp::MainMenu && !MJMovie::IsOpen() ? TEXT("yes") : TEXT("NO"));
			Capture(TEXT("scene_launch_3_after_esc_menu"));
			Next();
		}
		break;
	case 646: if (After(1.0f)) { EndAutoRun(); } break;
	// Scene "stormclock" (brief 0.64): a Hardcore (Extreme) game, time sped up 10 times, the player looking upwind;
	// a capture and the weather logged at 0:10, 1:30, 3:00, 6:00 and 11:51 of the countdown, outside, facing upwind.
	// Pass 0.65b: before each shot, time goes back to x1 for 3 real seconds and the real frame rate is logged (average and worst
	// frame); the frame cap and vertical sync are off for the scene so they do not hide the cost. All put back at the end.
	case 650:
		if (After(0.5f))
		{
			StormClockWas = UMJUserSettings::Get()->Difficulty;
			UMJUserSettings::Get()->Difficulty = 2;
			NewGame();
			Next();
		}
		break;
	case 651:
		if (AppState == EMJApp::Playing && After(3.0f))
		{
			PC->SetComp(EMJCompState::Closed); // the countdown is held while the Comp is open
			StandBy(ThingAt(TEXT("Wreck")), 4200.0f, 0.0f); // outside from the start, so the 0:10 shot is outdoors too
			// Pass 0.65b: no frame cap, no vertical sync for this scene (put back in step 652).
			if (IConsoleVariable* MaxFps = IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS")))
			{
				StormClockMaxFpsWas = MaxFps->GetFloat();
				MaxFps->Set(0.0f, ECVF_SetByConsole);
			}
			if (IConsoleVariable* VSync = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VSync")))
			{
				StormClockVSyncWas = VSync->GetInt();
				VSync->Set(0, ECVF_SetByConsole);
			}
			UGameplayStatics::SetGlobalTimeDilation(this, 10.0f);
			UE_LOG(LogMJ, Log, TEXT("AutoRun: stormclock: Extreme, countdown %.1f min, time x10"), F.EvacTotal / 60.0f);
			Sub = 0;
			Next();
		}
		break;
	case 652:
	{
		PC->SetControlRotation(FRotator(4.0f, (-WeatherNow().WindDir()).Rotation().Yaw, 0.0f));
		const float In = (F.EvacTotal - F.EvacLeft) / 60.0f;
		// Pass 0.65: the front from the start, the storm at 3 minutes, the black storm at 6 (its Fury rises over 45 s).
		// Pass 0.65b: each stage starts measuring 3 s of play before its shot (time back to x1 for 3 real seconds), so the
		// shots land at about 0:10, 1:30, 3:15, 6:15 and 11:51. Step B: the storm blends in about 15 s and the black storm in
		// 12 s, so C and D are taken 15 s after their stage starts, once it is fully there (names kept for the baseline).
		static const float At[] = { 0.12f, 1.45f, 3.20f, 6.20f, 11.80f };
		static const TCHAR* Names[] = { TEXT("scene_stormclock_A_0m10"), TEXT("scene_stormclock_B_1m30"), TEXT("scene_stormclock_C_3m00"), TEXT("scene_stormclock_D_6m00"), TEXT("scene_stormclock_E_12m") };
		static const TCHAR* Labels[] = { TEXT("0:10"), TEXT("1:30"), TEXT("3:15"), TEXT("6:15"), TEXT("11:51") };
		static bool bMeasuring = false;
		static double FpsTime = 0.0;
		static int32 FpsCount = 0;
		static double FpsWorst = 0.0;
		if (Sub < 5 && !bMeasuring && In >= At[Sub])
		{
			UGameplayStatics::SetGlobalTimeDilation(this, 1.0f);
			bMeasuring = true; FpsTime = 0.0; FpsCount = 0; FpsWorst = 0.0;
			Clock = 0.0f;
		}
		else if (bMeasuring)
		{
			// Real, unscaled frame time (time dilation does not touch it); the frame where measuring started is left out.
			const double Dt = FApp::GetDeltaTime();
			FpsTime += Dt; ++FpsCount; FpsWorst = FMath::Max(FpsWorst, Dt);
			if (Clock >= 3.0f)
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: stormclock fps %s: avg %.1f fps, worst %.1f ms"),
					Labels[Sub], FpsTime > 0.0 ? FpsCount / FpsTime : 0.0, FpsWorst * 1000.0);
				UE_LOG(LogMJ, Log, TEXT("AutoRun: stormclock: %.2f min in, weather %d, dust %.2f, wind %.0f km/h, fury %.2f, gust %.2f, visibility %.0f m, stage %d, dust wall shown %s"),
					In, (int32)Weather(), StormAmount(), WeatherNow().WindKmh, WeatherNow().Fury, WeatherNow().Gust, WeatherNow().VisibilityM, EvacStage,
					DustWall && !DustWall->IsHidden() ? TEXT("yes") : TEXT("NO"));
				Capture(Names[Sub]);
				++Sub;
				bMeasuring = false;
				UGameplayStatics::SetGlobalTimeDilation(this, 10.0f);
			}
		}
		if (Sub >= 5 || AppState != EMJApp::Playing)
		{
			bMeasuring = false;
			UGameplayStatics::SetGlobalTimeDilation(this, 1.0f);
			UMJUserSettings::Get()->Difficulty = StormClockWas;
			if (IConsoleVariable* MaxFps = IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS")))
			{
				if (StormClockMaxFpsWas >= 0.0f) { MaxFps->Set(StormClockMaxFpsWas, ECVF_SetByConsole); }
			}
			if (IConsoleVariable* VSync = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VSync")))
			{
				if (StormClockVSyncWas >= 0) { VSync->Set(StormClockVSyncWas, ECVF_SetByConsole); }
			}
			Next();
		}
		break;
	}
	// Scene "integ335": the gold city plan from above, a baked rock cluster, Elias's sheet (T), the Keys settings in the scroll panel.
	case 660:
		if (AppState == EMJApp::Playing && After(4.0f) && Pawn)
		{
			PC->SetComp(EMJCompState::Closed);
			SetCityPlan(true, -1);
			const FVector Centre = Pawn->GetActorLocation();
			const FVector CamAt = Centre + FVector(-14000.0f, -9000.0f, 16000.0f);
			ACameraActor* ShotCam = GetWorld()->SpawnActor<ACameraActor>(CamAt, (Centre - CamAt).Rotation());
			if (ShotCam) { ShotCam->GetCameraComponent()->SetFieldOfView(80.0f); PC->SetViewTarget(ShotCam); }
			Next();
		}
		break;
	case 661: if (After(3.0f)) { Capture(TEXT("integ335_1_city_plan")); Next(); } break;
	case 662:
		if (After(1.0f))
		{
			// The biggest rock in Rocks_baked.json, seen from 14 m away and 3 m up.
			FVector RockAt = Pawn->GetActorLocation() + FVector(7600.0f, -23000.0f, 0.0f);
			double Biggest = 0.0;
			const TSharedPtr<FJsonObject> Baked = MJ::ReadJsonFile(MJ::DataDir() / TEXT("Rocks_baked.json"));
			const TArray<TSharedPtr<FJsonValue>>* BakedList = nullptr;
			if (Baked.IsValid() && Baked->TryGetArrayField(TEXT("rocks"), BakedList))
			{
				for (const TSharedPtr<FJsonValue>& V : *BakedList)
				{
					const TSharedPtr<FJsonObject> O = V.IsValid() ? V->AsObject() : nullptr;
					FString RockKind;
					if (!O.IsValid() || !O->TryGetStringField(TEXT("k"), RockKind) || RockKind != TEXT("big")) { continue; }
					double Rx = 0, Ry = 0, Rz = 0, Rsx = 1;
					O->TryGetNumberField(TEXT("x"), Rx); O->TryGetNumberField(TEXT("y"), Ry); O->TryGetNumberField(TEXT("z"), Rz); O->TryGetNumberField(TEXT("sx"), Rsx);
					if (Rsx > Biggest) { Biggest = Rsx; RockAt = FVector(Rx, Ry, Rz) * 100.0f; }
				}
			}
			const FVector RockCam = RockAt + FVector(-1400.0f, -600.0f, 300.0f);
			ACameraActor* RockShot = GetWorld()->SpawnActor<ACameraActor>(RockCam, (RockAt - RockCam).Rotation());
			if (RockShot) { RockShot->GetCameraComponent()->SetFieldOfView(70.0f); PC->SetViewTarget(RockShot); }
			UE_LOG(LogMJ, Log, TEXT("AutoRun: integ335 rock shot at %s"), *RockAt.ToString());
			Next();
		}
		break;
	case 663:
		if (After(3.0f))
		{
			Capture(TEXT("integ335_2_rocks"));
			Next();
		}
		break;
	case 664: if (After(1.0f)) { PC->SetViewTarget(Pawn); SetCityPlan(false, -1); if (H) { H->ShowSheetsForCapture(true); } Next(); } break;
	case 665: if (After(1.5f)) { Capture(TEXT("integ335_3_elias_sheet")); Next(); } break;
	case 666: if (After(1.0f)) { if (H) { H->ShowSheetsForCapture(false); H->OpenSettings(EMJSettingsTab::Keys); } Next(); } break;
	case 667: if (After(1.5f)) { Capture(TEXT("integ335_4_settings_keys")); Next(); } break;
	case 668: if (After(1.0f)) { EndAutoRun(); } break;
	// Scene "r3" (brief 3.35, R3): what stands around Elias's nose at the start. The Rodin cabin of section 35 (Cabin),
	// seen from its door side, from above with the nose and the wreck, and inside from its doorway. Captures r3_*.
	case 720:
		if (AppState == EMJApp::Playing && After(3.0f)) { PC->SetComp(EMJCompState::Closed); ForceWeather((int32)EMJWeather::Calm); StormNow = 0.0f; Sub = 0; Next(); }
		break;
	case 721:
	{
		AMJThing* Cabin = Thing(TEXT("Cabin"));
		AMJThing* Capsule = Thing(TEXT("Capsule"));
		if (!Cabin || !Capsule) { UE_LOG(LogMJ, Log, TEXT("AutoRun: r3, cabin %s, capsule %s"), Cabin ? TEXT("yes") : TEXT("NO"), Capsule ? TEXT("yes") : TEXT("NO")); EndAutoRun(); break; }
		const FTransform Kx = Cabin->GetActorTransform();
		auto Put = [&](const FVector& Eye, const FVector& LookAt)
		{
			PC->SetComp(EMJCompState::Closed);
			Pawn->SetActorEnableCollision(false);
			if (UCharacterMovementComponent* Hold = Pawn->GetCharacterMovement()) { Hold->SetMovementMode(MOVE_Flying); Hold->Velocity = FVector::ZeroVector; }
			Pawn->SetActorLocation(Eye - FVector(0.0f, 0.0f, 60.0f));
			PC->SetControlRotation((LookAt - Eye).Rotation());
		};
		if (Sub == 0)
		{
			FVector Eye = Kx.TransformPosition(FVector(1100.0f, 350.0f, 0.0f)); Eye.Z = GroundZ(Eye) + 170.0f;
			Put(Eye, Kx.TransformPosition(FVector(0.0f, 0.0f, 150.0f)));
			if (After(2.0f))
			{
				Capture(TEXT("r3_1_cabin_door_side"));
				UE_LOG(LogMJ, Log, TEXT("AutoRun: r3, cabin at (%.0f, %.0f) m, %.1f m from the nose"), Cabin->GetActorLocation().X / 100.0f, Cabin->GetActorLocation().Y / 100.0f, FVector::Dist2D(Cabin->GetActorLocation(), Capsule->GetActorLocation()) / 100.0f);
				Sub = 1; Clock = 0.0f;
			}
		}
		else if (Sub == 1)
		{
			const FVector Mid = (Cabin->GetActorLocation() + Capsule->GetActorLocation()) * 0.5f;
			Put(Mid + FVector(-2600.0f, -1200.0f, 2400.0f), Mid + FVector(600.0f, 600.0f, 0.0f));
			if (After(2.0f)) { Capture(TEXT("r3_2_from_above_nose_cabin_wreck")); Sub = 2; Clock = 0.0f; }
		}
		else if (Sub == 2)
		{
			Put(Kx.TransformPosition(FVector(230.0f, 0.0f, 210.0f)), Kx.TransformPosition(FVector(-250.0f, 0.0f, 100.0f)));
			if (After(2.0f)) { Capture(TEXT("r3_3_cabin_inside")); Sub = 3; Clock = 0.0f; }
		}
		else if (Sub == 3 && After(0.5f)) { EndAutoRun(); }
		break;
	}	// Scene "r2walk" (brief 3.35, R2): played, not placed. From the normal start inside the nose: open the hatch, walk
	// down the ramp and 9 m out, turn round, walk back up the ramp (opening the hatch again if it shut) and in.
	case 700:
		if (AppState == EMJApp::Playing && After(3.0f)) { PC->SetComp(EMJCompState::Closed); ForceWeather((int32)EMJWeather::Calm); StormNow = 0.0f; Sub = 0; Next(); }
		break;
	case 701:
	{
		AMJThing* Capsule = Thing(TEXT("Capsule"));
		AMJThing* Hatch = Thing(TEXT("Hatch"));
		if (!Capsule || !Hatch) { EndAutoRun(); break; }
		const FTransform Cx = Capsule->GetActorTransform();
		const FVector L = Cx.InverseTransformPosition(Pawn->GetActorLocation());
		static bool bMidShot = false;
		auto WalkTo = [&](const FVector& To)
		{
			PC->SetControlRotation(FRotator(-6.0f, (To - Pawn->GetActorLocation()).Rotation().Yaw, 0.0f));
			Pawn->AddMovementInput((To - Pawn->GetActorLocation()).GetSafeNormal2D(), 1.0f);
		};
		if (Sub == 0)
		{
			if (!After(0.1f)) { bMidShot = false; UE_LOG(LogMJ, Log, TEXT("AutoRun: r2walk, start at local (%.0f, %.0f, %.0f), in capsule %s"), L.X, L.Y, L.Z, InCapsule(Pawn->GetActorLocation()) ? TEXT("yes") : TEXT("NO")); }
			if (After(1.0f) && ReachUse(Hatch, [&]() { return Mission->Facts.bHatchOpen; }, false)) { Sub = 1; Clock = 0.0f; }
		}
		else if (Sub == 1)
		{
			const FVector Out = Cx.TransformPosition(FVector(900.0f, 0.0f, 0.0f));
			WalkTo(Out);
			if (FVector::Dist2D(Pawn->GetActorLocation(), Out) < 150.0f || After(16.0f))
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: r2walk, out: local (%.0f, %.0f, %.0f) after %.1f s, reached %s"), L.X, L.Y, L.Z, Clock, FVector::Dist2D(Pawn->GetActorLocation(), Out) < 150.0f ? TEXT("yes") : TEXT("NO"));
				Sub = 2; Clock = 0.0f;
			}
		}
		else if (Sub == 2)
		{
			WalkTo(Cx.TransformPosition(FVector(-20.0f, 0.0f, 0.0f)));
			if (!bMidShot && L.X < 280.0f && L.X > 200.0f)
			{
				bMidShot = true;
				Capture(TEXT("r2_7_mid_ramp_v2"));
				UE_LOG(LogMJ, Log, TEXT("AutoRun: r2walk, mid ramp: local (%.0f, %.0f, %.0f) (the sill is at z 100)"), L.X, L.Y, L.Z);
			}
			if (IsSealedDoorShut(Hatch) && FVector::Dist2D(Pawn->GetActorLocation(), Hatch->GetActorLocation()) < 260.0f) { Sub = 3; Clock = 0.0f; }
			else if (L.X < 60.0f || After(25.0f))
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: r2walk, back in: local (%.0f, %.0f, %.0f) after %.1f s, in capsule %s"), L.X, L.Y, L.Z, Clock, InCapsule(Pawn->GetActorLocation()) ? TEXT("yes") : TEXT("NO"));
				Sub = 4; Clock = 0.0f;
			}
		}
		else if (Sub == 3)
		{
			if (ReachUse(Hatch, [&]() { return !IsSealedDoorShut(Hatch); }, false)) { UE_LOG(LogMJ, Log, TEXT("AutoRun: r2walk, hatch opened from outside")); Sub = 2; }
		}
		else if (Sub == 4)
		{
			PC->SetControlRotation(FRotator(-10.0f, Capsule->GetActorRotation().Yaw, 0.0f));
			if (After(1.5f)) { Capture(TEXT("r2_8_walked_in_v2")); Sub = 5; Clock = 0.0f; }
		}
		else if (Sub == 5 && After(0.5f)) { EndAutoRun(); }
		break;
	}	// Scene "r2" (brief 3.35, R2): the ejected nose as Elias's home. Outside with the wreck behind, inside (bunk, chair),
	// inside facing the open hatch in a storm (no dust in the cabin). Captures r2_*, logs in capsule / indoors.
	case 680:
		if (AppState == EMJApp::Playing && After(3.0f)) { PC->SetComp(EMJCompState::Closed); ForceWeather((int32)EMJWeather::Calm); StormNow = 0.0f; Sub = 0; Next(); }
		break;
	case 681:
	{
		AMJThing* Capsule = Thing(TEXT("Capsule"));
		if (!Capsule) { EndAutoRun(); break; }
		const FTransform Cx = Capsule->GetActorTransform();
		auto Put = [&](const FVector& Eye, const FVector& LookAt) // the Comp shut, the eye placed
		{
			Pawn->SetActorEnableCollision(false);
			if (UCharacterMovementComponent* Hold = Pawn->GetCharacterMovement()) { Hold->SetMovementMode(MOVE_Flying); Hold->Velocity = FVector::ZeroVector; }
			PC->SetComp(EMJCompState::Closed);
			Pawn->SetActorLocation(Eye - FVector(0.0f, 0.0f, 60.0f));
			PC->SetControlRotation((LookAt - Eye).Rotation());
		};
		auto NoteR2 = [&](const TCHAR* Where)
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: r2, %s: in capsule %s, indoors %s, hatch open %s"), Where, InCapsule(Pawn->GetActorLocation()) ? TEXT("yes") : TEXT("no"), Indoors() ? TEXT("yes") : TEXT("no"), Mission->Facts.bHatchOpen ? TEXT("yes") : TEXT("no"));
		};
		const FVector Mid = Cx.TransformPosition(FVector(0.0f, 0.0f, 300.0f));
		if (Sub == 0)
		{
			// Outside, on the side away from the wreck, so the wreck stands behind the nose.
			const AMJThing* Wreck = Thing(TEXT("Wreck"));
			const FVector Away = Wreck ? (Capsule->GetActorLocation() - Wreck->GetActorLocation()).GetSafeNormal2D() : FVector(0.0f, -1.0f, 0.0f);
			FVector Eye = Capsule->GetActorLocation() + Away * 1500.0f + Capsule->GetActorForwardVector() * 700.0f;
			Eye.Z = GroundZ(Eye) + 170.0f;
			Put(Eye, Mid);
			if (After(2.0f)) { Capture(TEXT("r2_1_outside_wreck_behind_v2")); NoteR2(TEXT("outside")); Sub = 1; Clock = 0.0f; }
		}
		else if (Sub == 1)
		{
			FVector Eye = Cx.TransformPosition(FVector(900.0f, 250.0f, 0.0f)); Eye.Z = GroundZ(Eye) + 170.0f;
			Put(Eye, Cx.TransformPosition(FVector(150.0f, 0.0f, 180.0f)));
			if (After(1.5f)) { Capture(TEXT("r2_2_outside_door_ramp_v2")); Sub = 2; Clock = 0.0f; }
		}
		else if (Sub == 2)
		{
			Put(Cx.TransformPosition(FVector(120.0f, -40.0f, 270.0f)), Cx.TransformPosition(FVector(-120.0f, 30.0f, 140.0f)));
			if (After(2.0f)) { Capture(TEXT("r2_3_inside_bunk_chair_v2")); NoteR2(TEXT("inside, door shut")); Sub = 3; Clock = 0.0f; }
		}
		else if (Sub == 3)
		{
			if (!After(0.2f)) { ForceWeather((int32)EMJWeather::Storm); StormNow = 1.0f; WeatherValues.Wind = 1.0f; }
			if (!Mission->Facts.bHatchOpen) { OpenSealedDoor(Thing(TEXT("Hatch"))); }
			Put(Cx.TransformPosition(FVector(-110.0f, 20.0f, 260.0f)), Cx.TransformPosition(FVector(200.0f, 0.0f, 200.0f)));
			if (After(5.0f)) { Capture(TEXT("r2_4_inside_door_open_storm_v2")); NoteR2(TEXT("inside, door open, storm")); Sub = 4; Clock = 0.0f; }
		}
		else if (Sub == 4)
		{
			// Sitting on the chair, facing the open hatch; then lying on the bunk.
			AMJThing* Chair = Thing(TEXT("CapsuleChair"));
			if (!After(0.2f)) { ForceWeather((int32)EMJWeather::Calm); StormNow = 0.0f; WeatherValues.Wind = 0.0f; }
			if (!IsSeated() && !After(1.0f) && Chair) { UE_LOG(LogMJ, Log, TEXT("AutoRun: r2, chair prompt: %s"), *DescribeUse(Chair).Prompt.ToString()); ToggleSeat(Chair); PC->SetControlRotation(FRotator(-8.0f, (Cx.TransformPosition(FVector(200.0f, 0.0f, 0.0f)) - Pawn->GetActorLocation()).Rotation().Yaw, 0.0f)); }
			if (After(2.0f)) { Capture(TEXT("r2_5_elias_seated_v2")); UE_LOG(LogMJ, Log, TEXT("AutoRun: r2, seated %s, eye z over floor %.0f cm, prompt %s"), IsSeated() ? TEXT("yes") : TEXT("NO"), Pawn->Camera->GetComponentLocation().Z - Capsule->GetActorLocation().Z - 100.0f /* the nose floor is 1 m over its pivot */, Chair ? *DescribeUse(Chair).Prompt.ToString() : TEXT("-")); ToggleSeat(nullptr); UE_LOG(LogMJ, Log, TEXT("AutoRun: r2, up again: seated %s"), IsSeated() ? TEXT("YES") : TEXT("no")); Sub = 5; Clock = 0.0f; }
		}
		else if (Sub == 5)
		{
			AMJThing* Bunk = Thing(TEXT("CapsuleBunk"));
			if (!IsSeated() && !After(1.0f) && Bunk) { ToggleSeat(Bunk); }
			if (After(2.0f)) { Capture(TEXT("r2_6_elias_on_the_bunk_v2")); UE_LOG(LogMJ, Log, TEXT("AutoRun: r2, lying %s"), IsSeated() ? TEXT("yes") : TEXT("NO")); ToggleSeat(nullptr); Sub = 6; Clock = 0.0f; }
		}
		else if (Sub == 6 && After(1.0f)) { EndAutoRun(); }
		break;
	}
	// Scene "r8" (brief 3.35, R8a): one radio. Cab then next station, next track and volume, on foot (pocket),
	// back in the cab, off/on, save/load. Captures scene_r8_*.
	case 740:
		if (AppState == EMJApp::Playing && After(3.0f) && Truck)
		{
			PC->SetComp(EMJCompState::Closed);
			ForceWeather((int32)EMJWeather::Calm);
			StormNow = 0.0f;
			Mission->Facts.bTruckReady = true;
			Truck->SetState(EMJTruckState::Ready);
			StandBy(Truck->GetActorLocation(), 400.0f, 90.0f);
			PC->EnterTruck(Truck);
			Sub = 0;
			Next();
		}
		break;
	case 741:
	{
		UMJAudio* RadioAudio = UMJAudio::Get(this);
		auto NoteR8 = [&](const TCHAR* Where)
		{
			const TCHAR* ModeName = TEXT("other");
			if (PC->Mode() == EMJPlayerMode::Truck) { ModeName = TEXT("truck"); }
			else if (PC->Mode() == EMJPlayerMode::Foot) { ModeName = TEXT("foot"); }
			const bool bRadioLoop = RadioAudio && RadioAudio->IsSounding(TEXT("Radio"));
			const bool bPocketLoop = RadioAudio && RadioAudio->IsSounding(TEXT("Pocket"));
			const float Gain = RadioAudio ? RadioAudio->RadioGain : -1.0f;
			UE_LOG(LogMJ, Log, TEXT("AutoRun: r8 %s: mode %s, station %d, track %d, volume %.2f, muted %s, Radio loop %s, Pocket loop %s, pocket perk %s"),
				Where, ModeName, RadioStation, RadioIndex, Gain, bRadioMuted ? TEXT("yes") : TEXT("no"),
				bRadioLoop ? TEXT("yes") : TEXT("no"), bPocketLoop ? TEXT("yes") : TEXT("no"),
				MJAgency::HasPocketRadio() ? TEXT("yes") : TEXT("no"));
		};
		if (Sub == 0 && After(3.0f))
		{
			NoteR8(TEXT("1 cab"));
			Capture(TEXT("scene_r8_1_cab"));
			RadioNext();
			Sub = 1;
			Clock = 0.0f;
		}
		else if (Sub == 1 && After(2.0f))
		{
			NoteR8(TEXT("2 next station"));
			Capture(TEXT("scene_r8_2_next_station"));
			RadioTrack(1);
			if (RadioAudio) { RadioAudio->RadioGain = 0.4f; }
			Sub = 2;
			Clock = 0.0f;
		}
		else if (Sub == 2 && After(2.0f))
		{
			NoteR8(TEXT("3 track and volume"));
			PC->ExitTruck();
			Sub = 3;
			Clock = 0.0f;
		}
		else if (Sub == 3 && After(3.0f))
		{
			if (MJAgency::HasPocketRadio())
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: r8 4 foot: pocket should play the same station and track"));
			}
			else
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: r8 4 foot: no pocket perk, radio silent on foot"));
			}
			NoteR8(TEXT("4 foot"));
			Capture(TEXT("scene_r8_3_foot"));
			if (Truck)
			{
				Truck->SetState(EMJTruckState::Ready);
				PC->EnterTruck(Truck);
			}
			Sub = 4;
			Clock = 0.0f;
		}
		else if (Sub == 4 && After(2.0f))
		{
			NoteR8(TEXT("5 back in cab"));
			RadioToggle();
			Sub = 5;
			Clock = 0.0f;
		}
		else if (Sub == 5 && After(1.0f))
		{
			NoteR8(TEXT("6 toggle off"));
			RadioToggle();
			Sub = 6;
			Clock = 0.0f;
		}
		else if (Sub == 6 && After(1.0f))
		{
			NoteR8(TEXT("6 toggle on"));
			const bool bWasTest = MJSaves::UsingTestSlots();
			MJSaves::UseTestSlots(true);
			const int32 Slot = 3;
			const int32 WantStation = RadioStation;
			const int32 WantIndex = RadioIndex;
			const bool bWantMuted = bRadioMuted;
			const float WantGain = RadioAudio ? RadioAudio->RadioGain : 0.8f;
			if (WriteSave(Slot, false))
			{
				if (const UMJSave* Save = MJSaves::Load(Slot))
				{
					UE_LOG(LogMJ, Log, TEXT("AutoRun: r8 7 save: station %d, track %d, muted %s, volume %.2f"),
						Save->Facts.RadioStation, Save->Facts.RadioIndex, Save->Facts.bRadioMuted ? TEXT("yes") : TEXT("no"), Save->Facts.RadioGain);
					ApplySave(Save);
					NoteR8(TEXT("7 after load"));
					UE_LOG(LogMJ, Log, TEXT("AutoRun: r8 7 restore want station %d got %d, track %d got %d, muted want %s got %s, volume want %.2f got %.2f"),
						WantStation, RadioStation, WantIndex, RadioIndex,
						bWantMuted ? TEXT("yes") : TEXT("no"), bRadioMuted ? TEXT("yes") : TEXT("no"),
						WantGain, RadioAudio ? RadioAudio->RadioGain : -1.0f);
				}
				else
				{
					UE_LOG(LogMJ, Log, TEXT("AutoRun: r8 save/load not testable here: WriteSave ok, Load returned null"));
				}
				MJSaves::Delete(Slot);
			}
			else
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: r8 save/load not testable here: WriteSave refused (CanSave)"));
			}
			MJSaves::UseTestSlots(bWasTest);
			Sub = 7;
			Clock = 0.0f;
		}
		else if (Sub == 7 && After(0.5f)) { EndAutoRun(); }
		break;
	}
	// Scene "r8b" (brief 3.35, R8b): three lost tapes. New game, Lost Tapes absent, then each cassette in turn.
	case 742:
		if (AppState == EMJApp::Playing && After(3.0f))
		{
			PC->SetComp(EMJCompState::Closed);
			ForceWeather((int32)EMJWeather::Calm);
			StormNow = 0.0f;
			bool bLost = false;
			for (const FMJStation& Station : RadioStations) { if (Station.Name == TEXT("Lost Tapes")) { bLost = true; } }
			if (bLost)
			{
				UE_LOG(LogMJ, Warning, TEXT("AutoRun: r8b stations %d (Lost Tapes already listed)"), RadioStations.Num());
			}
			else
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: r8b stations %d (Lost Tapes absent)"), RadioStations.Num());
			}
			if (!Thing(TEXT("Cassette1")))
			{
				UE_LOG(LogMJ, Warning, TEXT("AutoRun: r8b cassette 1 missing"));
				EndAutoRun();
				break;
			}
			StandBy(ThingAt(TEXT("Cassette1")), 120.0f, 20.0f);
			Sub = 0;
			Next();
		}
		break;
	case 743:
	{
		auto AimTape = [&](const TCHAR* Id)
		{
			AMJThing* T = Thing(Id);
			if (!T || !Pawn->Camera) { return; }
			FVector Origin, Extent;
			T->GetActorBounds(true, Origin, Extent);
			const FVector Look = Extent.IsNearlyZero() ? T->GetActorLocation() + FVector(0.0f, 0.0f, 8.0f) : Origin;
			PC->SetControlRotation((Look - Pawn->Camera->GetComponentLocation()).Rotation());
		};
		auto NoteR8b = [&](const TCHAR* Where)
		{
			int32 Bonus = 0;
			for (const FMJStation& Station : RadioStations) { if (Station.bHidden) { Bonus = Station.Cues.Num(); } }
			const bool bIndex = RadioStations.IsValidIndex(RadioStation);
			const FString StationName = bIndex ? RadioStations[RadioStation].Name : FString(TEXT("-"));
			const FString Title = (bIndex && RadioStations[RadioStation].Titles.IsValidIndex(RadioIndex)) ? RadioStations[RadioStation].Titles[RadioIndex] : FString(TEXT("-"));
			UE_LOG(LogMJ, Log, TEXT("AutoRun: r8b %s: stations %d, current %d %s, track %d %s, bonus tracks %d, mask %d"),
				Where, RadioStations.Num(), RadioStation, *StationName, RadioIndex, *Title, Bonus, (int32)Mission->Facts.CassetteMask);
			for (int32 c = 1; c <= 3; ++c)
			{
				// The taken tape must be gone from the ground (the stand-in crate stayed in sight, R8b).
				if (const AMJThing* Tape = Thing(*FString::Printf(TEXT("Cassette%d"), c))) { UE_LOG(LogMJ, Log, TEXT("AutoRun: r8b %s: Cassette%d hidden %d usable %d mesh %s"), Where, c, Tape->IsHidden() ? 1 : 0, Tape->bUsable ? 1 : 0, Tape->Mesh && Tape->Mesh->GetStaticMesh() ? *Tape->Mesh->GetStaticMesh()->GetName() : TEXT("-")); }
			}
		};
		const TCHAR* Ids[] = { TEXT("Cassette1"), TEXT("Cassette2"), TEXT("Cassette3") };
		const int32 LookSub[] = { 0, 2, 4 };
		const TCHAR* LookShot[] = { TEXT("scene_r8b_1_cassette"), TEXT("scene_r8b_3_cassette2"), TEXT("scene_r8b_4_cassette3") };
		if (Sub == 0 || Sub == 2 || Sub == 4)
		{
			const int32 Which = Sub / 2;
			AimTape(Ids[Which]);
			if (After(2.0f))
			{
				AMJThing* T = Thing(Ids[Which]);
				UE_LOG(LogMJ, Log, TEXT("AutoRun: r8b look %s prompt [%s] focus [%s]"), Ids[Which],
					T ? *DescribeUse(T).Prompt.ToString() : TEXT("missing"), *PC->FocusPrompt.ToString());
				Capture(LookShot[Which]);
				if (T) { Use(T); }
				Sub = LookSub[Which] + 1;
				Clock = 0.0f;
			}
		}
		else if (Sub == 1 && After(2.0f))
		{
			NoteR8b(TEXT("2 found"));
			Capture(TEXT("scene_r8b_2_found"));
			if (Thing(TEXT("Cassette2"))) { StandBy(ThingAt(TEXT("Cassette2")), 120.0f, 40.0f); }
			else { UE_LOG(LogMJ, Warning, TEXT("AutoRun: r8b cassette 2 missing")); }
			Sub = 2;
			Clock = 0.0f;
		}
		else if (Sub == 3 && After(2.0f))
		{
			NoteR8b(TEXT("3 cassette 2 taken"));
			if (Thing(TEXT("Cassette3"))) { StandBy(ThingAt(TEXT("Cassette3")), 120.0f, -30.0f); }
			else { UE_LOG(LogMJ, Warning, TEXT("AutoRun: r8b cassette 3 missing")); }
			Sub = 4;
			Clock = 0.0f;
		}
		else if (Sub == 5 && After(2.0f))
		{
			int32 Bonus = 0;
			for (const FMJStation& Station : RadioStations) { if (Station.bHidden) { Bonus = Station.Cues.Num(); } }
			NoteR8b(TEXT("4 done"));
			const bool bWasTest = MJSaves::UsingTestSlots();
			MJSaves::UseTestSlots(true);
			const int32 Slot = 3;
			int32 SavedMask = -1;
			if (WriteSave(Slot, false))
			{
				if (const UMJSave* Save = MJSaves::Load(Slot)) { SavedMask = (int32)Save->Facts.CassetteMask; }
				MJSaves::Delete(Slot);
			}
			UE_LOG(LogMJ, Log, TEXT("AutoRun: r8b final: bonus tracks %d (present cues, at most 3), mask %d, saved mask %d"),
				Bonus, (int32)Mission->Facts.CassetteMask, SavedMask);
			MJSaves::UseTestSlots(bWasTest);
			EndAutoRun();
		}
		break;
	}
	case 653: if (After(4.0f)) { UE_LOG(LogMJ, Log, TEXT("AutoRun: stormclock: app state %d after the window"), (int32)AppState); EndAutoRun(); } break;
	// Scene "bootkeys": the launch films' keys. Not skippable (a first launch): Esc, B and a click change nothing; skippable
	// (after the first viewing): Esc skips and the callback runs once; a second request while a film is up is ignored.
	case 620:
	case 621:
	case 622:
	case 623:
	case 624:
	{
		auto Open = [&](bool bSkippable) { AutoSub = 0; H->OpenMovie({ TEXT("Prophetie.mp4") }, MJMovie::EUse::Boot, bSkippable, [this](bool bOk) { UE_LOG(LogMJ, Log, TEXT("AutoRun: bootkeys: callback (%s)"), bOk ? TEXT("watched") : TEXT("closed")); }); };
		if (Step == 620 && After(0.5f)) { Open(false); Next(); }
		else if (Step == 621 && MJMovie::State() == MJMovie::EState::Playing && After(2.0f))
		{
			MJMovie::Key(EKeys::Escape, false); MJMovie::Key(EKeys::Gamepad_FaceButton_Right, false); MJMovie::Click(FVector2D(900.0, 500.0), EKeys::LeftMouseButton);
			H->OpenMovie({ TEXT("garfield_ad_v7_1080p_web.mp4") }, MJMovie::EUse::Player, true, nullptr);
			UE_LOG(LogMJ, Log, TEXT("AutoRun: bootkeys: first launch, Esc + B + click ignored, second request ignored: %s"), MJMovie::IsOpen() && MJMovie::Use() == MJMovie::EUse::Boot && MJMovie::Index() == 0 && H->TopId() == FName(TEXT("Movie")) ? TEXT("yes") : TEXT("NO"));
			MJMovie::Close(true); Next();
		}
		else if (Step == 622 && After(1.0f)) { Open(true); Next(); }
		else if (Step == 623 && MJMovie::State() == MJMovie::EState::Playing && After(1.5f)) { MJMovie::Key(EKeys::Escape, false); Next(); }
		else if (Step == 624 && After(1.0f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: bootkeys: skippable, Esc skips and the screen is gone: %s"), !MJMovie::IsOpen() && H->TopId() != FName(TEXT("Movie")) ? TEXT("yes") : TEXT("NO"));
			EndAutoRun();
		}
		break;
	}
	// Scene "endfilm": the credits film from the Credits page (Esc back to it), then a game, a lift-off at once, the
	// report; closing it plays the credits film full screen (brief 0.64), and Esc reaches the main menu. Captures scene_endfilm_*.
	case 610:
	case 611:
	case 612:
	case 613:
	case 614:
	case 615:
	case 616:
	case 617:
	case 618:
	{
		// Picks the item of the top screen whose label is that text key, as Enter would.
		auto Pick = [&](const TCHAR* Key)
		{
			FMJEntry* Top = H->Top();
			const int32 At = Top ? Top->Screen.Items.IndexOfByPredicate([&](const FMJItem& I) { return I.Label.ToString() == MJ::S(Key); }) : INDEX_NONE;
			UE_LOG(LogMJ, Log, TEXT("AutoRun: endfilm: pick %s on %s: %s"), Key, *H->TopId().ToString(), At != INDEX_NONE ? TEXT("found") : TEXT("NOT FOUND"));
			if (At != INDEX_NONE) { Top->Selected = At; H->Activate(); }
		};
		auto Film = [&]() { return MJMovie::State() == MJMovie::EState::Playing; };
		if (Step == 610 && After(0.5f)) { H->OpenCredits(); Next(); }
		else if (Step == 611 && After(1.0f)) { Pick(TEXT("menu.film.credits")); Next(); }
		else if (Step == 612 && Film() && After(6.0f)) { Capture(TEXT("scene_endfilm_1_from_credits")); Next(); }
		else if (Step == 613 && After(0.3f)) { MJMovie::Key(EKeys::Escape, false); Next(); }
		else if (Step == 614 && After(1.0f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: endfilm: Esc back to the Credits page: %s"), !MJMovie::IsOpen() && H->TopId() == FName(TEXT("Credits")) ? TEXT("yes") : TEXT("NO"));
			H->Back();
			NewGame();
			Next();
		}
		else if (Step == 615 && AppState == EMJApp::Playing && After(3.0f)) { Mission->Facts.ShipFuel = MJIds::ShipTank; Mission->Facts.bRefuelled = true; Depart(); Next(); }
		else if (Step == 616 && AppState == EMJApp::Report && After(3.0f)) { Capture(TEXT("scene_endfilm_2a_report_card")); Pick(TEXT("report.close")); Next(); }
		else if (Step == 617 && Film() && After(8.0f) && Sub == 0) { UE_LOG(LogMJ, Log, TEXT("AutoRun: endfilm: the film after the report is full screen (boot): %s"), MJMovie::Use() == MJMovie::EUse::Boot ? TEXT("yes") : TEXT("NO")); Capture(TEXT("scene_endfilm_2_after_report")); Sub = 1; Clock = 0.0f; }
		else if (Step == 617 && Sub == 1 && After(0.3f)) { MJMovie::Key(EKeys::Escape, false); Next(); }
		else if (Step == 618 && AppState == EMJApp::MainMenu && After(3.0f))
		{
			Capture(TEXT("scene_endfilm_3_main_menu"));
			UE_LOG(LogMJ, Log, TEXT("AutoRun: endfilm: Esc on the end film reaches the main menu: yes"));
			EndAutoRun();
		}
		break;
	}
	// Scene "liftoff": the ship fuelled, the player beside it, lift-off at once. Captures scene_liftoff_*.
	case 300:
		if (AppState == EMJApp::Playing && After(3.0f))
		{
			Mission->Facts.bRefuelled = true;
			if (Truck)
			{
				// Parked by the ship, as after the refuelling, so it has to clear the pad.
				const FVector Ship = ThingAt(TEXT("ReturnShip"));
				FVector At = Ship + FVector(-300.0f, -1300.0f, 0.0f);
				At.Z = GroundZ(At) + 130.0f;
				Truck->SetActorLocationAndRotation(At, FRotator(0.0f, 70.0f, 0.0f));
				Truck->SetState(EMJTruckState::Ready);
			}
			StandBy(ThingAt(TEXT("ReturnShip")), 2600.0f, 20.0f);
			Capture(TEXT("scene_liftoff_0_standing"));
			Depart();
			Next();
		}
		break;
	case 301:
	{
		// Seconds into the departure; the engines light at 11.
		static const float Shots[] = { 2.5f, 4.5f, 8.2f, 10.2f, 11.2f, 11.7f, 12.3f, 13.2f, 14.9f, 18.6f, 21.5f };
		const int32 Count = UE_ARRAY_COUNT(Shots);
		if (Sub < Count && After(Shots[Sub])) { Capture(*FString::Printf(TEXT("scene_liftoff_%02d_%.1fs"), Sub + 1, Shots[Sub])); ++Sub; }
		if (Sub == Count) { EndAutoRun(); }
		break;
	}
	// Scene "r4" (brief 3.35, R4b): board, stop to get out, fill, deliver, step out beside a rock.
	// Captures scene_r4_*. Logs "AutoRun: r4".
	case 760:
		if (AppState == EMJApp::Playing && After(3.0f) && Truck)
		{
			PC->SetComp(EMJCompState::Closed);
			ForceWeather((int32)EMJWeather::Calm);
			StormNow = 0.0f;
			Mission->Facts.bTruckReady = true;
			Truck->SetState(EMJTruckState::Ready);
			Next();
		}
		else if (After(12.0f))
		{
			UE_LOG(LogMJ, Warning, TEXT("AutoRun: r4 truck missing"));
			EndAutoRun();
		}
		break;
	case 761:
	{
		auto AimTruckDoor = [&]()
		{
			const FVector At = Truck->GetActorTransform().TransformPosition(FVector(145.0f, -260.0f, 0.0f));
			FVector Stand(At.X, At.Y, GroundZ(At) + 96.0f);
			Pawn->SetActorEnableCollision(false);
			if (UCharacterMovementComponent* Move = Pawn->GetCharacterMovement())
			{
				Move->SetMovementMode(MOVE_Flying);
				Move->Velocity = FVector::ZeroVector;
			}
			Pawn->SetActorLocation(Stand, false);
			const FVector LookAt = Truck->GetActorLocation() + Truck->GetActorForwardVector() * 60.0f + FVector(0.0f, 0.0f, 40.0f);
			PC->SetControlRotation((LookAt - (Stand + FVector(0.0f, 0.0f, 66.0f))).Rotation());
		};
		// Stand within the 340 cm use trace, the way ReachUse does, and stay there (no sweep, collision off).
		auto PlaceLook = [&](AActor* Target) -> bool
		{
			if (!Target || !Pawn) { return false; }
			FVector Origin, Extent;
			Target->GetActorBounds(true, Origin, Extent);
			FVector Centre = Origin;
			const float Sand = GroundZ(Origin);
			if (Extent.Z > 100.0f) { Centre.Z = Sand + 120.0f; }
			const float Top = Origin.Z + Extent.Z;
			if (Top > Sand + 20.0f && (Centre.Z < Sand + 10.0f || Centre.Z > Top - 10.0f)) { Centre.Z = Sand + 0.35f * (Top - Sand); }
			const float Radius = FVector2D(Extent.X, Extent.Y).Size();
			FCollisionQueryParams Query(TEXT("r4look"), true, Pawn);
			for (int32 Try = 0; Try < 12; ++Try)
			{
				const FVector Dir = FRotator(0.0f, Try * 30.0f, 0.0f).Vector();
				FHitResult Hit;
				if (!GetWorld()->LineTraceSingleByChannel(Hit, Centre + Dir * (Radius + 400.0f), Centre - Dir * Radius, ECC_Visibility, Query) || Hit.GetActor() != Target)
				{
					continue;
				}
				FVector Stand = Hit.ImpactPoint + Dir * 150.0f;
				FHitResult Floor;
				if (!GetWorld()->LineTraceSingleByChannel(Floor, Stand + FVector(0.0f, 0.0f, 200.0f), Stand - FVector(0.0f, 0.0f, 2000.0f), ECC_WorldStatic, Query))
				{
					continue;
				}
				Stand.Z = Floor.ImpactPoint.Z + 96.0f;
				Pawn->SetActorEnableCollision(false);
				if (UCharacterMovementComponent* Move = Pawn->GetCharacterMovement())
				{
					Move->SetMovementMode(MOVE_Flying);
					Move->Velocity = FVector::ZeroVector;
				}
				Pawn->SetActorLocation(Stand, false);
				const FVector Eye = Pawn->Camera ? Pawn->Camera->GetComponentLocation() : Stand + FVector(0.0f, 0.0f, 66.0f);
				PC->SetControlRotation((Hit.ImpactPoint - Eye).Rotation());
				return true;
			}
			UE_LOG(LogMJ, Warning, TEXT("AutoRun: r4 could not stand within reach of %s"), *Target->GetName());
			return false;
		};
		if (Sub == 0)
		{
			AimTruckDoor();
			if (After(2.0f))
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: r4 1 board: describe [%s] focus [%s] available %s"),
					*DescribeUse(Truck).Prompt.ToString(), *PC->FocusPrompt.ToString(), PC->bFocusAvailable ? TEXT("yes") : TEXT("no"));
				Capture(TEXT("scene_r4_1_board_prompt"));
				Use(Truck);
				UE_LOG(LogMJ, Log, TEXT("AutoRun: r4 1 mode %s"), PC->Mode() == EMJPlayerMode::Truck ? TEXT("truck") : TEXT("NOT truck"));
				PC->AutoThrottle = 1.0f;
				PC->AutoSteer = 0.0f;
				PC->AutoBrake = false;
				Sub = 1;
				Clock = 0.0f;
			}
		}
		else if (Sub == 1)
		{
			PC->AutoThrottle = 1.0f;
			PC->AutoSteer = 0.0f;
			PC->AutoBrake = false;
			if (After(3.0f))
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: r4 2 rolling: %.1f km/h, focus [%s] available %s"),
					FMath::Abs(Truck->SpeedMs()) * 3.6f, *PC->FocusPrompt.ToString(), PC->bFocusAvailable ? TEXT("yes") : TEXT("no"));
				Capture(TEXT("scene_r4_2_rolling"));
				Sub = 2;
				Clock = 0.0f;
			}
		}
		else if (Sub == 2)
		{
			PC->AutoThrottle = 0.0f;
			PC->AutoBrake = true;
			if (Truck->IsStopped() || After(8.0f))
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: r4 3 stopped: %.1f km/h, focus [%s] available %s"),
					FMath::Abs(Truck->SpeedMs()) * 3.6f, *PC->FocusPrompt.ToString(), PC->bFocusAvailable ? TEXT("yes") : TEXT("no"));
				Capture(TEXT("scene_r4_3_stopped_exit_prompt"));
				PC->AutoBrake = false;
				AMJThing* Plant = Thing(TEXT("Refinery1"));
				if (Plant)
				{
					if (Mission->Facts.RefineryFuel[0] < 1.0f)
					{
						UE_LOG(LogMJ, Log, TEXT("AutoRun: r4 refinery 1 was empty (%.0f); staging 40 so the hose can run"), Mission->Facts.RefineryFuel[0]);
						Mission->Facts.RefineryFuel[0] = 40.0f;
					}
					UE_LOG(LogMJ, Log, TEXT("AutoRun: r4 no ice staged: filling does not ask for ice (ice on board would unload)"));
					ParkTruck(Plant->GetActorLocation() - Plant->GetActorForwardVector() * 300.0f, 1200.0f, 90.0f);
					UE_LOG(LogMJ, Log, TEXT("AutoRun: r4 truck to refinery %.0f cm"), FVector::Dist2D(Truck->GetActorLocation(), Plant->GetActorLocation()));
					PlaceLook(Plant);
				}
				Sub = 3;
				Clock = 0.0f;
			}
		}
		else if (Sub == 3)
		{
			AMJThing* Plant = Thing(TEXT("Refinery1"));
			if (Plant) { PlaceLook(Plant); }
			if (After(2.0f))
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: r4 4 refinery: describe [%s] focus [%s] available %s"),
					Plant ? *DescribeUse(Plant).Prompt.ToString() : TEXT("missing"), *PC->FocusPrompt.ToString(), PC->bFocusAvailable ? TEXT("yes") : TEXT("no"));
				Capture(TEXT("scene_r4_4_refinery_prompt"));
				if (Plant) { Use(Plant); }
				UE_LOG(LogMJ, Log, TEXT("AutoRun: r4 4 fuel state %d"), (int32)FuelState);
				Sub = 4;
				Clock = 0.0f;
			}
		}
		else if (Sub == 4 && After(3.0f))
		{
			const int32 Pct = MJIds::TrailerTank > 0.0f ? FMath::RoundToInt(F.TrailerFuel / MJIds::TrailerTank * 100.0f) : 0;
			UE_LOG(LogMJ, Log, TEXT("AutoRun: r4 5 TrailerFuel %.1f of %.0f (%d%%), state %d"), F.TrailerFuel, MJIds::TrailerTank, Pct, (int32)FuelState);
			Capture(TEXT("scene_r4_5_filling"));
			ParkTruck(ShipPort(), 900.0f, -100.0f);
			UE_LOG(LogMJ, Log, TEXT("AutoRun: r4 truck to ship port %.0f cm"), FVector::Dist2D(Truck->GetActorLocation(), ShipPort()));
			PlaceLook(Thing(TEXT("ReturnShip")));
			Sub = 5;
			Clock = 0.0f;
		}
		else if (Sub == 5)
		{
			AMJThing* Ship = Thing(TEXT("ReturnShip"));
			if (Ship) { PlaceLook(Ship); }
			if (After(2.0f))
			{
				UE_LOG(LogMJ, Log, TEXT("AutoRun: r4 6 ship prompt: describe [%s] focus [%s] available %s"),
					Ship ? *DescribeUse(Ship).Prompt.ToString() : TEXT("missing"), *PC->FocusPrompt.ToString(), PC->bFocusAvailable ? TEXT("yes") : TEXT("no"));
				if (Ship) { Use(Ship); }
				UE_LOG(LogMJ, Log, TEXT("AutoRun: r4 6 fuel state %d"), (int32)FuelState);
				Sub = 6;
				Clock = 0.0f;
			}
		}
		else if (Sub == 6 && After(3.0f))
		{
			const int32 Pct = MJIds::ShipTank > 0.0f ? FMath::RoundToInt(F.ShipFuel / MJIds::ShipTank * 100.0f) : 0;
			UE_LOG(LogMJ, Log, TEXT("AutoRun: r4 6 ShipFuel %.1f of %.0f (%d%%), trailer %.1f, state %d"), F.ShipFuel, MJIds::ShipTank, Pct, F.TrailerFuel, (int32)FuelState);
			Capture(TEXT("scene_r4_6_pumping"));
			Sub = 7;
			Clock = 0.0f;
		}
		else if (Sub == 7)
		{
			const TArray<FVector>& Rocks = Obstacles();
			const int32 RockN = FMath::Min(RockCount(), Rocks.Num());
			int32 Pick = INDEX_NONE;
			for (int32 i = 0; i < RockN; ++i)
			{
				if (Pick == INDEX_NONE || Rocks[i].Z > Rocks[Pick].Z) { Pick = i; }
			}
			FVector Block = FVector::ZeroVector;
			float BlockR = 0.0f;
			const TCHAR* BlockName = TEXT("none");
			if (Pick != INDEX_NONE && Rocks[Pick].Z > 40.0f)
			{
				Block = FVector(Rocks[Pick].X, Rocks[Pick].Y, 0.0f);
				BlockR = Rocks[Pick].Z;
				BlockName = TEXT("rock");
			}
			else if (AMJThing* Wall = Thing(TEXT("Rocket1")) ? Thing(TEXT("Rocket1")) : Thing(TEXT("Refinery1")))
			{
				Block = Wall->GetActorLocation();
				FVector Origin, Extent;
				Wall->GetActorBounds(true, Origin, Extent);
				BlockR = FVector2D(Extent.X, Extent.Y).Size();
				Block = Origin;
				BlockName = Wall->Id == TEXT("Rocket1") ? TEXT("rocket") : TEXT("refinery");
			}
			if (PC->Mode() == EMJPlayerMode::Truck) { PC->ExitTruck(); }
			const float StandOff = BlockR + 200.0f;
			FVector Centre = Block + FVector(-StandOff, 0.0f, 0.0f);
			Centre.Z = GroundZ(Centre) + 130.0f;
			Truck->SetActorLocationAndRotation(Centre, FRotator(0.0f, 90.0f, 0.0f));
			Truck->SnapToGround();
			Truck->SetState(EMJTruckState::Ready);
			const FVector Raw = Truck->ExitLocation();
			PC->EnterTruck(Truck);
			PC->ExitTruck();
			const FVector Now = Pawn->GetActorLocation();
			const float Sand = GroundZ(Now);
			const float Feet = Now.Z - 88.0f;
			FCollisionQueryParams Params(TEXT("r4exit"), false, Pawn);
			Params.AddIgnoredActor(Truck);
			const bool bBlocked = GetWorld()->OverlapBlockingTestByChannel(Now, FQuat::Identity, ECC_WorldStatic, FCollisionShape::MakeCapsule(34.0f, 86.0f), Params);
			const float DistRock = FVector::Dist2D(Now, Block);
			UE_LOG(LogMJ, Log, TEXT("AutoRun: r4 7 exit beside %s r %.0f: at (%.0f, %.0f, %.0f), sand %.0f, feet %.0f, under %s, in the air %s, capsule blocked %s, dist to block %.0f, moved from door query %.0f cm"),
				BlockName, BlockR, Now.X, Now.Y, Now.Z, Sand, Feet,
				Feet < Sand - 15.0f ? TEXT("YES") : TEXT("no"),
				Feet > Sand + 220.0f ? TEXT("YES") : TEXT("no"),
				bBlocked ? TEXT("YES") : TEXT("no"),
				DistRock, FVector::Dist2D(Now, Raw));
			PC->AutoThrottle = 0.0f;
			PC->AutoBrake = false;
			Sub = 8;
			Clock = 0.0f;
		}
		else if (Sub == 8 && After(0.5f))
		{
			EndAutoRun();
		}
		break;
	}
	// Scene "r9" (brief 3.35, R9): gear 2/4, Elias driving, an Autosave toast above the truck block,
	// the Comp fuel page, then the objective list on foot. Captures scene_r9_*. Logs "AutoRun: r9".
	case 780:
		if (AppState == EMJApp::Playing && After(3.0f) && Truck)
		{
			PC->SetComp(EMJCompState::Closed);
			Mission->Facts.GearMask = 0x3; // tool kit and reserves; power cell and drill control still missing
			Mission->Facts.bTruckReady = true;
			Truck->SetState(EMJTruckState::Ready);
			PC->EnterTruck(Truck);
			H->Toast(MJ::T(TEXT("toast.autosaved")));
			LogR9(TEXT("1 cab, toast up"));
			Next();
		}
		else if (After(12.0f))
		{
			UE_LOG(LogMJ, Warning, TEXT("AutoRun: r9 truck missing"));
			EndAutoRun();
		}
		break;
	case 781:
		if (After(0.5f))
		{
			LogR9(TEXT("1 capture truck toast"));
			Capture(TEXT("scene_r9_1_truck_toast"));
			Next();
		}
		break;
	case 782:
		// The Autosave note lasts 2.6 s from the cab shot. Let it finish so it does not sit on the Comp.
		if (After(2.3f))
		{
			int32 FuelPage = 0;
			const TArray<FMJDevice> R9Devices = Devices();
			for (int32 R9Index = 0; R9Index < R9Devices.Num(); ++R9Index)
			{
				if (R9Devices[R9Index].Kind == EMJDevice::Fuel) { FuelPage = R9Index; break; }
			}
			PC->CompDevice = FuelPage;
			PC->SetComp(EMJCompState::Open);
			LogR9(TEXT("2 comp fuel page"));
			Next();
		}
		break;
	case 783:
		if (After(0.3f))
		{
			LogR9(TEXT("2 capture comp"));
			Capture(TEXT("scene_r9_2_comp"));
			Next();
		}
		break;
	case 784:
		if (After(0.3f))
		{
			PC->SetComp(EMJCompState::Closed);
			if (PC->Mode() == EMJPlayerMode::Truck) { PC->ExitTruck(); }
			LogR9(TEXT("3 on foot"));
			Next();
		}
		break;
	case 785:
		if (After(0.3f))
		{
			LogR9(TEXT("3 capture objectives"));
			Capture(TEXT("scene_r9_3_objectives"));
			Next();
		}
		break;
	case 786:
		if (After(0.5f))
		{
			EndAutoRun();
		}
		break;
	// Scene "r10" (brief 3.35, R10): closed helmet, a walk then a run, the visor lock, a supply drop,
	// then the hose comes off because the truck rolled away. Logs "AutoRun: r10". Capture scene_r10_1_hoseoff.
	case 800:
		if (AppState == EMJApp::Playing && After(3.0f) && Truck)
		{
			PC->SetComp(EMJCompState::Closed);
			ForceWeather((int32)EMJWeather::Calm);
			StormNow = 0.0f;
			Mission->Facts.Suit = 80.0f;
			PC->VisorTickCue = NAME_None;
			R10HeardTick = NAME_None;
			if (PC->Mode() == EMJPlayerMode::Truck) { PC->ExitTruck(); }
			const AMJThing* R10Pod = Thing(TEXT("Capsule"));
			FVector R10Stand = R10Pod ? R10Pod->GetActorLocation() + R10Pod->GetActorForwardVector() * 900.0f : Pawn->GetActorLocation();
			R10Stand.Z = GroundZ(R10Stand) + 92.0f;
			Pawn->SetActorLocation(R10Stand);
			Pawn->SetActorRotation(FRotator(0.0f, 100.0f, 0.0f));
			PC->SetControlRotation(FRotator(0.0f, 100.0f, 0.0f));
			if (UCharacterMovementComponent* R10Move = Pawn->GetCharacterMovement())
			{
				R10Move->SetMovementMode(MOVE_Walking);
				R10Move->Velocity = FVector::ZeroVector;
			}
			Pawn->bSprinting = false;
			UE_LOG(LogMJ, Log, TEXT("AutoRun: r10 outside, mask %.2f, indoors %s"), PC->MaskDown(), Indoors() ? TEXT("yes") : TEXT("no"));
			Next();
		}
		else if (After(12.0f))
		{
			UE_LOG(LogMJ, Warning, TEXT("AutoRun: r10 did not reach play"));
			EndAutoRun();
		}
		break;
	case 801:
		PC->SetControlRotation(FRotator(0.0f, 100.0f, 0.0f));
		Pawn->bSprinting = false;
		Pawn->AddMovementInput(FRotator(0.0f, 100.0f, 0.0f).Vector(), 1.0f);
		if (After(6.0f))
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: r10 walk done, effort %.2f, mask %.2f"), BreathEffort, PC->MaskDown());
			Next();
		}
		break;
	case 802:
		PC->SetControlRotation(FRotator(0.0f, 100.0f, 0.0f));
		Pawn->bSprinting = true;
		Pawn->AddMovementInput(FRotator(0.0f, 100.0f, 0.0f).Vector(), 1.0f);
		if (After(4.0f))
		{
			Pawn->bSprinting = false;
			UE_LOG(LogMJ, Log, TEXT("AutoRun: r10 run done, effort %.2f"), BreathEffort);
			Next();
		}
		break;
	case 803:
		if (Sub == 0)
		{
			Pawn->bSprinting = false;
			const bool bR10Drop = BeginRescueDrop();
			UE_LOG(LogMJ, Log, TEXT("AutoRun: r10 drop start %s"), bR10Drop ? TEXT("yes") : TEXT("no"));
			if (!bR10Drop) { EndAutoRun(); break; }
			Sub = 1;
			Clock = 0.0f;
		}
		else if (bRescueHit || RescuePhase == EMJRescue::Landed)
		{
			UE_LOG(LogMJ, Log, TEXT("AutoRun: r10 drop: fall %s, inflate %s, bounces %d, impact %s"),
				bDropFallPlayed ? TEXT("A_Drop_Fall") : TEXT("missing"),
				bDropInflatePlayed ? TEXT("A_Drop_Inflate") : TEXT("missing"),
				RescueBongs,
				bRescueHit ? TEXT("A_Drop_Impact") : TEXT("missing"));
			Next();
		}
		else if (After(12.0f))
		{
			UE_LOG(LogMJ, Warning, TEXT("AutoRun: r10 drop did not land (phase %d)"), (int32)RescuePhase);
			Next();
		}
		break;
	case 804:
	{
		AMJThing* R10Plant = Thing(TEXT("Refinery1"));
		if (!R10Plant || !Truck)
		{
			UE_LOG(LogMJ, Warning, TEXT("AutoRun: r10 refinery or truck missing"));
			EndAutoRun();
			break;
		}
		Mission->Facts.RefineryFuel[R10Plant->Index] = 40.0f;
		Mission->Facts.TrailerFuel = 10.0f;
		Mission->Facts.TruckIce = 0.0f;
		FuelRefinery = R10Plant->Index;
		ParkTruck(R10Plant->GetActorLocation(), 800.0f, 0.0f);
		Truck->SetState(EMJTruckState::Ready);
		Queue.Reset();
		SetComm(EMJComm::Silent);
		SetFuel(EMJFuel::Filling);
		UE_LOG(LogMJ, Log, TEXT("AutoRun: r10 filling, truck to refinery %.0f cm"), FVector::Dist2D(Truck->GetActorLocation(), R10Plant->GetActorLocation()));
		Next();
		break;
	}
	case 805:
		if (After(0.5f))
		{
			AMJThing* R10Plant = Thing(TEXT("Refinery1"));
			if (!R10Plant || !Truck)
			{
				UE_LOG(LogMJ, Warning, TEXT("AutoRun: r10 refinery or truck missing"));
				EndAutoRun();
				break;
			}
			FVector R10Away = Truck->GetActorLocation() - R10Plant->GetActorLocation();
			R10Away.Z = 0.0f;
			if (R10Away.SizeSquared() < 100.0f) { R10Away = FVector(1.0f, 0.0f, 0.0f); }
			R10Away = R10Away.GetSafeNormal();
			FVector R10Far = R10Plant->GetActorLocation() + R10Away * 4000.0f;
			R10Far.Z = GroundZ(R10Far) + 130.0f;
			Truck->SetActorLocationAndRotation(R10Far, Truck->GetActorRotation());
			Truck->SnapToGround();
			UE_LOG(LogMJ, Log, TEXT("AutoRun: r10 truck moved to %.0f cm from the refinery"), FVector::Dist2D(Truck->GetActorLocation(), R10Plant->GetActorLocation()));
			Next();
		}
		break;
	case 806:
		if (Sub == 0 && FuelState == EMJFuel::Idle)
		{
			const FString R10Tank = FString::FromInt(FMath::RoundToInt(Mission->Facts.TrailerFuel));
			const FString R10PlantNo = FString::FromInt(FuelRefinery + 1);
			const FString R10Hose = MJ::TF(TEXT("comp.fuel.hoseoff"), { R10Tank, R10PlantNo }).ToString();
			bool bR10Queued = Line.Text.ToString() == R10Hose;
			if (!bR10Queued)
			{
				for (const FMJLine& R10Pending : Queue)
				{
					if (R10Pending.Text.ToString() == R10Hose) { bR10Queued = true; }
				}
			}
			UE_LOG(LogMJ, Log, TEXT("AutoRun: r10 Garf: %s | [%s]"), bR10Queued ? TEXT("comp.fuel.hoseoff") : TEXT("NOT hoseoff"), *Line.Text.ToString());
			const FVector R10Eye = Pawn->GetActorLocation() + FVector(0.0f, 0.0f, 66.0f);
			PC->SetControlRotation((Truck->GetActorLocation() - R10Eye).Rotation());
			Sub = 1;
			Clock = 0.0f;
		}
		else if (Sub == 0 && After(3.0f))
		{
			UE_LOG(LogMJ, Warning, TEXT("AutoRun: r10 hose still in state %d"), (int32)FuelState);
			Sub = 1;
			Clock = 0.0f;
		}
		else if (Sub == 1 && After(0.3f))
		{
			Capture(TEXT("scene_r10_1_hoseoff"));
			Pawn->bSprinting = false;
			EndAutoRun();
		}
		break;
	// Scene "truckshots": the parked GarfTruck seen from outside, front, side, door close-up and three-quarter. Captures scene_truck_*.
	case 820:
	{
		static TWeakObjectPtr<ACameraActor> TruckEye;
		static const float Aheads[] = { 7.0f, 0.0f, 0.0f, 5.0f };      // metres along the truck's forward axis
		static const float Sides[] = { 0.0f, 6.0f, 3.2f, 5.0f };       // metres to its right
		static const float Ups[] = { 1.7f, 1.7f, 1.6f, 2.2f };
		static const TCHAR* Names[] = { TEXT("front"), TEXT("side"), TEXT("door"), TEXT("threequarter") };
		const int32 Count = UE_ARRAY_COUNT(Names);
		if (PC->CompState() != EMJCompState::Closed) { PC->SetComp(EMJCompState::Closed); } // the Garf tablet opens at the start
		if (Sub < Count && Truck)
		{
			if (!TruckEye.IsValid()) { TruckEye = GetWorld()->SpawnActor<ACameraActor>(); TruckEye->GetCameraComponent()->bConstrainAspectRatio = false; TruckEye->GetCameraComponent()->SetFieldOfView(60.0f); }
			const FVector C = Truck->GetActorLocation();
			FVector At = C + Truck->GetActorForwardVector() * Aheads[Sub] * 100.0f + Truck->GetActorRightVector() * Sides[Sub] * 100.0f;
			At.Z = GroundZ(At) + Ups[Sub] * 100.0f;
			const FVector Aim = (Sub == 2 ? C + Truck->GetActorForwardVector() * 100.0f : C) + FVector(0.0f, 0.0f, 120.0f);
			TruckEye->SetActorLocation(At);
			TruckEye->SetActorRotation((Aim - At).Rotation());
			PC->SetViewTarget(TruckEye.Get());
		}
		if (Sub < Count && After(4.0f + 1.5f * Sub))
		{
			Capture(*FString::Printf(TEXT("scene_truck_%d_%s"), Sub + 1, Names[Sub]));
			++Sub;
		}
		if (Sub == Count && After(4.0f + 1.5f * Count)) { PC->SetViewTarget(Pawn); EndAutoRun(); }
		break;
	}
	default:
		break;
	}
}

// ---------------------------------------------------------------------------------------------
// Automated tests. They use the test save slots only.

#if WITH_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMJListenTest, "MegaJam2026.Listen", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FMJListenTest::RunTest(const FString& Parameters)
{
	// The mix table of Docs/BANDE-SON.md, section 1: what each listening state must do.
	auto Mix = [](EMJListen State, EMJBus Bus) { return UMJAudio::MixFor(State, Bus); };
	TestTrue(TEXT("menus are a plain mix"), Mix(EMJListen::Free, EMJBus::Sfx).LowPassHz >= 19500.0f && Mix(EMJListen::Free, EMJBus::Music).Gain == 1.0f);
	TestTrue(TEXT("helmet muffles the outside"), Mix(EMJListen::Helmet, EMJBus::Ambience).LowPassHz < 4000.0f && Mix(EMJListen::Helmet, EMJBus::Sfx).LowPassHz < 4000.0f);
	TestTrue(TEXT("helmet keeps the interface and the breath clear"), Mix(EMJListen::Helmet, EMJBus::Ui).LowPassHz >= 19500.0f && Mix(EMJListen::Helmet, EMJBus::Breath).LowPassHz >= 19500.0f);
	TestTrue(TEXT("third person: the music is faint and thin"), Mix(EMJListen::ThirdPerson, EMJBus::Music).Gain < 0.5f && Mix(EMJListen::ThirdPerson, EMJBus::Music).LowPassHz < 4000.0f);
	TestTrue(TEXT("cab: the radio is fuller than in the helmet"), Mix(EMJListen::Cab, EMJBus::Radio).Gain > Mix(EMJListen::Helmet, EMJBus::Radio).Gain);
	TestTrue(TEXT("visor open: the outside is almost clear"), Mix(EMJListen::CabVisorOpen, EMJBus::Sfx).LowPassHz > Mix(EMJListen::Cab, EMJBus::Sfx).LowPassHz * 3.0f);
	TestTrue(TEXT("the lift-off goes through the helmet"), Mix(EMJListen::Helmet, EMJBus::Moment).LowPassHz >= 19500.0f && UMJAudio::BusOfCue(TEXT("A_Launch")) == EMJBus::Moment);
	TestTrue(TEXT("a voice pulls the music down, not itself"), UMJAudio::DuckFor(EMJBus::Music) < 0.5f && UMJAudio::DuckFor(EMJBus::Voice) == 1.0f);
	TestTrue(TEXT("cues find their bus"), UMJAudio::BusOfCue(TEXT("A_UI_Click")) == EMJBus::Ui && UMJAudio::BusOfCue(TEXT("A_Music_Menu")) == EMJBus::Music && UMJAudio::BusOfCue(TEXT("A_Amb_Mars")) == EMJBus::Ambience
		&& UMJAudio::BusOfCue(TEXT("A_Radio_In")) == EMJBus::Voice && UMJAudio::BusOfCue(TEXT("A_Step_1")) == EMJBus::Sfx && UMJAudio::BusOfCue(TEXT("A_Breath_Loop")) == EMJBus::Breath);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMJTextsTest, "MegaJam2026.Texts", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FMJTextsTest::RunTest(const FString& Parameters)
{
	MJ::LoadTexts();
	const TArray<FString> English = MJ::TextKeys(TEXT("en"));
	const TArray<FString> French = MJ::TextKeys(TEXT("fr"));
	TestTrue(TEXT("English texts loaded"), English.Num() > 100);
	for (const FString& Key : English)
	{
		if (!French.Contains(Key)) { AddError(FString::Printf(TEXT("Missing in French: %s"), *Key)); }
	}
	for (const FString& Key : French)
	{
		if (!English.Contains(Key)) { AddError(FString::Printf(TEXT("Missing in English: %s"), *Key)); }
	}
	// Every key the code names as a literal, MJ::S / T / TF(TEXT("...")), is in both languages. A missing key never
	// crashes (MJ::S falls back to English, then shows the key itself), but it would show a raw key on screen.
	TArray<FString> Sources;
	IFileManager::Get().FindFiles(Sources, *(FPaths::GameSourceDir() / TEXT("MegaJam2026") / TEXT("*.cpp")), true, false);
	int32 Named = 0;
	for (const FString& Name : Sources)
	{
		FString Code;
		if (!FFileHelper::LoadFileToString(Code, *(FPaths::GameSourceDir() / TEXT("MegaJam2026") / Name))) { continue; }
		for (const TCHAR* Call : { TEXT("MJ::S(TEXT(\""), TEXT("MJ::T(TEXT(\""), TEXT("MJ::TF(TEXT(\"") })
		{
			const int32 CallLen = FCString::Strlen(Call);
			for (int32 At = Code.Find(Call); At != INDEX_NONE; At = Code.Find(Call, ESearchCase::CaseSensitive, ESearchDir::FromStart, At + CallLen))
			{
				const int32 Start = At + CallLen;
				const int32 End = Code.Find(TEXT("\""), ESearchCase::CaseSensitive, ESearchDir::FromStart, Start);
				if (End == INDEX_NONE) { break; }
				const FString Key = Code.Mid(Start, End - Start);
				if (Key.IsEmpty() || Key.EndsWith(TEXT("."))) { continue; } // a prefix the code completes ("action." + Id)
				++Named;
				if (!English.Contains(Key)) { AddError(FString::Printf(TEXT("%s names a key missing in English: %s"), *Name, *Key)); }
				if (!French.Contains(Key)) { AddError(FString::Printf(TEXT("%s names a key missing in French: %s"), *Name, *Key)); }
			}
		}
	}
	if (Sources.Num() > 0) { TestTrue(TEXT("Keys named in the code were found"), Named > 100); }
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMJInputTest, "MegaJam2026.Input", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FMJInputTest::RunTest(const FString& Parameters)
{
	MJ::LoadTexts();
	MJ::LoadInput();
	TestTrue(TEXT("Actions loaded from Input.json"), MJ::Actions().Num() >= 10);
	for (const MJ::FAction& Action : MJ::Actions())
	{
		TestTrue(*FString::Printf(TEXT("%s has a keyboard key"), *Action.Id), Action.Keyboard.Num() > 0 && Action.Keyboard[0].IsValid());
		TestTrue(*FString::Printf(TEXT("%s has a label"), *Action.Id), MJ::TextKeys(TEXT("en")).Contains(TEXT("action.") + Action.Id));
	}
	TestTrue(TEXT("Look axis defined"), MJ::Axis(TEXT("LookX")).IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMJMissionTest, "MegaJam2026.Mission", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FMJMissionTest::RunTest(const FString& Parameters)
{
	UMJMission* Mission = NewObject<UMJMission>();
	Mission->Begin();
	TestEqual(TEXT("Starts on objective 1"), Mission->Objective(), EMJObjective::LinkComp);
	Mission->Facts.bCompLinked = true; Mission->Advance();
	TestEqual(TEXT("Objective 2"), Mission->Objective(), EMJObjective::ExitSite);
	Mission->Facts.Mode = 0; // Exploration: guided through the drills and the hub (24f, point 23)
	Mission->Facts.bExited = true; Mission->Advance();
	TestEqual(TEXT("No gear hunt, no truck repair: Exploration goes to the drills"), Mission->Objective(), EMJObjective::Drills);
	Mission->Facts.DrillMask = 0x3; Mission->Advance();
	TestEqual(TEXT("Objective 6"), Mission->Objective(), EMJObjective::Hub);
	for (const int32 Build : { MJIds::Greenhouse, MJIds::SolarA, MJIds::Quarters }) { Mission->Facts.Builds[Build].State = EMJBuildState::Built; }
	TestEqual(TEXT("Three hub modules counted"), Mission->Facts.HubCount(), 3);
	Mission->Advance();
	TestEqual(TEXT("Objective 7"), Mission->Objective(), EMJObjective::Depart);
	TestEqual(TEXT("Shown as objective 5 in Exploration"), UMJMission::Shown(EMJObjective::Depart, 0), 5);
	TestFalse(TEXT("No going back"), UMJMission::CanTransition(EMJObjective::Depart, EMJObjective::Gear));
	Mission->Facts.bDeparted = true; Mission->Advance();
	TestEqual(TEXT("Objective 8"), Mission->Objective(), EMJObjective::Report);

	// Survie and Extreme (24f): once outside, the only objective is to fill the ship and leave.
	UMJMission* Straight = NewObject<UMJMission>();
	Straight->Begin();
	Straight->Facts.Mode = 2;
	Straight->Facts.bCompLinked = true; Straight->Advance();
	Straight->Facts.bExited = true; Straight->Advance();
	TestEqual(TEXT("Extreme: straight to the fuel"), Straight->Objective(), EMJObjective::Depart);
	TestEqual(TEXT("Shown as objective 3"), UMJMission::Shown(EMJObjective::Depart, 2), 3);

	// Leaving early is allowed: the report follows from any objective.
	UMJMission* Early = NewObject<UMJMission>();
	Early->Begin();
	Early->Facts.bCompLinked = true; Early->Facts.bExited = true; Early->Facts.bRefuelled = true; Early->Facts.bDeparted = true;
	Early->Advance();
	TestEqual(TEXT("Early departure reaches the report"), Early->Objective(), EMJObjective::Report);
	return true;
}

/** The film screen's transitions: Esc, click and B on a first launch, after the first viewing, and in the player; a missing film is passed. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMJMovieTest, "MegaJam2026.Movie", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FMJMovieTest::RunTest(const FString& Parameters)
{
	MJMovie::Close(false);
	// A film that is not there is passed at once, and the list still ends with OnDone(true).
	int32 Called = 0; bool bDone = false;
	MJMovie::Open(nullptr, { TEXT("not_there.mp4") }, MJMovie::EUse::Boot, false, [&](bool bCompleted) { ++Called; bDone = bCompleted; });
	TestFalse(TEXT("A missing film does not stay open"), MJMovie::IsOpen());
	TestEqual(TEXT("A missing film ends the list once"), Called, 1);
	TestTrue(TEXT("A missing film counts as seen to the end"), bDone);

	const FString Real = TEXT("Prophetie.mp4");
	auto OpenReal = [&](MJMovie::EUse Use, bool bSkippable, int32& Count, bool& bCompleted)
	{
		Count = 0; bCompleted = true;
		MJMovie::Open(nullptr, { Real }, Use, bSkippable, [&](bool bOk) { ++Count; bCompleted = bOk; });
		return MJMovie::IsOpen();
	};
	int32 N = 0; bool bOk = true;
	if (!OpenReal(MJMovie::EUse::Boot, false, N, bOk))
	{
		AddWarning(TEXT("The media player did not open a film here (no media backend in this run): the Esc/click checks were skipped."));
		MJMovie::Close(false);
		return true;
	}
	// First launch: nothing skips it.
	MJMovie::Key(EKeys::Escape, false);
	MJMovie::Key(EKeys::Gamepad_FaceButton_Right, false);
	MJMovie::Click(FVector2D(900.0, 500.0), EKeys::LeftMouseButton);
	TestTrue(TEXT("First launch: Esc, B and a click do not skip"), MJMovie::IsOpen() && N == 0);
	MJMovie::Close(false);
	// After the first viewing: a held key does not skip, a press does, and the launch goes on (OnDone(false) = closed by the player).
	OpenReal(MJMovie::EUse::Boot, true, N, bOk);
	MJMovie::Key(EKeys::Escape, true);
	TestTrue(TEXT("A repeat of Esc does not skip"), MJMovie::IsOpen());
	MJMovie::Key(EKeys::Escape, false);
	TestTrue(TEXT("Esc skips after the first viewing"), !MJMovie::IsOpen() && N == 1 && !bOk);
	OpenReal(MJMovie::EUse::Boot, true, N, bOk);
	MJMovie::Click(FVector2D(900.0, 500.0), EKeys::LeftMouseButton);
	TestTrue(TEXT("A click skips after the first viewing"), !MJMovie::IsOpen() && N == 1);
	// The player: Esc and B close it and hand back to whoever opened it; a speed asked while it opens is remembered.
	OpenReal(MJMovie::EUse::Player, true, N, bOk);
	MJMovie::Key(EKeys::Two, false);
	MJMovie::Key(EKeys::Three, false);
	TestEqual(TEXT("A speed chosen while opening is remembered"), MJMovie::Rate(), 2.0f);
	MJMovie::Key(EKeys::M, false);
	TestTrue(TEXT("M puts the magnifier on"), MJMovie::LensOn());
	MJMovie::Key(EKeys::Escape, false);
	TestTrue(TEXT("Esc closes the player and calls back once"), !MJMovie::IsOpen() && N == 1 && !bOk);
	OpenReal(MJMovie::EUse::Player, true, N, bOk);
	MJMovie::Key(EKeys::Gamepad_FaceButton_Right, false);
	TestTrue(TEXT("B closes the player"), !MJMovie::IsOpen() && N == 1);
	MJMovie::Close(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMJSaveTest,"MegaJam2026.Saves", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FMJSaveTest::RunTest(const FString& Parameters)
{
	const bool bWasTest = MJSaves::UsingTestSlots();
	MJSaves::UseTestSlots(true);
	TestTrue(TEXT("Test slots have their own names"), MJSaves::SlotName(1).StartsWith(TEXT("MJTest_")));

	UMJSave* Save = NewObject<UMJSave>();
	Save->When = FDateTime::Now();
	Save->WhoWhere = TEXT("Elias Â· AP-1");
	Save->Objective = EMJObjective::Drills;
	Save->Facts.GearMask = 0xF;
	Save->Facts.bTruckReady = true;
	Save->Facts.Suit = 61.5f;
	Save->Facts.Init();
	Save->Facts.Builds[MJIds::SolarA].State = EMJBuildState::Built;
	Save->Facts.Robots[1].Order.Swap(0, 2);
	Save->Facts.Robots[1].Enabled = 0x0D; // Recharge, Ice, Follow: build (Urbanise) unticked, staying with Elias ticked
	Save->Facts.ShipFuel = 37.0f;
	TestTrue(TEXT("Write"), MJSaves::Write(3, Save));
	const UMJSave* Back = MJSaves::Load(3);
	TestNotNull(TEXT("Read back"), Back);
	if (Back)
	{
		TestEqual(TEXT("Objective kept"), Back->Objective, EMJObjective::Drills);
		TestEqual(TEXT("Gear kept"), Back->Facts.GearCount(), 4);
		TestEqual(TEXT("Suit kept"), Back->Facts.Suit, 61.5f);
		TestTrue(TEXT("Build kept"), Back->Facts.IsBuilt(MJIds::SolarA));
		TestEqual(TEXT("Robot priorities kept"), Back->Facts.Robots[1].Order[0], EMJPriority::Ice);
		TestTrue(TEXT("Robot ticks kept"), !Back->Facts.Robots[1].IsOn(EMJPriority::Urbanise) && Back->Facts.Robots[1].IsOn(EMJPriority::Follow));
		TestTrue(TEXT("New robot: staying with Elias unticked"), !Back->Facts.Robots[0].IsOn(EMJPriority::Follow) && Back->Facts.Robots[0].IsOn(EMJPriority::Ice));
		TestEqual(TEXT("Ship fuel kept"), Back->Facts.ShipFuel, 37.0f);
		TestEqual(TEXT("Who and where kept"), Back->WhoWhere, FString(TEXT("Elias Â· AP-1")));
	}
	MJSaves::Delete(3);
	TestFalse(TEXT("Deleted"), MJSaves::Exists(3));

	// Brief 0.64: the version is written; a save of another version is ignored, by Load, Exists and MostRecent.
	TestTrue(TEXT("Auto slot has its own name"), MJSaves::SlotName(MJSaves::AutoSlot) != MJSaves::SlotName(MJSaves::QuickSlot));
	UMJSave* Old = NewObject<UMJSave>();
	Old->When = FDateTime::Now() + FTimespan::FromHours(1.0);
	Old->Facts.Init();
	UGameplayStatics::SaveGameToSlot(Old, MJSaves::SlotName(MJSaves::AutoSlot), 0); // written as an older game would: no version
	TestNull(TEXT("A save of another version is not loaded"), MJSaves::Load(MJSaves::AutoSlot));
	TestFalse(TEXT("A save of another version does not count as there"), MJSaves::Exists(MJSaves::AutoSlot));
	TestTrue(TEXT("Write in the auto slot"), MJSaves::Write(MJSaves::AutoSlot, Old));
	const UMJSave* Now = MJSaves::Load(MJSaves::AutoSlot);
	TestTrue(TEXT("The version is written"), Now && Now->Version == MJ::Version());
	TestEqual(TEXT("The most recent is the auto save"), MJSaves::MostRecent(), MJSaves::AutoSlot);
	MJSaves::Delete(MJSaves::AutoSlot);
	MJSaves::UseTestSlots(bWasTest);
	return true;
}

#endif

void AMJGameMode::EndAutoRun()
{
	// A test run ends by quitting, unless it was started with -MJHandoff (development only): then the game stays
	// open, the controls go back to the person at the keyboard, and a small burst of fireworks says so.
	UMJGameInstance* Instance = GetGameInstance<UMJGameInstance>();
#if !UE_BUILD_SHIPPING
	if (Instance && FParse::Param(FCommandLine::Get(), TEXT("MJHandoff")))
	{
		Instance->bAutoRun = false;
		if (AMJPlayerController* PC = Player())
		{
			PC->AutoThrottle = 0.0f;
			PC->AutoSteer = 0.0f;
			PC->AutoBrake = false;
			PC->AutoBoost = false;
			PC->AutoUse = false;
			PC->AutoUseEdge = false;
		}
		if (AMJHUD* H = Hud()) { H->StartHandoff(); }
		if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_Handoff"), 0.8f); }
		UE_LOG(LogMJ, Log, TEXT("AutoRun: hand-off, the game is yours"));
		return;
	}
#endif
	FPlatformMisc::RequestExit(false);
}
