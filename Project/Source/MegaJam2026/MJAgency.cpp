#include "MJAgency.h"
#include "MJCore.h"
#include "MJAudio.h"
#include "MJGameMode.h"
#include "MJPlayer.h"

namespace
{
	FString Tr(const TCHAR* En, const TCHAR* Fr) { return MJ::Language() == TEXT("fr") ? FString(Fr) : FString(En); }
	TMap<int32, float>& UntilMap() { static TMap<int32, float> Map; return Map; }
}

void MJAgency::Clamp(FMJRobotFact& Fact)
{
	if (Fact.WakeAt < WakeMin || Fact.WakeAt > WakeMax)
	{
		Fact.WakeAt = WakeMin;
	}
	else
	{
		Fact.WakeAt = FMath::Clamp(FMath::RoundToFloat(Fact.WakeAt), WakeMin, WakeMax);
	}
	if (Fact.RechargeAt < ChargeMin || Fact.RechargeAt > ChargeMax)
	{
		Fact.RechargeAt = 30.0f;
	}
	else
	{
		Fact.RechargeAt = FMath::RoundToFloat(Fact.RechargeAt / ChargeStep) * ChargeStep;
		Fact.RechargeAt = FMath::Clamp(Fact.RechargeAt, ChargeMin, ChargeMax);
	}
	if (Fact.Threat > (uint8)EMJThreatAct::FleeAlarm)
	{
		Fact.Threat = (uint8)EMJThreatAct::ShutDownAlarm;
	}
}

int32 MJAgency::SlotsOf(const FMJRobotFact& Fact)
{
	return FMath::Min(PrioritySlots, Fact.Order.Num());
}

float MJAgency::UntilOf(int32 RobotIndex)
{
	const float* Found = UntilMap().Find(RobotIndex);
	return Found ? *Found : UntilDefault;
}

void MJAgency::SetRange(FMJRobotFact& Fact, int32 RobotIndex, float Low, float High)
{
	High = FMath::Clamp(FMath::RoundToFloat(High / ChargeStep) * ChargeStep, UntilMin, UntilMax);
	Low = FMath::Clamp(FMath::RoundToFloat(Low / ChargeStep) * ChargeStep, ChargeMin, ChargeMax);
	if (Low > High - RangeGap)
	{
		Low = FMath::Max(ChargeMin, High - RangeGap);
	}
	Fact.RechargeAt = Low;
	UntilMap().Add(RobotIndex, High);
}

void MJAgency::Available(const FMJRobotFact& Fact, int32 OrderIndex, TArray<EMJPriority>& Out)
{
	Out.Reset();
	if (!Fact.Order.IsValidIndex(OrderIndex))
	{
		return;
	}
	Out.Add(Fact.Order[OrderIndex]);
	for (int32 i = SlotsOf(Fact); i < Fact.Order.Num(); ++i)
	{
		Out.Add(Fact.Order[i]);
	}
}

bool MJAgency::SetSlot(FMJRobotFact& Fact, int32 OrderIndex, EMJPriority Priority)
{
	const int32 From = Fact.Order.Find(Priority);
	if (OrderIndex < 0 || OrderIndex >= SlotsOf(Fact) || From == INDEX_NONE || From < SlotsOf(Fact))
	{
		return false; // not a box, or that priority is held by a box (not on offer)
	}
	Fact.Order.Swap(OrderIndex, From);
	return true;
}

FString MJAgency::PriorityName(EMJPriority Priority)
{
	return Priority == EMJPriority::Recharge ? FString(TEXT("Recharge")) : MJ::S(FString::Printf(TEXT("priority.%d"), (int32)Priority));
}

bool MJAgency::BuildNeedsTwo(const FMJBuildDef& Def)
{
	return Def.Seconds >= TwoRobotSeconds;
}

int32 MJAgency::RowCount(const FMJRobotFact& Fact)
{
	return SlotsOf(Fact) + 2 + LockedRows; // passive, the boxes, the locked catalogue, the tactic
}

bool MJAgency::IsPassiveRow(int32 Row)
{
	return Row == 0;
}

bool MJAgency::IsPriorityRow(const FMJRobotFact& Fact, int32 Row)
{
	return Row >= 1 && Row <= SlotsOf(Fact);
}

bool MJAgency::IsTacticRow(const FMJRobotFact& Fact, int32 Row)
{
	return Row == RowCount(Fact) - 1;
}

int32 MJAgency::OrderIndex(int32 Row)
{
	return Row - 1;
}

bool MJAgency::CanAdjust(const FMJRobotFact& Fact, int32 Row)
{
	if (IsPassiveRow(Row) || IsTacticRow(Fact, Row))
	{
		return true;
	}
	return IsPriorityRow(Fact, Row) && Fact.Order.IsValidIndex(OrderIndex(Row)) && Fact.Order[OrderIndex(Row)] == EMJPriority::Recharge;
}

EMJThreatAct MJAgency::ThreatOf(const FMJRobotFact& Fact)
{
	return (EMJThreatAct)FMath::Clamp((int32)Fact.Threat, 0, (int32)EMJThreatAct::FleeAlarm);
}

bool MJAgency::Adjust(FMJRobotFact& Fact, int32 Row, int32 Delta)
{
	if (Delta == 0)
	{
		return false;
	}
	if (IsPassiveRow(Row))
	{
		const float Next = FMath::Clamp(Fact.WakeAt + (float)Delta * WakeStep, WakeMin, WakeMax);
		if (Next == Fact.WakeAt)
		{
			return false;
		}
		Fact.WakeAt = Next;
		return true;
	}
	if (IsTacticRow(Fact, Row))
	{
		const int32 N = (int32)EMJThreatAct::FleeAlarm + 1;
		Fact.Threat = (uint8)((Fact.Threat + (Delta > 0 ? 1 : N - 1)) % N);
		return true;
	}
	if (CanAdjust(Fact, Row))
	{
		const float Next = FMath::Clamp(Fact.RechargeAt + (float)Delta * ChargeStep, ChargeMin, FMath::Min(ChargeMax, UntilMax - RangeGap)); // keyboard: moves the low end
		if (Next == Fact.RechargeAt)
		{
			return false;
		}
		Fact.RechargeAt = Next;
		return true;
	}
	return false;
}

void MJAgency::Lines(const FMJRobotFact& Fact, TArray<FMJAgencyLine>& Out)
{
	Out.Reset();
	{
		FMJAgencyLine Row;
		Row.Kind = EMJLineKind::Passive;
		Row.Tier = Tr(TEXT("Passive"), TEXT("Passif"));
		Row.Text = MJ::TF(TEXT("robot.passive.wake"), { FString::FromInt(FMath::RoundToInt(Fact.WakeAt)) }).ToString();
		Row.Help = MJ::S(TEXT("robot.passive.help"));
		Row.bAdjust = true;
		Out.Add(Row);
	}
	for (int32 i = 0; i < SlotsOf(Fact); ++i)
	{
		const EMJPriority Priority = Fact.Order[i];
		FMJAgencyLine Row;
		Row.Kind = EMJLineKind::Priority;
		Row.OrderIndex = i;
		Row.Rank = i + 1;
		Row.bCheck = true;
		Row.bOn = Fact.IsOn(Priority);
		Row.bArrows = true;
		Row.bMenu = true;
		Row.Priority = Priority;
		if (i == 0)
		{
			Row.Tier = Tr(TEXT("Priorities"), TEXT("Priorités"));
			Row.TierHelp = Tr(TEXT("Top to bottom. Pick what each box does; tick the ones it may do."), TEXT("De haut en bas. Choisis ce que fait chaque case ; coche celles permises."));
		}
		if (Priority == EMJPriority::Recharge)
		{
			Row.Text = PriorityName(Priority);
			Row.bRange = true;
			Row.Help = MJ::S(TEXT("priority.0.help"));
		}
		else
		{
			Row.Text = PriorityName(Priority);
			Row.Help = MJ::S(FString::Printf(TEXT("priority.%d.help"), (int32)Priority));
		}
		Out.Add(Row);
	}
	{
		TArray<EMJWork> Locked;
		LockedWorks(Locked);
		for (int32 i = 0; i < Locked.Num(); ++i)
		{
			FMJAgencyLine Row;
			Row.Kind = EMJLineKind::Priority;
			Row.bLocked = true;
			Row.WorkId = (int32)Locked[i];
			Row.Text = WorkLabel(Locked[i]) + TEXT("  —  ") + WorkWhy(Locked[i]);
			Row.Help = MJ::S(FString::Printf(TEXT("priority.%d.help"), (int32)Locked[i]));
			if (i == 0)
			{
				Row.Tier = Tr(TEXT("Ahead"), TEXT("En vue"));
				Row.TierHelp = Tr(TEXT("On the list. A robot cannot take these yet."), TEXT("Sur la liste. Un robot ne peut pas encore les prendre."));
			}
			Out.Add(Row);
		}
	}
	{
		FMJAgencyLine Row;
		Row.Kind = EMJLineKind::Tactic;
		Row.Tier = Tr(TEXT("Tactic (when threatened)"), TEXT("Tactique (quand menacé)"));
		static const TCHAR* const ActEn[4] = { TEXT("Shut down"), TEXT("Shut down + alarm"), TEXT("Flee"), TEXT("Flee + alarm") };
		static const TCHAR* const ActFr[4] = { TEXT("S'éteindre"), TEXT("S'éteindre + alarme"), TEXT("Fuir"), TEXT("Fuir + alarme") };
		const int32 Act = (int32)ThreatOf(Fact);
		Row.Text = Tr(ActEn[Act], ActFr[Act]);
		Row.Help = MJ::S(TEXT("robot.tactic.help"));
		Row.bAdjust = true;
		Out.Add(Row);
	}
}

static void TakeJob(MJAgency::FChoice& Choice, const MJAgency::FJob& Job)
{
	Choice.Kind = Job.Kind;
	Choice.Index = Job.Index;
	Choice.Goal = Job.Goal;
	Choice.Reach = Job.Reach;
	Choice.Seconds = Job.Seconds;
}

MJAgency::FChoice MJAgency::Decide(const FMJRobotFact& Fact, float Battery, bool bHasIce, const FJob* IceDrop,
	bool bThreatened, const FJob* FleeTo, const TArray<FJob>& Jobs)
{
	FChoice Choice;
	if (bThreatened)
	{
		const EMJThreatAct Act = ThreatOf(Fact);
		const bool bAlarm = Act == EMJThreatAct::ShutDownAlarm || Act == EMJThreatAct::FleeAlarm;
		const bool bFlee = Act == EMJThreatAct::Flee || Act == EMJThreatAct::FleeAlarm;
		Choice.bAlarm = bAlarm;
		if (bFlee && FleeTo)
		{
			TakeJob(Choice, *FleeTo);
			return Choice;
		}
		// Shut down, or a flee with nowhere to go: hold still until the threat has been gone for ThreatCalm.
		Choice.bHunker = true;
		return Choice;
	}
	if (bHasIce && IceDrop)
	{
		TakeJob(Choice, *IceDrop);
		return Choice;
	}
	for (int32 Slot = 0; Slot < SlotsOf(Fact); ++Slot)
	{
		const EMJPriority Priority = Fact.Order[Slot];
		if (!Fact.IsOn(Priority))
		{
			continue;
		}
		const FJob* Best = nullptr;
		for (const FJob& Job : Jobs)
		{
			if (Job.Priority != Priority)
			{
				continue;
			}
			// Hidden rule: a two-robot task is not taken to wait for a partner. A second free robot must be near it.
			if (Job.bNeedsTwo && (Job.PartnerDistance < 0.0f || Job.PartnerDistance > TwoRobotReach))
			{
				continue;
			}
			if (Priority == EMJPriority::Recharge && Battery > Fact.RechargeAt)
			{
				continue;
			}
			if (!Best || Job.Distance < Best->Distance)
			{
				Best = &Job;
			}
		}
		if (Best)
		{
			TakeJob(Choice, *Best);
			return Choice;
		}
	}
	return Choice;
}

void MJAgency::LockedWorks(TArray<EMJWork>& Out)
{
	Out = { EMJWork::Gardening, EMJWork::Cleaning, EMJWork::Salvage, EMJWork::Cutting, EMJWork::Roads };
}

FString MJAgency::WorkLabel(EMJWork Work)
{
	return MJ::S(FString::Printf(TEXT("priority.%d"), (int32)Work));
}

FString MJAgency::WorkWhy(EMJWork Work)
{
	return MJ::S(FString::Printf(TEXT("priority.%d.why"), (int32)Work));
}

bool MJAgency::IsFuture(EMJWork Work)
{
	return (uint8)Work >= (uint8)EMJWork::Gardening;
}

namespace
{
	struct FCrewState
	{
		TArray<EMJWork> Order;
		uint8 On = 0x17; // Recharge, Urbanise, Ice, Transport. Follow starts off, as on a robot.
		uint8 Tactic = 0;
	};

	FCrewState& EliasState()
	{
		static FCrewState State;
		if (State.Order.Num() != MJAgency::CrewSlots)
		{
			State.Order = { EMJWork::Recharge, EMJWork::Urbanise, EMJWork::Transport, EMJWork::Ice, EMJWork::Follow };
		}
		return State;
	}

	bool ActiveWork(EMJWork Work)
	{
		return (uint8)Work <= (uint8)EMJWork::Transport;
	}

	int32 CrewOrderIndex(int32 Line)
	{
		// 0 Pocket Radio, 1 Cool Head, 2 Survival, then the five boxes.
		return Line - 3;
	}
}

int32 MJAgency::CrewRows()
{
	// Two passives, Survival, five boxes, five futures, one tactic.
	return 2 + 1 + CrewSlots + ((int32)EMJWork::Count - (int32)EMJWork::Gardening) + 1;
}

void MJAgency::CrewLines(TArray<FMJAgencyLine>& Out)
{
	Out.Reset();
	const FCrewState& State = EliasState();
	auto Passive = [&](const TCHAR* NameKey, const TCHAR* HelpKey, bool bFirst)
	{
		FMJAgencyLine Row;
		Row.Kind = EMJLineKind::Passive;
		Row.bLocked = true;
		Row.Text = MJ::S(NameKey);
		Row.Help = MJ::S(HelpKey);
		if (bFirst)
		{
			Row.Tier = Tr(TEXT("Passives"), TEXT("Passifs"));
		}
		Out.Add(Row);
	};
	Passive(TEXT("charsel.perk.elias.1.name"), TEXT("charsel.perk.elias.1.desc"), true);
	Passive(TEXT("charsel.perk.elias.2.name"), TEXT("charsel.perk.elias.2.desc"), false);
	{
		FMJAgencyLine Row;
		Row.Kind = EMJLineKind::Priority;
		Row.bLocked = true;
		Row.Tier = Tr(TEXT("Priorities"), TEXT("Priorités"));
		Row.TierHelp = Tr(TEXT("Top to bottom. Tick what he may do. Survival stays first."), TEXT("De haut en bas. Coche ce qu'il peut faire. La survie reste en tête."));
		Row.Text = MJ::S(TEXT("sheet.survival"));
		Row.Help = MJ::S(TEXT("sheet.survival.help"));
		Out.Add(Row);
	}
	for (int32 i = 0; i < State.Order.Num() && i < CrewSlots; ++i)
	{
		const EMJWork Work = State.Order[i];
		FMJAgencyLine Row;
		Row.Kind = EMJLineKind::Priority;
		Row.OrderIndex = i;
		Row.WorkId = (int32)Work;
		Row.bCheck = true;
		Row.bOn = (State.On & (uint8)(1 << (uint8)Work)) != 0;
		Row.bArrows = true;
		Row.bMenu = true;
		Row.Text = MJ::S(FString::Printf(TEXT("sheet.name.%d"), (int32)Work));
		Row.Help = MJ::S(FString::Printf(TEXT("sheet.work.%d.help"), (int32)Work));
		Out.Add(Row);
	}
	for (int32 WorkIndex = (int32)EMJWork::Gardening; WorkIndex < (int32)EMJWork::Count; ++WorkIndex)
	{
		const EMJWork Work = (EMJWork)WorkIndex;
		FMJAgencyLine Row;
		Row.Kind = EMJLineKind::Priority;
		Row.bLocked = true;
		Row.WorkId = WorkIndex;
		Row.Text = WorkLabel(Work) + TEXT("  —  ") + WorkWhy(Work);
		Row.Help = MJ::S(FString::Printf(TEXT("priority.%d.help"), WorkIndex));
		if (WorkIndex == (int32)EMJWork::Gardening)
		{
			Row.Tier = Tr(TEXT("Ahead"), TEXT("En vue"));
			Row.TierHelp = Tr(TEXT("The colony will take these on. Not this shift."), TEXT("La colonie s'en chargera. Pas dans ce quart."));
		}
		Out.Add(Row);
	}
	{
		static const TCHAR* const ActEn[4] = {
			TEXT("Low air: reach shelter"),
			TEXT("In trouble: get to the truck"),
			TEXT("In trouble: hold still"),
			TEXT("In trouble: call out")
		};
		static const TCHAR* const ActFr[4] = {
			TEXT("Air bas : rejoindre un abri"),
			TEXT("En danger : rejoindre le camion"),
			TEXT("En danger : s'immobiliser"),
			TEXT("En danger : appeler")
		};
		FMJAgencyLine Row;
		Row.Kind = EMJLineKind::Tactic;
		Row.bAdjust = true;
		Row.Tier = Tr(TEXT("Tactic (when in trouble)"), TEXT("Tactique (en danger)"));
		Row.Text = Tr(ActEn[State.Tactic % 4], ActFr[State.Tactic % 4]);
		Row.Help = MJ::S(TEXT("sheet.tactic.help"));
		Out.Add(Row);
	}
}

void MJAgency::CrewCard(EMJPerson Who, FString& Name, FString& Role, FString& Excuse, TArray<FMJAgencyLine>& Passives)
{
	Passives.Reset();
	const TCHAR* Id = TEXT("elias");
	switch (Who)
	{
	case EMJPerson::Lena: Id = TEXT("lena"); break;
	case EMJPerson::Hiro: Id = TEXT("hiro"); break;
	case EMJPerson::Amara: Id = TEXT("amara"); break;
	default: Id = TEXT("elias"); break;
	}
	Name = MJ::S(FString(TEXT("who.")) + Id);
	Role = MJ::S(FString(TEXT("sheet.role.")) + Id);
	Excuse = Who == EMJPerson::Elias ? MJ::S(TEXT("charsel.elias")) : MJ::S(FString::Printf(TEXT("charsel.%s.1"), Id));
	for (int32 i = 1; i <= 2; ++i)
	{
		FMJAgencyLine Row;
		Row.Kind = EMJLineKind::Passive;
		Row.bLocked = true;
		Row.Text = MJ::S(FString::Printf(TEXT("charsel.perk.%s.%d.name"), Id, i));
		Row.Help = MJ::S(FString::Printf(TEXT("charsel.perk.%s.%d.desc"), Id, i));
		if (i == 1)
		{
			Row.Tier = Tr(TEXT("Passives"), TEXT("Passifs"));
		}
		Passives.Add(Row);
	}
}

bool MJAgency::CrewToggle(int32 Line)
{
	FCrewState& State = EliasState();
	const int32 Slot = CrewOrderIndex(Line);
	if (!State.Order.IsValidIndex(Slot))
	{
		return false;
	}
	const EMJWork Work = State.Order[Slot];
	State.On ^= (uint8)(1 << (uint8)Work);
	const bool bOn = (State.On & (uint8)(1 << (uint8)Work)) != 0;
	UE_LOG(LogMJ, Log, TEXT("Elias priority %d: %s"), (int32)Work, bOn ? TEXT("on") : TEXT("off"));
	return true;
}

bool MJAgency::CrewMove(int32 Line, int32 Delta)
{
	FCrewState& State = EliasState();
	const int32 Slot = CrewOrderIndex(Line);
	const int32 Target = Slot + Delta;
	if (Delta == 0 || !State.Order.IsValidIndex(Slot) || !State.Order.IsValidIndex(Target))
	{
		return false;
	}
	State.Order.Swap(Slot, Target);
	UE_LOG(LogMJ, Log, TEXT("Elias order: %d %d %d %d %d"), (int32)State.Order[0], (int32)State.Order[1], (int32)State.Order[2], (int32)State.Order[3], (int32)State.Order[4]);
	return true;
}

bool MJAgency::CrewAdjust(int32 Line, int32 Delta)
{
	if (Delta == 0 || Line != CrewRows() - 1)
	{
		return false;
	}
	FCrewState& State = EliasState();
	const int32 N = 4;
	State.Tactic = (uint8)((State.Tactic + (Delta > 0 ? 1 : N - 1)) % N);
	UE_LOG(LogMJ, Log, TEXT("Elias tactic: %d"), (int32)State.Tactic);
	return true;
}

void MJAgency::CrewChoices(int32 Line, TArray<EMJWork>& Out)
{
	Out.Reset();
	const FCrewState& State = EliasState();
	const int32 Slot = CrewOrderIndex(Line);
	if (!State.Order.IsValidIndex(Slot))
	{
		return;
	}
	Out.Add(State.Order[Slot]);
	for (int32 WorkIndex = 0; WorkIndex <= (int32)EMJWork::Transport; ++WorkIndex)
	{
		const EMJWork Work = (EMJWork)WorkIndex;
		if (!State.Order.Contains(Work))
		{
			Out.Add(Work);
		}
	}
}

bool MJAgency::CrewSet(int32 Line, EMJWork Work)
{
	if (!ActiveWork(Work))
	{
		return false;
	}
	FCrewState& State = EliasState();
	const int32 Slot = CrewOrderIndex(Line);
	const int32 From = State.Order.Find(Work);
	if (!State.Order.IsValidIndex(Slot) || From == INDEX_NONE || From == Slot)
	{
		return false;
	}
	State.Order.Swap(Slot, From);
	UE_LOG(LogMJ, Log, TEXT("Elias order: %d %d %d %d %d"), (int32)State.Order[0], (int32)State.Order[1], (int32)State.Order[2], (int32)State.Order[3], (int32)State.Order[4]);
	return true;
}

void MJAgency::TickPlayed(AMJGameMode& Game, AMJPlayerController& PlayerController, float DeltaSeconds)
{
	(void)DeltaSeconds;
	(void)PlayerController;
	UMJAudio* Audio = UMJAudio::Get(&Game);
	static float LastAir = -1.0f;
	if (!Game.Mission || Game.App() != EMJApp::Playing)
	{
		LastAir = -1.0f;
		if (Audio && Audio->IsLooping(TEXT("Pocket")))
		{
			Audio->StopLoop(TEXT("Pocket"), 0.4f);
		}
		return;
	}
	FMJFacts& Facts = Game.Mission->Facts;

	// Cool Head. TickSuit has already taken this frame's air. Give back the part he does not spend.
	const float AirNow = Facts.Suit;
	if (LastAir >= 0.0f && AirNow < LastAir - 0.001f)
	{
		const bool bLow = AirNow <= CoolAir || LastAir <= CoolAir;
		const EMJWeather Sky = Game.Weather();
		const bool bStorm = Sky == EMJWeather::Storm || Sky == EMJWeather::Approaching;
		if (bLow || bStorm)
		{
			Facts.Suit = FMath::Min(LastAir, AirNow + (LastAir - AirNow) * (1.0f - CoolMul));
		}
	}
	LastAir = Facts.Suit;

	// Pocket Radio lives on AMJGameMode (one station, one track, key "Radio"). Drop a leftover "Pocket" loop.
	if (Audio && Audio->IsLooping(TEXT("Pocket")))
	{
		Audio->StopLoop(TEXT("Pocket"), 0.4f);
	}
}

bool MJAgency::HasPocketRadio()
{
	// Locked perk on Elias's sheet (charsel.perk.elias.1). Always on for the colonist on the shift.
	return true;
}
