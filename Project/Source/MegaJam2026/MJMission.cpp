#include "MJMission.h"
#include "MJAgency.h"
#include "MJCore.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/Paths.h"

namespace
{
	bool GTestSlots = false;
}

void MJSaves::UseTestSlots(bool bTest) { GTestSlots = bTest; }
bool MJSaves::UsingTestSlots() { return GTestSlots; }

FString MJSaves::SlotName(int32 Index)
{
	const TCHAR* Prefix = GTestSlots ? TEXT("MJTest_") : TEXT("MJ_");
	if (Index == QuickSlot) { return FString(Prefix) + TEXT("Quick"); }
	if (Index == AutoSlot) { return FString(Prefix) + TEXT("Auto"); }
	return FString::Printf(TEXT("%sSlot%d"), Prefix, Index);
}

bool MJSaves::Exists(int32 Index) { return Load(Index) != nullptr; }

UMJSave* MJSaves::Load(int32 Index)
{
	const FString Name = SlotName(Index);
	if (!UGameplayStatics::DoesSaveGameExist(Name, 0))
	{
		return nullptr;
	}
	UMJSave* Save = Cast<UMJSave>(UGameplayStatics::LoadGameFromSlot(Name, 0));
	if (Save && Save->Version != MJ::Version())
	{
		// Written by another version of the game: its facts may not match this one. Ignored (said once per slot).
		static TSet<FString> Said;
		if (!Said.Contains(Name))
		{
			Said.Add(Name);
			UE_LOG(LogMJ, Log, TEXT("Save %s is from version '%s', this game is %s: ignored"), *Name, *Save->Version, *MJ::Version());
		}
		return nullptr;
	}
	return Save;
}

bool MJSaves::Write(int32 Index, UMJSave* Save)
{
	if (Save) { Save->Version = MJ::Version(); }
	const bool bOk = Save && UGameplayStatics::SaveGameToSlot(Save, SlotName(Index), 0);
	UE_LOG(LogMJ, Log, TEXT("Save -> %s (v%s) : %s"), *SlotName(Index), *MJ::Version(), bOk ? TEXT("ok") : TEXT("FAILED"));
	return bOk;
}

FString MJSaves::Folder()
{
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("SaveGames"));
}

void MJSaves::Delete(int32 Index) { UGameplayStatics::DeleteGameInSlot(SlotName(Index), 0); }

int32 MJSaves::MostRecent()
{
	int32 Best = -1;
	FDateTime BestTime = FDateTime::MinValue();
	for (int32 i = 0; i < NumSlots; ++i)
	{
		if (const UMJSave* Save = Load(i))
		{
			if (Save->When > BestTime)
			{
				BestTime = Save->When;
				Best = i;
			}
		}
	}
	return Best;
}

bool MJSaves::Any()
{
	for (int32 i = 0; i < NumSlots; ++i)
	{
		if (Exists(i)) { return true; }
	}
	return false;
}

FText MJSaves::Describe(int32 Index)
{
	if (const UMJSave* Save = Load(Index))
	{
		const FString Date = Save->When.ToString(TEXT("%Y-%m-%d %H:%M"));
		return FText::FromString(Date + TEXT("  —  ") + Save->WhoWhere);
	}
	return MJ::T(TEXT("save.empty"));
}

void FMJFacts::Init()
{
	Builds.SetNum(MJIds::NumBuilds);
	if (Robots.Num() != MJIds::NumRobots)
	{
		Robots.SetNum(MJIds::NumRobots);
		// Robot A works from the start. Robot B waits out of range, at refinery 1. Robot C is down, its panels buried.
		Robots[0].Link = 2; Robots[0].Battery = 74.0f;
		Robots[1].Link = 1; Robots[1].Battery = 41.0f;
		Robots[2].Link = 0; Robots[2].Battery = 0.0f;
	}
	for (FMJRobotFact& Robot : Robots)
	{
		if (Robot.Order.Num() != (int32)EMJPriority::Count)
		{
			Robot.Order = { EMJPriority::Recharge, EMJPriority::Urbanise, EMJPriority::Transport, EMJPriority::Ice, EMJPriority::Follow };
			Robot.Enabled |= (uint8)(1 << (uint8)EMJPriority::Transport); // a sheet from before Transport existed: it carries
		}
		MJAgency::Clamp(Robot);
	}
}

int32 FMJFacts::HubCount() const
{
	int32 Count = 0;
	for (int32 i = 0; i < MJIds::NumBuilds; ++i)
	{
		if (MJIds::Builds[i].bRequired && IsBuilt(i)) { ++Count; }
	}
	return Count;
}

int32 FMJFacts::BuiltCount() const
{
	int32 Count = 0;
	for (int32 i = 0; i < MJIds::NumBuilds; ++i)
	{
		if (IsBuilt(i)) { ++Count; }
	}
	return Count;
}

int32 FMJFacts::RobotsOnline() const
{
	int32 Count = 0;
	for (const FMJRobotFact& Robot : Robots)
	{
		if (Robot.Link == 2) { ++Count; }
	}
	return Count;
}

void UMJMission::Begin()
{
	Facts = FMJFacts();
	Facts.Init();
	Current = EMJObjective::None;
	SetObjective(EMJObjective::LinkComp);
}

void UMJMission::Restore(EMJObjective Saved, const FMJFacts& SavedFacts)
{
	Facts = SavedFacts;
	Facts.Init();
	UE_LOG(LogMJ, Log, TEXT("Objective restored from save: %d"), (int32)Saved);
	Current = Saved;
	OnObjectiveChanged.Broadcast(EMJObjective::None, Current);
}

int32 UMJMission::Shown(EMJObjective Objective, int32 Mode)
{
	// The number shown on screen follows the path the mode really takes (24f): 1, 2, then the fuel; Exploration
	// counts the drills and the hub in between. The report keeps no number of its own.
	switch (Objective)
	{
	case EMJObjective::LinkComp: return 1;
	case EMJObjective::ExitSite: return 2;
	case EMJObjective::Drills: return 3;
	case EMJObjective::Hub: return 4;
	case EMJObjective::Depart: return Mode == 0 ? 5 : 3;
	default: return Number(Objective);
	}
}

EMJObjective UMJMission::Wanted() const
{
	if (Facts.bDeparted || !Facts.bSurvived) { return EMJObjective::Report; }
	if (!Facts.bCompLinked) { return EMJObjective::LinkComp; }
	if (!Facts.bExited) { return EMJObjective::ExitSite; }
	// Brief 3.2, 24f: the only thing required is to fill the return ship and leave. The truck starts repaired; the gear
	// hunt, the drills, the hub and the robots stay in the world, optional, and still count at the end. Exploration
	// guides you through the drills and the hub first (point 23: encouraged to do it all), but never blocks leaving.
	if (Facts.Mode == 0 && !Facts.bRefuelled)
	{
		if (Facts.DrillCount() < 2) { return EMJObjective::Drills; }
		if (Facts.HubCount() < 3) { return EMJObjective::Hub; }
	}
	return EMJObjective::Depart;
}

bool UMJMission::CanTransition(EMJObjective From, EMJObjective To)
{
	if (From == To) { return false; }
	// The report closes the run from anywhere (departure, or the suit giving out). Otherwise: forward only.
	return To == EMJObjective::Report || (int32)To > (int32)From;
}

void UMJMission::Advance()
{
	const EMJObjective Next = Wanted();
	if (CanTransition(Current, Next))
	{
		SetObjective(Next);
	}
}

void UMJMission::SetObjective(EMJObjective Next)
{
	const EMJObjective Previous = Current;
	Current = Next;
	UE_LOG(LogMJ, Log, TEXT("Objective: %d -> %d"), (int32)Previous, (int32)Next);
	OnObjectiveChanged.Broadcast(Previous, Next);
}
