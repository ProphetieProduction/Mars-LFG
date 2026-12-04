// Section 30 (brief 3.3): places that hold air behind their own door. Part of AMJGameMode.
// A thing in Site.json with "sealed": { "door", "radius", "height" } is such a place (the capsule today; the cabin of
// section 35 will be the next). Its door opens with Use and shuts by itself once the player has gone through. Inside,
// with the door shut a moment, the mask comes off (AMJPlayerController::HasAir); before the door opens, it goes back on.
// The truck is its own case: its door is part of getting in and out (MJPlayer.cpp, EnterTruck / ExitTruck).
#include "MJGameMode.h"
#include "MJCore.h"
#include "MJAudio.h"
#include "MJPlayer.h"
#include "MJWorld.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"

namespace MJSealedDoor
{
	constexpr float SwingTime = 1.6f;      // s, opening or shutting
	constexpr float Out = 35.0f, Aside = 115.0f, Yaw = -75.0f; // where it swings to, from where it shuts (the hatch's old swing)
	constexpr float PassedAt = 220.0f;     // cm from the shut door: he has gone through
	constexpr float WaitAfter = 1.0f;      // s away from the doorway before it shuts
	constexpr float InTheWay = 90.0f;      // cm: someone standing in the doorway keeps it open
	constexpr float SealAfter = 0.35f;     // s shut before the air is back and the mask may come off
	constexpr float FloorSlackCm = 60.0f; // below the pivot still counts as standing on the floor
	constexpr int32 ArcPlayer3Sol = 4;    // capsule hatch shut from this sol raises arc.player.3 (Radio minSol)
}

bool AMJGameMode::InsideSealed(const FMJSealed& Place, const FVector& At) const
{
	const AMJThing* Room = Thing(Place.Place);
	if (!Room)
	{
		return false;
	}
	const FVector Local = Room->GetActorTransform().InverseTransformPosition(At);
	return Local.SizeSquared2D() < FMath::Square(Place.Radius) && Local.Z > -MJSealedDoor::FloorSlackCm && Local.Z < Place.Height;
}

bool AMJGameMode::ShelterPowered(FName PlaceId) const
{
	if (!Mission)
	{
		return false;
	}
	int32 Which = INDEX_NONE;
	for (int32 Index = 0; Index < MJIds::NumBuilds; ++Index)
	{
		if (PlaceId == FName(MJIds::Builds[Index].Id))
		{
			Which = Index;
			break;
		}
	}
	if (Which == INDEX_NONE || !Mission->Facts.IsBuilt(Which))
	{
		return false;
	}
	FVector Hub = BuildLocation(Which);
	if (const AMJThing* Room = Thing(PlaceId))
	{
		Hub = Room->GetActorLocation();
	}
	const float LimitCm = MJShelter::PowerMetres * 100.0f;
	for (int32 Index = 0; Index < MJIds::NumBuilds; ++Index)
	{
		if (!MJIds::Builds[Index].bSolar || !Mission->Facts.IsBuilt(Index))
		{
			continue;
		}
		FVector PanelAt = BuildLocation(Index);
		if (const AMJThing* Panel = Thing(MJIds::Builds[Index].Id))
		{
			if (!Panel->IsHidden())
			{
				PanelAt = Panel->GetActorLocation();
			}
		}
		if (FVector::Dist2D(PanelAt, Hub) <= LimitCm)
		{
			return true;
		}
	}
	return false;
}

void AMJGameMode::EnsureQuartersSeal()
{
	for (const FMJSealed& Entry : Sealed)
	{
		if (Entry.Place == TEXT("Quarters"))
		{
			return;
		}
	}
	AMJThing* Room = Thing(TEXT("Quarters"));
	if (!Room)
	{
		return;
	}
	const FVector DoorAt = Room->GetActorTransform().TransformPosition(FVector(MJShelter::DoorAheadCm, 0.0f, MJShelter::DoorUpCm));
	AMJThing* Door = SpawnThing(TEXT("QuartersDoor"), TEXT("SM_Cabin_Door"), FTransform(Room->GetActorRotation(), DoorAt));
	if (!Door)
	{
		return;
	}
	Door->SetShown(false);
	Door->bUsable = false;
	FMJSealed Entry;
	Entry.Place = TEXT("Quarters");
	Entry.Door = TEXT("QuartersDoor");
	Entry.Radius = MJShelter::InsideRadiusCm;
	Entry.Height = MJShelter::InsideHeightCm;
	Entry.bNeedsPower = true;
	Sealed.Add(Entry);
	UE_LOG(LogMJ, Log, TEXT("Quarters seal: door %.0f m ahead, power within %.0f m of a built solar"), MJShelter::DoorAheadCm / 100.0f, MJShelter::PowerMetres);
}

bool AMJGameMode::SealedAround(const FVector& At) const
{
	for (const FMJSealed& Place : Sealed)
	{
		if (Place.State != EMJDoor::Shut || Place.Clock < MJSealedDoor::SealAfter)
		{
			continue;
		}
		// Quarters: built, door shut, and a solar close enough. Otherwise the room is just a shell.
		if (Place.bNeedsPower && !ShelterPowered(Place.Place))
		{
			continue;
		}
		if (InsideSealed(Place, At))
		{
			return true;
		}
	}
	return false;
}

bool AMJGameMode::IsSealedDoorShut(const AMJThing* Door) const
{
	if (!Door)
	{
		return false;
	}
	for (const FMJSealed& Place : Sealed)
	{
		if (Thing(Place.Door) == Door)
		{
			return Place.State == EMJDoor::Shut;
		}
	}
	return false;
}

void AMJGameMode::SetDoor(FMJSealed& Place, EMJDoor Next)
{
	if (Next == Place.State)
	{
		return;
	}
	static const TCHAR* Names[] = { TEXT("Shut"), TEXT("Opening"), TEXT("Open"), TEXT("Closing") };
	UE_LOG(LogMJ, Log, TEXT("Door of %s: %s -> %s"), *Place.Place.ToString(), Names[(int32)Place.State], Names[(int32)Next]);
	Place.State = Next;
	Place.Clock = 0.0f;
	AMJThing* Door = Thing(Place.Door);
	if (!Door)
	{
		return;
	}
	using namespace MJSealedDoor;
	UMJAudio* Audio = UMJAudio::Get(this);
	if (Next == EMJDoor::Opening)
	{
		Door->bUsable = false;
		Door->Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		const FVector From = Place.ShutAt.GetLocation();
		const FQuat Facing = Place.ShutAt.GetRotation();
		Door->MoveTo(From + Facing.GetForwardVector() * Out + Facing.GetRightVector() * Aside, Place.ShutAt.Rotator() + FRotator(0.0f, Yaw, 0.0f), SwingTime);
		if (Audio) { Audio->PlayAt(TEXT("A_Hatch"), From); }
	}
	else if (Next == EMJDoor::Closing)
	{
		Door->MoveTo(Place.ShutAt.GetLocation(), Place.ShutAt.Rotator(), SwingTime);
		if (Audio) { Audio->PlayAt(TEXT("A_Hatch_Close"), Place.ShutAt.GetLocation(), 0.9f); }
	}
	else if (Next == EMJDoor::Shut)
	{
		Door->SetActorLocationAndRotation(Place.ShutAt.GetLocation(), Place.ShutAt.GetRotation());
		Door->Mesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		// Quarters open by walking up to them (TickSealed). Use stays on the capsule hatch (MJRules, Kind Hatch).
		Door->bUsable = !Place.bNeedsPower;
		// First time the capsule hatch reaches shut from this sol: the drawings on the wall.
		if (Place.Place == TEXT("Capsule") && Mission && Mission->Facts.Sol >= MJSealedDoor::ArcPlayer3Sol)
		{
			const FName Beat(TEXT("arc.player.3"));
			const bool bQueued = PendingExchanges.ContainsByPredicate([Beat](const TPair<FName, float>& Pair) { return Pair.Key == Beat; });
			if (!bQueued && !Mission->Facts.Heard.Contains(Beat)) { Event(Beat.ToString()); }
		}
	}
}

void AMJGameMode::OpenSealedDoor(AMJThing* Door)
{
	for (FMJSealed& Place : Sealed)
	{
		if (Door && Thing(Place.Door) == Door && (Place.State == EMJDoor::Shut || Place.State == EMJDoor::Closing))
		{
			if (!Place.bShutKnown)
			{
				Place.ShutAt = Door->GetActorTransform();
				Place.bShutKnown = true;
			}
			SetDoor(Place, EMJDoor::Opening);
			return;
		}
	}
}

void AMJGameMode::TickSealed(float DeltaSeconds)
{
	using namespace MJSealedDoor;
	const AMJPlayerController* PC = Player();
	const APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	const bool bOnFoot = PC && PC->Mode() == EMJPlayerMode::Foot && Pawn && !Pawn->IsHidden();
	for (FMJSealed& Place : Sealed)
	{
		AMJThing* Door = Thing(Place.Door);
		if (!Door)
		{
			continue;
		}
		if (!Place.bShutKnown && Place.State == EMJDoor::Shut)
		{
			Place.ShutAt = Door->GetActorTransform(); // where Site.json put it, or where the quarters door was spawned: shut
			Place.bShutKnown = true;
		}
		// Quarters stay dark and unsealed until they are built. The door is there, it just is not a door yet.
		if (Place.bNeedsPower)
		{
			const bool bUp = Mission && Mission->Facts.IsBuilt(MJIds::Quarters);
			if (Door->IsHidden() == bUp)
			{
				Door->SetShown(bUp);
			}
			if (!bUp)
			{
				continue;
			}
		}
		Place.Clock += DeltaSeconds;
		const float FromDoorway = bOnFoot ? FVector::Dist2D(Pawn->GetActorLocation(), Place.ShutAt.GetLocation()) : 10000.0f;
		const float KeepOpen = Place.bNeedsPower ? MJShelter::OpenReachCm : PassedAt;
		switch (Place.State)
		{
		case EMJDoor::Opening:
			if (Place.Clock >= SwingTime) { SetDoor(Place, EMJDoor::Open); }
			break;
		case EMJDoor::Open:
			// The clock counts only while he is clear of the doorway: through it, a moment, and it shuts behind him.
			if (FromDoorway < KeepOpen) { Place.Clock = 0.0f; }
			else if (Place.Clock >= WaitAfter) { SetDoor(Place, EMJDoor::Closing); }
			break;
		case EMJDoor::Closing:
			if (Place.Clock >= SwingTime)
			{
				// Someone stepped back into the doorway meanwhile: it opens again rather than shut on him.
				// Quarters keep the wider reach, so the door does not shut on him while he is still walking up.
				const float Block = Place.bNeedsPower ? MJShelter::OpenReachCm : InTheWay;
				SetDoor(Place, FromDoorway < Block ? EMJDoor::Opening : EMJDoor::Shut);
			}
			break;
		default:
			// Quarters open themselves when he walks up, then shut on their own once he is through (P4.4).
			// The capsule hatch stays on Use: the first opening is still the mission's.
			if (Place.bNeedsPower && Place.State == EMJDoor::Shut && bOnFoot && Pawn
				&& !InsideSealed(Place, Pawn->GetActorLocation()) && FromDoorway < MJShelter::OpenReachCm)
			{
				SetDoor(Place, EMJDoor::Opening);
			}
			break;
		}
	}
}
