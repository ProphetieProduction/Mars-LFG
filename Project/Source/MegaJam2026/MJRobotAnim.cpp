#include "MJRobotAnim.h"
#include "MJCore.h"
#include "MJWorld.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Materials/MaterialInterface.h"

namespace
{
	constexpr int32 FaceCount = 4;
	constexpr int32 ScreenSlot = 1;
	constexpr float BlinkHold = 0.12f;
	constexpr float LowBattery = 25.0f;
	constexpr float HappyBattery = 80.0f;
	constexpr float JogAt = 220.0f; // cm/s actually covered; cruise is a jog, a short step is a walk

	struct FMem
	{
		// The body this memory belongs to. A new level (new game, load, back to menu) spawns new robots in the same slots:
		// their memory starts over instead of inheriting the old robot's face and clip.
		TWeakObjectPtr<USkeletalMeshComponent> Body;
		UAnimationAsset* Playing = nullptr;
		bool bInit = false;
		bool bWasDown = false;
		bool bReboot = false;
		bool bBlink = false;
		bool bFace = false;
		float BlinkIn = 1.0f;
	};

	FMem Mem[8];

	// The library is a static that outlives every level, so its clips and faces are rooted. Unrooted, the garbage collector
	// freed them on a level change (or whenever no robot showed them, like the blink face) and the next robot crashed on them.
	template <typename T>
	T* Keep(T* Object)
	{
		if (Object) { Object->AddToRoot(); }
		return Object;
	}

	UAnimSequence* Clip(const TCHAR* Name)
	{
		const FString Path = FString::Printf(TEXT("/Game/Robot/Humanoid/Anims/%s.%s"), Name, Name);
		return Keep(LoadObject<UAnimSequence>(nullptr, *Path, nullptr, LOAD_NoWarn));
	}

	UMaterialInterface* Face(const TCHAR* Name)
	{
		const FString Path = FString::Printf(TEXT("/Game/Robot/Humanoid/Faces/%s.%s"), Name, Name);
		return Keep(LoadObject<UMaterialInterface>(nullptr, *Path, nullptr, LOAD_NoWarn));
	}

	struct FClips
	{
		UAnimSequence* Idle = nullptr;
		UAnimSequence* Walk = nullptr;
		UAnimSequence* Jog = nullptr;
		UAnimSequence* Carry = nullptr;
		UAnimSequence* Happy = nullptr;
		UAnimSequence* Sad = nullptr;
		UAnimSequence* Dying = nullptr;
		UAnimSequence* Reboot = nullptr;
		UMaterialInterface* Open[FaceCount] = {};
		UMaterialInterface* Shut[FaceCount] = {};
		bool bReady = false;
	};

	FClips& Library()
	{
		static FClips Lib;
		if (!Lib.bReady)
		{
			Lib.Idle = Clip(TEXT("AS_Idle"));
			Lib.Walk = Clip(TEXT("AS_Walk"));
			Lib.Jog = Clip(TEXT("AS_Jog"));
			Lib.Carry = Clip(TEXT("AS_CarryRun"));
			Lib.Happy = Clip(TEXT("AS_HappyIdle"));
			Lib.Sad = Clip(TEXT("AS_SadIdle"));
			Lib.Dying = Clip(TEXT("AS_Dying"));
			Lib.Reboot = Clip(TEXT("AS_Reboot"));
			static const TCHAR* Names[FaceCount] = {
				TEXT("MI_RobotFace_Archi"), TEXT("MI_RobotFace_Jarvis"), TEXT("MI_RobotFace_Potvino"), TEXT("MI_RobotFace_Sentinel")
			};
			for (int32 i = 0; i < FaceCount; ++i)
			{
				Lib.Open[i] = Face(Names[i]);
				Lib.Shut[i] = Face(*FString::Printf(TEXT("%s_Blink"), Names[i]));
			}
			Lib.bReady = true;
			UE_LOG(LogMJ, Log, TEXT("Robot anims: idle %d walk %d jog %d carry %d happy %d sad %d dying %d reboot %d"),
				Lib.Idle ? 1 : 0, Lib.Walk ? 1 : 0, Lib.Jog ? 1 : 0, Lib.Carry ? 1 : 0, Lib.Happy ? 1 : 0, Lib.Sad ? 1 : 0, Lib.Dying ? 1 : 0, Lib.Reboot ? 1 : 0);
		}
		return Lib;
	}

	void Play(USkeletalMeshComponent* Body, UAnimSequence* Seq, bool bLoop, bool bAtEnd, FMem& Remember)
	{
		if (!Body || !Seq || (Remember.Playing == Seq && !bAtEnd))
		{
			return;
		}
		Body->PlayAnimation(Seq, bLoop);
		Remember.Playing = Seq;
		if (UAnimSingleNodeInstance* Node = Body->GetSingleNodeInstance())
		{
			Node->SetRootMotionMode(ERootMotionMode::IgnoreRootMotion);
			if (bAtEnd)
			{
				Node->SetPosition(FMath::Max(0.0f, Node->GetLength() - 0.02f), false);
				Node->SetPlaying(false);
			}
		}
	}

	void StayPut(USkeletalMeshComponent* Body)
	{
		if (UAnimSingleNodeInstance* Node = Body->GetSingleNodeInstance())
		{
			if (Node->RootMotionMode != ERootMotionMode::IgnoreRootMotion)
			{
				Node->SetRootMotionMode(ERootMotionMode::IgnoreRootMotion);
			}
		}
		// AS_Dying is imported with root motion. Discarding it should hold the mesh; if a frame still slides the component, put it back.
		if (!Body->GetRelativeLocation().IsNearlyZero(0.5f))
		{
			Body->SetRelativeLocation(FVector::ZeroVector);
		}
	}
}

void MJRobotAnim::Update(USkeletalMeshComponent* Body, int32 Index, EMJRobotState State, float DeltaSeconds, float Speed, float Battery, bool bCarry, bool bFlat, bool bLying)
{
	if (!Body || !Body->GetSkeletalMeshAsset())
	{
		return;
	}
	FClips& Lib = Library();
	FMem& Remember = Mem[FMath::Clamp(Index, 0, UE_ARRAY_COUNT(Mem) - 1)];
	if (Remember.Body.Get() != Body)
	{
		Remember = FMem();
		Remember.Body = Body;
	}
	StayPut(Body);

	const int32 FaceIndex = FMath::Abs(Index) % FaceCount;
	if (!Remember.bFace && Body->GetNumMaterials() > ScreenSlot)
	{
		Remember.bFace = true;
		Remember.bBlink = false;
		Remember.BlinkIn = FMath::FRandRange(3.0f, 6.0f);
		if (Lib.Open[FaceIndex])
		{
			Body->SetMaterial(ScreenSlot, Lib.Open[FaceIndex]);
		}
		static const TCHAR* Who[FaceCount] = { TEXT("Archi"), TEXT("Jarvis"), TEXT("Potvino"), TEXT("Sentinel") };
		UE_LOG(LogMJ, Log, TEXT("Robot %c face %s (screen slot %d)"), TEXT('A') + FaceIndex, Who[FaceIndex], ScreenSlot);
	}
	if (Remember.bFace)
	{
		Remember.BlinkIn -= DeltaSeconds;
		if (Remember.BlinkIn <= 0.0f && Body->GetNumMaterials() > ScreenSlot)
		{
			Remember.bBlink = !Remember.bBlink;
			UMaterialInterface* Use = Remember.bBlink ? Lib.Shut[FaceIndex] : Lib.Open[FaceIndex];
			if (Use)
			{
				Body->SetMaterial(ScreenSlot, Use);
			}
			Remember.BlinkIn = Remember.bBlink ? BlinkHold : FMath::FRandRange(3.0f, 6.0f);
		}
	}

	const bool bDown = bLying || bFlat || State == EMJRobotState::Offline;
	if (!Remember.bInit)
	{
		Remember.bInit = true;
		Remember.bWasDown = bDown;
		if (bDown)
		{
			Play(Body, Lib.Dying, false, true, Remember); // already collapsed: last frame, no slide
			return;
		}
	}
	else if (bDown && !Remember.bWasDown)
	{
		Remember.bWasDown = true;
		Remember.bReboot = false;
		Remember.Playing = nullptr; // the fall plays from the start
		Play(Body, Lib.Dying, false, false, Remember);
		return;
	}
	else if (!bDown && Remember.bWasDown)
	{
		Remember.bWasDown = false;
		Remember.bReboot = true;
		Remember.Playing = nullptr;
	}

	if (bDown)
	{
		// The fall plays once. Do not restart it, or the body would pop upright every frame.
		if (Remember.Playing != Lib.Dying)
		{
			Play(Body, Lib.Dying, false, true, Remember);
		}
		return;
	}

	if (Remember.bReboot)
	{
		if (Remember.Playing == Lib.Reboot)
		{
			const UAnimSingleNodeInstance* Node = Body->GetSingleNodeInstance();
			if (!Node || !Node->IsPlaying())
			{
				Remember.bReboot = false;
				Remember.Playing = nullptr;
			}
		}
		if (Remember.bReboot)
		{
			Play(Body, Lib.Reboot, false, false, Remember);
			return;
		}
	}

	UAnimSequence* Want = Lib.Idle;
	if (Speed > 40.0f)
	{
		Want = bCarry ? Lib.Carry : (Speed >= JogAt ? Lib.Jog : Lib.Walk);
	}
	else if (Battery < LowBattery)
	{
		Want = Lib.Sad;
	}
	else if (State == EMJRobotState::Charging || Battery >= HappyBattery)
	{
		Want = Lib.Happy;
	}
	if (!Want)
	{
		Want = Lib.Idle;
	}
	Play(Body, Want, true, false, Remember);
}
