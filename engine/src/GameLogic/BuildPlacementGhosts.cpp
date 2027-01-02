// OpenBFME. GPL-3.0.
//
// The placement test against the buildings the local player remembers in the fog (S-561). TARGET FACTS in BuildPlacement.h; the walk is BFME2 1.06's
// GhostObject.cpp in the decomp (0x70596C, RW 0x707141): every ghost object of the manager's list, its geometry first in RW 0xAD2CE0, the build's second.

#include "GameLogic/BuildPlacement.h"

#include "Common/Player.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/NotifyCrushModules.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/ObjectGeometry.h"
#include "GameLogic/System/ShroudManager.h"

bool BuildPlacement::ghostInTheWay(GameLogic &logic, const Coord3D &pos, const ThingTemplate &build, float angle, const Object &builder)
{
	const ShroudManager *shroud = logic.shroud();
	const Player *player = builder.getControllingPlayer();
	if (!shroud || !player || player->getPlayerIndex() != shroud->localPlayer()) // RW 0x6A3A18 / 0x83E842: the ghost manager's local player (+ 4)
	{
		return false;
	}
	const std::vector<ObjectGeometry::Shape> &shapes = ObjectGeometry::cachedShapesOf(*build.getFinalOverride()); // template + 0xA0
	for (const auto &ghost : shroud->ghostPlaces())
	{
		if (NotifyCrushModules::geometriesOverlap(ghost.second.shapes, ghost.second.position, ghost.second.angle, shapes, pos, angle))
		{
			return true;
		}
	}
	return false;
}
