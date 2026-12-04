// The crate that comes when the air runs out (brief 3.35, P4.5). Part of AMJGameMode.
// Odette warns early, a container falls at least 20 m away, and at empty Elias is walked to it.
// A fade, a whistle at the back of the right ear, one breath, and the air is back. Never a death.
// If the crate actor cannot be spawned, the old soft ending (StormWins) still runs.
#include "MJGameMode.h"
#include "MJAudio.h"
#include "MJCore.h"
#include "MJPlayer.h"
#include "MJUi.h"
#include "Components/CapsuleComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"

namespace MJRescueTune
{
	constexpr float WarnAt = 40.0f;          // Odette first notices
	constexpr float HoldAt = 22.0f;          // she tells him to hold on
	constexpr float EtaAt = 12.0f;           // she calls the crate, and names a rough wait. Spoken, never shown.
	constexpr float RearmAbove = 48.0f;      // once the tank is back up, she can warn again
	constexpr float CrashMinMetres = 22.0f;  // at least 20 m from him
	constexpr float DropFromMetres = 70.0f;
	constexpr float BalloonMetres = 25.0f;
	constexpr int32 BalloonCount = 4;
	constexpr float BalloonRingCm = 280.0f;
	constexpr float BalloonScale = 2.4f;     // the engine sphere is a metre across
	constexpr float BalloonStartScale = 0.05f;
	constexpr float FallSeconds = 7.0f;
	constexpr float InflateSeconds = 2.2f;
	constexpr float OpenSeconds = 1.4f;      // the lid is open before he is made to walk
	constexpr float PodLiftCm = 40.0f;
	constexpr float WalkCmPerSecond = 80.0f; // a slow stagger, well under a normal walk
	constexpr float ReachCm = 180.0f;
	constexpr float FallbackHalfCm = 88.0f;
	constexpr float BlackSeconds = 2.4f;
	constexpr float BlackFadeSeconds = 1.2f;
	constexpr float BreathSeconds = 2.6f;
	constexpr float BreathFadeSeconds = 1.4f;
	constexpr float AirBack = 55.0f;
	constexpr float EarBackCm = 35.0f;
	constexpr float EarRightCm = 18.0f;
	constexpr float WhistleRadiusCm = 120.0f;
	constexpr float BongPitch0 = 0.86f;
	constexpr float BongPitchStep = 0.11f;
}

namespace
{
	FName RescueWhistleKey()
	{
		return FName(TEXT("RescueWhistle"));
	}
}

void AMJGameMode::SayRescue(FName Who, const TCHAR* Key)
{
	const FString Said = ResolveSpokenKey(Key);
	if (Said.IsEmpty())
	{
		return;
	}
	SayAs(Who, Said);
	// SayAs marks the line as a goodnight. Sleep waits on that exchange; a rescue line must not hold the night.
	if (Queue.Num() > 0)
	{
		Queue.Last().Exchange = FName(TEXT("rescue"));
	}
}

void AMJGameMode::NoteLowAir()
{
	if (!Mission)
	{
		return;
	}
	const float Air = Mission->Facts.Suit;
	if (RescuePhase == EMJRescue::None && Air > MJRescueTune::RearmAbove)
	{
		bAirEarly = false;
		bAirHold = false;
		bAirEta = false;
	}
	if (Air <= MJRescueTune::WarnAt && !bAirEarly)
	{
		bAirEarly = true;
		SayRescue(FName(TEXT("odette")), TEXT("dlg.air.early"));
		UE_LOG(LogMJ, Log, TEXT("Rescue: air low (%.0f), Odette warns"), Air);
	}
	if (Air <= MJRescueTune::HoldAt && !bAirHold)
	{
		bAirHold = true;
		SayRescue(FName(TEXT("odette")), TEXT("dlg.air.hold"));
		UE_LOG(LogMJ, Log, TEXT("Rescue: Odette says hold on"));
	}
	if (Air <= MJRescueTune::EtaAt && !bAirEta)
	{
		bAirEta = true;
		SayRescue(FName(TEXT("odette")), TEXT("dlg.air.eta"));
		UE_LOG(LogMJ, Log, TEXT("Rescue: crate called"));
		BeginRescueDrop();
	}
	if (Air <= 0.0f && !bRescueWalk)
	{
		UE_LOG(LogMJ, Log, TEXT("Suit exhausted"));
		BeginRescueWalk();
	}
}

void AMJGameMode::PlaceRescueEar()
{
	AMJPlayerController* Who = Player();
	if (!RescueEar || !Who)
	{
		return;
	}
	FVector ViewAt = FVector::ZeroVector;
	FRotator ViewRot = FRotator::ZeroRotator;
	Who->GetPlayerViewPoint(ViewAt, ViewRot);
	const FRotationMatrix Axes(ViewRot);
	const FVector Ear = ViewAt - Axes.GetUnitAxis(EAxis::X) * MJRescueTune::EarBackCm + Axes.GetUnitAxis(EAxis::Y) * MJRescueTune::EarRightCm;
	RescueEar->SetWorldLocation(Ear);
}

bool AMJGameMode::BeginRescueDrop()
{
	if (RescuePhase != EMJRescue::None)
	{
		return true;
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		UE_LOG(LogMJ, Warning, TEXT("Rescue: no world, soft ending"));
		if (!IsTestMode())
		{
			StormWins(true);
		}
		return false;
	}
	const AMJCharacter* Walker = Body();
	FVector From = Walker ? Walker->GetActorLocation() : PlayerLocation();
	FVector Dir = Walker ? Walker->GetActorForwardVector() : FVector::ForwardVector;
	Dir.Z = 0.0f;
	if (Dir.SizeSquared() < 0.01f)
	{
		Dir = FVector::ForwardVector;
	}
	Dir = Dir.GetSafeNormal();
	RescueLanding = From + Dir * (MJRescueTune::CrashMinMetres * 100.0f);
	RescueLanding.Z = GroundZ(RescueLanding);
	if (RescueCrate)
	{
		RescueCrate->Destroy();
		RescueCrate = nullptr;
		RescueHull = nullptr;
		RescueEar = nullptr;
		RescueBalloons.Reset();
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AActor* Crate = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform(RescueLanding), Params);
	if (!Crate)
	{
		UE_LOG(LogMJ, Warning, TEXT("Rescue: the crate actor did not spawn, soft ending"));
		if (!IsTestMode())
		{
			StormWins(true);
		}
		return false;
	}
	USceneComponent* Root = NewObject<USceneComponent>(Crate, TEXT("Root"));
	Root->SetMobility(EComponentMobility::Movable);
	Crate->SetRootComponent(Root);
	Root->RegisterComponent();

	UStaticMeshComponent* Hull = NewObject<UStaticMeshComponent>(Crate, TEXT("Hull"));
	Hull->SetMobility(EComponentMobility::Movable);
	Hull->SetStaticMesh(FindMesh(TEXT("335/SM_DropPod_Closed")));
	Hull->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Hull->SetupAttachment(Root);
	Hull->RegisterComponent();
	Hull->SetWorldLocation(RescueLanding + FVector(0.0f, 0.0f, MJRescueTune::DropFromMetres * 100.0f));

	UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	RescueBalloons.Reset();
	for (int32 Index = 0; Index < MJRescueTune::BalloonCount; ++Index)
	{
		UStaticMeshComponent* Balloon = NewObject<UStaticMeshComponent>(Crate, *FString::Printf(TEXT("Balloon%d"), Index));
		Balloon->SetMobility(EComponentMobility::Movable);
		Balloon->SetStaticMesh(Sphere);
		Balloon->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Balloon->SetupAttachment(Root);
		Balloon->RegisterComponent();
		Balloon->SetWorldScale3D(FVector(MJRescueTune::BalloonStartScale));
		RescueBalloons.Add(Balloon);
	}
	USceneComponent* Ear = NewObject<USceneComponent>(Crate, TEXT("Ear"));
	Ear->SetMobility(EComponentMobility::Movable);
	Ear->SetupAttachment(Root);
	Ear->RegisterComponent();

	RescueCrate = Crate;
	RescueHull = Hull;
	RescueEar = Ear;
	bRescueWalk = false;
	bRescueHit = false;
	bDropFallPlayed = false;
	bDropInflatePlayed = false;
	DropInflateAt = -1.0f;
	RescueBongs = 0;
	RescueClock = 0.0f;
	RescuePhase = EMJRescue::Fall;
	UE_LOG(LogMJ, Log, TEXT("Rescue: crate falling, landing %.0f m out"), MJRescueTune::CrashMinMetres);
	return true;
}

void AMJGameMode::EnterRescueWalk()
{
	if (RescuePhase == EMJRescue::Walk || RescuePhase == EMJRescue::Black || RescuePhase == EMJRescue::Breath)
	{
		return;
	}
	RescuePhase = EMJRescue::Walk;
	RescueClock = 0.0f;
	if (!bRescueLocked)
	{
		if (AMJPlayerController* Who = Player())
		{
			Who->SetIgnoreMoveInput(true);
			bRescueLocked = true;
		}
	}
	if (AMJCharacter* Walker = Body())
	{
		if (UCharacterMovementComponent* Move = Walker->GetCharacterMovement())
		{
			Move->DisableMovement();
		}
	}
	SayRescue(FName(TEXT("odette")), TEXT("dlg.air.shout"));
	SayRescue(FName(TEXT("elias")), TEXT("dlg.air.gasp"));
	BreathEffort = 1.0f;
	UE_LOG(LogMJ, Log, TEXT("Rescue: walking to the crate"));
}

void AMJGameMode::BeginRescueWalk()
{
	if (RescuePhase == EMJRescue::Walk || RescuePhase == EMJRescue::Black || RescuePhase == EMJRescue::Breath)
	{
		return;
	}
	if (RescuePhase == EMJRescue::None)
	{
		if (!BeginRescueDrop())
		{
			return;
		}
	}
	bRescueWalk = true;
	if (RescuePhase == EMJRescue::Landed && RescueClock >= MJRescueTune::OpenSeconds)
	{
		EnterRescueWalk();
	}
}

void AMJGameMode::EnterRescueBlack()
{
	if (RescuePhase == EMJRescue::Black || RescuePhase == EMJRescue::Breath)
	{
		return;
	}
	RescuePhase = EMJRescue::Black;
	RescueClock = 0.0f;
	Queue.Reset();
	SetComm(EMJComm::Silent);
	if (AMJHUD* Screen = Hud())
	{
		Screen->FadeTo(1.0f, MJRescueTune::BlackFadeSeconds);
	}
	PlaceRescueEar();
	if (UMJAudio* Audio = UMJAudio::Get(this))
	{
		// Keyed apart from the storm's whistle, which TickSky stops whenever the mask is up or the wind is low.
		Audio->StartLoop(TEXT("A_Helmet_Whistle"), EMJBus::Breath, 1.0f, RescueEar, RescueWhistleKey(), MJRescueTune::WhistleRadiusCm);
	}
	BreathEffort = 1.0f;
	UE_LOG(LogMJ, Log, TEXT("Rescue: fade, the voice goes to a whistle"));
}

void AMJGameMode::EnterRescueBreath()
{
	if (RescuePhase == EMJRescue::Breath || RescuePhase == EMJRescue::None)
	{
		return;
	}
	RescuePhase = EMJRescue::Breath;
	RescueClock = 0.0f;
	if (Mission)
	{
		Mission->Facts.Suit = MJRescueTune::AirBack;
	}
	bWarned25 = false;
	bWarned10 = false;
	if (UMJAudio* Audio = UMJAudio::Get(this))
	{
		Audio->StopLoop(RescueWhistleKey(), 0.35f);
		Audio->PlayRegulator(true);
	}
	if (AMJHUD* Screen = Hud())
	{
		Screen->FadeTo(0.0f, MJRescueTune::BreathFadeSeconds);
	}
	if (bRescueLocked)
	{
		if (AMJPlayerController* Who = Player())
		{
			Who->SetIgnoreMoveInput(false);
		}
		bRescueLocked = false;
	}
	if (AMJCharacter* Walker = Body())
	{
		if (UCharacterMovementComponent* Move = Walker->GetCharacterMovement())
		{
			Move->SetMovementMode(MOVE_Walking);
		}
	}
	SayRescue(FName(TEXT("elias")), TEXT("dlg.air.in"));
	UE_LOG(LogMJ, Log, TEXT("Rescue: breath, air back to %.0f"), MJRescueTune::AirBack);
}

void AMJGameMode::EndRescue()
{
	RescuePhase = EMJRescue::None;
	RescueClock = 0.0f;
	bRescueWalk = false;
	bRescueHit = false;
	UE_LOG(LogMJ, Log, TEXT("Rescue: play continues"));
}

void AMJGameMode::TickRescue(float DeltaSeconds)
{
	if (RescuePhase == EMJRescue::None)
	{
		return;
	}
	RescueClock += DeltaSeconds;
	UMJAudio* Audio = UMJAudio::Get(this);
	switch (RescuePhase)
	{
	case EMJRescue::Fall:
	{
		const float Alpha = FMath::Clamp(RescueClock / MJRescueTune::FallSeconds, 0.0f, 1.0f);
		const float Drop = FMath::InterpEaseIn(1.0f, 0.0f, Alpha, 2.0f);
		const float PodZ = RescueLanding.Z + MJRescueTune::PodLiftCm + Drop * MJRescueTune::DropFromMetres * 100.0f;
		if (RescueHull)
		{
			RescueHull->SetWorldLocation(FVector(RescueLanding.X, RescueLanding.Y, PodZ));
		}
		const float Each = MJRescueTune::InflateSeconds / static_cast<float>(MJRescueTune::BalloonCount);
		for (int32 Index = 0; Index < RescueBalloons.Num(); ++Index)
		{
			UStaticMeshComponent* Balloon = RescueBalloons[Index];
			if (!Balloon)
			{
				continue;
			}
			const float Angle = 2.0f * PI * Index / static_cast<float>(MJRescueTune::BalloonCount);
			const FVector At(RescueLanding.X + MJRescueTune::BalloonRingCm * FMath::Cos(Angle),
				RescueLanding.Y + MJRescueTune::BalloonRingCm * FMath::Sin(Angle),
				RescueLanding.Z + MJRescueTune::BalloonMetres * 100.0f);
			const float Grown = FMath::Clamp((RescueClock - Index * Each) / Each, 0.0f, 1.0f);
			Balloon->SetWorldLocation(At);
			Balloon->SetWorldScale3D(FVector(FMath::Lerp(MJRescueTune::BalloonStartScale, MJRescueTune::BalloonScale, Grown)));
		}
		// Fall, then the balloons at 25 m, then three or four bounces, then the pod at rest.
		// Heard from the crate, which lands at least 20 m out. Sfx, not the helmet.
		const float HeightM = (PodZ - RescueLanding.Z - MJRescueTune::PodLiftCm) / 100.0f;
		if (!bDropFallPlayed)
		{
			bDropFallPlayed = true;
			if (Audio)
			{
				const FVector FallAt = RescueHull ? RescueHull->GetComponentLocation() : RescueLanding + FVector(0.0f, 0.0f, MJRescueTune::DropFromMetres * 100.0f);
				Audio->PlayAt(TEXT("A_Drop_Fall"), FallAt, 0.85f, 1.0f, EMJBus::Sfx, 14000.0f);
			}
		}
		if (!bDropInflatePlayed && HeightM <= MJRescueTune::BalloonMetres)
		{
			bDropInflatePlayed = true;
			DropInflateAt = RescueClock;
			if (Audio)
			{
				const FVector InflateAt(RescueLanding.X, RescueLanding.Y, RescueLanding.Z + MJRescueTune::BalloonMetres * 100.0f);
				Audio->PlayAt(TEXT("A_Drop_Inflate"), InflateAt, 0.9f, 1.0f, EMJBus::Sfx, 12000.0f);
			}
		}
		while (bDropInflatePlayed && RescueBongs < MJRescueTune::BalloonCount && RescueClock >= DropInflateAt + 0.15f + RescueBongs * 0.32f)
		{
			if (Audio)
			{
				Audio->PlayAt(TEXT("A_Drop_Bounce"), RescueLanding, 0.8f, MJRescueTune::BongPitch0 + MJRescueTune::BongPitchStep * RescueBongs, EMJBus::Sfx, 12000.0f);
			}
			++RescueBongs;
		}
		if (Alpha >= 1.0f)
		{
			if (!bRescueHit)
			{
				bRescueHit = true;
				if (RescueHull)
				{
					if (UStaticMesh* OpenMesh = FindMesh(TEXT("335/SM_DropPod_Open")))
					{
						RescueHull->SetStaticMesh(OpenMesh);
					}
				}
				if (Audio)
				{
					Audio->PlayAt(TEXT("A_Drop_Impact"), RescueLanding, 1.0f, 1.0f, EMJBus::Sfx, 12000.0f);
				}
				UE_LOG(LogMJ, Log, TEXT("Rescue: crate down, %.0f m from the call, bounces %d"), MJRescueTune::CrashMinMetres, RescueBongs);
			}
			RescuePhase = EMJRescue::Landed;
			RescueClock = 0.0f;
		}
		break;
	}
	case EMJRescue::Landed:
		if (bRescueWalk && RescueClock >= MJRescueTune::OpenSeconds)
		{
			EnterRescueWalk();
		}
		break;
	case EMJRescue::Walk:
	{
		BreathEffort = 1.0f;
		AMJCharacter* Walker = Body();
		if (!Walker)
		{
			break;
		}
		if (UCharacterMovementComponent* Move = Walker->GetCharacterMovement())
		{
			Move->DisableMovement();
		}
		const UCapsuleComponent* Cap = Walker->GetCapsuleComponent();
		const float Half = Cap ? Cap->GetScaledCapsuleHalfHeight() : MJRescueTune::FallbackHalfCm;
		const FVector At = Walker->GetActorLocation();
		const FVector Flat = (RescueLanding - At) * FVector(1.0f, 1.0f, 0.0f);
		const float Dist = Flat.Size();
		if (Dist <= MJRescueTune::ReachCm)
		{
			EnterRescueBlack();
			break;
		}
		const FVector Dir = Flat / Dist;
		const float Step = FMath::Min(Dist - MJRescueTune::ReachCm, MJRescueTune::WalkCmPerSecond * DeltaSeconds);
		FVector Next = At + Dir * Step;
		Next.Z = GroundZ(FVector(Next.X, Next.Y, At.Z)) + Half;
		Walker->SetActorLocation(Next);
		Walker->SetActorRotation(FRotator(0.0f, Dir.Rotation().Yaw, 0.0f));
		if (AMJPlayerController* Who = Player())
		{
			// The view follows the controller, not the actor yaw. He looks at the crate he is walked toward.
			Who->SetControlRotation(FRotator(0.0f, Dir.Rotation().Yaw, 0.0f));
		}
		if (UCharacterMovementComponent* StepMove = Walker->GetCharacterMovement())
		{
			StepMove->Velocity = Dir * MJRescueTune::WalkCmPerSecond;
		}
		break;
	}
	case EMJRescue::Black:
		PlaceRescueEar();
		BreathEffort = 1.0f;
		if (RescueClock >= MJRescueTune::BlackSeconds)
		{
			EnterRescueBreath();
		}
		break;
	case EMJRescue::Breath:
		if (RescueClock >= MJRescueTune::BreathSeconds)
		{
			EndRescue();
		}
		break;
	default:
		break;
	}
}
