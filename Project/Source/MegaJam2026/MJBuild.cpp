// Palier-1 city (brief 3.35, P6): the Transport half of MJBuild.h. Only what the game calls today has a body here.
#include "MJBuild.h"
#include "MJGameMode.h"
#include "MJWorld.h"

bool MJBuild::TransportPriority(EMJPriority& Out)
{
	Out = EMJPriority::Transport;
	return true;
}

bool MJBuild::DescribeHaul(const AMJGameMode& Game, const AMJRobot& Robot, FMJHaul& Out)
{
	return Game.HaulFor(Robot, Out);
}
