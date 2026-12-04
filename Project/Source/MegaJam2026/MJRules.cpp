// The rules of the path: what using each thing does, the cards of what is found, and what Comp knows. Part of AMJGameMode.
#include "MJGameMode.h"
#include "MJCore.h"
#include "MJAudio.h"
#include "MJPlayer.h"
#include "MJUi.h"
#include "MJUserSettings.h"
#include "MJWorld.h"
#include "Camera/CameraComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "TimerManager.h"

namespace
{
	FString Int(float Value) { return FString::FromInt(FMath::RoundToInt(Value)); }
	FString RulesBuildName(int32 Index) { return MJ::S(FString::Printf(TEXT("build.%s"), MJIds::Builds[Index].Id)); }
	const TCHAR* GearIcons[4] = { TEXT("I_SM_ToolKit"), TEXT("I_SM_SupplyCrate"), TEXT("I_SM_PowerCell"), TEXT("I_SM_DrillControl") };
	const TCHAR* BuildIcons[MJIds::NumBuilds] = { TEXT("I_SM_Greenhouse"), TEXT("I_SM_SolarArray"), TEXT("I_SM_Quarters"), TEXT("I_SM_SolarArray"),
		TEXT("I_SM_ChargeStation"), TEXT("I_SM_TunnelMachine"), TEXT("I_SM_PortablePanel"), TEXT("I_SM_PortablePanel") };
	constexpr float GlassHoldSeconds = 2.5f; // hold Use, on foot, to pull the broken pane or to seat the spare
}

FMJUse DescribeGlass(const AMJGameMode* Game, const AMJTruck* Truck)
{
	FMJUse Use;
	if (!Game || !Truck || !Game->Mission || !Game->Mission->Facts.bWindscreenBroken)
	{
		return Use;
	}
	const bool bTools = Game->Mission->Facts.HasGear(0);
	Use.bFound = true;
	if (!Truck->bGlassOut)
	{
		Use.bAvailable = bTools;
		Use.HoldSeconds = bTools ? GlassHoldSeconds : 0.0f;
		Use.Prompt = bTools ? MJ::T(TEXT("use.glass.remove")) : MJ::T(TEXT("comp.glass.needtools"));
		return Use;
	}
	if (!Truck->bSpareGlass)
	{
		Use.bAvailable = false;
		Use.Prompt = MJ::T(TEXT("use.glass.needspare"));
		return Use;
	}
	Use.bAvailable = bTools;
	Use.HoldSeconds = bTools ? GlassHoldSeconds : 0.0f;
	Use.Prompt = bTools ? MJ::T(TEXT("use.glass.fit")) : MJ::T(TEXT("comp.glass.needtools"));
	return Use;
}

void UseGlass(AMJGameMode* Game, AMJTruck* Truck)
{
	if (!Game || !Truck)
	{
		return;
	}
	const FMJUse Check = DescribeGlass(Game, Truck);
	if (!Check.bFound || !Check.bAvailable || !Game->Mission)
	{
		return;
	}
	if (!Truck->bGlassOut)
	{
		Truck->bGlassOut = true;
		Truck->ShowPane(false);
		Game->Event(TEXT("glass_removed"));
		UE_LOG(LogMJ, Log, TEXT("Windscreen: broken pane out"));
		return;
	}
	Game->Mission->Facts.bWindscreenBroken = false;
	Truck->bGlassOut = false;
	Truck->bSpareGlass = false;
	Truck->ShowPane(true);
	Game->Event(TEXT("glass_fitted"));
	UE_LOG(LogMJ, Log, TEXT("Windscreen: spare seated, cab holds air"));
}

FString AMJGameMode::MissingGearList() const
{
	TArray<FString> Missing;
	for (int32 i = 0; i < 4; ++i)
	{
		if (!Mission->Facts.HasGear(i))
		{
			Missing.Add(MJ::S(FString::Printf(TEXT("gear.%d"), i)));
		}
	}
	return FString::Join(Missing, TEXT(", "));
}

void AMJGameMode::SetFuel(EMJFuel Next)
{
	if (Next == FuelState)
	{
		return;
	}
	// The refinery hose has come off: Garf may say the connect line again on the next plug-in.
	if (FuelState == EMJFuel::Filling && FuelRefinery >= 0 && FuelRefinery < 2)
	{
		bRefineryHoseSaid[FuelRefinery] = false;
	}
	UE_LOG(LogMJ, Log, TEXT("Fuel: %d -> %d"), (int32)FuelState, (int32)Next);
	FuelState = Next;
	if (UMJAudio* Audio = UMJAudio::Get(this))
	{
		if (Next != EMJFuel::Idle) { Audio->StartLoop(TEXT("A_Fuel_Loop"), EMJBus::Sfx, 0.8f, Truck ? Truck->GetRootComponent() : nullptr); }
		else { Audio->StopLoop(TEXT("A_Fuel_Loop")); }
	}
}

bool AMJGameMode::MissionComplete() const
{
	return Mission->Facts.DrillCount() == 2 && Mission->Facts.HubCount() == 3;
}

// ---------------------------------------------------------------------------------------------
// Using things

FMJUse AMJGameMode::DescribeUse(AActor* Actor) const
{
	FMJUse Use;
	if (!Actor || AppState != EMJApp::Playing)
	{
		return Use;
	}
	const FMJFacts& F = Mission->Facts;
	const bool bGearDone = F.GearCount() == 4;

	if (const AMJTruck* T = Cast<AMJTruck>(Actor))
	{
		Use.bFound = true;
		if (T->State() == EMJTruckState::Dormant)
		{
			Use.bAvailable = bGearDone;
			Use.HoldSeconds = 3.0f;
			if (bGearDone)
			{
				Use.Prompt = MJ::T(TEXT("use.truck.service"));
			}
			else if (F.GearCount() == 0)
			{
				Use.Prompt = MJ::T(TEXT("use.truck.needs.all"));
			}
			else
			{
				Use.Prompt = MJ::TF(TEXT("use.truck.needs"), { MissingGearList() });
			}
		}
		else if (!T->IsStopped())
		{
			// A truck still rolling after a jump out cannot be boarded (brief 3.35, P1.15).
			Use.bAvailable = false;
			Use.Prompt = MJ::T(TEXT("use.truck.rolling"));
		}
		else
		{
			Use.bAvailable = true;
			Use.Prompt = MJ::T(TEXT("use.truck.drive"));
		}
		return Use;
	}

	if (const AMJRobot* R = Cast<AMJRobot>(Actor))
	{
		Use.bFound = true;
		const FString Letter = MJ::RobotNumber(R->Index);
		if (R->State() == EMJRobotState::Offline)
		{
			// Down since its panels went under the sand: power first, then the tool kit to restart it.
			Use.HoldSeconds = 3.0f;
			Use.bAvailable = F.bPanelsDug && F.HasGear(0);
			Use.Prompt = !F.bPanelsDug ? MJ::TF(TEXT("use.robot.nopower"), { Letter }) : (!F.HasGear(0) ? MJ::TF(TEXT("use.robot.needstools"), { Letter }) : MJ::TF(TEXT("use.robot.restart"), { Letter }));
		}
		else
		{
			Use.Prompt = MJ::TF(TEXT("use.robot.info"), { Letter, TaskText(R->Index).ToString(), FString::FromInt(MJStyle::Whole(F.Robots[R->Index].Battery)) });
		}
		return Use;
	}

	const AMJThing* T = Cast<AMJThing>(Actor);
	if (!T)
	{
		return Use;
	}
	// The spare pane is not a gear bit (gear 1 is the mission crate). It works without an Assign: scenery starts unusable.
	if (T->Id == TEXT("SpareGlass"))
	{
		const AMJTruck* Cab = GetTruck();
		const bool bHaveIt = Cab && (Cab->bSpareGlass || Cab->bSpareTaken);
		Use.bFound = true;
		Use.bAvailable = Cab && !bHaveIt;
		Use.Prompt = bHaveIt ? FText::GetEmpty() : MJ::T(TEXT("use.glass.spare"));
		return Use;
	}
	if (!T->bUsable)
	{
		return Use;
	}
	const AMJCharacter* Pawn = Body();
	Use.HoldSeconds = T->HoldSeconds;
	switch (T->Kind)
	{
	case EMJThing::Hatch:
		Use.bFound = true; Use.bAvailable = true;
		Use.Prompt = MJ::T(TEXT("use.hatch"));
		break;
	case EMJThing::Recharge:
	{
		// Only from inside the capsule, and only when it is worth it.
		const bool bInside = Pawn && FVector::Dist2D(Pawn->GetActorLocation(), T->GetActorLocation()) < 150.0f;
		if (bInside && F.Suit < 70.0f)
		{
			Use.bFound = true; Use.bAvailable = true;
			Use.Prompt = MJ::T(TEXT("use.recharge"));
		}
		break;
	}
	case EMJThing::Gear:
	{
		// A piece well above the player's feet cannot be picked from below: the way up has to be climbed.
		const bool bTooHigh = Pawn && T->GetActorLocation().Z - (Pawn->GetActorLocation().Z - 88.0f) > 130.0f;
		const bool bUnderPlate = T->Id == TEXT("Gear_PowerCell") && !F.bPanelMoved;
		Use.bFound = true;
		Use.bInspect = true;
		Use.bAvailable = !bTooHigh && !bUnderPlate;
		Use.Prompt = bUnderPlate ? MJ::T(TEXT("use.gear.blocked")) : bTooHigh ? MJ::T(TEXT("use.gear.high")) : MJ::TF(TEXT("use.inspect"), { MJ::S(FString::Printf(TEXT("gear.%d"), T->Index)) });
		break;
	}
	case EMJThing::Lamp:
		Use.bFound = true; Use.bAvailable = true; Use.bInspect = true;
		Use.Prompt = MJ::TF(TEXT("use.inspect"), { MJ::S(TEXT("item.lamp")) });
		break;
	case EMJThing::Cassette:
		Use.bFound = true; Use.bAvailable = true; Use.bInspect = true;
		Use.Prompt = MJ::TF(TEXT("use.inspect"), { MJ::S(TEXT("item.tape")) });
		break;
	case EMJThing::Kit:
		Use.bFound = true; Use.bAvailable = true; Use.bInspect = true;
		Use.Prompt = MJ::TF(TEXT("use.inspect"), { MJ::S(TEXT("item.kit")) });
		break;
	case EMJThing::Seat:
		Use.bFound = true; Use.bAvailable = true;
		Use.Prompt = IsSeated() ? MJ::T(TEXT("use.seat.stand")) : MJ::T(T->Index == 1 ? TEXT("use.bunk.lie") : TEXT("use.seat.sit"));
		break;
	case EMJThing::Memorial:
		Use.bFound = true; Use.bAvailable = true; Use.bInspect = true;
		Use.Prompt = MJ::TF(TEXT("use.inspect"), { MJ::S(TEXT("item.probe2028")) });
		break;
	case EMJThing::BuriedPanels:
		if (!F.bPanelsDug)
		{
			Use.bFound = true; Use.bAvailable = true;
			Use.Prompt = MJ::T(TEXT("use.panels.dig"));
		}
		break;
	case EMJThing::Panel:
		Use.bFound = true; Use.bAvailable = true;
		Use.Prompt = MJ::T(TEXT("use.panel"));
		break;
	case EMJThing::Drill:
	{
		Use.bFound = true;
		const FString Number = FString::FromInt(T->Index + 1);
		if (!F.HasDrill(T->Index))
		{
			Use.bAvailable = bGearDone;
			Use.Prompt = bGearDone ? MJ::TF(TEXT("use.drill.start"), { Number }) : MJ::TF(TEXT("use.drill.needs"), { Number, MissingGearList() });
		}
		else if (TruckNear(T->GetActorLocation(), 2200.0f) && F.DrillIce[T->Index] >= 1.0f && F.TruckIce < MJIds::TruckIceRoom)
		{
			Use.bAvailable = true;
			Use.HoldSeconds = 2.0f;
			Use.Prompt = MJ::TF(TEXT("use.drill.load"), { Int(FMath::Min(FMath::FloorToFloat(F.DrillIce[T->Index]), MJIds::TruckIceRoom - F.TruckIce)) });
		}
		else
		{
			Use.Prompt = MJ::TF(TEXT("use.drill.status"), { Number, Int(FMath::FloorToFloat(F.DrillIce[T->Index])) });
		}
		break;
	}
	case EMJThing::Pile:
		Use.bFound = true;
		Use.bInspect = true;
		Use.bAvailable = bGearDone;
		Use.Prompt = bGearDone ? MJ::T(T->Index == 0 ? TEXT("use.pile") : TEXT("use.pile.tunnel")) : MJ::TF(TEXT("use.hub.needs"), { MissingGearList() });
		break;
	case EMJThing::Building:
		// Only a portable array is usable once built: it folds back into its frame.
		Use.bFound = true; Use.bAvailable = true;
		Use.Prompt = MJ::T(TEXT("use.portable.fold"));
		break;
	case EMJThing::Refinery:
	{
		Use.bFound = true;
		const int32 i = T->Index;
		const bool bTruckHere = TruckNear(T->GetActorLocation(), 2600.0f);
		const bool bHasIce = F.TruckIce >= 1.0f;
		const bool bRoom = F.TrailerFuel < MJIds::TrailerTank - 0.5f;
		const bool bPlant = F.RefineryFuel[i] >= 1.0f;
		const TArray<FString> Status = { FString::FromInt(i + 1), MJStyle::TankText(F.RefineryFuel[i], MJIds::RefineryTank), Int(FMath::CeilToFloat(F.RefineryIce[i])) };
		if (FuelState == EMJFuel::Filling && FuelRefinery == i)
		{
			// The hose gauge carries this: percent, amount, time left.
		}
		else if (bHasIce)
		{
			// Ice on board is unloaded first. Same rule as Use().
			if (bTruckHere)
			{
				Use.bAvailable = true;
				Use.HoldSeconds = 2.0f;
				Use.Prompt = MJ::TF(TEXT("use.refinery.unload"), { Int(F.TruckIce) });
			}
			else
			{
				Use.Prompt = MJ::T(TEXT("use.truck.closer"));
			}
		}
		else if (!bRoom)
		{
			Use.Prompt = MJ::T(TEXT("use.trailer.full"));
		}
		else if (!bPlant)
		{
			Use.Prompt = MJ::TF(TEXT("use.refinery.empty"), Status);
		}
		else if (!bTruckHere || FuelState != EMJFuel::Idle)
		{
			Use.Prompt = MJ::T(TEXT("use.truck.closer"));
		}
		else
		{
			Use.bAvailable = true;
			Use.Prompt = MJ::TF(TEXT("use.refinery.fill"), Status);
		}
		break;
	}
	case EMJThing::ReturnShip:
		Use.bFound = true;
		if (F.bRefuelled)
		{
			Use.bAvailable = true;
			Use.Prompt = MJ::T(TEXT("use.ship.board"));
		}
		else if (FuelState == EMJFuel::Pumping)
		{
			// The hose gauge carries this: percent, amount, time left.
		}
		else if (F.TrailerFuel < 1.0f)
		{
			Use.Prompt = MJ::TF(TEXT("use.ship.empty"), { FString::FromInt(MJStyle::Whole(F.ShipFuel)), FString::FromInt(MJStyle::Whole(MJIds::ShipTank)), FString::FromInt(MJStyle::TankPercent(F.ShipFuel, MJIds::ShipTank)) });
		}
		else if (!(TruckNear(ShipPort(), 2600.0f) && FuelState == EMJFuel::Idle))
		{
			Use.Prompt = MJ::T(TEXT("use.truck.closer"));
		}
		else
		{
			// The truck's hose plugs straight into the ship's fuel port.
			Use.bAvailable = true;
			Use.Prompt = MJ::TF(TEXT("use.fuel.connect"), { MJStyle::TankText(F.TrailerFuel, MJIds::TrailerTank) });
		}
		break;
	default:
		break;
	}
	return Use;
}

void AMJGameMode::Use(AActor* Actor)
{
	const FMJUse Check = DescribeUse(Actor);
	if (!Check.bFound || !Check.bAvailable)
	{
		return;
	}
	FMJFacts& F = Mission->Facts;
	UMJAudio* Audio = UMJAudio::Get(this);
	AMJPlayerController* PC = Player();

	if (AMJTruck* T = Cast<AMJTruck>(Actor))
	{
		if (T->State() == EMJTruckState::Dormant)
		{
			T->SetState(EMJTruckState::Ready);
			F.bTruckReady = true;
			if (Audio) { Audio->Play(TEXT("A_Truck_Start")); Audio->Play(TEXT("A_Done"), 0.8f); }
			Say(TEXT("comp.truck.ready"));
			Mission->Advance();
		}
		else if (PC && T->IsStopped())
		{
			PC->EnterTruck(T);
		}
		return;
	}

	if (AMJRobot* R = Cast<AMJRobot>(Actor))
	{
		// The robot that never got its charge: back on its tracks, and on the network.
		F.Robots[R->Index].Link = 2;
		F.Robots[R->Index].Battery = 14.0f;
		FVector Up = R->GetActorLocation();
		Up.Z = GroundZ(Up);
		R->Place(Up, R->GetActorRotation().Yaw, false);
		R->SetState(EMJRobotState::Idle);
		if (Fx)
		{
			for (int32 i = 0; i < 8; ++i) { Fx->Puff(Up + FVector(FMath::FRandRange(-70.0f, 70.0f), FMath::FRandRange(-70.0f, 70.0f), 20.0f), FVector(FMath::FRandRange(-60.0f, 60.0f), FMath::FRandRange(-60.0f, 60.0f), 70.0f), 1.8f, 50.0f, 220.0f, 0.3f); }
		}
		if (Audio) { Audio->Play(TEXT("A_Plug"), 0.8f); Audio->Play(TEXT("A_Robot_Online"), 0.9f); Audio->Play(TEXT("A_Done"), 0.7f); }
		Say(TEXT("comp.robot.restarted"), { MJ::RobotNumber(R->Index) });
		Event(TEXT("robot_found"));
		return;
	}

	AMJThing* T = Cast<AMJThing>(Actor);
	if (T && T->Id == TEXT("SpareGlass"))
	{
		AMJTruck* Cab = GetTruck();
		if (!Cab || Cab->bSpareGlass || Cab->bSpareTaken)
		{
			return;
		}
		// Same hand-off as a gear take: into the hands, then gone. One spare. Seating the pane consumes it.
		Cab->bSpareGlass = true;
		Cab->bSpareTaken = true;
		T->bUsable = false;
		T->Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		if (const AMJCharacter* Pawn = Body())
		{
			T->MoveTo(Pawn->Camera->GetComponentLocation() - FVector(0, 0, 45.0f), T->GetActorRotation() + FRotator(0.0f, 120.0f, 0.0f), 0.24f);
		}
		FTimerHandle Handle;
		TWeakObjectPtr<AMJThing> Weak(T);
		GetWorldTimerManager().SetTimer(Handle, [Weak]() { if (Weak.IsValid()) { Weak->SetShown(false); } }, 0.26f, false);
		if (Audio) { Audio->Play(TEXT("A_Pickup")); }
		if (PC) { PC->Rumble(0.45f, 0.15f); }
		UE_LOG(LogMJ, Log, TEXT("Windscreen: spare pane taken"));
		return;
	}
	switch (T->Kind)
	{
	case EMJThing::Seat:
		ToggleSeat(IsSeated() ? nullptr : T);
		break;
	case EMJThing::Hatch:
	{
		// Section 30: the mask goes back on before the door opens. With it off (inside, where there is air), the player
		// controller seals it first and asks again; the door opens once it is sealed.
		if (PC && PC->Mode() == EMJPlayerMode::Foot && PC->MaskDown() < 1.0f)
		{
			PC->SealThenUse(T);
			break;
		}
		const bool bFirst = !F.bHatchOpen;
		F.bHatchOpen = true;
		F.bCompLinked = true;
		if (IsSealedDoorShut(T))
		{
			OpenSealedDoor(T); // swings out and aside, and shuts by itself once he is through (MJAir.cpp)
		}
		else
		{
			T->bUsable = false;
			T->Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			// The door swings out and aside.
			T->MoveTo(T->GetActorLocation() + T->GetActorForwardVector() * 35.0f + T->GetActorRightVector() * 115.0f, T->GetActorRotation() + FRotator(0.0f, -75.0f, 0.0f), 1.6f);
			if (Audio) { Audio->PlayAt(TEXT("A_Hatch"), T->GetActorLocation()); }
		}
		if (bFirst) { Mission->Advance(); }
		break;
	}
	case EMJThing::Recharge:
		F.Suit = 100.0f;
		if (Audio) { Audio->Play(TEXT("A_Done"), 0.8f); }
		Say(TEXT("comp.suit.recharged"));
		break;
	case EMJThing::Gear:
	case EMJThing::Lamp:
	case EMJThing::Kit:
	case EMJThing::Cassette:
	{
		// Used without its card (the scripted run): taken at once.
		const TArray<FMJCard> Cards = BeginInspect(T);
		if (Cards.Num()) { ConfirmCard(T, Cards[0]); }
		break;
	}
	case EMJThing::Pile:
		break; // a pile is only ever inspected
	case EMJThing::BuriedPanels:
		F.bPanelsDug = true;
		T->bUsable = false;
		UnearthThing(T);
		Say(TEXT("comp.panels.dug"));
		break;
	case EMJThing::Panel:
		F.bPanelMoved = true;
		T->bUsable = false;
		T->MoveTo(T->GetActorLocation() + T->GetActorRightVector() * 260.0f, T->GetActorRotation() + FRotator(0.0f, 35.0f, 0.0f), 1.8f);
		if (Audio) { Audio->PlayAt(TEXT("A_Hatch"), T->GetActorLocation(), 0.7f, 0.8f); }
		Say(TEXT("comp.panel.moved"));
		break;
	case EMJThing::Drill:
		if (!F.HasDrill(T->Index))
		{
			F.DrillMask |= (1 << T->Index);
			F.DrillIce[T->Index] = 1.0f;
			StartDrill(T->Index, false);
			Say(F.DrillCount() == 2 ? TEXT("comp.drill.both") : TEXT("comp.drill.one"), { FString::FromInt(T->Index + 1) });
			Mission->Advance();
		}
		else
		{
			const float Loads = FMath::Min(FMath::FloorToFloat(F.DrillIce[T->Index]), MJIds::TruckIceRoom - F.TruckIce);
			F.DrillIce[T->Index] -= Loads;
			F.TruckIce += Loads;
			if (Audio) { Audio->Play(TEXT("A_Pickup"), 0.8f, 0.8f); }
			Say(TEXT("comp.ice.loaded"), { Int(F.TruckIce) });
		}
		break;
	case EMJThing::Building:
		SetBuild(T->Index, EMJBuildState::Carried);
		if (Audio) { Audio->Play(TEXT("A_Pickup")); }
		Say(TEXT("comp.kit.folded"), { MJ::KeyLabel(TEXT("Deploy")) });
		break;
	case EMJThing::Refinery:
		if (F.TruckIce >= 1.0f && TruckNear(T->GetActorLocation(), 2600.0f))
		{
			F.RefineryIce[T->Index] += F.TruckIce;
			Say(TEXT("comp.ice.unloaded"), { Int(F.TruckIce), FString::FromInt(T->Index + 1) });
			F.TruckIce = 0.0f;
			if (Audio) { Audio->PlayAt(TEXT("A_Hitch"), T->GetActorLocation(), 0.8f, 0.8f); }
		}
		else
		{
			const int32 Plant = T->Index;
			FuelRefinery = Plant;
			SetFuel(EMJFuel::Filling);
			if (Audio) { Audio->Play(TEXT("A_Plug"), 0.8f); }
			if (Plant >= 0 && Plant < 2 && !bRefineryHoseSaid[Plant])
			{
				bRefineryHoseSaid[Plant] = true;
				Say(TEXT("comp.fuel.filling"), { FString::FromInt(Plant + 1) });
			}
		}
		break;
	case EMJThing::ReturnShip:
		if (!F.bRefuelled)
		{
			// The hose from the truck's tank into the ship's fuel port.
			SetFuel(EMJFuel::Pumping);
			if (Audio) { Audio->PlayAt(TEXT("A_Plug"), ShipPort(), 0.8f); }
			if (PC) { PC->Rumble(0.4f, 0.15f); }
			Say(TEXT("comp.fuel.start"));
		}
		else if (MissionComplete())
		{
			Depart();
		}
		else if (AMJHUD* H = Hud())
		{
			H->OpenConfirmLeave();
		}
		break;
	default:
		break;
	}
}

void AMJGameMode::StartDrill(int32 Index, bool bQuiet)
{
	AMJThing* Drill = Thing(*FString::Printf(TEXT("Drill%d"), Index + 1));
	if (!Drill)
	{
		return;
	}
	Drill->SpinRate = 210.0f;
	Drill->SetActorTickEnabled(true);
	Drill->SetLamp(true, FLinearColor(0.45f, 1.0f, 0.55f), FVector(120.0f, 0.0f, 260.0f));
	if (UMJAudio* Audio = UMJAudio::Get(this))
	{
		if (!bQuiet)
		{
			Audio->PlayAt(TEXT("A_Drill_Start"), Drill->GetActorLocation());
			Audio->Play(TEXT("A_Done"), 0.8f);
		}
		// One loop per drill, each attached to its rig.
		Audio->StartLoop(TEXT("A_Drill_Loop"), EMJBus::Sfx, 0.9f, Drill->GetRootComponent(), Drill->Id);
	}
}

// ---------------------------------------------------------------------------------------------
// Objects presented on a card

void AMJGameMode::UnearthThing(AMJThing* T)
{
	// It comes out of the sand: up, level, with the dust it was under.
	if (const FTransform* Up = Unburied.Find(T->Id))
	{
		if (!T->GetActorLocation().Equals(Up->GetLocation() + FVector(0, 0, 6.0f), 1.0f))
		{
			T->MoveTo(Up->GetLocation() + FVector(0, 0, 6.0f), Up->Rotator(), T->Kind == EMJThing::BuriedPanels ? 2.4f : 0.55f);
			if (Fx)
			{
				const float Spread = FMath::Max(40.0f, T->Footprint());
				const int32 Count = T->Kind == EMJThing::BuriedPanels ? 22 : 9;
				for (int32 i = 0; i < Count; ++i)
				{
					const FVector Out(FMath::FRandRange(-1.0f, 1.0f), FMath::FRandRange(-1.0f, 1.0f), 0.0f);
					Fx->Puff(Up->GetLocation() + Out * Spread * 0.7f + FVector(0, 0, 10.0f), Out * 90.0f + FVector(0, 0, FMath::FRandRange(40.0f, 110.0f)), 1.7f, 35.0f, 190.0f, 0.34f);
				}
			}
			if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->PlayAt(TEXT("A_Unearth"), T->GetActorLocation()); }
			if (AMJPlayerController* PC = Player()) { PC->Rumble(0.3f, 0.25f); }
		}
	}
}

TArray<FMJCard> AMJGameMode::BeginInspect(AActor* Actor)
{
	TArray<FMJCard> Cards;
	AMJThing* T = Cast<AMJThing>(Actor);
	if (!T)
	{
		return Cards;
	}
	const FMJFacts& F = Mission->Facts;
	FMJCard Card;
	Card.Action = MJ::T(TEXT("card.take"));
	switch (T->Kind)
	{
	case EMJThing::Gear:
		UnearthThing(T);
		Card.Icon = GearIcons[T->Index];
		Card.Name = MJ::T(FString::Printf(TEXT("item.gear.%d"), T->Index));
		Card.Text = MJ::T(FString::Printf(TEXT("item.gear.%d.text"), T->Index));
		Card.Detail = MJ::TF(TEXT("card.gear.detail"), { FString::FromInt(F.GearCount() + 1) });
		Cards.Add(Card);
		break;
	case EMJThing::Lamp:
		UnearthThing(T);
		Card.Icon = TEXT("I_SM_HelmetLamp");
		Card.Name = MJ::T(TEXT("item.lamp"));
		Card.Text = MJ::T(TEXT("item.lamp.text"));
		Card.Detail = MJ::TF(TEXT("card.lamp.detail"), { MJ::KeyLabel(TEXT("Comp")) });
		Cards.Add(Card);
		break;
	case EMJThing::Cassette:
		Card.Icon = TEXT("I_SM_SupplyCrate");
		Card.Name = MJ::T(TEXT("item.tape"));
		Card.Text = MJ::T(TEXT("item.tape.text"));
		Card.Detail = MJ::TF(TEXT("card.tape.detail"), { FString::FromInt(FMath::CountBits((uint32)F.CassetteMask) + 1) });
		Cards.Add(Card);
		break;
	case EMJThing::Kit:
		UnearthThing(T);
		Card.Icon = TEXT("I_SM_PortableKit");
		Card.Name = MJ::T(TEXT("item.kit"));
		Card.Text = MJ::T(TEXT("item.kit.text"));
		Card.Detail = MJ::TF(TEXT("card.kit.detail"), { MJ::KeyLabel(TEXT("Deploy")) });
		Cards.Add(Card);
		break;
	case EMJThing::Memorial:
		// Wren-28: the lore card on every look; it stays where it is, so nothing to take.
		Card.Icon = TEXT("I_SM_Probe2028");
		Card.Name = MJ::T(TEXT("item.probe2028"));
		Card.Text = MJ::T(TEXT("item.probe2028.text"));
		Card.Detail = MJ::T(TEXT("card.probe2028.detail"));
		Card.bEnabled = false;
		Card.bInfo = true;
		Cards.Add(Card);
		break;
	case EMJThing::Pile:
		SetCityPlan(true, -1);
		for (int32 i = 0; i < MJIds::NumBuilds; ++i)
		{
			const FMJBuildDef& Def = MJIds::Builds[i];
			if (FString(Def.Pile) != T->Id.ToString())
			{
				continue;
			}
			FMJCard Kit;
			Kit.Build = i;
			Kit.Icon = BuildIcons[i];
			Kit.Name = FText::FromString(RulesBuildName(i));
			Kit.Text = MJ::T(FString::Printf(TEXT("build.%s.text"), Def.Id));
			const EMJBuildState State = F.BuildState(i);
			Kit.bEnabled = State == EMJBuildState::Stored;
			Kit.Action = MJ::T(TEXT("card.place"));
			Kit.Detail = State == EMJBuildState::Built ? MJ::T(TEXT("card.build.built"))
				: State == EMJBuildState::Ordered ? MJ::TF(TEXT("card.build.ordered"), { Int(BuildRatio(i) * 100.0f) })
				: MJ::TF(TEXT("card.build.detail"), { Int(Def.Seconds), MJ::S(Def.bRequired ? TEXT("card.build.required") : TEXT("card.build.optional")) });
			Cards.Add(Kit);
		}
		break;
	default:
		break;
	}
	return Cards;
}

int32 AMJGameMode::ConfirmCard(AActor* Actor, const FMJCard& Card)
{
	AMJThing* T = Cast<AMJThing>(Actor);
	if (!T || AppState != EMJApp::Playing)
	{
		return -1;
	}
	if (T->Kind == EMJThing::Pile)
	{
		return Card.bEnabled ? Card.Build : -1;
	}
	if (!T->bUsable)
	{
		return -1;
	}
	FMJFacts& F = Mission->Facts;
	UMJAudio* Audio = UMJAudio::Get(this);

	// The object leaves the ground for Elias's hands, then it is gone from the site.
	T->bUsable = false;
	T->Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	if (const AMJCharacter* Pawn = Body())
	{
		T->MoveTo(Pawn->Camera->GetComponentLocation() - FVector(0, 0, 45.0f), T->GetActorRotation() + FRotator(0.0f, 120.0f, 0.0f), 0.24f);
	}
	FTimerHandle Handle;
	TWeakObjectPtr<AMJThing> Weak(T);
	GetWorldTimerManager().SetTimer(Handle, [Weak]() { if (Weak.IsValid()) { Weak->SetShown(false); } }, 0.26f, false);
	if (Audio) { Audio->Play(TEXT("A_Pickup")); }
	if (AMJPlayerController* PC = Player()) { PC->Rumble(0.45f, 0.15f); }

	switch (T->Kind)
	{
	case EMJThing::Gear:
		F.GearMask |= (1 << T->Index);
		if (F.GearCount() < 4)
		{
			Say(TEXT("comp.gear.count"), { FString::FromInt(F.GearCount()), MissingGearList() });
		}
		Mission->Advance();
		break;
	case EMJThing::Lamp:
		F.bLamp = true;
		F.bLampOn = true;
		Say(TEXT("comp.lamp.found"));
		Event(TEXT("lamp"));
		break;
	case EMJThing::Cassette:
		FoundCassette(T->Index);
		Say(TEXT("comp.tape.found"), { FString::FromInt(FMath::CountBits((uint32)F.CassetteMask)) });
		break;
	case EMJThing::Kit:
		SetBuild(T->Index, EMJBuildState::Carried);
		T->SetActorHiddenInGame(false); // still in sight for its short flight to the hands
		Say(TEXT("comp.kit.found"), { MJ::KeyLabel(TEXT("Deploy")) });
		break;
	default:
		break;
	}
	return -1;
}

// ---------------------------------------------------------------------------------------------
// Comp

void AMJGameMode::OnCompPanel(bool bOpen)
{
	if (!bOpen && Mission->Objective() == EMJObjective::LinkComp && IntroStep >= 1)
	{
		// The player has heard Comp and takes over: the link is made.
		Mission->Facts.bCompLinked = true;
		Mission->Advance();
	}
}

TArray<FMJDevice> AMJGameMode::Devices() const
{
	const FMJFacts& F = Mission->Facts;
	TArray<FMJDevice> Out;
	FMJDevice Garf;
	Garf.Kind = EMJDevice::Garf;
	Garf.Name = MJ::T(TEXT("device.garf"));
	Garf.Status = MJ::T(TEXT("device.garf.status"));
	Out.Add(Garf);

	FMJDevice Suit;
	Suit.Kind = EMJDevice::Suit;
	Suit.Name = MJ::T(TEXT("device.suit"));
	Suit.Status = MJ::TF(MJStyle::Whole(F.Suit) <= 20 ? TEXT("device.suit.low") : TEXT("device.suit.status"), { FString::FromInt(MJStyle::Whole(F.Suit)) });
	Out.Add(Suit);

	for (int32 i = 0; i < Robots.Num(); ++i)
	{
		FMJDevice Device;
		Device.Kind = EMJDevice::Robot;
		Device.Index = i;
		Device.Name = MJ::TF(TEXT("device.robot"), { MJ::RobotNumber(i) });
		Device.Status = RobotStatus(i);
		Device.bGrey = F.Robots[i].Link != 2;
		Device.Icon = TEXT("I_SM_Robot");
		Out.Add(Device);
	}

	FMJDevice TruckDevice;
	TruckDevice.Kind = EMJDevice::Truck;
	TruckDevice.Name = MJ::T(TEXT("device.truck"));
	TruckDevice.bGrey = !F.bTruckReady;
	const AMJPlayerController* PC = Player();
	TruckDevice.Status = !F.bTruckReady ? MJ::T(TEXT("device.truck.dormant")) : MJ::TF((PC && PC->Mode() == EMJPlayerMode::Truck) ? TEXT("device.truck.active") : TEXT("device.truck.parked"), { FString::FromInt(MJStyle::Whole(F.TruckCharge)) });
	TruckDevice.Icon = TEXT("I_SM_Truck");
	Out.Add(TruckDevice);

	FMJDevice FuelDevice;
	FuelDevice.Kind = EMJDevice::Fuel;
	FuelDevice.Name = MJ::T(TEXT("device.fuel"));
	FuelDevice.Status = MJ::TF(TEXT("device.fuel.status"), { FString::FromInt(MJStyle::Whole(F.RefineryFuel[0]) + MJStyle::Whole(F.RefineryFuel[1])), FString::FromInt(MJStyle::Whole(MJIds::RefineryTank) * 2) });
	FuelDevice.Icon = TEXT("I_SM_Refinery");
	Out.Add(FuelDevice);

	FMJDevice Ship;
	Ship.Kind = EMJDevice::Ship;
	Ship.Name = MJ::T(TEXT("device.ship"));
	Ship.Status = F.bRefuelled ? MJ::T(TEXT("device.ship.ready")) : MJ::TF(TEXT("device.ship.status"), { FString::FromInt(MJStyle::Whole(F.ShipFuel)), FString::FromInt(MJStyle::Whole(MJIds::ShipTank)), FString::FromInt(MJStyle::TankPercent(F.ShipFuel, MJIds::ShipTank)) });
	Ship.Icon = TEXT("I_SM_ReturnShip");
	Out.Add(Ship);
	return Out;
}

int32 AMJGameMode::CompTopicCount() const { return 2 + Places.Num(); }

FText AMJGameMode::CompTopicLabel(int32 Index) const
{
	if (Index == 0) { return MJ::T(TEXT("comp.topic.next")); }
	if (Index == 1) { return MJ::T(TEXT("comp.topic.report")); }
	return MJ::TF(TEXT("comp.topic.where"), { MJ::S(Places[Index - 2].NameKey) });
}

void AMJGameMode::AskComp(int32 Index)
{
	if (Index == 0)
	{
		Say(FString::Printf(TEXT("comp.hint.%d"), UMJMission::Number(Mission->Objective())), { MissingGearList() });
	}
	else if (Index == 1)
	{
		ReportToOdette();
	}
	else if (Places.IsValidIndex(Index - 2))
	{
		const FMJPlace& Place = Places[Index - 2];
		PinnedPlace = Place.ThingId;
		PinnedUntil = GetWorld()->GetTimeSeconds() + 120.0;
		Say(FString::Printf(TEXT("comp.where.%s"), *Place.ThingId.ToString()));
	}
}

FVector AMJGameMode::PlaceLocation(FName ThingId) const
{
	if (ThingId == TEXT("Truck") && Truck) { return Truck->GetActorLocation(); }
	const AMJThing* T = Thing(ThingId);
	return T ? T->GetActorLocation() + FVector(0, 0, 150.0f) : FVector::ZeroVector;
}

bool AMJGameMode::Guidance(FVector& Location, FText& Name) const
{
	auto Point = [&](const TCHAR* ThingId, const TCHAR* NameKey)
	{
		Location = PlaceLocation(ThingId);
		Name = MJ::T(NameKey);
		return true;
	};
	if (!PinnedPlace.IsNone() && GetWorld()->GetTimeSeconds() < PinnedUntil)
	{
		for (const FMJPlace& Place : Places)
		{
			if (Place.ThingId == PinnedPlace)
			{
				Location = PlaceLocation(PinnedPlace);
				Name = MJ::T(Place.NameKey);
				return true;
			}
		}
	}
	const FMJFacts& F = Mission->Facts;
	const FVector Here = PlayerLocation();
	// Brief 3.3, section 25: a step that needs the truck points at the truck while the player is not in it, unless the
	// truck already stands at the destination (parked by the pump, stepping out to plug the hose). Then the destination.
	auto TruckFirst = [&]() -> bool
	{
		const AMJPlayerController* PC = Player();
		if (!Truck || !PC || PC->Mode() == EMJPlayerMode::Truck)
		{
			return true;
		}
		if (FVector::Dist2D(Truck->GetActorLocation(), Location) < 3500.0f)
		{
			return true;
		}
		return Point(TEXT("Truck"), TEXT("place.truck"));
	};
	// The fuel run: a refinery with something in it, then the return ship's fuel port.
	auto FuelRun = [&]() -> bool
	{
		if (F.bRefuelled) { return Point(TEXT("ReturnShip"), TEXT("place.returnship")); }
		if (FuelState != EMJFuel::Idle) { return false; }
		const float Needed = MJIds::ShipTank - F.ShipFuel;
		const int32 Richer = F.RefineryFuel[0] >= F.RefineryFuel[1] ? 0 : 1;
		const bool bWorthATrip = F.RefineryFuel[Richer] >= 8.0f && F.TrailerFuel < MJIds::TrailerTank - 1.0f;
		if (F.TrailerFuel >= FMath::Min(Needed, MJIds::TrailerTank) - 0.5f || (F.TrailerFuel >= 1.0f && !bWorthATrip)) { Location = ShipPort() + FVector(0.0f, 0.0f, 80.0f); Name = MJ::T(TEXT("place.shipport")); return TruckFirst(); }
		Point(Richer == 0 ? TEXT("Refinery1") : TEXT("Refinery2"), Richer == 0 ? TEXT("place.refinery1") : TEXT("place.refinery2"));
		return TruckFirst();
	};
	switch (Mission->Objective())
	{
	case EMJObjective::ExitSite:
		if (!F.bHatchOpen && Thing(TEXT("Hatch")))
		{
			Location = Thing(TEXT("Hatch"))->GetActorLocation() + FVector(0, 0, 110.0f);
			Name = MJ::T(TEXT("place.hatch"));
			return true;
		}
		return false;
	case EMJObjective::Gear:
		// Comp knows where the ship fell, not where each piece landed: the search is Elias's.
		if (FVector::Dist2D(Here, PlaceLocation(TEXT("Wreck"))) > 4500.0f) { return Point(TEXT("Wreck"), TEXT("place.wreck")); }
		return false;
	case EMJObjective::Truck:
		return Truck && Point(TEXT("Truck"), TEXT("place.truck"));
	case EMJObjective::Drills:
	{
		float Best = TNumericLimits<float>::Max();
		bool bAny = false;
		for (int32 i = 0; i < 2; ++i)
		{
			const FName Id(*FString::Printf(TEXT("Drill%d"), i + 1));
			if (Thing(Id) && !F.HasDrill(i))
			{
				const float Distance = FVector::Dist(Here, Thing(Id)->GetActorLocation());
				if (Distance < Best)
				{
					Best = Distance;
					Location = PlaceLocation(Id);
					Name = MJ::T(FString::Printf(TEXT("place.drill%d"), i + 1));
					bAny = true;
				}
			}
		}
		return bAny;
	}
	case EMJObjective::Hub:
		for (int32 i = 0; i < MJIds::NumBuilds; ++i)
		{
			if (MJIds::Builds[i].bRequired && F.BuildState(i) == EMJBuildState::Stored) { return Point(TEXT("HubPile"), TEXT("place.hub")); }
		}
		return FuelRun(); // the robots are building: time for the fuel
	case EMJObjective::Depart:
		return FuelRun();
	default:
		return false;
	}
}

FText AMJGameMode::ObjectiveTitle() const
{
	const int32 Number = UMJMission::Number(Mission->Objective());
	return MJ::TF(TEXT("objective.title"), { FString::FromInt(UMJMission::Shown(Mission->Objective(), Mission->Facts.Mode)), MJ::S(FString::Printf(TEXT("objective.%d"), Number)) });
}

FText AMJGameMode::ObjectiveDetail() const
{
	const FMJFacts& F = Mission->Facts;
	switch (Mission->Objective())
	{
	case EMJObjective::Gear: return MJ::TF(TEXT("objective.detail.gear"), { FString::FromInt(F.GearCount()), MissingGearList() }); // "{0} / 4 — missing: {1}"
	case EMJObjective::Drills: return MJ::TF(TEXT("objective.detail.drills"), { FString::FromInt(F.DrillCount()) });
	case EMJObjective::Hub:
	{
		int32 Ordered = 0;
		for (int32 i = 0; i < MJIds::NumBuilds; ++i)
		{
			if (MJIds::Builds[i].bRequired && F.BuildState(i) == EMJBuildState::Ordered) { ++Ordered; }
		}
		return MJ::TF(TEXT("objective.detail.hub"), { FString::FromInt(F.HubCount()), FString::FromInt(Ordered), FString::FromInt(F.RobotsOnline()) });
	}
	case EMJObjective::Depart:
	{
		const FString FuelProgress = MJ::TF(TEXT("objective.detail.fuel"), MJStyle::FuelLineArgs(F.ShipFuel, MJIds::ShipTank, F.TrailerFuel, MJIds::TrailerTank, F.RefineryFuel[0], F.RefineryFuel[1], MJIds::RefineryTank)).ToString();
		if (F.bRefuelled)
		{
			return FText::FromString(FuelProgress + TEXT(" · ") + MJ::S(TEXT("objective.detail.board")));
		}
		return FText::FromString(FuelProgress);
	}
	default: return FText::GetEmpty();
	}
}

FText AMJGameMode::ObjectiveExtras() const
{
	// Brief 0.64: leaving needs only the fuel (Wanted() goes straight to it outside Exploration), but the rest of the
	// site stays there in every mode and still counts in the report: the game says so, instead of only "fuel".
	const FMJFacts& F = Mission->Facts;
	if (Mission->Objective() != EMJObjective::Depart
		|| (F.DrillCount() == 2 && F.HubCount() == 3 && F.GearCount() == 4 && F.RobotsOnline() == MJIds::NumRobots))
	{
		return FText::GetEmpty();
	}
	return MJ::TF(TEXT("objective.extras"), { FString::FromInt(F.DrillCount()), FString::FromInt(F.HubCount()), FString::FromInt(F.GearCount()), FString::FromInt(F.RobotsOnline()) });
}

void AMJGameMode::ObjectiveLines(TArray<FMJObjectiveLine>& Out) const
{
	// Brief 3.3: all the objectives at once, by priority, not only the next one. First what the mission needs, in the order
	// this mode takes it (UMJMission::Wanted): the one now with its numbers, then the ones after it. Then what stays
	// optional and counts in the report, the most useful first: the drills feed the fuel, the hub, the robots, the gear.
	Out.Reset();
	if (!Mission)
	{
		return;
	}
	const FMJFacts& F = Mission->Facts;
	const EMJObjective Now = Mission->Objective();
	if (Now == EMJObjective::None || Now == EMJObjective::Report)
	{
		return;
	}
	TArray<EMJObjective> Path = { EMJObjective::LinkComp, EMJObjective::ExitSite };
	if (F.Mode == 0) { Path.Add(EMJObjective::Drills); Path.Add(EMJObjective::Hub); }
	Path.Add(EMJObjective::Depart);
	bool bPast = true;
	for (const EMJObjective Step : Path)
	{
		if (Step == Now)
		{
			bPast = false;
			FMJObjectiveLine ObjLine;
			ObjLine.Kind = FMJObjectiveLine::EKind::Now;
			ObjLine.Text = MJ::S(FString::Printf(TEXT("objective.%d"), UMJMission::Number(Step)));
			ObjLine.Detail = ObjectiveDetail().ToString();
			Out.Add(ObjLine);
		}
		else if (!bPast)
		{
			FMJObjectiveLine ObjLine;
			ObjLine.Kind = FMJObjectiveLine::EKind::Next;
			ObjLine.Text = MJ::S(FString::Printf(TEXT("objective.%d"), UMJMission::Number(Step)));
			Out.Add(ObjLine);
		}
	}
	// Section 25: only the side missions the player keeps pinned (in the Comp); the main mission above is always shown.
	for (const FMJSideMission& Side : SideMissions())
	{
		if (!Side.bPinned)
		{
			continue;
		}
		FMJObjectiveLine SideLine;
		SideLine.Kind = Side.Done() ? FMJObjectiveLine::EKind::Done : FMJObjectiveLine::EKind::Open;
		SideLine.Text = Side.Title;
		if (Side.Id == 3 && Side.Have < Side.Of)
		{
			SideLine.Detail = MJ::TF(TEXT("objective.detail.gear"), { FString::FromInt(Side.Have), MissingGearList() }).ToString();
		}
		else
		{
			SideLine.Detail = MJStyle::TankText((float)Side.Have, (float)Side.Of);
		}
		Out.Add(SideLine);
	}
}

TArray<FMJSideMission> AMJGameMode::SideMissions() const
{
	// The drills feed the fuel, the hub, the robots, the gear: the most useful first. In Exploration the drills and the hub
	// are steps of the main mission (UMJMission::Wanted), so they are not side missions there.
	TArray<FMJSideMission> Out;
	if (!Mission)
	{
		return Out;
	}
	const FMJFacts& F = Mission->Facts;
	auto Add = [&](int32 Id, const TCHAR* Key, int32 Have, int32 Of)
	{
		FMJSideMission Side;
		Side.Id = Id;
		Side.Title = MJ::S(Key);
		Side.Have = Have;
		Side.Of = Of;
		Side.bPinned = !((F.Unpinned >> Id) & 1);
		Out.Add(Side);
	};
	if (F.Mode != 0) { Add(0, TEXT("hud.obj.drills"), F.DrillCount(), 2); }
	if (F.Mode != 0) { Add(1, TEXT("hud.obj.hub"), F.HubCount(), 3); }
	Add(2, TEXT("hud.obj.robots"), F.RobotsOnline(), MJIds::NumRobots);
	Add(3, TEXT("hud.obj.gear"), F.GearCount(), 4);
	return Out;
}

void AMJGameMode::TogglePin(int32 Id)
{
	if (!Mission || Id < 0 || Id > 7)
	{
		return;
	}
	Mission->Facts.Unpinned ^= (uint8)(1 << Id);
	UE_LOG(LogMJ, Log, TEXT("Side mission %d %s"), Id, ((Mission->Facts.Unpinned >> Id) & 1) ? TEXT("unpinned") : TEXT("pinned"));
	if (UMJAudio* Audio = UMJAudio::Get(this)) { Audio->Play(TEXT("A_UI_Click"), 0.7f); }
}
