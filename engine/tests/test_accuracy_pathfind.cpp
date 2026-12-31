// OpenBFME unit tests. GPL-3.0.
// Exact RotWK path search, rectangle rasterisation, reservation, and melee slot facts.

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

class FixedMeleeRange : public PathfindAttackRange
{
public:
	explicit FixedMeleeRange(Coord3D centre, float reach) : m_centre(centre), m_reach(reach) {}
	bool inRangeFrom(const Coord3D &from, float extra) const override
	{
		const float dx = from.x - m_centre.x, dy = from.y - m_centre.y;
		return dx * dx + dy * dy + extra * extra <= m_reach * m_reach;
	}
	bool inRangeFromTo(const Coord3D &from, const Coord3D &victimPos, float extra) const override
	{
		const float dx = from.x - victimPos.x, dy = from.y - victimPos.y;
		return dx * dx + dy * dy + extra * extra <= m_reach * m_reach;
	}

private:
	Coord3D m_centre;
	float m_reach;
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

TEST_CASE("accuracy pathfind search: a simple path honors the mover's ignored obstacle (RW 0x6F74D0)")
{
	SyntheticTerrain terrain(20, 10);
	TestWorld world;
	AiTestObject unit;
	unit.id = 3;
	unit.mobile = true;
	unit.pos = Coord3D{ 35.0f, 5.0f, 0.0f };
	world.objects[unit.id] = &unit;
	TestObject obstacle;
	obstacle.id = 4;
	obstacle.structure = true;
	obstacle.pos = Coord3D{ 35.0f, 5.0f, 0.0f };
	obstacle.geometry.type = PATHFIND_GEOMETRY_BOX;
	obstacle.geometry.majorRadius = 5.0f;
	obstacle.geometry.minorRadius = 5.0f;
	world.objects[obstacle.id] = &obstacle;
	std::vector<PathfindObject *> initialObjects{ &obstacle };
	Pathfinder pathfinder(testConfig(), &world);
	pathfinder.newMap(terrain, &initialObjects);
	const Coord3D from{ 35.0f, 5.0f, 0.0f };
	const Coord3D goal{ 55.0f, 5.0f, 0.0f };
	std::unique_ptr<Path> blocked(pathfinder.findSimplePath(&unit, groundLoco(), from, goal));
	CHECK(blocked == nullptr);
	pathfinder.setIgnoreObstacleID(obstacle.id);
	std::unique_ptr<Path> path(pathfinder.findSimplePath(&unit, groundLoco(), from, goal));
	REQUIRE(path != nullptr);
	CHECK(path->nodeCount() == 3);
	CHECK(path->getFirstNode()->getPosition()->x == 35.0f);
	CHECK(path->getLastNode()->getPosition()->x == 55.0f);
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

TEST_CASE("accuracy pathfind reservations: a ground unit in the initial map list reserves its position cell (RW 0x8E26B7)")
{
	SyntheticTerrain terrain(20, 10);
	TestWorld world;
	AiTestObject unit;
	unit.id = 3;
	unit.mobile = true;
	unit.stationary = true;
	unit.pos = Coord3D{ 35.0f, 35.0f, 0.0f };
	world.objects[unit.id] = &unit;
	std::vector<PathfindObject *> initialObjects{ &unit };
	Pathfinder pathfinder(testConfig(), &world);
	pathfinder.newMap(terrain, &initialObjects);
	CHECK(countOccupants(pathfinder, OCC_POSITION) == 1);
	CHECK(pathfinder.cellAt(3, 3)->hasOccupants(OCC_POSITION));
	CHECK_FALSE(pathfinder.updatePos(unit));
}

TEST_CASE("accuracy melee slots: an already reachable free cell is retained exactly (RW 0x6F37B3)")
{
	SyntheticTerrain terrain(30, 30);
	TestWorld world;
	AiTestObject unit;
	unit.id = 3;
	unit.mobile = true;
	unit.pos = Coord3D{ 195.0f, 155.0f, 0.0f };
	world.objects[unit.id] = &unit;
	AiTestObject target;
	target.id = 5;
	target.mobile = true;
	target.team = 1;
	target.pos = Coord3D{ 205.0f, 155.0f, 0.0f };
	world.objects[target.id] = &target;
	Pathfinder pathfinder(testConfig(), &world);
	pathfinder.newMap(terrain);

	Coord3D destination = target.pos;
	REQUIRE(pathfinder.findMeleeEngagementLocation(unit, groundLoco(), target, FixedMeleeRange(target.pos, 15.0f), &destination));
	CHECK(destination.x == 195.0f);
	CHECK(destination.y == 155.0f);
	CHECK(destination.z == 0.0f);
}
