// OpenBFME. GPL-3.0.
//
// Enhanced only (docs/UBER.md, SPREAD): every unit of an order gets a place of its own. An intentional divergence from the destination adjustment RW 0x6FE456:
// it tries MaxCellsAdjustDestination (400) cells, which hold about three warships of 20 x 6 cells, and the rest of the group then stops on the clicked point.

#include "GameLogic/AI/AIPathfind.h"

#include "GameLogic/SimMath.h"

#include <algorithm>

namespace
{
const int kSpreadCells = 10000; // 50 cells each way
} // namespace

int Pathfinder::adjustDestinationCells(const PathfindObject &obj, const ICoord2D &cell, PathfindLayerEnum layer, int radius, bool center)
{
	const int retail = m_config.adjustDestinationLimit;
	// only where other units are in the way: a place the terrain refuses keeps retail's search, so an order onto land does not send a ship far along the shore
	if (!m_uberLimits || !checkDestination(&obj, cell.x, cell.y, layer, radius, center, nullptr, true))
	{
		return retail;
	}
	return std::max(retail, kSpreadCells);
}

bool Pathfinder::adjustDestinationFacing(PathfindObject &obj, const PathfindLocomotorInfo &loco, Coord3D *dest, const Coord3D *groupDest, float heading)
{
	const float turned = SimMath::mulf32((float)headingCode(heading), 0.5235988f); // the angle the reservation will have (RW 0x8E1AEC)
	m_spreadHeading = &turned;
	const bool found = adjustDestination(obj, loco, dest, groupDest);
	m_spreadHeading = nullptr;
	return found;
}
