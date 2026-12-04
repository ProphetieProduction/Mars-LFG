// Our films (the studio ident, the recruiting ad, the credits film), played with the Media Framework from
// Content/Movies (staged as loose files). One film screen at a time, on top of the screen stack (AMJHUD::OpenMovie).
#pragma once

#include "CoreMinimal.h"
#include "InputCoreTypes.h"

struct FMJPainter;

namespace MJMovie
{
	/** Boot: full screen, no controls (the ident and the ad at launch). Player: our video player. */
	enum class EUse : uint8 { Boot, Player };
	/** One film screen; one writer (this file), a log line at each change. */
	enum class EState : uint8 { Closed, Opening, Playing, Paused };

	/** The full path of a film of Content/Movies, the one the packaged game reads too. */
	FString File(const FString& Name);

	/** Plays the films in order. Boot skips with Esc, Space, Enter, A, B or a click when bSkippable (a small "Esc to skip" shows then). OnDone(true) when every film
	 *  ran to its end (or could not open), OnDone(false) when the player closed it. */
	void Open(UWorld* World, const TArray<FString>& Names, EUse Use, bool bSkippable, TFunction<void(bool)> OnDone);
	/** Closes the screen now. bNotify false when the world goes away (no callback then). */
	void Close(bool bNotify);
	bool IsOpen();
	EState State();
	EUse Use();
	/** Which film of the list is on, from 0. */
	int32 Index();

	void Tick(float RealSeconds);
	void Paint(const FMJPainter& P);
	/** Every key goes to the film while it is open (repeats too: a held arrow moves the magnifier). */
	void Key(const FKey& Key, bool bRepeat);
	/** Pointer in 1080p units. */
	void Pointer(FVector2D Point);
	void Click(FVector2D Point, const FKey& Button);
	/** The mouse wheel: sets the magnifier's power, x1.5 to x4. */
	void Wheel(float Delta);

	/** The player: speed (0.5, 1, 2), magnifier. Test hook for the captures: set speed, magnifier, its place, pause. */
	void SetForTest(float Rate, bool bLens, FVector2D LensAt, bool bPaused);
	float Rate();
	bool LensOn();
}
