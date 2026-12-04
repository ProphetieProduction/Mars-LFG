// Who speaks: Garf (the company Comp), Odette (image from orbit), the other astronauts (radio), and Elias,
// who can answer. One line at a time, from one queue. Part of AMJGameMode.
#include "MJGameMode.h"
#include "MJCore.h"
#include "MJAudio.h"
#include "MJUserSettings.h"
#include "MJPlayer.h"
#include "MJWorld.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"

namespace
{
	const FName Garf(TEXT("garf"));
	const FName Odette(TEXT("odette"));
	const FName Elias(TEXT("elias"));
	const FName Lena(TEXT("lena"));
	const FName Hiro(TEXT("hiro"));
	const FName Amara(TEXT("amara"));

	/** Optional Radio.json fields that must not live on FMJExchange (that struct is in MJGameMode.h). */
	struct FMJExchangeMeta
	{
		bool bRestrict = false; // "modes" was present: an empty list matches no mode
		TArray<int32> Modes;
		int32 MinSol = 0;
		FName After = NAME_None;
		FName NoReplyWho = NAME_None;
	};
	TMap<FName, FMJExchangeMeta> GExchangeMeta;

	bool ExchangeAllowed(const FMJExchange& Exchange, const FMJFacts& Facts)
	{
		const FMJExchangeMeta* Meta = GExchangeMeta.Find(Exchange.Id);
		if (!Meta) { return true; }
		if (Meta->bRestrict && !Meta->Modes.Contains(Facts.Mode)) { return false; }
		if (Meta->MinSol > 0 && Facts.Sol < Meta->MinSol) { return false; }
		if (!Meta->After.IsNone() && !Facts.Heard.Contains(Meta->After)) { return false; }
		return true;
	}

	/** Lena, Hiro and Amara share Odette's image link once their ship has gone. */
	bool OnOrbitChannel(const FMJFacts& Facts, FName Who)
	{
		if (Who == Odette) { return true; }
		return Facts.bCrewGone && (Who == Lena || Who == Hiro || Who == Amara);
	}

	float ReadingTime(const FText& Text)
	{
		return FMath::Clamp(Text.ToString().Len() * 0.062f, 3.2f, 9.5f);
	}

	/** The key to say in this mode (24g): "<key>.exploration", ".survival" or ".extreme" when the texts have one, else
	    the key itself. Empty when that mode's version is empty: the line is not said in that mode. */
	/** Written variants (brief 3.3): a line may have "<key>.alt1", ".alt2"...; one of them or the key itself is said, at random.
	    Only the key itself is recorded; the variants are text, and silent. */
	FString PickAlt(const FString& Key)
	{
		TArray<FString> Pool;
		Pool.Add(Key);
		for (int32 i = 1; i <= 3; ++i)
		{
			const FString Alt = FString::Printf(TEXT("%s.alt%d"), *Key, i);
			if (MJ::Has(Alt)) { Pool.Add(Alt); }
		}
		return Pool[FMath::RandRange(0, Pool.Num() - 1)];
	}

	FString ForMode(const FString& Key, int32 Mode)
	{
		static const TCHAR* Names[] = { TEXT("exploration"), TEXT("survival"), TEXT("extreme") };
		const FString Variant = Key + TEXT(".") + Names[FMath::Clamp(Mode, 0, 2)];
		if (!MJ::Has(Variant)) { return Key; }
		return MJ::S(Variant).IsEmpty() ? FString() : Variant;
	}

	/** Heart-beat reminder. The Lang keys are "<base>.arc" then the mode suffix, so this runs before ForMode.
	    dlg.orbit.1 waits on arc.lena.4, .2 on arc.hiro.4, .3 on arc.amara.3, .4 on arc.odette.3.
	    launch.ready waits on arc.player.3. The launch film reaches this through ResolveSpokenKey. */
	FString WithArc(const FString& Key, const FMJFacts& Facts)
	{
		struct FPair { const TCHAR* Base; const TCHAR* Need; };
		static const FPair Pairs[] = {
			{ TEXT("dlg.orbit.1"), TEXT("arc.lena.4") },
			{ TEXT("dlg.orbit.2"), TEXT("arc.hiro.4") },
			{ TEXT("dlg.orbit.3"), TEXT("arc.amara.3") },
			{ TEXT("dlg.orbit.4"), TEXT("arc.odette.3") },
			{ TEXT("launch.ready"), TEXT("arc.player.3") },
		};
		for (const FPair& Pair : Pairs)
		{
			if (Key == Pair.Base && Facts.Heard.Contains(FName(Pair.Need)))
			{
				return Key + TEXT(".arc");
			}
		}
		return Key;
	}

	/** ForMode, then a ".orbit" line when the crew has left (P9). Empty: the line is not said.
	    Does not pick a .altN: callers that already call PickAlt must not call it twice. */
	FString ModeAndOrbit(const FString& Key, int32 Mode, bool bCrewGone)
	{
		FString Out = ForMode(Key, Mode);
		if (Out.IsEmpty()) { return Out; }
		if (bCrewGone)
		{
			const FString OnMode = Out + TEXT(".orbit");
			const FString OnBase = Key + TEXT(".orbit");
			if (MJ::Has(OnMode) && !MJ::S(OnMode).IsEmpty()) { return OnMode; }
			if (OnBase != OnMode && MJ::Has(OnBase) && !MJ::S(OnBase).IsEmpty()) { return OnBase; }
		}
		if (!MJ::Has(Out) || MJ::S(Out).IsEmpty()) { return FString(); }
		return Out;
	}
}

void AMJGameMode::LoadExchanges()
{
	GExchangeMeta.Reset();
	const TSharedPtr<FJsonObject> Radio = MJ::ReadJsonFile(MJ::DataDir() / TEXT("Radio.json"));
	const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
	if (!Radio.IsValid() || !Radio->TryGetArrayField(TEXT("exchanges"), List))
	{
		return;
	}
	for (const TSharedPtr<FJsonValue>& Value : *List)
	{
		const TSharedPtr<FJsonObject> Obj = Value->AsObject();
		if (!Obj.IsValid()) { continue; }
		FMJExchange Exchange;
		Exchange.Id = FName(*Obj->GetStringField(TEXT("id")));
		Exchange.On = Obj->GetStringField(TEXT("on"));
		Exchange.Value = Obj->GetStringField(TEXT("value"));
		double Delay = 0.0;
		Obj->TryGetNumberField(TEXT("delay"), Delay);
		Exchange.Delay = Delay;
		FMJExchangeMeta Meta;
		const TArray<TSharedPtr<FJsonValue>>* Lines = nullptr;
		if (Obj->TryGetArrayField(TEXT("lines"), Lines))
		{
			for (const TSharedPtr<FJsonValue>& LineValue : *Lines)
			{
				const TSharedPtr<FJsonObject> LineObj = LineValue->AsObject();
				if (!LineObj.IsValid()) { continue; }
				FMJLine Item;
				FString WhoStr = LineObj->GetStringField(TEXT("who"));
				// The player's voice is a slot (P9). For this jam it is Elias.
				if (WhoStr.Equals(TEXT("player"), ESearchCase::IgnoreCase)) { WhoStr = TEXT("elias"); }
				Item.Who = FName(*WhoStr);
				Item.Key = LineObj->GetStringField(TEXT("text"));
				Item.Text = MJ::T(Item.Key);
				Item.Seconds = ReadingTime(Item.Text);
				Item.Exchange = Exchange.Id;
				LineObj->TryGetBoolField(TEXT("reply"), Item.bReply);
				LineObj->TryGetStringField(TEXT("noreply"), Item.NoReplyKey);
				FString NoReplyWho;
				if (LineObj->TryGetStringField(TEXT("noreplyWho"), NoReplyWho) && !NoReplyWho.IsEmpty())
				{
					Meta.NoReplyWho = FName(*NoReplyWho);
				}
				Exchange.Lines.Add(Item);
			}
		}
		const TArray<TSharedPtr<FJsonValue>>* Modes = nullptr;
		if (Obj->TryGetArrayField(TEXT("modes"), Modes))
		{
			Meta.bRestrict = true;
			for (const TSharedPtr<FJsonValue>& ModeValue : *Modes)
			{
				if (ModeValue.IsValid()) { Meta.Modes.Add(static_cast<int32>(ModeValue->AsNumber())); }
			}
		}
		double MinSol = 0.0;
		if (Obj->TryGetNumberField(TEXT("minSol"), MinSol)) { Meta.MinSol = static_cast<int32>(MinSol); }
		FString After;
		if (Obj->TryGetStringField(TEXT("after"), After) && !After.IsEmpty()) { Meta.After = FName(*After); }
		if (Meta.bRestrict || Meta.MinSol > 0 || !Meta.After.IsNone() || !Meta.NoReplyWho.IsNone())
		{
			GExchangeMeta.Add(Exchange.Id, Meta);
		}
		Exchanges.Add(Exchange);
	}
	UE_LOG(LogMJ, Log, TEXT("Exchanges loaded: %d"), Exchanges.Num());
}

void AMJGameMode::SetComm(EMJComm Next)
{
	if (Next == CommState)
	{
		return;
	}
	UE_LOG(LogMJ, Log, TEXT("Comm: %d -> %d (%s)"), (int32)CommState, (int32)Next, *Line.Who.ToString());
	CommState = Next;
	if (UMJAudio* Audio = UMJAudio::Get(this))
	{
		// The radio hisses on the common channel. Orbit (Odette, and the crew after they launch) does not.
		const bool bOrbit = Mission && OnOrbitChannel(Mission->Facts, Line.Who);
		const bool bRadio = Next == EMJComm::Speaking && !bOrbit && Line.Who != Garf && Line.Who != Elias;
		if (bRadio) { Audio->StartLoop(TEXT("A_Radio_Static"), EMJBus::Voice, 0.3f); }
		else if (Audio->IsLooping(TEXT("A_Radio_Static"))) { Audio->StopLoop(TEXT("A_Radio_Static"), 0.5f); }
	}
}

FString AMJGameMode::ResolveSpokenKey(const FString& Key) const
{
	if (!Mission || Key.IsEmpty()) { return FString(); }
	const FString Chosen = ModeAndOrbit(WithArc(Key, Mission->Facts), Mission->Facts.Mode, Mission->Facts.bCrewGone);
	if (Chosen.IsEmpty()) { return Chosen; }
	return PickAlt(Chosen);
}

void AMJGameMode::Say(const FString& BaseKey, const TArray<FString>& Args)
{
	// Garf speaks next: his lines go to the front, after the one being said.
	FString Key = ModeAndOrbit(WithArc(BaseKey, Mission->Facts), Mission->Facts.Mode, Mission->Facts.bCrewGone);
	if (Key.IsEmpty()) { return; }
	Key = PickAlt(Key);
	FMJLine Item;
	Item.Who = Garf;
	Item.Text = MJ::TF(Key, Args);
	// A line with values filled in ({0}) is not recorded; values passed to a text that shows none (the intro, the hints)
	// do not stop its voice.
	Item.Key = (Args.Num() == 0 || !MJ::S(Key).Contains(TEXT("{"))) ? Key : FString();
	Item.Seconds = ReadingTime(Item.Text);
	int32 At = 0;
	while (At < Queue.Num() && Queue[At].Who == Garf && Queue[At].Exchange.IsNone()) { ++At; }
	Queue.Insert(Item, At);
	UE_LOG(LogMJ, Log, TEXT("Comp: %s"), *Key);
}

void AMJGameMode::SayAs(FName Who, const FString& Key)
{
	// After whatever is queued: the goodnights of section 27 come one after the other, never over someone.
	FMJLine Item;
	Item.Who = Who;
	Item.Text = MJ::T(Key);
	Item.Key = Key;
	Item.Seconds = ReadingTime(Item.Text);
	Item.Exchange = TEXT("goodnight");
	Queue.Add(Item);
	UE_LOG(LogMJ, Log, TEXT("Line: %s says %s"), *Who.ToString(), *Key);
}

bool AMJGameMode::LightMood() const
{
	// The same weather as TickMood's calm loop: no front coming, no storm, and daylight.
	return WeatherValues.Fury <= 0.05f && EvacStage < 4 && WeatherState != EMJWeather::Storm && WeatherState != EMJWeather::Approaching
		&& StormNow < 0.25f && !IsDark();
}

bool AMJGameMode::Exclaim(const FString& Key)
{
	// Only into a silence: a whoop never waits in the queue behind the others, it is of the moment or not at all.
	const FString Base = ModeAndOrbit(WithArc(Key, Mission->Facts), Mission->Facts.Mode, Mission->Facts.bCrewGone);
	if (CommState != EMJComm::Silent || Queue.Num() > 0 || Base.IsEmpty())
	{
		return false;
	}
	// Never the same words twice in a row. PickAlt runs once, on the mode (and orbit) key.
	static FString LastSaid;
	FString Said = PickAlt(Base);
	for (int32 Try = 0; Try < 4 && Said == LastSaid; ++Try) { Said = PickAlt(Base); }
	LastSaid = Said;
	FMJLine Item;
	Item.Who = Elias;
	Item.Text = MJ::T(Said);
	Item.Key = Said;
	Item.Seconds = FMath::Min(ReadingTime(Item.Text), 3.6f);
	Item.Exchange = TEXT("exclaim");
	Queue.Add(Item);
	UE_LOG(LogMJ, Log, TEXT("Line: elias exclaims %s"), *Said);
	return true;
}

void AMJGameMode::Event(const FString& Name)
{
	UE_LOG(LogMJ, Log, TEXT("Event: %s"), *Name);
	// A fresh id each day keeps the fourth overstay call from being swallowed by Heard.
	FString Lookup = Name;
	bool bBypassHeard = false;
	if (Name.StartsWith(TEXT("overstay_4_r")))
	{
		Lookup = TEXT("overstay_4");
		bBypassHeard = true;
	}
	for (const FMJExchange& Exchange : Exchanges)
	{
		const bool bWaiting = PendingExchanges.ContainsByPredicate([&](const TPair<FName, float>& Pair) { return Pair.Key == Exchange.Id; });
		if (Exchange.On == TEXT("event") && Exchange.Value == Lookup && !bWaiting
			&& (bBypassHeard || !Mission->Facts.Heard.Contains(Exchange.Id))
			&& ExchangeAllowed(Exchange, Mission->Facts))
		{
			PendingExchanges.Add(TPair<FName, float>(Exchange.Id, Exchange.Delay));
		}
	}
}

void AMJGameMode::StartExchange(const FMJExchange& Exchange)
{
	UE_LOG(LogMJ, Log, TEXT("Exchange: %s"), *Exchange.Id.ToString());
	Mission->Facts.Heard.AddUnique(Exchange.Id); // heard once it has begun: a game saved before that hears it after loading
	for (const FMJLine& Said : Exchange.Lines)
	{
		// Arc reminder, then mode, then .orbit, then one .altN. An empty text is not said in this mode.
		// Lena's follow-up to the first boots is only while the crew is still on the ground.
		if (Said.Key == TEXT("arc.player.1b") && Mission->Facts.bCrewGone) { continue; }
		FString Key = ModeAndOrbit(WithArc(Said.Key, Mission->Facts), Mission->Facts.Mode, Mission->Facts.bCrewGone);
		if (Key.IsEmpty()) { continue; }
		Key = PickAlt(Key);
		FMJLine Item = Said;
		Item.Key = Key;
		Item.Text = MJ::T(Key);
		Item.Seconds = ReadingTime(Item.Text);
		Queue.Add(Item);
	}
}

void AMJGameMode::NextLine()
{
	if (Queue.Num() == 0)
	{
		SetComm(EMJComm::Silent);
		return;
	}
	Line = Queue[0];
	Queue.RemoveAt(0);
	LineClock = 0.0f;
	if (Line.bReply)
	{
		// Elias's turn: the line is said only if the player answers.
		ReplyClock = 14.0f;
		SetComm(EMJComm::Silent); // closes the previous speaker's channel sound
		SetComm(EMJComm::AwaitingReply);
		return;
	}
	Line.Time = GetWorld()->GetTimeSeconds();
	SpeakLine();
	Log.Add(Line);
	if (Log.Num() > 60) { Log.RemoveAt(0); }
	SetComm(EMJComm::Silent);
	SetComm(EMJComm::Speaking);
	if (UMJAudio* Audio = UMJAudio::Get(this))
	{
		const bool bOrbit = Mission && OnOrbitChannel(Mission->Facts, Line.Who);
		if (Line.Who == Garf) { Audio->Play(TEXT("A_Comp_Line"), 0.7f); }
		else if (bOrbit) { Audio->Play(TEXT("A_Orbit_In"), 0.7f); }
		else if (Line.Who != Elias) { Audio->Play(TEXT("A_Radio_In"), 0.7f); } // Elias is in the helmet, not on the radio (43a)
	}
}

void AMJGameMode::SpeakLine()
{
	// The recorded voice of the line, when there is one; the line then lasts as long as the voice.
	UMJAudio* Audio = UMJAudio::Get(this);
	const UMJUserSettings* Settings = UMJUserSettings::Get();
	const float Length = Audio ? Audio->PlayVoice(Settings ? Settings->Language : TEXT("en"), Line.Key, Line.Who == Elias) : 0.0f;
	if (Length > 0.0f) { Line.Seconds = FMath::Max(Line.Seconds, Length + 0.4f); }
}

void AMJGameMode::Reply()
{
	if (CommState != EMJComm::AwaitingReply)
	{
		return;
	}
	// Elias says his line; the rest of the exchange follows.
	Line.bReply = false;
	Line.Time = GetWorld()->GetTimeSeconds();
	LineClock = 0.0f;
	SpeakLine();
	Log.Add(Line);
	SetComm(EMJComm::Speaking);
}

void AMJGameMode::TickComms(float DeltaSeconds)
{
	ObjectiveClock += DeltaSeconds;
	for (int32 i = PendingExchanges.Num() - 1; i >= 0; --i)
	{
		PendingExchanges[i].Value -= DeltaSeconds;
		if (PendingExchanges[i].Value <= 0.0f)
		{
			const FName Id = PendingExchanges[i].Key;
			PendingExchanges.RemoveAt(i);
			if (const FMJExchange* Exchange = Exchanges.FindByPredicate([Id](const FMJExchange& E) { return E.Id == Id; }))
			{
				// Covers Event and OnObjective: both only queue, and OnObjective lives in MJGameMode.cpp.
				if (ExchangeAllowed(*Exchange, Mission->Facts)) { StartExchange(*Exchange); }
			}
		}
	}

	switch (CommState)
	{
	case EMJComm::Silent:
		if (Queue.Num() > 0) { NextLine(); }
		break;
	case EMJComm::Speaking:
		LineClock += DeltaSeconds;
		if (LineClock >= Line.Seconds + 0.5f) { NextLine(); }
		break;
	case EMJComm::AwaitingReply:
		ReplyClock -= DeltaSeconds;
		if (ReplyClock <= 0.0f)
		{
			// No answer: the rest of that exchange is dropped, and the other side signs off.
			const FName Dropped = Line.Exchange;
			FString NoReply = Line.NoReplyKey;
			if (!NoReply.IsEmpty())
			{
				NoReply = ModeAndOrbit(WithArc(NoReply, Mission->Facts), Mission->Facts.Mode, Mission->Facts.bCrewGone);
				if (!NoReply.IsEmpty()) { NoReply = PickAlt(NoReply); }
			}
			FName Other = Odette;
			bool bChose = false;
			if (const FMJExchangeMeta* Meta = GExchangeMeta.Find(Dropped))
			{
				if (!Meta->NoReplyWho.IsNone()) { Other = Meta->NoReplyWho; bChose = true; }
			}
			if (!bChose)
			{
				for (int32 i = Log.Num() - 1; i >= 0; --i)
				{
					if (Log[i].Exchange == Dropped) { Other = Log[i].Who; break; }
				}
			}
			Queue.RemoveAll([Dropped](const FMJLine& Item) { return Item.Exchange == Dropped; });
			if (!NoReply.IsEmpty())
			{
				FMJLine Item;
				Item.Who = Other;
				Item.Key = NoReply;
				Item.Text = MJ::T(NoReply);
				Item.Seconds = ReadingTime(Item.Text);
				Queue.Insert(Item, 0);
			}
			NextLine();
		}
		break;
	}
}

bool AMJGameMode::CurrentLine(FMJLine& Out, float& Ratio) const
{
	if (CommState == EMJComm::Silent)
	{
		return false;
	}
	Out = Line;
	Ratio = CommState == EMJComm::AwaitingReply ? -1.0f : FMath::Clamp(LineClock / FMath::Max(Line.Seconds, 0.1f), 0.0f, 1.0f);
	return true;
}

void AMJGameMode::ReportToOdette()
{
	// Elias reports where things stand; Odette notes it and says what she would watch next.
	const FMJFacts& F = Mission->Facts;
	const int32 Number = UMJMission::Number(Mission->Objective());
	const TArray<FString> Args = {
		FString::FromInt(F.GearCount()), FString::FromInt(F.DrillCount()), FString::FromInt(F.HubCount()),
		FString::FromInt(FMath::RoundToInt(F.ShipFuel)), FString::FromInt(F.RobotsOnline()), FString::FromInt(FMath::RoundToInt(F.Suit)) };
	FMJLine Mine;
	Mine.Who = Elias;
	Mine.Text = MJ::TF(FString::Printf(TEXT("dlg.report.e.%d"), Number), Args);
	Mine.Seconds = ReadingTime(Mine.Text);
	Mine.Exchange = TEXT("report");
	FMJLine Hers;
	Hers.Who = Odette;
	Hers.Text = MJ::TF(FString::Printf(TEXT("dlg.report.o.%d"), Number), Args);
	Hers.Seconds = ReadingTime(Hers.Text);
	Hers.Exchange = TEXT("report");
	Queue.RemoveAll([](const FMJLine& Item) { return Item.Exchange == TEXT("report"); });
	Queue.Add(Mine);
	Queue.Add(Hers);
	UE_LOG(LogMJ, Log, TEXT("Report to Odette (objective %d)"), Number);
}
