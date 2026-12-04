// Sleeping through the night (brief 3.3, section 27). Part of AMJGameMode.
// Held Reply, inside (the sealed cab, the capsule, a hub shelter: the same question as section 24), at night: Elias says
// goodnight, the view rises out over the shelter and looks at the sky, and time runs ten times faster, never skipped,
// until dawn, when Garf wakes him with the company alarm. A key, a step or an alert wakes him before.
#include "MJGameMode.h"
#include "MJCore.h"
#include "MJAudio.h"
#include "MJPlayer.h"
#include "MJUi.h"
#include "MJWorld.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Kismet/GameplayStatics.h"

namespace
{
	const float SleepSpeed = 10.0f;   // the contemplative start of the night (section 31): a little over a minute for the whole night at this pace
	const float SleepCalm = 6.0f;     // real seconds at SleepSpeed before the night starts to speed up
	const float SleepDoubling = 4.0f; // then the speed doubles every this many real seconds (exponential)
	const float SleepMaxSpeed = 150.0f;
	const float SleepFadeSeconds = 1.2f;   // the fade to black at dawn
	const float SleepRingDelay = 2.0f;     // black, then the alarm rings this long after the fade is done
	const float CrewBedHour = 22.0f;  // after this the others are asleep: Elias goes to bed late
	const int32 Variants = 5;         // goodnight lines per character
	const int32 ReplyVariants = 3;

	FString Variant(const TCHAR* Base, int32 Count)
	{
		return FString::Printf(TEXT("%s.%d"), Base, FMath::RandRange(1, Count));
	}
}

bool AMJGameMode::TrySleep()
{
	AMJPlayerController* PC = Player();
	if (!PC || !Mission || AppState != EMJApp::Playing || SleepState != EMJSleep::Awake || HubShotTime >= 0.0f)
	{
		return false;
	}
	// Outside or by day, holding R does nothing more than R.
	if (!SleepHours() || !Indoors() || (PC->Mode() != EMJPlayerMode::Foot && PC->Mode() != EMJPlayerMode::Truck))
	{
		return false;
	}
	const FMJFacts& F = Mission->Facts;
	// Something that would wake him at once: say so instead.
	if (WeatherState == EMJWeather::Approaching || WeatherState == EMJWeather::Storm || F.bSuitLeak || F.Evacuating())
	{
		Say(TEXT("comp.sleep.alert"));
		return false;
	}
	// Goodnight. Early, the others are still up: to everyone, and one may answer. Late, a short one; they are asleep.
	// Once the crew has launched, Elias signs off alone (P9).
	const bool bEarly = F.Hour >= 18.0f && F.Hour < CrewBedHour;
	if (F.bCrewGone)
	{
		const int32 N = bEarly ? FMath::RandRange(1, 2) : FMath::RandRange(3, 5);
		SayAs(TEXT("elias"), FString::Printf(TEXT("dlg.gn.player.alone.%d"), N));
	}
	else
	{
		SayAs(TEXT("elias"), Variant(bEarly ? TEXT("dlg.gn.elias.early") : TEXT("dlg.gn.elias.late"), Variants));
		if (bEarly && FMath::FRand() < 0.6f)
		{
			static const TCHAR* Crew[] = { TEXT("lena"), TEXT("hiro"), TEXT("amara"), TEXT("odette") };
			const TCHAR* Who = Crew[FMath::RandRange(0, 3)];
			SayAs(Who, Variant(*FString::Printf(TEXT("dlg.gn.reply.%s"), Who), ReplyVariants));
		}
	}
	// Where he sleeps: the truck, the capsule, or the hub shelter he is in.
	const AMJThing* Capsule = Thing(TEXT("Capsule"));
	if (PC->Mode() == EMJPlayerMode::Truck && Truck) { SleepCentre = Truck->GetActorLocation(); }
	else if (Capsule && Body() && InCapsule(Body()->GetActorLocation())) { SleepCentre = Capsule->GetActorLocation(); }
	else { SleepCentre = PlayerLocation(); }
	SleepYaw = PC->GetControlRotation().Yaw;
	SetSleep(EMJSleep::Settling);
	return true;
}

void AMJGameMode::SetSleep(EMJSleep Next)
{
	if (Next == SleepState)
	{
		return;
	}
	static const TCHAR* Names[] = { TEXT("awake"), TEXT("settling"), TEXT("asleep"), TEXT("waking") };
	UE_LOG(LogMJ, Log, TEXT("Sleep: %s -> %s (hour %.2f)"), Names[(int32)SleepState], Names[(int32)Next], Mission ? Mission->Facts.Hour : -1.0f);
	const EMJSleep Was = SleepState;
	SleepState = Next;
	SleepClock = 0.0f;
	AMJPlayerController* PC = Player();
	AMJHUD* H = Hud();
	switch (Next)
	{
	case EMJSleep::Settling:
		if (!SleepCamera)
		{
			SleepCamera = GetWorld()->SpawnActor<ACameraActor>(SleepCentre, FRotator::ZeroRotator);
			if (SleepCamera)
			{
				SleepCamera->GetCameraComponent()->SetFieldOfView(70.0f);
				SleepCamera->GetCameraComponent()->bConstrainAspectRatio = false;
			}
		}
		if (PC && SleepCamera)
		{
			TickSleep(0.0f); // the camera in place before the blend
			SleepReturn = PC->GetViewTarget();
			PC->SetIgnoreMoveInput(true);
			PC->SetIgnoreLookInput(true);
			PC->SetViewTargetWithBlend(SleepCamera, 3.0f, VTBlend_EaseInOut, 2.0f);
		}
		if (H) { H->SetHudVisible(false); } // a view from outside: cinematic, no HUD (gabarit, section 4)
		break;

	case EMJSleep::Asleep:
		// Section 31: the engine caps global time dilation (20 by default); raise the cap while the night speeds up.
		if (AWorldSettings* Settings = GetWorldSettings())
		{
			SleepSavedMaxDilation = Settings->MaxGlobalTimeDilation;
			Settings->MaxGlobalTimeDilation = FMath::Max(SleepSavedMaxDilation, SleepMaxSpeed);
		}
		SleepBlack = -1.0f;
		UGameplayStatics::SetGlobalTimeDilation(this, SleepSpeed);
		break;

	case EMJSleep::Waking:
		UGameplayStatics::SetGlobalTimeDilation(this, 1.0f);
		if (AWorldSettings* Settings = GetWorldSettings()) { Settings->MaxGlobalTimeDilation = SleepSavedMaxDilation; }
		SleepBlack = -1.0f;
		if (H) { H->FadeTo(0.0f, 1.0f); } // out of the black (a no-op when it was not black)
		if (PC)
		{
			AActor* Back = SleepReturn ? SleepReturn.Get() : PC->GetPawn();
			PC->SetViewTargetWithBlend(Back, 1.8f, VTBlend_EaseInOut, 2.0f);
		}
		if (bSleepDawn)
		{
			// The company alarm, then Garf.
			if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_Countdown_Beep"), 0.8f); Audio->Play(TEXT("A_Warn"), 0.55f); }
			Say(Variant(TEXT("comp.wake"), Variants));
		}
		break;

	case EMJSleep::Awake:
		UGameplayStatics::SetGlobalTimeDilation(this, 1.0f);
		if (AWorldSettings* Settings = GetWorldSettings()) { Settings->MaxGlobalTimeDilation = SleepSavedMaxDilation; }
		SleepBlack = -1.0f;
		if (PC)
		{
			PC->ResetIgnoreMoveInput();
			PC->ResetIgnoreLookInput();
			if (Was != EMJSleep::Waking && AppState == EMJApp::Playing) { PC->SetViewTarget(SleepReturn ? SleepReturn.Get() : PC->GetPawn()); }
		}
		if (H) { H->SetHudVisible(true); }
		SleepReturn = nullptr;
		bSleepDawn = false;
		break;
	}
}

void AMJGameMode::TickSleep(float DeltaSeconds)
{
	if (SleepState == EMJSleep::Awake)
	{
		return;
	}
	// A load, the report, the main menu: never leave the world running fast or the view outside.
	if (AppState != EMJApp::Playing && AppState != EMJApp::Paused)
	{
		SetSleep(EMJSleep::Awake);
		return;
	}
	if (AppState == EMJApp::Paused)
	{
		return;
	}
	const float Dilation = FMath::Max(0.01f, UGameplayStatics::GetGlobalTimeDilation(this));
	const float Real = DeltaSeconds / Dilation;
	SleepClock += Real;

	// The view: out and up behind the shelter, looking past it at the sky; a slow turn. The sky, the dust and the wind
	// go by at the speed of the night.
	if (SleepCamera)
	{
		const float Rise = FMath::InterpEaseInOut(0.0f, 1.0f, FMath::Clamp(SleepState == EMJSleep::Settling ? SleepClock / 4.0f : 1.0f, 0.0f, 1.0f), 2.0f);
		SleepYaw += 1.6f * Real;
		const FVector Dir = FRotator(0.0f, SleepYaw, 0.0f).Vector();
		FVector At = SleepCentre - Dir * FMath::Lerp(900.0f, 1700.0f, Rise);
		At.Z = GroundZ(At) + FMath::Lerp(450.0f, 900.0f, Rise);
		const FVector Look = SleepCentre + Dir * 4000.0f + FVector(0.0f, 0.0f, FMath::Lerp(600.0f, 2600.0f, Rise));
		SleepCamera->SetActorLocationAndRotation(At, (Look - At).Rotation());
	}

	const AMJPlayerController* PC = Player();
	const FMJFacts& F = Mission->Facts;
	const bool bKey = PC && (PC->ActionPressed(TEXT("Reply")) || PC->ActionDown(TEXT("MoveForward")) || PC->ActionDown(TEXT("MoveBack"))
		|| PC->ActionDown(TEXT("MoveLeft")) || PC->ActionDown(TEXT("MoveRight")) || PC->ActionPressed(TEXT("Jump")) || PC->ActionPressed(TEXT("Use")));
	const bool bAlert = WeatherState == EMJWeather::Approaching || WeatherState == EMJWeather::Storm || F.bSuitLeak || F.Suit <= 25.0f || F.Evacuating();
	switch (SleepState)
	{
	case EMJSleep::Settling:
		// The goodnights are said at the normal pace, while the view rises; then the night speeds up.
		if (bKey && SleepClock > 0.6f) { SetSleep(EMJSleep::Waking); break; }
		if (SleepClock > 4.0f && (!Queue.ContainsByPredicate([](const FMJLine& L) { return L.Exchange == TEXT("goodnight"); }) || SleepClock > 12.0f))
		{
			SetSleep(EMJSleep::Asleep);
		}
		break;
	case EMJSleep::Asleep:
		if (SleepBlack >= 0.0f)
		{
			// Dawn has come: black, then the alarm rings a couple of seconds after the fade is done. An alert still wakes at once.
			SleepBlack += Real;
			if (bAlert) { SetSleep(EMJSleep::Waking); break; }
			if (SleepBlack >= SleepFadeSeconds + SleepRingDelay) { bSleepDawn = true; SetSleep(EMJSleep::Waking); }
			break;
		}
		if (!SleepHours() && F.Hour < 12.0f)
		{
			SleepBlack = 0.0f;
			UGameplayStatics::SetGlobalTimeDilation(this, 1.0f); // the night is over: back to normal pace under the black
			if (AMJHUD* H = Hud()) { H->FadeTo(1.0f, SleepFadeSeconds); }
			break;
		}
		if (bAlert || (bKey && SleepClock > 0.6f))
		{
			UE_LOG(LogMJ, Log, TEXT("Sleep: woken early (%s)"), bAlert ? TEXT("an alert") : TEXT("the player"));
			SetSleep(EMJSleep::Waking);
			break;
		}
		// Section 31: contemplative at first, then the speed doubles every few seconds, so the stars race by.
		UGameplayStatics::SetGlobalTimeDilation(this, FMath::Clamp(SleepSpeed * FMath::Pow(2.0f, FMath::Max(0.0f, SleepClock - SleepCalm) / SleepDoubling), SleepSpeed, SleepMaxSpeed));
		break;
	case EMJSleep::Waking:
		if (SleepClock > 1.9f) { SetSleep(EMJSleep::Awake); }
		break;
	default:
		break;
	}
}

void AMJGameMode::CrewGoodnight()
{
	// Nightfall: one or two of the others, each from their own place, on the common channel.
	if (!Mission || GoodnightSol == Mission->Facts.Sol || AppState != EMJApp::Playing)
	{
		return;
	}
	const FMJFacts& F = Mission->Facts;
	GoodnightSol = F.Sol;
	TArray<FString> Crew = { TEXT("lena"), TEXT("hiro"), TEXT("amara"), TEXT("odette") };
	const int32 Count = FMath::RandRange(1, 2);
	int32 Palier = 0;
	if (F.Heard.Contains(TEXT("overstay_1"))) { Palier = 1; }
	if (F.Heard.Contains(TEXT("overstay_2"))) { Palier = 2; }
	if (F.Heard.Contains(TEXT("overstay_3"))) { Palier = 3; }
	if (F.Heard.Contains(TEXT("overstay_4"))) { Palier = 4; }
	const TCHAR* ModeTag = TEXT("survival");
	if (F.Mode == 0) { ModeTag = TEXT("exploration"); }
	else if (F.Mode == 2) { ModeTag = TEXT("extreme"); }
	for (int32 i = 0; i < Count && Crew.Num() > 0; ++i)
	{
		const FString Who = Crew[FMath::RandRange(0, Crew.Num() - 1)];
		Crew.Remove(Who);
		FString Key;
		if (F.bCrewGone && Who == TEXT("odette"))
		{
			// Palier < 2: lines 1-2. Palier 2: line 3. Palier 3 and after: line 4.
			const int32 N = Palier >= 3 ? 4 : (Palier >= 2 ? 3 : FMath::RandRange(1, 2));
			Key = FString::Printf(TEXT("dlg.gn.odette.%s.%d"), ModeTag, N);
		}
		else if (F.bCrewGone)
		{
			Key = FString::Printf(TEXT("dlg.gn.%s.orbit.%d"), *Who, FMath::RandRange(1, 3));
		}
		else
		{
			Key = Variant(*FString::Printf(TEXT("dlg.gn.%s"), *Who), Variants);
		}
		SayAs(FName(*Who), Key);
	}
}
