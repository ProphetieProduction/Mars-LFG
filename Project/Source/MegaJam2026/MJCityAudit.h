// -MJCityAudit: prove, mesh by mesh, whether the city static meshes carry a texture.
// Lists the paths in CityMeshes.json and the known /Game/Art/City folders (Shared excluded),
// logs each material slot, shoots one frame, then quits. Changes nothing on the assets.
#pragma once

#include "CoreMinimal.h"

class AMJGameMode;

namespace MJCityAudit
{
	/** Called from AMJGameMode::Tick only while -MJCityAudit is on the command line. */
	void Tick(AMJGameMode* Game, float DeltaSeconds);
}
