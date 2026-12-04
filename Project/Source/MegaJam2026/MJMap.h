// Site map, opened with M while playing. Drawn in code on the HUD painter (the same path as the film screen).
// While a film is open, M stays the magnifier in MJMovie: this map must not take that key.
#pragma once

#include "CoreMinimal.h"

struct FMJPainter;
class UWorld;

namespace MJMap
{
	void Toggle();
	void Close();
	bool IsOpen();

	/** Full-screen blueprint of the site. No-op when the map is closed. Closes itself if play has stopped or a film is up. */
	void Paint(const FMJPainter& P, UWorld* World);
}
