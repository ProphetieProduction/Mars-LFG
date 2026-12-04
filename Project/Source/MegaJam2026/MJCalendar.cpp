// P9 calendar (SCRIPTS-3.35 section 1). One table in Content/Data/Calendar.json.
// Raises the events the sky does not: mission cut, the crew leaving, overstay, numbered dawn/noon/dusk,
// storm eve, storm peak and the second storm. Does not raise storm_warning, storm, storm_over, night or dawn.
#include "MJCalendar.h"
#include "MJGameMode.h"
#include "MJAudio.h"
#include "MJCore.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"

namespace
{
	struct FMJCalMoment
	{
		int32 Sol = 0;
		float Hour = -1.0f;
		bool bDawn = false;
		bool bDusk = false;
		bool bMorning = false;
		float DelayS = 0.0f;
		bool bSet = false;
	};

	struct FMJCalMode
	{
		int32 Mode = 1;
		FMJCalMoment Cut;
		FMJCalMoment Leave;
		FMJCalMoment Launch;
		FMJCalMoment Eve;
		FMJCalMoment Peak;
		FMJCalMoment Storm2Warn;
		FMJCalMoment Storm2;
		FMJCalMoment Storm2Over;
		float Overstay[4] = { 24.0f, 48.0f, 72.0f, 96.0f };
	};

	/** One arc beat. Slot 0 dawn, 1 noon, 2 dusk. Needs is an extra Heard id (overstay_3). */
	struct FMJArcBeat
	{
		FName Id;
		int32 MinSol = 1;
		int32 Slot = 2;
		FName After = NAME_None;
		FName Needs = NAME_None;
	};

	struct FMJCalSoon
	{
		FString Event;
		double RealAt = 0.0;
		bool bCut = false;
		bool bOrbit = false;
		bool bSound = false;
		int32 ArcSlot = -1; // 0 dawn, 1 noon, 2 dusk; below 0 is an ordinary event
	};

	struct FMJCalRun
	{
		bool bArmed = false;
		float LastAbs = 0.0f;
		bool bWasDark = false;
		int32 ArcSol = 0;
		int32 ArcToday = 0;
		TSet<FName> ArcSeen;
		TArray<FMJCalSoon> Soon;
	};

	struct FMJCalendar
	{
		bool bLoaded = false;
		bool bFailed = false;
		float DawnHour = 3.17f;
		float DuskHour = 20.83f;
		float DuskFromHour = 17.0f;
		float NoonHour = 12.0f;
		float OrbitDelayS = 40.0f;
		float RelanceHours = 24.0f;
		FString LaunchCue = TEXT("A_Crew_Launch_Distant");
		float LaunchYaw = 135.0f;
		float LaunchDistanceM = 800.0f;
		float LaunchRadiusM = 1500.0f;
		float ArcDawnDelay = 120.0f;
		float ArcNoonDelay = 120.0f;
		float ArcDuskDelay = 40.0f;
		int32 ArcPerDay = 3;
		TArray<FMJCalMode> Modes;
		TArray<FMJArcBeat> Arcs;
	};

	FMJCalendar GCal;
	TMap<TWeakObjectPtr<UWorld>, FMJCalRun> GRuns;
	FMJCalendarTicker GTicker;

	FMJCalMoment ReadMoment(const TSharedPtr<FJsonObject>& Obj)
	{
		FMJCalMoment Moment;
		if (!Obj.IsValid()) { return Moment; }
		Moment.bSet = true;
		double Sol = 0.0, Hour = -1.0, Delay = 0.0;
		if (Obj->TryGetNumberField(TEXT("sol"), Sol)) { Moment.Sol = static_cast<int32>(Sol); }
		if (Obj->TryGetNumberField(TEXT("hour"), Hour)) { Moment.Hour = static_cast<float>(Hour); }
		if (Obj->TryGetNumberField(TEXT("delay_s"), Delay)) { Moment.DelayS = static_cast<float>(Delay); }
		FString At, On;
		if (Obj->TryGetStringField(TEXT("at"), At))
		{
			Moment.bDawn = At == TEXT("dawn");
			Moment.bDusk = At == TEXT("dusk");
		}
		if (Obj->TryGetStringField(TEXT("on"), On)) { Moment.bMorning = On == TEXT("morning"); }
		return Moment;
	}

	void LoadCalendar()
	{
		if (GCal.bLoaded || GCal.bFailed) { return; }
		const TSharedPtr<FJsonObject> Root = MJ::ReadJsonFile(MJ::DataDir() / TEXT("Calendar.json"));
		if (!Root.IsValid())
		{
			GCal.bFailed = true;
			UE_LOG(LogMJ, Warning, TEXT("Calendar: Content/Data/Calendar.json was not read"));
			return;
		}
		double Number = 0.0;
		if (Root->TryGetNumberField(TEXT("dawn_hour"), Number)) { GCal.DawnHour = static_cast<float>(Number); }
		if (Root->TryGetNumberField(TEXT("dusk_hour"), Number)) { GCal.DuskHour = static_cast<float>(Number); }
		if (Root->TryGetNumberField(TEXT("dusk_from_hour"), Number)) { GCal.DuskFromHour = static_cast<float>(Number); }
		if (Root->TryGetNumberField(TEXT("noon_hour"), Number)) { GCal.NoonHour = static_cast<float>(Number); }
		if (Root->TryGetNumberField(TEXT("crew_orbit_delay_s"), Number)) { GCal.OrbitDelayS = static_cast<float>(Number); }
		if (Root->TryGetNumberField(TEXT("overstay_relance_hours"), Number)) { GCal.RelanceHours = static_cast<float>(Number); }
		if (Root->TryGetNumberField(TEXT("launch_yaw"), Number)) { GCal.LaunchYaw = static_cast<float>(Number); }
		if (Root->TryGetNumberField(TEXT("launch_distance_m"), Number)) { GCal.LaunchDistanceM = static_cast<float>(Number); }
		if (Root->TryGetNumberField(TEXT("launch_radius_m"), Number)) { GCal.LaunchRadiusM = static_cast<float>(Number); }
		if (Root->TryGetNumberField(TEXT("arc_dawn_delay_s"), Number)) { GCal.ArcDawnDelay = static_cast<float>(Number); }
		if (Root->TryGetNumberField(TEXT("arc_noon_delay_s"), Number)) { GCal.ArcNoonDelay = static_cast<float>(Number); }
		if (Root->TryGetNumberField(TEXT("arc_dusk_delay_s"), Number)) { GCal.ArcDuskDelay = static_cast<float>(Number); }
		if (Root->TryGetNumberField(TEXT("arc_per_day"), Number)) { GCal.ArcPerDay = static_cast<int32>(Number); }
		FString Cue;
		if (Root->TryGetStringField(TEXT("launch_cue"), Cue)) { GCal.LaunchCue = Cue; }
		const TArray<TSharedPtr<FJsonValue>>* Modes = nullptr;
		if (Root->TryGetArrayField(TEXT("modes"), Modes))
		{
			for (const TSharedPtr<FJsonValue>& Value : *Modes)
			{
				const TSharedPtr<FJsonObject> Obj = Value->AsObject();
				if (!Obj.IsValid()) { continue; }
				FMJCalMode Row;
				double Mode = 1.0;
				Obj->TryGetNumberField(TEXT("mode"), Mode);
				Row.Mode = static_cast<int32>(Mode);
				Row.Cut = ReadMoment(Obj->GetObjectField(TEXT("mission_cut")));
				Row.Leave = ReadMoment(Obj->GetObjectField(TEXT("crew_leave")));
				Row.Launch = ReadMoment(Obj->GetObjectField(TEXT("crew_launch")));
				if (Obj->HasField(TEXT("storm_eve"))) { Row.Eve = ReadMoment(Obj->GetObjectField(TEXT("storm_eve"))); }
				if (Obj->HasField(TEXT("storm_peak"))) { Row.Peak = ReadMoment(Obj->GetObjectField(TEXT("storm_peak"))); }
				if (Obj->HasField(TEXT("storm2_warning"))) { Row.Storm2Warn = ReadMoment(Obj->GetObjectField(TEXT("storm2_warning"))); }
				if (Obj->HasField(TEXT("storm2"))) { Row.Storm2 = ReadMoment(Obj->GetObjectField(TEXT("storm2"))); }
				if (Obj->HasField(TEXT("storm2_over"))) { Row.Storm2Over = ReadMoment(Obj->GetObjectField(TEXT("storm2_over"))); }
				const TArray<TSharedPtr<FJsonValue>>* Hours = nullptr;
				if (Obj->TryGetArrayField(TEXT("overstay_hours"), Hours))
				{
					for (int32 i = 0; i < 4 && i < Hours->Num(); ++i)
					{
						Row.Overstay[i] = static_cast<float>((*Hours)[i]->AsNumber());
					}
				}
				GCal.Modes.Add(Row);
			}
		}
		const TArray<TSharedPtr<FJsonValue>>* Arcs = nullptr;
		if (Root->TryGetArrayField(TEXT("arcs"), Arcs))
		{
			for (const TSharedPtr<FJsonValue>& Value : *Arcs)
			{
				const TSharedPtr<FJsonObject> Obj = Value->AsObject();
				if (!Obj.IsValid()) { continue; }
				FString Id;
				if (!Obj->TryGetStringField(TEXT("id"), Id) || Id.IsEmpty()) { continue; }
				FMJArcBeat Beat;
				Beat.Id = FName(*Id);
				double MinSol = 1.0;
				if (Obj->TryGetNumberField(TEXT("minSol"), MinSol)) { Beat.MinSol = static_cast<int32>(MinSol); }
				FString Slot, After, Needs;
				if (Obj->TryGetStringField(TEXT("slot"), Slot))
				{
					Beat.Slot = Slot == TEXT("dawn") ? 0 : (Slot == TEXT("noon") ? 1 : 2);
				}
				if (Obj->TryGetStringField(TEXT("after"), After) && !After.IsEmpty()) { Beat.After = FName(*After); }
				if (Obj->TryGetStringField(TEXT("needs"), Needs) && !Needs.IsEmpty()) { Beat.Needs = FName(*Needs); }
				GCal.Arcs.Add(Beat);
			}
		}
		GCal.bLoaded = true;
		UE_LOG(LogMJ, Log, TEXT("Calendar: %d modes, %d arcs, dawn %.2f h, dusk %.2f h"), GCal.Modes.Num(), GCal.Arcs.Num(), GCal.DawnHour, GCal.DuskHour);
	}

	const FMJCalMode* RowFor(int32 Mode)
	{
		for (const FMJCalMode& Row : GCal.Modes)
		{
			if (Row.Mode == Mode) { return &Row; }
		}
		return nullptr;
	}

	float AbsHour(const FMJFacts& Facts)
	{
		return Facts.Sol * 24.0f + Facts.Hour;
	}

	bool Crossed(float Prev, float Now, int32 Sol, float Hour)
	{
		if (Hour < 0.0f || Sol <= 0) { return false; }
		const float At = Sol * 24.0f + Hour;
		return Prev < At && Now >= At;
	}

	void PlayLaunch(AMJGameMode* Game)
	{
		UMJAudio* Audio = UMJAudio::Get(Game);
		if (!Audio) { return; }
		const FName Cue(*GCal.LaunchCue);
		if (!Audio->Has(Cue))
		{
			UE_LOG(LogMJ, Warning, TEXT("Calendar: launch cue missing: %s"), *GCal.LaunchCue);
			return;
		}
		// Wind yaw 0 is north (+X). 135 is south-east, where the line tells Elias to look.
		const float Yaw = FMath::DegreesToRadians(GCal.LaunchYaw);
		const FVector Dir(FMath::Cos(Yaw), FMath::Sin(Yaw), 0.0f);
		FVector At = Game->PlayerLocation() + Dir * (GCal.LaunchDistanceM * 100.0f);
		At.Z = Game->GroundZ(At) + 2500.0f;
		Audio->PlayAt(Cue, At, 1.0f, 1.0f, EMJBus::Sfx, GCal.LaunchRadiusM * 100.0f);
	}

	void Arm(FMJCalRun& Run, AMJGameMode* Game, const FMJCalMode* Row)
	{
		FMJFacts& Facts = Game->Mission->Facts;
		Run.bArmed = true;
		Run.LastAbs = AbsHour(Facts);
		Run.bWasDark = Game->IsDark() && Game->StormAmount() < 0.3f;
		Run.ArcSol = Facts.Sol;
		Run.ArcToday = 0;
		Run.ArcSeen.Reset();
		for (const FName& Id : Facts.Heard)
		{
			if (Id.ToString().StartsWith(TEXT("arc."))) { Run.ArcSeen.Add(Id); }
		}
		if (Facts.Heard.Contains(FName(TEXT("crew_orbit")))) { Facts.bCrewGone = true; }
		else if (Facts.Heard.Contains(FName(TEXT("crew_launch"))) && !Facts.bCrewGone)
		{
			FMJCalSoon Soon;
			Soon.Event = TEXT("crew_orbit");
			Soon.RealAt = FPlatformTime::Seconds() + GCal.OrbitDelayS;
			Soon.bOrbit = true;
			Run.Soon.Add(Soon);
		}
		if (Row && Row->Cut.bMorning && Facts.CutHour < 0.0f && Facts.Heard.Contains(FName(TEXT("morning"))))
		{
			Facts.CutHour = Run.LastAbs; // the morning call already happened: stamp it, do not replay it
		}
		if (Row && Facts.CutHour >= 0.0f)
		{
			const float Elapsed = Run.LastAbs - Facts.CutHour;
			if (Elapsed > Row->Overstay[3])
			{
				const int32 Due = FMath::FloorToInt((Elapsed - Row->Overstay[3]) / FMath::Max(GCal.RelanceHours, 1.0f));
				Facts.OverstayRelances = FMath::Max(Facts.OverstayRelances, Due);
			}
		}
	}

	void Queue(FMJCalRun& Run, const FString& Event, float DelayS, bool bCut, bool bOrbit, bool bSound, int32 ArcSlot = -1)
	{
		FMJCalSoon Soon;
		Soon.Event = Event;
		Soon.RealAt = FPlatformTime::Seconds() + FMath::Max(DelayS, 0.0f);
		Soon.bCut = bCut;
		Soon.bOrbit = bOrbit;
		Soon.bSound = bSound;
		Soon.ArcSlot = ArcSlot;
		Run.Soon.Add(Soon);
	}

	void QueueArc(FMJCalRun& Run, int32 Slot)
	{
		const float Delay = Slot == 0 ? GCal.ArcDawnDelay : (Slot == 1 ? GCal.ArcNoonDelay : GCal.ArcDuskDelay);
		Queue(Run, FString(), Delay, false, false, false, Slot);
	}

	/** Arcs already in Heard at load do not count against today. A new one does, including the specials. */
	void NoteArcs(FMJCalRun& Run, const FMJFacts& Facts)
	{
		if (Run.ArcSol != Facts.Sol)
		{
			Run.ArcSol = Facts.Sol;
			Run.ArcToday = 0;
		}
		for (const FName& Id : Facts.Heard)
		{
			if (!Id.ToString().StartsWith(TEXT("arc."))) { continue; }
			if (Run.ArcSeen.Contains(Id)) { continue; }
			Run.ArcSeen.Add(Id);
			++Run.ArcToday;
		}
	}

	void FireArcSlot(FMJCalRun& Run, AMJGameMode* Game, int32 Slot)
	{
		const FMJFacts& Facts = Game->Mission->Facts;
		NoteArcs(Run, Facts);
		if (Run.ArcToday >= GCal.ArcPerDay) { return; }
		for (const FMJArcBeat& Beat : GCal.Arcs)
		{
			if (Run.ArcSeen.Contains(Beat.Id) || Facts.Heard.Contains(Beat.Id)) { continue; }
			if (Facts.Sol < Beat.MinSol) { continue; }
			if (Facts.Sol == Beat.MinSol && Slot < Beat.Slot) { continue; }
			if (!Beat.After.IsNone() && !Facts.Heard.Contains(Beat.After)) { continue; }
			if (!Beat.Needs.IsNone() && !Facts.Heard.Contains(Beat.Needs)) { continue; }
			Run.ArcSeen.Add(Beat.Id);
			++Run.ArcToday;
			UE_LOG(LogMJ, Log, TEXT("Calendar: arc %s (slot %d, %d today)"), *Beat.Id.ToString(), Slot, Run.ArcToday);
			Game->Event(Beat.Id.ToString());
			return;
		}
	}

	void DispatchDue(FMJCalRun& Run, AMJGameMode* Game)
	{
		FMJFacts& Facts = Game->Mission->Facts;
		const double Now = FPlatformTime::Seconds();
		for (int32 i = Run.Soon.Num() - 1; i >= 0; --i)
		{
			if (Run.Soon[i].RealAt > Now) { continue; }
			const FMJCalSoon Soon = Run.Soon[i];
			Run.Soon.RemoveAt(i);
			if (Soon.ArcSlot >= 0)
			{
				FireArcSlot(Run, Game, Soon.ArcSlot);
				continue;
			}
			if (Soon.bCut && Facts.CutHour < 0.0f) { Facts.CutHour = AbsHour(Facts); }
			if (Soon.bOrbit) { Facts.bCrewGone = true; }
			if (Soon.bSound) { PlayLaunch(Game); }
			Game->Event(Soon.Event);
		}
	}

	void TickWorld(UWorld* World)
	{
		AMJGameMode* Game = World->GetAuthGameMode<AMJGameMode>();
		if (!Game || !Game->Mission || Game->App() != EMJApp::Playing) { return; }
		LoadCalendar();
		if (!GCal.bLoaded) { return; }
		const FMJCalMode* Row = RowFor(Game->Mission->Facts.Mode);
		if (!Row) { return; }
		FMJCalRun& Run = GRuns.FindOrAdd(World);
		if (!Run.bArmed)
		{
			Arm(Run, Game, Row);
			return;
		}
		FMJFacts& Facts = Game->Mission->Facts;
		const float NowAbs = AbsHour(Facts);
		const float Prev = Run.LastAbs;
		NoteArcs(Run, Facts);

		if (Row->Cut.bMorning && Facts.CutHour < 0.0f && Facts.Heard.Contains(FName(TEXT("morning"))))
		{
			Facts.CutHour = NowAbs;
			Game->Event(TEXT("mission_cut"));
		}
		else if (Row->Cut.bSet && !Row->Cut.bMorning && !Row->Cut.bDawn && Facts.CutHour < 0.0f
			&& Crossed(Prev, NowAbs, Row->Cut.Sol, Row->Cut.Hour))
		{
			Facts.CutHour = NowAbs;
			Game->Event(TEXT("mission_cut"));
		}
		if (Row->Leave.bSet && Crossed(Prev, NowAbs, Row->Leave.Sol, Row->Leave.Hour)) { Game->Event(TEXT("crew_leave")); }
		if (Row->Launch.bSet && Crossed(Prev, NowAbs, Row->Launch.Sol, Row->Launch.Hour))
		{
			Queue(Run, TEXT("crew_launch"), 0.0f, false, false, true);
			Queue(Run, TEXT("crew_orbit"), GCal.OrbitDelayS, false, true, false);
		}
		if (Row->Peak.bSet && Crossed(Prev, NowAbs, Row->Peak.Sol, Row->Peak.Hour)) { Game->Event(TEXT("storm_peak")); }
		if (Row->Storm2Warn.bSet && Crossed(Prev, NowAbs, Row->Storm2Warn.Sol, Row->Storm2Warn.Hour)) { Game->Event(TEXT("storm2_warning")); }
		if (Row->Storm2.bSet && Crossed(Prev, NowAbs, Row->Storm2.Sol, Row->Storm2.Hour)) { Game->Event(TEXT("storm2")); }
		if (Row->Storm2Over.bSet && Crossed(Prev, NowAbs, Row->Storm2Over.Sol, Row->Storm2Over.Hour)) { Game->Event(TEXT("storm2_over")); }

		if (Facts.CutHour >= 0.0f && !Facts.bDeparted)
		{
			const float PrevElapsed = Prev - Facts.CutHour;
			const float Elapsed = NowAbs - Facts.CutHour;
			for (int32 Step = 0; Step < 4; ++Step)
			{
				if (PrevElapsed < Row->Overstay[Step] && Elapsed >= Row->Overstay[Step])
				{
					Game->Event(FString::Printf(TEXT("overstay_%d"), Step + 1));
				}
			}
			const float Next = Row->Overstay[3] + GCal.RelanceHours * static_cast<float>(Facts.OverstayRelances + 1);
			if (PrevElapsed < Next && Elapsed >= Next)
			{
				++Facts.OverstayRelances;
				Game->Event(FString::Printf(TEXT("overstay_4_r%d"), Facts.OverstayRelances));
			}
		}

		const bool bDark = Game->IsDark() && Game->StormAmount() < 0.3f;
		if (bDark != Run.bWasDark)
		{
			if (bDark && Facts.Hour >= GCal.DuskFromHour)
			{
				Game->Event(FString::Printf(TEXT("dusk_%d"), Facts.Sol));
				if (Row->Eve.bSet && Row->Eve.bDusk && Facts.Sol == Row->Eve.Sol)
				{
					Queue(Run, TEXT("storm_eve"), Row->Eve.DelayS, false, false, false);
				}
				QueueArc(Run, 2);
			}
			else if (!bDark)
			{
				Game->Event(Facts.Sol >= 6 ? FString(TEXT("dawn_6")) : FString::Printf(TEXT("dawn_%d"), Facts.Sol));
				if (Row->Cut.bSet && Row->Cut.bDawn && Facts.Sol == Row->Cut.Sol && Facts.CutHour < 0.0f)
				{
					Queue(Run, TEXT("mission_cut"), Row->Cut.DelayS, true, false, false);
				}
				QueueArc(Run, 0);
			}
			Run.bWasDark = bDark;
		}
		if (Crossed(Prev, NowAbs, Facts.Sol, GCal.NoonHour))
		{
			Game->Event(FString::Printf(TEXT("noon_%d"), Facts.Sol));
			QueueArc(Run, 1);
		}

		Run.LastAbs = NowAbs;
		DispatchDue(Run, Game);
	}
}

void FMJCalendarTicker::Tick(float DeltaTime)
{
	(void)DeltaTime;
	if (!GEngine) { return; }
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		UWorld* World = Context.World();
		if (!World || !World->IsGameWorld()) { continue; }
		TickWorld(World);
	}
	for (auto It = GRuns.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid()) { It.RemoveCurrent(); }
	}
}

TStatId FMJCalendarTicker::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(FMJCalendarTicker, STATGROUP_Tickables);
}
