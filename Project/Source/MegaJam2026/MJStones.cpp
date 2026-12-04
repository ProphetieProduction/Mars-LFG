#include "MJStones.h"
#include "MJGameMode.h"
#include "MJCore.h"
#include "MJAudio.h"
#include "MJPlayer.h"
#include "MJWorld.h"
#include "Components/StaticMeshComponent.h"
#include "Components/CapsuleComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/Character.h"
#include "Engine/StaticMesh.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"

namespace
{
	const float MarsG = 371.0f;     // cm/s2
	const float CheckHz = 20.0f;    // what a stone meets (Elias, a line trace) is looked up this often, not every frame (brief 3.35, P1.O5)
	const int32 MaxStones = 64;
	// The tuning, in one place. Stones start when the storm is past StonesFrom (0..1) and climb as an exponential
	// (StonesCurve: higher is a slower start and a steeper end). At the top, StonesPerSecond in a full gust around
	// Elias, EliasShare of them on their way to him.
	const float StonesFrom = 0.35f;
	const float StonesCurve = 3.5f;
	const float StonesPerSecond = 10.0f;
	const float EliasShare = 0.07f;
	// Per surface: sound name, variants, level, bounce.
	struct FSurface { const TCHAR* Name; int32 Variants; float Gain; float Bounce; };
	const FSurface Surfaces[(int32)EMJStoneHit::Count] = {
		{ TEXT("Suit"), 6, 0.85f, 0.3f },
		{ TEXT("Helmet"), 6, 1.0f, 0.35f },
		{ TEXT("Metal"), 6, 0.8f, 0.45f },
		{ TEXT("Rock"), 5, 0.6f, 0.5f },
		{ TEXT("Sand"), 4, 0.45f, 0.12f },
	};

	/** Whole rocks and the broken/chip pieces imported beside them. Missing files are skipped. Same list as the field. */
	void RockNames(TArray<FString>& Out)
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

	/** Elias out in the storm: on foot, seen, and not in a place with air. Only then can a stone reach him. */
	bool OutInIt(const AMJPlayerController* PC)
	{
		const APawn* Body = PC ? PC->GetPawn() : nullptr;
		const AMJGameMode* Game = Body ? Body->GetWorld()->GetAuthGameMode<AMJGameMode>() : nullptr;
		return Body && PC->Mode() == EMJPlayerMode::Foot && !Body->IsHidden() && !PC->HasAir() && !(Game && Game->Indoors()); // section 24
	}
}

AMJStones::AMJStones()
{
	PrimaryActorTick.bCanEverTick = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent->SetMobility(EComponentMobility::Movable);
	// The site's own rocks, made small. Any of the field shapes, scaled down to a stone.
	TArray<FString> Names;
	RockNames(Names);
	for (const FString& Name : Names)
	{
		if (UStaticMesh* Shape = LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("/Game/Site/Meshes/%s.%s"), *Name, *Name), nullptr, LOAD_NoWarn))
		{
			Shapes.Add(Shape);
			ShapeSize.Add(FMath::Max(1.0f, 2.0f * Shape->GetBounds().SphereRadius));
		}
	}
}

FVector AMJStones::PickTarget(const FVector& Centre, bool& bAtElias)
{
	const AMJGameMode* Game = GetWorld()->GetAuthGameMode<AMJGameMode>();
	const AMJPlayerController* PC = Cast<AMJPlayerController>(GetWorld()->GetFirstPlayerController());
	bAtElias = false;
	const float Roll = FMath::FRand();
	// A few are on their way to Elias: anywhere on him, from boots to helmet.
	if (Roll < EliasShare && OutInIt(PC))
	{
		if (const ACharacter* Body = Cast<ACharacter>(PC->GetPawn()))
		{
			const UCapsuleComponent* Capsule = Body->GetCapsuleComponent();
			const float Half = Capsule->GetScaledCapsuleHalfHeight(), Radius = Capsule->GetScaledCapsuleRadius();
			bAtElias = true;
			return Body->GetActorLocation() + FVector(FMath::FRandRange(-0.6f, 0.6f) * Radius, FMath::FRandRange(-0.6f, 0.6f) * Radius, FMath::FRandRange(-Half + 8.0f, Half - 4.0f));
		}
	}
	// Some on what stands near him: the truck, the hab, the capsule, the tanks.
	if (Roll < EliasShare + 0.33f && Nearby.Num() > 0)
	{
		const TWeakObjectPtr<AActor>& Pick = Nearby[FMath::RandRange(0, Nearby.Num() - 1)];
		if (Pick.IsValid())
		{
			FVector Origin, Extent;
			Pick->GetActorBounds(true, Origin, Extent);
			return Origin + FVector(FMath::FRandRange(-0.8f, 0.8f) * Extent.X, FMath::FRandRange(-0.8f, 0.8f) * Extent.Y, FMath::FRandRange(-0.6f, 0.8f) * Extent.Z);
		}
	}
	// Most of them on the ground around him.
	FVector At = Centre + FRotator(0.0f, FMath::FRandRange(0.0f, 360.0f), 0.0f).Vector() * FMath::FRandRange(250.0f, 2200.0f);
	At.Z = Game ? Game->GroundZ(At) : Centre.Z;
	return At;
}

void AMJStones::Throw(const FVector& Target)
{
	const AMJGameMode* Game = GetWorld()->GetAuthGameMode<AMJGameMode>();
	if (!Game || Shapes.Num() == 0)
	{
		return;
	}
	int32 Index = Stones.IndexOfByPredicate([](const FStone& S) { return S.Age < 0.0f; });
	if (Index == INDEX_NONE)
	{
		if (Stones.Num() >= MaxStones)
		{
			return;
		}
		Index = Stones.AddDefaulted();
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(this);
		Mesh->SetMobility(EComponentMobility::Movable);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetCastShadow(false);
		Mesh->SetVisibility(false);
		Mesh->SetupAttachment(RootComponent);
		Mesh->RegisterComponent();
		Meshes.Add(Mesh);
	}
	const FMJWeatherNow& W = Game->WeatherNow();
	// From upwind, but never all from the same side: the gusts swirl, most within 30 degrees of the wind.
	const float Swirl = (FMath::FRand() + FMath::FRand() + FMath::FRand() - 1.5f) * 60.0f;
	const FVector Dir = W.WindDir().RotateAngleAxis(Swirl, FVector::UpVector);
	const float Speed = FMath::FRandRange(1300.0f, 3200.0f) * (0.55f + 0.45f * FMath::Clamp(W.WindKmh / 95.0f, 0.0f, 1.2f));
	FVector Start = Target - Dir * FMath::FRandRange(700.0f, 1600.0f);
	Start.Z = FMath::Max(Target.Z + FMath::FRandRange(-40.0f, 140.0f), Game->GroundZ(Start) + 15.0f);
	const float Flight = FVector::Dist2D(Start, Target) / Speed;
	FStone& S = Stones[Index];
	S.At = Start;
	S.CheckedFrom = Start;
	S.CheckDt = 0.0f;
	S.Velocity = Dir * Speed + FVector(0.0f, 0.0f, (Target.Z - Start.Z) / Flight + 0.5f * MarsG * Flight);
	S.Spin = FRotator(FMath::FRandRange(-900.0f, 900.0f), FMath::FRandRange(-900.0f, 900.0f), FMath::FRandRange(-900.0f, 900.0f));
	S.Size = 3.0f + 12.0f * FMath::Pow(FMath::FRand(), 1.8f); // mostly small, a few big ones
	S.Age = 0.0f;
	S.Bounces = 0;
	const int32 Shape = FMath::RandRange(0, Shapes.Num() - 1);
	UStaticMeshComponent* Mesh = Meshes[Index];
	Mesh->SetStaticMesh(Shapes[Shape]);
	Mesh->SetWorldLocationAndRotation(Start, FRotator(FMath::FRandRange(0.0f, 360.0f), FMath::FRandRange(0.0f, 360.0f), 0.0f));
	Mesh->SetWorldScale3D(FVector(S.Size / ShapeSize[Shape]) * FVector(FMath::FRandRange(0.8f, 1.2f), FMath::FRandRange(0.8f, 1.2f), FMath::FRandRange(0.6f, 1.0f)));
	Mesh->SetVisibility(true);
	++ThrownCount;
}

void AMJStones::Hit(FStone& S, EMJStoneHit Kind, const FVector& Where, const FVector& Normal, float Speed, bool bOnTruck)
{
	++HitCount[(int32)Kind];
	const AMJGameMode* Game = GetWorld()->GetAuthGameMode<AMJGameMode>();
	const AMJPlayerController* PC = Cast<AMJPlayerController>(GetWorld()->GetFirstPlayerController());
	const FSurface& Surface = Surfaces[(int32)Kind];
	const bool bOnElias = Kind == EMJStoneHit::Suit || Kind == EMJStoneHit::Helmet;
	const FVector Ear = PC && PC->PlayerCameraManager ? PC->PlayerCameraManager->GetCameraLocation() : Where;
	const float Size01 = FMath::Clamp((S.Size - 3.0f) / 12.0f, 0.0f, 1.0f);
	// Heard where it lands; a burst never turns into a rattle; far away it is lost in the wind. A hit on Elias is always heard.
	UMJAudio* Audio = UMJAudio::Get(this);
	if (Audio && (bOnElias || (SoundBudget >= 1.0f && FVector::Dist(Ear, Where) < 4500.0f)))
	{
		if (!bOnElias) { SoundBudget -= 1.0f; }
		int32& Last = LastVariant[(int32)Kind];
		int32 Variant = FMath::RandRange(1, Surface.Variants);
		if (Variant == Last) { Variant = Variant % Surface.Variants + 1; } // never the same twice in a row
		Last = Variant;
		float Volume = Surface.Gain * FMath::Clamp(Speed / 2800.0f, 0.25f, 1.0f) * FMath::Lerp(0.35f, 1.0f, Size01) * (S.Bounces > 0 ? 0.5f : 1.0f);
		if (bOnTruck && PC && PC->Mode() == EMJPlayerMode::Truck) { Volume *= 0.55f; } // on the cab around him: heard, not felt
		const float Pitch = FMath::Lerp(1.22f, 0.82f, Size01) * FMath::FRandRange(0.94f, 1.06f);
		// On Elias seen from his eyes: in the helmet, through the suit, right at the ear. Seen from behind: a hit out there like any other.
		const bool bFelt = bOnElias && PC && !PC->ThirdPerson();
		Audio->PlayAt(FName(*FString::Printf(TEXT("A_Stone_%s_%d"), Surface.Name, Variant)), Where, Volume, Pitch, bFelt ? EMJBus::Breath : EMJBus::Sfx, bFelt ? 600.0f : 3500.0f);
	}
	// A little dust where it lands on the ground.
	if (Game && Game->Effects() && (Kind == EMJStoneHit::Sand || Kind == EMJStoneHit::Rock))
	{
		Game->Effects()->Puff(Where + Normal * 5.0f, Normal * 40.0f + Game->WeatherNow().WindDir() * 150.0f, 0.7f, 8.0f + S.Size, 30.0f + 3.0f * S.Size, 0.25f);
	}
	// Bounce off, losing most of its speed; a stone that has nearly stopped is gone.
	S.Velocity = (S.Velocity - 2.0f * FVector::DotProduct(S.Velocity, Normal) * Normal) * Surface.Bounce + FMath::VRand() * Speed * 0.12f;
	S.At = Where + Normal * (0.5f * S.Size + 1.0f);
	S.CheckedFrom = S.At;
	S.CheckDt = 0.0f;
	++S.Bounces;
	if (S.Bounces >= 3 || S.Velocity.Size() < 250.0f) { S.Age = -1.0f; }
}

void AMJStones::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const float Dt = FMath::Min(DeltaSeconds, 0.05f);
	AMJGameMode* Game = GetWorld()->GetAuthGameMode<AMJGameMode>();
	const AMJPlayerController* PC = Cast<AMJPlayerController>(GetWorld()->GetFirstPlayerController());
	if (!Game || !PC || !PC->PlayerCameraManager)
	{
		return;
	}
	const bool bPlaying = Game->App() == EMJApp::Playing;
	const FVector Centre = PC->PlayerCameraManager->GetCameraLocation();
	const bool bOut = OutInIt(PC);
	Time += Dt;
	SoundBudget = FMath::Min(SoundBudget + 12.0f * Dt, 6.0f);

	// How much the wind carries (Prophete, 13 Nov.): nothing while it only picks up; the first stones once it blows hard,
	// then more and more, fast: an exponential, up to the full storm (the rate he heard as right).
	const float Lift = FMath::Clamp((Game->StormAmount() - StonesFrom) / (1.0f - StonesFrom), 0.0f, 1.0f);
	// The black storm of the evacuation (24b) carries twice as many.
	const float Strength = (FMath::Exp(StonesCurve * Lift) - 1.0f) / (FMath::Exp(StonesCurve) - 1.0f) * (1.0f + Game->WeatherNow().Fury);
	// Gusts: two slow waves (about 40 s and 11 s), so no two minutes are alike; the lulls go almost quiet.
	const float Slow = 0.5f + 0.5f * FMath::PerlinNoise1D(Time / 38.0f);
	const float Quick = 0.5f + 0.5f * FMath::PerlinNoise1D(Time / 11.0f + 17.3f);
	const float Gust = FMath::Clamp(FMath::Pow(0.65f * Slow + 0.35f * Quick, 1.8f) * 1.9f, 0.05f, 1.3f);
	// Now and then a flurry: a few seconds of many.
	if (FlurryLeft > 0.0f) { FlurryLeft -= Dt; }
	else if (Strength > 0.3f && FMath::FRand() < Dt * Strength / 18.0f) { FlurryLeft = FMath::FRandRange(1.2f, 3.0f); }
	LastRate = bPlaying ? Strength * Gust * (FlurryLeft > 0.0f ? 3.0f : 1.0f) : 0.0f;

	// What stands near him, looked up now and then.
	NearbyClock -= Dt;
	if (NearbyClock <= 0.0f)
	{
		NearbyClock = 2.0f;
		Nearby.Reset();
		TArray<FOverlapResult> Found;
		FCollisionObjectQueryParams Types;
		Types.AddObjectTypesToQuery(ECC_WorldStatic);
		Types.AddObjectTypesToQuery(ECC_WorldDynamic);
		Types.AddObjectTypesToQuery(ECC_PhysicsBody);
		Types.AddObjectTypesToQuery(ECC_Vehicle);
		Types.AddObjectTypesToQuery(ECC_Pawn);
		GetWorld()->OverlapMultiByObjectType(Found, Centre, FQuat::Identity, Types, FCollisionShape::MakeSphere(3500.0f));
		for (const FOverlapResult& O : Found)
		{
			AActor* A = O.GetActor();
			if (A && (A->IsA<AMJThing>() || A->IsA<AMJTruck>()) && !A->IsHidden()) { Nearby.AddUnique(A); }
		}
	}

	if (bPlaying)
	{
		Owed += LastRate * StonesPerSecond * Dt; // up to about ten stones a second around him in a full gust
		while (Owed >= 1.0f)
		{
			Owed -= 1.0f;
			bool bAtElias = false;
			const FVector Target = PickTarget(Centre, bAtElias);
			Throw(Target);
		}
	}

	// Flight: Mars gravity, the first thing in the way.
	const ACharacter* Body = bOut ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
	FCollisionObjectQueryParams Types;
	Types.AddObjectTypesToQuery(ECC_WorldStatic);
	Types.AddObjectTypesToQuery(ECC_WorldDynamic);
	Types.AddObjectTypesToQuery(ECC_PhysicsBody);
	Types.AddObjectTypesToQuery(ECC_Vehicle);
	Types.AddObjectTypesToQuery(ECC_Pawn);
	FCollisionQueryParams Params(SCENE_QUERY_STAT(MJStones), false, this);
	if (PC->GetPawn()) { Params.AddIgnoredActor(PC->GetPawn()); }
	for (int32 i = 0; i < Stones.Num(); ++i)
	{
		FStone& S = Stones[i];
		if (S.Age < 0.0f)
		{
			continue;
		}
		S.Age += Dt;
		const FVector Flown = S.At + S.Velocity * Dt;
		S.Velocity.Z -= MarsG * Dt;
		const float Speed = S.Velocity.Size();
		// The stone flies on every frame; what it meets is looked up at CheckHz only, over the stretch flown since the last look.
		S.At = Flown;
		S.CheckDt += Dt;
		bool bHit = false;
		const bool bCheck = S.CheckDt >= 1.0f / CheckHz;
		const FVector From = S.CheckedFrom;
		const FVector To = Flown;
		if (bCheck) { S.CheckedFrom = Flown; S.CheckDt = 0.0f; }
		// Elias first: his capsule, boots to helmet.
		if (bCheck && Body)
		{
			const UCapsuleComponent* Capsule = Body->GetCapsuleComponent();
			const float Half = Capsule->GetScaledCapsuleHalfHeight(), Radius = Capsule->GetScaledCapsuleRadius();
			const FVector C = Capsule->GetComponentLocation();
			const FVector Up = FVector::UpVector * (Half - Radius);
			FVector OnPath, OnBody;
			FMath::SegmentDistToSegmentSafe(From, To, C - Up, C + Up, OnPath, OnBody);
			if (FVector::Dist(OnPath, OnBody) < Radius + 0.5f * S.Size)
			{
				const FVector Normal = (OnPath - OnBody).GetSafeNormal(UE_SMALL_NUMBER, -S.Velocity.GetSafeNormal());
				const bool bHead = OnPath.Z > C.Z + Half - 38.0f;
				Hit(S, bHead ? EMJStoneHit::Helmet : EMJStoneHit::Suit, OnBody + Normal * Radius, Normal, Speed, false);
				bHit = true;
			}
		}
		if (bCheck && !bHit)
		{
			FHitResult Contact;
			if (GetWorld()->LineTraceSingleByObjectType(Contact, From, To, Types, Params))
			{
				const AActor* A = Contact.GetActor();
				const bool bTruck = A && A->IsA<AMJTruck>();
				const EMJStoneHit Kind = Game->IsGround(A) ? EMJStoneHit::Sand : ((bTruck || (A && A->IsA<AMJThing>())) ? EMJStoneHit::Metal : EMJStoneHit::Rock);
				Hit(S, Kind, Contact.ImpactPoint, Contact.ImpactNormal, Speed, bTruck);
				bHit = true;
			}
		}
		if (S.Age > 4.0f) { S.Age = -1.0f; }
		UStaticMeshComponent* Mesh = Meshes[i];
		if (S.Age < 0.0f)
		{
			Mesh->SetVisibility(false);
			continue;
		}
		Mesh->SetWorldLocationAndRotation(S.At, Mesh->GetComponentRotation() + S.Spin * Dt);
	}
}
