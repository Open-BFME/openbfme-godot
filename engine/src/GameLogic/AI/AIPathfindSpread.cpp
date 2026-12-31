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

int Pathfinder::adjustDestinationCells(const PathfindObject &obj, const PathfindLocomotorInfo &loco, const Coord3D &dest, const ICoord2D &cell, PathfindLayerEnum layer,
	int radius, bool center)
{
	const int retail = m_config.adjustDestinationLimit;
	// Enhanced-only: the search of a move order to one point (AIGroup::moveToPlacesOfTheirOwn) and of a unit that stopped on another's place
	// (AIMover::placeIsTaken) alone. A formation's or waypoint move has a place for each unit already, and a unit that corrects its own place in the original's
	// way (AIMove, the melee back-off, a rally point) is no order: they keep retail's
	if (!m_uberLimits || !m_spreadOrder)
	{
		return retail;
	}
	// only where other units are in the way: a place the terrain refuses keeps retail's search, so an order onto land does not send a ship far along the shore.
	// The footprint probe knows no surfaces, so the unit's own locomotor is asked too: may it stand there, and is there a way (not for an aircraft: checkForAdjust)
	if (!checkDestinationFootprint(&obj, cell.x, cell.y, layer, radius, center, nullptr, DestinationCheck::OrderTerrain) ||
		(!obj.isKindOf(PK_AIRCRAFT) && !quickDoesPathExist(obj, &obj.getPosition(), &dest, &loco)))
	{
		return retail;
	}
	return std::max(retail, kSpreadCells);
}

float Pathfinder::spreadHeading(const PathfindObject &obj, const ICoord2D &cell)
{
	// the cell the unit stands on is reserved as it stands, whatever heading is asked for (updateGoalAngle, RW 0x8E24D3's same-cell rule)
	const UnitRecord *u = findUnit(obj.getID());
	if (u && u->pos.occupied && u->pos.cell.x == cell.x && u->pos.cell.y == cell.y)
	{
		return SimMath::mulf32((float)headingCode(obj.getOrientation()), 0.5235988f);
	}
	return *m_spreadHeading;
}

bool Pathfinder::adjustDestinationForOrder(PathfindObject &obj, const PathfindLocomotorInfo &loco, Coord3D *dest, const Coord3D *groupDest, const float *heading)
{
	if (!m_uberLimits)
	{
		return adjustDestination(obj, loco, dest, groupDest);
	}
	const float turned = heading ? SimMath::mulf32((float)headingCode(*heading), 0.5235988f) : 0.0f; // the angle the reservation will have (RW 0x8E1AEC)
	m_spreadOrder = true;
	m_spreadHeading = heading ? &turned : nullptr;
	const bool found = adjustDestination(obj, loco, dest, groupDest);
	m_spreadOrder = false;
	m_spreadHeading = nullptr;
	return found;
}
