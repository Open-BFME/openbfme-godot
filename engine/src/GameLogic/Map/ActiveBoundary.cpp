// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// The map's active boundary (script action MAP_SWITCH_BORDER, action 205). RotWK game.dat, read in this lane (caveat S-001):
//   * TheTerrainLogic + 0x3C is the active boundary: 0 from the constructor (RW 0x6847F9) and from every map load (W3DTerrainLogic vslot 0x10, RW
//     0x4629AA); only setActiveBoundary (RW 0x680E15, ZH TerrainLogic::setActiveBoundary) and the TerrainLogic xfer change it.
//   * getExtent (W3DTerrainLogic vslot 0x20, RW 0x462637): lo (0, 0, + 0x191C), hi (boundary[active].x * 10.0f, .y * 10.0f, + 0x1920) (cvtsi2ss, mulss by
//     RW 0xBD83D8); without boundaries hi (0, 0). Its readers in the logic: OFF_MAP (RW 0x69355D / 0x68BCBD), the edge point of findClosestEdgePoint (RW
//     0x67D949: OCLUpdate CreateAtEdge, the beacon clamp RW 0x67DFCE), the build edge margin (RW 0x794C78 / 0x794C87), the spell book centres; the client's
//     camera constraints (RW 0x489381). The radar (vslot 0x24, RW 0x4626A3), the pathfinder (vslot 0x30, RW 0x46273E) and the AI base builder (vslot 0x24 at
//     RW 0x90D3E5) read the LARGEST boundary instead, which a switch does not change.
//   * setActiveBoundary (RW 0x680E15): nothing for an index below 0 or not below the boundary count (unsigned), the active one, or a boundary whose x or y
//     is 0. Else + 0x3C = index, then with the new getExtent (RW 0x680E63): TheRadar (RW 0xDE4AB8) vslot 0x18(TheTerrainLogic) (client); ThePartitionManager's
//     region (RW 0x680E81 -> 0xA39030 -> 0xA3B450: every entry re-inserted); TheShroudManager's grid (RW 0x680E96 -> 0xB4D8F0 -> 0xB520F0 with size 0.0f:
//     the size kept, every look re-run, RW 0xB51D90); TheGameLogic + 0x170, TheTerrainResourceManager, built again over the region (RW 0x680EB9 -> 0x75BE66)
//     with GlobalData + 0xD4 as its cell size (PartitionCellSize: RETAIL QUIRK, the new game used + 0xD8, TerrainResourceCellSize, RW 0x62FDBB); every
//     object from TheGameLogic's first (RW 0x97338F, next + 0x8C) gets friend_notifyOfNewMapBoundary (RW 0x68BCBD); last TheTacticalView (RW 0xDE447C)
//     vslot 0x1B8 = calcCameraConstraints (RW 0x48B69F -> 0x489364).
//   * friend_notifyOfNewMapBoundary (RW 0x68BCBD): TheRadar's addObject (RW 0x6D9042, client), the pathfinder's addObjectToPathfindMap (TheAI + 0x10, RW
//     0x6E85E9 -> 0x936B7D insert), then OFF_MAP (+ 0x458 bit 3) cleared when lo.x < x < hi.x and lo.y < y < hi.y (comiss), else set.
//   * TerrainLogic::xfer (RW 0x683F8C, version (1, 2)) transfers + 0x3C and, loading, calls setActiveBoundary with it (RW 0x683FDF .. 0x684000).
//
// The port keeps the active boundary on GameLogic (GameLogic.h): the port's TerrainLogic is the immutable map view. Not ported (stop S-7665): the radar's two
// client calls (the radar's extent is the largest boundary: unchanged by a switch); the region's z bounds (TerrainLogic + 0x191C / + 0x1920) in the resource
// grid's region (the port's grid keeps z 0, as at the new game: nothing reads them).

#include "GameLogic/GameLogic.h"

#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Economy.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/System/ShroudManager.h"
#include "GameLogic/System/TerrainResourceManager.h"

namespace
{
// RW 0x75BE66's arguments at a switch: the region getExtent gave (RW 0x680E7D, lo (0, 0)) and the live pathfinder's ground cell types (RW 0x75B7BB asks
// RW 0x6EAE05 on TheAI + 0x10). Without an AI world (a test logic) no cell is blocked.
class SwitchResourceTerrain : public TerrainResourceTerrain
{
public:
	SwitchResourceTerrain(float hiX, float hiY, Pathfinder *pathfinder) : m_hiX(hiX), m_hiY(hiY), m_pathfinder(pathfinder) {}
	void getExtent(float &loX, float &loY, float &hiX, float &hiY) const override
	{
		loX = 0.0f;
		loY = 0.0f;
		hiX = m_hiX;
		hiY = m_hiY;
	}
	bool cellTypeAt(float x, float y, int &type) const override
	{
		if (!m_pathfinder)
		{
			return false;
		}
		Coord3D p{ x, y, 0.0f };
		const PathfindCell *cell = m_pathfinder->getCell(LAYER_GROUND, &p);
		if (!cell)
		{
			return false;
		}
		type = (int)cell->getType();
		return true;
	}

private:
	float m_hiX, m_hiY;
	Pathfinder *m_pathfinder;
};
} // namespace

bool GameLogic::getActiveExtent(float &hiX, float &hiY) const
{
	// RW 0x462637
	return m_terrain && m_terrain->getExtent((size_t)activeBoundary(), hiX, hiY);
}

bool GameLogic::setActiveBoundary(int boundary)
{
	// RW 0x680E1B .. 0x680E53: below 0 (jl), not below the count (jae), the active one, or a boundary of zero x or y: nothing. A logic without a map has no
	// boundaries (retail always has a TerrainLogic)
	float x = 0.0f, y = 0.0f;
	if (!m_terrain || boundary < 0 || boundary == activeBoundary() || !m_terrain->getExtent((size_t)boundary, x, y) || x == 0.0f || y == 0.0f)
	{
		return false;
	}
	m_activeBoundary.store(boundary, std::memory_order_relaxed); // RW 0x680E5D
	float hiX = 0.0f, hiY = 0.0f;
	getActiveExtent(hiX, hiY); // RW 0x680E63 (vslot 0x20)
	// RW 0x680E74: TheRadar vslot 0x18 (client, S-7665)
	m_partition->setRegion(0.0f, 0.0f, hiX, hiY); // RW 0x680E81 -> 0xA3B450
	if (m_shroud)
	{
		m_shroud->setExtent(0.0f, 0.0f, hiX, hiY, 0.0f); // RW 0x680E96 -> 0xB520F0 (fldz: the cell size kept)
	}
	if (m_partitionCellSize > 0.0f)
	{
		// RW 0x680E9B .. 0x680EB9: GlobalData + 0xD4 (PartitionCellSize), not the new game's TerrainResourceCellSize (+ 0xD8)
		SwitchResourceTerrain terrain(hiX, hiY, m_aiWorld ? &m_aiWorld->pathfinder() : nullptr);
		m_economy->resources().init(terrain, m_partitionCellSize, true);
	}
	for (Object *o = m_objectHead; o; o = o->getNextObject())
	{
		o->friend_notifyOfNewMapBoundary(); // RW 0x680EC4 .. 0x680EDC
	}
	// RW 0x680EE6: TheTacticalView vslot 0x1B8, calcCameraConstraints (RW 0x489364): the client's camera sees activeBoundary() change (TacticalCamera::update)
	return true;
}

void Object::friend_notifyOfNewMapBoundary()
{
	// RW 0x68BCC6: TheRadar's addObject (RW 0x6D9042, client, S-7665)
	if (AIWorld *ai = m_logic.aiWorld())
	{
		ai->addObjectToPathfindMap(*this); // RW 0x68BCDB -> 0x6E85E9
	}
	updateOffMapStatus(); // RW 0x68BCE0 .. 0x68BD24: getExtent (vslot 0x20) and the strict test of RW 0x69355D
}
