#pragma once

#include "Tickable.h"

/** P9 site calendar. Reads Content/Data/Calendar.json and calls AMJGameMode::Event.
 *  Not a UCLASS: a closed-editor build picks up the new .cpp. Nothing here is saved except the
 *  facts the events set (bCrewGone, CutHour, OverstayRelances), which live on FMJFacts. */
class FMJCalendarTicker : public FTickableGameObject
{
public:
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickableInEditor() const override { return false; }
	virtual bool IsTickableWhenPaused() const override { return false; }
};
