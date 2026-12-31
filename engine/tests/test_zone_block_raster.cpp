// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "GameLogic/AI/AIPathfind.h"

TEST_CASE("Zone raster keeps the exact labels of partial blocks and a late class mismatch")
{
	PathfindCell cells[15];
	PathfindGridView grid{ cells, 3, {} };
	const PathfindRegion bounds{ { 0, 0 }, { 4, 2 } };
	PathfindZoneManager zones;
	zones.setBlockSize(2);
	zones.allocateBlocks(bounds);
	auto labels = [&]() {
		std::vector<int> result;
		for (const auto &cell : cells) result.push_back(cell.getZone());
		return result;
	};
	zones.calculateZones(grid, bounds);
	CHECK(labels() == std::vector<int>{ 1, 1, 2, 1, 1, 2, 3, 3, 4, 3, 3, 4, 5, 5, 6 });
	zones.setPassable(0, 0, false);
	grid.at(1, 1).setType(PathfindCell::CELL_WATER);
	zones.markCellDirty(1, 1);
	zones.updateDirty(grid, bounds);
	CHECK_FALSE(zones.isPassable(0, 0));
	CHECK(labels() == std::vector<int>{ 1, 1, 3, 1, 2, 3, 4, 4, 5, 4, 4, 5, 6, 6, 7 });
	CHECK(zones.getTerrainZone(1) == 7);
	CHECK(zones.getTerrainZone(2) == 2);
	grid.at(1, 1).setType(PathfindCell::CELL_CLEAR);
	zones.markCellDirty(1, 1);
	zones.updateDirty(grid, bounds);
	CHECK(zones.getTerrainZone(1) == 6);
	CHECK(zones.zoneCount() == 7u);
}

TEST_CASE("Zone raster keeps raised links on clear cells only and removes obsolete links")
{
	PathfindCell cells[8], raised[2];
	PathfindGridView grid{ cells, 2, { { LAYER_TOP, raised, 2 } } };
	const PathfindRegion bounds{ { 0, 0 }, { 3, 1 } };
	PathfindZoneManager zones;
	zones.setBlockSize(2);
	zones.allocateBlocks(bounds);
	for (auto &cell : cells) cell.setConnectLayer(LAYER_TOP);
	for (int i = 4; i < 8; ++i) cells[i].setType(PathfindCell::CELL_WALL_EDGE);
	zones.calculateZones(grid, bounds);
	CHECK(raised[0].getZone() == 3);
	CHECK(raised[1].getZone() == 3);
	CHECK(zones.interactsWithRaisedLayer(0, 0));
	CHECK_FALSE(zones.interactsWithRaisedLayer(2, 0));
	for (auto &cell : cells) cell.setConnectLayer(LAYER_GROUND);
	zones.markDirty(bounds);
	zones.updateDirty(grid, bounds);
	CHECK_FALSE(zones.interactsWithRaisedLayer(0, 0));
}
