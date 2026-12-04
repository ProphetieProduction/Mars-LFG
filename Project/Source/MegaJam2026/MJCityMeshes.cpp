#include "MJCityMeshes.h"
#include "MJCore.h"
#include "MJGameMode.h"
#include "MJMission.h"
#include "MJPlayer.h"
#include "MJWorld.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Components/StaticMeshComponent.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "HAL/PlatformMisc.h"

namespace
{
	const TCHAR* DataFile = TEXT("CityMeshes.json");
	const TCHAR* AnchorId = TEXT("HubPile");
	constexpr float TickEvery = 0.5f;      // seconds between two looks at the build states
	constexpr float YardGapCm = 600.0f;    // free ground between the hub pile and the first row of kits

	TSharedPtr<FJsonObject> Data()
	{
		static TSharedPtr<FJsonObject> Cached;
		if (!Cached.IsValid())
		{
			Cached = MJ::ReadJsonFile(MJ::DataDir() / DataFile);
			if (!Cached.IsValid())
			{
				UE_LOG(LogMJ, Warning, TEXT("City: %s missing or unreadable"), DataFile);
				Cached = MakeShared<FJsonObject>();
			}
		}
		return Cached;
	}

	double Num(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field, double Fallback)
	{
		double Value = Fallback;
		if (Obj.IsValid()) { Obj->TryGetNumberField(Field, Value); }
		return Value;
	}

	bool Flag(const TCHAR* Switch) { return FParse::Param(FCommandLine::Get(), Switch); }
}

FString MJCity::Path(const FString& Type, bool bKit)
{
	const TSharedPtr<FJsonObject>* Meshes = nullptr;
	const TSharedPtr<FJsonObject>* Entry = nullptr;
	FString Result;
	if (Data()->TryGetObjectField(TEXT("meshes"), Meshes) && (*Meshes)->TryGetObjectField(Type, Entry))
	{
		(*Entry)->TryGetStringField(bKit ? TEXT("kit") : TEXT("final"), Result);
	}
	return Result;
}

UStaticMesh* MJCity::Mesh(const FString& Type, bool bKit)
{
	const FString P = Path(Type, bKit);
	if (P.IsEmpty()) { return nullptr; }
	UStaticMesh* Found = LoadObject<UStaticMesh>(nullptr, *P, nullptr, LOAD_NoWarn);
	if (!Found) { UE_LOG(LogMJ, Error, TEXT("City mesh not found: %s"), *P); }
	return Found;
}

FString MJCity::TypeOfBuild(const FString& BuildId)
{
	const TSharedPtr<FJsonObject>* Builds = nullptr;
	FString Result;
	if (Data()->TryGetObjectField(TEXT("builds"), Builds)) { (*Builds)->TryGetStringField(BuildId, Result); }
	return Result;
}

bool UMJCitySubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UMJCitySubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UMJCitySubsystem, STATGROUP_Tickables);
}

AMJThing* UMJCitySubsystem::Place(UStaticMesh* Mesh, const FName& Id, const FTransform& Where)
{
	UWorld* World = GetWorld();
	AMJThing* Thing = (World && Mesh) ? World->SpawnActor<AMJThing>(AMJThing::StaticClass(), Where) : nullptr;
	if (Thing && Thing->Mesh)
	{
		Thing->Id = Id;
		Thing->Mesh->SetStaticMesh(Mesh);
		Thing->SetActorScale3D(Where.GetScale3D());
	}
	return Thing;
}

void UMJCitySubsystem::Clear()
{
	for (FYardKit& Kit : Yard) { if (Kit.Actor.IsValid()) { Kit.Actor->Destroy(); } }
	for (TWeakObjectPtr<AMJThing>& P : Preview) { if (P.IsValid()) { P->Destroy(); } }
	for (TWeakObjectPtr<AMJThing>& P : Props) { if (P.IsValid()) { P->Destroy(); } }
	Yard.Reset();
	Preview.Reset();
	Props.Reset();
	PropAt.Reset();
}

void UMJCitySubsystem::DressYard(AMJGameMode& Game)
{
	AMJThing* Pile = Game.Thing(AnchorId);
	const TSharedPtr<FJsonObject>* YardObj = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Kits = nullptr;
	if (!Pile || !Data()->TryGetObjectField(TEXT("yard"), YardObj) || !(*YardObj)->TryGetArrayField(TEXT("kits"), Kits))
	{
		return;
	}
	const float Step = static_cast<float>(Num(*YardObj, TEXT("stepM"), 4.0) * 100.0);
	const float RowStep = static_cast<float>(Num(*YardObj, TEXT("rowStepM"), 4.5) * 100.0);
	const int32 PerRow = FMath::Max(1, (int32)Num(*YardObj, TEXT("perRow"), 7));
	const float YawOffset = static_cast<float>(Num(*YardObj, TEXT("yaw"), 0.0));

	// Rows run along the pile's local Y, on its back side (local -X), clear of its bounds.
	FVector Origin, Extent;
	Pile->GetActorBounds(true, Origin, Extent);
	const FRotator PileYaw(0.0f, Pile->GetActorRotation().Yaw, 0.0f);
	const FVector Back = PileYaw.RotateVector(FVector(-1.0f, 0.0f, 0.0f));
	const FVector Side = PileYaw.RotateVector(FVector(0.0f, 1.0f, 0.0f));
	const float Reach = static_cast<float>(FMath::Abs(Back.X) * Extent.X + FMath::Abs(Back.Y) * Extent.Y);
	const FVector Start = FVector(Origin.X, Origin.Y, 0.0f) + Back * (Reach + YardGapCm);

	int32 Slot = 0;
	FVector Sum = FVector::ZeroVector;
	for (const TSharedPtr<FJsonValue>& Value : *Kits)
	{
		const FString Key = Value.IsValid() ? Value->AsString() : FString();
		int32 Build = -1;
		for (int32 i = 0; i < MJIds::NumBuilds; ++i)
		{
			if (Key == MJIds::Builds[i].Id) { Build = i; break; }
		}
		const FString Type = Build >= 0 ? MJCity::TypeOfBuild(Key) : Key;
		UStaticMesh* Mesh = MJCity::Mesh(Type, true);
		if (!Mesh) { continue; }
		const int32 Row = Slot / PerRow;
		const int32 Col = Slot % PerRow;
		FVector At = Start + Back * (Row * RowStep) + Side * ((Col - (PerRow - 1) * 0.5f) * Step);
		At.Z = Game.GroundZ(At);
		const FTransform Where(FRotator(0.0f, PileYaw.Yaw + YawOffset, 0.0f), At);
		if (AMJThing* Kit = Place(Mesh, FName(*(TEXT("CityKit_") + Key)), Where))
		{
			Yard.Add({ Kit, Build });
			Sum += At;
			++Slot;
		}
	}
	YardCentre = Slot > 0 ? Sum / Slot : Pile->GetActorLocation();
	Anchor = Pile;
	UE_LOG(LogMJ, Log, TEXT("City: %d kits beside the hub pile, centre %s"), Slot, *YardCentre.ToString());
}

void UMJCitySubsystem::DressPreview(AMJGameMode& Game)
{
	const TSharedPtr<FJsonObject> Site = MJ::ReadJsonFile(MJ::DataDir() / TEXT("Site.json"));
	const TSharedPtr<FJsonObject>* Plan = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Parcels = nullptr;
	if (!Site.IsValid() || !Site->TryGetObjectField(TEXT("cityPlan"), Plan) || !(*Plan)->TryGetArrayField(TEXT("parcels"), Parcels))
	{
		return;
	}
	FVector Sum = FVector::ZeroVector;
	for (const TSharedPtr<FJsonValue>& Value : *Parcels)
	{
		const TSharedPtr<FJsonObject> P = Value.IsValid() ? Value->AsObject() : nullptr;
		FString Type;
		bool bUnder = false;
		if (!P.IsValid() || !P->TryGetStringField(TEXT("type"), Type) || Num(P, TEXT("tier"), 1) < 2) { continue; }
		if (P->TryGetBoolField(TEXT("underground"), bUnder) && bUnder) { continue; }
		UStaticMesh* Mesh = MJCity::Mesh(Type, false);
		if (!Mesh) { continue; }
		FVector At(Num(P, TEXT("x"), 0) * 100.0, Num(P, TEXT("y"), 0) * 100.0, 0.0);
		At.Z = Game.GroundZ(At);
		// Fit the parcel like the gold plan does: depth "h" along X, width "w" along Y.
		const FBoxSphereBounds B = Mesh->GetBounds();
		const float Fit = static_cast<float>(FMath::Min(Num(P, TEXT("h"), 30) * 100.0 / FMath::Max(1.0, B.BoxExtent.X * 2.0),
		                             Num(P, TEXT("w"), 30) * 100.0 / FMath::Max(1.0, B.BoxExtent.Y * 2.0)));
		const FTransform Where(FRotator(0.0f, Num(P, TEXT("yaw"), 0), 0.0f), At, FVector(FMath::Clamp(Fit, 0.2f, 3.0f)));
		if (AMJThing* Building = Place(Mesh, FName(*(TEXT("CityPreview_") + Type)), Where))
		{
			Preview.Add(Building);
			Sum += At;
			if (Type == TEXT("reactor")) { ReactorAt = At; }
		}
	}
	PreviewCentre = Preview.Num() > 0 ? Sum / Preview.Num() : YardCentre;
	UE_LOG(LogMJ, Log, TEXT("City preview: %d buildings on their parcels, centre %s"), Preview.Num(), *PreviewCentre.ToString());
}

void UMJCitySubsystem::DressProps(AMJGameMode& Game)
{
	const TSharedPtr<FJsonObject> File = MJ::ReadJsonFile(MJ::DataDir() / TEXT("Props15.json"));
	const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
	FString Root = TEXT("/Game/Art/Props/Game15");
	if (!File.IsValid() || !File->TryGetArrayField(TEXT("props"), List))
	{
		UE_LOG(LogMJ, Warning, TEXT("Props: Props15.json missing or without \"props\""));
		return;
	}
	File->TryGetStringField(TEXT("root"), Root);
	TMap<FString, UStaticMesh*> Loaded;
	FVector PipeSum = FVector::ZeroVector;
	int32 Pipes = 0;
	for (const TSharedPtr<FJsonValue>& Value : *List)
	{
		const TSharedPtr<FJsonObject> P = Value.IsValid() ? Value->AsObject() : nullptr;
		FString Name;
		if (!P.IsValid() || !P->TryGetStringField(TEXT("mesh"), Name)) { continue; }
		UStaticMesh*& Mesh = Loaded.FindOrAdd(Name);
		if (!Mesh)
		{
			const FString Path = FString::Printf(TEXT("%s/%s/SM_G15_%s.SM_G15_%s"), *Root, *Name, *Name, *Name);
			Mesh = LoadObject<UStaticMesh>(nullptr, *Path, nullptr, LOAD_NoWarn);
			if (!Mesh) { UE_LOG(LogMJ, Error, TEXT("Props: mesh not found %s"), *Path); continue; }
		}
		const float Yaw = static_cast<float>(Num(P, TEXT("yaw"), 0.0));
		FVector At;
		float WorldYaw = Yaw;
		FString ParentId;
		AMJThing* Parent = P->TryGetStringField(TEXT("parent"), ParentId) ? Game.Thing(FName(*ParentId)) : nullptr;
		if (Parent)
		{
			// Like Site.json: lx forward, ly left, in metres, in the parent's frame.
			const FTransform Local(FRotator(0.0f, Yaw, 0.0f), FVector(Num(P, TEXT("lx"), 0) * 100.0, -Num(P, TEXT("ly"), 0) * 100.0, 0.0));
			const FTransform World = Local * FTransform(FRotator(0.0f, Parent->GetActorRotation().Yaw, 0.0f), Parent->GetActorLocation());
			At = World.GetLocation();
			WorldYaw = static_cast<float>(World.Rotator().Yaw);
		}
		else
		{
			At = FVector(Num(P, TEXT("x"), 0) * 100.0, Num(P, TEXT("y"), 0) * 100.0, 0.0);
		}
		At.Z = Game.GroundZ(At) + Num(P, TEXT("z"), 0) * 100.0;
		AMJThing* Prop = Place(Mesh, FName(*FString::Printf(TEXT("Prop15_%s_%d"), *Name, Props.Num())), FTransform(FRotator(0.0f, WorldYaw, 0.0f), At));
		if (!Prop) { continue; }
		FString Collision = TEXT("box");
		P->TryGetStringField(TEXT("collision"), Collision);
		if (Collision == TEXT("none")) { Prop->SetActorEnableCollision(false); }
		Props.Add(Prop);
		if (!PropAt.Contains(Name)) { PropAt.Add(Name, At); }
		if (Name == TEXT("pipeline_droite")) { PipeSum += At; ++Pipes; }
	}
	if (Pipes > 0) { PropAt.Add(TEXT("pipeline"), PipeSum / Pipes); }
	UE_LOG(LogMJ, Log, TEXT("Props: %d game props placed from Props15.json"), Props.Num());
}

void UMJCitySubsystem::Tick(float DeltaTime)
{
	UWorld* World = GetWorld();
	AMJGameMode* Game = World ? Cast<AMJGameMode>(World->GetAuthGameMode()) : nullptr;
	if (!Game) { return; }
	const bool bShots = Flag(TEXT("MJCityShots"));
	if (bShots || Flag(TEXT("MJGame15Shots"))) { TickShots(*Game, DeltaTime); }

	Throttle -= DeltaTime;
	if (Throttle > 0.0f) { return; }
	Throttle = TickEvery;

	AMJThing* Pile = Game->Thing(AnchorId);
	if (!Pile) { return; }
	if (Anchor.Get() != Pile)
	{
		Clear();
		DressYard(*Game);
		DressProps(*Game);
		if (bShots || Flag(TEXT("MJCityPreview"))) { DressPreview(*Game); }
	}
	for (FYardKit& Kit : Yard)
	{
		if (!Kit.Actor.IsValid() || Kit.Build < 0) { continue; }
		const bool bStored = !Game->Mission || Game->Mission->Facts.BuildState(Kit.Build) == EMJBuildState::Stored;
		if (Kit.Actor->IsHidden() == bStored) { Kit.Actor->SetShown(bStored); }
	}
}

void UMJCitySubsystem::TickShots(AMJGameMode& Game, float DeltaTime)
{
	ShotClock += DeltaTime;
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	auto Look = [&](const FVector& From, const FVector& To, float Fov)
	{
		ACameraActor* Cam = GetWorld()->SpawnActor<ACameraActor>(From, (To - From).Rotation());
		if (Cam && PC) { Cam->GetCameraComponent()->SetFieldOfView(Fov); PC->SetViewTarget(Cam); }
		if (AMJPlayerController* MJPC = Cast<AMJPlayerController>(PC)) { MJPC->SetComp(EMJCompState::Closed); }
	};
	auto Next = [&]() { ++ShotStep; ShotClock = 0.0f; };
	if (Flag(TEXT("MJGame15Shots")))
	{
		// name, prop to look at, camera offset from it (cm), look-at height (cm), field of view
		struct FShot { const TCHAR* Name; const TCHAR* Prop; FVector From; float Up; float Fov; };
		static const FShot Shots[] = {
			{ TEXT("game15_1_cabin_props"), TEXT("radiocassette"), FVector(160.0f, -110.0f, 110.0f), 15.0f, 60.0f },
			{ TEXT("game15_2_hub_pile"), TEXT("rack_bonbonnes"), FVector(900.0f, 1400.0f, 650.0f), 100.0f, 70.0f },
			{ TEXT("game15_3_drop_pod"), TEXT("drop_pod"), FVector(-900.0f, -700.0f, 350.0f), 150.0f, 65.0f },
			{ TEXT("game15_4_pipeline"), TEXT("pipeline"), FVector(1600.0f, -1500.0f, 700.0f), 100.0f, 70.0f },
			{ TEXT("game15_5_dish"), TEXT("antenne_parabolique"), FVector(650.0f, 450.0f, 300.0f), 150.0f, 65.0f },
		};
		constexpr int32 NumShots = UE_ARRAY_COUNT(Shots);
		if (ShotStep == 0)
		{
			if (ShotClock > 3.0f) { if (Game.App() != EMJApp::Playing) { Game.NewGame(); } Next(); }
		}
		else if (ShotStep == 1)
		{
			if (Game.App() == EMJApp::Playing && Props.Num() > 0 && ShotClock > 6.0f) { Next(); }
		}
		else if (ShotStep < 2 + NumShots * 2)
		{
			const FShot& S = Shots[(ShotStep - 2) / 2];
			const bool bAim = ((ShotStep - 2) % 2) == 0;
			if (bAim && ShotClock > 1.0f)
			{
				const FVector* Target = PropAt.Find(S.Prop);
				const FVector At = (Target ? *Target : YardCentre) + FVector(0.0f, 0.0f, S.Up);
				Look(At + S.From, At, S.Fov);
				Next();
			}
			else if (!bAim && ShotClock > 3.0f) { Game.Capture(S.Name); Next(); }
		}
		else if (ShotStep == 2 + NumShots * 2 && ShotClock > 3.0f)
		{
			UE_LOG(LogMJ, Log, TEXT("Game15 shots done"));
			FPlatformMisc::RequestExit(false);
			Next();
		}
		return;
	}
	switch (ShotStep)
	{
	case 0: if (ShotClock > 3.0f) { if (Game.App() != EMJApp::Playing) { Game.NewGame(); } Next(); } break;
	case 1:
		if (Game.App() == EMJApp::Playing && Yard.Num() > 0 && ShotClock > 6.0f)
		{
			const FVector Pile = Anchor.IsValid() ? Anchor->GetActorLocation() : YardCentre;
			const FVector Away = (YardCentre - Pile).GetSafeNormal2D();
			Look(YardCentre + Away * 2600.0f + FVector(0, 0, 1100.0f), YardCentre, 70.0f);
			Next();
		}
		break;
	case 2: if (ShotClock > 3.0f) { Game.Capture(TEXT("city335_1_kit_yard")); Next(); } break;
	case 3: if (ShotClock > 1.0f) { Look(PreviewCentre + FVector(-9000.0f, -6000.0f, 6500.0f), PreviewCentre, 75.0f); Next(); } break;
	case 4: if (ShotClock > 3.0f) { Game.Capture(TEXT("city335_2_buildings")); Next(); } break;
	case 5:
		if (ShotClock > 1.0f)
		{
			const FVector Target = ReactorAt.IsZero() ? PreviewCentre : ReactorAt;
			Look(Target + FVector(-4500.0f, -3000.0f, 2200.0f), Target + FVector(0, 0, 600.0f), 70.0f);
			Next();
		}
		break;
	case 6: if (ShotClock > 3.0f) { Game.Capture(TEXT("city335_3_reactor")); Next(); } break;
	case 7: if (ShotClock > 3.0f) { UE_LOG(LogMJ, Log, TEXT("City shots done")); FPlatformMisc::RequestExit(false); Next(); } break;
	default: break;
	}
}
