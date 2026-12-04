// The Comp's "Suit" page: the player's real suit as a live 3D doll (brief 3.35, DOLL).
// A scene capture looks at a studio built far below the world (the suit mesh, a placeholder air tank on its back, three lights
// on their own lighting channel) and draws into a render target that Slate shows. The studio exists only while the page is open:
// closed, nothing is captured and nothing is spawned. Plain C++ (no UCLASS); the objects are held by an FGCObject.
#pragma once

#include "CoreMinimal.h"

class UWorld;
struct FSlateBrush;

namespace MJDoll
{
	/** The equipment rows of the page, in order. Only what exists in the game's code. */
	enum EGear : int32 { Lamp = 0, Tank = 1, Visor = 2, ChestLight = 3, GearCount = 4 };

	/** Called every frame from the HUD. bPageOpen: the Comp is open on the Suit device. Builds, captures or tears down. */
	void Tick(UWorld* World, bool bPageOpen, float RealDelta, bool bDragging, bool bAutoSpin);
	/** Frees everything (end of play). */
	void Shutdown();
	/** The picture of the doll, or null while it is not built. */
	const FSlateBrush* Brush();
	/** Width / height of the picture: the page draws it with this ratio. */
	float Aspect();
	/** Turns the doll by degrees (mouse drag). */
	void Spin(float Degrees);
	/** Where a piece sits on the picture, 0..1 from the top left. bFacing: it is on the side the camera sees. False if not built. */
	bool Anchor(EGear Gear, FVector2D& OutUV, bool& bFacing);
	/** The action whose key drives this row (empty: none, it is automatic). bPad: the gamepad is the device in use. */
	FString KeyAction(EGear Gear, bool bPad);
}
