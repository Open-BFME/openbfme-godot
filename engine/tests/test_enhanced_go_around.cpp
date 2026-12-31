// OpenBFME unit tests. GPL-3.0.
// Units of one side go around each other in Enhanced (SimulationProfile::Uber, GameLogic/AI/AIPathfindAvoid.cpp and AIMoveAvoid.cpp). In Original they pass
// through each other, as in retail (RW 0x66E2CB ignores everything but an enemy).

#include "doctest.h"

#include "CombatTestUtil.h"

#include "GameLogic/AI/AIGroup.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Module/AIUpdate.h"

#include <algorithm>
#include <cmath>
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
	"Object TestShip\n KindOf = MACHINE SHIP LARGE_RECTANGLE_PATHFIND SELECTABLE\n Body = ActiveBody BodyTag\n  MaxHealth = 100\n End\n"
	" Behavior = AIUpdateInterface AITag\n End\n Geometry = BOX\n GeometryMajorRadius = 60\n GeometryMinorRadius = 20\n GeometryHeight = 20\n"
	" LocomotorSet\n  Locomotor = TestBargeLoco\n  Condition = SET_NORMAL\n  Speed = 60\n End\nEnd\n"
	"Object TestBlock\n KindOf = HORDE LARGE_RECTANGLE_PATHFIND SELECTABLE\n Body = ActiveBody BodyTag\n  MaxHealth = 100\n End\n"
	" Behavior = AIUpdateInterface AITag\n End\n Geometry = BOX\n GeometryMajorRadius = 60\n GeometryMinorRadius = 20\n GeometryHeight = 20\n"
	" LocomotorSet\n  Locomotor = TestBargeLoco\n  Condition = SET_NORMAL\n  Speed = 60\n End\nEnd\n"
	"Object TestWalker\n KindOf = CAVALRY SELECTABLE\n Body = ActiveBody BodyTag\n  MaxHealth = 100\n End\n"
	" Behavior = AIUpdateInterface AITag\n End\n Geometry = CYLINDER\n GeometryMajorRadius = 10\n GeometryMinorRadius = 10\n GeometryHeight = 20\n"
	" LocomotorSet\n  Locomotor = TestBargeLoco\n  Condition = SET_NORMAL\n  Speed = 60\n End\nEnd\n"
	"Object TestMumak\n KindOf = MONSTER PATH_THROUGH_INFANTRY SELECTABLE\n CrusherLevel = 4\n Body = ActiveBody BodyTag\n  MaxHealth = 100\n End\n"
	" Behavior = AIUpdateInterface AITag\n End\n Geometry = CYLINDER\n GeometryMajorRadius = 40\n GeometryMinorRadius = 40\n GeometryHeight = 20\n"
	" LocomotorSet\n  Locomotor = TestBargeLoco\n  Condition = SET_NORMAL\n  Speed = 60\n End\nEnd\n"
	"Object TestGiant\n KindOf = MONSTER PATH_THROUGH_INFANTRY SELECTABLE\n CrusherLevel = 2\n Body = ActiveBody BodyTag\n  MaxHealth = 100\n End\n"
	" Behavior = AIUpdateInterface AITag\n End\n Geometry = CYLINDER\n GeometryMajorRadius = 40\n GeometryMinorRadius = 40\n GeometryHeight = 20\n"
	" LocomotorSet\n  Locomotor = TestBargeLoco\n  Condition = SET_NORMAL\n  Speed = 60\n End\nEnd\n"
	"Object TestSoldier\n KindOf = INFANTRY SELECTABLE\n Body = ActiveBody BodyTag\n  MaxHealth = 100\n End\n"
	" Behavior = AIUpdateInterface AITag\n End\n Geometry = CYLINDER\n GeometryMajorRadius = 10\n GeometryMinorRadius = 10\n GeometryHeight = 20\n"
	" LocomotorSet\n  Locomotor = TestBargeLoco\n  Condition = SET_NORMAL\n  Speed = 60\n End\nEnd\n"
	"Object TestTroll\n KindOf = INFANTRY TROLL SELECTABLE\n Body = ActiveBody BodyTag\n  MaxHealth = 100\n End\n"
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

// Original aims 20 units behind a large rectangle's goal when that point is free
// (RW 0x6FD1FE .. 0x6FD29D). Enhanced still targets the ordered point.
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
	both({ { "TestBarge", -300, 0, 300, 0 }, { "TestBarge", 0, 0, 0, 0, kStands } }, false, 238, 54, 0, 71);
}

TEST_CASE("enhanced go around: units that meet head on both give way")
{
	both({ { "TestWalker", -200, 0, 200, 0 }, { "TestWalker", 200, 0, -200, 0 } }, false, 4, 39, 0, 51);
	both({ { "TestBarge", -300, 0, 300, 0 }, { "TestBarge", 300, 0, -300, 0 } }, false, 260, 53, 0, 70);
}

TEST_CASE("enhanced go around: units whose ways cross do not run into each other")
{
	both({ { "TestWalker", -200, 0, 200, 0 }, { "TestWalker", 0, -200, 0, 200 } }, false, 0, 37, 0, 38);
	both({ { "TestBarge", -300, 0, 300, 0 }, { "TestBarge", 0, -300, 0, 300 } }, false, 182, 53, 0, 100);
	// four that hold each other in the middle: after 15 s without getting on they go through
	both({ { "TestBarge", -300, 0, 300, 0 }, { "TestBarge", 300, 0, -300, 0 }, { "TestBarge", 0, -300, 0, 300 }, { "TestBarge", 0, 300, 0, -300 } }, false, 511, 53, 162, 161);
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
	both(orders, true, 98, 51, 0, 233);
	both({ { "TestBarge", -300, 0, 300, 0 }, { "TestBarge", 300, 0, -300, 0 } }, true, 260, 53, 0, 89);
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

TEST_CASE("enhanced go around: a long hull that does not turn never slides sideways")
{
	// four barges cross in the middle and hold each other; a held barge goes along its hull, not along its path
	combattest::CombatWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	const std::string error = w.w.load(kUnits);
	REQUIRE_MESSAGE(error.empty(), error);
	w.buildMap();
	std::vector<Object *> units;
	for (const Coord2D &p : { Coord2D{ -300, 0 }, Coord2D{ 300, 0 }, Coord2D{ 0, -300 }, Coord2D{ 0, 300 }, Coord2D{ -300, 80 }, Coord2D{ 300, -80 } })
	{
		units.push_back(w.unit("TestBarge", 'A', 500.0f + p.x, 500.0f + p.y));
		AIGroup group(*w.logic, { units.back()->getID() });
		group.planningMoveToPosition(Coord3D{ 500.0f - p.x, 500.0f - p.y, 0.0f }, false, CMD_FROM_PLAYER);
	}
	int sideways = 0;
	for (int f = 0; f < 200; ++f)
	{
		std::vector<Coord3D> from;
		std::vector<float> heading;
		for (Object *u : units)
		{
			from.push_back(*u->getPosition());
			heading.push_back(u->getOrientation());
		}
		w.frames(1);
		for (size_t i = 0; i < units.size(); ++i)
		{
			const float x = units[i]->getPosition()->x - from[i].x, y = units[i]->getPosition()->y - from[i].y, a = heading[i];
			const float side = std::fabs(y * std::cos(a) - x * std::sin(a)), way = std::hypot(x, y);
			sideways += units[i]->getOrientation() == a && way > 1.0f && side > 0.5f * way ? 1 : 0;
		}
	}
	CHECK(sideways == 0);
}

namespace
{
/// `count` barges in rows of five are sent to one place together and back; the frame of the second trip after which none moves any more
int lastMove(int count, float spacing, int frames, bool shortcuts)
{
	combattest::CombatWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	const std::string error = w.w.load(kUnits);
	REQUIRE_MESSAGE(error.empty(), error);
	w.buildMap();
	w.logic->aiWorld()->pathfinder().setSearchShortcuts(shortcuts);
	std::vector<Object *> units;
	std::vector<ObjectID> ids;
	for (int i = 0; i < count; ++i)
	{
		units.push_back(w.unit("TestBarge", 'A', 300.0f + spacing * (float)(i % 5), 250.0f + 60.0f * (float)(i / 5)));
		ids.push_back(units.back()->getID());
	}
	int last = 0;
	for (float y : { 700.0f, 300.0f })
	{
		AIGroup group(*w.logic, ids);
		group.planningMoveToPosition(Coord3D{ 500.0f, y, 0.0f }, false, CMD_FROM_PLAYER);
		last = 0;
		for (int f = 0; f < frames; ++f)
		{
			std::vector<Coord3D> from;
			for (Object *u : units)
			{
				from.push_back(*u->getPosition());
			}
			w.frames(1);
			for (size_t i = 0; i < units.size(); ++i)
			{
				last = std::hypot(units[i]->getPosition()->x - from[i].x, units[i]->getPosition()->y - from[i].y) > 0.0f ? f : last;
			}
		}
	}
	return last;
}
} // namespace

TEST_CASE("enhanced go around: a fleet comes to rest")
{
	// Check the return trip with the shared retail rectangle scan and path lookahead.
	// The same last movement frames must hold without pathfinding shortcuts.
	for (bool shortcuts : {false, true})
	{
		CAPTURE(shortcuts);
		CHECK(lastMove(10, 125.0f, 600, shortcuts) == 256);
		CHECK(lastMove(12, 125.0f, 600, shortcuts) == 345);
	}
}

TEST_CASE("enhanced go around: ships that have to turn may lie in each other with half of a hull")
{
	// four ships that swap sides; four siege engines of the same shape and speed wait for each other's room to turn
	const auto four = [](const char *unit) {
		return std::vector<Order>{ { unit, -300, 0, 300, 0 }, { unit, 300, 0, -300, 0 }, { unit, 0, -300, 0, 300 }, { unit, 0, 300, 0, -300 } };
	};
	const Passed ships = run(SimulationProfile::Uber, four("TestShip")), barges = run(SimulationProfile::Uber, four("TestBarge"));
	CHECK(barges.arrivedFrame == 161);
	CHECK(barges.shared == 162);
	CHECK(ships.arrivedFrame == 90);
	CHECK(ships.shared == 596);
}

TEST_CASE("enhanced go around: a horde shifts sideways as in Original, a hull does not")
{
	// a unit gets a new order every third frame, while it still turns to the last one; the steps without a turn that go more than a quarter sideways
	const auto sideways = [](SimulationProfile profile, const char *unit) {
		const int every = 3;
		const float r = 30.0f;
		combattest::CombatWorld w;
		w.logic->setSimulationProfile(profile);
		const std::string error = w.w.load(kUnits);
		REQUIRE_MESSAGE(error.empty(), error);
		w.buildMap();
		Object *u = w.unit(unit, 'A', 500.0f, 500.0f);
		const Coord2D way[4] = { { r, 0 }, { 0, r }, { -r, 0 }, { 0, -r } };
		int n = 0;
		for (int f = 0; f < 200; ++f)
		{
			if (f % every == 0)
			{
				const Coord2D &d = way[(f / every) * 3 % 4];
				AIGroup group(*w.logic, { u->getID() });
				group.planningMoveToPosition(Coord3D{ 500.0f + d.x, 500.0f + d.y, 0.0f }, false, CMD_FROM_PLAYER);
			}
			const Coord3D from = *u->getPosition();
			const float a = u->getOrientation();
			w.frames(1);
			const float x = u->getPosition()->x - from.x, y = u->getPosition()->y - from.y;
			n += u->getOrientation() == a && std::fabs(y * std::cos(a) - x * std::sin(a)) > 0.3f * std::hypot(x, y) + 0.01f ? 1 : 0;
		}
		return n;
	};
	CHECK(sideways(SimulationProfile::Faithful, "TestBlock") == 1);
	CHECK(sideways(SimulationProfile::Uber, "TestBlock") == 2); // 0 while the rule for hulls held for hordes too
	CHECK(sideways(SimulationProfile::Faithful, "TestBarge") == 1);
	CHECK(sideways(SimulationProfile::Uber, "TestBarge") == 0);
}

TEST_CASE("enhanced go around: the archers a mumak carries are not in its way")
{
	// how far a walker gets in 20 frames with an archer on its front. The archer belongs to a horde, the horde rides on the walker
	const auto walked = [](SimulationProfile profile) {
		combattest::CombatWorld w;
		w.logic->setSimulationProfile(profile);
		const std::string error = w.w.load(kUnits);
		REQUIRE_MESSAGE(error.empty(), error);
		w.buildMap();
		Object *walker = w.unit("TestWalker", 'A', 300.0f, 500.0f), *archer = w.unit("TestWalker", 'A', 315.0f, 500.0f), *crew = w.unit("TestBlock", 'A', 100.0f, 100.0f);
		crew->friend_setContainedBy(walker);
		archer->friend_setContainedBy(crew);
		AIGroup group(*w.logic, { walker->getID() });
		group.planningMoveToPosition(Coord3D{ 800.0f, 500.0f, 0.0f }, false, CMD_FROM_PLAYER);
		for (int f = 0; f < 20; ++f)
		{
			w.frames(1);
			Coord3D p = *walker->getPosition();
			p.x += 15.0f;
			archer->setPosition(&p);
		}
		return std::lround(walker->getPosition()->x - 300.0f);
	};
	CHECK(walked(SimulationProfile::Faithful) == 139);
	CHECK(walked(SimulationProfile::Uber) == 139); // 0: it stood still when only units directly on it counted as carried
}

TEST_CASE("enhanced go around: a mumak walks over its own soldiers and riders, not over a troll")
{
	// two that meet head on, neither with its goal where the other starts (it would be sent aside first): how close their centres come, in whole units
	const auto over = [](SimulationProfile profile, const char *one, const char *other) {
		combattest::CombatWorld w;
		w.logic->setSimulationProfile(profile);
		const std::string error = w.w.load(kUnits);
		REQUIRE_MESSAGE(error.empty(), error);
		w.buildMap();
		Object *a = w.unit(one, 'A', 200.0f, 500.0f), *b = w.unit(other, 'A', 800.0f, 500.0f);
		AIGroup first(*w.logic, { a->getID() }), second(*w.logic, { b->getID() });
		first.planningMoveToPosition(Coord3D{ 650.0f, 500.0f, 0.0f }, false, CMD_FROM_PLAYER);
		second.planningMoveToPosition(Coord3D{ 350.0f, 500.0f, 0.0f }, false, CMD_FROM_PLAYER);
		float closest = 1000.0f;
		for (int f = 0; f < 200; ++f)
		{
			w.frames(1);
			const Coord3D p = *a->getPosition(), q = *b->getPosition();
			closest = std::min(closest, std::hypot(p.x - q.x, p.y - q.y));
		}
		return std::lround(closest);
	};
	for (const char *small : { "TestSoldier", "TestWalker", "TestTroll" })
	{
		CAPTURE(small);
		CHECK(over(SimulationProfile::Faithful, "TestMumak", small) == 12);
	}
	CHECK(over(SimulationProfile::Uber, "TestMumak", "TestSoldier") == 12);
	CHECK(over(SimulationProfile::Uber, "TestMumak", "TestWalker") == 12);
	CHECK(over(SimulationProfile::Uber, "TestMumak", "TestTroll") == 68);
	CHECK(over(SimulationProfile::Uber, "TestMumak", "TestMumak") == 81);
	CHECK(over(SimulationProfile::Uber, "TestGiant", "TestSoldier") == 68); // the mumak too without its exception
	// and the other way around
	CHECK(over(SimulationProfile::Uber, "TestSoldier", "TestMumak") == 12);
	CHECK(over(SimulationProfile::Uber, "TestTroll", "TestMumak") == 68);
}

TEST_CASE("enhanced go around: soldiers stay where they are when their own mumak walks over them")
{
	// how far a standing unit ends from its place after a mumak went past
	const auto aside = [](SimulationProfile profile, const char *stands) {
		combattest::CombatWorld w;
		w.logic->setSimulationProfile(profile);
		const std::string error = w.w.load(kUnits);
		REQUIRE_MESSAGE(error.empty(), error);
		w.buildMap();
		Object *mumak = w.unit("TestMumak", 'A', 200.0f, 500.0f), *other = w.unit(stands, 'A', 500.0f, 500.0f);
		AIGroup group(*w.logic, { mumak->getID() });
		group.planningMoveToPosition(Coord3D{ 800.0f, 500.0f, 0.0f }, false, CMD_FROM_PLAYER);
		w.frames(100);
		CHECK(std::lround(mumak->getPosition()->x) == 800);
		return std::lround(std::hypot(other->getPosition()->x - 500.0f, other->getPosition()->y - 500.0f));
	};
	CHECK(aside(SimulationProfile::Faithful, "TestSoldier") == 51);
	CHECK(aside(SimulationProfile::Uber, "TestSoldier") == 0);
	CHECK(aside(SimulationProfile::Uber, "TestWalker") == 0);
	CHECK(aside(SimulationProfile::Uber, "TestTroll") == 51);
}

TEST_CASE("enhanced go around: the way around never leaves the map")
{
	// five barges stand between 20 and 220 above the map's lower edge: too little room for a giant (radius 40) between them and the edge. The way past them below the
	// edge would be the shorter one
	combattest::CombatWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	const std::string error = w.w.load(kUnits);
	REQUIRE_MESSAGE(error.empty(), error);
	w.buildMap();
	Object *giant = w.unit("TestGiant", 'A', 300.0f, 60.0f);
	AIGroup group(*w.logic, { giant->getID() });
	group.planningMoveToPosition(Coord3D{ 700.0f, 60.0f, 0.0f }, false, CMD_FROM_PLAYER);
	w.frames(3); // its path leads straight on: the barges come after it
	for (int i = 0; i < 5; ++i)
	{
		w.unit("TestBarge", 'A', 500.0f, 40.0f + 40.0f * (float)i);
	}
	float lowest = 1000.0f, highest = 0.0f;
	for (int f = 0; f < 200; ++f)
	{
		w.frames(1);
		lowest = std::min(lowest, giant->getPosition()->y);
		highest = std::max(highest, giant->getPosition()->y);
	}
	CHECK(std::lround(lowest) == 60);
	CHECK(std::lround(highest) == 260);
	CHECK(std::lround(giant->getPosition()->x) == 700);
	CHECK(std::lround(giant->getPosition()->y) == 60);
}

TEST_CASE("enhanced go around: a hull that backs up is limited to its speed, not turned around")
{
	// the locomotor's speed is below zero while a hull backs up; the hull goes through the others then (no unit is avoided), which leaves only the hull's own rule
	const auto moved = [](float speed, float dx) {
		combattest::CombatWorld w;
		w.logic->setSimulationProfile(SimulationProfile::Uber);
		const std::string error = w.w.load(kUnits);
		REQUIRE_MESSAGE(error.empty(), error);
		w.buildMap();
		Object *barge = w.unit("TestBarge", 'A', 500.0f, 500.0f);
		w.frames(1);
		AIUpdateInterface *ai = barge->getAIUpdateInterface();
		AIGroup group(*w.logic, { barge->getID() });
		group.planningMoveToPosition(Coord3D{ 800.0f, 500.0f, 0.0f }, false, CMD_FROM_PLAYER);
		w.frames(1);
		const Coord3D from = *barge->getPosition();
		ai->setCanPathThroughUnits(true);
		REQUIRE(ai->locomotor() != nullptr);
		ai->locomotor()->setSpeed(speed);
		ai->mover().moveBesideUnits(0.0f, [&] {
			const Coord3D to{ from.x + dx, from.y, from.z };
			barge->setPosition(&to);
		});
		return barge->getPosition()->x - from.x;
	};
	CHECK(moved(5.0f, 20.0f) == 5.0f);
	CHECK(moved(-5.0f, 20.0f) == 5.0f);  // 0 while the step was turned around
	CHECK(moved(-5.0f, 3.0f) == 3.0f);   // 0: turned around too, though it is within its speed
	CHECK(moved(-5.0f, 0.0f) == 0.0f);   // not a number: divided by the length of no step
}
