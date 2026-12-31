// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// The ground search: A* over the cell grid with the RotWK rules, the straight-line shortcut, path building and the line-passability
// query. Port of RW Pathfinder::internalFindPath 0x6FD06F, examineNeighboringCells 0x6F9850 (its straight-line callback 0x6F6D57),
// findPath 0x6FE7FE, buildActualPath 0x6F1A31, prependCells 0x6EF591, isLinePassable 0x6F2FC3 (callback 0x6EE234), with ZH
// AIPathfind.cpp as the structural donor. See docs/STOPS.md S-162 and S-163 for what is not ported.
//
// TARGET FACTS (RW game.dat, S-001 caveat). Differences from ZH, all read from the binary:
//   * the open list is a binary min-heap (PathfindOpenHeap); a cell that is open or closed is skipped, so a cell is never reopened
//     or improved (no decrease-key); a neighbour that fails validMovementPosition (and is not tunnelled) is marked closed at once;
//   * the heuristic is 10 * max + 4 * min (PathfindCell::costToGoal);
//   * the neighbour cost is  extras + costSoFar(n, parent) + occupantCost  with extras = +98 on a flat cliff cell, +10 on a pinched or
//     bit-23 cell more than 3 from the goal, +14 for a fixed ally (and blockedByAlly unless the unit can path through units), +1000 in
//     a block outside the hierarchical corridor (unless bit 21), +1000 for a foreign obstacle, +10 per terrain failure of
//     checkForMovement, +100 when tunnelling onto an invalid cell, halved when the cell has bit 21;
//   * after the pop of a cell: a goal that cannot be reached by the zones sets `approx`, and the search then prunes cells farther
//     from the goal than a slack, remembers the closest valid cell, and returns a path to it when the open list empties or
//     the examined cell count exceeds MaxCellsFindPathLimit (ZH returns null);
//   * the zone screening uses the terrain variant of the effective zone (buildings do not split it).
// INFERRED / not ported (S-162, S-163): the hierarchical block search that fills the passable-block flags (findPath marks every block
// passable), the portal / waypoint routing (RW 0x6F5547, 0x6F6286, the waypoint vector), the attack-path scorer, the partition grid
// word, LARGE_RECTANGLE_PATHFIND's offset goal and the patch mode.

#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/AI/AIPathfindLine.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/AI/AIPathfindStops.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace
{
// lane UBER-3P (Uber profile only): a cell search that cannot reach its goal ends once its answer held for this many cells (internalFindPath)
constexpr int kUberStallCells = 256;
} // namespace

namespace
{
inline int realToIntFloor(float f)
{
	return SimMath::floorToInt(f);
}

// ZH Line2D.cpp ClipLine2D (Cohen-Sutherland on integer cells)
enum { CLIP_LEFT = 0x01, CLIP_RIGHT = 0x02, CLIP_BOTTOM = 0x04, CLIP_TOP = 0x08 };
bool clipLine2D(const ICoord2D *p1, const ICoord2D *p2, ICoord2D *c1, ICoord2D *c2, const PathfindRegion &clipRegion)
{
	int x1, y1, x2, y2;
	const int clipLeft = clipRegion.lo.x;
	const int clipRight = clipRegion.hi.x;
	const int clipTop = clipRegion.lo.y;
	const int clipBottom = clipRegion.hi.y;
	int diff;
	x1 = p1->x;
	y1 = p1->y;
	x2 = p2->x;
	y2 = p2->y;
	int clipCode1 = 0;
	if (x1 < clipLeft) clipCode1 = CLIP_LEFT;
	else if (x1 > clipRight) clipCode1 = CLIP_RIGHT;
	if (y1 < clipTop) clipCode1 |= CLIP_TOP;
	else if (y1 > clipBottom) clipCode1 |= CLIP_BOTTOM;
	int clipCode2 = 0;
	if (x2 < clipLeft) clipCode2 = CLIP_LEFT;
	else if (x2 > clipRight) clipCode2 = CLIP_RIGHT;
	if (y2 < clipTop) clipCode2 |= CLIP_TOP;
	else if (y2 > clipBottom) clipCode2 |= CLIP_BOTTOM;
	if ((clipCode1 | clipCode2) == 0)
	{
		*c1 = *p1;
		*c2 = *p2;
		return true;
	}
	if (clipCode1 & clipCode2)
	{
		return false;
	}
	if (clipCode1)
	{
		if (clipCode1 & CLIP_TOP)
		{
			if ((diff = (y2 - y1)) == 0) return false;
			x1 += (x2 - x1) * (clipTop - y1) / diff;
			y1 = clipTop;
		}
		else if (clipCode1 & CLIP_BOTTOM)
		{
			if ((diff = (y2 - y1)) == 0) return false;
			x1 += (x2 - x1) * (clipBottom - y1) / diff;
			y1 = clipBottom;
		}
		if (x1 > clipRight)
		{
			if ((diff = (x2 - x1)) == 0) return false;
			y1 += (y2 - y1) * (clipRight - x1) / diff;
			x1 = clipRight;
		}
		else if (x1 < clipLeft)
		{
			if ((diff = (x2 - x1)) == 0) return false;
			y1 += (y2 - y1) * (clipLeft - x1) / diff;
			x1 = clipLeft;
		}
	}
	if (clipCode2)
	{
		if (clipCode2 & CLIP_TOP)
		{
			if ((diff = (y2 - y1)) == 0) return false;
			x2 += (x2 - x1) * (clipTop - y2) / diff;
			y2 = clipTop;
		}
		else if (clipCode2 & CLIP_BOTTOM)
		{
			if ((diff = (y2 - y1)) == 0) return false;
			x2 += (x2 - x1) * (clipBottom - y2) / diff;
			y2 = clipBottom;
		}
		if (x2 > clipRight)
		{
			if ((diff = (x2 - x1)) == 0) return false;
			y2 += (y2 - y1) * (clipRight - x2) / diff;
			x2 = clipRight;
		}
		else if (x2 < clipLeft)
		{
			if ((diff = (x2 - x1)) == 0) return false;
			y2 += (y2 - y1) * (clipLeft - x2) / diff;
			x2 = clipLeft;
		}
	}
	if (x1 < clipLeft || x1 > clipRight || y1 < clipTop || y1 > clipBottom || x2 < clipLeft || x2 > clipRight || y2 < clipTop || y2 > clipBottom)
	{
		return false;
	}
	c1->x = x1;
	c1->y = y1;
	c2->x = x2;
	c2->y = y2;
	return true;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------
// housekeeping
// ---------------------------------------------------------------------------------------------------------
void Pathfinder::markClosed(PathfindCell *cell)
{
	++m_uberSearchAllocs; // lane PERF-HD: every cell a search closes counts against the Uber queue's cap (cleanOpenAndClosedLists counts the same cells)
	m_closedList = cell->putOnClosedList(m_closedList);
}

void Pathfinder::cleanOpenAndClosedLists()
{
	int count = 0;
	// every cell still in the heap: clear the open flag and give the info back
	for (PathfindCell *c : m_open.items())
	{
		c->info()->m_open = 0;
	}
	for (PathfindCell *c : m_open.items())
	{
		++count;
		c->releaseInfo(m_pool);
	}
	m_open.clear();
	if (m_closedList)
	{
		count += PathfindCell::releaseClosedList(m_pool, m_closedList);
		m_closedList = nullptr;
	}
	m_cumulativeCellsAllocated += count;
}

void Pathfinder::clip(Coord3D *from, Coord3D *to)
{
	ICoord2D fromCell, toCell;
	ICoord2D clipFromCell, clipToCell;
	fromCell.x = realToIntFloor(SimMath::mulf32(from->x, 0.1f));
	fromCell.y = realToIntFloor(SimMath::mulf32(from->y, 0.1f));
	toCell.x = realToIntFloor(SimMath::mulf32(to->x, 0.1f));
	toCell.y = realToIntFloor(SimMath::mulf32(to->y, 0.1f));
	PathfindRegion ext;
	ext.lo = m_extent.lo;
	ext.hi = m_extent.hi;
	if (clipLine2D(&fromCell, &toCell, &clipFromCell, &clipToCell, ext))
	{
		if (fromCell.x != clipFromCell.x || fromCell.y != clipFromCell.y)
		{
			from->x = SimMath::addf32(SimMath::mulf32((float)clipFromCell.x, 10.0f), 0.05f);
			from->y = SimMath::addf32(SimMath::mulf32((float)clipFromCell.y, 10.0f), 0.05f);
		}
		if (toCell.x != clipToCell.x || toCell.y != clipToCell.y)
		{
			to->x = SimMath::addf32(SimMath::mulf32((float)clipToCell.x, 10.0f), 0.05f);
			to->y = SimMath::addf32(SimMath::mulf32((float)clipToCell.y, 10.0f), 0.05f);
		}
	}
}

bool Pathfinder::clientSafeQuickDoesPathExist(const PathfindLocomotorInfo &loco, const Coord3D *from, const Coord3D *to, const PathfindObject *obj)
{
	// ZH clientSafeQuickDoesPathExist on the ends' layers (review #63), with the RW zone model (the terrain variant when an end is a building). Lane WALL-2: with the unit
	// the movement is the unit's (RW 0x6F5D65 .. 0x6F5D91: its SlopeLimitIndex and CanPathThroughGates, RW 0x6EA04D), without one ZH's anonymous movement
	const PathfindMovement mv = makeMovement(obj, loco);
	// review (#63): the ends' layers, as the search takes them: the goal on a raised walkway is the walkway's cell, the start the unit's layer's
	PathfindCell *goalCell = getClippedCell(searchDestinationLayer(*to), to);
	// review of #63: the unit's layer only where the start is the unit's position; another start (a goal tested onward, an adjusted point) takes the layer
	// there, as the goal does
	const bool atUnit = obj && from->x == obj->getPosition().x && from->y == obj->getPosition().y;
	PathfindCell *parentCell = getClippedCell(atUnit ? obj->getLayer() : searchDestinationLayer(*from), from);
	if (parentCell == nullptr || goalCell == nullptr)
	{
		return false;
	}
	if (!validMovementPosition(mv, goalCell))
	{
		return false;
	}
	if (goalCell->getType() == PathfindCell::CELL_CLIFF)
	{
		return false; // no goals on cliffs
	}
	bool terrainVariant = false;
	zoneStorageType zone1 = m_zoneManager.getEffectiveZone(mv, false, parentCell->getZone());
	if (parentCell->getType() == PathfindCell::CELL_OBSTACLE)
	{
		terrainVariant = true;
		if (zone1 == PathfindZoneManager::UNINITIALIZED_ZONE)
		{
			return true; // a building just placed and the zones are not updated yet: a false positive is better than a false negative
		}
	}
	if (goalCell->getType() == PathfindCell::CELL_OBSTACLE)
	{
		terrainVariant = true;
	}
	const zoneStorageType z1 = m_zoneManager.getEffectiveZone(mv, terrainVariant, parentCell->getZone());
	const zoneStorageType z2 = m_zoneManager.getEffectiveZone(mv, terrainVariant, goalCell->getZone());
	if (z1 == z2)
	{
		return true;
	}
	return obj != nullptr && portalPathExists(obj, loco, z1, z2); // RW 0x6F5EDA .. 0x6F5EE7 (lane WALL-2)
}

bool Pathfinder::pathToObject(const PathfindObject &unit, const PathfindLocomotorInfo &loco, const Coord3D &from, const PathfindObject &target)
{
	// RW 0x6F5F65 (the shared path-to-object test lane GARRISON-2 ported for the horde garrison; RW 0x6F5F6F .. 0x6F5F9A): the movement set's ground / water /
	// cliff / air / deep-water bit, else "no path"; the caller's set, the unit's AI's otherwise. The unit must have an AI for the quick path test's own
	// locomotor answers (RW 0x6F5BB0 reads AI + 0x1CC when the caller passes none)
	if ((loco.validSurfaces & (LOCOMOTORSURFACE_GROUND | LOCOMOTORSURFACE_WATER | LOCOMOTORSURFACE_CLIFF | LOCOMOTORSURFACE_AIR | LOCOMOTORSURFACE_DEEP_WATER)) == 0 ||
		!unit.hasAI())
	{
		return false;
	}
	// RW 0x6F5FAA .. 0x6F5FED: the target's position, its layer (RW 0x680A75) and centred cell (RW 0x6EA076)
	Coord3D to = target.getPosition();
	const PathfindLayerEnum layer = searchDestinationLayer(to);
	ICoord2D centre;
	worldToCell(&to, true, &centre);
	const PathfindCell *goal = getCell(layer, centre.x, centre.y);
	if (!goal)
	{
		return false;
	}
	// RW 0x6F6009 / 0x6F600C: an OBSTACLE cell (the target's own footprint) walks from it at once. Any other cell retries at the position plus the first
	// shape's offset (RW 0x6F600E .. 0x6F6061: RW 0xAD1AE0(0), + 0x10 / 0x14 / 0x18); not an obstacle there either, the quick path test to that offset point
	// (RW 0x6F6070); an obstacle there, the walk from that cell
	if (goal->getType() != PathfindCell::CELL_OBSTACLE)
	{
		const PathfindShape first = target.getGeometry().shape(0);
		to.x = SimMath::addf32(to.x, first.offsetX);
		to.y = SimMath::addf32(to.y, first.offsetY);
		to.z = SimMath::addf32(to.z, first.offsetZ);
		worldToCell(&to, true, &centre);
		goal = getCell(layer, centre.x, centre.y);
		if (!goal)
		{
			return false;
		}
		if (goal->getType() != PathfindCell::CELL_OBSTACLE)
		{
			return quickDoesPathExist(unit, &from, &to, &loco); // RW 0x6F6070
		}
	}
	// RW 0x6F607A .. 0x6F6137: the footprint's own obstacle id, the from cell's effective zone (RW 0x938D89), d from the bounding circle radius
	const PathfindMovement mv = makeMovement(&unit, loco);
	const PathfindCell *fromCell = getClippedCell(searchDestinationLayer(from), &from);
	if (!fromCell)
	{
		return false;
	}
	// RW 0x938D89 is the odd (flag 1) table with the strict type rules: getEffectiveZone(mv, false, ..) (lane QPATH-1, S-162; as quickDoesPathExist)
	const zoneStorageType fromZone = m_zoneManager.getEffectiveZone(mv, false, fromCell->getZone());
	const PathfindObjectID obstacle = goal->getObstacleID();
	const int d = 2 - SimMath::truncToInt32(SimMath::mulf32(target.getGeometry().boundingCircleRadius(), -0.1f));
	const int dirs[4][2] = { { d, 0 }, { -d, 0 }, { 0, d }, { 0, -d } };
	for (const auto &dir : dirs) // RW 0x6F5EF3, four times (+x, -x, +y, -y)
	{
		// RW 0x6E94B2: Bresenham from the centre to the end cell, both included
		const int x0 = centre.x, y0 = centre.y, x1 = centre.x + dir[0], y1 = centre.y + dir[1];
		const int steps = std::max(std::abs(x1 - x0), std::abs(y1 - y0));
		for (int k = 0; k <= steps; ++k)
		{
			const int x = steps == 0 ? x0 : x0 + (x1 - x0) * k / steps;
			const int y = steps == 0 ? y0 : y0 + (y1 - y0) * k / steps;
			const PathfindCell *c = getCell(layer, x, y);
			if (!c)
			{
				break; // off the grid: this direction finds nothing
			}
			if (c->getObstacleID() != obstacle)
			{
				const zoneStorageType z = m_zoneManager.getEffectiveZone(mv, false, c->getZone()); // RW 0x6F5F2B (RW 0x938D89)
				if (z == fromZone || portalPathExists(&unit, loco, fromZone, z, false)) // RW 0x6F5547
				{
					return true;
				}
				break;
			}
		}
	}
	return false;
}

bool Pathfinder::quickDoesPathExist(const PathfindObject &obj, const Coord3D *from, const Coord3D *to, const PathfindLocomotorInfo *overrideSet)
{
	// lane QPATH-1. TARGET RW 0x6F5BB0 (BFME2 0x6F477E, Open-BFME-2 58a44077a5 GameLogic/Pathfinder/pathfinder.cpp:2951); RotWK only moves Object's AI
	// (+ 0x260, BFME2 + 0x258) and two template fields (+ 0x57C / + 0x644, BFME2 + 0x56C / + 0x634). The debug log lines are left out.
	if (obj.isStatusImmobile())
	{
		return false; // RW 0x6F5C30: status 49 (IMMOBILE), "Failure 1"
	}
	if (obj.refusesPortals())
	{
		return true; // RW 0x6F5C63: RW 0x68C053 (Object + 0x4AC) == 1, "Success 1" (S-4851: nothing sets that byte in the port)
	}
	PathfindLocomotorInfo set; // RW 0x6F5C90 .. 0x6F5CCE: the caller's set, else the AI's (AI + 0x1CC); neither -> "Failure 2"
	if (overrideSet)
	{
		set = *overrideSet;
	}
	else if (!obj.getAILocomotorInfo(set))
	{
		return false;
	}
	if ((set.validSurfaces & (LOCOMOTORSURFACE_GROUND | LOCOMOTORSURFACE_WATER | LOCOMOTORSURFACE_CLIFF | LOCOMOTORSURFACE_AIR | LOCOMOTORSURFACE_DEEP_WATER)) == 0)
	{
		return false; // RW 0x6F5CD4: set + 0x10 & 0x8F, "Failure 3"
	}
	// RW 0x6F5D06 / 0x6F5D16: both ends' layers from TerrainLogic::getLayerForDestination (RW 0x680A75, the port's getLayerAt), then their clamped cells
	// (RW 0x6EA076) on them: a raised walkway's own grid, the ground grid for the ground, wall tops and ramps (the port keeps those as layers of the ground
	// grid's cells: searchDestinationLayer)
	const PathfindLayerEnum destLayer = getLayerAt(to->x, to->y, to->z);
	PathfindCell *parentCell = getClippedCell(searchDestinationLayer(*from), from);
	PathfindCell *goalCell = getClippedCell(searchDestinationLayer(*to), to);
	if (parentCell == nullptr || goalCell == nullptr)
	{
		return false; // retail's clamped lookup always finds a cell; the port's raised layers can lack one there (no retail counterpart)
	}
	if (goalCell->getType() == PathfindCell::CELL_CLIFF)
	{
		return false; // RW 0x6F5D3A, "Failure 4"
	}
	// RW 0x6F5D62 .. 0x6F5D91: the movement (RW 0x6EA04D) of the set with !CanPathThroughGates (template + 0x644), SlopeLimitIndex - 1 (template + 0x57C) and the
	// human test (RW 0x68B68A)
	const PathfindMovement mv = makeMovement(&obj, set);
	// RW 0x6F5DAA / 0x6F5DCD: each end's effective zone (RW 0x938D89); an OBSTACLE cell at either end makes both ends terrain(effective(terrain(zone)))
	// (RW 0x6F5DEB .. 0x6F5E4D: RW 0x938939, 0x938D89, 0x938939).
	// RW 0x938D89 is RW 0x93894B with force = 1: the table of count 2e + 1, an odd one. The zone update fills the odd tables from every adjacent zone pair
	// (RW 0x93A530 -> 0x938E42(1, ..), the loop from count 1 in steps of 2) with the same type rules as the even, block-local ones; only the terrain table
	// (getTerrainZone) lets OBSTACLE meet CLEAR. That is the port's table without the terrain flag (every adjacency, strict types), so the effective zone here
	// is getEffectiveZone(mv, false, ..). INFERENCE (S-162): the port's "terrain variant" (getEffectiveZone(mv, true, ..)) is no retail table
	zoneStorageType zone1 = m_zoneManager.getEffectiveZone(mv, false, parentCell->getZone());
	zoneStorageType zone2 = m_zoneManager.getEffectiveZone(mv, false, goalCell->getZone());
	if (parentCell->getType() == PathfindCell::CELL_OBSTACLE || goalCell->getType() == PathfindCell::CELL_OBSTACLE)
	{
		auto remap = [&](zoneStorageType raw) {
			return m_zoneManager.getTerrainZone(m_zoneManager.getEffectiveZone(mv, false, m_zoneManager.getTerrainZone(raw)));
		};
		zone1 = remap(parentCell->getZone());
		zone2 = remap(goalCell->getZone());
	}
	if (!validMovementPosition(&obj, set, destLayer, to))
	{
		return false; // RW 0x6F5E68: IsValidMovementPositionForObject (RW 0x6EA4E7) with the set's surfaces, "Failure 5"
	}
	if (zone1 == zone2)
	{
		return true; // RW 0x6F5E93, "Success 2"
	}
	return portalPathExists(&obj, set, zone1, zone2, false); // RW 0x6F5EE7: the portal search RW 0x6F5547 (lane WALL-2), its portals filed in the same table
}

// ---------------------------------------------------------------------------------------------------------
// line passability (RW 0x6F2FC3 / callback 0x6EE234)
// ---------------------------------------------------------------------------------------------------------
namespace
{
struct LineInfo
{
	const PathfindObject *obj = nullptr;
	PathfindCheckMovement move;
	bool allowPinched = false; // RW info+8
	bool latch5D = false;      // RW info+0x5D: a cell with bit 21 was met on the line
	ICoord2D prev;
};
} // namespace

// RW 0x6F61BD, the line callback of CanApproachToTarget (record RW 0x6EAF14). The cell dword (+ 0xC): type = bits 0 .. 3, layer = bits 4 .. 9 (what RW 0x6ED023
// is given; IsPointOnWall tests it > 0x10), bit 17 = the gate area (getBit17). Returning true stops the line.
//   1. (bit 17 or layer > 1) and not + 0x1D and not + 0x1E and + 0x1F: stop (RW 0x6F61D3 .. 0x6F61F8)
//   2. type 4 (obstacle): go on, the record untouched (RW 0x6F61FF)
//   3. layer > 1 and not + 0x1D and + 0x1E: go on (RW 0x6F6204 .. 0x6F6215)
//   4. + 0x1E = 0; validMovementPosition (RW 0x6E8200) false: go on
//   5. the cell's point for the unit (RW 0x6ED023: centred when its footprint is odd, on the cell's layer); QuickDoesPathExist from the unit's position (RW 0x6F5BB0,
//      last argument 0) true: + 0x1C = 1, stop
//   6. + 0x1F = 1; + 0x20 set: stop; else stop when + 0x1D (a melee weapon ends the line at its first miss), go on otherwise (RW 0x6F626B .. 0x6F627C)
bool Pathfinder::canApproachToTarget(const PathfindObject &obj, const PathfindLocomotorInfo &loco, const Coord3D &target, float weaponRange, bool meleeWeapon,
	bool stopAtFirstMiss)
{
	const float range = 150.0f < weaponRange ? weaponRange : 150.0f; // RW 0x6FB773 .. 0x6FB7B1
	const PathfindMovement mv = makeMovement(&obj, loco);          // the record's + 0xC (RW 0x6EA04D)
	int radius = 0;
	bool center = false;
	getRadiusAndCenter(&obj, radius, center); // RW 0x6ECFC5: odd footprint (RW 0x6EAF79) -> centred
	const Coord3D from = obj.getPosition();
	bool found = false;                        // + 0x1C
	const bool melee = meleeWeapon;            // + 0x1D
	const bool callerStop = stopAtFirstMiss;   // + 0x20
	auto raised = [](const PathfindCell *c) { return (int)c->getLayer() > (int)LAYER_GROUND; };
	for (int i = -1; i < 2; ++i)
	{
		for (int j = -1; j < 2; ++j)
		{
			if (i == 0 && j == 0)
			{
				continue;
			}
			const Coord3D end{ SimMath::addf32(SimMath::mulf32(SimMath::sseFromInt32(i), range), target.x), SimMath::addf32(SimMath::mulf32(SimMath::sseFromInt32(j), range), target.y),
				target.z };
			bool noneYet = true; // + 0x1E (RW 0x6FB82F)
			bool missed = false; // + 0x1F (RW 0x6FB833)
			ICoord2D a, b;
			{
				Coord3D s0 = target, e0 = end;
				worldToCell(&s0, true, &a); // RW 0x6FAA07 / 0x6FAA19: centring 1
				worldToCell(&e0, true, &b);
			}
			// the layer of RW 0x680A75 (the target's; lane WALL-2: a raised walkway's cells when the target stands on one)
			walkLine(*this, getLayerAt(target.x, target.y, target.z), a, b, [&](PathfindCell *, PathfindCell *to, int x, int y) -> bool {
				if ((to->getBit17() || raised(to)) && !melee && !noneYet && missed)
				{
					return true; // 1.
				}
				if (to->getType() == PathfindCell::CELL_OBSTACLE)
				{
					return false; // 2.
				}
				if (raised(to) && !melee && noneYet)
				{
					return false; // 3.
				}
				noneYet = false; // 4.
				if (!validMovementPosition(mv, to))
				{
					return false;
				}
				Coord3D point;
				adjustCoordToCell(x, y, center, point, to->getLayer() == LAYER_INVALID ? LAYER_GROUND : to->getLayer()); // 5.
				if (quickDoesPathExist(obj, &from, &point, &loco)) // RW 0x6F625C -> 0x6F5BB0 (lane QPATH-1)
				{
					found = true;
					return true;
				}
				missed = true; // 6.
				return callerStop || melee;
			});
			if (found)
			{
				return true; // RW 0x6FB84A
			}
		}
	}
	return false;
}

bool Pathfinder::linePassable(const PathfindObject *obj, unsigned acceptableSurfaces, PathfindLayerEnum layer, const Coord3D &startWorld, const Coord3D &endWorld,
	bool blocked, bool allowPinched, bool forOptimize)
{
	LineInfo li;
	li.obj = obj;
	li.allowPinched = allowPinched;
	// RW 0x6EE12D (the line info's constructor): a HORDE or SHIP tests radius 1, centred, like the A* expansion; other units the footprint of RW 0x6ED071
	if (obj && (obj->isKindOf(PK_HORDE) || obj->isKindOf(PK_SHIP)))
	{
		li.move.radius = 1;
		li.move.center = true;
	}
	else
	{
		getRadiusAndCenter(obj, li.move.radius, li.move.center);
	}
	li.move.transient = blocked;
	// RW mask: (HERO ? 0x0D : 0x1C), plus 2 unless the optimiser asks for a MACHINE
	li.move.flags = (obj && obj->isKindOf(PK_HERO)) ? 0x0Du : 0x1Cu;
	if (!(forOptimize && obj && obj->isKindOf(PK_MACHINE)))
	{
		li.move.flags |= 2;
	}
	li.move.ignoreId = (obj && obj->hasAI()) ? obj->getIgnoredObstacleID() : PATHFIND_INVALID_ID;
	li.move.mv = makeMovement(obj, PathfindLocomotorInfo{ acceptableSurfaces, false, false });
	li.move.mv.bC = obj ? obj->getCrusherLevel() > 0 : false;
	ICoord2D start, end;
	{
		Coord3D s = startWorld, e = endWorld;
		worldToCell(&s, &start);
		worldToCell(&e, &end);
	}
	// lane PATHPERF-2: the line memo (LineMemoScope) binds to the scope's first parameters; a call with others walks without it
	bool memo = false;
	if (forOptimize && m_lineMemoActive && m_searchShortcuts) // the scope is the optimiser's
	{
		if (!m_lineMemoBound)
		{
			m_lineMemoBound = true;
			m_lineMemoObj = obj;
			m_lineMemoSurfaces = acceptableSurfaces;
			m_lineMemoBlockedArg = blocked;
			m_lineMemoPinchedArg = allowPinched;
			m_lineMemoLayer = layer;
		}
		memo = m_lineMemoObj == obj && m_lineMemoSurfaces == acceptableSurfaces && m_lineMemoBlockedArg == blocked && m_lineMemoPinchedArg == allowPinched &&
			m_lineMemoLayer == layer;
	}
	// Enhanced only. Along a ground line every earlier footprint passed.
	// Rechecking its overlap cannot turn up a blocking occupant: the flags
	// and occupants stay fixed during Path::optimize. The same holds for terrain
	// with zero penalty. Thus entry direction adds no information
	// until the line changes layer (including a ramp). Keep the extra-pass
	// latch per ray and check it even on a hit.
	bool groundPrefix = memo && m_uberLimits && layer == LAYER_GROUND;
	// Most rays from one anchor advance over the same clear strip. A
	// successful run of adjacent, ordinary ground cells in a column needs
	// one range check instead of a hash probe per step. Never cross a gap.
	if (groundPrefix && m_extent.hi.x >= 0 && m_clearColumns.size() <= (size_t)m_extent.hi.x)
		m_clearColumns.resize((size_t)m_extent.hi.x + 1);
	// Enhanced only. Repeated reservations in a rank have the same owner.
	// A successful check lasts for this ray, never across orders or ticks.
	const bool anticipateGuard = m_uberLimits && forOptimize && !blocked && layer == LAYER_GROUND && obj;
	const PathfindObject *lastGuard = nullptr;
	const bool blockedLine = walkLine(*this, layer, start, end, [&](PathfindCell *from, PathfindCell *to, int x, int y) -> bool {
		// A cached cell has no extra-pass bit. Once the latch is set, a
		// normal cell ends the line even if a different ray cleared it.
		ClearColumn *column = groundPrefix && !li.latch5D && x >= 0 ? &m_clearColumns[(size_t)x] : nullptr;
		if (column && column->contains(m_lineMemoGen, y))
		{
			li.prev = {x, y};
			return false;
		}
		// RW 0x6EE234; info + 0x5C (the optimiser's calls only): goal reservations of other units block the line
		if (forOptimize)
		{
			if (to->getExtraPass())
			{
				li.latch5D = true;
			}
			else if (li.latch5D)
			{
				return true;
			}
		}
		groundPrefix = groundPrefix && to->getLayer() == LAYER_GROUND;
		if (li.latch5D || !groundPrefix) column = nullptr;
		// the cell by its coordinates and layer, not by its address (review #64: a raised walkway's cells are another array, and a difference of pointers
		// into different arrays is undefined)
		const std::uint64_t cellKey = x >= 0 && y >= 0
			? ((std::uint64_t)x * (std::uint64_t)m_stride + (std::uint64_t)y) * 0x41u + (std::uint64_t)to->getLayer()
			: 0xFFFFFFFFu;
		std::uint32_t key = 0;
		if (!column && memo && cellKey < 400000000u)
		{
			// Code 9 is the full test at the start of a line.
			const unsigned code = from && !groundPrefix ? (unsigned)((x - li.prev.x + 1) * 3 + (y - li.prev.y + 1)) : 9u;
			key = (std::uint32_t)(cellKey * 10u + code + 1u);
			bool known = false;
			if (lineMemoFind(key, known))
			{
				if (!known)
				{
					li.prev.x = x;
					li.prev.y = y;
				}
				return known;
			}
		}
		const bool cellBlocks = [&]() -> bool {
			// lane WALL-1 (INFERENCE, S-4840): a line does not step between cells the search could not step between (a wall top and the ground beside it)
			if (from && !PathfindCell::layersCompatible(*from, *to))
			{
				return true;
			}
			for (const PathfindOccupant *n = forOptimize ? to->occupants(OCC_GROUND_GOAL) : nullptr; n; n = n->next)
			{
				const PathfindObject *o = m_world ? m_world->findObjectByID(n->owner) : nullptr;
				if (!o)
				{
					// an occupant the world no longer knows blocks like an unknown object (retail dereferences it)
					return true;
				}
				if (o == obj) continue;
				const PathfindObject *guard = o->getContainer();
				if (guard == obj) continue;
				if (!anticipateGuard || to->getLayer() != LAYER_GROUND || !guard) return true;
				if (guard != lastGuard && !obj->canPassIdleGuard(*guard)) return true;
				lastGuard = guard;
			}
			li.move.cell.x = x;
			li.move.cell.y = y;
			li.move.layer = to->getLayer();
			const bool ok = checkMovementFootprint(obj, li.move, from ? &li.prev : nullptr, groundPrefix);
			if (!ok)
			{
				return true;
			}
			if (li.move.terrainPenalty != 0)
			{
				return true;
			}
			if (!li.allowPinched)
			{
				if (to->getPinched())
				{
					return true;
				}
				if (to->getBit23())
				{
					return true;
				}
			}
			return !validMovementPosition(li.move.mv, to);
		}();
		if (key != 0)
		{
			lineMemoStore(key, cellBlocks);
		}
		if (!cellBlocks)
		{
			if (column) column->remember(m_lineMemoGen, y);
			li.prev.x = x;
			li.prev.y = y;
		}
		return cellBlocks;
	});
	return !blockedLine;
}

// lane PATHPERF-2: the line memo
Pathfinder::LineMemoScope::LineMemoScope(Pathfinder &pf) : m_pf(pf), m_outer(!pf.m_lineMemoActive)
{
	if (m_outer)
	{
		pf.m_lineMemoActive = true;
		pf.m_lineMemoBound = false;
		pf.m_lineMemoCount = 0;
		if (++pf.m_lineMemoGen == 0)
		{
			for (LineMemoEntry &e : pf.m_lineMemo)
			{
				e.gen = 0;
			}
			pf.m_clearColumns.clear();
			pf.m_lineMemoGen = 1;
		}
	}
}

Pathfinder::LineMemoScope::~LineMemoScope()
{
	if (m_outer)
	{
		m_pf.m_lineMemoActive = false;
		m_pf.m_lineMemoBound = false;
	}
}

namespace
{
inline size_t lineMemoSlot(std::uint32_t key, size_t mask)
{
	return (size_t)((key * 2654435761u) >> 7) & mask;
}
} // namespace

bool Pathfinder::lineMemoFind(std::uint32_t key, bool &blocked) const
{
	if (m_lineMemo.empty())
	{
		return false;
	}
	const size_t mask = m_lineMemo.size() - 1;
	for (size_t i = lineMemoSlot(key, mask);; i = (i + 1) & mask)
	{
		const LineMemoEntry &e = m_lineMemo[i];
		if (e.gen != m_lineMemoGen)
		{
			return false;
		}
		if (e.key == key)
		{
			blocked = e.blocked;
			return true;
		}
	}
}

void Pathfinder::lineMemoStore(std::uint32_t key, bool blocked)
{
	if ((m_lineMemoCount + 1) * 2 > m_lineMemo.size())
	{
		// grow (power of two, at most half full); the current generation's entries move over
		std::vector<LineMemoEntry> old;
		old.swap(m_lineMemo);
		m_lineMemo.assign(old.empty() ? 4096 : old.size() * 2, LineMemoEntry());
		const std::uint32_t gen = m_lineMemoGen;
		m_lineMemoCount = 0;
		for (const LineMemoEntry &e : old)
		{
			if (e.gen == gen)
			{
				lineMemoStore(e.key, e.blocked);
			}
		}
	}
	const size_t mask = m_lineMemo.size() - 1;
	for (size_t i = lineMemoSlot(key, mask);; i = (i + 1) & mask)
	{
		LineMemoEntry &e = m_lineMemo[i];
		if (e.gen != m_lineMemoGen)
		{
			e.key = key;
			e.gen = m_lineMemoGen;
			e.blocked = blocked;
			++m_lineMemoCount;
			return;
		}
		if (e.key == key)
		{
			e.blocked = blocked;
			return;
		}
	}
}

bool Pathfinder::isGroundLineClear(const Coord3D &a, const Coord3D &b)
{
	// RW 0x6EE5E3: the Bresenham cells from a to b on the ground layer meet no cell of another layer (lane WALL-1: the wall tops and ramps of the ground grid)
	if (m_wallPieces.empty())
	{
		return true;
	}
	ICoord2D s, e;
	{
		Coord3D p = a, q = b;
		worldToCell(&p, &s);
		worldToCell(&q, &e);
	}
	const bool met = walkLine(*this, LAYER_GROUND, s, e, [](PathfindCell *, PathfindCell *to, int, int) -> bool { return to->getLayer() != LAYER_GROUND; });
	return !met;
}

// ---------------------------------------------------------------------------------------------------------
// A*: the neighbours of a popped cell
// ---------------------------------------------------------------------------------------------------------
struct ShortcutState
{
	const PathfindObject *obj = nullptr;
	const PathfindLocomotorInfo *loco = nullptr;
	PathfindMovement mv;
	PathfindCell *goal = nullptr;
	bool isHuman = true;
	int radius = 0;
	bool center = true;
	unsigned mode = 0x12;
	PathfindObjectID ignoreId = PATHFIND_INVALID_ID;
	ICoord2D last;
	bool haveLast = false;
	int *counter = nullptr;
	bool hierarchical = false; // lane ATTACKPATH-1: RW 0x6EBFB7's record + 0x34, the corridor (its term joins the line cells' estimate)
	int attackDistance = 0;    // lane ATTACKPATH-1: + 0x30, findAttackPath's (int) attack distance + 30 (0 for the other searches)
};

bool Pathfinder::examineShortcutCell(PathfindCell *from, PathfindCell *to, int x, int y, ShortcutState &d)
{
	// RW 0x6F6D57: returns true to abort the walk
	if (*d.counter > m_config.examineTowardsGoalLimit || m_uberSearchAllocs > m_uberSearchCap) // lane PERF-HD: the Uber queue's cap ends the walk too
	{
		return true;
	}
	++*d.counter;
	// lane ATTACKPATH-1, TARGET RW 0x6F6D8D .. 0x6F6DB6: with an attack distance a (findAttackPath), the line stops at the first cell within it of the goal cell:
	// a * a > ((y - goal.y)^2 + (x - goal.x)^2) * 100 (integers)
	if (d.attackDistance >= 1)
	{
		const int gy = y - (int)d.goal->getYIndex(), gx = x - (int)d.goal->getXIndex();
		if (d.attackDistance * d.attackDistance > (gy * gy + gx * gx) * 100)
		{
			return true;
		}
	}
	if (m_isTunneling)
	{
		return true;
	}
	if (from)
	{
		if (to->hasInfo() && (to->getOpen() || to->getClosed()))
		{
			return true;
		}
		if (!validMovementPosition(d.mv, to))
		{
			return true;
		}
		if (isGroundLayer(to->getLayer()) && !m_zoneManager.isPassable(x, y)) // lane WALLSEARCH-1: RW 0x6F6EA4 / 0x6F6EBA under RW 0x76550F
		{
			return true;
		}
		if (from->getLayer() != to->getLayer())
		{
			return true;
		}
		if (to->getPinched())
		{
			return true;
		}
		if (to->getBit23())
		{
			// RW 0x6F6EDD .. 0x6F6F13 / BFME2 0x6F5AAB .. 0x6F5AE1: abort unless the goal cell is CELL_CLEAR (type 0) and the unit has a ContainModule
			// (Object + 0x258 in RotWK, + 0x250 in BFME2) and is KindOf SHIP (bit 191, template + 0x11F bit 0x80)
			if (!(d.goal && d.goal->getType() == PathfindCell::CELL_CLEAR && d.obj && d.obj->hasContain() && d.obj->isKindOf(PK_SHIP)))
			{
				return true;
			}
		}
		if (to->getType() == PathfindCell::CELL_CLIFF)
		{
			return true;
		}
		if (d.isHuman)
		{
			if (x < m_logicalExtent.lo.x || y < m_logicalExtent.lo.y || x > m_logicalExtent.hi.x || y > m_logicalExtent.hi.y)
			{
				return true;
			}
		}
		PathfindCheckMovement info;
		info.cell.x = x;
		info.cell.y = y;
		info.layer = from->getLayer();
		info.radius = d.radius;
		info.center = d.center;
		info.flags = d.mode;
		info.ignoreId = d.ignoreId;
		info.mv = d.mv;
		bool checkGoalCost;
		if (!checkForMovementCached(d.obj, info, d.haveLast ? &d.last : nullptr, checkGoalCost))
		{
			return true;
		}
		if (info.terrainPenalty != 0)
		{
			return true;
		}
		ICoord2D pos;
		pos.x = x;
		pos.y = y;
		unsigned c = (unsigned)SimMath::truncToInt32(SimMath::addf32((float)from->getCostSoFar(), (to->getExtraPass() ? 2.5f : 5.0f)));
		if (checkGoalCost) c += (unsigned)occupantCostCached(d.obj, from, x, y, d.radius, d.radius + (d.center ? 1 : 0));
		if (++m_uberSearchAllocs, !to->allocateInfo(m_pool, pos))
		{
			return true;
		}
		to->setBlockedByAlly(false);
		unsigned rem = costToGoal(to, d.goal); // RW 0x6F1F0D (lane WALL-2)
		if (d.hierarchical)
		{
			// lane ATTACKPATH-1, TARGET RW 0x6F7071 .. 0x6F708B: the corridor's remaining length, (last index - the cell's position (RW 0x93AD93)) * 320, as in the
			// neighbour expansion (the port's line cells had none)
			rem += (unsigned)((m_hierLast - hierarchicalPositionOf(x, y)) * 320);
		}
		to->setCostSoFar(c);
		to->setParentCell(from);
		to->setTotalCost((unsigned)(std::uint16_t)to->getCostSoFar() + (unsigned)(std::uint16_t)rem);
		m_open.push(to);
	}
	d.last.x = x;
	d.last.y = y;
	d.haveLast = true;
	return false;
}

int Pathfinder::occupantCost(const PathfindObject *obj, const PathfindCell *parent, int cx, int cy, int r, int n, bool skipEnemies)
{
	// TARGET RW 0x6ED21E: units whose goals are in the footprint and that have the same or higher priority add cost
	if (!parent || !obj)
	{
		return 0;
	}
	const int shift = r >= 4 ? 2 : (r > 1 ? 1 : 0);
	int cost = 0;
	float selfT = -1.0f, qx = 0.0f, qy = 0.0f;
	const SearcherFacts self = (m_memoActive && obj == m_memoObj) ? m_memoSelf : searcherFacts(obj);
	for (int i = cx - r; i < cx + n; i++)
	{
		for (int j = cy - r; j < cy + n; j++)
		{
			const PathfindCell *c = getCell(parent->getLayer(), i, j);
			if (!c || !c->hasInfo())
			{
				continue;
			}
			for (const PathfindOccupant *node = c->occupants(OCC_GROUND_GOAL); node; node = node->next)
			{
				const OccupantFacts *f = occupantFacts(obj, node->owner);
				if (!f || f->o == obj || f->container == obj)
				{
					continue;
				}
				const PathfindObject *o = f->o;
				const bool enemy = f->rel == PATHFIND_ENEMIES;
				if (enemy && skipEnemies)
				{
					continue;
				}
				if (!self.hasAI || !f->hasAI)
				{
					continue;
				}
				if (self.aiPriority > f->aiPriority())
				{
					continue;
				}
				int add;
				if (f->parked())
				{
					add = 8;
				}
				else if (!self.hasLocomotor || !f->hasLocomotor)
				{
					add = 8;
				}
				else
				{
					if (selfT < 0.0f)
					{
						cellPoint(cx, cy, cellCentred(*obj), qx, qy); // RW 0x6ED37A -> 0x6ED049: the candidate cell's point, not the scanned cell's
						selfT = (m_memoActive && obj == m_memoObj) ? reachSeconds(*obj, m_memoSelfReach, qx, qy) : obj->secondsToReach(qx, qy);
					}
					const float oT = reachSeconds(*o, f->reach, qx, qy);
					if (selfT > oT)
					{
						add = 4;
					}
					else
					{
						continue;
					}
				}
				cost += add >> shift;
			}
		}
	}
	return cost;
}

int Pathfinder::examineNeighboringCells(PathfindCell *parentCell, PathfindCell *goalCell, const PathfindLocomotorInfo &loco, bool isHuman, bool centerInCell,
	int radius, const ICoord2D &startCellNdx, const PathfindObject *obj, bool hierarchical, int attackDistance)
{
	// Enhanced only. On a search without a corridor, allow the first
	// few steps out of a crowd to use a single clear file. Keep the
	// normal footprint outside the formation's initial area.
	const int exitRadius = m_uberLimits && !hierarchical && !attackDistance && radius > 0 &&
		obj && obj->isKindOf(PK_HORDE) && obj->getLayer() == LAYER_GROUND ? radius : 0;
	// TARGET RW 0x6F9850
	if (obj && (obj->isKindOf(PK_HORDE) || obj->isKindOf(PK_SHIP)))
	{
		radius = 1;
		centerInCell = true;
	}
	const bool canPathThroughUnits = obj ? obj->canPathThroughUnits() : false;
	const unsigned mode = (obj && obj->isKindOf(PK_HERO)) ? 0x0Cu : 0x1Cu;
	const PathfindMovement mv = makeMovement(obj, loco);
	const PathfindObjectID ignoreId = (obj && obj->hasAI()) ? obj->getIgnoredObstacleID() : PATHFIND_INVALID_ID;
	int cnt = 0;
	// the straight line shortcut towards the goal
	if (!m_isTunneling && !loco.downhillOnly && goalCell && (parentCell->getXIndex() & 3) == 0 && (parentCell->getYIndex() & 3) == 0)
	{
		ShortcutState d;
		d.obj = obj;
		d.loco = &loco;
		d.mv = mv;
		d.goal = goalCell;
		d.isHuman = isHuman;
		d.radius = radius;
		d.center = centerInCell;
		d.mode = (obj && obj->isKindOf(PK_HERO)) ? 3u : 0x12u;
		d.ignoreId = ignoreId;
		d.counter = &m_shortcutCounter;
		d.hierarchical = hierarchical;
		d.attackDistance = attackDistance; // RW 0x6F991F: the waypoint vector (+ 0x1C1CC) is always empty here (S-161), so the attack distance always goes in
		ICoord2D start, end;
		start.x = parentCell->getXIndex();
		start.y = parentCell->getYIndex();
		end.x = goalCell->getXIndex();
		end.y = goalCell->getYIndex();
		walkLine(*this, parentCell->getLayer(), start, end, [&](PathfindCell *from, PathfindCell *to, int x, int y) { return examineShortcutCell(from, to, x, y, d); });
	}
	// the eight neighbours: orthogonal first, then diagonal
	static const ICoord2D delta[] = { { 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 }, { 1, 1 }, { -1, 1 }, { -1, -1 }, { 1, -1 } };
	bool flag[8] = { false, false, false, false, false, false, false, false };
	const int px = parentCell->getXIndex(), py = parentCell->getYIndex();
	ICoord2D parentNdx;
	parentNdx.x = px;
	parentNdx.y = py;
	for (int i = 0; i < 8; i++)
	{
		ICoord2D nc;
		nc.x = px + delta[i].x;
		nc.y = py + delta[i].y;
		PathfindCell *n = getCell(parentCell->getLayer(), nc.x, nc.y);
		if (n == nullptr)
		{
			continue;
		}
		// lane PATHPERF-1: RW 0x6F9850 reads the block flags once, for the +1000 below (RW 0x6F9DE7); ZH's rejection of a cell whose block is not passable
		// unless a block 3 cells away diagonally is was not RotWK's and is removed (it never applied while findPath marked every block passable). A cell
		// outside the hierarchical corridor is dear, not forbidden (the block search compares block zones, so it sees a wall that splits a block; the
		// cell search may still step off the corridor where the corridor's cells are blocked by units or a narrow pass)
		if (n->hasInfo() && (n->getOpen() || n->getClosed()))
		{
			continue;
		}
		if (n != parentCell)
		{
			if (i >= 4 && !flag[i & 3] && !flag[(i + 1) & 3])
			{
				continue; // a diagonal needs one of its two orthogonal neighbours
			}
		}
		// layer compatibility (RW step 3, BFME2 examineNeighboringCells 0x6F83F5; lane WALL-1): the same layer, one cell connecting to the other's layer, or
		// both connecting to the ramp layer. Every cell of a map without wall pieces is on the ground: always true there
		if (!PathfindCell::layersCompatible(*parentCell, *n))
		{
			continue;
		}
		if (isHuman)
		{
			if (nc.x < m_logicalExtent.lo.x || nc.y < m_logicalExtent.lo.y || nc.x > m_logicalExtent.hi.x || nc.y > m_logicalExtent.hi.y)
			{
				continue;
			}
		}
		if (loco.downhillOnly && m_terrain)
		{
			const float fromZ = m_terrain->getGroundHeight(SimMath::mulf32((float)px, 10.0f), SimMath::mulf32((float)py, 10.0f));
			const float toZ = m_terrain->getGroundHeight(SimMath::mulf32((float)nc.x, 10.0f), SimMath::mulf32((float)nc.y, 10.0f));
			if (fromZ < toZ)
			{
				continue; // the compare direction was not verified (S-163)
			}
		}
		const bool mvOK = validMovementPosition(mv, n);
		// lane WALLSEARCH-1: tunnelling holds on the parent's layer only (RW 0x6F9B7E .. 0x6F9C28: (n ^ parent) & 0x3F0 == 0; BFME2 0x6F8728)
		const bool tl = m_isTunneling && n->getLayer() == parentCell->getLayer();
		if (!mvOK && !tl)
		{
			// the cell is marked closed at once and not counted
			if (!n->hasInfo())
			{
				if (!n->allocateInfo(m_pool, nc))
				{
					return cnt;
				}
			}
			markClosed(n);
			continue;
		}
		flag[i] = true;
		PathfindCheckMovement info;
		info.cell = nc;
		info.layer = parentCell->getLayer();
		info.radius = radius;
		info.center = centerInCell;
		info.flags = mode;
		info.ignoreId = ignoreId;
		info.mv = mv;
		bool checkGoalCost;
		bool ok = checkForMovementCached(obj, info, &parentNdx, checkGoalCost);
		if (!ok && exitRadius && info.layer == LAYER_GROUND &&
			std::abs(nc.x - startCellNdx.x) <= exitRadius && std::abs(nc.y - startCellNdx.y) <= exitRadius)
		{
			// Require a clear centre cell. Recheck the full footprint for
			// terrain, allies and cost, without the enemy test on its outer
			// columns. The actual soldiers still avoid every defender.
			PathfindCheckMovement centre = info;
			centre.radius = 0;
			if (checkForMovement(obj, centre, &parentNdx))
			{
				info.flags &= ~0x10u;
				ok = checkForMovement(obj, info, &parentNdx);
			}
		}
		if (ok)
		{
			if (mvOK)
			{
				m_isTunneling = false;
			}
		}
		else
		{
			if (!tl)
			{
				if (!n->hasInfo())
				{
					if (!n->allocateInfo(m_pool, nc))
					{
						return cnt;
					}
				}
				markClosed(n);
				continue;
			}
			info.terrainPenalty++;
		}
		if (!n->hasInfo())
		{
			if (!n->allocateInfo(m_pool, nc))
			{
				return cnt; // out of cells for pathing
			}
			cnt++;
		}
		const int gdx = goalCell ? std::abs(nc.x - (int)goalCell->getXIndex()) : 3;
		const int gdy = goalCell ? std::abs(nc.y - (int)goalCell->getYIndex()) : 3;
		unsigned X = 0;
		if (n->getType() == PathfindCell::CELL_CLIFF && !n->getPinched())
		{
			const float fromZ = m_terrain ? m_terrain->getGroundHeight(SimMath::mulf32((float)px, 10.0f), SimMath::mulf32((float)py, 10.0f)) : 0.0f;
			const float toZ = m_terrain ? m_terrain->getGroundHeight(SimMath::mulf32((float)nc.x, 10.0f), SimMath::mulf32((float)nc.y, 10.0f)) : 0.0f;
			if (SimMath::absD(SimMath::subf32(fromZ, toZ)) < 10.0f)
			{
				X = 98;
			}
		}
		else if (n->getPinched() || n->getBit23())
		{
			if (gdx + gdy > 3)
			{
				X = 10;
			}
		}
		n->setBlockedByAlly(false);
		if (info.allyFixed)
		{
			X += 14;
			if (!canPathThroughUnits)
			{
				n->setBlockedByAlly(true);
			}
		}
		unsigned rem = 0;
		if (goalCell)
		{
			rem = costToGoal(n, goalCell); // RW 0x6F9D8F -> 0x6F1F0D (lane WALL-2)
			if (attackDistance != 0 && info.goalListNonEmpty)
			{
				X += 30; // lane ATTACKPATH-1, TARGET RW 0x6F9D94 .. 0x6F9DA3: findAttackPath's search avoids cells that hold another unit's goal (+ 0x32)
			}
		}
		if (hierarchical)
		{
			// lane PATHPERF-1, TARGET RW 0x6F9DA7 .. 0x6F9DC4: the corridor's remaining length, (last index - the cell's position (RW 0x93AD93)) * 320
			rem += (unsigned)((m_hierLast - hierarchicalPositionOf(nc.x, nc.y)) * 320);
		}
		// lane WALLSEARCH-1: any ground-grid layer, the ramp and the wall tops too (RW 0x6F9DC7 .. 0x6F9DFA under RW 0x76550F)
		if (isGroundLayer(n->getLayer()) && !m_zoneManager.isPassable(nc.x, nc.y) && !n->getExtraPass())
		{
			X += 1000;
		}
		if (n->getType() == PathfindCell::CELL_OBSTACLE && n->getObstacleID() != m_ignoreObstacleID)
		{
			X += 1000;
		}
		X += 10u * (unsigned)info.terrainPenalty;
		if (m_isTunneling && !validMovementPosition(mv, n))
		{
			X += 100;
		}
		if (n->getExtraPass())
		{
			X >>= 1;
		}
		X += n->costSoFar(parentCell);
		if (checkGoalCost) X += (unsigned)occupantCostCached(obj, parentCell, nc.x, nc.y, radius, radius + (centerInCell ? 1 : 0));
		n->setCostSoFar(X);
		n->setParentCell(parentCell);
		if (m_isTunneling)
		{
			rem = 0; // find the closest valid cell
		}
		n->setTotalCost((unsigned)(std::uint16_t)n->getCostSoFar() + (unsigned)(std::uint16_t)rem);
		m_open.push(n);
	}
	return cnt;
}

// ---------------------------------------------------------------------------------------------------------
// findPath / internalFindPath
// ---------------------------------------------------------------------------------------------------------
Path *Pathfinder::findPath(PathfindObject *obj, const PathfindLocomotorInfo &loco, const Coord3D *from, const Coord3D *rawTo, bool *partial)
{
	// TARGET RW 0x6FE7CB (lane PATHPERF-1, read from the disassembly; the old reading 0x6FE7FE is inside it):
	//   * *partial = 0; isHuman: the controlling player is not a computer (RW 0x68B678, player + 0x5C == 1 -> 0);
	//   * the goal copy; no quick path (RW 0x6FE8EE -> 0x6F5BB0 with the unit and the set: quickPathForSearch) -> *partial = 1 and the goal steps back toward `from`:
	//     v = (goal - from) with z = 0, steps = -1 - _ftol2(|v| (RW 0x403111, the root left in the register) * -1/30 (RW 0xC1C4B4)), at most 5; v normalised
	//     (RW 0x405553: 1 / |v| times each component) and times 30 (RW 0xBDAE54); the goal -= v until RW 0x6F5BB0 passes or the steps are used;
	//   * the waypoint vector (+ 0x1C1CC) emptied, the block flags cleared (RW 0x937C23), FindClosestHierarchicalPath (RW 0x6F9829: the corridor and the
	//     adjusted goal); none -> every block passable (RW 0x937C65); an adjusted goal that is not the stepped goal -> *partial = 1;
	//   * internalFindPath (RW 0x6FD06F) to the adjusted goal with the corridor.
	bool localPartial = false;
	bool *p = partial ? partial : &localPartial;
	*p = false;
	const bool isHuman = obj ? !obj->isComputerControlled() : true;
	Coord3D to = *rawTo;
	if (!quickPathForSearch(obj, loco, from, &to)) // RW 0x6FE8EE
	{
		*p = true;
		float dx = SimMath::subf32(to.x, from->x), dy = SimMath::subf32(to.y, from->y);
		const double lenW = SimMath::sqrtPC24((double)SimMath::sumSquares3(dx, dy, 0.0f));
		int steps = -1 - (int)SimMath::ftol2Low32(SimMath::pc24MulW(lenW, (double)-0.0333333351f));
		if (steps > 5)
		{
			steps = 5;
		}
		const float inv = SimMath::divf32(1.0f, SimMath::fstpDword(lenW));
		dx = SimMath::mulf32(SimMath::mulf32(dx, inv), 30.0f);
		dy = SimMath::mulf32(SimMath::mulf32(dy, inv), 30.0f);
		for (int i = 0; i < steps; ++i)
		{
			to.x = SimMath::subf32(to.x, dx);
			to.y = SimMath::subf32(to.y, dy);
			if (quickPathForSearch(obj, loco, from, &to)) // RW 0x6FE9D1
			{
				break;
			}
		}
	}
	const bool steppedPartial = *p;
	m_portalHops.clear(); // RW 0x6FE7CB (see above): the waypoint vector (+ 0x1C1CC) emptied before the block search (lane WALL-2)
	m_zoneManager.clearPassableFlags();
	Coord3D adjustedTo = to;
	// a goal on a raised walkway (lane WALL-2) is found through its layer's wall connect cells (the block search's raised branch, RW 0x9389CE); review #63's
	// exception (no corridor for such a goal: without that branch the corridor moved it to the ground beside it) is gone
	const bool hierarchical = findClosestHierarchicalPath(obj, loco, isHuman, from, &to, &adjustedTo);
	if (!hierarchical)
	{
		m_zoneManager.setAllPassable();
	}
	else if (adjustedTo.x != to.x || adjustedTo.y != to.y)
	{
		*p = true;
	}
	if (hierarchical)
	{
		// lane PERF-HD (Uber only): the cell search gets the queue's cap of its own; the block search may have spent it (an unreachable goal zone scans
		// the whole block map), and a spent cap ends the cell search at its first cell, before it chose a closest cell: no path instead of the partial
		// path to the closest block. The horde retry below keeps what is left after the cell search
		m_uberSearchAllocs = 0;
	}
	Path *result = internalFindPath(obj, loco, from, &adjustedTo, hierarchical, p);
	// OpenBFME pathfinding correction (inference, Uber profile only: RW 0x6FE7CB returns internalFindPath's result with no second search, so a Faithful
	// game keeps it): a castle's coarse corridor can exhaust the cell search at the rear wall even though its gate connects the destination. Retry an
	// incomplete battalion route without corridor ordering before accepting its endpoint as arrival. Keep the bounded search and the original partial
	// result when no complete route exists; never turn a closed gate into passable terrain.
	if (m_uberLimits && hierarchical && (!result || *p) && obj && obj->isKindOf(PK_HORDE))
	{
		bool retryPartial = false;
		m_zoneManager.setAllPassable();
		m_portalHops.clear(); // no corridor, no hops
		Path *retry = internalFindPath(obj, loco, from, &to, false, &retryPartial);
		if (retry && !retryPartial)
		{
			delete result;
			result = retry;
			*p = steppedPartial;
		}
		else
		{
			delete retry;
		}
	}
	return result;
}

Path *Pathfinder::findPathWithoutCorridor(PathfindObject *obj, const PathfindLocomotorInfo &loco, const Coord3D *from, const Coord3D *to, bool *partial)
{
	if (partial)
	{
		*partial = false;
	}
	m_zoneManager.setAllPassable();
	m_portalHops.clear();
	return internalFindPath(obj, loco, from, to, false, partial);
}

Path *Pathfinder::findSimplePath(PathfindObject *obj, const PathfindLocomotorInfo &loco, const Coord3D &from, const Coord3D &to)
{
	// TARGET RW 0x6F74D0 (read from the disassembly), the short detour of a unit whose straight step is refused: a search of its own that knows terrain and structures
	// only (the movement test RW 0x6E8200), no units, no footprint and no goal test. It returns a path that REACHES the goal's cell or nothing.
	if (!obj || !m_isMapReady)
	{
		return nullptr;
	}
	const bool center = (footprintSize(obj) & 1) != 0; // RW 0x6ECFC5
	ICoord2D startNdx{ 0, 0 };
	Coord3D fromPos = from;
	worldToCell(&fromPos, center, &startNdx); // RW 0x6E8D88: clamped to the grid
	const ICoord2D goalNdx = worldToCellUnclamped(&to, center); // RW 0x6E8CE6: not clamped, off the grid there is no cell
	if (startNdx.x == goalNdx.x && startNdx.y == goalNdx.y)
	{
		return nullptr;
	}
	const PathfindMovement mv = makeMovement(obj, loco);
	PathfindCell *goalCell = getCell(getLayerAt(*obj, to), goalNdx.x, goalNdx.y);
	if (!goalCell || !validMovementPosition(mv, goalCell))
	{
		return nullptr;
	}
	PathfindCell *parentCell = getCell(obj->getLayer(), startNdx.x, startNdx.y);
	if (!parentCell || !goalCell->allocateInfo(m_pool, goalNdx))
	{
		return nullptr;
	}
	if (!parentCell->allocateInfo(m_pool, startNdx))
	{
		goalCell->releaseInfo(m_pool);
		return nullptr;
	}
	m_portalHops.clear(); // no corridor: a former search's hops would bias costToGoal
	parentCell->startPathfind(goalCell);
	m_open.clear();
	m_closedList = nullptr;
	parentCell->setTotalCost(costToGoal(parentCell, goalCell));
	m_open.push(parentCell);
	static const ICoord2D delta[] = { { 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 }, { 1, 1 }, { -1, 1 }, { -1, -1 }, { 1, -1 } }; // RW 0xDA24D4 / 0xDA24B4
	constexpr int kSimplePathCells = 200; // RW 0x6F76BD
	Path *path = nullptr;
	int cellCount = 0;
	while (!m_open.empty())
	{
		PathfindCell *c = m_open.pop();
		if (c == goalCell)
		{
			path = new Path(m_uberLimits);
			prependCells(path, &from, goalCell, center);
			path->markOptimized(); // RW 0x6F792F: neither optimised nor rebuilt, every cell stays a node
			break;
		}
		markClosed(c);
		if (cellCount > kSimplePathCells)
		{
			break;
		}
		checkChangeLayers(c, obj); // RW 0x6F6286
		bool flag[8] = {};
		const int px = c->getXIndex(), py = c->getYIndex();
		for (int i = 0; i < 8; ++i)
		{
			const ICoord2D nc{ px + delta[i].x, py + delta[i].y };
			PathfindCell *n = getCell(c->getLayer(), nc.x, nc.y);
			if (!n || (n->hasInfo() && (n->getOpen() || n->getClosed())) || !PathfindCell::layersCompatible(*c, *n))
			{
				continue;
			}
			if (i >= 4 && !flag[i & 3] && !flag[(i + 1) & 3])
			{
				continue; // a diagonal needs one of its two orthogonal neighbours
			}
			const bool ok = validMovementPosition(mv, n);
			const bool fresh = !n->hasInfo();
			if (!n->allocateInfo(m_pool, nc))
			{
				continue;
			}
			if (!ok)
			{
				markClosed(n);
				continue;
			}
			flag[i] = true;
			cellCount += fresh ? 1 : 0;
			unsigned cost = n->costSoFar(c);
			if (n->getPinched() && std::abs(nc.x - goalNdx.x) + std::abs(nc.y - goalNdx.y) > 3)
			{
				cost += 10;
			}
			n->setBlockedByAlly(false);
			const unsigned rem = costToGoal(n, goalCell);
			if (n->getType() == PathfindCell::CELL_OBSTACLE)
			{
				cost += 1000; // the ignored obstacle too
			}
			n->setCostSoFar(cost);
			n->setParentCell(c);
			n->setTotalCost((unsigned)(std::uint16_t)n->getCostSoFar() + (unsigned)(std::uint16_t)rem);
			m_open.push(n);
		}
	}
	cleanOpenAndClosedLists();
	goalCell->releaseInfo(m_pool);
	return path;
}

// lane WARG-1: RW FindClosestPath 0x6FB869 (pathfinder vtable slot + 4; read from the RotWK disassembly; BFME2 1.06 game.dat Rva 0x2FA3F1, the byte-matched BFME2
// decomp pathfinder.cpp Pathfinder::FindClosestPath, has the same stages (one body for both editions) and is the reading aid; ZH Pathfinder::findClosestPath
// the donor of the shape). TARGET FACTS:
//   * isHuman: the controlling player is not a computer (RW 0x68B678, player + 0x5C == 1 -> 0); no valid surfaces or a map not ready: null;
//   * the goal copy steps back toward `from` while RW 0x6F5BB0 (QuickDoesPathExist, lane QPATH-1) refuses it: v = (goal - from) with
//     z = 0, steps = -1 - _ftol2(|v| * -1/30 (RW 0xC1C4B4)), at most 5, v normalised (RW 0x405553) times 30 (RW 0xBDAE54); the same stage as findPath's (RW 0x6FE7CB);
//   * the destination is the stepped goal, + 5 / + 5 (RW 0xBDAE58) for a footprint not centred in a cell; `from` is clipped against it (RW 0x6E8A14);
//   * tunnelling (RW + 0x38) when the start cell is not a valid movement position (RW 0x6E8200) or the start's checkForMovement (RW 0x6EB792: the footprint,
//     transient = `blocked`, the mode flags 0x01 for a HERO (template + 0x110 bit 26, KindOf 90) else 0x10) fails;
//   * the waypoint vector (+ 0x1C1CC) emptied; tunnelling: every block passable (RW 0x937C65); else the block flags cleared (RW 0x937C23) and
//     FindClosestHierarchicalPath (RW 0x6F9829) to the stepped goal, which may move the destination; no corridor: every block passable;
//   * the goal cell is the destination's on its layer (RW 0x680A75); a goal cell whose obstacle is the ignored obstacle (+ 0x48) is "on the obstacle";
//   * the search (RW 0x6F57A1 / 0x6F4AF2, the open list): the goal cell popped ends the search with a path to it when it is on the obstacle, no closest cell is
//     known yet, the unit paths through units (AI + 0x3BA) or RW 0x6F3082 accepts it; else it is closed and no cell is expanded from then on (+ -0xD);
//   * every other popped cell is closed; not tunnelling, RW 0x6F3082 on the cell's own layer accepting it (and, for a search that started stuck, RW 0x6E8200): d = dx * dx + dy * dy
//     (binary32 of the cell index distances to the goal); below the best d (RW 0xC1C4B0 to start with) the screen limit becomes (sqrt(d) + 25)^2 when dx + dy > 25
//     (RW 0xC69574), else d * 4 (RW 0xBD88C0); the cell's score is d + COST_TO_DISTANCE_FACTOR_SQR (RW 0xDA2440) * cost * cost * `costMultiplier` (x87) + 10000 per
//     remaining waypoint; with a corridor a cell further along it (RW 0x93AD93), or as far and with a lower score, and without one a lower score (FLT_MAX, RW
//     0xBD1910, to start with), becomes the closest cell when RW 0x6EF3C3 accepts its centre (RW 0x6EA0A1);
//   * a cell beyond the screen limit is not expanded unless d < 100 (RW 0xBD88D8), when a corridor exists and at most 2000 cells were examined; otherwise
//     RW 0x6F6286 (the layer change) and examineNeighboringCells (RW 0x6F9850) with the corridor;
//   * the open list exhausted: the closest cell's path (RW 0x6F1A31 with `blocked`); its centre (index * 10 + 5) goes to the local goal copy, `rawTo` is
//     not written (RW 0x6FC078 .. 0x6FC0C2; ZH writes it); none: null.
// INFERENCE (stop S-166): the goal-on-obstacle test compares the goal cell's obstacle with the ignored obstacle (RW resolves the ignored object and its own cell;
// BFME has no FS_AIRFIELD); `moveAllies` (RW + 0x20) is not read by RW 0x6FB869 itself. The closest-cell occupant test RW 0x6EF3C3 is ported by cellFreeOfUnits.
Path *Pathfinder::findClosestPath(PathfindObject *obj, const PathfindLocomotorInfo &loco, const Coord3D *from, const Coord3D *rawTo, bool blocked, float costMultiplier,
	bool moveAllies)
{
	(void)moveAllies;
	if (!obj || loco.validSurfaces == 0 || m_isMapReady == false)
	{
		return nullptr;
	}
	const bool isHuman = !obj->isComputerControlled();
	m_isTunneling = false;
	const bool throughUnits = obj->canPathThroughUnits();
	int radius = 0;
	bool centerInCell = true;
	getRadiusAndCenter(obj, radius, centerInCell);
	Coord3D stepped = *rawTo;
	if (!quickDoesPathExist(*obj, from, &stepped, &loco)) // RW 0x6FB91B
	{
		float dx = SimMath::subf32(stepped.x, from->x), dy = SimMath::subf32(stepped.y, from->y);
		const double lenW = SimMath::sqrtPC24((double)SimMath::sumSquares3(dx, dy, 0.0f));
		int steps = -1 - (int)SimMath::ftol2Low32(SimMath::pc24MulW(lenW, (double)-0.0333333351f));
		if (steps > 5)
		{
			steps = 5;
		}
		const float inv = SimMath::divf32(1.0f, SimMath::fstpDword(lenW));
		dx = SimMath::mulf32(SimMath::mulf32(dx, inv), 30.0f);
		dy = SimMath::mulf32(SimMath::mulf32(dy, inv), 30.0f);
		for (int i = 0; i < steps; ++i)
		{
			stepped.x = SimMath::subf32(stepped.x, dx);
			stepped.y = SimMath::subf32(stepped.y, dy);
			if (quickDoesPathExist(*obj, from, &stepped, &loco)) // RW 0x6FB9FB
			{
				break;
			}
		}
	}
	Coord3D destination = stepped;
	if (!centerInCell)
	{
		destination.x = SimMath::addf32(destination.x, 5.0f);
		destination.y = SimMath::addf32(destination.y, 5.0f);
	}
	Coord3D clipFrom = *from;
	clip(&clipFrom, &destination);
	ICoord2D startCellNdx;
	worldToCell(from, true, &startCellNdx);
	const PathfindLayerEnum layer = obj->getLayer();
	PathfindCell *parentCell = getClippedCell(layer, &clipFrom);
	if (parentCell == nullptr)
	{
		return nullptr;
	}
	SearchMemoScope memo(*this, obj);
	const PathfindMovement mv = makeMovement(obj, loco);
	if (!validMovementPosition(mv, parentCell))
	{
		m_isTunneling = true;
	}
	{
		PathfindCheckMovement info;
		info.cell = startCellNdx;
		info.layer = layer;
		info.radius = radius;
		info.center = centerInCell;
		info.flags = obj->isKindOf(PK_HERO) ? 0x01u : 0x10u;
		info.transient = blocked;
		info.ignoreId = obj->hasAI() ? obj->getIgnoredObstacleID() : PATHFIND_INVALID_ID;
		info.mv = mv;
		if (!checkForMovement(obj, info, nullptr))
		{
			m_isTunneling = true;
		}
	}
	m_portalHops.clear();
	bool hierarchical = false;
	if (m_isTunneling)
	{
		m_zoneManager.setAllPassable();
	}
	else
	{
		m_zoneManager.clearPassableFlags();
		// as findPath: the block search runs on the ground layer only (S-162)
		hierarchical = !isRaisedLayer(searchDestinationLayer(stepped)) && findClosestHierarchicalPath(obj, loco, isHuman, from, &stepped, &destination);
		if (!hierarchical)
		{
			m_zoneManager.setAllPassable();
		}
	}
	const PathfindLayerEnum destinationLayer = searchDestinationLayer(destination);
	PathfindCell *goalCell = getClippedCell(destinationLayer, &destination);
	if (goalCell == nullptr)
	{
		return nullptr;
	}
	const bool goalOnObstacle = m_ignoreObstacleID != PATHFIND_INVALID_ID && goalCell->getObstacleID() == m_ignoreObstacleID;
	const bool startedStuck = m_isTunneling;
	ICoord2D pos2d;
	worldToCell(&destination, true, &pos2d);
	if (!goalCell->allocateInfo(m_pool, pos2d))
	{
		return nullptr;
	}
	if (parentCell != goalCell)
	{
		worldToCell(&clipFrom, true, &pos2d);
		if (!parentCell->allocateInfo(m_pool, pos2d))
		{
			goalCell->releaseInfo(m_pool);
			return nullptr;
		}
	}
	parentCell->startPathfind(goalCell);
	m_open.clear();
	m_closedList = nullptr;
	parentCell->setTotalCost(costToGoal(parentCell, goalCell));
	m_open.push(parentCell);
	m_shortcutCounter = 0;
	PathfindCell *closest = nullptr;
	float closestScore = 3.40282347e38f; // RW 0xBD1910
	int closestPosition = 0;
	float bestD = 1.70141173e38f;        // RW 0xC1C4B0
	float screenLimit = 1.70141173e38f;
	int count = 0;
	bool foundGoal = false;
	// the cell's 6F3082 test: checkDestination's footprint and blocker count (as internalFindPath's candidates)
	// RW 0x6FBE38 .. 0x6FBE56: the cell's own layer (cell info + 0xC >> 4 & 0x3F), not the destination's
	auto destinationOK = [&](const PathfindCell *c) {
		int out = 0;
		return checkDestination(obj, c->getXIndex(), c->getYIndex(), c->getLayer(), radius, centerInCell, &out, false) && out == 0;
	};
	const auto centreFree = [&](const PathfindCell *c) {
		return cellFreeOfUnits(*obj, *c, centerInCell); // RW 0x6FBFA2, 0x6FC101
	};
	while (!m_open.empty())
	{
		PathfindCell *c = m_open.pop();
		if (c == goalCell)
		{
			if (goalOnObstacle || closest == nullptr || throughUnits || destinationOK(c))
			{
				m_isTunneling = false;
				Path *path = buildActualPath(obj, loco, from, goalCell, centerInCell, blocked, true); // RW 0x6FC13F: faceDirection 1
				cleanOpenAndClosedLists();
				parentCell->releaseInfo(m_pool);
				goalCell->releaseInfo(m_pool);
				return path;
			}
			foundGoal = true;
			markClosed(c);
			continue;
		}
		markClosed(c);
		const int ix = std::abs((int)goalCell->getXIndex() - (int)c->getXIndex());
		const int iy = std::abs((int)goalCell->getYIndex() - (int)c->getYIndex());
		const float fx = (float)ix, fy = (float)iy;
		const float d = SimMath::addf32(SimMath::mulf32(fy, fy), SimMath::mulf32(fx, fx));
		if (!m_isTunneling && destinationOK(c) && (!startedStuck || validMovementPosition(mv, c)))
		{
			if (bestD > d)
			{
				if (SimMath::addf32(fy, fx) > 25.0f)
				{
					const float r = SimMath::fstpDword(SimMath::sqrtPC24((double)d));
					const float s = SimMath::pc24Add(r, 25.0f);
					screenLimit = SimMath::pc24Mul(s, s);
				}
				else
				{
					screenLimit = SimMath::mulf32(d, 4.0f);
				}
				bestD = d;
			}
			// x87: ((k * cost) * cost) * multiplier + d, then + the waypoint term (fild of an int; RW adds 2^32 to a negative one), fstp dword
			const float cost = (float)c->getCostSoFar();
			const float costTerm = SimMath::pc24Mul(SimMath::pc24Mul(SimMath::pc24Mul(0.00999999978f, cost), cost), costMultiplier); // RW 0xDA2440
			const float score = SimMath::pc24Add(SimMath::pc24Add(costTerm, d), (float)((int)m_portalHops.size() * 10000));
			if (hierarchical)
			{
				const int position = hierarchicalPositionOf(c->getXIndex(), c->getYIndex());
				if ((position > closestPosition || (position == closestPosition && closestScore > score)) && (m_uberLimits || centreFree(c))) // enhanced-only: retain Uber's closest-cell selection
				{
					closest = c;
					closestPosition = position;
					closestScore = score;
				}
			}
			else if (closestScore > score && (m_uberLimits || centreFree(c))) // enhanced-only: retain Uber's closest-cell selection
			{
				closest = c;
				closestScore = score;
			}
		}
		if (d > screenLimit)
		{
			bool skip = !hierarchical;
			if (count > 2000)
			{
				skip = true;
			}
			if (100.0f > d)
			{
				skip = false;
			}
			if (skip)
			{
				continue;
			}
		}
		if (!foundGoal)
		{
			checkChangeLayers(c, obj); // RW 0x6F6286
			count += examineNeighboringCells(c, goalCell, loco, isHuman, centerInCell, radius, startCellNdx, obj, hierarchical);
		}
	}
	if (closest)
	{
		// RW 0x6FC078 .. 0x6FC0C2: the closest cell's centre (index * 10 + 5) goes to the local goal copy only; the caller's `rawTo` is not written (ZH writes it)
		m_isTunneling = false;
		Path *path = buildActualPath(obj, loco, from, closest, centerInCell, blocked, true); // RW 0x6FC0C7: faceDirection 1
		cleanOpenAndClosedLists();
		goalCell->releaseInfo(m_pool);
		return path;
	}
	m_isTunneling = false;
	cleanOpenAndClosedLists();
	goalCell->releaseInfo(m_pool);
	return nullptr;
}

bool Pathfinder::cellFreeOfUnits(const PathfindObject &obj, const PathfindCell &cell, bool centerInCell)
{
	Coord3D at{ 0.0f, 0.0f, 0.0f };
	adjustCoordToCell(cell.getXIndex(), cell.getYIndex(), centerInCell, at, cell.getLayer()); // RW 0x6EA0A1
	return footprintFreeOfUnits(obj, at);
}

Path *Pathfinder::internalFindPath(PathfindObject *obj, const PathfindLocomotorInfo &loco, const Coord3D *from, const Coord3D *rawTo, bool hierarchical,
	bool *partial)
{
	// RW 0x6FD06F only ever SETS *partial (a path to the closest cell); findPath clears it
	SearchMemoScope memo(*this, obj);
	int radius = 0;
	bool centerInCell = true;
	if (obj)
	{
		getRadiusAndCenter(obj, radius, centerInCell);
	}
	const bool isHuman = obj ? !obj->isComputerControlled() : true;
	if (rawTo->x == 0.0f && rawTo->y == 0.0f)
	{
		return nullptr; // attempting a pathfind to (0, 0), generally a bug
	}
	if (m_isMapReady == false)
	{
		return nullptr;
	}
	if (obj && obj->refusesPortals())
	{
		note(pathstops::kSearchFreePath); // RW 0x6FD66D: this object's search-free path is not ported
	}
	Coord3D adjustTo = *rawTo;
	Coord3D *to = &adjustTo;
	Coord3D clipFrom = *from;
	clip(&clipFrom, &adjustTo);
	if (!centerInCell)
	{
		adjustTo.x = SimMath::addf32(adjustTo.x, 5.0f);
		adjustTo.y = SimMath::addf32(adjustTo.y, 5.0f);
	}
	// RW 0x6FD1FE .. 0x6FD29D: a LARGE_RECTANGLE_PATHFIND unit is sent 20 (RW 0xBDBC6C) behind its goal, against the goal slot's angle (RW 0x68B425 + pi); the
	// goal itself when that point is off the grid or not free (RW 0x6FD2CD, 0x6FD3F8)
	const Coord3D plainTo = adjustTo;
	bool behindGoal = !m_uberLimits && obj && obj->isKindOf(PK_LARGE_RECTANGLE_PATHFIND); // enhanced-only: keep Uber's current order destination
	if (behindGoal)
	{
		const float back = SimMath::pc24Add(goalAngle(obj->getID()), 3.14159274101257324f);
		const float c = SimMath::cosf32(back), sn = SimMath::sinf32(back);
		adjustTo.x = SimMath::addf32(SimMath::subf32(SimMath::mulf32(c, 20.0f), SimMath::mulf32(sn, 0.0f)), adjustTo.x);
		adjustTo.y = SimMath::addf32(SimMath::addf32(SimMath::mulf32(c, 0.0f), SimMath::mulf32(sn, 20.0f)), adjustTo.y);
	}
	m_isTunneling = false;
	// lane WALLSEARCH-1: the goal's layer is getLayerForDestination's (RW 0x6FD2B2: RW 0x680A75 without an object; BFME2 0x6FBE2E): a wall top's or the
	// ramp's too, so checkDestination, the goal's checkForMovement and its validMovementPosition test (RW 0x6FD85D: approx) see the layer the unit will stand
	// on, and a goal on a wall top is searched exactly
	PathfindLayerEnum destinationLayer = getLayerAt(to->x, to->y, to->z);
	PathfindCell *goalCell = getCell(destinationLayer, to);
	const auto useGoalItself = [&]()
	{
		behindGoal = false;
		adjustTo = plainTo;
		destinationLayer = getLayerAt(to->x, to->y, to->z);
		goalCell = getCell(destinationLayer, to);
	};
	if (goalCell == nullptr && behindGoal)
	{
		useGoalItself();
	}
	if (goalCell == nullptr)
	{
		return nullptr;
	}
	ICoord2D goalNdx;
	worldToCell(to, true, &goalNdx);
	bool approx = false;
	// lane UBER-3P: approximate only because the goal's footprint fails (terrain, a structure or the map's edge), with no unit blocking the goal's
	// radius-1 box, in the start's zone: the goal cell may still be reached
	bool footprintOnly = false;
	{
		// TARGET RW 0x6FD306 .. 0x6FD3EC: checkDestination (RW 0x6F1584) with the unit's footprint, then checkForMovement (RW 0x6EB792) with the info's
		// radius 1 (RW 0x6FD341: the literal, not the footprint radius; lane BACKLOG5), flags 0xC for a HERO else 0x1C, transient, the AI's ignored obstacle
		int out = 0;
		bool destOK = checkDestination(obj, goalNdx.x, goalNdx.y, destinationLayer, radius, centerInCell, &out, true);
		auto goalMoveOK = [&]() {
			PathfindCheckMovement info;
			info.cell = goalNdx;
			info.layer = destinationLayer;
			info.radius = 1;
			info.center = centerInCell;
			info.flags = obj->isKindOf(PK_HERO) ? 0x0Cu : 0x1Cu;
			info.transient = true;
			info.ignoreId = obj->hasAI() ? obj->getIgnoredObstacleID() : PATHFIND_INVALID_ID;
			info.mv = makeMovement(obj, loco);
			return checkForMovement(obj, info, nullptr);
		};
		bool moveOK = (destOK && obj) ? goalMoveOK() : true;
		if ((!destOK || !moveOK) && behindGoal)
		{
			useGoalItself();
			if (goalCell == nullptr)
			{
				return nullptr;
			}
			worldToCell(to, true, &goalNdx);
			destOK = checkDestination(obj, goalNdx.x, goalNdx.y, destinationLayer, radius, centerInCell, &out, true);
			moveOK = destOK ? goalMoveOK() : true;
		}
		if (!destOK || !moveOK)
		{
			approx = true;
		}
		// lane UBER-3P (Uber only; retail asks checkForMovement only when the footprint fits, RW 0x6FD306 .. 0x6FD3EC; Open-BFME-2 pathfinder.cpp
		// InternalFindPath, Rva 0x002FBBEB: `!CheckDestination(..) || !checkForMovement(..)`): checkDestination ignores the units, so a failed footprint is terrain or a structure in it (a horde's narrows to 3 x 3) or, for a human
		// player, the logical border; the goal's unit check is asked for the stall's decision only, and a goal whose radius-1 box units block (a
		// battle's press) keeps the stall
		footprintOnly = !destOK && m_uberLimits && obj && goalMoveOK();
	}
	ICoord2D startCellNdx;
	worldToCell(&clipFrom, &startCellNdx);
	const PathfindLayerEnum layer = obj ? obj->getLayer() : LAYER_GROUND;
	PathfindCell *parentCell = getClippedCell(layer, &clipFrom);
	if (parentCell == nullptr)
	{
		return nullptr;
	}
	ICoord2D pos2d;
	worldToCell(to, &pos2d);
	if (!goalCell->allocateInfo(m_pool, pos2d))
	{
		return nullptr;
	}
	if (parentCell != goalCell)
	{
		worldToCell(&clipFrom, &pos2d);
		if (!parentCell->allocateInfo(m_pool, pos2d))
		{
			goalCell->releaseInfo(m_pool);
			return nullptr;
		}
	}
	// a tunnelling search starts inside an obstacle and ignores obstacle cells until it leaves
	m_isTunneling = parentCell->getType() == PathfindCell::CELL_OBSTACLE && parentCell->getObstacleID() != m_ignoreObstacleID;
	const PathfindMovement mv = makeMovement(obj, loco);
	{
		// the zone screening: the terrain variant of the effective zone for both ends
		const zoneStorageType zS = m_zoneManager.getEffectiveZone(mv, true, parentCell->getZone());
		const zoneStorageType zG = m_zoneManager.getEffectiveZone(mv, true, goalCell->getZone());
		if (zS != zG && !portalPathExists(obj, loco, zS, zG))
		{
			// RW 0x6FD80C .. 0x6FD846: different zones and no portal chain between them (RW 0x6F5547, lane WALL-2): the goal is treated as unreachable
			approx = true;
			footprintOnly = false;
		}
		if (footprintOnly)
		{
			// lane UBER-3P: the terrain variant above does not split a zone at a structure (a building, a wall's base, a closed gate), so the exemption
			// also needs the start's and the goal's strict zones (getEffectiveZone(mv, false, ..), as quickDoesPathExist) to meet or a portal chain
			// between them, and for a human player a goal cell inside the logical extent (examineNeighboringCells skips the cells outside it)
			const zoneStorageType sS = m_zoneManager.getEffectiveZone(mv, false, parentCell->getZone());
			const zoneStorageType sG = m_zoneManager.getEffectiveZone(mv, false, goalCell->getZone());
			ICoord2D g;
			worldToCell(to, &g);
			if (isHuman && (g.x < m_logicalExtent.lo.x || g.y < m_logicalExtent.lo.y || g.x > m_logicalExtent.hi.x || g.y > m_logicalExtent.hi.y))
			{
				footprintOnly = false;
			}
			else if (sS != sG && !portalPathExists(obj, loco, sS, sG, false))
			{
				footprintOnly = false;
			}
		}
	}
	{
		Coord3D fromPos = *from;
		if (!validMovementPosition(obj, loco, destinationLayer, to))
		{
			approx = true;
			footprintOnly = false;
		}
		if (!validMovementPosition(obj, loco, layer, &fromPos))
		{
			m_isTunneling = true;
		}
	}
	if (!m_isTunneling && obj)
	{
		PathfindCheckMovement info;
		info.cell = startCellNdx;
		info.layer = layer;
		info.radius = radius;
		info.center = centerInCell;
		info.flags = 0; // TARGET RW 0x6FD8DF: the start's check has the mode flags 0 (the port had the goal's 0xC / 0x1C here; lane BACKLOG5)
		info.transient = true;
		info.ignoreId = obj->hasAI() ? obj->getIgnoredObstacleID() : PATHFIND_INVALID_ID;
		info.mv = mv;
		if (!checkForMovement(obj, info, nullptr))
		{
			m_isTunneling = true;
		}
	}
	parentCell->startPathfind(goalCell);
	m_open.clear();
	m_closedList = nullptr;
	parentCell->setTotalCost(costToGoal(parentCell, goalCell)); // RW 0x6FD6A8 -> 0x6F1F0D (lane WALL-2: through the corridor's portal hops)
	m_open.push(parentCell);
	int cellCount = 0;
	m_shortcutCounter = 0;
	PathfindCell *closest = nullptr;
	int bestClose = std::numeric_limits<int>::max();
	int bestPosition = 0; // RW [ebp + 0x24]: the best corridor position so far (0 to start with: a cell off the corridor, -1, never qualifies)
	int bestD2 = std::numeric_limits<int>::max();
	int slack = std::numeric_limits<int>::max();
	int closestAt = 0, candidateAt = 0; // lane UBER-3P: the cell counts when `closest`, and the candidate key, last changed
	while (!m_open.empty())
	{
		PathfindCell *c = m_open.pop();
		if (c == goalCell)
		{
			m_isTunneling = false;
			// RW 0x6FDC40 builds with faceDirection 0, then RW 0x6FDCDA calls the rebuild (RW 0x767B0E) with the unit's facing itself: the same as faceDirection 1
			// (between the two, RW 0x6FDC4E .. 0x6FDCB3 appends the mineshaft nodes of S-161, not ported: a port of those goes before the rebuild)
			Path *path = buildActualPath(obj, loco, from, goalCell, centerInCell, false, true);
			parentCell->releaseInfo(m_pool);
			cleanOpenAndClosedLists();
			c->releaseInfo(m_pool);
			return path;
		}
		markClosed(c);
		// lane PERF-HD (Uber only): the queue's cap counts every cell the search allocated; retail's limit counts only the cells that passed the
		// movement checks, so a search in a press (most neighbours occupied, closed at once) allocated 200,000 cells against a limit of 15,000
		if (cellCount > m_config.findPathLimit || m_uberSearchAllocs > m_uberSearchCap)
		{
			break;
		}
		const int dx = (int)c->getXIndex() - (int)goalCell->getXIndex();
		const int dy = (int)c->getYIndex() - (int)goalCell->getYIndex();
		const int d2 = dx * dx + dy * dy;
		if (!m_isTunneling)
		{
			if (d2 < bestD2)
			{
				if (std::abs(dx) + std::abs(dy) > 25)
				{
					const double s = SimMath::pc24AddW(SimMath::sqrtPC24((double)d2), 25.0);
					slack = (int)SimMath::ftol2Low32(SimMath::pc24MulW(s, s)); // _ftol2, low word
				}
				else
				{
					slack = 4 * d2;
				}
				bestD2 = d2;
			}
			const int key = d2 + 10000 * (int)m_portalHops.size(); // RW 0x6FDA53 .. 0x6FDA6A: + 10000 per remaining portal hop of the corridor (lane WALL-2)
			// lane PATHPERF-1, TARGET RW 0x6FDA6C .. 0x6FDB7C: with a corridor a cell is a candidate when it is further along the corridor (RW 0x93AD93) than
			// the best so far, or as far and nearer (key); without, when it is nearer. The best is recorded BEFORE the cell's tests (RW 0x6F3082, 0x6E8200 and
			// 0x6EF3C3), which only decide whether it becomes the closest cell: a nearer cell that fails shuts out the farther ones, and only cells nearer than every
			// one seen run the costly footprint test
			bool candidate;
			if (hierarchical)
			{
				const int position = hierarchicalPositionOf(c->getXIndex(), c->getYIndex());
				candidate = position > bestPosition || (position == bestPosition && key < bestClose);
				if (candidate)
				{
					bestPosition = position;
				}
			}
			else
			{
				candidate = key < bestClose;
			}
			if (candidate)
			{
				candidateAt = cellCount;
				bestClose = key;
				int out = 0;
				// lane WALLSEARCH-1: on the candidate cell's own layer (RW 0x6FDA97 / 0x6FDB2C, BFME2 0x6FC634 / 0x6FC6A8)
				if (checkDestination(obj, c->getXIndex(), c->getYIndex(), c->getLayer(), radius, centerInCell, &out, false) && out == 0 &&
					validMovementPosition(mv, c) && (m_uberLimits || !obj || cellFreeOfUnits(*obj, *c, centerInCell))) // enhanced-only: retain Uber's closest-cell selection
				{
					closest = c;
					closestAt = cellCount;
				}
			}
		}
		// lane UBER-3P (Uber profile only, docs/UBER.md): a search that cannot reach its goal (an approximate search: the goal is in another zone, not
		// a valid movement position or held by units; or the goal cell was closed, its footprint rejected) ends here once its answer has held for kUberStallCells
		// cells: the closest cell (or, with none yet, the candidate key that would test a new one) did not change, and the exhausted search's answer
		// (the path to that closest cell, or none) is given. In a battle the repaths toward a contact point in the press fail this way and kept
		// expanding up to the slack or MaxCellsFindPathLimit. Measured on the 30,000-troop clash (2,094 searches): a failed search's closest cell was
		// final after ~10 cells and never replaced 250 cells on; 1,182 of the 1,644 unreachable searches found no closest cell at all (72% of their
		// cells), 45 of them tested a candidate after such a pause. A tunnelling search tests no candidates: its pause starts when it leaves the obstacle.
		// A goal whose footprint fails on terrain or a structure alone (footprintOnly) may be reachable and keeps searching until its cell is closed: a horde
		// on Helm's Deep's causeway ordered onto the Deeping Wall's rim passes no closer cell on the narrow causeway, and the stall gave it a path to its own spot
		if (m_uberLimits && ((approx && !footprintOnly) || goalCell->getClosed()))
		{
			if (m_isTunneling)
			{
				candidateAt = cellCount;
			}
			else if (cellCount - (closest != nullptr ? closestAt : candidateAt) >= kUberStallCells)
			{
				break;
			}
		}
		// TARGET RW 0x6FDB7F .. 0x6FDBD9: an approximate search skips a cell beyond the slack unless it is within 10 cells; with a corridor only after 2000 cells
		if (approx && d2 > slack && (!hierarchical || cellCount > 2000) && d2 >= 100)
		{
			continue; // too far from the goal to be worth expanding
		}
		checkChangeLayers(c, obj); // RW 0x6FDBE1 (lane WALL-2): the cell's other layer and its portal's links
		cellCount += examineNeighboringCells(c, goalCell, loco, isHuman, centerInCell, radius, startCellNdx, obj, hierarchical);
	}
	// failure or budget: a path to the closest valid cell, else nothing
	if (closest)
	{
		if (partial)
		{
			*partial = true;
		}
		m_isTunneling = false;
		// RW 0x6FDD70: faceDirection 1, a literal (BFME2 decomp pathfinder.cpp:4639 BuildActualPath(.., false, true)); RW 0x6FDD8E (a partial exit the
		// port folds into this one) passes 1 too. (The static byte RW 0xDA25B4 read at RW 0x6FE3E7 belongs to the ship's sideways attack search
		// RW 0x6FDE38, not ported: S-784)
		Path *path = buildActualPath(obj, loco, from, closest, centerInCell, false, true);
		cleanOpenAndClosedLists();
		goalCell->releaseInfo(m_pool);
		return path;
	}
	m_isTunneling = false;
	cleanOpenAndClosedLists();
	goalCell->releaseInfo(m_pool);
	return nullptr;
}

// ---------------------------------------------------------------------------------------------------------
// path building
// ---------------------------------------------------------------------------------------------------------
Path *Pathfinder::buildActualPath(const PathfindObject *obj, const PathfindLocomotorInfo &loco, const Coord3D *fromPos, PathfindCell *goalCell, bool center, bool blocked,
	bool faceDirection)
{
	note(pathstops::kPath);
	const unsigned acceptableSurfaces = loco.validSurfaces;
	Path *path = new Path(m_uberLimits); // lane UBER-PATH: the follower's later-leg tie in Uber
	// RW 0x6F1A31: the path ends in the goal cell even when it is pinched (ZH's step back to the parent cell is gone)
	prependCells(path, fromPos, goalCell, center);
	path->optimize(*this, obj, acceptableSurfaces, blocked, nullptr);
	if (faceDirection)
	{
		// RW 0x6F1AED .. 0x6F1B11 (lane PATH-REBUILD). RW always has an object here; the port's searches without one (a "does a path exist" query, the
		// tests) face east, which only matters with a locomotor, and those have none
		Coord2D facing;
		facing.x = 1.0f;
		facing.y = 0.0f;
		if (obj)
		{
			facing = obj->getUnitDirection2D();
		}
		path->rebuild(*this, obj, loco, facing, acceptableSurfaces, blocked);
	}
	return path;
}

void Pathfinder::prependCells(Path *path, const Coord3D *fromPos, PathfindCell *goalCell, bool center)
{
	// TARGET RW 0x6EF591: the cells are walked in REVERSE order, creating the path in the desired order; the LAST node is in the unit's
	// own cell, so the unit's position is used instead. Lane WALL-2 (read from the disassembly):
	//   * a cell at the index of the cell after it (a hop between layers, RW 0x6EF5D5 .. 0x6EF607) adds no node: the node after it takes its layer (the
	//     cell's, or the later cell's when the cell is on the ground) and the walk goes on without making it the previous cell;
	//   * a cell reached through a portal (info + 0xC, RW 0x6EF647 .. 0x6EF71E): its node stands at the portal waypoint's position; before it come, in path
	//     order, the waypoint's intermediates (+ 0x44, until one with links) and, when the cell is itself a portal's start, that portal's position; each of
	//     those nodes and the node after them get the id of the waypoint the step to them starts from (RW 0x6653DC writes the id of the node prepended before
	//     them: the node after, + 0x20) and cannot be optimised (+ 0x1C);
	//   * a node's layer is TheTerrainLogic::getLayerForDestination of its position (RW 0x680A75: a ramp under it, else the ground grid cell's layer: the
	//     port's getLayerAt; lane WALL-1 used the cell's layer, which differs only where a wall cell lies under a ramp's surface).
	path->setWaypointSource(this);
	Coord3D pos;
	PathfindCell *cell, *prevCell = nullptr;
	const bool goalCellNull = (goalCell->getParentCell() == nullptr);
	for (cell = goalCell; cell->getParentCell(); cell = cell->getParentCell())
	{
		adjustCoordToCell(cell->getXIndex(), cell->getYIndex(), center, pos, cell->getLayer());
		if (prevCell && prevCell->getXIndex() == cell->getXIndex() && prevCell->getYIndex() == cell->getYIndex())
		{
			PathfindLayerEnum layer = cell->getLayer();
			if (layer == LAYER_GROUND)
			{
				layer = prevCell->getLayer();
			}
			if (path->getFirstNode())
			{
				path->getFirstNode()->setLayer(layer);
			}
			continue;
		}
		bool canOptimize = true;
		if (cell->getType() == PathfindCell::CELL_CLIFF)
		{
			if (prevCell && prevCell->getType() != PathfindCell::CELL_CLIFF)
			{
				if (path->getFirstNode())
				{
					path->getFirstNode()->setCanOptimize(false);
				}
			}
		}
		else
		{
			if (prevCell && prevCell->getType() == PathfindCell::CELL_CLIFF)
			{
				canOptimize = false;
			}
		}
		if (const PathfindWaypoint *wp = waypointOfSlot(cell->getViaPortal()))
		{
			pos = wp->pos; // RW 0x6EF66A
			if (wp->id != PathfindWaypoint::NO_ID)
			{
				auto mark = [&](int id) {
					if (path->getFirstNode())
					{
						path->getFirstNode()->setWaypointID(id);
						path->getFirstNode()->setCanOptimize(false);
					}
				};
				if (const PathfindWaypoint *own = waypointOfSlot(cell->getPortal()))
				{
					mark(own->id);
					Coord3D p = own->pos;
					path->prependNode(&p, cell->getLayer());
				}
				// review of #63: a Via chain that loops back on itself (DynamicPortalBehaviour's Link data) ends at its first repeat; a chain without one is walked
				// as before
				std::vector<int> seen;
				for (const PathfindWaypoint *n = findWaypoint(wp->next); n && std::find(seen.begin(), seen.end(), n->id) == seen.end(); n = findWaypoint(n->next))
				{
					seen.push_back(n->id);
					mark(n->id);
					Coord3D p = n->pos;
					path->prependNode(&p, cell->getLayer());
					if (n->numLinks != 0)
					{
						break;
					}
				}
				mark(wp->id);
			}
		}
		path->prependNode(&pos, m_wallPieces.empty() ? cell->getLayer() : getLayerAt(pos.x, pos.y, pos.z)); // RW 0x6EF721 .. 0x6EF741 (see above)
		path->getFirstNode()->setCanOptimize(canOptimize);
		if (cell->isBlockedByAlly())
		{
			path->setBlockedByAlly(true);
		}
		if (prevCell)
		{
			prevCell->clearParentCell();
		}
		prevCell = cell;
	}
	if (goalCellNull)
	{
		// a very short path
		adjustCoordToCell(cell->getXIndex(), cell->getYIndex(), center, pos, cell->getLayer());
		path->prependNode(&pos, cell->getLayer());
	}
	// the actual start position is the first node, so the path begins at the unit's feet
	if (fromPos->x != path->getFirstNode()->getPosition()->x || fromPos->y != path->getFirstNode()->getPosition()->y)
	{
		path->prependNode(fromPos, cell->getLayer());
	}
}
