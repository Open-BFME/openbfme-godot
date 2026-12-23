// OpenBFME unit tests. GPL-3.0.
// Units of one side go around each other in Enhanced (SimulationProfile::Uber, GameLogic/AI/AIPathfindAvoid.cpp and AIMoveAvoid.cpp). In Original they pass
// through each other, as in retail (RW 0x66E2CB ignores everything but an enemy).

#include "doctest.h"

#include "CombatTestUtil.h"

#include "GameLogic/AI/AIGroup.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Module/AIUpdate.h"

#include <string>
#include <vector>

namespace
{
const char *kUnits =
	"Locomotor TestBargeLoco\n Surfaces = GROUND\n TurnTime = 1000\n TurnTimeDamaged = 1000\n Acceleration = 100\n Braking = 100\n"
	" MinTurnSpeed = 0%\n ZAxisBehavior = NO_Z_MOTIVE_FORCE\n Appearance = FOUR_WHEELS\n StickToGround = Yes\n CloseEnoughDist = 2\nEnd\n"
	"Object TestBarge\n KindOf = MACHINE LARGE_RECTANGLE_PATHFIND SELECTABLE\n Body = ActiveBody BodyTag\n  MaxHealth = 100\n End\n"
	" Behavior = AIUpdateInterface AITag\n End\n Geometry = BOX\n GeometryMajorRadius = 60\n GeometryMinorRadius = 20\n GeometryHeight = 20\n"
	" LocomotorSet\n  Locomotor = TestBargeLoco\n  Condition = SET_NORMAL\n  Speed = 60\n End\nEnd\n"
	"Object TestWalker\n KindOf = CAVALRY SELECTABLE\n Body = ActiveBody BodyTag\n  MaxHealth = 100\n End\n"
	" Behavior = AIUpdateInterface AITag\n End\n Geometry = CYLINDER\n GeometryMajorRadius = 10\n GeometryMinorRadius = 10\n GeometryHeight = 20\n"
	" LocomotorSet\n  Locomotor = TestBargeLoco\n  Condition = SET_NORMAL\n  Speed = 60\n End\nEnd\n";

struct Order
{
	const char *unit;
	float x, y, toX, toY;
	bool moves = true;
};

struct Passed
{
	int shared = 0;       ///< the cells more than one unit stood on, summed over the frames
	int arrivedFrame = -1; ///< every unit idle at its goal
};

Passed run(SimulationProfile profile, const std::vector<Order> &orders, bool wall = false, int frames = 600)
{
	combattest::CombatWorld w;
	w.logic->setSimulationProfile(profile);
	const std::string error = w.w.load(kUnits);
	REQUIRE_MESSAGE(error.empty(), error);
	w.buildMap();
	Pathfinder &pf = w.logic->aiWorld()->pathfinder();
	for (int y = 0; wall && y < 100; ++y)
	{
		if (y < 47 || y > 52)
		{
			pf.getCell(LAYER_GROUND, 50, y)->setType(PathfindCell::CELL_IMPASSABLE); // a wall across the map with a gap of six cells
		}
	}
	std::vector<Object *> units;
	for (const Order &o : orders)
	{
		units.push_back(w.unit(o.unit, 'A', 500.0f + o.x, 500.0f + o.y));
	}
	for (size_t i = 0; i < orders.size(); ++i)
	{
		if (orders[i].moves)
		{
			AIGroup group(*w.logic, { units[i]->getID() });
			group.planningMoveToPosition(Coord3D{ 500.0f + orders[i].toX, 500.0f + orders[i].toY, 0.0f }, false, CMD_FROM_PLAYER);
		}
	}
	Passed r;
	for (int f = 0; f < frames; ++f)
	{
		w.frames(1);
		for (int x = 0; x < 100; ++x)
		{
			for (int y = 0; y < 100; ++y)
			{
				const PathfindCell *c = pf.cellAt(x, y);
				const PathfindOccupant *first = c ? c->occupants(OCC_POSITION) : nullptr;
				r.shared += first && first->next ? 1 : 0;
			}
		}
		bool there = true;
		for (size_t i = 0; i < orders.size(); ++i)
		{
			Coord3D p = *units[i]->getPosition();
			p.x -= 500.0f;
			p.y -= 500.0f;
			const float dx = p.x - (orders[i].moves ? orders[i].toX : orders[i].x), dy = p.y - (orders[i].moves ? orders[i].toY : orders[i].y);
			there = there && dx * dx + dy * dy < 1600.0f && units[i]->getAIUpdateInterface()->isIdle();
		}
		if (there)
		{
			r.arrivedFrame = f;
			break;
		}
	}
	return r;
}

void both(const std::vector<Order> &orders, bool wall, int sharedOriginal, int arrivedOriginal, int sharedEnhanced, int arrivedEnhanced)
{
	const Passed o = run(SimulationProfile::Faithful, orders, wall), e = run(SimulationProfile::Uber, orders, wall);
	CHECK(o.shared == sharedOriginal);
	CHECK(o.arrivedFrame == arrivedOriginal);
	CHECK(e.shared == sharedEnhanced);
	CHECK(e.arrivedFrame == arrivedEnhanced);
}

const bool kStands = false;
} // namespace

TEST_CASE("enhanced go around: a unit goes around one that stands in its way")
{
	both({ { "TestWalker", -200, 0, 200, 0 }, { "TestWalker", 0, 0, 0, 0, kStands } }, false, 0, 37, 0, 37);
	both({ { "TestBarge", -300, 0, 300, 0 }, { "TestBarge", 0, 0, 0, 0, kStands } }, false, 250, 58, 0, 71);
}

TEST_CASE("enhanced go around: units that meet head on both give way")
{
	both({ { "TestWalker", -200, 0, 200, 0 }, { "TestWalker", 200, 0, -200, 0 } }, false, 4, 39, 0, 51);
	both({ { "TestBarge", -300, 0, 300, 0 }, { "TestBarge", 300, 0, -300, 0 } }, false, 260, 55, 0, 68);
}

TEST_CASE("enhanced go around: units whose ways cross do not run into each other")
{
	both({ { "TestWalker", -200, 0, 200, 0 }, { "TestWalker", 0, -200, 0, 200 } }, false, 0, 37, 0, 38);
	both({ { "TestBarge", -300, 0, 300, 0 }, { "TestBarge", 0, -300, 0, 300 } }, false, 182, 55, 0, 73);
	both({ { "TestBarge", -300, 0, 300, 0 }, { "TestBarge", 300, 0, -300, 0 }, { "TestBarge", 0, -300, 0, 300 }, { "TestBarge", 0, 300, 0, -300 } }, false, 511, 55, 0, 104);
}

TEST_CASE("enhanced go around: two groups that meet in a gap both get through")
{
	std::vector<Order> orders;
	for (int i = 0; i < 6; ++i)
	{
		const float x = 200.0f + 30.0f * (float)(i / 3), y = -40.0f + 40.0f * (float)(i % 3);
		orders.push_back({ "TestWalker", -x, y, x, y });
		orders.push_back({ "TestWalker", x, y, -x, y });
	}
	both(orders, true, 98, 51, 0, 170);
	both({ { "TestBarge", -300, 0, 300, 0 }, { "TestBarge", 300, 0, -300, 0 } }, true, 260, 55, 0, 89);
}

TEST_CASE("enhanced go around: a group's units take the places in the order they stand")
{
	// three walkers in a row walk along it: the first in the list stands behind, so it does not get a place beyond the others (without the trades the second and the third stand the other way round)
	combattest::CombatWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	const std::string error = w.w.load(kUnits);
	REQUIRE_MESSAGE(error.empty(), error);
	w.buildMap();
	std::vector<ObjectID> ids;
	std::vector<Object *> units;
	for (float x : { 200.0f, 240.0f, 280.0f })
	{
		units.push_back(w.unit("TestWalker", 'A', x, 500.0f));
		ids.push_back(units.back()->getID());
	}
	AIGroup group(*w.logic, ids);
	group.planningMoveToPosition(Coord3D{ 700.0f, 500.0f, 0.0f }, false, CMD_FROM_PLAYER);
	w.frames(100);
	const auto cellX = [&](int i) { return (int)(units[(size_t)i]->getPosition()->x / 10.0f); };
	const auto cellY = [&](int i) { return (int)(units[(size_t)i]->getPosition()->y / 10.0f); };
	CHECK(cellX(0) == 70);
	CHECK(cellX(1) == 70);
	CHECK(cellX(2) == 72);
	CHECK(cellY(0) == 50);
	CHECK(cellY(1) == 52);
	CHECK(cellY(2) == 50);
	CHECK(units[0]->getAIUpdateInterface()->isIdle());
	CHECK(units[1]->getAIUpdateInterface()->isIdle());
	CHECK(units[2]->getAIUpdateInterface()->isIdle());
}
