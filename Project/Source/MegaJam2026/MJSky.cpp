// Time of day, sky and weather. One minute of play is one hour on the site. Part of AMJGameMode.
#include "MJGameMode.h"
#include "MJCore.h"
#include "MJAudio.h"
#include "MJPlayer.h"
#include "MJUserSettings.h"
#include "MJWorld.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

// The sun's path (brief 3.2 point 17): a cosine around noon raised above the horizon, so it rises at 3, sets at 21
// and dips only 10 degrees below at midnight. About 18 minutes of day for 6 of night, and a twilight more than twice
// as long as on the old 6-to-18 sun (it crosses the horizon at about 6 degrees an hour, not 15).
namespace MJSun
{
	constexpr float Swing = 34.0f, Lift = 24.0f; // noon 58, midnight -10; the horizon at cos = -Lift / Swing, 9 h from noon

	float Elevation(float Hour)
	{
		return Lift + Swing * FMath::Cos((Hour - 12.0f) / 12.0f * PI);
	}

	float Azimuth(float Hour)
	{
		return 62.0f + (Hour - 12.0f) * 15.0f;
	}
}

namespace
{
	float SunElevation(float Hour) { return MJSun::Elevation(Hour); }

	/** 0 at night .. 1 in full day, from the sun's height: the light comes up over the first degrees. */
	float Daylight(float Elevation)
	{
		return FMath::Clamp((Elevation + 2.0f) / 14.0f, 0.0f, 1.0f);
	}

	/** When the storm of a sol begins (local hour). Always in the afternoon, never at night. */
	float StormHour(int32 Sol)
	{
		return 13.2f + 2.4f * FMath::Frac(FMath::Sin(Sol * 12.9898f) * 43758.5453f + 0.5f);
	}

	const float StormLength = 2.3f;   // hours
	const float WarningLead = 1.0f;
	const float ClearingLength = 0.6f;

	/** What the clock says the weather is: calm nights and mornings, wind from late morning, the afternoon storm. */
	EMJWeather WeatherByClock(float Hour, int32 Sol)
	{
		const float Start = StormHour(Sol);
		if (Hour >= Start - WarningLead && Hour < Start) { return EMJWeather::Approaching; }
		if (Hour >= Start && Hour < Start + StormLength) { return EMJWeather::Storm; }
		if (Hour >= Start + StormLength && Hour < Start + StormLength + ClearingLength) { return EMJWeather::After; }
		if (Hour >= 10.5f && Hour < Start - WarningLead) { return EMJWeather::Windy; }
		return EMJWeather::Calm;
	}

	/** Wind (0..1), km/h and dust (0..1) each state settles to. */
	void WeatherTargets(EMJWeather State, float& Wind, float& Kmh, float& Dust)
	{
		switch (State)
		{
		case EMJWeather::Windy:       Wind = 0.4f;  Kmh = 40.0f; Dust = 0.06f; break;
		case EMJWeather::Approaching: Wind = 0.6f;  Kmh = 60.0f; Dust = 0.14f; break;
		case EMJWeather::Storm:       Wind = 1.0f;  Kmh = 95.0f; Dust = 1.0f;  break;
		case EMJWeather::After:       Wind = 0.35f; Kmh = 35.0f; Dust = 0.35f; break;
		default:                      Wind = 0.12f; Kmh = 12.0f; Dust = 0.0f;  break;
		}
	}

	// Development: mj.Weather <0..4> holds a state (Calm, Windy, Approaching, Storm, After); mj.Weather -1 gives it back to the clock.
	FAutoConsoleCommandWithWorldAndArgs GWeatherCommand(
		TEXT("mj.Weather"),
		TEXT("Hold a weather state: 0 Calm, 1 Windy, 2 Approaching, 3 Storm, 4 After; -1 back to the clock."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			AMJGameMode* Game = World ? World->GetAuthGameMode<AMJGameMode>() : nullptr;
			if (Game && Args.Num() > 0) { Game->ForceWeather(FCString::Atoi(*Args[0])); }
		}));

	// Development: mj.Hour <0..24> sets the local hour (night in the cab for the windscreen, brief 3.2 point 6); the clock runs on from there.
	FAutoConsoleCommandWithWorldAndArgs GHourCommand(
		TEXT("mj.Hour"),
		TEXT("Set the local hour, 0..24 (the clock runs on from there)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			AMJGameMode* Game = World ? World->GetAuthGameMode<AMJGameMode>() : nullptr;
			if (Game && Game->Mission && Args.Num() > 0)
			{
				Game->Mission->Facts.Hour = FMath::Fmod(FMath::Max(FCString::Atof(*Args[0]), 0.0f), 24.0f);
				UE_LOG(LogMJ, Log, TEXT("Hour set: %.2f"), Game->Mission->Facts.Hour);
			}
		}));

	FAutoConsoleCommandWithWorldAndArgs GSolCommand(
		TEXT("mj.Sol"),
		TEXT("Set the sol (site day, 1 at a new game)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			AMJGameMode* Game = World ? World->GetAuthGameMode<AMJGameMode>() : nullptr;
			if (Game && Game->Mission && Args.Num() > 0)
			{
				Game->Mission->Facts.Sol = FMath::Max(FCString::Atoi(*Args[0]), 1);
				UE_LOG(LogMJ, Log, TEXT("Sol set: %d"), Game->Mission->Facts.Sol);
			}
		}));

	// Development: mj.Depart fills the return ship and lifts off at once, to look at the lift-off and the report in PIE.
	FAutoConsoleCommandWithWorldAndArgs GDepartCommand(
		TEXT("mj.Depart"),
		TEXT("In a game: fill the return ship and lift off at once (development)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			AMJGameMode* Game = World ? World->GetAuthGameMode<AMJGameMode>() : nullptr;
			if (Game && Game->Mission && Game->App() == EMJApp::Playing)
			{
				Game->Mission->Facts.ShipFuel = MJIds::ShipTank;
				Game->Mission->Facts.bRefuelled = true;
				UE_LOG(LogMJ, Log, TEXT("Depart from the console"));
				Game->Depart();
			}
		}));

	// Development: mj.Cab starts a new game from the main menu, or, in a game, puts Elias at the wheel of the ready truck.
	FAutoConsoleCommandWithWorldAndArgs GCabCommand(
		TEXT("mj.Cab"),
		TEXT("From the main menu: a new game (mj.Cab <0..2> picks the mode first). In a game: at the wheel of the ready truck."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			AMJGameMode* Game = World ? World->GetAuthGameMode<AMJGameMode>() : nullptr;
			if (!Game) { return; }
			if (Game->App() == EMJApp::MainMenu)
			{
				UMJUserSettings* Settings = UMJUserSettings::Get();
				if (Settings && Args.Num() > 0) { Settings->Difficulty = FMath::Clamp(FCString::Atoi(*Args[0]), 0, 2); }
				Game->NewGame();
				return;
			}
			AMJPlayerController* PC = Cast<AMJPlayerController>(World->GetFirstPlayerController());
			if (Game->App() == EMJApp::Playing && PC && Game->GetTruck() && Game->Mission)
			{
				Game->Mission->Facts.bTruckReady = true;
				PC->SetComp(EMJCompState::Closed);
				Game->GetTruck()->SetState(EMJTruckState::Ready);
				PC->EnterTruck(Game->GetTruck());
				UE_LOG(LogMJ, Log, TEXT("At the wheel (mj.Cab)"));
			}
		}));
}

namespace MJStormTable
{
	struct FBurst
	{
		int32 Sol = 1;
		float Hour = 13.5f;
		float WarningLead = 1.0f;
		float Length = 2.3f;
		float Clearing = 0.6f;
		float Intensity = 1.0f;
		float Speed = 1.0f;
		float Fury = 0.0f;
		float FuryFrom = 0.5f;
	};

	struct FMode
	{
		int32 Mode = 1;
		float StormDrain = 2.5f;
		float SuitAlarmS = 180.0f;
		float SuitLeakS = 330.0f;
		TArray<FBurst> Storms;
	};

	struct FLook
	{
		EMJWeather Weather = EMJWeather::Calm;
		float Intensity = 1.0f;
		float Speed = 1.0f;
		float Fury = 0.0f;
		float WarnT = 0.0f;
	};

	TArray<FMode> Modes;
	bool bLoaded = false;
	float WarnT = 0.0f;

	FBurst MakeBurst(int32 Sol, float Hour, float InWarningLead, float Length, float Clearing, float Intensity, float Speed, float Fury, float FuryFrom)
	{
		FBurst Burst;
		Burst.Sol = Sol;
		Burst.Hour = Hour;
		Burst.WarningLead = InWarningLead;
		Burst.Length = Length;
		Burst.Clearing = Clearing;
		Burst.Intensity = Intensity;
		Burst.Speed = Speed;
		Burst.Fury = Fury;
		Burst.FuryFrom = FuryFrom;
		return Burst;
	}

	FMode DefaultMode(int32 Mode)
	{
		FMode Row;
		Row.Mode = Mode;
		if (Mode <= 0)
		{
			Row.Mode = 0;
			Row.StormDrain = 2.2f;
			Row.SuitAlarmS = 180.0f;
			Row.SuitLeakS = 330.0f;
			Row.Storms.Add(MakeBurst(4, 13.5f, 2.5f, 6.5f, 1.0f, 0.75f, 0.7f, 0.0f, 0.23f));
			Row.Storms.Add(MakeBurst(6, 13.5f, 2.5f, 6.5f, 1.0f, 0.45f, 0.7f, 0.0f, 0.5f));
		}
		else if (Mode == 1)
		{
			Row.StormDrain = 3.0f;
			Row.SuitAlarmS = 120.0f;
			Row.SuitLeakS = 240.0f;
			Row.Storms.Add(MakeBurst(2, 13.0f, 3.0f, 6.0f, 1.0f, 0.9f, 1.0f, 0.35f, 0.25f));
			Row.Storms.Add(MakeBurst(4, 13.0f, 3.0f, 6.0f, 1.0f, 0.5f, 1.0f, 0.0f, 0.5f));
		}
		else
		{
			Row.Mode = 2;
			Row.StormDrain = 4.0f;
			Row.SuitAlarmS = 90.0f;
			Row.SuitLeakS = 180.0f;
			Row.Storms.Add(MakeBurst(1, 10.5f, 3.0f, 11.5f, 1.0f, 1.0f, 1.4f, 1.0f, 0.217f));
			Row.Storms.Add(MakeBurst(3, 13.5f, 2.5f, 4.5f, 1.0f, 0.55f, 1.2f, 0.0f, 0.5f));
		}
		return Row;
	}

	FBurst ReadBurst(const TSharedPtr<FJsonObject>& Obj)
	{
		FBurst Burst = MakeBurst(1, 13.5f, 1.0f, 2.3f, 0.6f, 1.0f, 1.0f, 0.0f, 0.5f);
		if (!Obj.IsValid()) { return Burst; }
		double Number = 0.0;
		if (Obj->TryGetNumberField(TEXT("sol"), Number)) { Burst.Sol = static_cast<int32>(Number); }
		if (Obj->TryGetNumberField(TEXT("hour"), Number)) { Burst.Hour = static_cast<float>(Number); }
		if (Obj->TryGetNumberField(TEXT("warningLead"), Number)) { Burst.WarningLead = static_cast<float>(Number); }
		if (Obj->TryGetNumberField(TEXT("length"), Number)) { Burst.Length = static_cast<float>(Number); }
		if (Obj->TryGetNumberField(TEXT("clearing"), Number)) { Burst.Clearing = static_cast<float>(Number); }
		if (Obj->TryGetNumberField(TEXT("intensity"), Number)) { Burst.Intensity = static_cast<float>(Number); }
		if (Obj->TryGetNumberField(TEXT("speed"), Number)) { Burst.Speed = static_cast<float>(Number); }
		if (Obj->TryGetNumberField(TEXT("fury"), Number)) { Burst.Fury = static_cast<float>(Number); }
		if (Obj->TryGetNumberField(TEXT("furyFrom"), Number)) { Burst.FuryFrom = static_cast<float>(Number); }
		return Burst;
	}

	void Load()
	{
		if (bLoaded) { return; }
		bLoaded = true;
		Modes.Reset();
		Modes.Add(DefaultMode(0));
		Modes.Add(DefaultMode(1));
		Modes.Add(DefaultMode(2));
		const TSharedPtr<FJsonObject> Root = MJ::ReadJsonFile(MJ::DataDir() / TEXT("Storm.json"));
		if (!Root.IsValid())
		{
			UE_LOG(LogMJ, Warning, TEXT("Storm: Content/Data/Storm.json was not read, using baked table"));
			return;
		}
		const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
		if (!Root->TryGetArrayField(TEXT("modes"), Rows) || !Rows) { return; }
		for (const TSharedPtr<FJsonValue>& Value : *Rows)
		{
			const TSharedPtr<FJsonObject> Obj = Value.IsValid() ? Value->AsObject() : nullptr;
			if (!Obj.IsValid()) { continue; }
			double ModeNumber = 1.0;
			Obj->TryGetNumberField(TEXT("mode"), ModeNumber);
			const int32 Index = FMath::Clamp(static_cast<int32>(ModeNumber), 0, 2);
			FMode Row = DefaultMode(Index);
			double Number = 0.0;
			if (Obj->TryGetNumberField(TEXT("stormDrain"), Number)) { Row.StormDrain = static_cast<float>(Number); }
			if (Obj->TryGetNumberField(TEXT("suitAlarmSeconds"), Number)) { Row.SuitAlarmS = static_cast<float>(Number); }
			if (Obj->TryGetNumberField(TEXT("suitLeakSeconds"), Number)) { Row.SuitLeakS = static_cast<float>(Number); }
			const TArray<TSharedPtr<FJsonValue>>* Storms = nullptr;
			if (Obj->TryGetArrayField(TEXT("storms"), Storms) && Storms)
			{
				Row.Storms.Reset();
				for (const TSharedPtr<FJsonValue>& StormValue : *Storms)
				{
					const TSharedPtr<FJsonObject> BurstObj = StormValue.IsValid() ? StormValue->AsObject() : nullptr;
					if (BurstObj.IsValid()) { Row.Storms.Add(ReadBurst(BurstObj)); }
				}
			}
			Modes[Index] = Row;
		}
		for (const FMode& Row : Modes)
		{
			for (const FBurst& Burst : Row.Storms)
			{
				UE_LOG(LogMJ, Log, TEXT("Storm table: mode %d sol %d hour %.2f intensity %.2f speed %.2f fury %.2f drain %.2f alarm %.0fs leak %.0fs"),
					Row.Mode, Burst.Sol, Burst.Hour, Burst.Intensity, Burst.Speed, Burst.Fury, Row.StormDrain, Row.SuitAlarmS, Row.SuitLeakS);
			}
		}
	}

	const FMode& RowFor(int32 Mode)
	{
		Load();
		return Modes[FMath::Clamp(Mode, 0, 2)];
	}

	FLook Lookup(int32 Mode, int32 Sol, float Hour)
	{
		const FMode& Row = RowFor(Mode);
		FLook Look;
		if (Row.Storms.Num() == 0)
		{
			EMJWeather ByClock = WeatherByClock(Hour, Sol);
			if (Mode == 0 && (ByClock == EMJWeather::Approaching || ByClock == EMJWeather::Storm || ByClock == EMJWeather::After))
			{
				ByClock = EMJWeather::Windy;
			}
			Look.Weather = ByClock;
			return Look;
		}
		const float AbsNow = static_cast<float>(Sol) * 24.0f + Hour;
		for (const FBurst& Burst : Row.Storms)
		{
			const float StormAt = static_cast<float>(Burst.Sol) * 24.0f + Burst.Hour;
			const float WarnAt = StormAt - Burst.WarningLead;
			const float EndAt = StormAt + Burst.Length;
			const float AfterAt = EndAt + Burst.Clearing;
			if (AbsNow >= WarnAt && AbsNow < StormAt)
			{
				Look.Weather = EMJWeather::Approaching;
				Look.Intensity = Burst.Intensity;
				Look.Speed = Burst.Speed;
				Look.WarnT = Burst.WarningLead > 0.01f ? (AbsNow - WarnAt) / Burst.WarningLead : 1.0f;
				return Look;
			}
			if (AbsNow >= StormAt && AbsNow < EndAt)
			{
				Look.Weather = EMJWeather::Storm;
				Look.Intensity = Burst.Intensity;
				Look.Speed = Burst.Speed;
				const float Into = Burst.Length > 0.01f ? (AbsNow - StormAt) / Burst.Length : 1.0f;
				Look.Fury = Into >= Burst.FuryFrom ? Burst.Fury : 0.0f;
				Look.WarnT = 1.0f;
				return Look;
			}
			if (AbsNow >= EndAt && AbsNow < AfterAt)
			{
				Look.Weather = EMJWeather::After;
				Look.Intensity = Burst.Intensity;
				Look.Speed = Burst.Speed;
				return Look;
			}
		}
		if (Hour >= 10.5f && Hour < 20.83f)
		{
			Look.Weather = EMJWeather::Windy;
		}
		return Look;
	}
}

void AMJGameMode::ForceWeather(int32 State, float Hours)
{
	ForcedWeather = FMath::Clamp(State, -1, (int32)EMJWeather::After);
	ForcedHours = ForcedWeather >= 0 ? Hours : 0.0f;
	UE_LOG(LogMJ, Log, TEXT("Weather held: %d (%s)"), ForcedWeather, Hours > 0.0f ? *FString::Printf(TEXT("%.1f h"), Hours) : TEXT("until released"));
}

float AMJGameMode::Sunlight() const
{
	return Daylight(SunElevation(Mission ? Mission->Facts.Hour : 9.0f)) * (1.0f - 0.78f * StormNow);
}

bool AMJGameMode::IsDark() const
{
	return Sunlight() < 0.22f;
}

bool AMJGameMode::SleepHours() const
{
	// Section 27, Prophete's choice (14 nov.): sleep follows the sun. Dark by the sun alone (a storm's gloom is not night),
	// so from about 20 h 50 to the sunrise near 3 h 10; Garf's alarm comes as the sun is back over the horizon.
	return Daylight(SunElevation(Mission ? Mission->Facts.Hour : 12.0f)) < 0.22f;
}

namespace
{
	float GEvacMinutes = MJIds::EvacMinutes;
	// Development: mj.EvacMinutes <m> sets the countdown of the game under way, and the length of the next one.
	FAutoConsoleCommandWithWorldAndArgs GEvacCommand(
		TEXT("mj.EvacMinutes"),
		TEXT("Evacuation countdown, in minutes: sets the game under way (Extreme) and the next new game."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (Args.Num() == 0) { return; }
			GEvacMinutes = FMath::Max(FCString::Atof(*Args[0]), 0.0f);
			AMJGameMode* Game = World ? World->GetAuthGameMode<AMJGameMode>() : nullptr;
			if (Game && Game->Mission && Game->Mission->Facts.Evacuating()) { Game->Mission->Facts.EvacLeft = GEvacMinutes * 60.0f; }
			UE_LOG(LogMJ, Log, TEXT("Evacuation: %.1f min"), GEvacMinutes);
		}));
}

namespace
{
	float GSuitAlarmMinutes = MJIds::SuitAlarmMinutes, GSuitLeakMinutes = MJIds::SuitLeakMinutes;
	// Development: when the suit's alarm and its leak come, in minutes into the countdown (24c).
	FAutoConsoleCommand GSuitAlarmCommand(TEXT("mj.SuitAlarmMinutes"), TEXT("Minutes into the evacuation when the suit's alarm goes off."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args) { if (Args.Num() > 0) { GSuitAlarmMinutes = FCString::Atof(*Args[0]); } }));
	FAutoConsoleCommand GSuitLeakCommand(TEXT("mj.SuitLeakMinutes"), TEXT("Minutes into the evacuation when the suit starts to leak."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args) { if (Args.Num() > 0) { GSuitLeakMinutes = FCString::Atof(*Args[0]); } }));
}

float AMJGameMode::SuitWearMinutes(bool bLeak)
{
	float Minutes = bLeak ? GSuitLeakMinutes : GSuitAlarmMinutes;
	FParse::Value(FCommandLine::Get(), bLeak ? TEXT("MJSuitLeakMinutes=") : TEXT("MJSuitAlarmMinutes="), Minutes);
	return Minutes;
}

void AMJGameMode::BreakWindscreen()
{
	FMJFacts& F = Mission->Facts;
	if (F.bWindscreenBroken)
	{
		return;
	}
	F.bWindscreenBroken = true;
	// From a random angle, straight at the passenger seat.
	const float Angle = FMath::FRandRange(-35.0f, 35.0f);
	UE_LOG(LogMJ, Log, TEXT("Windscreen: broken by a storm rock (%.0f degrees off the nose)"), Angle);
	if (UMJAudio* Audio = UMJAudio::Get(this))
	{
		if (Truck) { Audio->PlayAt(TEXT("A_Glass_Break"), Truck->GetActorLocation() + Truck->GetActorRotation().RotateVector(FVector(250.0f, 50.0f, 60.0f)), 1.0f, 1.0f, EMJBus::Sfx, 4000.0f); }
		else { Audio->Play(TEXT("A_Glass_Break")); }
	}
	Say(TEXT("comp.glass.broken"));
	Event(TEXT("evac_glass"));
}

float AMJGameMode::EvacMinutesSetting()
{
	return GEvacMinutes;
}

FString AMJGameMode::EvacText() const
{
	// P4a / P1.7: no countdown is ever displayed. EvacLeft stays an internal clock.
	return FString();
}

FString AMJGameMode::ClockText() const
{
	const float Hour = Mission->Facts.Hour;
	const int32 H = FMath::FloorToInt(Hour) % 24;
	const int32 M = FMath::FloorToInt(FMath::Frac(Hour) * 60.0f);
	return MJ::TF(TEXT("hud.clock"), { FString::FromInt(Mission->Facts.Sol), FString::Printf(TEXT("%02d:%02d"), H, M) }).ToString();
}

void AMJGameMode::BuildStars()
{
	// Night sky: a dome of small lights far beyond the site, lit only when the sun is down.
	UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	UMaterialInterface* Glow = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Site/Fx/M_Glow.M_Glow"));
	StarDome = GetWorld()->SpawnActor<AActor>(AActor::StaticClass());
	if (!Sphere || !Glow || !StarDome)
	{
		return;
	}
	UInstancedStaticMeshComponent* Stars = NewObject<UInstancedStaticMeshComponent>(StarDome, TEXT("Stars"));
	Stars->SetMobility(EComponentMobility::Movable);
	StarDome->SetRootComponent(Stars);
	Stars->SetStaticMesh(Sphere);
	StarMaterial = UMaterialInstanceDynamic::Create(Glow, this);
	StarMaterial->SetVectorParameterValue(TEXT("Colour"), FLinearColor(0.85f, 0.9f, 1.0f));
	StarMaterial->SetScalarParameterValue(TEXT("Intensity"), 0.0f);
	Stars->SetMaterial(0, StarMaterial);
	Stars->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Stars->SetCastShadow(false);
	// The same exclusion as the dust wall. A field left on a sky mesh is the dragon (see BuildSkyBodies).
	Stars->SetVisibleInRayTracing(false);
	Stars->bAffectDistanceFieldLighting = false;
	Stars->SetAffectDynamicIndirectLighting(false);
	Stars->bHiddenInSceneCapture = true;
	Stars->RegisterComponent();
	FRandomStream Random(2033);
	const float Radius = 900000.0f;
	for (int32 i = 0; i < 1400; ++i)
	{
		// Even over the upper hemisphere: the thin, dry air shows many faint stars and a few bright ones.
		const float Z = Random.FRandRange(0.03f, 1.0f);
		const float Angle = Random.FRandRange(0.0f, 2.0f * PI);
		const float Flat = FMath::Sqrt(1.0f - Z * Z);
		const float Roll = Random.FRand();
		const float Size = Roll < 0.04f ? Random.FRandRange(34.0f, 46.0f) : (Roll < 0.25f ? Random.FRandRange(18.0f, 26.0f) : Random.FRandRange(9.0f, 15.0f));
		Stars->AddInstance(FTransform(FRotator::ZeroRotator, FVector(FMath::Cos(Angle) * Flat, FMath::Sin(Angle) * Flat, Z) * Radius, FVector(Size)));
	}
	Stars->SetVisibility(false);
	BuildSkyBodies();
	BuildDustWall();
}

void AMJGameMode::BuildDustWall()
{
	// Huge soft puffs side by side: from the site, a brown wall rising above the mountains, upwind.
	UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	UMaterialInterface* Dust = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Site/Fx/M_DustWall.M_DustWall"));
	DustWall = GetWorld()->SpawnActor<AActor>(AActor::StaticClass());
	if (!Sphere || !Dust || !DustWall)
	{
		return;
	}
	USceneComponent* Root = NewObject<USceneComponent>(DustWall, TEXT("Root"));
	Root->SetMobility(EComponentMobility::Movable);
	DustWall->SetRootComponent(Root);
	Root->RegisterComponent();
	DustWallMaterial = UMaterialInstanceDynamic::Create(Dust, this);
	DustWallMaterial->SetScalarParameterValue(TEXT("Opacity"), 0.0f);
	DustWallCrownMaterial = UMaterialInstanceDynamic::Create(Dust, this);
	DustWallCrownMaterial->SetScalarParameterValue(TEXT("Opacity"), 0.0f);
	// Pass 0.65b: it read as haze (its colour was the haze's, its puffs few and soft). Now two rows across the wind (local Y),
	// 10 km long: a dense dark foot of wide low puffs, and behind it a crown of towering puffs, lighter where the sun
	// catches them, rising 2 to 3 km (well above the mountains). Local X is the wind (+X toward the site).
	FRandomStream Random(1977);
	auto AddPuff = [&](int32 i, UMaterialInstanceDynamic* Material, const FVector& At, const FVector& Scale)
	{
		UStaticMeshComponent* Puff = NewObject<UStaticMeshComponent>(DustWall, *FString::Printf(TEXT("Wall%d"), i));
		Puff->SetMobility(EComponentMobility::Movable);
		Puff->SetStaticMesh(Sphere);
		Puff->SetMaterial(0, Material);
		Puff->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Puff->SetCastShadow(false);
		// Giant-shadow fix: keep the puffs out of ray tracing, distance-field and indirect lighting and scene captures.
		Puff->SetVisibleInRayTracing(false);
		Puff->bAffectDistanceFieldLighting = false;
		Puff->SetAffectDynamicIndirectLighting(false);
		Puff->bHiddenInSceneCapture = true;
		Puff->SetupAttachment(Root);
		Puff->RegisterComponent();
		Puff->SetRelativeLocation(At);
		Puff->SetRelativeScale3D(Scale);
		DustWallPuffs.Add(Puff);
		DustWallBaseAt.Add(At);
		DustWallBaseScale.Add(Scale);
	};
	// Corrective round: the first wall was so tall (2-3 km at 4 km) that its top sat above the frame, and its few huge soft
	// puffs blended into a smooth gradient. Now its top stands at about 600-1000 m, inside the frame looking upwind (about
	// 15-20 degrees up at 2.5 km, filling the view as it closes in), and a crest of many smaller puffs of mixed sizes and
	// shades gives it a lumpy, billowing top edge against the brighter sky.
	const int32 Foot = 16, Crown = 16, Crest = 40;
	for (int32 i = 0; i < Foot; ++i)
	{
		// The foot: 700-1000 m puffs, middle near the ground, so it sits on the plain like a solid bank (top about 400-550 m).
		const float Along = -500000.0f + 1000000.0f * i / (Foot - 1) + Random.FRandRange(-12000.0f, 12000.0f);
		const float Tall = Random.FRandRange(700.0f, 1000.0f);
		AddPuff(i, DustWallMaterial, FVector(Random.FRandRange(-4000.0f, 4000.0f), Along, Tall * 50.0f * 0.1f),
			FVector(Random.FRandRange(600.0f, 900.0f), Random.FRandRange(1000.0f, 1400.0f), Tall));
	}
	for (int32 i = 0; i < Crown; ++i)
	{
		// The crown: rounded towers just behind the foot (top about 600-850 m).
		const float Along = -480000.0f + 960000.0f * i / (Crown - 1) + Random.FRandRange(-20000.0f, 20000.0f);
		const float Tall = Random.FRandRange(900.0f, 1300.0f);
		AddPuff(Foot + i, DustWallCrownMaterial, FVector(Random.FRandRange(-15000.0f, -5000.0f), Along, Tall * 50.0f * 0.3f),
			FVector(Random.FRandRange(700.0f, 1000.0f), Random.FRandRange(800.0f, 1200.0f), Tall));
	}
	for (int32 i = 0; i < Crest; ++i)
	{
		// The crest: 250-550 m puffs along the top (their tops 600 m to 1.1 km), every third one in the dark shade.
		const float Along = -500000.0f + 1000000.0f * i / (Crest - 1) + Random.FRandRange(-10000.0f, 10000.0f);
		const float Size = Random.FRandRange(250.0f, 550.0f);
		const float Top = Random.FRandRange(55000.0f, 90000.0f);
		AddPuff(Foot + Crown + i, i % 3 == 0 ? DustWallMaterial.Get() : DustWallCrownMaterial.Get(),
			FVector(Random.FRandRange(-10000.0f, 3000.0f), Along, Top - Size * 50.0f),
			FVector(Size * Random.FRandRange(0.8f, 1.2f), Size * Random.FRandRange(1.0f, 1.6f), Size * Random.FRandRange(0.8f, 1.1f)));
	}
	DustWall->SetActorHiddenInGame(true);
}

void AMJGameMode::TickDustWall(float DeltaSeconds)
{
	if (!DustWall || !DustWallMaterial)
	{
		return;
	}
	// It comes in over the warning lead, stands at the site when the storm breaks, then is the storm.
	// Progress comes from Storm.json (WarnT), not the evacuation countdown (P4a).
	if (WeatherState == EMJWeather::Approaching)
	{
		if (MJStormTable::WarnT > 0.0f) { DustWallT = FMath::Clamp(MJStormTable::WarnT, 0.0f, 1.0f); }
		else { DustWallT = FMath::Min(1.0f, DustWallT + DeltaSeconds / 60.0f); }
	}
	else if (WeatherState == EMJWeather::Storm) { DustWallT = 1.0f; }
	else { DustWallT = FMath::Max(0.0f, DustWallT - DeltaSeconds / 20.0f); }
	const float Hour = Mission ? Mission->Facts.Hour : 12.0f;
	const float Day = Daylight(SunElevation(Hour));
	// Pass 0.65b: fully opaque in its middle (the puffs' soft edges still blend), until the storm swallows it.
	const float Opacity = FMath::Clamp(DustWallT * 3.0f, 0.0f, 1.0f) * (1.0f - StormNow);
	DustWall->SetActorHiddenInGame(Opacity < 0.01f);
	if (Opacity < 0.01f)
	{
		return;
	}
	const FVector Wind = WeatherValues.WindDir();
	// Brief 3.3, section 18: it stayed behind the mountains and read as dark clouds. The cause is the geometry: the mountains
	// rise from about 495 m out (Outils/Terrain/make_heightmap.py) and the landscape ends near 1 km, so a wall standing at
	// 1.3-3.7 km had its foot hidden behind the range for the whole first three minutes. Now it starts at 1.7 km (1.2 km at
	// Extreme's first second, T 0.35: towering over the range), comes down over the mountain foot (about 750 m at 1:30)
	// and crosses the plain to 300 m when the storm breaks: a wall you watch arrive, in front of the mountains.
	const float Distance = FMath::Lerp(170000.0f, 30000.0f, DustWallT);
	const FVector Player = PlayerLocation();
	DustWall->SetActorLocationAndRotation(FVector(Player.X, Player.Y, GroundZ(Player)) - Wind * Distance, Wind.Rotation());
	// It billows: each puff swells, rises and slides along the wall on its own slow beat (game time, so x10 in the test).
	const float Now = GetWorld()->GetTimeSeconds();
	for (int32 i = 0; i < DustWallPuffs.Num() && i < DustWallBaseAt.Num(); ++i)
	{
		const float Phase = i * 1.73f;
		const FVector& At = DustWallBaseAt[i];
		const FVector& Scale = DustWallBaseScale[i];
		const float Swell = 1.0f + 0.09f * FMath::Sin(Now * 0.45f + Phase) + 0.04f * FMath::Sin(Now * 1.1f + Phase * 2.1f);
		const FVector Move(0.03f * Scale.X * 50.0f * FMath::Sin(Now * 0.3f + Phase * 0.7f),
			0.05f * Scale.Y * 50.0f * FMath::Sin(Now * 0.22f + Phase),
			0.06f * Scale.Z * 50.0f * FMath::Sin(Now * 0.37f + Phase * 1.3f));
		DustWallPuffs[i]->SetRelativeLocationAndRotation(At + Move, FRotator::ZeroRotator);
		DustWallPuffs[i]->SetRelativeScale3D(FVector(Scale.X * Swell, Scale.Y * (2.0f - Swell), Scale.Z * Swell));
	}
	// Dark ochre, clearly darker than the haze behind it (it used to be the haze's own colour, so it read as haze).
	const float Lit = (0.06f + 0.94f * Day) * (1.0f - 0.85f * WeatherValues.Fury);
	DustWallMaterial->SetScalarParameterValue(TEXT("Opacity"), Opacity);
	DustWallMaterial->SetVectorParameterValue(TEXT("Colour"), FLinearColor(0.16f, 0.085f, 0.04f) * Lit);
	if (DustWallCrownMaterial)
	{
		DustWallCrownMaterial->SetScalarParameterValue(TEXT("Opacity"), Opacity);
		DustWallCrownMaterial->SetVectorParameterValue(TEXT("Colour"), FLinearColor(0.28f, 0.15f, 0.065f) * Lit);
	}
	static float LogClock = 0.0f;
	LogClock += DeltaSeconds;
	if (LogClock > 5.0f) { LogClock = 0.0f; UE_LOG(LogMJ, Verbose, TEXT("Dust wall: %.0f m upwind, opacity %.2f, at %s"), Distance / 100.0f, Opacity, *DustWall->GetActorLocation().ToCompactString()); }
}

namespace
{
	/** A direction from an azimuth (0 north, 90 east) and an elevation, in degrees. */
	FVector SkyDir(float Azimuth, float Elevation)
	{
		const float A = FMath::DegreesToRadians(Azimuth), E = FMath::DegreesToRadians(Elevation);
		return FVector(FMath::Cos(E) * FMath::Cos(A), FMath::Cos(E) * FMath::Sin(A), FMath::Sin(E));
	}
}

namespace MJCloud
{
	// Storm-only shadows (P2.5). A few spheres, not one lumpy mesh. The field stays off.
	constexpr int32 Count = 7, Seed = 335;
	constexpr float ShowAt = 0.12f;
	constexpr float RingMin = 6000.0f, RingMax = 18000.0f;
	constexpr float AltMin = 18000.0f, AltMax = 32000.0f;
	constexpr float ScaleMin = 40.0f, ScaleMax = 80.0f;
	constexpr float DriftReach = 8000.0f, DriftRate = 0.12f;
}

void AMJGameMode::BuildSkyBodies()
{
	UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	UStaticMesh* Rock = FindMesh(TEXT("SM_Rock_B"));
	UMaterialInterface* Glow = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Site/Fx/M_Glow.M_Glow"));
	SkyBodies = GetWorld()->SpawnActor<AActor>(AActor::StaticClass());
	if (!Sphere || !Glow || !SkyBodies)
	{
		return;
	}
	USceneComponent* Root = NewObject<USceneComponent>(SkyBodies, TEXT("Root"));
	Root->SetMobility(EComponentMobility::Movable);
	SkyBodies->SetRootComponent(Root);
	Root->RegisterComponent();
	auto Body = [&](const TCHAR* Name, UStaticMesh* Mesh, const FLinearColor& Colour) -> UStaticMeshComponent*
	{
		UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(SkyBodies, Name);
		C->SetMobility(EComponentMobility::Movable);
		C->SetStaticMesh(Mesh);
		UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(Glow, this);
		M->SetVectorParameterValue(TEXT("Colour"), Colour);
		M->SetScalarParameterValue(TEXT("Intensity"), 0.0f);
		for (int32 i = 0; i < FMath::Max(1, C->GetNumMaterials()); ++i) { C->SetMaterial(i, M); }
		BodyMaterials.Add(M);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetCastShadow(false);
		// Dragon (P2.5), found before this change: Phobos is SM_Rock_B scaled to about 130 m and only
		// SetCastShadow(false). Its distance field stayed on, and until night the mesh sits at the actor
		// origin. A lumpy field under virtual shadow maps reads as a creature on the sand. The dust wall
		// already has this exclusion and hides when the air is calm, so it is not the daylight dragon.
		// (Phobos is also hidden by day, so a shadow in full daylight can still be the truck or the tunneller.)
		C->SetVisibleInRayTracing(false);
		C->bAffectDistanceFieldLighting = false;
		C->SetAffectDynamicIndirectLighting(false);
		C->bHiddenInSceneCapture = true;
		C->SetupAttachment(Root);
		C->RegisterComponent();
		C->SetVisibility(false);
		C->SetWorldLocation(FVector(0.0f, 0.0f, -800000.0f));
		return C;
	};
	// Phobos: a small, lumpy, grey-brown moon (one of the site's rocks, seen from very far).
	Phobos = Body(TEXT("Phobos"), Rock ? Rock : Sphere, FLinearColor(0.75f, 0.68f, 0.6f));
	Deimos = Body(TEXT("Deimos"), Sphere, FLinearColor(1.0f, 0.95f, 0.88f));
	EarthDot = Body(TEXT("Earth"), Sphere, FLinearColor(0.55f, 0.75f, 1.0f));
	for (int32 i = 0; i < 3; ++i) { Satellites.Add(Body(*FString::Printf(TEXT("Satellite%d"), i), Sphere, FLinearColor(1.0f, 1.0f, 0.95f))); }
	if (Rock)
	{
		// Drawn about twice the real size, so its lumpy shape reads (the glow fades at its edges).
		const float Want = 850000.0f * FMath::DegreesToRadians(1.8f) * 0.5f;
		Phobos->SetWorldScale3D(FVector(Want / FMath::Max(1.0f, Rock->GetBounds().SphereRadius)) * FVector(1.0f, 0.8f, 0.7f));
	}
	else
	{
		Phobos->SetWorldScale3D(FVector(36.0f));
	}
	Deimos->SetWorldScale3D(FVector(48.0f));
	EarthDot->SetWorldScale3D(FVector(70.0f));
	for (UStaticMeshComponent* S : Satellites) { S->SetWorldScale3D(FVector(26.0f)); }

	// Storm clouds: a few modest spheres. Hidden, so only their shadow shows, and only while the storm is up.
	// No distance field, so they cannot become another dragon. Numbers are the starting point.
	UMaterialInterface* Opaque = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial"));
	if (Opaque)
	{
		for (int32 i = 0; i < MJCloud::Count; ++i)
		{
			UStaticMeshComponent* Card = NewObject<UStaticMeshComponent>(SkyBodies, *FString::Printf(TEXT("Cloud%d"), i));
			Card->SetMobility(EComponentMobility::Movable);
			Card->SetStaticMesh(Sphere);
			Card->SetMaterial(0, Opaque);
			Card->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Card->SetHiddenInGame(true);
			Card->SetCastHiddenShadow(true);
			Card->SetCastShadow(false);
			Card->SetVisibleInRayTracing(false);
			Card->bAffectDistanceFieldLighting = false;
			Card->SetAffectDynamicIndirectLighting(false);
			Card->ComponentTags.Add(TEXT("MJCloud"));
			Card->SetupAttachment(Root);
			Card->RegisterComponent();
			Card->SetRelativeScale3D(FVector(MJCloud::ScaleMin));
		}
	}
}

void AMJGameMode::ApplySkyBodies(float Hour, float Elevation, float Storm, const FVector& Eye)
{
	if (!SkyBodies || BodyMaterials.Num() < 3 + Satellites.Num())
	{
		return;
	}
	const float Radius = 850000.0f;
	const FVector Base(Eye.X, Eye.Y, 0.0f);
	const float Night = FMath::Clamp((-Elevation - 1.0f) / 9.0f, 0.0f, 1.0f) * (1.0f - Storm);
	auto Show = [&](UStaticMeshComponent* C, int32 Index, const FVector& Dir, float Intensity)
	{
		const bool bOn = Intensity > 0.01f && Dir.Z > 0.01f;
		C->SetVisibility(bOn);
		if (bOn)
		{
			C->SetWorldLocation(Base + Dir * Radius);
			BodyMaterials[Index]->SetScalarParameterValue(TEXT("Intensity"), Intensity);
		}
	};
	// Phobos rises in the west and sets in the east, about four hours across, twice a sol.
	const float PhobosT = FMath::Frac((Hour + (Mission ? Mission->Facts.Sol : 0) * 3.7f) / 11.1f) / 0.38f;
	if (PhobosT <= 1.0f)
	{
		const FVector Dir = SkyDir(270.0f - 180.0f * PhobosT, 4.0f + 40.0f * FMath::Sin(PI * PhobosT));
		Phobos->SetWorldRotation(FRotator(0.0f, 270.0f - 180.0f * PhobosT, 20.0f));
		Show(Phobos, 0, Dir, 10.0f * Night);
	}
	else
	{
		Phobos->SetVisibility(false);
	}
	// Deimos: a bright point that hardly moves in a night.
	Show(Deimos, 1, SkyDir(FMath::Fmod(110.0f + Hour * 4.0f, 360.0f), 34.0f), 70.0f * Night);
	// The Earth: a bright blue-white star near where the sun went down, in the evening (or before it rises).
	const float SunAzimuth = MJSun::Azimuth(Hour) + 180.0f;
	const float EarthElevation = Elevation + 26.0f;
	const float EarthShow = FMath::Clamp((-Elevation - 2.0f) / 4.0f, 0.0f, 1.0f) * FMath::Clamp(EarthElevation / 4.0f, 0.0f, 1.0f) * (1.0f - Storm);
	Show(EarthDot, 2, SkyDir(SunAzimuth + 8.0f, EarthElevation), 160.0f * EarthShow);
	// Relay satellites: lit by the sun high up while the ground is already dark, so only at dusk and dawn.
	const float Lit = FMath::Clamp(1.0f - FMath::Abs(Elevation + 7.0f) / 6.0f, 0.0f, 1.0f) * (1.0f - Storm);
	for (int32 i = 0; i < Satellites.Num(); ++i)
	{
		const float T = FMath::Frac(Hour * 1.4f + i * 0.37f);
		const float Across = 40.0f + i * 70.0f;
		Show(Satellites[i], 3 + i, SkyDir(Across + 150.0f * T, 8.0f + 50.0f * FMath::Sin(PI * T)), 45.0f * Lit);
	}

	// The same moment as the wind and the dust: Storm is StormNow. Calm ground has no cloud shadow.
	const bool bClouds = Storm >= MJCloud::ShowAt;
	const FVector Drift = WeatherValues.WindDir() * (MJCloud::DriftReach * FMath::Sin(GetWorld()->GetTimeSeconds() * MJCloud::DriftRate));
	TArray<UStaticMeshComponent*> Cards;
	SkyBodies->GetComponents(Cards);
	for (UStaticMeshComponent* Card : Cards)
	{
		if (!Card || !Card->ComponentHasTag(TEXT("MJCloud"))) { continue; }
		const FString Name = Card->GetName();
		const int32 Index = Name.StartsWith(TEXT("Cloud")) ? FCString::Atoi(*Name.RightChop(5)) : 0;
		FRandomStream Random(MJCloud::Seed + Index * 17);
		const float Ang = Index * 2.0f * PI / MJCloud::Count;
		const float Ring = Random.FRandRange(MJCloud::RingMin, MJCloud::RingMax);
		const float Alt = Random.FRandRange(MJCloud::AltMin, MJCloud::AltMax);
		const float Scale = Random.FRandRange(MJCloud::ScaleMin, MJCloud::ScaleMax);
		Card->SetWorldLocation(FVector(Eye.X, Eye.Y, Eye.Z) + FVector(FMath::Cos(Ang) * Ring, FMath::Sin(Ang) * Ring, Alt) + Drift);
		Card->SetWorldScale3D(FVector(Scale));
		Card->SetVisibility(true);
		Card->SetCastShadow(bClouds);
		Card->SetHiddenInGame(true);
		Card->SetCastHiddenShadow(true);
	}
}

void AMJGameMode::SetWeather(EMJWeather Next)
{
	if (Next == WeatherState)
	{
		return;
	}
	UE_LOG(LogMJ, Log, TEXT("Weather: %d -> %d"), (int32)WeatherState, (int32)Next);
	const EMJWeather Previous = WeatherState;
	WeatherState = Next;
	switch (Next)
	{
	case EMJWeather::Approaching: Event(TEXT("storm_warning")); Say(TEXT("comp.storm.shelter")); break;
	case EMJWeather::Storm: Event(TEXT("storm")); Say(TEXT("comp.storm.now")); break;
	case EMJWeather::Calm:
	case EMJWeather::Windy: if (Previous == EMJWeather::After) { Event(TEXT("storm_over")); } break;
	default: break;
	}
}

void AMJGameMode::TickSky(float DeltaSeconds)
{
	FMJFacts& F = Mission->Facts;
	const UMJUserSettings* Settings = UMJUserSettings::Get();

	F.PlaySeconds += DeltaSeconds;
	MJStormTable::Load();
	const MJStormTable::FMode& StormRow = MJStormTable::RowFor(F.Mode);
	// Odette's weather bulletin, in every mode (point 23; its words follow the mode): three and a half minutes in, or, in
	// Extreme (pass 0.65), before the storm hits at EvacStormAt, scaled to this game's countdown.
	const float BulletinAt = F.Evacuating() ? MJIds::BulletinSecondsExtreme * F.EvacTotal / (MJIds::EvacMinutes * 60.0f) : MJIds::BulletinSeconds;
	if (F.PlaySeconds >= BulletinAt && F.PlaySeconds - DeltaSeconds < BulletinAt) { Event(TEXT("bulletin")); }

	// Extreme still arms an internal clock (NewGame). P4a: it never ends the game and is never shown.
	if (F.Evacuating() && F.EvacLeft > 0.0f)
	{
		const AMJPlayerController* ClockPc = Player();
		if (!ClockPc || ClockPc->CompState() == EMJCompState::Closed)
		{
			F.EvacLeft = FMath::Max(0.0f, F.EvacLeft - DeltaSeconds);
			if (F.EvacLeft <= 0.0f)
			{
				UE_LOG(LogMJ, Log, TEXT("Evacuation clock elapsed (weather only, the game goes on)"));
			}
		}
	}

	// One minute of play, one hour on the site.
	F.Hour += DeltaSeconds / 60.0f;
	if (F.Hour >= 24.0f)
	{
		F.Hour -= 24.0f;
		++F.Sol;
	}

	// Weather follows the clock, unless a state is held (debug, or a storm at arrival).
	if (ForcedWeather >= 0 && ForcedHours > 0.0f)
	{
		ForcedHours -= DeltaSeconds / 60.0f;
		if (ForcedHours <= 0.0f) { ForceWeather(-1); }
	}
	const MJStormTable::FLook Look = MJStormTable::Lookup(F.Mode, F.Sol, F.Hour);
	MJStormTable::WarnT = Look.WarnT;
	const float FuryTarget = Look.Fury;
	const float StormSpeed = FMath::Max(Look.Speed, 0.1f);
	const float StormIntensity = FMath::Clamp(Look.Intensity, 0.1f, 1.5f);
	SetWeather(ForcedWeather >= 0 ? (EMJWeather)ForcedWeather : Look.Weather);
	const int32 Stage = WeatherState == EMJWeather::Storm ? (FuryTarget >= MJIds::GlassFuryFrom ? 4 : 3)
		: (WeatherState == EMJWeather::Approaching ? 2 : (WeatherState == EMJWeather::Windy ? 1 : 0));
	if (Stage != EvacStage)
	{
		UE_LOG(LogMJ, Log, TEXT("Storm stage %d (sol %d hour %.2f, intensity %.2f)"), Stage, F.Sol, F.Hour, StormIntensity);
		EvacStage = Stage;
	}
	float WindTarget = 0.0f, KmhTarget = 0.0f, Target = 0.0f;
	WeatherTargets(WeatherState, WindTarget, KmhTarget, Target);
	if (WeatherState == EMJWeather::Approaching || WeatherState == EMJWeather::Storm || WeatherState == EMJWeather::After)
	{
		WindTarget *= StormIntensity;
		KmhTarget *= StormIntensity;
		Target *= StormIntensity;
	}
	StormNow = FMath::FInterpConstantTo(StormNow, Target, DeltaSeconds, 0.06f * StormSpeed);
	FMJWeatherNow& W = WeatherValues;
	W.Wind = FMath::FInterpConstantTo(W.Wind, WindTarget, DeltaSeconds, 0.08f * StormSpeed);
	W.WindKmh = FMath::FInterpConstantTo(W.WindKmh, KmhTarget + 45.0f * W.Fury, DeltaSeconds, 8.0f * StormSpeed);
	W.Dust = StormNow;
	W.Fury = FMath::FInterpConstantTo(W.Fury, FuryTarget, DeltaSeconds, StormSpeed / 12.0f); // pass 0.65b: the black storm falls in 12 s at speed 1
	// Gusts (pass 0.65b): two waves out of step, sharpened, so the dust comes in surges; nothing in clear air.
	const float Wave = 0.5f + 0.5f * (0.6f * FMath::Sin(F.PlaySeconds * 0.9f) + 0.4f * FMath::Sin(F.PlaySeconds * 2.3f + 1.7f));
	W.Gust = FMath::Square(FMath::Clamp(Wave, 0.0f, 1.0f)) * StormNow;
	W.VisibilityM = 4000.0f * FMath::Exp(-3.3f * StormNow) * (1.0f - 0.8f * W.Fury) * (1.0f - 0.45f * W.Gust);
	// Each sol has its prevailing wind; it wanders a little through the day. The storm comes from upwind.
	W.WindYaw = 200.0f + 120.0f * FMath::Frac(FMath::Sin(F.Sol * 78.233f) * 43758.5453f) + 15.0f * FMath::Sin(F.Hour * 0.7f);

	// P4.3: per-mode multiplier from Storm.json. TickSuit (P4b) still calls StormDrain(); that function should return this.
	if (WeatherState == EMJWeather::Storm)
	{
		F.StormDrainMul = FMath::Lerp(1.0f, StormRow.StormDrain, StormNow);
	}
	else
	{
		F.StormDrainMul = 1.0f;
	}

	// P4.6: alarm and leak follow time spent outside in the storm, on foot, not the evacuation clock.
	const AMJPlayerController* ExposurePc = Player();
	if (WeatherState == EMJWeather::Storm && ExposurePc && ExposurePc->Mode() == EMJPlayerMode::Foot && !Indoors())
	{
		F.StormExposure += DeltaSeconds;
	}
	if (!F.bSuitAlarm && F.StormExposure >= StormRow.SuitAlarmS)
	{
		F.bSuitAlarm = true;
		UE_LOG(LogMJ, Log, TEXT("Suit: alarm (%.1f s outside in the storm)"), F.StormExposure);
		if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_Suit_Low"), 0.9f); }
		Say(TEXT("comp.suit.alarm"));
		Event(TEXT("suit_alarm"));
	}
	if (!F.bSuitLeak && F.StormExposure >= StormRow.SuitLeakS)
	{
		F.bSuitLeak = F.bSuitAlarm = true;
		UE_LOG(LogMJ, Log, TEXT("Suit: leaking (%.1f s outside in the storm)"), F.StormExposure);
		if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_Warn")); }
		Say(TEXT("comp.suit.leak"));
		Event(TEXT("suit_leak"));
	}

	// The windscreen (24d): once the storm is strong enough, a roll each minute. Independent of EvacLeft (P4a).
	if (!F.bWindscreenBroken && WeatherValues.Fury >= MJIds::GlassFuryFrom)
	{
		GlassClock += DeltaSeconds;
		if (GlassClock >= 60.0f)
		{
			GlassClock = 0.0f;
			const bool bHit = FMath::FRand() < MJIds::GlassChancePerMinute;
			UE_LOG(LogMJ, Log, TEXT("Windscreen roll: %s"), bHit ? TEXT("hit") : TEXT("missed"));
			if (bHit) { BreakWindscreen(); }
		}
	}

	// Day and night are announced once each.
	const bool bDark = IsDark() && StormNow < 0.3f;
	if (bDark != bWasDark)
	{
		bWasDark = bDark;
		Event(bDark ? TEXT("night") : TEXT("dawn"));
		if (bDark && F.Hour >= 17.0f) { CrewGoodnight(); } // section 27: the crew says goodnight at nightfall (not when a storm clears at night)
	}

	// Wind: heard, and seen as dust running past.
	if (UMJAudio* Audio = UMJAudio::Get(this))
	{
		// Section 24: inside (cab, capsule, a hub shelter) the storm is a muffled roar through the walls.
		const bool bInside = Indoors();
		if (StormNow > 0.02f) { Audio->StartLoop(TEXT("A_Storm_Loop"), EMJBus::Ambience, FMath::Min(1.0f, StormNow * 1.1f) * (bInside ? 0.4f : 1.0f)); }
		else if (Audio->IsLooping(TEXT("A_Storm_Loop"))) { Audio->StopLoop(TEXT("A_Storm_Loop"), 2.0f); }
		// As the storm builds, the wind finds the joints of the helmet and whistles there.
		// With the mask up (a place with air) there is no helmet for the wind to whistle in; inside, no wind to whistle.
		const AMJPlayerController* Wearer = Cast<AMJPlayerController>(GetWorld()->GetFirstPlayerController());
		const float Whistle = bInside ? 0.0f : FMath::Pow(FMath::Clamp((StormNow - 0.25f) / 0.75f, 0.0f, 1.0f), 1.5f) * 0.8f * (Wearer ? Wearer->MaskDown() : 1.0f);
		if (Whistle > 0.01f) { Audio->StartLoop(TEXT("A_Helmet_Whistle"), EMJBus::Breath, Whistle); }
		else if (Audio->IsLooping(TEXT("A_Helmet_Whistle"))) { Audio->StopLoop(TEXT("A_Helmet_Whistle"), 2.0f); }
	}
	TickDustWall(DeltaSeconds);
	// Dust running along the ground with the wind: a little on a windy day, thick in a storm. Mostly low.
	const float Drift = FMath::Max(StormNow, FMath::Clamp((WeatherValues.Wind - 0.3f) / 0.7f, 0.0f, 1.0f) * 0.35f);
	if (Fx)
	{
		// Pass 0.65b: unlit puffs take the light of the moment, or they glow in the black storm.
		const float Lit = (0.12f + 0.88f * Daylight(SunElevation(F.Hour))) * (1.0f - 0.45f * StormNow) * (1.0f - 0.7f * WeatherValues.Fury);
		Fx->SetDustTint(FLinearColor(0.78f, 0.52f, 0.34f) * Lit);
	}
	if (Fx && Drift > 0.05f && (!Settings || Settings->MotionAllowed()))
	{
		StormDust += DeltaSeconds;
		// Pass 0.65b: in the storm, twice as many and more with each gust; a third of them low sand sheets running along
		// the ground, and some passing right by the eye so they sweep across the screen.
		const float Every = FMath::Lerp(0.3f, 0.016f, Drift) / (1.0f + 1.2f * WeatherValues.Gust);
		const FVector WindDir = WeatherValues.WindDir();
		const FVector Across(-WindDir.Y, WindDir.X, 0.0f);
		const float Speed = (300.0f + 15.0f * WeatherValues.WindKmh) * (1.0f + 0.6f * WeatherValues.Gust); // cm/s: a cheat, Mars air pushes little but carries dust fast
		const FVector Eye = PlayerLocation();
		const float EyeGround = GroundZ(Eye); // one trace a tick, not one per puff
		// R2: the capsule (the ejected nose) keeps its own air of dust, door open or shut: a volume test, not only Indoors().
		const bool bRoofed = Indoors() || (Body() && InCapsule(Body()->GetActorLocation()));
		int32 Count = 0;
		while (StormDust > Every)
		{
			StormDust -= Every;
			const int32 Kind = StormNow > 0.3f ? (Count++ % 3) : 0;
			const FVector Velocity = WindDir * Speed * FMath::FRandRange(0.7f, 1.3f);
			if (Kind == 1)
			{
				// Sand along the ground: low, flat, fast.
				FVector At = Eye - WindDir * FMath::FRandRange(300.0f, 1800.0f) + Across * FMath::FRandRange(-1400.0f, 1400.0f);
				At.Z = EyeGround + FMath::FRandRange(5.0f, 40.0f);
				if (!InCapsule(At)) { Fx->Puff(At, Velocity * 1.25f + FVector(0, 0, FMath::FRandRange(-5.0f, 15.0f)), 1.4f, 90.0f, 320.0f, 0.3f * Drift); }
			}
			else if (Kind == 2 && !bRoofed) // section 24: no puff born a few metres off when that is inside the walls
			{
				// Close by: crosses the view in a fraction of a second.
				FVector At = Eye - WindDir * FMath::FRandRange(250.0f, 700.0f) + Across * FMath::FRandRange(-350.0f, 350.0f);
				At.Z = EyeGround + FMath::FRandRange(60.0f, 260.0f);
				Fx->Puff(At, Velocity * 1.4f + FVector(0, 0, FMath::FRandRange(-20.0f, 30.0f)), 0.9f, 60.0f, 240.0f, 0.22f * Drift);
			}
			else
			{
				FVector At = Eye - WindDir * FMath::FRandRange(600.0f, 2400.0f) + Across * FMath::FRandRange(-1800.0f, 1800.0f);
				At.Z = EyeGround + 30.0f + 380.0f * FMath::Pow(FMath::FRand(), 2.2f);
				if (!InCapsule(At)) { Fx->Puff(At, Velocity + FVector(0, 0, FMath::FRandRange(-30.0f, 50.0f)), 2.2f, 180.0f, 650.0f, 0.22f * Drift * (1.0f + 0.5f * WeatherValues.Gust)); }
			}
		}
		// Corrective round: in the black storm, on foot, the suit light carves the dust: a cheap fake of light scattering,
		// small warm-lit motes streaming through the beam a few metres in front of the eye (fog does not scatter local lights).
		const AMJPlayerController* Walker = Player();
		static float MoteClock = 0.0f;
		if (WeatherValues.Fury > 0.25f && Walker && Walker->Mode() == EMJPlayerMode::Foot && !bRoofed)
		{
			FVector ViewAt; FRotator ViewRot;
			Walker->GetPlayerViewPoint(ViewAt, ViewRot);
			const FRotationMatrix Axes(ViewRot);
			const FVector Ahead = Axes.GetUnitAxis(EAxis::X), Side = Axes.GetUnitAxis(EAxis::Y), Up = Axes.GetUnitAxis(EAxis::Z);
			const float Bright = 0.55f * WeatherValues.Fury;
			Fx->SetDustTint(FLinearColor(0.95f, 0.66f, 0.40f) * Bright);
			MoteClock += DeltaSeconds;
			const float MoteEvery = 1.0f / 40.0f;
			while (MoteClock > MoteEvery)
			{
				MoteClock -= MoteEvery;
				const FVector At = ViewAt + Ahead * FMath::FRandRange(150.0f, 900.0f) + Side * FMath::FRandRange(-260.0f, 260.0f) + Up * FMath::FRandRange(-170.0f, 60.0f);
				Fx->Puff(At, WindDir * Speed * FMath::FRandRange(0.8f, 1.3f), 0.7f, 30.0f, 110.0f, 0.35f);
			}
			Fx->SetDustTint(FLinearColor(0.78f, 0.52f, 0.34f) * ((0.12f + 0.88f * Daylight(SunElevation(F.Hour))) * (1.0f - 0.45f * StormNow) * (1.0f - 0.7f * WeatherValues.Fury)));
		}
		else
		{
			MoteClock = 0.0f;
		}
	}
	ApplySky();
}

void AMJGameMode::ApplySky()
{
	const float Hour = Mission ? Mission->Facts.Hour : 9.0f;
	const float Elevation = SunElevation(Hour);
	const float Day = Daylight(Elevation);
	const float Storm = StormNow;
	const float Fury = WeatherValues.Fury;
	float Inside = 0.0f; // pass 0.65b: 1 on foot in a place with air (the mask up)
	if (const AMJPlayerController* Wearer = Player())
	{
		if (Wearer->Mode() == EMJPlayerMode::Foot) { Inside = 1.0f - FMath::Clamp(Wearer->MaskDown(), 0.0f, 1.0f); }
	}
	const float Low = 1.0f - FMath::Clamp(Elevation / 22.0f, 0.0f, 1.0f); // 1 at the horizon

	if (Sun)
	{
		// The sun crosses from east to west; below the horizon it is switched off.
		const float Azimuth = MJSun::Azimuth(Hour);
		Sun->SetActorRotation(FRotator(-FMath::Max(Elevation, -8.0f), Azimuth, 0.0f));
		ULightComponent* Light = Sun->GetLightComponent();
		// Below the horizon the planet shades the ground, but the sun still lights the high dust: a long twilight.
		const float Twilight = FMath::Clamp((Elevation + 9.0f) / 11.0f, 0.0f, 1.0f);
		// Pass 0.65b: the black storm takes the sun almost away (brown-black, nearly night).
		Light->SetIntensity(5.6f * FMath::Max(Day, 0.6f * Twilight) * (1.0f - 0.85f * Storm) * (1.0f - 0.8f * Fury));
		const FLinearColor Clear = FMath::Lerp(FLinearColor(1.0f, 0.86f, 0.72f), FLinearColor(1.0f, 0.62f, 0.45f), Low * 0.8f);
		Light->SetLightColor(FMath::Lerp(Clear, FLinearColor(1.0f, 0.6f, 0.3f), Storm)); // ochre in the dust
		if (UDirectionalLightComponent* SunLight = Cast<UDirectionalLightComponent>(Light))
		{
			SunLight->SetLightSourceAngle(FMath::Lerp(0.35f, 9.0f, Storm)); // the dust spreads the sun: soft shadows
		}
		Light->SetVisibility(Elevation > -9.0f);
	}
	if (FillLight)
	{
		FillLight->GetLightComponent()->SetIntensity(1.9f * Day * (1.0f - 0.5f * Storm) * (1.0f - 0.9f * Fury));
	}
	if (NightLight)
	{
		// Starlight: enough to walk by, not enough to work by.
		NightLight->GetLightComponent()->SetIntensity(0.5f * (1.0f - Day));
	}
	if (SkyLight)
	{
		SkyLight->GetLightComponent()->SetIntensity(FMath::Lerp(0.5f, 2.6f, Day) * (1.0f - 0.4f * Storm) * (1.0f - 0.65f * Fury)); // corrective round: a sky floor, the near ground must read
	}
	if (Fog)
	{
		UExponentialHeightFogComponent* Haze = Fog->GetComponent();
		// Pass 0.65b: the fog is set from the visibility the weather states (TickSky), so "30 m" is 30 m for real.
		// Height fog extinction is FogDensity / 10 per metre at the fog's height; Koschmieder: visibility = 3.9 / extinction,
		// so density = 39 / visibility. Never thinner than the old haze. (The fog sits at height 0, about the site's ground.)
		// Indoors on foot (mask up, a place with air) the old, lighter formula: a room is not 30 m deep, it must stay clear.
		const float Visibility = FMath::Max(WeatherValues.VisibilityM, 5.0f);
		Haze->SetFogDensity(FMath::Lerp(FMath::Max(0.012f + 0.085f * Storm, 39.0f / Visibility), 0.012f + 0.085f * Storm + 0.09f * Fury, Inside));
		// In the black storm the first 5 m stay clearer, so the ground and rocks 10 to 20 m out still read (towers at 30 m+ go).
		Haze->SetStartDistance(FMath::Lerp(FMath::Lerp(1500.0f, 250.0f, Storm), 500.0f, Fury));
		// Never fully opaque before (0.96 left 4% of far towers showing through); in the storm the dust hides all.
		Haze->SetFogMaxOpacity(FMath::Lerp(0.85f, 1.0f, FMath::Clamp(Storm * 1.25f, 0.0f, 1.0f)));
		Haze->SetFogHeightFalloff(FMath::Lerp(0.06f, 0.03f, Storm)); // a storm is a tall column of dust: the sky goes too
		const FLinearColor Clear(0.66f, 0.40f, 0.27f), Dust(0.46f, 0.24f, 0.11f);
		// The haze keeps a glow for a while after sunset (and before sunrise): Mars twilight is long.
		const float Glow = FMath::Clamp((Elevation + 8.0f) / 14.0f, 0.0f, 1.0f);
		const float Bright = (0.03f + 0.97f * FMath::Max(Day, 0.3f * Glow) * (1.0f - 0.5f * Storm)) * (1.0f - 0.75f * Fury); // brown-black, not black: silhouettes stand against it
		Haze->SetFogInscatteringColor(FMath::Lerp(Clear, Dust, Storm) * Bright);
		// Toward a low sun the dust glows blue (the Martian blue sunset).
		const float Dusk = FMath::Clamp(1.0f - FMath::Abs(Elevation + 1.0f) / 9.0f, 0.0f, 1.0f) * (1.0f - Storm);
		Haze->SetDirectionalInscatteringExponent(14.0f);
		Haze->SetDirectionalInscatteringStartDistance(3000.0f);
		Haze->SetDirectionalInscatteringColor(FLinearColor(0.22f, 0.42f, 0.95f) * 1.1f * Dusk);
	}
	if (Grade)
	{
		// Pass 0.65b: the grade follows the storm. Auto exposure (EV100, extended range) would brighten a dark storm back
		// up; its floor rises with the dust and, in the black storm, meets its ceiling, so the dark stays dark.
		FPostProcessSettings& S = Grade->Settings;
		// Corrective round: the black storm overshot to pure black. Its floor is 1.5 EV (a little adaptation is let back in)
		// and its bias -0.15; grain 0.2 and vignette 0.7 at most.
		const float Floor = FMath::Lerp(FMath::Lerp(0.45f, 1.4f, Storm * (1.0f - Inside)), 1.5f, Fury * (1.0f - Inside));
		S.AutoExposureMinBrightness = Floor;
		S.AutoExposureMaxBrightness = FMath::Max(2.2f, Floor);
		S.AutoExposureBias = 0.3f - 0.35f * Storm - 0.1f * Fury;
		S.VignetteIntensity = 0.38f + 0.27f * Storm + 0.05f * Fury;
		S.FilmGrainIntensity = 0.2f * Storm;
		const float Grey = 1.0f - 0.18f * Storm - 0.15f * Fury; // the dust takes the colour out, toward ochre
		S.ColorSaturation = FVector4(1.04f * Grey, 1.0f * Grey, 0.98f * Grey, 1.0f);
		const float Contrast = 1.05f - 0.08f * Storm;
		S.ColorContrast = FVector4(Contrast, Contrast, Contrast, 1.0f);
	}
	if (StarDome && StarMaterial)
	{
		const float Night = FMath::Clamp((-Elevation - 1.0f) / 9.0f, 0.0f, 1.0f) * (1.0f - Storm);
		StarDome->GetRootComponent()->SetVisibility(Night > 0.01f);
		StarMaterial->SetScalarParameterValue(TEXT("Intensity"), 60.0f * Night);
		// The dome goes where the viewer goes, so the stars stay at the horizon.
		FVector Eye; FRotator View;
		if (const APlayerController* PC = GetWorld()->GetFirstPlayerController())
		{
			PC->GetPlayerViewPoint(Eye, View);
			StarDome->SetActorLocation(FVector(Eye.X, Eye.Y, 0.0f));
			// The sky turns with the hours.
			StarDome->SetActorRotation(FRotator(0.0f, Hour * 15.0f, 0.0f));
			ApplySkyBodies(Hour, Elevation, Storm, Eye);
		}
	}
}
