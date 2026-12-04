// The Comp's "Suit" page: the player's real suit as a live 3D doll. See MJSuitDoll.h.
#include "MJSuitDoll.h"
#include "MJCore.h"
#include "Engine/World.h"
#include "Engine/Scene.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "GameFramework/Actor.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimClassInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/GCObject.h"
#include "UObject/UnrealType.h"
#include "Styling/SlateBrush.h"

namespace
{
	// Content used (loaded by path, nothing imported): the player's own suit and its animation blueprint, and the engine's cylinder.
	const TCHAR* SuitMeshPath = TEXT("/Game/Characters/Suit/SKM_Suit.SKM_Suit");
	const TCHAR* SuitAnimPath = TEXT("/Game/Characters/Suit/Anims/ABP_Unarmed_Suit.ABP_Unarmed_Suit_C");
	const TCHAR* CylinderPath = TEXT("/Engine/BasicShapes/Cylinder.Cylinder");
	const TCHAR* PackMaterialPath = TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial");

	/** If the suit mesh ever gets a socket with this name, the placeholder tank goes on it; the architect's rack and bottles replace the placeholder. */
	const FName PackSocket(TEXT("back_tank"));
	const TCHAR* PackPlaceholderName = TEXT("SuitPackPlaceholder");

	constexpr int32 TargetW = 576;
	constexpr int32 TargetH = 720;               // 4 : 5, the page draws it with this ratio
	constexpr float ViewFovV = 24.0f;            // vertical field of view of the studio camera, degrees
	constexpr float DollFrameMargin = 1.10f;     // the suit fills 1 / margin of the picture's height
	constexpr float SpinSpeed = 14.0f;           // degrees per second, the slow turn
	constexpr float CaptureEvery = 1.0f / 30.0f; // the page is redrawn 30 times a second
	constexpr float ExposureEv100 = 8.0f;        // fixed exposure of the studio (the lights below are sized for it)
	const FVector StudioOrigin(0.0, 0.0, -250000.0); // far below the level: no world geometry, no weather

	// Pack placeholder, in fractions of the suit's height: thin, on the back, between the shoulder blades and the waist.
	constexpr float PackBack = 0.115f;
	constexpr float PackCentreZ = 0.66f;
	constexpr float PackLength = 0.26f;
	constexpr float PackWidth = 0.05f;

	struct FState : public FGCObject
	{
		TObjectPtr<AActor> Studio;
		TObjectPtr<USkeletalMeshComponent> Body;
		TObjectPtr<UStaticMeshComponent> Pack;
		TObjectPtr<USceneCaptureComponent2D> Camera;
		TObjectPtr<UTextureRenderTarget2D> Target;
		FSlateBrush Brush;
		float Height = 180.0f;
		float FeetZ = 0.0f;
		float Yaw = 20.0f;
		float Since = 0.0f;
		int32 Frames = 0;
		bool bFailed = false;

		virtual void AddReferencedObjects(FReferenceCollector& Collector) override
		{
			Collector.AddReferencedObject(Studio);
			Collector.AddReferencedObject(Body);
			Collector.AddReferencedObject(Pack);
			Collector.AddReferencedObject(Camera);
			Collector.AddReferencedObject(Target);
		}
		virtual FString GetReferencerName() const override { return TEXT("MJSuitDoll"); }
		bool Live() const { return IsValid(Studio) && IsValid(Body) && IsValid(Camera) && IsValid(Target); }
		bool Ready() const { return Live() && Frames >= 3; } // the first frames show the rest pose before the animation has run
	};

	FState& S()
	{
		static FState State;
		return State;
	}

	/** The suit's animation blueprint ends in the mannequin's foot IK (Control Rig), which the suit has no bones for; same switch-off as AMJCharacter. */
	void NoFootIK(USkeletalMeshComponent* Body)
	{
		UAnimInstance* Anim = Body ? Body->GetAnimInstance() : nullptr;
		const IAnimClassInterface* Class = Anim ? IAnimClassInterface::GetFromClass(Anim->GetClass()) : nullptr;
		if (!Class)
		{
			return;
		}
		for (const FStructProperty* Node : Class->GetAnimNodeProperties())
		{
			if (!Node || !Node->Struct || Node->Struct->GetFName() != TEXT("AnimNode_ControlRig"))
			{
				continue;
			}
			void* Data = Node->ContainerPtrToValuePtr<void>(Anim);
			if (const FFloatProperty* Alpha = FindFProperty<FFloatProperty>(Node->Struct, TEXT("Alpha"))) { Alpha->SetPropertyValue_InContainer(Data, 0.0f); }
			if (const FBoolProperty* Enabled = FindFProperty<FBoolProperty>(Node->Struct, TEXT("bAlphaBoolEnabled"))) { Enabled->SetPropertyValue_InContainer(Data, false); }
		}
	}

	void FlagOff(FEngineShowFlags& Flags, const TCHAR* Name)
	{
		const int32 Index = FEngineShowFlags::FindIndexByName(Name);
		if (Index != INDEX_NONE)
		{
			Flags.SetSingleFlag(Index, false);
		}
	}

	void AddLight(AActor* Studio, USceneComponent* Root, const TCHAR* Name, const FVector& At, float Candela, const FLinearColor& Colour)
	{
		UPointLightComponent* Light = NewObject<UPointLightComponent>(Studio, Name);
		Light->SetupAttachment(Root);
		Light->SetRelativeLocation(At);
		Light->SetIntensityUnits(ELightUnits::Candelas);
		Light->SetIntensity(Candela);
		Light->SetLightColor(Colour);
		Light->SetAttenuationRadius(1500.0f);
		Light->SetCastShadows(false);
		Light->LightingChannels.bChannel0 = false; // the world's own lights never reach the doll, nor these the world
		Light->LightingChannels.bChannel1 = false;
		Light->LightingChannels.bChannel2 = true;
		Light->RegisterComponent();
	}

	void Teardown()
	{
		FState& St = S();
		if (IsValid(St.Studio) && !St.Studio->IsActorBeingDestroyed())
		{
			St.Studio->Destroy();
		}
		St.Studio = nullptr;
		St.Body = nullptr;
		St.Pack = nullptr;
		St.Camera = nullptr;
		St.Frames = 0;
		St.Since = 0.0f;
	}

	bool BuildStudio(UWorld* World)
	{
		FState& St = S();
		USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, SuitMeshPath);
		if (!Mesh)
		{
			UE_LOG(LogMJ, Warning, TEXT("Suit doll: %s not found"), SuitMeshPath);
			return false;
		}
		const FBoxSphereBounds Bounds = Mesh->GetBounds();
		St.Height = FMath::Max(50.0f, (float)Bounds.BoxExtent.Z * 2.0f);
		St.FeetZ = (float)(Bounds.Origin.Z - Bounds.BoxExtent.Z);
		const float H = St.Height;
		const float MidZ = St.FeetZ + H * 0.5f;

		if (!St.Target)
		{
			St.Target = NewObject<UTextureRenderTarget2D>(GetTransientPackage(), TEXT("RT_SuitDoll"));
			St.Target->RenderTargetFormat = RTF_RGBA8;
			St.Target->ClearColor = FLinearColor(0.011f, 0.01f, 0.01f, 1.0f); // the page's own near-black
			St.Target->bAutoGenerateMips = false;
			St.Target->InitAutoFormat(TargetW, TargetH);
			St.Target->UpdateResourceImmediate(true);
			St.Brush = FSlateBrush();
			St.Brush.SetResourceObject(St.Target);
			St.Brush.ImageSize = FVector2D(TargetW, TargetH); // same assignment as MJStyle::Image
			St.Brush.DrawAs = ESlateBrushDrawType::Image;
		}

		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Params.ObjectFlags |= RF_Transient;
		AActor* Studio = World->SpawnActor<AActor>(StudioOrigin, FRotator::ZeroRotator, Params);
		if (!Studio)
		{
			return false;
		}
		St.Studio = Studio;
		USceneComponent* Root = NewObject<USceneComponent>(Studio, TEXT("StudioRoot"));
		Studio->SetRootComponent(Root);
		Root->RegisterComponent();

		// The suit, at rest: the animation blueprint of the player's own body, with no pawn behind it, stands in its idle.
		USkeletalMeshComponent* Body = NewObject<USkeletalMeshComponent>(Studio, TEXT("SuitDoll"));
		Body->SetSkeletalMesh(Mesh);
		if (UClass* AnimClass = LoadClass<UAnimInstance>(nullptr, SuitAnimPath))
		{
			Body->SetAnimationMode(EAnimationMode::AnimationBlueprint);
			Body->SetAnimInstanceClass(AnimClass);
		}
		Body->SetupAttachment(Root);
		Body->SetRelativeRotation(FRotator(0.0f, -90.0f + St.Yaw, 0.0f)); // the mesh faces its +Y: at -90 it looks along +X, at the camera
		Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Body->SetCastShadow(false);
		Body->SetLightingChannels(false, false, true);
		Body->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
		Body->PrimaryComponentTick.bTickEvenWhenPaused = true; // the Comp may be opened with the world paused
		Body->RegisterComponent();
		NoFootIK(Body);
		St.Body = Body;

		// Placeholder air tank: a thin cylinder on the back, named to be replaced (the architect's rack and bottles).
		UStaticMeshComponent* Pack = NewObject<UStaticMeshComponent>(Studio, PackPlaceholderName);
		if (UStaticMesh* Cylinder = LoadObject<UStaticMesh>(nullptr, CylinderPath))
		{
			Pack->SetStaticMesh(Cylinder);
		}
		if (UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, PackMaterialPath))
		{
			if (UMaterialInstanceDynamic* Paint = UMaterialInstanceDynamic::Create(Base, Pack))
			{
				Paint->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.55f, 0.57f, 0.6f)); // the shape material's colour input, if it has one
				Pack->SetMaterial(0, Paint);
			}
		}
		Pack->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Pack->SetCastShadow(false);
		Pack->SetLightingChannels(false, false, true);
		const float Cm = 100.0f; // the engine's cylinder is 100 cm tall and 100 cm across
		Pack->SetRelativeScale3D(FVector(PackWidth * H / Cm, PackWidth * H / Cm, PackLength * H / Cm));
		Pack->SetupAttachment(Body);
		Pack->RegisterComponent();
		if (Body->DoesSocketExist(PackSocket))
		{
			Pack->AttachToComponent(Body, FAttachmentTransformRules::SnapToTargetNotIncludingScale, PackSocket);
		}
		else
		{
			Pack->AttachToComponent(Body, FAttachmentTransformRules::KeepRelativeTransform);
			Pack->SetRelativeLocation(FVector(0.0f, -PackBack * H, St.FeetZ + PackCentreZ * H));
		}
		St.Pack = Pack;

		// Studio lights: key (warm, front left), fill (cool, front right, low), two rims from behind for the edges.
		AddLight(Studio, Root, TEXT("KeyLight"), FVector(260.0f, 170.0f, MidZ + 0.3f * H), 7000.0f, FLinearColor(1.0f, 0.95f, 0.88f));
		AddLight(Studio, Root, TEXT("FillLight"), FVector(240.0f, -200.0f, MidZ - 0.1f * H), 2500.0f, FLinearColor(0.78f, 0.88f, 1.0f));
		AddLight(Studio, Root, TEXT("RimLightA"), FVector(-230.0f, -120.0f, MidZ + 0.35f * H), 6000.0f, FLinearColor(1.0f, 0.82f, 0.62f));
		AddLight(Studio, Root, TEXT("RimLightB"), FVector(-200.0f, 180.0f, MidZ + 0.2f * H), 3000.0f, FLinearColor(0.7f, 0.82f, 1.0f));

		// The camera: in front, looking back at the doll, framed on the suit's height.
		const float TanV = FMath::Tan(FMath::DegreesToRadians(ViewFovV * 0.5f));
		const float Aspect = (float)TargetW / (float)TargetH;
		const float Distance = (H * DollFrameMargin * 0.5f) / TanV;
		USceneCaptureComponent2D* Camera = NewObject<USceneCaptureComponent2D>(Studio, TEXT("DollCamera"));
		Camera->SetupAttachment(Root);
		Camera->SetRelativeLocationAndRotation(FVector(Distance, 0.0f, MidZ), FRotator(0.0f, 180.0f, 0.0f));
		Camera->ProjectionType = ECameraProjectionMode::Perspective;
		Camera->FOVAngle = FMath::RadiansToDegrees(2.0f * FMath::Atan(TanV * Aspect)); // horizontal: the capture keeps its X field of view
		Camera->TextureTarget = St.Target;
		Camera->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;
		Camera->bCaptureEveryFrame = false; // captured by hand, only while the page is open
		Camera->bCaptureOnMovement = false;
		Camera->bAlwaysPersistRenderingState = true;
		Camera->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
		Camera->ShowOnlyActors.Add(Studio);
		FEngineShowFlags& Flags = Camera->ShowFlags;
		const TCHAR* Off[] = { TEXT("Atmosphere"), TEXT("Fog"), TEXT("VolumetricFog"), TEXT("Cloud"), TEXT("GlobalIllumination"), TEXT("ScreenSpaceReflections"),
			TEXT("LumenReflections"), TEXT("LumenGlobalIllumination"), TEXT("SkyLighting"), TEXT("Bloom"), TEXT("MotionBlur"), TEXT("LensFlares"), TEXT("Vignette"), TEXT("AmbientOcclusion") };
		for (const TCHAR* Name : Off)
		{
			FlagOff(Flags, Name);
		}
		// A fixed exposure: the world's post-process volumes and eye adaptation must not brighten or dim the doll.
		FPostProcessSettings& Post = Camera->PostProcessSettings;
		Post.bOverride_AutoExposureMethod = true;
		Post.AutoExposureMethod = EAutoExposureMethod::AEM_Basic;
		Post.bOverride_AutoExposureMinBrightness = true;
		Post.AutoExposureMinBrightness = ExposureEv100;
		Post.bOverride_AutoExposureMaxBrightness = true;
		Post.AutoExposureMaxBrightness = ExposureEv100;
		Post.bOverride_AutoExposureBias = true;
		Post.AutoExposureBias = 0.0f;
		Post.bOverride_BloomIntensity = true;
		Post.BloomIntensity = 0.0f;
		Post.bOverride_VignetteIntensity = true;
		Post.VignetteIntensity = 0.0f;
		Camera->PostProcessBlendWeight = 1.0f;
		Camera->RegisterComponent();
		St.Camera = Camera;

		St.Frames = 0;
		St.Since = CaptureEvery;
		UE_LOG(LogMJ, Log, TEXT("Suit doll: built (height %.0f cm, camera at %.0f cm)"), H, Distance);
		return true;
	}

	/** Where the doll's front looks, in the world: the suit mesh faces its own +Y. */
	FVector Front(const USkeletalMeshComponent* Body) { return Body->GetRightVector(); }
}

void MJDoll::Tick(UWorld* World, bool bPageOpen, float RealDelta, bool bDragging, bool bAutoSpin)
{
	FState& St = S();
	if (!bPageOpen || !World)
	{
		if (IsValid(St.Studio)) { Teardown(); }
		St.bFailed = false;
		return;
	}
	if (!St.Live() || St.Studio->GetWorld() != World)
	{
		if (IsValid(St.Studio)) { Teardown(); }
		if (St.bFailed || !BuildStudio(World))
		{
			St.bFailed = true;
			return;
		}
	}
	if (bAutoSpin && !bDragging)
	{
		St.Yaw = FMath::Fmod(St.Yaw + SpinSpeed * RealDelta, 360.0f);
	}
	St.Body->SetRelativeRotation(FRotator(0.0f, -90.0f + St.Yaw, 0.0f));
	St.Since += RealDelta;
	if (St.Since >= CaptureEvery)
	{
		St.Since = 0.0f;
		St.Camera->CaptureScene();
		++St.Frames;
	}
}

void MJDoll::Shutdown()
{
	FState& St = S();
	Teardown();
	St.Target = nullptr;
	St.Brush = FSlateBrush();
	St.bFailed = false;
}

const FSlateBrush* MJDoll::Brush()
{
	return S().Ready() ? &S().Brush : nullptr;
}

float MJDoll::Aspect()
{
	return (float)TargetW / (float)TargetH;
}

void MJDoll::Spin(float Degrees)
{
	FState& St = S();
	St.Yaw = FMath::Fmod(St.Yaw + Degrees, 360.0f);
}

bool MJDoll::Anchor(EGear Gear, FVector2D& OutUV, bool& bFacing)
{
	FState& St = S();
	if (!St.Ready())
	{
		return false;
	}
	const float H = St.Height;
	const FVector Up = FVector::UpVector;
	const FVector Forward = Front(St.Body);
	const FTransform Local = St.Body->GetComponentTransform();
	const FName HeadBone(TEXT("head"));
	const FVector Head = St.Body->GetBoneIndex(HeadBone) != INDEX_NONE ? St.Body->GetBoneLocation(HeadBone, EBoneSpaces::WorldSpace) : Local.TransformPosition(FVector(0.0f, 0.0f, St.FeetZ + 0.93f * H));
	FVector Point = Head;
	FVector Normal = Forward;
	switch (Gear)
	{
	case Lamp:       Point = Head + Up * (0.075f * H) + Forward * (0.04f * H); break;
	case Visor:      Point = Head + Up * (0.04f * H) + Forward * (0.055f * H); break;
	case ChestLight: Point = Local.TransformPosition(FVector(0.0f, 0.0f, St.FeetZ + 0.70f * H)) + Forward * (0.07f * H); break;
	case Tank:
		Point = IsValid(St.Pack) ? St.Pack->GetComponentLocation() : Local.TransformPosition(FVector(0.0f, -PackBack * H, St.FeetZ + PackCentreZ * H));
		Normal = -Forward;
		break;
	default: return false;
	}
	const FTransform View = St.Camera->GetComponentTransform();
	const FVector Rel = View.InverseTransformPosition(Point); // X ahead of the camera, Y right, Z up
	if (Rel.X < 1.0)
	{
		return false;
	}
	const float TanHalf = FMath::Tan(FMath::DegreesToRadians(St.Camera->FOVAngle * 0.5f));
	const float Nx = (float)(Rel.Y / (Rel.X * TanHalf));
	const float Ny = (float)(Rel.Z / (Rel.X * TanHalf / Aspect()));
	OutUV = FVector2D(0.5f + 0.5f * Nx, 0.5f - 0.5f * Ny);
	bFacing = FVector::DotProduct(Normal, (View.GetLocation() - Point).GetSafeNormal()) > 0.05;
	return true;
}

FString MJDoll::KeyAction(EGear Gear, bool bPad)
{
	switch (Gear)
	{
	case Lamp: return bPad ? TEXT("Lamp") : TEXT("Comp"); // on foot the lamp is the Comp key held for 2 s; the gamepad has its own button
	case Tank: return TEXT("Use");
	default:   return FString();
	}
}
