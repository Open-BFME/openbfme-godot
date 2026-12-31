// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// Pathfind zones: connected areas of equal cell class, and which of them a unit can treat as one area. The searches use them to
// refuse an impossible request before they flood the map.
//
// TARGET FACTS (RW game.dat, S-001 caveat; docs/STOPS.md S-162):
//   * the grid is zoned per 16 x 16 block (RW 0x939226); inside a block two 4-adjacent cells share a zone when RW 0x937FD2 says so:
//     they agree on type, layer, connectsToLayer and the cell bits 17, 18, 19-20 and 22 (the pinched bit 16, bit 21 and bit 23 do
//     not count). Raster order x outer, y inner, the left neighbour first then the lower one.
//   * the zone descriptor (RW 0x937AFB, BFME2 0x931196: the same code): type, layer, connectsToLayer, bit 17, bit 18, bits 19-20, bit 22 of the zone's
//     first cell. The type has three bits (RW 0x937B14: and 7) where the cell's has four, so a wall top's rim (type 8) is a zone of its own that joins as
//     CLEAR (0): a siege ladder whose top lands on the rim reaches the wall top.
//   * the effective zone of a unit (RW 0x93894B): an AIR surface is zone 1; the surface mask gives a KIND (0x937B9F); the profile
//     p = 2 * e + flag (e = (SlopeLimitIndex-1 >= 0 ? idx : 0) + b4 + 2 * b5, flag 1 = the terrain variant) selects a table of zone
//     equivalences, built from the adjacent zone pairs (0x938E42): kind 0 joins adjacent zones of equal type, kind 1 {0,2},
//     kind 2 {0,1,7}, kind 3 {0,3}, kind 4 {1,7}, kind 5 {2}, kind 6 {0,3} and type 4 when the zone has bit 22 (0x9380BC); a zone
//     blocked by the profile (bit 17 for b4, bit 18 for b5; RW 0x938085) joins nothing.
// INFERRED: the terrain variant (flag 1, "the building does not split the terrain") treats obstacle zones as ground when joining. Lane QPATH-1 read the
// zone update (RW 0x93A530 / 0x938E42): retail's flag-1 (odd) tables join with the same type rules as the block-local even ones, and the obstacle merge is a
// table of its own (RW 0x938939, getTerrainZone); QuickDoesPathExist uses those, the other users of the terrain variant are to re-read (S-162);
// the layer compatibility of RW 0x9380BC is applied to every kind; zone ids are not capped (retail's allocator holds 24000, INFERRED).
// The zone tables are rebuilt lazily from the adjacency list instead of being kept in retail's incremental structures; the
// partition they describe is the same.

#include "GameLogic/AI/AIPathfind.h"

#include <algorithm>
#include <numeric>

namespace
{
// RW 0x9380BC layer compatibility
bool layerCompatible(std::uint8_t aLayer, std::uint8_t aConn, std::uint8_t bLayer, std::uint8_t bConn)
{
	return aLayer == bLayer || aLayer == bConn || aConn == bLayer || (aConn == 0x10 && bConn == 0x10);
}

// root with path compression over a parent array
zoneStorageType findRoot(std::vector<zoneStorageType> &parent, zoneStorageType z)
{
	while (parent[z] != z)
	{
		parent[z] = parent[parent[z]];
		z = parent[z];
	}
	return z;
}
} // namespace

void PathfindZoneManager::reset()
{
	m_blocks.clear();
	m_zoneBlockExtent = ICoord2D();
	m_dirty = false;
	m_zones.clear();
	m_adjacent.clear();
	m_tables.clear();
	m_zoneBlock.clear();
	m_blockTables.clear();
	m_anyPortal = false;
}

void PathfindZoneManager::allocateBlocks(const PathfindRegion &globalBounds)
{
	m_anyPortal = false; // lane WALL-2: fresh blocks list no portals
	// RW 0x939226: (hi - lo + blockSize) / blockSize on each axis
	m_zoneBlockExtent.x = (globalBounds.hi.x - globalBounds.lo.x + m_blockSize) / m_blockSize;
	m_zoneBlockExtent.y = (globalBounds.hi.y - globalBounds.lo.y + m_blockSize) / m_blockSize;
	m_blocks.assign((size_t)m_zoneBlockExtent.x * (size_t)m_zoneBlockExtent.y, Block());
}

void PathfindZoneManager::calculateZones(const PathfindGridView &map, const PathfindRegion &globalBounds)
{
	m_zones.clear();
	m_zones.push_back(ZoneInfo()); // zone 0: "unassigned"
	m_adjacent.clear();
	m_tables.clear();
	m_blockTables.clear();
	const int bs = m_blockSize;
	const int xCount = (globalBounds.hi.x - globalBounds.lo.x + 1 + bs - 1) / bs;
	const int yCount = (globalBounds.hi.y - globalBounds.lo.y + 1 + bs - 1) / bs;
	// A block's labels are contiguous and can never cross a block boundary.
	// Record ownership as we number them instead of rescanning the entire grid.
	m_zoneBlock.assign(1, -1);
	for (Block &block : m_blocks) block.raisedLink = false;
	std::vector<std::pair<zoneStorageType, int>> connectors;
	auto describe = [&](zoneStorageType id, const PathfindCell &cell) {
		ZoneInfo &zi = m_zones[id];
		zi.type = (std::uint8_t)((unsigned)cell.getType() & 7u); // RW 0x937B14: a rim (8) joins as CLEAR (0)
		zi.layer = (std::uint8_t)cell.getLayer();
		zi.conn = (std::uint8_t)cell.getConnectLayer();
		zi.bit17 = cell.getBit17();
		zi.bit18 = cell.getImpassableToPlayers();
		zi.bit22 = cell.getBit22();
		// Only actual CLEAR cells connect to raised layers, never a rim.
		if (cell.getType() == PathfindCell::CELL_CLEAR && zi.conn >= LAYER_TOP && zi.conn <= LAYER_RAISED_LAST)
		{
			connectors.emplace_back(id, zi.conn);
		}
	};
	auto edge = [&](zoneStorageType z, zoneStorageType other) {
		if (z == other) return;
		const auto pair = std::make_pair(std::min(z, other), std::max(z, other));
		// A uniform border usually repeats one pair for its entire length.
		// The final sort and unique still handle nonconsecutive duplicates.
		if (m_adjacent.empty() || m_adjacent.back() != pair) m_adjacent.push_back(pair);
	};
	std::vector<zoneStorageType> parent, label, idOfRoot;
	std::vector<bool> described;
	for (int xBlock = 0; xBlock < xCount; xBlock++)
	{
		for (int yBlock = 0; yBlock < yCount; yBlock++)
		{
			PathfindRegion b;
			b.lo.x = globalBounds.lo.x + xBlock * bs;
			b.lo.y = globalBounds.lo.y + yBlock * bs;
			b.hi.x = std::min(b.lo.x + bs - 1, globalBounds.hi.x);
			b.hi.y = std::min(b.lo.y + bs - 1, globalBounds.hi.y);
			const int blockIndex = xBlock * yCount + yBlock;
			// Uniform blocks have one root. Assign it while checking the exact
			// class used by the raster pass. A mismatch sends the entire block
			// through that pass, which never reads provisional zone numbers.
			const PathfindCell &first = map.at(b.lo.x, b.lo.y);
			const auto candidate = (zoneStorageType)m_zones.size();
			bool uniform = true;
			for (int i = b.lo.x; uniform && i <= b.hi.x; ++i)
			{
				for (int j = b.lo.y; j <= b.hi.y; ++j)
				{
					auto &cell = map.at(i, j);
					if (!first.zoneClassEquals(cell))
					{
						uniform = false;
						break;
					}
					cell.setZone(candidate);
				}
			}
			if (uniform)
			{
				m_zones.emplace_back();
				m_zoneBlock.push_back(blockIndex);
				describe(candidate, first);
				// Both neighbouring blocks already have their final labels.
				if (b.lo.x > globalBounds.lo.x)
					for (int j = b.lo.y; j <= b.hi.y; ++j) edge(candidate, map.at(b.lo.x - 1, j).getZone());
				if (b.lo.y > globalBounds.lo.y)
					for (int i = b.lo.x; i <= b.hi.x; ++i) edge(candidate, map.at(i, b.lo.y - 1).getZone());
				continue;
			}
			// pass 1: raster union-find with temporary labels
			const int w = b.hi.x - b.lo.x + 1, h = b.hi.y - b.lo.y + 1;
			parent.assign((size_t)w * (size_t)h + 1, 0);
			label.resize((size_t)w * (size_t)h);
			zoneStorageType n = 1;
			for (int i = b.lo.x; i <= b.hi.x; i++)
			{
				for (int j = b.lo.y; j <= b.hi.y; j++)
				{
					PathfindCell &cell = map.at(i, j);
					zoneStorageType &lab = label[(size_t)(i - b.lo.x) * (size_t)h + (size_t)(j - b.lo.y)];
					lab = 0;
					if (i > b.lo.x && cell.zoneClassEquals(map.at(i - 1, j)))
					{
						lab = label[(size_t)(i - 1 - b.lo.x) * (size_t)h + (size_t)(j - b.lo.y)];
					}
					if (j > b.lo.y && cell.zoneClassEquals(map.at(i, j - 1)))
					{
						const zoneStorageType down = label[(size_t)(i - b.lo.x) * (size_t)h + (size_t)(j - 1 - b.lo.y)];
						if (lab == 0)
						{
							lab = down;
						}
						else
						{
							const zoneStorageType ra = findRoot(parent, lab), rb = findRoot(parent, down);
							if (ra != rb)
							{
								// the lower label stays the root (union by rank is an optimisation only)
								if (ra < rb) parent[rb] = ra; else parent[ra] = rb;
							}
						}
					}
					if (lab == 0)
					{
						lab = n;
						parent[n] = n;
						++n;
					}
				}
			}
			// pass 2: one real zone id per root label (in label order)
			idOfRoot.resize((size_t)n);
			for (zoneStorageType l = 1; l < n; ++l)
			{
				if (findRoot(parent, l) == l)
				{
					idOfRoot[l] = (zoneStorageType)m_zones.size();
					m_zones.push_back(ZoneInfo());
					m_zoneBlock.push_back(blockIndex);
				}
			}
			// pass 3: assign the zone of each cell and fill the descriptors from the first cell of each zone
			described.assign((size_t)n, false);
			for (int i = b.lo.x; i <= b.hi.x; i++)
			{
				for (int j = b.lo.y; j <= b.hi.y; j++)
				{
					PathfindCell &cell = map.at(i, j);
					const zoneStorageType lab = label[(size_t)(i - b.lo.x) * (size_t)h + (size_t)(j - b.lo.y)];
					const zoneStorageType root = findRoot(parent, lab);
					const zoneStorageType id = idOfRoot[root];
					cell.setZone(id);
					if (i > globalBounds.lo.x) edge(id, map.at(i - 1, j).getZone());
					if (j > globalBounds.lo.y) edge(id, map.at(i, j - 1).getZone());
					if (!described[root])
					{
						described[root] = true;
						describe(id, cell);
					}
				}
			}
		}
	}
	// lane WALL-2, RW 0x93A584 .. 0x93A5BE: every raised layer in use has one zone of its own (class: CLEAR on the layer), numbered after the ground zones
	// (INFERENCE S-4856: RW numbers them first)
	zoneStorageType raisedZone[16] = {};
	for (const PathfindRaisedView &r : map.raised)
	{
		const zoneStorageType z = (zoneStorageType)m_zones.size();
		ZoneInfo zi;
		zi.type = (std::uint8_t)PathfindCell::CELL_CLEAR;
		zi.layer = (std::uint8_t)r.layer;
		m_zones.push_back(zi);
		m_zoneBlock.push_back(-1);
		for (size_t k = 0; k < r.count; ++k)
		{
			r.cells[k].setZone(z);
		}
		raisedZone[r.layer & 15] = z;
	}
	// RW 0x93A0D1 .. 0x93A14B: every cell in one zone has the same
	// connect layer, so each ground-to-raised edge only needs one visit.
	for (const auto &[z, conn] : connectors)
	{
		if (raisedZone[conn] != 0) edge(z, raisedZone[conn]);
	}
	std::sort(m_adjacent.begin(), m_adjacent.end());
	m_adjacent.erase(std::unique(m_adjacent.begin(), m_adjacent.end()), m_adjacent.end());
	// A connector can span multiple absolute block indices on offset
	// bounds. Keep the existing cell-based raised-link pass in that case.
	if (!connectors.empty()) rebuildZoneBlocks(map, globalBounds);
	for (Block &bl : m_blocks)
	{
		bl.dirty = false;
	}
	m_dirty = false;
}

void PathfindZoneManager::rebuildZoneBlocks(const PathfindGridView &map, const PathfindRegion &globalBounds)
{
	// every ground cell's zone lies in the block calculateZones labelled it in (its zones never cross a block border); raised-layer zones keep -1
	m_zoneBlock.assign(m_zones.size(), -1);
	m_blockTables.clear();
	for (Block &b : m_blocks)
	{
		b.raisedLink = false;
	}
	const int bs = m_blockSize;
	const int yCount = (globalBounds.hi.y - globalBounds.lo.y + 1 + bs - 1) / bs;
	for (int i = globalBounds.lo.x; i <= globalBounds.hi.x; i++)
	{
		for (int j = globalBounds.lo.y; j <= globalBounds.hi.y; j++)
		{
			const PathfindCell &cell = map.at(i, j);
			const zoneStorageType z = cell.getZone();
			if (z != UNINITIALIZED_ZONE && z < m_zoneBlock.size())
			{
				m_zoneBlock[z] = ((i - globalBounds.lo.x) / bs) * yCount + (j - globalBounds.lo.y) / bs;
			}
			// RW 0x939FA8: a CLEAR cell whose connect layer is a raised layer (RW 0x5E2F24: 2 .. 15) puts a pair in its block's list (RW 0x939EF4)
			const int conn = (int)cell.getConnectLayer();
			if (conn >= (int)LAYER_TOP && conn <= (int)LAYER_RAISED_LAST && cell.getType() == PathfindCell::CELL_CLEAR && i >= 0 && j >= 0 &&
				i / bs < m_zoneBlockExtent.x && j / bs < m_zoneBlockExtent.y)
			{
				blockAt(i / bs, j / bs).raisedLink = true;
			}
		}
	}
}

bool PathfindZoneManager::interactsWithRaisedLayer(int cellX, int cellY) const
{
	// RW 0x9389CE (the block's list not empty)
	if (cellX < 0 || cellY < 0)
	{
		return false;
	}
	const int bx = cellX / m_blockSize, by = cellY / m_blockSize;
	if (bx >= m_zoneBlockExtent.x || by >= m_zoneBlockExtent.y)
	{
		return false;
	}
	return m_blocks[(size_t)bx * (size_t)m_zoneBlockExtent.y + (size_t)by].raisedLink;
}

const std::vector<zoneStorageType> &PathfindZoneManager::blockTable(int profile, int kind) const
{
	// the even (non-forced) union tables of BFME2 0x005329C8: only the adjacencies of two zones of one block join (see getBlockZone)
	const int key = profile * 8 + kind;
	auto it = m_blockTables.find(key);
	if (it != m_blockTables.end())
	{
		return it->second;
	}
	std::vector<zoneStorageType> parent(m_zones.size());
	std::iota(parent.begin(), parent.end(), (zoneStorageType)0);
	for (const auto &pair : m_adjacent)
	{
		const std::int32_t ba = pair.first < m_zoneBlock.size() ? m_zoneBlock[pair.first] : -1;
		const std::int32_t bb = pair.second < m_zoneBlock.size() ? m_zoneBlock[pair.second] : -1;
		if (ba < 0 || ba != bb || !joins(m_zones[pair.first], m_zones[pair.second], profile, kind, false))
		{
			continue;
		}
		const zoneStorageType ra = findRoot(parent, pair.first), rb = findRoot(parent, pair.second);
		if (ra != rb)
		{
			if (ra < rb) parent[rb] = ra; else parent[ra] = rb;
		}
	}
	for (size_t z = 0; z < parent.size(); ++z)
	{
		parent[z] = findRoot(parent, (zoneStorageType)z);
	}
	return m_blockTables.emplace(key, std::move(parent)).first->second;
}

zoneStorageType PathfindZoneManager::getBlockZone(const PathfindMovement &mv, zoneStorageType zone) const
{
	if (zone >= m_zones.size())
	{
		return 0;
	}
	if (mv.surf & LOCOMOTORSURFACE_AIR)
	{
		return 1; // as getEffectiveZone: air is all zone 1
	}
	const int kind = kindOf(mv);
	if (kind < 0)
	{
		return kind == -1 ? 1 : 0;
	}
	if (zone == UNINITIALIZED_ZONE)
	{
		return 0;
	}
	const int e = (mv.i8 >= 0 ? mv.i8 + 1 : 0) + (mv.b4 ? 1 : 0) + (mv.b5 ? 2 : 0);
	return blockTable(2 * e, kind)[zone]; // the profile zonesJoin uses (the non-terrain variant)
}

PathfindZoneManager::ZoneLookup PathfindZoneManager::zoneLookup(const PathfindMovement &mv) const
{
	// lane PERF-SIM-1: getBlockZone's and zonesJoin's answers without the per-zone work; the same air / kind-less cases and the same table
	ZoneLookup lookup;
	lookup.zones = m_zones.size();
	lookup.air = (mv.surf & LOCOMOTORSURFACE_AIR) != 0;
	if (lookup.air)
	{
		lookup.blockFixed = 1; // as getBlockZone: air is all zone 1
		return lookup;
	}
	lookup.kind = kindOf(mv);
	if (lookup.kind < 0)
	{
		lookup.blockFixed = lookup.kind == -1 ? 1 : 0;
		return lookup;
	}
	lookup.profile = 2 * ((mv.i8 >= 0 ? mv.i8 + 1 : 0) + (mv.b4 ? 1 : 0) + (mv.b5 ? 2 : 0));
	lookup.blockTable = &blockTable(lookup.profile, lookup.kind);
	return lookup;
}

void PathfindZoneManager::markDirty(const PathfindRegion &cells)
{
	// RW 0x937CA7: the blocks x / blockSize .. clamped to the grid
	for (int cx = cells.lo.x / m_blockSize; cx <= cells.hi.x / m_blockSize; ++cx)
	{
		for (int cy = cells.lo.y / m_blockSize; cy <= cells.hi.y / m_blockSize; ++cy)
		{
			if (cx >= 0 && cx < m_zoneBlockExtent.x && cy >= 0 && cy < m_zoneBlockExtent.y)
			{
				blockAt(cx, cy).dirty = true;
				m_dirty = true;
			}
		}
	}
}

void PathfindZoneManager::markCellDirty(int cellX, int cellY)
{
	PathfindRegion r;
	r.lo.x = r.hi.x = cellX;
	r.lo.y = r.hi.y = cellY;
	markDirty(r);
}

void PathfindZoneManager::updateDirty(const PathfindGridView &map, const PathfindRegion &globalBounds)
{
	if (m_dirty)
	{
		// the passable flags of the hierarchical search survive the recomputation
		std::vector<bool> keep;
		keep.reserve(m_blocks.size());
		for (const Block &b : m_blocks) keep.push_back(b.passable);
		calculateZones(map, globalBounds);
		for (size_t i = 0; i < m_blocks.size(); ++i) m_blocks[i].passable = keep[i];
	}
}

int PathfindZoneManager::kindOf(const PathfindMovement &mv)
{
	// TARGET RW 0x937B9F (the table of the analysis)
	const unsigned mask = mv.surf;
	const unsigned all = LOCOMOTORSURFACE_GROUND | LOCOMOTORSURFACE_RUBBLE | LOCOMOTORSURFACE_WATER | LOCOMOTORSURFACE_DEEP_WATER | LOCOMOTORSURFACE_OBSTACLE | LOCOMOTORSURFACE_IMPASSABLE;
	if ((mask & all) == all)
	{
		return 5;
	}
	const unsigned c = mask & (LOCOMOTORSURFACE_GROUND | LOCOMOTORSURFACE_WATER | LOCOMOTORSURFACE_CLIFF | LOCOMOTORSURFACE_DEEP_WATER);
	switch (c)
	{
	case LOCOMOTORSURFACE_GROUND:
		if (mv.bC) return 6;
		if (mask & LOCOMOTORSURFACE_RUBBLE) return 3;
		return 0;
	case LOCOMOTORSURFACE_WATER:
	case LOCOMOTORSURFACE_CLIFF:
	case LOCOMOTORSURFACE_DEEP_WATER:
		return 0;
	case LOCOMOTORSURFACE_GROUND | LOCOMOTORSURFACE_CLIFF:
		return 1;
	case LOCOMOTORSURFACE_WATER | LOCOMOTORSURFACE_DEEP_WATER:
		return 4;
	case LOCOMOTORSURFACE_GROUND | LOCOMOTORSURFACE_WATER | LOCOMOTORSURFACE_DEEP_WATER:
		return 2;
	case LOCOMOTORSURFACE_GROUND | LOCOMOTORSURFACE_WATER | LOCOMOTORSURFACE_CLIFF | LOCOMOTORSURFACE_DEEP_WATER:
		return -1;
	default:
		return -666;
	}
}

bool PathfindZoneManager::joins(const ZoneInfo &a, const ZoneInfo &b, int profile, int kind, bool terrainVariant) const
{
	// the profile filter (RW 0x938085): a zone with bit 17 (profile bit 1) or bit 18 (profile bit 2) is blocked and joins nothing
	if (((profile & 2) && (a.bit17 || b.bit17)) || ((profile & 4) && (a.bit18 || b.bit18)))
	{
		return false;
	}
	if (!layerCompatible(a.layer, a.conn, b.layer, b.conn))
	{
		return false;
	}
	int ta = a.type, tb = b.type;
	if (terrainVariant)
	{
		if (ta == PathfindCell::CELL_OBSTACLE) ta = PathfindCell::CELL_CLEAR;
		if (tb == PathfindCell::CELL_OBSTACLE) tb = PathfindCell::CELL_CLEAR;
	}
	if (kind == 0)
	{
		return ta == tb;
	}
	auto inSet = [&](const ZoneInfo &z, int t) {
		switch (kind)
		{
		case 1: return t == 0 || t == 2;
		case 2: return t == 0 || t == 1 || t == 7;
		case 3: return t == 0 || t == 3;
		case 4: return t == 1 || t == 7;
		case 5: return t == 2;
		case 6: return t == 0 || t == 3 || (t == 4 && z.bit22);
		default: return false;
		}
	};
	return inSet(a, ta) && inSet(b, tb);
}

const std::vector<zoneStorageType> &PathfindZoneManager::table(int profile, int kind, bool terrainVariant) const
{
	const int key = (profile * 8 + kind) * 2 + (terrainVariant ? 1 : 0);
	auto it = m_tables.find(key);
	if (it != m_tables.end())
	{
		return it->second;
	}
	std::vector<zoneStorageType> parent(m_zones.size());
	std::iota(parent.begin(), parent.end(), (zoneStorageType)0);
	for (const auto &pair : m_adjacent)
	{
		if (joins(m_zones[pair.first], m_zones[pair.second], profile, kind, terrainVariant))
		{
			const zoneStorageType ra = findRoot(parent, pair.first), rb = findRoot(parent, pair.second);
			if (ra != rb)
			{
				// lane QPATH-1: RW 0x938B3B, the union: the lower root's parent becomes the higher root, so a class's root is its highest zone id.
				// QuickDoesPathExist (RW 0x6F5BB0) looks the terrain zone of that root up, so the root has to be retail's
				if (ra < rb) parent[ra] = rb; else parent[rb] = ra;
			}
		}
	}
	for (size_t z = 0; z < parent.size(); ++z)
	{
		parent[z] = findRoot(parent, (zoneStorageType)z);
	}
	return m_tables.emplace(key, std::move(parent)).first->second;
}

zoneStorageType PathfindZoneManager::getEffectiveZone(const PathfindMovement &mv, bool terrainVariant, zoneStorageType zone) const
{
	if (zone >= m_zones.size())
	{
		return 0;
	}
	if (mv.surf & LOCOMOTORSURFACE_AIR)
	{
		return 1; // air is all zone 1
	}
	const int kind = kindOf(mv);
	if (kind < 0)
	{
		return kind == -1 ? 1 : 0;
	}
	if (zone == UNINITIALIZED_ZONE)
	{
		return 0;
	}
	const int e = (mv.i8 >= 0 ? mv.i8 + 1 : 0) + (mv.b4 ? 1 : 0) + (mv.b5 ? 2 : 0);
	const int profile = 2 * e + (terrainVariant ? 1 : 0);
	return table(profile, kind, terrainVariant)[zone];
}

zoneStorageType PathfindZoneManager::getTerrainZone(zoneStorageType zone) const
{
	// lane QPATH-1. TARGET RW 0x938939 (BFME2 0x931FD4, decomp PathfinderRva00531FD4.cpp, tier A): the find (RW 0x938430) in the union table at zone
	// manager + 0x1B9F4, the slot after the 8 x 7 movement tables (RW 0x93894B: (count * 7 + kind + 0x15E1) * 0x14). Only the zone update fills it
	// (RW 0x93A530's last pass, and RW 0x938E42 -> 0x938DBF in a full rebuild): two adjacent zones join when their descriptors (RW 0x937AFB) agree on the
	// layer (bits 3 .. 8, mask 0x1F8) and both types are CLEAR (0) or OBSTACLE (4). No movement, no profile filter. The union is RW 0x938B3B's (the
	// highest id is the root)
	if (zone >= m_zones.size() || zone == UNINITIALIZED_ZONE)
	{
		return 0; // as getEffectiveZone (the port keeps zone 0 for "no zone")
	}
	const int key = -1; // the movement tables' keys are >= 0
	auto it = m_tables.find(key);
	if (it == m_tables.end())
	{
		std::vector<zoneStorageType> parent(m_zones.size());
		std::iota(parent.begin(), parent.end(), (zoneStorageType)0);
		auto terrainType = [](const ZoneInfo &z) { return z.type == PathfindCell::CELL_CLEAR || z.type == PathfindCell::CELL_OBSTACLE; };
		for (const auto &pair : m_adjacent)
		{
			const ZoneInfo &a = m_zones[pair.first], &b = m_zones[pair.second];
			if (a.layer != b.layer || !terrainType(a) || !terrainType(b))
			{
				continue;
			}
			const zoneStorageType ra = findRoot(parent, pair.first), rb = findRoot(parent, pair.second);
			if (ra != rb)
			{
				if (ra < rb) parent[ra] = rb; else parent[rb] = ra;
			}
		}
		for (size_t z = 0; z < parent.size(); ++z)
		{
			parent[z] = findRoot(parent, (zoneStorageType)z);
		}
		it = m_tables.emplace(key, std::move(parent)).first;
	}
	return it->second[zone];
}

bool PathfindZoneManager::zonesJoin(const PathfindMovement &mv, zoneStorageType a, zoneStorageType b) const
{
	// lane PATHPERF-1. TARGET RW 0x938240 (BFME2 0x5318DB, decomp Rva002E99F9Sub460::rva005318DB, tier A): the movement's byte 0 bit 3 (AIR) -> true; the kind
	// (RW 0x937B9F) -1 -> true, other negative -> false; else the profile filter (RW 0x931720 of both zones), CouldBeInEquivSet of both and InEquivSet of the pair,
	// with the count of the movement (no +1: the non-terrain variant). INFERENCE (S-162): that is the port's pair test `joins` with the profile getEffectiveZone uses
	if (mv.surf & LOCOMOTORSURFACE_AIR)
	{
		return true;
	}
	const int kind = kindOf(mv);
	if (kind < 0)
	{
		return kind == -1;
	}
	if (a >= m_zones.size() || b >= m_zones.size() || a == UNINITIALIZED_ZONE || b == UNINITIALIZED_ZONE)
	{
		return false;
	}
	const int e = (mv.i8 >= 0 ? mv.i8 + 1 : 0) + (mv.b4 ? 1 : 0) + (mv.b5 ? 2 : 0);
	return joins(m_zones[a], m_zones[b], 2 * e, kind, false);
}

void PathfindZoneManager::clearPassableFlags()
{
	for (Block &b : m_blocks) b.passable = false;
}

void PathfindZoneManager::setAllPassable()
{
	for (Block &b : m_blocks) b.passable = true;
}

void PathfindZoneManager::setPassable(int cellX, int cellY, bool passable)
{
	const int bx = cellX / m_blockSize, by = cellY / m_blockSize;
	if (bx < 0 || bx >= m_zoneBlockExtent.x || by < 0 || by >= m_zoneBlockExtent.y)
	{
		return;
	}
	blockAt(bx, by).passable = passable;
}

bool PathfindZoneManager::isPassable(int cellX, int cellY) const
{
	// RW 0x937E77: false outside the grid
	if (cellX < 0 || cellY < 0)
	{
		return false;
	}
	const int bx = cellX / m_blockSize, by = cellY / m_blockSize;
	if (bx >= m_zoneBlockExtent.x || by >= m_zoneBlockExtent.y)
	{
		return false;
	}
	return m_blocks[(size_t)bx * (size_t)m_zoneBlockExtent.y + (size_t)by].passable;
}
