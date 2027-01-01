// OpenBFME unit tests. GPL-3.0.
// Every unit of an order gets a place of its own in Enhanced (SimulationProfile::Uber, GameLogic/AI/AIPathfindSpread.cpp). Original keeps retail's search of
// MaxCellsAdjustDestination cells (RW 0x6FE456), after which the units that found nothing stop on the clicked point (RW 0x94DF97).

#include "doctest.h"

#include "CombatTestUtil.h"
#include "PathfindTestUtil.h"

#include "GameLogic/AI/AIGroup.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Module/AIUpdate.h"

#include <set>
#include <string>
#include <utility>
#include <vector>

namespace
{
class AiTestObject : public pathtest::TestObject
{
public:
	std::uint32_t surfaces = LOCOMOTORSURFACE_GROUND;
	bool getAILocomotorInfo(PathfindLocomotorInfo &out) const override
	{
		out.validSurfaces = surfaces;
		return true;
	}
};

struct Stopped
{
	int places = 0;      ///< the different points the units stopped at
	int sharedGoals = 0; ///< cells two or more units reserved as their goal
	int sharedCells = 0; ///< cells two or more stopped units stand on
	bool idle = true;
};

int shared(Pathfinder &pf, PathfindOccupantKind kind)
{
	int n = 0;
	for (int x = 0; x < 100; ++x)
	{
		for (int y = 0; y < 100; ++y)
		{
			const PathfindCell *c = pf.cellAt(x, y);
			const PathfindOccupant *first = c ? c->occupants(kind) : nullptr;
			n += first && first->next ? 1 : 0;
		}
	}
	return n;
}

// eight barges of 200 x 60 units (20 x 6 cells) in two columns, sent to one point
Stopped send(SimulationProfile profile)
{
	combattest::CombatWorld w;
	w.logic->setSimulationProfile(profile);
	const std::string error = w.w.load("Locomotor TestBargeLoco\n Surfaces = GROUND\n TurnTime = 1000\n TurnTimeDamaged = 1000\n Acceleration = 100\n Braking = 100\n"
		" MinTurnSpeed = 0%\n ZAxisBehavior = NO_Z_MOTIVE_FORCE\n Appearance = FOUR_WHEELS\n StickToGround = Yes\n CloseEnoughDist = 2\nEnd\n"
		"Object TestBarge\n KindOf = MACHINE LARGE_RECTANGLE_PATHFIND SELECTABLE\n Body = ActiveBody BodyTag\n  MaxHealth = 100\n End\n"
		" Behavior = AIUpdateInterface AITag\n End\n Geometry = BOX\n GeometryMajorRadius = 100\n GeometryMinorRadius = 30\n GeometryHeight = 20\n"
		" LocomotorSet\n  Locomotor = TestBargeLoco\n  Condition = SET_NORMAL\n  Speed = 60\n End\nEnd\n");
	REQUIRE_MESSAGE(error.empty(), error);
	w.buildMap();
	std::vector<Object *> units;
	for (int i = 0; i < 8; ++i)
	{
		units.push_back(w.unit("TestBarge", 'A', i % 2 ? 630.0f : 370.0f, 150.0f + 75.0f * (float)(i / 2)));
	}
	std::vector<ObjectID> ids;
	for (Object *o : units)
	{
		ids.push_back(o->getID());
	}
	AIGroup group(*w.logic, ids);
	group.planningMoveToPosition(Coord3D{ 500.0f, 650.0f, 0.0f }, false, CMD_FROM_PLAYER);
	Stopped r;
	Pathfinder &pf = w.logic->aiWorld()->pathfinder();
	r.sharedGoals = shared(pf, OCC_GROUND_GOAL);
	w.frames(900);
	r.sharedCells = shared(pf, OCC_POSITION);
	std::set<std::pair<long, long>> places;
	for (Object *o : units)
	{
		places.insert({ (long)o->getPosition()->x / 10, (long)o->getPosition()->y / 10 });
		r.idle = r.idle && o->getAIUpdateInterface()->isIdle();
	}
	r.places = (int)places.size();
	return r;
}
} // namespace

TEST_CASE("enhanced own destination: eight barges sent to one point stop beside each other; in Original they stack, as retail's search allows")
{
	const Stopped original = send(SimulationProfile::Faithful);
	CHECK(original.idle);
	CHECK(original.places == 5); // Original's ported closest-cell occupancy test sends more barges to distinct cells
	CHECK(original.sharedCells == 310);
	const Stopped enhanced = send(SimulationProfile::Uber);
	CHECK(enhanced.idle);
	CHECK(enhanced.places == 8);
	CHECK(enhanced.sharedGoals == 0);
	CHECK(enhanced.sharedCells == 0);
}

TEST_CASE("enhanced own destination: a point the terrain refuses keeps retail's search, one taken by other units is searched further")
{
	pathtest::SyntheticTerrain terrain(100, 100);
	for (int x = 30; x < 70; ++x)
	{
		for (int y = 30; y < 70; ++y)
		{
			terrain.cliff.insert({ x, y });
		}
	}
	pathtest::TestWorld world;
	Pathfinder pf(pathtest::testConfig(), &world);
	pf.newMap(terrain);
	pf.setUberLimits(true);
	AiTestObject unit;
	unit.id = 3;
	unit.pos = Coord3D{ 55.0f, 55.0f, 0.0f };
	unit.mobile = true;
	unit.geometry.type = PATHFIND_GEOMETRY_SPHERE;
	unit.geometry.majorRadius = 5.0f;
	world.objects[3] = &unit;
	Coord3D dest{ 505.0f, 505.0f, 0.0f }; // 20 cells inside the cliff: MaxCellsAdjustDestination 400 reaches 10
	CHECK_FALSE(pf.adjustDestinationForOrder(unit, pathtest::groundLoco(), &dest));
	CHECK(dest.x == 505.0f);

	// another unit's goal as large as the search: a 26 x 26 cell unit at (155, 155)
	AiTestObject wide;
	wide.id = 4;
	wide.pos = Coord3D{ 155.0f, 155.0f, 0.0f };
	wide.mobile = true;
	wide.kinds = { PK_LARGE_RECTANGLE_PATHFIND };
	wide.geometry.type = PATHFIND_GEOMETRY_BOX;
	wide.geometry.majorRadius = wide.geometry.minorRadius = 128.0f; // 26 cells
	world.objects[4] = &wide;
	pf.updateGoal(wide, &wide.pos, LAYER_GROUND);
	Coord3D taken{ 155.0f, 155.0f, 0.0f };
	CHECK(pf.adjustDestinationForOrder(unit, pathtest::groundLoco(), &taken));
	CHECK(taken.x == 285.0f); // cells 2 .. 27 are the other's
	CHECK(taken.y == 155.0f);
	// not an order: a unit that corrects its own place (AIMove, the melee back-off) does not run 13 cells away in a press
	Coord3D own{ 155.0f, 155.0f, 0.0f };
	CHECK_FALSE(pf.adjustDestination(unit, pathtest::groundLoco(), &own));
	CHECK(own.x == 155.0f);
	pf.setUberLimits(false);
	Coord3D retail{ 155.0f, 155.0f, 0.0f };
	CHECK_FALSE(pf.adjustDestinationForOrder(unit, pathtest::groundLoco(), &retail));
}

TEST_CASE("enhanced own destination: a point the unit cannot stand on or reach keeps retail's search")
{
	// deep water west of x = 400, land east of it with a plateau (cells 52 .. 87) behind a ring of cliffs two cells wide
	pathtest::SyntheticTerrain terrain(100, 100);
	terrain.water.push_back({ 0.0f, 0.0f, 400.0f, 1000.0f, 50.0f });
	for (int x = 50; x < 90; ++x)
	{
		for (int y = 30; y < 70; ++y)
		{
			if (x < 52 || x >= 88 || y < 32 || y >= 68)
			{
				terrain.cliff.insert({ x, y });
			}
		}
	}
	pathtest::TestWorld world;
	Pathfinder pf(pathtest::testConfig(), &world);
	pf.newMap(terrain);
	pf.setUberLimits(true);
	AiTestObject unit;
	unit.id = 3;
	unit.mobile = true;
	unit.geometry.type = PATHFIND_GEOMETRY_SPHERE;
	unit.geometry.majorRadius = 5.0f;
	world.objects[3] = &unit;
	AiTestObject ship;
	ship.id = 4;
	ship.pos = Coord3D{ 155.0f, 105.0f, 0.0f };
	ship.mobile = true;
	ship.surfaces = LOCOMOTORSURFACE_WATER | LOCOMOTORSURFACE_DEEP_WATER;
	ship.kinds = { PK_LARGE_RECTANGLE_PATHFIND };
	ship.geometry.type = PATHFIND_GEOMETRY_BOX;
	ship.geometry.majorRadius = 30.0f;
	ship.geometry.minorRadius = 10.0f;
	world.objects[4] = &ship;
	PathfindLocomotorInfo sails;
	sails.validSurfaces = LOCOMOTORSURFACE_WATER | LOCOMOTORSURFACE_DEEP_WATER;

	// each point lies more than 10 cells from the nearest place the unit could take: retail's search reaches 10, the wide one 50
	Coord3D land{ 605.0f, 105.0f, 0.0f };
	CHECK_FALSE(pf.adjustDestinationForOrder(ship, sails, &land));
	CHECK(land.x == 605.0f);
	unit.pos = Coord3D{ 455.0f, 105.0f, 0.0f };
	Coord3D sea{ 195.0f, 105.0f, 0.0f };
	CHECK_FALSE(pf.adjustDestinationForOrder(unit, pathtest::groundLoco(), &sea));
	CHECK(sea.x == 195.0f);
	AiTestObject wide; // it holds the middle of the plateau, 26 x 26 cells; the rest is free
	wide.id = 5;
	wide.pos = Coord3D{ 705.0f, 505.0f, 0.0f };
	wide.mobile = true;
	wide.kinds = { PK_LARGE_RECTANGLE_PATHFIND };
	wide.geometry.type = PATHFIND_GEOMETRY_BOX;
	wide.geometry.majorRadius = wide.geometry.minorRadius = 128.0f;
	world.objects[5] = &wide;
	pf.updateGoal(wide, &wide.pos, LAYER_GROUND);
	Coord3D plateau{ 705.0f, 505.0f, 0.0f };
	CHECK_FALSE(pf.adjustDestinationForOrder(unit, pathtest::groundLoco(), &plateau));
	CHECK(plateau.x == 705.0f);
	// the places themselves are good ones for a unit that belongs there
	Coord3D water{ 195.0f, 105.0f, 0.0f };
	CHECK(pf.adjustDestinationForOrder(ship, sails, &water));
	unit.pos = Coord3D{ 535.0f, 505.0f, 0.0f };
	CHECK(pf.adjustDestinationForOrder(unit, pathtest::groundLoco(), &plateau));
}

TEST_CASE("enhanced own destination: the cell a large unit stands on is tested as it will be reserved, at the heading the unit has")
{
	PathfindObjectID shipId = 4;
	SUBCASE("an indexed unit") {}
	SUBCASE("a unit whose id lies beyond the unit index") { shipId = (1u << 20) + 4u; } // Pathfinder::kUnitIndexMax
	pathtest::SyntheticTerrain terrain(100, 100);
	pathtest::TestWorld world;
	Pathfinder pf(pathtest::testConfig(), &world);
	pf.newMap(terrain);
	pf.setUberLimits(true);
	AiTestObject ship; // 20 x 4 cells, along x
	ship.id = shipId;
	ship.pos = Coord3D{ 505.0f, 505.0f, 0.0f };
	ship.mobile = true;
	ship.kinds = { PK_LARGE_RECTANGLE_PATHFIND };
	ship.geometry.type = PATHFIND_GEOMETRY_BOX;
	ship.geometry.majorRadius = 100.0f;
	ship.geometry.minorRadius = 20.0f;
	world.objects[shipId] = &ship;
	pf.updatePos(ship);
	AiTestObject other; // its place lies under the bow, clear of the ship once that has turned along y
	other.id = 5;
	other.pos = Coord3D{ 565.0f, 505.0f, 0.0f };
	other.mobile = true;
	other.geometry.type = PATHFIND_GEOMETRY_SPHERE;
	other.geometry.majorRadius = 5.0f;
	world.objects[5] = &other;
	pf.updateGoal(other, &other.pos, LAYER_GROUND);

	const float north = 1.5707964f;
	Coord3D dest = ship.pos;
	CHECK(pf.adjustDestinationForOrder(ship, pathtest::groundLoco(), &dest, nullptr, &north));
	pf.updateGoalAngle(ship, &dest, north, LAYER_GROUND);
	CHECK(shared(pf, OCC_GROUND_GOAL) == 0);
	CHECK(pf.goalAngle(shipId) == 1.5707964f);
}
