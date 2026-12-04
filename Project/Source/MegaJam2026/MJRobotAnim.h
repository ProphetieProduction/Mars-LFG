// Single-node clips and the face screen for the worker robots. No anim blueprint.
#pragma once

#include "CoreMinimal.h"

class USkeletalMeshComponent;
enum class EMJRobotState : uint8;

namespace MJRobotAnim
{
	/** Speed is how far the actor actually moved this frame, in cm/s. */
	void Update(USkeletalMeshComponent* Body, int32 Index, EMJRobotState State, float DeltaSeconds, float Speed, float Battery, bool bCarry, bool bFlat, bool bLying);
}
