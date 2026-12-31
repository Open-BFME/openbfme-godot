// OpenBFME unit tests. GPL-3.0.
// Exact RotWK path search, rectangle rasterisation, reservation, and melee step-back facts.

#include "doctest.h"
#include "PathfindTestUtil.h"

#include "GameLogic/AI/AIPathfindRect.h"
#include "GameLogic/SimMath.h"

#include <memory>
#include <utility>
#include <vector>

using namespace pathtest;

namespace
{
class AiTestObject : public TestObject
{
public:
	bool getAILocomotorInfo(PathfindLocomotorInfo &out) const override
	{
		out.validSurfaces = LOCOMOTORSURFACE_GROUND;
		return true;
	}
};

class FilledHorde : public AiTestObject
{
public:
	int members = 3;
	int slots = 6;
	bool hordeFill(int &count, int &slotCount) const override
	{
		count = members;
		slotCount = slots;
		return true;
	}
};

size_t countOccupants(const Pathfinder &pathfinder, PathfindOccupantKind kind)
{
	size_t count = 0;
	for (int x = 0; x < pathfinder.getExtent()->x + 1; ++x)
	{
		for (int y = 0; y < pathfinder.getExtent()->y + 1; ++y)
		{
			const PathfindCell *cell = pathfinder.cellAt(x, y);
			for (const PathfindOccupant *node = cell->occupants(kind); node; node = node->next)
			{
				++count;
			}
		}
	}
	return count;
}
} // namespace

TEST_CASE("accuracy pathfind rect: exact row fill and degenerate rectangles (RW 0x6E8190, 0x6ECC06)")
{
	std::vector<std::pair<int, int>> cells;
	CHECK(PathfindRect::rectangle(10, 10, 4, 2, 0.0f, [&](int x, int y) {
		cells.emplace_back(x, y);
		return 0;
	}) == 0);
	CHECK((cells == std::vector<std::pair<int, int>>{ { 8, 9 }, { 9, 9 }, { 10, 9 }, { 11, 9 }, { 8, 10 }, { 9, 10 }, { 10, 10 }, { 11, 10 } }));

	cells.clear();
	CHECK(PathfindRect::rectangle(50, 50, 20, 6, SimMath::mulf32(3.0f, 0.5235988f), [&](int x, int y) {
		cells.emplace_back(x, y);
		return 0;
	}) == 0);
	CHECK(cells.size() == 147);
	CHECK((cells.front() == std::pair<int, int>{ 47, 40 }));
	CHECK((cells.back() == std::pair<int, int>{ 53, 60 }));

	cells.clear();
	CHECK(PathfindRect::rectangle(50, 50, 5, 1, 0.0f, [&](int x, int y) {
		cells.emplace_back(x, y);
		return 0;
	}) == -1);
	CHECK(cells.empty());
}

TEST_CASE("accuracy pathfind search: the retail simple path reaches the exact goal cell or returns no path (RW 0x6F74D0)")
{
	SyntheticTerrain terrain(20, 10);
	TestWorld world;
	AiTestObject unit;
	unit.id = 3;
	unit.mobile = true;
	unit.pos = Coord3D{ 5.0f, 5.0f, 0.0f };
	world.objects[unit.id] = &unit;
	Pathfinder pathfinder(testConfig(), &world);
	pathfinder.newMap(terrain);

	const Coord3D from{ 5.0f, 5.0f, 0.0f };
	const Coord3D goal{ 55.0f, 5.0f, 0.0f };
	std::unique_ptr<Path> path(pathfinder.findSimplePath(&unit, groundLoco(), from, goal));
	REQUIRE(path != nullptr);
	CHECK(path->nodeCount() == 6);
	CHECK(path->getFirstNode()->getPosition()->x == 5.0f);
	CHECK(path->getFirstNode()->getPosition()->y == 5.0f);
	CHECK(path->getLastNode()->getPosition()->x == 55.0f);
	CHECK(path->getLastNode()->getPosition()->y == 5.0f);
	CHECK(pathfinder.pool().freeCount() == testConfig().cellInfoPoolSize);

	const Coord3D offGrid{ 205.0f, 5.0f, 0.0f };
	CHECK(pathfinder.findSimplePath(&unit, groundLoco(), from, offGrid) == nullptr);
	CHECK(pathfinder.pool().freeCount() == testConfig().cellInfoPoolSize);
}

TEST_CASE("accuracy pathfind reservations: update, move, remove, and scale a horde rectangle by fill (RW 0x8E231B)")
{
	SyntheticTerrain terrain(100, 100);
	TestWorld world;
	Pathfinder pathfinder(testConfig(), &world);
	pathfinder.newMap(terrain);
	AiTestObject unit;
	unit.id = 3;
	unit.mobile = true;
	unit.pos = Coord3D{ 35.0f, 35.0f, 0.0f };
	unit.geometry.type = PATHFIND_GEOMETRY_SPHERE;
	unit.geometry.majorRadius = 5.0f;
	world.objects[unit.id] = &unit;

	REQUIRE(pathfinder.updatePos(unit));
	CHECK(pathfinder.cellAt(3, 3)->hasOccupants(OCC_POSITION));
	CHECK_FALSE(pathfinder.cellAt(4, 3)->hasOccupants(OCC_POSITION));
	unit.pos = Coord3D{ 45.0f, 35.0f, 0.0f };
	REQUIRE(pathfinder.updatePos(unit));
	CHECK_FALSE(pathfinder.cellAt(3, 3)->hasOccupants(OCC_POSITION));
	CHECK(pathfinder.cellAt(4, 3)->hasOccupants(OCC_POSITION));
	pathfinder.removePos(unit);
	CHECK_FALSE(pathfinder.cellAt(4, 3)->hasOccupants(OCC_POSITION));

	FilledHorde horde;
	horde.id = 4;
	horde.mobile = true;
	horde.pos = Coord3D{ 505.0f, 505.0f, 0.0f };
	horde.angle = SimMath::mulf32(3.0f, 0.5235988f);
	horde.kinds = { PK_HORDE, PK_LARGE_RECTANGLE_PATHFIND };
	horde.geometry.type = PATHFIND_GEOMETRY_BOX;
	horde.geometry.majorRadius = 100.0f;
	horde.geometry.minorRadius = 30.0f;
	world.objects[horde.id] = &horde;
	REQUIRE(pathfinder.updatePos(horde));
	CHECK(countOccupants(pathfinder, OCC_HORDE_POSITION) == 60);
	CHECK(pathfinder.cellAt(50, 50)->hasOccupants(OCC_HORDE_POSITION));
	CHECK_FALSE(pathfinder.cellAt(50, 60)->hasOccupants(OCC_HORDE_POSITION));
	pathfinder.removePos(horde);
	CHECK(countOccupants(pathfinder, OCC_HORDE_POSITION) == 0);
}

TEST_CASE("accuracy melee pathfinding: step back to the first reachable point plus the stand-back margin (RW 0x745D27)")
{
	SyntheticTerrain terrain(70, 30);
	TestWorld world;
	AiTestObject unit;
	unit.id = 3;
	unit.mobile = true;
	unit.pos = Coord3D{ 55.0f, 155.0f, 0.0f };
	unit.geometry.type = PATHFIND_GEOMETRY_SPHERE;
	unit.geometry.majorRadius = 5.0f;
	world.objects[unit.id] = &unit;
	PathfindConfig config = testConfig();
	// The synthetic map has no pathfind queue to set a logical extent; skip the destination adjustment rings and pin the step-back calculation.
	config.adjustToPossibleLimit = 0;
	config.adjustDestinationLimit = 0;
	Pathfinder pathfinder(config, &world);
	pathfinder.newMap(terrain);

	Coord3D tooNear{ 65.0f, 155.0f, 0.0f };
	CHECK_FALSE(pathfinder.stepBackToReachable(unit, groundLoco(), &tooNear));
	CHECK(tooNear.x == 65.0f);
	CHECK(tooNear.y == 155.0f);
	Coord3D far{ 605.0f, 155.0f, 0.0f };
	REQUIRE(pathfinder.stepBackToReachable(unit, groundLoco(), &far));
	CHECK(far.x == 85.0f);
	CHECK(far.y == 155.0f);
}
