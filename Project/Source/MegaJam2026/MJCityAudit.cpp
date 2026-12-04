// Diagnostic only. Run the game with -MJCityAudit (not with -MJAuto). See Docs/Art/Import/3.35/REPONSE-R6.md.
#include "MJCityAudit.h"
#include "MJGameMode.h"
#include "MJCore.h"
#include "MJPlayer.h"
#include "MJUi.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInterface.h"

namespace
{
	struct FAuditMesh
	{
		FString ObjectPath;
		FString Folder;
		FString Shot;
	};

	struct FAuditReport
	{
		FString Line;
		bool bNoTexture = true;
	};

	enum class EAuditPhase : uint8
	{
		Prepare,
		Pose,
		Settle,
		Advance,
		Flush,
		Stopped
	};

	// Art/City on disk, 15 Nov 2026, excluding Shared (clay material instances, not a mesh).
	// Unioned with every kit/final path in CityMeshes.json so a folder the JSON does not name is still visited.
	const TCHAR* KnownFolders[] = {
		TEXT("battery_kit"),
		TEXT("charge_kit"),
		TEXT("civic_final"),
		TEXT("civic_kit"),
		TEXT("comms_final"),
		TEXT("comms_kit"),
		TEXT("drill_kit"),
		TEXT("fuel_farm_final"),
		TEXT("fuel_farm_kit"),
		TEXT("greenhouse_kit"),
		TEXT("hub_kit"),
		TEXT("ice_station_final"),
		TEXT("ice_station_kit"),
		TEXT("memorial_final"),
		TEXT("memorial_kit"),
		TEXT("quarters_kit"),
		TEXT("reactor_final"),
		TEXT("reactor_kit"),
		TEXT("recycling_final"),
		TEXT("recycling_kit"),
		TEXT("refinery_kit"),
		TEXT("robot_depot_kit"),
		TEXT("solar_kit"),
		TEXT("tbm_yard_final"),
		TEXT("tbm_yard_kit"),
		TEXT("terminal_final"),
		TEXT("terminal_kit"),
	};

	constexpr float SettleSeconds = 0.5f;
	constexpr float FlushSeconds = 1.0f;
	constexpr float StepCapSeconds = 0.1f;
	constexpr float AuditFov = 40.0f;

	EAuditPhase AuditPhase = EAuditPhase::Prepare;
	TArray<FAuditMesh> AuditList;
	int32 AuditIndex = 0;
	int32 AuditBare = 0;
	float AuditClock = 0.0f;
	FString AuditLine;
	bool bAuditMeshBare = true;
	TWeakObjectPtr<AStaticMeshActor> AuditActor;
	TWeakObjectPtr<ACameraActor> AuditCamera;
	TWeakObjectPtr<UExponentialHeightFogComponent> AuditHaze;
	float AuditFogDensity = 0.0f;
	float AuditFogStart = 0.0f;
	bool bAuditFogSaved = false;

	FString ConventionalPath(const TCHAR* FolderName)
	{
		return FString::Printf(TEXT("/Game/Art/City/%s/SM_City_%s.SM_City_%s"), FolderName, FolderName, FolderName);
	}

	FString FolderOf(const FString& ObjectPath)
	{
		FString PackagePath = ObjectPath;
		int32 DotAt = INDEX_NONE;
		if (PackagePath.FindChar(TEXT('.'), DotAt))
		{
			PackagePath.LeftInline(DotAt);
		}
		int32 LastSlash = INDEX_NONE;
		if (PackagePath.FindLastChar(TEXT('/'), LastSlash) && LastSlash > 0)
		{
			const FString Head = PackagePath.Left(LastSlash);
			int32 ParentSlash = INDEX_NONE;
			if (Head.FindLastChar(TEXT('/'), ParentSlash))
			{
				return Head.Mid(ParentSlash + 1);
			}
		}
		return TEXT("mesh");
	}

	void AddPath(TArray<FAuditMesh>& Out, TSet<FString>& SeenPaths, const FString& ObjectPath)
	{
		if (ObjectPath.IsEmpty() || SeenPaths.Contains(ObjectPath))
		{
			return;
		}
		if (ObjectPath.Contains(TEXT("/Shared/"), ESearchCase::IgnoreCase))
		{
			return;
		}
		SeenPaths.Add(ObjectPath);
		FAuditMesh Item;
		Item.ObjectPath = ObjectPath;
		Item.Folder = FolderOf(ObjectPath);
		Item.Shot = Item.Folder;
		Out.Add(Item);
	}

	void CollectMeshes()
	{
		TSet<FString> SeenPaths;
		const TSharedPtr<FJsonObject> Data = MJ::ReadJsonFile(MJ::DataDir() / TEXT("CityMeshes.json"));
		const TSharedPtr<FJsonObject>* MeshTable = nullptr;
		if (Data.IsValid() && Data->TryGetObjectField(TEXT("meshes"), MeshTable) && MeshTable && (*MeshTable).IsValid())
		{
			for (const auto& Pair : (*MeshTable)->Values)
			{
				const TSharedPtr<FJsonObject>* EntryObj = nullptr;
				if (!Pair.Value.IsValid() || !Pair.Value->TryGetObject(EntryObj) || !EntryObj || !(*EntryObj).IsValid())
				{
					continue;
				}
				FString KitPath;
				FString FinalPath;
				(*EntryObj)->TryGetStringField(TEXT("kit"), KitPath);
				(*EntryObj)->TryGetStringField(TEXT("final"), FinalPath);
				AddPath(AuditList, SeenPaths, KitPath);
				AddPath(AuditList, SeenPaths, FinalPath);
			}
		}
		else
		{
			UE_LOG(LogMJ, Warning, TEXT("CityAudit: CityMeshes.json missing, known folders only"));
		}

		for (int32 FolderIndex = 0; FolderIndex < UE_ARRAY_COUNT(KnownFolders); ++FolderIndex)
		{
			AddPath(AuditList, SeenPaths, ConventionalPath(KnownFolders[FolderIndex]));
		}

		AuditList.Sort([](const FAuditMesh& Left, const FAuditMesh& Right)
		{
			return Left.ObjectPath < Right.ObjectPath;
		});

		TSet<FString> ShotNames;
		for (FAuditMesh& Item : AuditList)
		{
			FString Shot = Item.Folder;
			int32 Dup = 2;
			while (ShotNames.Contains(Shot))
			{
				Shot = FString::Printf(TEXT("%s_%d"), *Item.Folder, Dup);
				++Dup;
			}
			ShotNames.Add(Shot);
			Item.Shot = Shot;
		}
	}

	// UE 5.9: the old GetUsedTextures(quality, feature level) overload is an empty stub.
	// The live call, with its default arguments, walks every quality level, so a texture kept for one level still counts.
	// Per slot, tex= is that unique count (engine textures included, tagged). The mesh line's textures N counts only paths under /Game/ (engine and plugin defaults do not count).
	FAuditReport Describe(UStaticMesh* LoadedMesh, const FString& MeshPath)
	{
		FAuditReport Report;
		if (!LoadedMesh)
		{
			Report.bNoTexture = true;
			Report.Line = FString::Printf(TEXT("CityAudit: %s | slots 0 | textures 0 | NO TEXTURE | MISSING"), *MeshPath);
			return Report;
		}

		const TArray<FStaticMaterial>& SlotList = LoadedMesh->GetStaticMaterials();
		const int32 SlotCount = SlotList.Num();
		TArray<FString> SlotBits;
		TSet<FString> RealPaths;
		SlotBits.Reserve(SlotCount);

		for (int32 SlotIndex = 0; SlotIndex < SlotCount; ++SlotIndex)
		{
			UMaterialInterface* SlotMat = SlotList[SlotIndex].MaterialInterface;
			if (!SlotMat)
			{
				SlotBits.Add(FString::Printf(TEXT("%d:none parent=none tex=0 []"), SlotIndex));
				continue;
			}

			FString ParentLabel = TEXT("none");
			if (const UMaterialInstance* AsInst = Cast<UMaterialInstance>(SlotMat))
			{
				ParentLabel = AsInst->Parent ? AsInst->Parent->GetName() : TEXT("none");
			}

			TArray<UTexture*> UsedTextures;
			SlotMat->GetUsedTextures(UsedTextures);
			TArray<FString> TexNames;
			TSet<FString> SeenInSlot;
			for (UTexture* TexObject : UsedTextures)
			{
				if (!TexObject)
				{
					continue;
				}
				const FString TexPath = TexObject->GetPathName();
				if (SeenInSlot.Contains(TexPath))
				{
					continue;
				}
				SeenInSlot.Add(TexPath);
				// the architect: engine and plugin defaults (T_White_*, T_Generic_N from the glTF masters) are not real textures; only /Game/ counts.
				const bool bEngineTex = !TexPath.StartsWith(TEXT("/Game/"), ESearchCase::IgnoreCase);
				if (!bEngineTex)
				{
					RealPaths.Add(TexPath);
				}
				TexNames.Add(bEngineTex
					? FString::Printf(TEXT("%s (default)"), *TexObject->GetName())
					: TexObject->GetName());
			}

			SlotBits.Add(FString::Printf(TEXT("%d:%s parent=%s tex=%d [%s]"),
				SlotIndex, *SlotMat->GetName(), *ParentLabel, TexNames.Num(), *FString::Join(TexNames, TEXT(", "))));
		}

		Report.bNoTexture = RealPaths.Num() == 0;
		const TCHAR* Verdict = Report.bNoTexture ? TEXT("NO TEXTURE") : TEXT("TEXTURED");
		const FString Materials = SlotBits.Num() ? FString::Join(SlotBits, TEXT("; ")) : FString(TEXT("(no slots)"));
		Report.Line = FString::Printf(TEXT("CityAudit: %s | slots %d | textures %d | %s | %s"),
			*MeshPath, SlotCount, RealPaths.Num(), Verdict, *Materials);
		return Report;
	}

	void EaseFog(UWorld* AuditWorld)
	{
		if (bAuditFogSaved)
		{
			return;
		}
		for (TActorIterator<AExponentialHeightFog> FogIt(AuditWorld); FogIt; ++FogIt)
		{
			UExponentialHeightFogComponent* Haze = FogIt->GetComponent();
			if (!Haze)
			{
				continue;
			}
			AuditHaze = Haze;
			AuditFogDensity = Haze->FogDensity;
			AuditFogStart = Haze->StartDistance;
			bAuditFogSaved = true;
			// The site haze would swallow a mesh framed from tens of metres. Put back in RestoreFog.
			Haze->SetFogDensity(0.0005f);
			Haze->SetStartDistance(500000.0f);
			break;
		}
	}

	void RestoreFog()
	{
		if (!bAuditFogSaved)
		{
			return;
		}
		bAuditFogSaved = false;
		if (UExponentialHeightFogComponent* Haze = AuditHaze.Get())
		{
			Haze->SetFogDensity(AuditFogDensity);
			Haze->SetStartDistance(AuditFogStart);
		}
	}

	bool PlaceMesh(UWorld* AuditWorld, AMJPlayerController* AuditPlayer, UStaticMesh* LoadedMesh)
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		if (!AuditActor.IsValid())
		{
			AuditActor = AuditWorld->SpawnActor<AStaticMeshActor>(FVector(140000.0f, -110000.0f, 8000.0f), FRotator::ZeroRotator, SpawnParams);
		}
		if (!AuditCamera.IsValid())
		{
			AuditCamera = AuditWorld->SpawnActor<ACameraActor>(FVector::ZeroVector, FRotator::ZeroRotator, SpawnParams);
		}
		AStaticMeshActor* Shown = AuditActor.Get();
		ACameraActor* Cam = AuditCamera.Get();
		UStaticMeshComponent* AuditComp = Shown ? Shown->GetStaticMeshComponent() : nullptr;
		UCameraComponent* AuditLens = Cam ? Cam->GetCameraComponent() : nullptr;
		if (!Shown || !Cam || !AuditComp || !AuditLens)
		{
			return false;
		}

		Shown->SetActorEnableCollision(false);
		Shown->SetActorHiddenInGame(false);
		AuditComp->SetMobility(EComponentMobility::Movable);
		AuditComp->SetSimulatePhysics(false);
		AuditComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		AuditComp->SetCastShadow(true);
		AuditComp->SetStaticMesh(LoadedMesh);
		AuditComp->EmptyOverrideMaterials();
		Shown->SetActorLocation(FVector(140000.0f, -110000.0f, 8000.0f));
		AuditComp->UpdateBounds();
		const float BottomZ = AuditComp->Bounds.Origin.Z - AuditComp->Bounds.BoxExtent.Z;
		Shown->AddActorWorldOffset(FVector(0.0f, 0.0f, 8000.0f - BottomZ));
		AuditComp->UpdateBounds();

		const FBoxSphereBounds ShownBounds = AuditComp->Bounds;
		const FVector Centre = ShownBounds.Origin;
		const float Radius = FMath::Max(ShownBounds.SphereRadius, 80.0f);

		int32 ViewW = 16;
		int32 ViewH = 9;
		AuditPlayer->GetViewportSize(ViewW, ViewH);
		const float Aspect = (ViewW > 0 && ViewH > 0) ? static_cast<float>(ViewW) / static_cast<float>(ViewH) : (16.0f / 9.0f);
		const float HalfHoriz = FMath::DegreesToRadians(AuditFov * 0.5f);
		const float HalfVert = FMath::Atan(FMath::Tan(HalfHoriz) / FMath::Max(Aspect, 0.1f));
		const float FitDistance = Radius / FMath::Max(FMath::Tan(HalfVert), 0.05f) * 1.35f;

		// Same rotation as the sun spawned in AMJGameMode::BuildEnvironment. Rays travel this way; the camera sits up-sun.
		const FVector LightRay = FRotator(-30.0f, 62.0f, 0.0f).Vector();
		const FVector Sideways = FVector::CrossProduct(LightRay, FVector::UpVector).GetSafeNormal();
		FVector FromSun = (-LightRay + Sideways * 0.65f + FVector::UpVector * 0.42f).GetSafeNormal();
		if (FromSun.IsNearlyZero())
		{
			FromSun = FVector(-0.55f, -0.45f, 0.45f).GetSafeNormal();
		}
		const FVector Eye = Centre + FromSun * FitDistance;
		Cam->SetActorLocationAndRotation(Eye, (Centre - Eye).Rotation());
		AuditLens->SetFieldOfView(AuditFov);
		AuditPlayer->SetViewTarget(Cam);
		return true;
	}

	// True when a mesh is on screen and the log line is waiting for the shot.
	bool PoseOne(UWorld* AuditWorld, AMJPlayerController* AuditPlayer)
	{
		while (AuditIndex < AuditList.Num())
		{
			const FAuditMesh& Item = AuditList[AuditIndex];
			UStaticMesh* LoadedMesh = LoadObject<UStaticMesh>(nullptr, *Item.ObjectPath, nullptr, LOAD_NoWarn);
			FAuditReport Report = Describe(LoadedMesh, Item.ObjectPath);
			if (!LoadedMesh || !PlaceMesh(AuditWorld, AuditPlayer, LoadedMesh))
			{
				if (LoadedMesh)
				{
					Report.Line += TEXT(" | uncaptured");
				}
				UE_LOG(LogMJ, Log, TEXT("%s"), *Report.Line);
				if (Report.bNoTexture)
				{
					++AuditBare;
				}
				++AuditIndex;
				continue;
			}
			AuditLine = MoveTemp(Report.Line);
			bAuditMeshBare = Report.bNoTexture;
			AuditClock = 0.0f;
			return true;
		}
		return false;
	}

	void BeginFlush()
	{
		if (AuditPhase == EAuditPhase::Flush || AuditPhase == EAuditPhase::Stopped)
		{
			return;
		}
		UE_LOG(LogMJ, Log, TEXT("CityAudit: total %d meshes, %d without texture"), AuditList.Num(), AuditBare);
		AuditPhase = EAuditPhase::Flush;
		AuditClock = 0.0f;
	}

	void Prepare(AMJGameMode* Game, UWorld* AuditWorld)
	{
		if (AMJHUD* AuditHud = Game->Hud())
		{
			AuditHud->CloseAll();
			AuditHud->SetHudVisible(false);
			AuditHud->SetFade(0.0f);
		}
		EaseFog(AuditWorld);
		CollectMeshes();
		UE_LOG(LogMJ, Log, TEXT("CityAudit: start %d meshes"), AuditList.Num());
	}
}

void MJCityAudit::Tick(AMJGameMode* Game, float DeltaSeconds)
{
	if (!Game || AuditPhase == EAuditPhase::Stopped)
	{
		return;
	}
	UWorld* AuditWorld = Game->GetWorld();
	if (!AuditWorld)
	{
		return;
	}
	const EMJApp AppNow = Game->App();
	if (AppNow == EMJApp::Boot || AppNow == EMJApp::Intro)
	{
		return;
	}
	AMJPlayerController* AuditPlayer = Game->Player();
	if (!AuditPlayer)
	{
		return;
	}

	// A hitch on the frame that loads a mesh must not consume the whole settle, or the shot is taken before it has drawn.
	const float AuditStep = FMath::Clamp(DeltaSeconds, 0.0f, StepCapSeconds);

	if (AuditPhase == EAuditPhase::Prepare)
	{
		Prepare(Game, AuditWorld);
		AuditPhase = EAuditPhase::Pose;
		return;
	}

	if (AuditPhase == EAuditPhase::Pose)
	{
		if (!PoseOne(AuditWorld, AuditPlayer))
		{
			BeginFlush();
		}
		else
		{
			AuditPhase = EAuditPhase::Settle;
		}
		return;
	}

	if (AuditPhase == EAuditPhase::Settle)
	{
		if (AuditCamera.IsValid())
		{
			AuditPlayer->SetViewTarget(AuditCamera.Get());
		}
		AuditClock += AuditStep;
		if (AuditClock < SettleSeconds)
		{
			return;
		}
		if (AuditIndex >= 0 && AuditIndex < AuditList.Num())
		{
			Game->Capture(FString::Printf(TEXT("scene_r6_%s"), *AuditList[AuditIndex].Shot));
		}
		UE_LOG(LogMJ, Log, TEXT("%s"), *AuditLine);
		if (bAuditMeshBare)
		{
			++AuditBare;
		}
		AuditPhase = EAuditPhase::Advance;
		return;
	}

	if (AuditPhase == EAuditPhase::Advance)
	{
		++AuditIndex;
		AuditPhase = EAuditPhase::Pose;
		return;
	}

	if (AuditPhase == EAuditPhase::Flush)
	{
		AuditClock += AuditStep;
		if (AuditClock < FlushSeconds)
		{
			return;
		}
		RestoreFog();
		AuditPhase = EAuditPhase::Stopped;
		Game->EndAutoRun();
	}
}
