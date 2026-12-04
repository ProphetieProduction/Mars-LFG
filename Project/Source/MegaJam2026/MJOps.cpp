// Urbanisation (gold and pale-blue placements, built by robots), the robots' planner, charging,
// and the ice-to-fuel chain with the tank on the truck. Part of AMJGameMode.
#include "MJGameMode.h"
#include "MJAgency.h"
#include "MJBuild.h"
#include "MJCityMeshes.h"
#include "MJCore.h"
#include "MJAudio.h"
#include "MJPlayer.h"
#include "MJUi.h"
#include "MJUserSettings.h"
#include "MJWorld.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

/** How a kit opens into its building (brief 3.35 P6.5). Four stages over the robot-seconds of the build. Scales are of the finished mesh. */
namespace MJCityUnfold
{
	constexpr int32 Steps = 4;                // opens out, walls up, legs and roof, locks
	constexpr float KitDown = 0.01f;          // progress given to a kit a robot has set on its place, still folded
	constexpr float MoveShare = 0.45f;        // share of a stage spent moving; the rest it holds while the robot works
	inline const float Wide[Steps + 1] = { 0.24f, 0.72f, 1.0f, 1.0f, 1.0f };
	inline const float Tall[Steps + 1] = { 0.16f, 0.26f, 0.7f, 0.94f, 1.0f };
	constexpr int32 DustPuffs = 6;
	constexpr float PileRingCm = 110.0f;      // where a robot stands to take a kit from its pile
	constexpr float PlaceRingCm = 60.0f;      // and to set it down, outside the footprint
}

namespace
{
	const FLinearColor Gold(1.0f, 0.5f, 0.04f);
	const FLinearColor PaleBlue(0.22f, 0.6f, 1.0f);
	const FLinearColor Refused(1.0f, 0.25f, 0.18f);
	const FLinearColor GoldHot(1.0f, 0.86f, 0.45f);

	FString BuildName(int32 BuildNumber) { return MJ::S(FString::Printf(TEXT("build.%s"), MJIds::Builds[BuildNumber].Id)); }

	// The placing ghost's mesh, for a parcel of this type. Empty: a flat gold sheet the size of the lot.
	FString MeshForLot(const FString& LotType)
	{
		if (LotType == TEXT("greenhouse")) { return TEXT("SM_Greenhouse"); }
		if (LotType == TEXT("solar")) { return TEXT("SM_SolarArray"); }
		if (LotType == TEXT("quarters")) { return TEXT("SM_Quarters"); }
		if (LotType == TEXT("charge")) { return TEXT("SM_ChargeStation"); }
		if (LotType == TEXT("tbm_portal")) { return TEXT("SM_TunnelMachine"); }
		if (LotType == TEXT("drill")) { return TEXT("SM_DrillBase"); }
		return FString();
	}

	bool LotHolds(const FMJLot& Lot, const FVector& At)
	{
		const FVector Local = Lot.Where.InverseTransformPosition(At);
		return FMath::Abs(Local.X) <= Lot.DepthM * 50.0f + 200.0f && FMath::Abs(Local.Y) <= Lot.WidthM * 50.0f + 200.0f;
	}

	double JsonNumber(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field, double Fallback = 0.0)
	{
		double Number = Fallback;
		if (Obj.IsValid()) { Obj->TryGetNumberField(Field, Number); }
		return Number;
	}

	// True while the actor is showing the folded crate from CityMeshes, not the standing building.
	bool bUnfoldCrate[MJIds::NumBuilds] = {};
	// The mesh the site spawned, kept so a crate swap can come back. FindMesh is private.
	UStaticMesh* SiteMesh[MJIds::NumBuilds] = {};

	// The ice crate stays the ice load. A city kit, when CityMeshes has one, rides at the same size.
	void DressCarry(AMJRobot* Robot, int32 Build)
	{
		if (!Robot || !Robot->Load)
		{
			return;
		}
		UStaticMesh* Ice = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Site/Meshes/SM_IceCrate.SM_IceCrate"), nullptr, LOAD_NoWarn);
		UStaticMesh* Kit = nullptr;
		if (Build >= 0 && Build < MJIds::NumBuilds)
		{
			const FString Type = MJCity::TypeOfBuild(FString(MJIds::Builds[Build].Id));
			if (!Type.IsEmpty() && !MJCity::Path(Type, true).IsEmpty())
			{
				Kit = MJCity::Mesh(Type, true);
			}
		}
		UStaticMesh* Use = Kit ? Kit : Ice;
		if (!Use)
		{
			return;
		}
		if (Robot->Load->GetStaticMesh() != Use)
		{
			Robot->Load->SetStaticMesh(Use);
		}
		float Fit = 1.0f;
		if (Kit && Ice)
		{
			const float IceSpan = FMath::Max(1.0f, Ice->GetBounds().BoxExtent.GetMax() * 2.0f);
			const float KitSpan = FMath::Max(1.0f, Kit->GetBounds().BoxExtent.GetMax() * 2.0f);
			Fit = IceSpan / KitSpan;
		}
		Robot->Load->SetRelativeScale3D(FVector(Fit));
	}

	// Stage 0 is the crate, when that mesh exists. Later stages are the standing mesh, opening in four beats.
	void PoseUnfold(AMJGameMode& Game, AMJThing* Building, int32 Index, int32 Stage, float Wide, float Tall, bool bSwapMesh)
	{
		if (!Building || !Building->Mesh || Index < 0 || Index >= MJIds::NumBuilds)
		{
			return;
		}
		if (bSwapMesh)
		{
			UStaticMesh* Current = Building->Mesh->GetStaticMesh();
			if (!SiteMesh[Index] && Current)
			{
				SiteMesh[Index] = Current;
			}
			const FString Type = MJCity::TypeOfBuild(FString(MJIds::Builds[Index].Id));
			UStaticMesh* Folded = nullptr;
			UStaticMesh* Standing = nullptr;
			if (!Type.IsEmpty())
			{
				if (!MJCity::Path(Type, true).IsEmpty()) { Folded = MJCity::Mesh(Type, true); }
				if (!MJCity::Path(Type, false).IsEmpty()) { Standing = MJCity::Mesh(Type, false); }
			}
			if (!Standing)
			{
				Standing = SiteMesh[Index];
			}
			const bool bCrate = Stage <= 0 && Folded != nullptr;
			UStaticMesh* Use = bCrate ? Folded : Standing;
			bUnfoldCrate[Index] = bCrate;
			if (Use && Current != Use)
			{
				Building->Mesh->SetStaticMesh(Use);
			}
		}
		const FTransform Home = Game.BuildTransform(Index);
		FVector Scale = Home.GetScale3D();
		if (Stage <= 0 && bUnfoldCrate[Index])
		{
			Scale = FVector(1.0f); // the crate is already its real size
		}
		else
		{
			Scale *= FVector(Wide, Wide, Tall);
		}
		Building->SetActorHiddenInGame(false);
		Building->SetActorLocation(Home.GetLocation());
		Building->SetActorScale3D(Scale);
	}
}

FVector AMJGameMode::ShipPort() const
{
	// Outils/Blender/assets_ships.py, SM_ReturnShip "fuel port": (0, 2.63, 1.2) m on the mesh, Blender's +Y is Unreal's -Y.
	const AMJThing* Ship = Thing(TEXT("ReturnShip"));
	return Ship ? Ship->GetActorTransform().TransformPosition(FVector(0.0f, -268.0f, 120.0f)) : ShipBase;
}

FVector AMJGameMode::PlayerLocation() const
{
	const AMJPlayerController* PC = Player();
	if (PC && PC->Mode() == EMJPlayerMode::Truck && Truck) { return Truck->GetActorLocation(); }
	const AMJCharacter* Pawn = Body();
	return Pawn ? Pawn->GetActorLocation() : FVector::ZeroVector;
}

bool AMJGameMode::TruckNear(const FVector& Where, float Radius) const
{
	return Truck && FVector::Dist2D(Truck->GetActorLocation(), Where) <= Radius;
}

FVector AMJGameMode::RingSpot(const FVector& Centre, float Radius, int32 Slot) const
{
	const float Angle = FMath::DegreesToRadians(35.0f + Slot * 120.0f);
	FVector At = Centre + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0f) * Radius;
	At.Z = GroundZ(At);
	return At;
}

FVector AMJGameMode::ClearOfRocks(FVector At) const
{
	bool bMoved = false;
	const int32 Rocks = FMath::Min(RockObstacles, ObstacleList.Num());
	for (int32 Pass = 0; Pass < 3; ++Pass)
	{
		bool bHit = false;
		for (int32 i = 0; i < Rocks; ++i)
		{
			const FVector& Block = ObstacleList[i];
			const float Radius = static_cast<float>(Block.Z) + 80.0f;
			const FVector2D Out(At.X - Block.X, At.Y - Block.Y);
			const float Dist = static_cast<float>(Out.Size());
			if (Dist < Radius)
			{
				const FVector2D Normal = Dist > 1.0f ? Out / Dist : FVector2D(1.0f, 0.0f);
				At.X = Block.X + Normal.X * (Radius + 40.0f);
				At.Y = Block.Y + Normal.Y * (Radius + 40.0f);
				bHit = true;
				bMoved = true;
			}
		}
		if (!bHit)
		{
			break;
		}
	}
	if (bMoved)
	{
		At.Z = GroundZ(At);
	}
	return At;
}

// ---------------------------------------------------------------------------------------------
// Setting up

void AMJGameMode::BuildOps()
{
	if (!Mission || !GetWorld())
	{
		return;
	}
	Mission->Facts.Init();
	Ghosts.SetNum(MJIds::NumBuilds);

	// Robots stand where Site.json says; a saved game puts them back where they were.
	const TSharedPtr<FJsonObject> Site = MJ::ReadJsonFile(MJ::DataDir() / TEXT("Site.json"));
	const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
	if (Site.IsValid() && Site->TryGetArrayField(TEXT("robots"), List))
	{
		for (int32 i = 0; i < List->Num() && i < MJIds::NumRobots; ++i)
		{
			const TSharedPtr<FJsonValue> Entry = (*List)[i];
			const TSharedPtr<FJsonObject> Obj = Entry.IsValid() ? Entry->AsObject() : nullptr;
			if (!Obj.IsValid())
			{
				continue;
			}
			FVector At(Obj->GetNumberField(TEXT("x")) * 100.0, Obj->GetNumberField(TEXT("y")) * 100.0, 0.0);
			At.Z = GroundZ(At);
			AMJRobot* NewRobot = GetWorld()->SpawnActor<AMJRobot>(AMJRobot::StaticClass(), FTransform(At));
			if (NewRobot)
			{
				NewRobot->Index = i;
				NewRobot->Place(At, Obj->GetNumberField(TEXT("yaw")), false);
				Robots.Add(NewRobot);
			}
		}
	}
	if (AMJThing* Machine = Thing(TEXT("TunnelMachine")))
	{
		double X = 10.0, Z = 3.0;
		if (Site.IsValid()) { Site->TryGetNumberField(TEXT("tunnelCutterX"), X); Site->TryGetNumberField(TEXT("tunnelCutterZ"), Z); }
		Machine->AddSpinner(FindMesh(TEXT("SM_TunnelCutter")), FVector(X * 100.0, 0.0, Z * 100.0));
		Machine->bSpinAboutX = true;
	}
}

void AMJGameMode::RefreshObstacles()
{
	// What a robot goes round: everything of some size that stands on the site. Big rocks are added by ScatterRocks.
	ObstacleList.SetNum(RockObstacles);
	for (const auto& Pair : Things)
	{
		const AMJThing* T = Pair.Value;
		if (!T || T->IsHidden())
		{
			continue;
		}
		const float Radius = T->Footprint();
		if (Radius < 90.0f)
		{
			continue;
		}
		const FVector At = T->GetActorLocation();
		ObstacleList.Add(FVector(At.X, At.Y, FMath::Min(Radius, 1500.0f)));
	}
}

// ---------------------------------------------------------------------------------------------
// Builds

FTransform AMJGameMode::BuildTransform(int32 Index) const
{
	if (!Mission || Index < 0 || Index >= MJIds::NumBuilds)
	{
		return FTransform::Identity;
	}
	if (Mission->Facts.Builds.IsValidIndex(Index))
	{
		const FMJBuildFact& Fact = Mission->Facts.Builds[Index];
		// A chosen parcel (gold or blue) wins. An old save has no parcel: gold stays on its home.
		if (Fact.Parcel >= 0 && (Fact.State == EMJBuildState::Ordered || Fact.State == EMJBuildState::Built))
		{
			return Fact.Where;
		}
		if (!MJIds::Builds[Index].bGold)
		{
			return Fact.Where;
		}
	}
	return BuildHome.IsValidIndex(Index) ? BuildHome[Index] : FTransform::Identity;
}

FVector AMJGameMode::BuildLocation(int32 Index) const { return BuildTransform(Index).GetLocation(); }

float AMJGameMode::BuildRatio(int32 Index) const
{
	if (!Mission || Index < 0 || Index >= MJIds::NumBuilds || !Mission->Facts.Builds.IsValidIndex(Index))
	{
		return 0.0f;
	}
	const FMJBuildFact& Fact = Mission->Facts.Builds[Index];
	return Fact.State == EMJBuildState::Built ? 1.0f : FMath::Clamp(Fact.Progress / MJIds::Builds[Index].Seconds, 0.0f, 1.0f);
}

void AMJGameMode::ShowGhost(int32 Index, bool bShown, const FTransform* Where, bool bValid)
{
	if (!Ghosts.IsValidIndex(Index) || !Mission)
	{
		return;
	}
	const FMJBuildDef& Def = MJIds::Builds[Index];
	if (!Ghosts[Index])
	{
		if (!bShown) { return; }
		UWorld* World = GetWorld();
		AMJThing* Ghost = World ? World->SpawnActor<AMJThing>(AMJThing::StaticClass(), BuildTransform(Index)) : nullptr;
		if (!Ghost || !Ghost->Mesh)
		{
			return;
		}
		Ghost->Mesh->SetStaticMesh(FindMesh(Def.Mesh));
		Ghost->Mesh->SetRelativeRotation(FRotator(0.0f, MeshYaw, 0.0f));
		Ghost->MakeGhost(Def.bGold ? Gold : PaleBlue);
		Ghosts[Index] = Ghost;
	}
	AMJThing* Ghost = Ghosts[Index];
	if (!Ghost || !Ghost->Mesh)
	{
		return;
	}
	Ghost->SetActorHiddenInGame(!bShown);
	if (bShown)
	{
		Ghost->SetActorTransform(Where ? *Where : BuildTransform(Index));
		const UMJUserSettings* Settings = UMJUserSettings::Get();
		const UWorld* PulseWorld = GetWorld();
		const float Pulse = (!PulseWorld || (Settings && !Settings->MotionAllowed())) ? 0.5f : 0.5f + 0.5f * static_cast<float>(FMath::Sin(PulseWorld->GetRealTimeSeconds() * 3.2));
		const bool bWaiting = Mission->Facts.BuildState(Index) == EMJBuildState::Ordered;
		Ghost->SetGhostColour(!bValid ? Refused : (Def.bGold ? Gold : PaleBlue), bWaiting ? 0.22f : 0.38f + 0.3f * Pulse);
	}
}

void AMJGameMode::SetBuild(int32 Index, EMJBuildState Next)
{
	if (!Mission || Index < 0 || Index >= MJIds::NumBuilds || !Mission->Facts.Builds.IsValidIndex(Index))
	{
		return;
	}
	FMJBuildFact& Fact = Mission->Facts.Builds[Index];
	if (Fact.State == Next)
	{
		return;
	}
	UE_LOG(LogMJ, Log, TEXT("Build %s: %d -> %d"), MJIds::Builds[Index].Id, (int32)Fact.State, (int32)Next);
	Fact.State = Next;
	if (Next != EMJBuildState::Ordered) { Fact.Progress = 0.0f; }
	// Folded or put back: the parcel is free again.
	if (Next == EMJBuildState::Stored || Next == EMJBuildState::Carried) { ReleaseLot(Index); }
	ShowBuilding(Index);
}

/** Puts the world in line with a build's state (also after loading a save). */
void AMJGameMode::ShowBuilding(int32 Index)
{
	if (!Mission || Index < 0 || Index >= MJIds::NumBuilds || !Mission->Facts.Builds.IsValidIndex(Index))
	{
		return;
	}
	const FMJBuildDef& Def = MJIds::Builds[Index];
	const FMJBuildFact& Fact = Mission->Facts.Builds[Index];
	AMJThing* Building = Thing(Def.Id);
	AMJThing* Kit = Def.bGold ? nullptr : Thing(*FString::Printf(TEXT("Kit_%s"), Def.Id));
	if (Kit)
	{
		Kit->SetShown(Fact.State == EMJBuildState::Stored);
		Kit->bUsable = Fact.State == EMJBuildState::Stored;
	}
	ShowGhost(Index, Fact.State == EMJBuildState::Ordered);
	if (!Building)
	{
		return;
	}
	const FTransform Home = BuildTransform(Index);
	if (Fact.State == EMJBuildState::Built)
	{
		Building->SetActorTransform(Home);
		PoseUnfold(*this, Building, Index, MJCityUnfold::Steps, 1.0f, 1.0f, true);
		Building->SetShown(true);
		Building->bUsable = !Def.bGold; // a portable array can be folded and taken away again
		if (Def.bSolar) { Building->SetLamp(true, FLinearColor(0.45f, 1.0f, 0.55f), FVector(0.0f, 0.0f, 260.0f), 2500.0f, 900.0f); }
		if (Index == MJIds::TunnelMachine)
		{
			Building->SpinRate = 14.0f;
			Building->SetActorTickEnabled(true);
			if (AMJThing* Crates = Thing(TEXT("TunnelCrates"))) { Crates->SetShown(false); }
		}
	}
	else if (Fact.State == EMJBuildState::Ordered)
	{
		// Still at the pile: hidden. On its place: the crate, then the four-beat unfold. Nothing rises out of the ground.
		Building->SetActorEnableCollision(false);
		Building->bUsable = false;
		if (Fact.Progress <= 0.0f)
		{
			Building->SetActorTransform(Home);
			Building->SetActorHiddenInGame(true);
		}
		else
		{
			const float Ratio = BuildRatio(Index);
			const float Along = Ratio * (float)MJCityUnfold::Steps;
			const int32 Stage = FMath::Clamp(FMath::FloorToInt(Along), 0, MJCityUnfold::Steps - 1);
			const float Ease = FMath::SmoothStep(0.0f, 1.0f, FMath::Clamp((Along - (float)Stage) / MJCityUnfold::MoveShare, 0.0f, 1.0f));
			const float Wide = FMath::Lerp(MJCityUnfold::Wide[Stage], MJCityUnfold::Wide[Stage + 1], Ease);
			const float Tall = FMath::Lerp(MJCityUnfold::Tall[Stage], MJCityUnfold::Tall[Stage + 1], Ease);
			PoseUnfold(*this, Building, Index, Stage, Wide, Tall, true);
		}
	}
	else
	{
		Building->SetShown(false);
		Building->bUsable = false;
	}
	// The hub pile empties as its kits go out.
	if (AMJThing* Pile = Thing(TEXT("HubPile")))
	{
		bool bAnyLeft = false;
		for (int32 i = 0; i < MJIds::NumBuilds; ++i)
		{
			if (FString(MJIds::Builds[i].Pile) == TEXT("HubPile") && !Mission->Facts.IsBuilt(i)) { bAnyLeft = true; }
		}
		if (!bAnyLeft && !Pile->IsHidden()) { Pile->SetShown(false); }
	}
	RefreshObstacles();
}

void AMJGameMode::OrderBuild(int32 Index, const FTransform* Where)
{
	if (!Mission->Facts.Builds.IsValidIndex(Index) || AppState != EMJApp::Playing)
	{
		return;
	}
	FMJBuildFact& Fact = Mission->Facts.Builds[Index];
	const FMJBuildDef& Def = MJIds::Builds[Index];
	if (Fact.State != (Def.bGold ? EMJBuildState::Stored : EMJBuildState::Carried))
	{
		return;
	}
	ReleaseLot(Index);
	int32 Chosen = INDEX_NONE;
	FTransform At = BuildHome.IsValidIndex(Index) ? BuildHome[Index] : FTransform::Identity;
	if (Where)
	{
		// The aim landed in a free parcel of this type: that slot. Otherwise the point itself (a blue kit on open ground).
		Chosen = LotUnder(Index, Where->GetLocation());
		At = *Where;
	}
	else
	{
		// No aim (the scripted run, an old call): the parcel that already coincides with this build's home.
		Chosen = HomeLot(Index);
	}
	if (Chosen != INDEX_NONE)
	{
		Lots[Chosen].Occupant = Index;
		At = Lots[Chosen].Where;
		Fact.Parcel = Chosen;
	}
	else
	{
		Fact.Parcel = -1;
	}
	At.SetScale3D(FVector::OneVector);
	Fact.Where = At;
	SetBuild(Index, EMJBuildState::Ordered);
	if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_Place"), 0.9f); }
	if (AMJPlayerController* PC = Player()) { PC->Rumble(0.4f, 0.15f); }
	Say(Mission->Facts.RobotsOnline() > 0 ? TEXT("comp.build.ordered") : TEXT("comp.build.norobot"), { BuildName(Index) });
	for (AMJRobot* Each : Robots) { if (Each) { Each->Replan(); } }
}

int32 AMJGameMode::CarriedKit() const
{
	for (int32 i = 0; i < MJIds::NumBuilds; ++i)
	{
		if (Mission->Facts.BuildState(i) == EMJBuildState::Carried) { return i; }
	}
	return -1;
}

// ---------------------------------------------------------------------------------------------
// City plan: one hidden gold ghost per parcel, flat gold strips for the roads.

void AMJGameMode::ReleaseLot(int32 Build)
{
	for (FMJLot& Lot : Lots)
	{
		if (Lot.Occupant == Build) { Lot.Occupant = -1; }
	}
	if (Mission && Mission->Facts.Builds.IsValidIndex(Build))
	{
		Mission->Facts.Builds[Build].Parcel = -1;
	}
}

int32 AMJGameMode::LotUnder(int32 Build, const FVector& At) const
{
	if (Build < 0 || Build >= MJIds::NumBuilds)
	{
		return INDEX_NONE;
	}
	const FName Want(MJIds::LotType(Build));
	if (Want.IsNone())
	{
		return INDEX_NONE;
	}
	// A tunnel kit never takes a drill, and a drill kit (there is none) never takes a portal.
	const bool bPortal = Want == FName(TEXT("tbm_portal"));
	int32 Best = INDEX_NONE;
	float BestArea = TNumericLimits<float>::Max();
	for (int32 LotIndex = 0; LotIndex < Lots.Num(); ++LotIndex)
	{
		const FMJLot& Lot = Lots[LotIndex];
		if (Lot.Type != Want || Lot.bTaken || Lot.Occupant >= 0 || !LotHolds(Lot, At))
		{
			continue;
		}
		if (bPortal && Lot.bDrill)
		{
			continue;
		}
		if (Lot.bDrill && !bPortal && Want != FName(TEXT("drill")))
		{
			continue;
		}
		if (Lot.AreaM2() < BestArea)
		{
			Best = LotIndex;
			BestArea = Lot.AreaM2();
		}
	}
	return Best;
}

int32 AMJGameMode::HomeLot(int32 Build) const
{
	const int32 Inside = BuildHome.IsValidIndex(Build) ? LotUnder(Build, BuildHome[Build].GetLocation()) : INDEX_NONE;
	if (Inside != INDEX_NONE)
	{
		return Inside;
	}
	if (!BuildHome.IsValidIndex(Build) || Build < 0 || Build >= MJIds::NumBuilds)
	{
		return INDEX_NONE;
	}
	const FName Want(MJIds::LotType(Build));
	int32 Best = INDEX_NONE;
	float BestDist = 800.0f; // 8 m: close enough to call it the same stand
	const FVector Home = BuildHome[Build].GetLocation();
	for (int32 LotIndex = 0; LotIndex < Lots.Num(); ++LotIndex)
	{
		const FMJLot& Lot = Lots[LotIndex];
		if (Lot.Type != Want || Lot.bTaken || Lot.Occupant >= 0 || Lot.bDrill)
		{
			continue;
		}
		const float Dist = FVector::Dist2D(Lot.Where.GetLocation(), Home);
		if (Dist < BestDist)
		{
			Best = LotIndex;
			BestDist = Dist;
		}
	}
	return Best;
}

FTransform AMJGameMode::LotTransform(int32 Lot) const
{
	return Lots.IsValidIndex(Lot) ? Lots[Lot].Where : FTransform::Identity;
}

void AMJGameMode::SetCityPlan(bool bOn, int32 Kit)
{
	bCityPlan = bOn;
	PlanKit = bOn ? Kit : -1;
	if (!bOn) { PlanAim = -1; }
	RefreshCityPlan();
}

void AMJGameMode::SetPlanAim(int32 Lot)
{
	if (PlanAim == Lot)
	{
		return;
	}
	PlanAim = Lot;
	if (bCityPlan) { RefreshCityPlan(); }
}

void AMJGameMode::RefreshCityPlan()
{
	const FName Want = (PlanKit >= 0 && PlanKit < MJIds::NumBuilds) ? FName(MJIds::LotType(PlanKit)) : NAME_None;
	for (int32 LotIndex = 0; LotIndex < Lots.Num(); ++LotIndex)
	{
		const FMJLot& Lot = Lots[LotIndex];
		AMJThing* Ghost = PlanGhosts.IsValidIndex(Lot.Ghost) ? PlanGhosts[Lot.Ghost].Get() : nullptr;
		if (!Ghost)
		{
			continue;
		}
		// A claimed slot hides its sheet: the kit outline, then the building, stands there.
		const bool bShow = bCityPlan && Lot.Occupant < 0 && LotIndex != PlanAim;
		Ghost->SetActorHiddenInGame(!bShow);
		if (!bShow)
		{
			continue;
		}
		const bool bMatch = !Want.IsNone() && Lot.Type == Want && !Lot.bTaken;
		float Opacity = Lot.bTaken ? 0.07f : 0.16f;
		FLinearColor Colour = Gold;
		if (bMatch)
		{
			Opacity = 0.55f;
			Colour = GoldHot;
		}
		Ghost->SetGhostColour(Colour, Opacity);
	}
	for (AMJThing* Strip : RoadGhosts)
	{
		if (!Strip)
		{
			continue;
		}
		Strip->SetActorHiddenInGame(!bCityPlan);
		if (bCityPlan) { Strip->SetGhostColour(Gold, 0.22f); }
	}
}

void AMJGameMode::BindLotsFromFacts()
{
	for (FMJLot& Lot : Lots)
	{
		if (Lot.Occupant >= 0) { Lot.Occupant = -1; }
	}
	if (!Mission)
	{
		return;
	}
	for (int32 BuildIndex = 0; BuildIndex < MJIds::NumBuilds && Mission->Facts.Builds.IsValidIndex(BuildIndex); ++BuildIndex)
	{
		FMJBuildFact& Fact = Mission->Facts.Builds[BuildIndex];
		if (Fact.State != EMJBuildState::Ordered && Fact.State != EMJBuildState::Built)
		{
			continue;
		}
		int32 Slot = Fact.Parcel;
		// An old save has no parcel: a gold build keeps the stand it was given.
		if (!Lots.IsValidIndex(Slot) && MJIds::Builds[BuildIndex].bGold)
		{
			Slot = HomeLot(BuildIndex);
			if (Lots.IsValidIndex(Slot))
			{
				Fact.Where = Lots[Slot].Where;
				Fact.Where.SetScale3D(FVector::OneVector);
				if (AMJThing* Building = Thing(MJIds::Builds[BuildIndex].Id))
				{
					Building->SetActorTransform(Fact.Where);
				}
			}
		}
		if (Lots.IsValidIndex(Slot) && Lots[Slot].Occupant < 0 && Lots[Slot].Type == FName(MJIds::LotType(BuildIndex)))
		{
			Lots[Slot].Occupant = BuildIndex;
			Fact.Parcel = Slot;
		}
	}
}

void AMJGameMode::SpawnCityPlan(const TSharedPtr<FJsonObject>& Site)
{
	Lots.Reset();
	PlanGhosts.Reset();
	RoadGhosts.Reset();
	if (!Site.IsValid() || !GetWorld())
	{
		return;
	}
	const TSharedPtr<FJsonObject>* City = nullptr;
	if (!Site->TryGetObjectField(TEXT("cityPlan"), City) || !City || !City->IsValid())
	{
		return;
	}
	const TSharedPtr<FJsonObject> CityObj = *City;
	FVector CityCentre(-60.0f * 100.0f, 20.0f * 100.0f, 0.0f);
	float ApothemCm = 267.9f * 100.0f;
	const TSharedPtr<FJsonObject>* CentreObj = nullptr;
	if (CityObj->TryGetObjectField(TEXT("center"), CentreObj) && CentreObj && CentreObj->IsValid())
	{
		CityCentre.X = JsonNumber(*CentreObj, TEXT("x"), -60.0) * 100.0;
		CityCentre.Y = JsonNumber(*CentreObj, TEXT("y"), 20.0) * 100.0;
	}
	const TSharedPtr<FJsonObject>* OctagonObj = nullptr;
	if (CityObj->TryGetObjectField(TEXT("octagon"), OctagonObj) && OctagonObj && OctagonObj->IsValid())
	{
		ApothemCm = JsonNumber(*OctagonObj, TEXT("apothem"), 267.9) * 100.0;
	}

	UStaticMesh* Sheet = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
	auto RaiseGhost = [this](UStaticMesh* Mesh, const FTransform& Where, const FVector& Scale) -> AMJThing*
	{
		if (!Mesh)
		{
			return nullptr;
		}
		AMJThing* Ghost = GetWorld()->SpawnActor<AMJThing>(AMJThing::StaticClass(), Where);
		if (!Ghost || !Ghost->Mesh)
		{
			return nullptr;
		}
		Ghost->Mesh->SetStaticMesh(Mesh);
		Ghost->Mesh->SetRelativeRotation(FRotator(0.0f, MeshYaw, 0.0f));
		Ghost->SetActorScale3D(Scale);
		Ghost->MakeGhost(Gold);
		Ghost->SetActorHiddenInGame(true);
		Ghost->SetActorEnableCollision(false);
		return Ghost;
	};

	int32 DrillsSkipped = 0;
	const TArray<TSharedPtr<FJsonValue>>* Parcels = nullptr;
	if (CityObj->TryGetArrayField(TEXT("parcels"), Parcels) && Parcels)
	{
		for (const TSharedPtr<FJsonValue>& Value : *Parcels)
		{
			const TSharedPtr<FJsonObject> Obj = Value.IsValid() ? Value->AsObject() : nullptr;
			if (!Obj.IsValid())
			{
				continue;
			}
			FMJLot Lot;
			FString IdText;
			FString TypeText;
			Obj->TryGetStringField(TEXT("id"), IdText);
			Obj->TryGetStringField(TEXT("type"), TypeText);
			Lot.Id = FName(*IdText);
			Lot.Type = FName(*TypeText);
			Lot.bDrill = TypeText == TEXT("drill");
			Lot.WidthM = static_cast<float>(JsonNumber(Obj, TEXT("w"), 10.0));
			Lot.DepthM = static_cast<float>(JsonNumber(Obj, TEXT("h"), 10.0));
			if (Lot.WidthM < 1.0f || Lot.DepthM < 1.0f)
			{
				continue;
			}
			FVector At(JsonNumber(Obj, TEXT("x")) * 100.0, JsonNumber(Obj, TEXT("y")) * 100.0, 0.0);
			// Drills stay on the ice, outside the city octagon. A drill inside the city is not drawn.
			if (Lot.bDrill && FVector::Dist2D(At, CityCentre) < ApothemCm)
			{
				++DrillsSkipped;
				UE_LOG(LogMJ, Warning, TEXT("City plan: drill parcel %s is inside the city; not drawn"), *IdText);
				continue;
			}
			At.Z = GroundZ(At) + 20.0f;
			const float YawDeg = static_cast<float>(JsonNumber(Obj, TEXT("yaw")));
			Lot.Where = FTransform(FRotator(0.0f, YawDeg, 0.0f), At);
			const TArray<TSharedPtr<FJsonValue>>* ThingList = nullptr;
			if (Obj->TryGetArrayField(TEXT("things"), ThingList) && ThingList)
			{
				for (const TSharedPtr<FJsonValue>& ThingValue : *ThingList)
				{
					if (!ThingValue.IsValid())
					{
						continue;
					}
					const FString ThingId = ThingValue->AsString();
					if (ThingId.IsEmpty())
					{
						continue;
					}
					bool bBuildThing = false;
					for (int32 BuildIndex = 0; BuildIndex < MJIds::NumBuilds; ++BuildIndex)
					{
						if (ThingId == MJIds::Builds[BuildIndex].Id) { bBuildThing = true; break; }
					}
					// A hidden kit (not built yet) does not occupy the slot. A standing drill, ship or hub does.
					if (!bBuildThing)
					{
						if (const AMJThing* Standing = Thing(FName(*ThingId)))
						{
							if (!Standing->IsHidden()) { Lot.bTaken = true; }
						}
					}
				}
			}
			const FString MeshName = MeshForLot(TypeText);
			UStaticMesh* Mesh = MeshName.IsEmpty() ? Sheet : FindMesh(MeshName);
			if (!Mesh) { Mesh = Sheet; }
			FVector Scale(1.0f, 1.0f, 1.0f);
			bool bSheet = Mesh == Sheet;
			if (Mesh)
			{
				const FBoxSphereBounds Bounds = Mesh->GetBounds();
				const float SpanX = FMath::Max(1.0f, Bounds.BoxExtent.X * 2.0f);
				const float SpanY = FMath::Max(1.0f, Bounds.BoxExtent.Y * 2.0f);
				Scale.X = Lot.DepthM * 100.0f / SpanX;
				Scale.Y = Lot.WidthM * 100.0f / SpanY;
				Scale.Z = bSheet ? 1.0f : FMath::Clamp(FMath::Min(Scale.X, Scale.Y), 0.2f, 6.0f);
			}
			if (AMJThing* Ghost = RaiseGhost(Mesh, Lot.Where, Scale))
			{
				Lot.Ghost = PlanGhosts.Num();
				PlanGhosts.Add(Ghost);
			}
			Lots.Add(Lot);
		}
	}

	int32 Strips = 0;
	const TArray<TSharedPtr<FJsonValue>>* Lines = nullptr;
	if (Sheet && CityObj->TryGetArrayField(TEXT("lines"), Lines) && Lines)
	{
		for (const TSharedPtr<FJsonValue>& Value : *Lines)
		{
			const TSharedPtr<FJsonObject> Obj = Value.IsValid() ? Value->AsObject() : nullptr;
			if (!Obj.IsValid())
			{
				continue;
			}
			FString Kind;
			Obj->TryGetStringField(TEXT("kind"), Kind);
			if (Kind != TEXT("road"))
			{
				continue;
			}
			const TArray<TSharedPtr<FJsonValue>>* Points = nullptr;
			if (!Obj->TryGetArrayField(TEXT("points"), Points) || !Points)
			{
				continue;
			}
			TArray<FVector> Knots;
			for (const TSharedPtr<FJsonValue>& PointValue : *Points)
			{
				if (!PointValue.IsValid())
				{
					continue;
				}
				const TArray<TSharedPtr<FJsonValue>>& Pair = PointValue->AsArray();
				if (Pair.Num() < 2 || !Pair[0].IsValid() || !Pair[1].IsValid())
				{
					continue;
				}
				FVector Knot(Pair[0]->AsNumber() * 100.0, Pair[1]->AsNumber() * 100.0, 0.0);
				Knot.Z = GroundZ(Knot);
				Knots.Add(Knot);
			}
			for (int32 KnotIndex = 0; KnotIndex + 1 < Knots.Num(); ++KnotIndex)
			{
				const FVector From = Knots[KnotIndex];
				const FVector To = Knots[KnotIndex + 1];
				const float Span = FVector::Dist2D(From, To);
				if (Span < 80.0f)
				{
					continue;
				}
				// Short pieces follow the ground. A long side is cut so each piece can sit on its own height.
				const int32 Pieces = FMath::Clamp(FMath::CeilToInt(Span / 4000.0f), 1, 24);
				for (int32 Piece = 0; Piece < Pieces; ++Piece)
				{
					const float A = static_cast<float>(Piece) / static_cast<float>(Pieces);
					const float B = static_cast<float>(Piece + 1) / static_cast<float>(Pieces);
					FVector Start = FMath::Lerp(From, To, A);
					FVector End = FMath::Lerp(From, To, B);
					Start.Z = GroundZ(Start);
					End.Z = GroundZ(End);
					const FVector Along = End - Start;
					const float Length = Along.Size2D();
					if (Length < 40.0f)
					{
						continue;
					}
					const FVector Mid = (Start + End) * 0.5f + FVector(0.0f, 0.0f, 25.0f);
					const FVector Forward = FVector(Along.X, Along.Y, End.Z - Start.Z).GetSafeNormal();
					const FVector Side = FVector::CrossProduct(FVector::UpVector, FVector(Forward.X, Forward.Y, 0.0f)).GetSafeNormal();
					const FVector Up = FVector::CrossProduct(Forward, Side).GetSafeNormal();
					const FMatrix Axes(Forward, Side, Up, FVector::ZeroVector);
					// The engine plane is 1 m by 1 m. X runs along the road, Y across it (8 m).
					const FVector RoadScale(Length / 100.0f, 8.0f, 1.0f);
					const FTransform Strip(Axes.Rotator(), Mid, RoadScale);
					if (AMJThing* Ghost = RaiseGhost(Sheet, Strip, RoadScale))
					{
						RoadGhosts.Add(Ghost);
						++Strips;
					}
				}
			}
		}
	}

	for (int32 BuildIndex = 0; BuildIndex < MJIds::NumBuilds; ++BuildIndex)
	{
		if (!MJIds::Builds[BuildIndex].bGold || !BuildHome.IsValidIndex(BuildIndex))
		{
			continue;
		}
		const int32 Slot = HomeLot(BuildIndex);
		const float Metres = Slot == INDEX_NONE ? -1.0f : FVector::Dist2D(Lots[Slot].Where.GetLocation(), BuildHome[BuildIndex].GetLocation()) / 100.0f;
		UE_LOG(LogMJ, Log, TEXT("City plan: %s home parcel %s (%.1f m)"), MJIds::Builds[BuildIndex].Id, Slot == INDEX_NONE ? TEXT("NONE") : *Lots[Slot].Id.ToString(), Metres);
	}
	UE_LOG(LogMJ, Log, TEXT("City plan: %d parcels, %d road strips, %d drills skipped"), Lots.Num(), Strips, DrillsSkipped);
}

// ---------------------------------------------------------------------------------------------
// Charging

void AMJGameMode::ChargePoints(TArray<FMJChargePoint>& Out) const
{
	const FMJFacts& F = Mission->Facts;
	const float SunNow = Sunlight();
	if (const AMJThing* Cargo = Thing(TEXT("CargoShip")))
	{
		// The cargo ship's dock: slow, but always there for the robots.
		FMJChargePoint Point;
		Point.Where = Cargo->GetActorLocation() + Cargo->GetActorForwardVector() * 900.0f;
		Point.Rate = 1.3f;
		Point.bRobotsOnly = true;
		Point.NameKey = TEXT("charge.cargo");
		Out.Add(Point);
	}
	if (const AMJThing* Charger = Thing(TEXT("CabinCharger")))
	{
		// The cabin's fixed panel and charger: the truck sleeps plugged in. No store, so nothing at night.
		FMJChargePoint Point;
		Point.Where = Charger->GetActorLocation();
		Point.Rate = MJIds::CabinChargeRate * SunNow;
		Point.NameKey = TEXT("charge.cabin");
		Out.Add(Point);
	}
	if (const AMJThing* Charger = Thing(TEXT("FieldCharger")))
	{
		// Already in place in the refinery yard, half way round the usual loop (brief 3.2 point 2): two panels, no store.
		FMJChargePoint Point;
		Point.Where = Charger->GetActorLocation();
		Point.Rate = MJIds::FieldChargeRate * SunNow;
		Point.NameKey = TEXT("charge.field");
		Out.Add(Point);
	}
	const bool bHubSun = F.IsBuilt(MJIds::SolarA) || F.IsBuilt(MJIds::SolarB);
	for (int32 i = 0; i < MJIds::NumBuilds; ++i)
	{
		if (!F.IsBuilt(i))
		{
			continue;
		}
		FMJChargePoint Point;
		Point.Where = BuildLocation(i);
		if (MJIds::Builds[i].bSolar)
		{
			Point.Rate = (MJIds::Builds[i].bGold ? 3.2f : 2.2f) * SunNow;
			Point.NameKey = MJIds::Builds[i].bGold ? TEXT("charge.array") : TEXT("charge.portable");
			Out.Add(Point);
		}
		else if (i == MJIds::ChargeStation && bHubSun)
		{
			// The station keeps what the hub arrays make: it also charges at night.
			Point.Rate = 2.6f;
			Point.NameKey = TEXT("charge.station");
			Out.Add(Point);
		}
	}
	if (F.bPanelsDug)
	{
		if (const AMJThing* Panels = Thing(TEXT("BuriedPanels")))
		{
			FMJChargePoint Point;
			Point.Where = Panels->GetActorLocation();
			Point.Rate = 2.0f * SunNow;
			Point.bRobotsOnly = true;
			Point.NameKey = TEXT("charge.array");
			Out.Add(Point);
		}
	}
}

float AMJGameMode::TruckChargeRate(FString* SourceKey) const
{
	if (!Truck)
	{
		return 0.0f;
	}
	// The roof cells: something, never enough.
	float Rate = 0.07f * Sunlight();
	FString Source = Rate > 0.01f ? TEXT("charge.roof") : TEXT("");
	if (FMath::Abs(Truck->SpeedMs()) < 0.5f)
	{
		TArray<FMJChargePoint> Points;
		ChargePoints(Points);
		float Best = 0.0f;
		for (const FMJChargePoint& Point : Points)
		{
			if (!Point.bRobotsOnly && Point.Rate > Best && FVector::Dist2D(Point.Where, Truck->GetActorLocation()) < 1700.0f)
			{
				Best = Point.Rate;
				Source = Point.NameKey;
			}
		}
		Rate += Best * 0.75f;
	}
	if (SourceKey) { *SourceKey = Source; }
	return Rate;
}

bool AMJGameMode::RobotCharge(AMJRobot* Robot, float DeltaSeconds)
{
	if (!Robot || !Mission || !Mission->Facts.Robots.IsValidIndex(Robot->Index))
	{
		return false;
	}
	TArray<FMJChargePoint> Points;
	ChargePoints(Points);
	for (const FMJChargePoint& Point : Points)
	{
		if (Point.Rate > 0.05f && FVector::Dist2D(Point.Where, Robot->GetActorLocation()) < 900.0f)
		{
			FMJRobotFact& Fact = Mission->Facts.Robots[Robot->Index];
			Fact.Battery = FMath::Min(100.0f, Fact.Battery + Point.Rate * WorkScale * DeltaSeconds);
			return true;
		}
	}
	return false;
}

// ---------------------------------------------------------------------------------------------
// Robots: one decision (MJAgency::Decide). The sheet picks; the world only lists the jobs.
void AMJGameMode::PlanRobot(AMJRobot* Robot)
{
	if (!Robot || !Mission || !Mission->Facts.Robots.IsValidIndex(Robot->Index))
	{
		return;
	}
	const FMJRobotFact& Fact = Mission->Facts.Robots[Robot->Index];
	if (Fact.Link != 2 || Fact.bFlat)
	{
		return;
	}
	const FVector Here = Robot->GetActorLocation();
	const bool bThreatened = Robot->ThreatAgo < MJAgency::ThreatCalm;

	MJAgency::FJob Drop;
	bool bDrop = false;
	if (Robot->bHasIce)
	{
		const int32 Drill = Robot->Task().Kind == EMJTask::IceDrop
			? (Robot->Task().Index == 1 ? 0 : 1)
			: (FVector::Dist2D(Here, PlaceLocation(TEXT("Drill1"))) < FVector::Dist2D(Here, PlaceLocation(TEXT("Drill2"))) ? 0 : 1);
		const int32 Refinery = Drill == 0 ? 1 : 0;
		Drop.Kind = EMJTask::IceDrop;
		Drop.Index = Refinery;
		Drop.Reach = 150.0f;
		Drop.Seconds = 3.0f;
		if (const AMJThing* Plant = Thing(*FString::Printf(TEXT("Refinery%d"), Refinery + 1)))
		{
			FVector Hopper = Plant->GetActorLocation() + Plant->GetActorForwardVector() * (700.0f + 110.0f * Robot->Index);
			Hopper.Z = GroundZ(Hopper);
			Drop.Goal = Hopper;
		}
		Drop.Distance = FVector::Dist2D(Here, Drop.Goal);
		bDrop = true;
	}

	MJAgency::FJob Flee;
	bool bFleeTo = false;
	if (bThreatened)
	{
		const EMJThreatAct Act = MJAgency::ThreatOf(Fact);
		if (Act == EMJThreatAct::Flee || Act == EMJThreatAct::FleeAlarm)
		{
			const FVector Hub = PlaceLocation(TEXT("HubPile"));
			const FVector Threat = Robot->ThreatFrom;
			FVector Away = Here - Threat;
			Away.Z = 0.0f;
			if (Away.SizeSquared() < 1.0f)
			{
				Away = -Robot->GetActorForwardVector();
				Away.Z = 0.0f;
			}
			Away = Away.GetSafeNormal();
			const FVector ToHub = (Hub - Here).GetSafeNormal2D();
			const FVector ThreatDir = (Threat - Here).GetSafeNormal2D();
			FVector Goal;
			if (!ToHub.IsNearlyZero() && FVector::DotProduct(ToHub, ThreatDir) <= 0.35f && FVector::Dist2D(Here, Hub) < 1800.0f)
			{
				Goal = RingSpot(Hub, 650.0f, Robot->Index);
			}
			else if (!ToHub.IsNearlyZero() && FVector::DotProduct(ToHub, ThreatDir) <= 0.35f)
			{
				Goal = Here + (ToHub * 0.7f + Away * 0.3f).GetSafeNormal() * 1800.0f;
			}
			else
			{
				Goal = Here + Away * 1800.0f;
			}
			Goal.Z = GroundZ(Goal);
			Flee.Kind = EMJTask::Flee;
			Flee.Goal = Goal;
			Flee.Reach = 180.0f;
			bFleeTo = true;
		}
	}

	// A kit in its hands whose build was called off, or already has its kit: put it back, the hands are free again.
	if (Robot->PartsFor >= 0 && (!Mission->Facts.Builds.IsValidIndex(Robot->PartsFor)
		|| Mission->Facts.Builds[Robot->PartsFor].State != EMJBuildState::Ordered || Mission->Facts.Builds[Robot->PartsFor].Progress > 0.0f))
	{
		Robot->PartsFor = -1;
		DressCarry(Robot, -1);
		Robot->ShowLoad(Robot->bHasIce);
	}

	TArray<MJAgency::FJob> Jobs;
	{
		TArray<FMJChargePoint> Points;
		ChargePoints(Points);
		for (const FMJChargePoint& Point : Points)
		{
			if (Point.Rate <= 0.05f)
			{
				continue;
			}
			MJAgency::FJob Job;
			Job.Priority = EMJPriority::Recharge;
			Job.Kind = EMJTask::Charge;
			Job.Goal = RingSpot(Point.Where, 420.0f, Robot->Index);
			Job.Reach = 160.0f;
			Job.Distance = FVector::Dist2D(Point.Where, Here);
			Jobs.Add(Job);
		}
	}
	for (int32 i = 0; i < MJIds::NumBuilds; ++i)
	{
		if (Mission->Facts.Builds[i].State != EMJBuildState::Ordered)
		{
			continue;
		}
		const FMJBuildDef& Def = MJIds::Builds[i];
		MJAgency::FJob Job;
		Job.Priority = EMJPriority::Urbanise;
		Job.Index = i;
		Job.Reach = 140.0f;
		const AMJThing* Pile = FString(Def.Pile).IsEmpty() ? nullptr : Thing(Def.Pile);
		if (Pile && Mission->Facts.Builds[i].Progress <= 0.0f)
		{
			continue; // the kit is not on its place yet: that is Transport's job (HaulFor), not Urbanise's
		}
		{
			const AMJThing* Building = Thing(Def.Id);
			Job.Kind = EMJTask::Build;
			Job.Goal = RingSpot(BuildLocation(i), (Building ? Building->Footprint() : 300.0f) + 130.0f, Robot->Index);
		}
		Job.Distance = FVector::Dist2D(Here, Job.Goal);
		Job.bNeedsTwo = Job.Kind == EMJTask::Build && MJAgency::BuildNeedsTwo(Def);
		if (Job.bNeedsTwo)
		{
			for (const AMJRobot* Other : Robots)
			{
				if (!Other || Other == Robot || !Mission->Facts.Robots.IsValidIndex(Other->Index)) { continue; }
				const FMJRobotFact& OtherFact = Mission->Facts.Robots[Other->Index];
				const EMJTask OtherKind = Other->Task().Kind;
				const bool bFree = OtherFact.Link == 2 && !OtherFact.bFlat && !Other->bHunker
					&& (OtherKind == EMJTask::None || OtherKind == EMJTask::Follow || (OtherKind == EMJTask::Build && Other->Task().Index == i));
				if (!bFree) { continue; }
				const float D = FVector::Dist2D(Other->GetActorLocation(), Job.Goal);
				if (Job.PartnerDistance < 0.0f || D < Job.PartnerDistance) { Job.PartnerDistance = D; }
			}
		}
		Jobs.Add(Job);
	}
	for (int32 d = 0; d < 2; ++d)
	{
		const int32 Refinery = d == 0 ? 1 : 0;
		const FMJFacts& Run = Mission->Facts;
		if (!Run.HasDrill(d) || Run.RefineryFuel[Refinery] + Run.RefineryIce[Refinery] * MJIds::FuelPerIce >= MJIds::RefineryTank)
		{
			continue;
		}
		int32 Coming = 0;
		for (const AMJRobot* Other : Robots)
		{
			if (Other && Other != Robot && Other->Task().Kind == EMJTask::IceLoad && Other->Task().Index == d)
			{
				++Coming;
			}
		}
		if (Run.DrillIce[d] - Coming < 1.0f)
		{
			continue;
		}
		const AMJThing* DrillThing = Thing(*FString::Printf(TEXT("Drill%d"), d + 1));
		if (!DrillThing)
		{
			continue;
		}
		MJAgency::FJob Job;
		Job.Priority = EMJPriority::Ice;
		Job.Kind = EMJTask::IceLoad;
		Job.Index = d;
		Job.Goal = RingSpot(DrillThing->GetActorLocation(), DrillThing->Footprint() + 120.0f, Robot->Index);
		Job.Reach = 140.0f;
		Job.Seconds = 3.0f;
		Job.Distance = FVector::Dist2D(Here, PlaceLocation(*FString::Printf(TEXT("Drill%d"), d + 1)));
		Jobs.Add(Job);
	}
	{
		MJAgency::FJob Job;
		Job.Priority = EMJPriority::Follow;
		Job.Kind = EMJTask::Follow;
		Job.Goal = PlayerLocation();
		Job.Reach = 360.0f + 140.0f * Robot->Index;
		Job.Distance = FVector::Dist2D(Here, Job.Goal);
		Jobs.Add(Job);
	}
	{
		// Transport: the kit goes from its pile onto the place the player chose. Fetch at the pile, then Haul to the plan.
		FMJHaul Haul;
		if (Fact.IsOn(EMJPriority::Transport) && MJBuild::DescribeHaul(*this, *Robot, Haul) && Haul.bValid)
		{
			MJAgency::FJob Job;
			Job.Priority = EMJPriority::Transport;
			Job.Kind = Robot->PartsFor == Haul.Build ? EMJTask::Haul : EMJTask::Fetch;
			Job.Index = Haul.Build;
			Job.Goal = Haul.Goal;
			Job.Reach = MJBuild::HaulReachCm;
			Job.Seconds = MJBuild::HaulSeconds;
			Job.Distance = Haul.Distance;
			Jobs.Add(Job);
		}
	}

	const MJAgency::FChoice Choice = MJAgency::Decide(Fact, Fact.Battery, Robot->bHasIce, bDrop ? &Drop : nullptr,
		bThreatened, bFleeTo ? &Flee : nullptr, Jobs);

	if (Choice.bAlarm && !Robot->bThreatAlarmed)
	{
		Robot->bThreatAlarmed = true;
		if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_Warn")); }
		Say(TEXT("comp.robot.alarm"), { MJ::RobotNumber(Robot->Index) });
	}
	if (Choice.bHunker)
	{
		Robot->bHunker = true;
		if (Robot->Task().Kind != EMJTask::None)
		{
			Robot->SetTask(FMJRobotTask());
		}
		return;
	}
	Robot->bHunker = false;
	if (Choice.Kind == EMJTask::None)
	{
		if (Robot->Task().Kind != EMJTask::None)
		{
			Robot->SetTask(FMJRobotTask());
		}
		return;
	}
	FMJRobotTask Task;
	Task.Kind = Choice.Kind;
	Task.Index = Choice.Index;
	Task.Goal = Choice.Goal;
	Task.Reach = Choice.Reach;
	Task.Seconds = Choice.Seconds;
	Robot->SetTask(Task);
}


bool AMJGameMode::RobotWork(AMJRobot* Robot, float DeltaSeconds)
{
	if (!Robot || !Mission)
	{
		return true;
	}
	FMJFacts& F = Mission->Facts;
	const FMJRobotTask& Task = Robot->Task();
	const float Step = DeltaSeconds * WorkScale;
	switch (Task.Kind)
	{
	case EMJTask::Build:
	{
		if (!F.Builds.IsValidIndex(Task.Index))
		{
			return true;
		}
		FMJBuildFact& Fact = F.Builds[Task.Index];
		if (Fact.State != EMJBuildState::Ordered)
		{
			return true; // finished by another pair of hands
		}
		Fact.Progress += Step;
		if (Fx && FMath::FRand() < DeltaSeconds * 5.0f)
		{
			// Welding points and a little dust where the work is.
			const FVector At = Robot->GetActorLocation() + Robot->GetActorForwardVector() * 110.0f + FVector(FMath::FRandRange(-40.0f, 40.0f), FMath::FRandRange(-40.0f, 40.0f), FMath::FRandRange(60.0f, 150.0f));
			Fx->Spark(At, FVector(FMath::FRandRange(-120.0f, 120.0f), FMath::FRandRange(-120.0f, 120.0f), FMath::FRandRange(80.0f, 260.0f)), 0.5f, 9.0f, FLinearColor(1.0f, 0.75f, 0.4f));
			Fx->Puff(At - FVector(0, 0, 60.0f), FVector(0, 0, 30.0f), 1.4f, 30.0f, 140.0f, 0.16f);
		}
		if (Fact.Progress >= MJIds::Builds[Task.Index].Seconds)
		{
			SetBuild(Task.Index, EMJBuildState::Built);
			const FVector Where = BuildLocation(Task.Index);
			if (UMJAudio* Audio = UMJAudio::Get(this))
			{
				Audio->PlayAt(TEXT("A_Assemble"), Where, 1.0f);
				Audio->Play(TEXT("A_Build_Done"), 0.8f);
			}
			Say(TEXT("comp.build.done"), { BuildName(Task.Index), FString::FromInt(F.BuiltCount()) });
			Event(Task.Index == MJIds::TunnelMachine ? TEXT("tunnel_built") : (F.BuiltCount() == 1 ? TEXT("first_build") : TEXT("build")));
			// The hub's last required piece: show the base (brief 3.3). Only on that transition, so a load never replays it.
			if (MJIds::Builds[Task.Index].bRequired)
			{
				bool bAll = true;
				for (int32 i = 0; i < MJIds::NumBuilds; ++i) { if (MJIds::Builds[i].bRequired && !F.IsBuilt(i)) { bAll = false; } }
				if (bAll) { StartHubShot(); }
			}
			Mission->Advance();
			return true;
		}
		return false;
	}
	case EMJTask::Fetch:
	case EMJTask::Haul:
	case EMJTask::IceLoad:
	case EMJTask::IceDrop:
		Robot->WorkLeft -= Step;
		return Robot->WorkLeft <= 0.0f;
	default:
		return true;
	}
}

void AMJGameMode::RobotDone(AMJRobot* Robot)
{
	if (!Robot || !Mission)
	{
		return;
	}
	FMJFacts& F = Mission->Facts;
	const FMJRobotTask Task = Robot->Task();
	switch (Task.Kind)
	{
	case EMJTask::Fetch:
		Robot->PartsFor = Task.Index;
		DressCarry(Robot, Task.Index);
		Robot->ShowLoad(true); // the folded kit, on its back
		if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->PlayAt(TEXT("A_Pickup"), Robot->GetActorLocation(), 0.6f, 0.8f); }
		break;
	case EMJTask::Haul:
		Robot->PartsFor = -1;
		DressCarry(Robot, -1);
		Robot->ShowLoad(Robot->bHasIce);
		if (F.Builds.IsValidIndex(Task.Index) && F.Builds[Task.Index].State == EMJBuildState::Ordered)
		{
			// Set down on the plan, still folded. Any progress above zero means "the kit is here": Urbanise takes it from there.
			F.Builds[Task.Index].Progress = FMath::Max(F.Builds[Task.Index].Progress, MJCityUnfold::KitDown);
			if (UnfoldStep.IsValidIndex(Task.Index)) { UnfoldStep[Task.Index] = -1; }
			ShowBuilding(Task.Index);
			if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->PlayAt(TEXT("A_Place"), BuildLocation(Task.Index), 0.9f); }
			if (Fx) { Fx->Puff(BuildLocation(Task.Index), FVector(0.0f, 0.0f, 40.0f), 1.6f, 60.0f, 260.0f, 0.2f); }
			for (AMJRobot* Each : Robots) { if (Each) { Each->Replan(); } }
		}
		break;
	case EMJTask::Build:
		Robot->PartsFor = -1;
		break;
	case EMJTask::IceLoad:
		if (Task.Index >= 0 && Task.Index < 2 && F.DrillIce[Task.Index] >= 1.0f)
		{
			F.DrillIce[Task.Index] -= 1.0f;
			Robot->bHasIce = true;
			DressCarry(Robot, -1);
			Robot->ShowLoad(true);
			if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->PlayAt(TEXT("A_Pickup"), Robot->GetActorLocation(), 0.6f, 0.8f); }
		}
		break;
	case EMJTask::IceDrop:
		if (Robot->bHasIce && Task.Index >= 0 && Task.Index < 2)
		{
			Robot->bHasIce = false;
			Robot->ShowLoad(false);
			F.RefineryIce[Task.Index] += 1.0f;
			if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->PlayAt(TEXT("A_Hitch"), Robot->GetActorLocation(), 0.5f, 1.2f); }
		}
		break;
	default:
		break;
	}
	// Ask at once what comes next (the chain: crates then site, drill then refinery).
	Robot->SetTask(FMJRobotTask());
	PlanRobot(Robot);
}

void AMJGameMode::MovePriority(int32 RobotIndex, int32 Row, int32 Direction)
{
	if (!Mission || !Mission->Facts.Robots.IsValidIndex(RobotIndex))
	{
		return;
	}
	TArray<EMJPriority>& Order = Mission->Facts.Robots[RobotIndex].Order;
	const int32 Target = Row + Direction;
	if (!Order.IsValidIndex(Row) || !Order.IsValidIndex(Target))
	{
		return;
	}
	Order.Swap(Row, Target);
	if (Order.Num() >= 4)
	{
		UE_LOG(LogMJ, Log, TEXT("Robot %s priorities: %d %d %d %d"), *MJ::RobotNumber(RobotIndex), (int32)Order[0], (int32)Order[1], (int32)Order[2], (int32)Order[3]);
	}
	if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_Comp_Confirm"), 0.6f); }
	if (AMJRobot* Each = Robot(RobotIndex)) { Each->Replan(); }
}

void AMJGameMode::TogglePriority(int32 RobotIndex, int32 Row)
{
	if (!Mission || !Mission->Facts.Robots.IsValidIndex(RobotIndex) || !Mission->Facts.Robots[RobotIndex].Order.IsValidIndex(Row))
	{
		return;
	}
	FMJRobotFact& Fact = Mission->Facts.Robots[RobotIndex];
	const EMJPriority Priority = Fact.Order[Row];
	Fact.Enabled ^= (uint8)(1 << (uint8)Priority);
	UE_LOG(LogMJ, Log, TEXT("Robot %s priority %d: %s"), *MJ::RobotNumber(RobotIndex), (int32)Priority, Fact.IsOn(Priority) ? TEXT("on") : TEXT("off"));
	if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_Comp_Confirm"), 0.6f); }
	if (AMJRobot* Each = Robot(RobotIndex)) { Each->Replan(); }
}

void AMJGameMode::AdjustAgency(int32 RobotIndex, int32 Row, int32 Delta)
{
	if (!Mission || !Mission->Facts.Robots.IsValidIndex(RobotIndex) || Delta == 0)
	{
		return;
	}
	FMJRobotFact& Fact = Mission->Facts.Robots[RobotIndex];
	if (!MJAgency::Adjust(Fact, Row, Delta))
	{
		return;
	}
	UE_LOG(LogMJ, Log, TEXT("Robot %s sheet: wake %.0f, recharge at %.0f, tactic %d"), *MJ::RobotNumber(RobotIndex), Fact.WakeAt, Fact.RechargeAt, (int32)Fact.Threat);
	if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_Comp_Confirm"), 0.6f); }
	if (AMJRobot* Each = Robot(RobotIndex)) { Each->Replan(); }
}

void AMJGameMode::OnThreatened(AMJRobot* Robot, const FVector& From)
{
	if (!Robot || !Mission || !Mission->Facts.Robots.IsValidIndex(Robot->Index))
	{
		return;
	}
	const FMJRobotFact& Fact = Mission->Facts.Robots[Robot->Index];
	if (Fact.Link != 2 || Fact.bFlat)
	{
		return;
	}
	UE_LOG(LogMJ, Log, TEXT("Robot %s threatened (tactic %d)"), *MJ::RobotNumber(Robot->Index), (int32)Fact.Threat);
	Robot->NoteThreat(From);
	PlanRobot(Robot);
}

FText AMJGameMode::TaskText(int32 Index) const
{
	const AMJRobot* Each = Robot(Index);
	if (!Each || !Mission || !Mission->Facts.Robots.IsValidIndex(Index))
	{
		return FText::GetEmpty();
	}
	if (Mission->Facts.Robots[Index].bFlat) { return MJ::T(TEXT("robot.state.flat")); }
	if (Each->bHunker) { return MJ::T(TEXT("robot.task.hunker")); }
	const FMJRobotTask& Task = Each->Task();
	switch (Each->State())
	{
	case EMJRobotState::Offline: return MJ::T(TEXT("robot.state.offline"));
	case EMJRobotState::NoSignal: return MJ::T(TEXT("robot.state.nosignal"));
	case EMJRobotState::Charging: return MJ::T(TEXT("robot.state.charging"));
	case EMJRobotState::Following: return MJ::T(TEXT("robot.state.following"));
	case EMJRobotState::Idle: return MJ::T(TEXT("robot.state.idle"));
	default: break;
	}
	const bool bMoving = Each->State() == EMJRobotState::Travelling;
	switch (Task.Kind)
	{
	case EMJTask::Charge: return MJ::T(TEXT("robot.task.tocharge"));
	case EMJTask::Fetch: return MJ::TF(bMoving ? TEXT("robot.task.tofetch") : TEXT("robot.task.fetch"), { BuildName(Task.Index) });
	case EMJTask::Haul: return MJ::TF(bMoving ? TEXT("robot.task.tohaul") : TEXT("robot.task.haul"), { BuildName(Task.Index) });
	case EMJTask::Build: return MJ::TF(bMoving ? TEXT("robot.task.tobuild") : TEXT("robot.task.build"), { BuildName(Task.Index), FString::FromInt(FMath::RoundToInt(BuildRatio(Task.Index) * 100.0f)) });
	case EMJTask::IceLoad: return MJ::TF(bMoving ? TEXT("robot.task.toice") : TEXT("robot.task.ice"), { FString::FromInt(Task.Index + 1) });
	case EMJTask::IceDrop: return MJ::TF(TEXT("robot.task.drop"), { FString::FromInt(Task.Index + 1) });
	case EMJTask::Flee: return MJ::T(TEXT("robot.task.flee"));
	default: return MJ::T(TEXT("robot.state.idle"));
	}
}

FText AMJGameMode::RobotStatus(int32 Index) const
{
	const AMJRobot* Each = Robot(Index);
	if (!Each || !Mission || !Mission->Facts.Robots.IsValidIndex(Index)) { return FText::GetEmpty(); }
	if (Mission->Facts.Robots[Index].bFlat) { return MJ::T(TEXT("robot.short.flat")); }
	if (Each->bHunker) { return MJ::T(TEXT("robot.short.hunker")); }
	if (Each->Task().Kind == EMJTask::Flee) { return MJ::T(TEXT("robot.short.flee")); }
	switch (Each->State())
	{
	case EMJRobotState::Offline: return MJ::T(TEXT("robot.short.offline"));
	case EMJRobotState::NoSignal: return MJ::T(TEXT("robot.short.nosignal"));
	case EMJRobotState::Idle: return MJ::T(TEXT("robot.short.idle"));
	case EMJRobotState::Charging: return MJ::T(TEXT("robot.short.charging"));
	case EMJRobotState::Following: return MJ::T(TEXT("robot.short.following"));
	case EMJRobotState::Travelling: return MJ::T(TEXT("robot.short.moving"));
	default: return MJ::T(TEXT("robot.short.working"));
	}
}

// ---------------------------------------------------------------------------------------------
// Every frame of play

void AMJGameMode::TickOps(float DeltaSeconds)
{
	if (!Mission)
	{
		return;
	}
	FMJFacts& F = Mission->Facts;
	UMJAudio* Audio = UMJAudio::Get(this);
	const float Step = DeltaSeconds * WorkScale;
	AMJPlayerController* PC = Player();

	// Ice comes up at the running drills; the refineries turn it into fuel.
	for (int32 i = 0; i < 2; ++i)
	{
		if (F.HasDrill(i)) { F.DrillIce[i] = FMath::Min(MJIds::DrillIceRoom, F.DrillIce[i] + Step / 13.0f); }
		const bool bRunning = F.RefineryIce[i] > 0.0f && F.RefineryFuel[i] < MJIds::RefineryTank;
		if (bRunning)
		{
			const float Take = FMath::Min(Step / 11.0f, F.RefineryIce[i]);
			F.RefineryIce[i] -= Take;
			F.RefineryFuel[i] = FMath::Min(MJIds::RefineryTank, F.RefineryFuel[i] + Take * MJIds::FuelPerIce);
		}
		const FName Key(*FString::Printf(TEXT("Refinery%d"), i + 1));
		if (AMJThing* Plant = Thing(Key))
		{
			if (Audio)
			{
				if (bRunning) { Audio->StartLoop(TEXT("A_Refinery_Loop"), EMJBus::Sfx, 0.8f, Plant->GetRootComponent(), Key); }
				else if (Audio->IsLooping(Key)) { Audio->StopLoop(Key, 1.0f); }
			}
			Plant->SetLamp(true, bRunning ? FLinearColor(0.45f, 1.0f, 0.55f) : FLinearColor(1.0f, 0.62f, 0.25f), FVector(0.0f, 0.0f, 950.0f), 9000.0f, 2200.0f);
		}
	}

	// The hose.
	if (FuelState == EMJFuel::Filling)
	{
		const AMJThing* Plant = Thing(*FString::Printf(TEXT("Refinery%d"), FuelRefinery + 1));
		const float Move = FMath::Min3(6.0f * DeltaSeconds, F.RefineryFuel[FuelRefinery], MJIds::TrailerTank - F.TrailerFuel);
		F.RefineryFuel[FuelRefinery] -= Move;
		if (Move > 0.0f) { F.RefineryVisits |= (uint8)(1 << FuelRefinery); } // for the score sheet (24h)
		F.TrailerFuel += Move;
		const bool bFull = F.TrailerFuel >= MJIds::TrailerTank - 0.05f;
		const bool bPlantDry = F.RefineryFuel[FuelRefinery] <= 0.01f;
		const bool bHoseFar = !Plant || !TruckNear(Plant->GetActorLocation(), 2600.0f);
		if (bFull || bPlantDry || bHoseFar)
		{
			SetFuel(EMJFuel::Idle);
			if (Audio) { Audio->Play(TEXT("A_Done"), 0.8f); }
			const TCHAR* HoseLine = TEXT("comp.fuel.tankempty");
			if (bFull) { HoseLine = TEXT("comp.fuel.trailerfull"); }
			else if (bHoseFar && F.RefineryFuel[FuelRefinery] > 0.01f) { HoseLine = TEXT("comp.fuel.hoseoff"); }
			Say(HoseLine, { FString::FromInt(FMath::RoundToInt(F.TrailerFuel)), FString::FromInt(FuelRefinery + 1) });
			Event(TEXT("trailer_filled"));
		}
	}
	else if (FuelState == EMJFuel::Pumping)
	{
		const float Move = FMath::Min3(6.0f * DeltaSeconds, F.TrailerFuel, MJIds::ShipTank - F.ShipFuel);
		F.TrailerFuel -= Move;
		F.ShipFuel += Move;
		const bool bFull = F.ShipFuel >= MJIds::ShipTank - 0.05f;
		const bool bTankDry = F.TrailerFuel <= 0.01f;
		const bool bShipFar = !TruckNear(ShipPort(), 2600.0f);
		if (bFull || bTankDry || bShipFar)
		{
			SetFuel(EMJFuel::Idle);
			if (Audio) { Audio->PlayAt(TEXT("A_Unplug"), ShipPort(), 0.8f); Audio->Play(TEXT("A_Done"), 0.8f); } // the hose comes off the ship's port
			if (bFull)
			{
				F.ShipFuel = MJIds::ShipTank;
				F.bRefuelled = true;
				Say(TEXT("comp.fuel.done"));
				Event(TEXT("ship_full"));
				Mission->Advance();
			}
			else if (bShipFar && F.TrailerFuel > 0.01f)
			{
				Say(TEXT("comp.fuel.shiphoseoff"), { FString::FromInt(FMath::RoundToInt(F.ShipFuel)), FString::FromInt(FMath::RoundToInt(MJIds::ShipTank)) });
				Event(TEXT("ship_part"));
			}
			else
			{
				Say(TEXT("comp.fuel.more"), { FString::FromInt(FMath::RoundToInt(F.ShipFuel)), FString::FromInt(FMath::RoundToInt(MJIds::ShipTank)) });
				Event(TEXT("ship_part"));
			}
		}
	}

	// The truck's battery: driving spends it, the sun and the charge points give it back.
	if (Truck)
	{
		const bool bDriven = Truck->State() == EMJTruckState::Driven;
		if (bDriven && !IsTestMode())
		{
			const float Ratio = FMath::Min(FMath::Abs(Truck->SpeedMs()) * 100.0f / AMJTruck::CruiseSpeed, 1.0f);
			// Section 43a: while the boost is up the whole driving cost ramps to 2.5 times. A full tank and a storm still add on top.
			const float Drive = (0.4f * Ratio + 0.12f * Truck->Load()) * FMath::Lerp(1.0f, 2.5f, Truck->BoostAmount());
			F.TruckCharge -= Drive * (1.0f + 0.2f * F.TrailerFuel / MJIds::TrailerTank) / MJIds::TruckReserve * (1.0f + 0.5f * (StormDrain() - 1.0f)) * DeltaSeconds;
		}
		Truck->FuelLoad = F.TrailerFuel / MJIds::TrailerTank;
		FString ChargeSource;
		F.TruckCharge = FMath::Clamp(F.TruckCharge + TruckChargeRate(&ChargeSource) * DeltaSeconds, 0.0f, 100.0f);
		const bool bPlugged = !ChargeSource.IsEmpty() && ChargeSource != TEXT("charge.roof");
		if (bPlugged && !bTruckPlugged && Audio)
		{
			Audio->PlayAt(TEXT("A_Plug"), Truck->GetActorLocation(), 0.9f);
			Audio->StartLoop(TEXT("A_Charge_Loop"), EMJBus::Sfx, 0.35f, Truck->GetRootComponent(), TEXT("TruckCharge"), 4000.0f); // the charger hums while it feeds the truck (P1.8)
		}
		else if (!bPlugged && bTruckPlugged && Audio)
		{
			Audio->StopLoop(TEXT("TruckCharge"), 0.6f);
			Audio->PlayAt(TEXT("A_Unplug"), Truck->GetActorLocation(), 0.9f);
		}
		bTruckPlugged = bPlugged;
		Truck->bLimp = F.TruckCharge <= 0.5f;
		Truck->SetLights(F.bTruckLights && (IsDark() || StormAmount() > 0.5f)); // and in the storm (24b); they stay on when he steps out (40a)
		if (F.TruckCharge > 30.0f) { bWarnedTruck = false; }
		if (F.TruckCharge <= 20.0f && !bWarnedTruck && bDriven)
		{
			bWarnedTruck = true;
			if (Audio) { Audio->Play(TEXT("A_Warn"), 0.7f); }
			Say(TEXT("comp.truck.low"), { FString::FromInt(FMath::RoundToInt(F.TruckCharge)) });
		}
	}
	// The hose runs from the tank on the truck to the ship's fuel port while it pumps.
	if (Truck) { Truck->ShowHose(FuelState == EMJFuel::Pumping, ShipPort(), Thing(TEXT("ReturnShip"))); }

	// A robot out of range joins the network when Elias comes near.
	OpsClock += DeltaSeconds;
	if (OpsClock > 0.5f)
	{
		OpsClock = 0.0f;
		const FVector Here = PlayerLocation();
		for (int32 i = 0; i < Robots.Num(); ++i)
		{
			AMJRobot* Each = Robots[i];
			if (Each && F.Robots.IsValidIndex(i) && F.Robots[i].Link == 1 && FVector::Dist2D(Here, Each->GetActorLocation()) < 9000.0f)
			{
				F.Robots[i].Link = 2;
				Each->SetState(EMJRobotState::Idle);
				if (Audio) { Audio->Play(TEXT("A_Robot_Online"), 0.9f); }
				Say(TEXT("comp.robot.signal"), { MJ::RobotNumber(i) });
				Event(TEXT("robot_joined"));
			}
		}
	}

	// A kit on its place unfolds in four beats. What still waits keeps its outline.
	for (int32 i = 0; i < MJIds::NumBuilds; ++i)
	{
		const FMJBuildFact& Fact = F.Builds[i];
		if (Fact.State != EMJBuildState::Ordered)
		{
			continue;
		}
		ShowGhost(i, true);
		if (AMJThing* Building = Thing(MJIds::Builds[i].Id))
		{
			if (Fact.Progress > 0.0f)
			{
				// The kit unfolds where the robots set it down: it opens out, the walls go up, it locks. Nothing comes out of the ground.
				const FTransform Home = BuildTransform(i);
				const float Ratio = BuildRatio(i);
				const float Along = Ratio * (float)MJCityUnfold::Steps;
				const int32 Stage = FMath::Clamp(FMath::FloorToInt(Along), 0, MJCityUnfold::Steps - 1);
				const float Ease = FMath::SmoothStep(0.0f, 1.0f, FMath::Clamp((Along - (float)Stage) / MJCityUnfold::MoveShare, 0.0f, 1.0f));
				const float Wide = FMath::Lerp(MJCityUnfold::Wide[Stage], MJCityUnfold::Wide[Stage + 1], Ease);
				const float Tall = FMath::Lerp(MJCityUnfold::Tall[Stage], MJCityUnfold::Tall[Stage + 1], Ease);
				if (!UnfoldStep.IsValidIndex(i)) { UnfoldStep.Init(-1, MJIds::NumBuilds); }
				const bool bNewStage = UnfoldStep[i] != Stage;
				PoseUnfold(*this, Building, i, Stage, Wide, Tall, bNewStage);
				if (bNewStage)
				{
					// One clunk and a skirt of dust each time a stage starts (not for the kit just lying there).
					if (Stage > 0 || (Fact.Progress > MJCityUnfold::KitDown && UnfoldStep[i] >= 0))
					{
						if (Audio) { Audio->PlayAt(TEXT("A_Assemble"), Home.GetLocation(), 0.7f, 0.85f + 0.08f * Stage); }
						if (Fx)
						{
							const float Reach = Building->Footprint() * Wide;
							for (int32 Puff = 0; Puff < MJCityUnfold::DustPuffs; ++Puff)
							{
								const float Angle = 2.0f * UE_PI * (float)Puff / (float)MJCityUnfold::DustPuffs;
								const FVector DustDir(FMath::Cos(Angle), FMath::Sin(Angle), 0.0f);
								Fx->Puff(Home.GetLocation() + DustDir * Reach, DustDir * 90.0f + FVector(0.0f, 0.0f, 30.0f), 1.8f, 50.0f, 240.0f, 0.18f);
							}
						}
					}
					UnfoldStep[i] = Stage;
				}
			}
		}
	}

	// Placing: the outline of what the player is about to confirm.
	if (PC)
	{
		for (int32 i = 0; i < MJIds::NumBuilds; ++i)
		{
			if (Ghosts[i] && F.Builds[i].State != EMJBuildState::Ordered && !(PC->Placing() == i))
			{
				Ghosts[i]->SetActorHiddenInGame(true);
			}
		}
	}
}

bool AMJGameMode::HaulFor(const AMJRobot& Robot, FMJHaul& Out) const
{
	Out = FMJHaul();
	if (!Mission)
	{
		return false;
	}
	const FVector Here = Robot.GetActorLocation();
	for (int32 i = 0; i < MJIds::NumBuilds; ++i)
	{
		const FMJBuildDef& Def = MJIds::Builds[i];
		if (!Mission->Facts.Builds.IsValidIndex(i) || Mission->Facts.Builds[i].State != EMJBuildState::Ordered || Mission->Facts.Builds[i].Progress > 0.0f)
		{
			continue; // not chosen yet, or the kit is already on its place
		}
		const AMJThing* Pile = FString(Def.Pile).IsEmpty() ? nullptr : Thing(Def.Pile);
		if (!Pile)
		{
			continue; // a kit the player carries himself
		}
		const bool bMine = Robot.PartsFor == i;
		if (Robot.PartsFor >= 0 && !bMine)
		{
			continue; // its hands are full with another kit
		}
		bool bTaken = false;
		for (const AMJRobot* Other : Robots)
		{
			if (!Other || Other == &Robot) { continue; }
			const FMJRobotTask& Theirs = Other->Task();
			if (Other->PartsFor == i || ((Theirs.Kind == EMJTask::Fetch || Theirs.Kind == EMJTask::Haul) && Theirs.Index == i)) { bTaken = true; }
		}
		if (bTaken)
		{
			continue; // one kit, one carrier
		}
		FVector Goal;
		if (bMine)
		{
			const AMJThing* Building = Thing(Def.Id);
			Goal = RingSpot(BuildLocation(i), (Building ? Building->Footprint() * MJCityUnfold::Wide[0] : 0.0f) + MJCityUnfold::PlaceRingCm + MJBuild::HaulReachCm, Robot.Index);
		}
		else
		{
			Goal = RingSpot(Pile->GetActorLocation(), Pile->Footprint() + MJCityUnfold::PileRingCm, Robot.Index);
		}
		const float Distance = FVector::Dist2D(Here, Goal);
		if (bMine || !Out.bValid || Distance < Out.Distance)
		{
			Out.bValid = true;
			Out.Build = i;
			Out.Goal = Goal;
			Out.Distance = Distance;
		}
		if (bMine)
		{
			break; // finish the carry it started
		}
	}
	return Out.bValid;
}
