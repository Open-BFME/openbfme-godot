// OpenBFME. GPL-3.0. Both editions, Enhanced only.
#include "doctest.h"

#include "MoveTestUtil.h"
#include "GameLogic/AI/AIGroup.h"
#include "GameLogic/AI/AIWorld.h"

TEST_CASE("enhanced gather: one player move keeps the middle battalion on the clicked cell")
{
	movetest::MoveWorld w(200, 200);
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	auto *west = w.spawn("Horde", 305, 805);
	auto *middle = w.spawn("Horde", 405, 1005);
	auto *east = w.spawn("Horde", 605, 1205);
	auto *other = w.spawn("Horde", 305, 1355);
	w.frames(4);
	auto &world = *w.logic->aiWorld();
	auto &pf = world.pathfinder();
	const Coord3D dest{ 1005, 1005, 0 };
	bool occupied = false;
	SUBCASE("fresh move") {}
	SUBCASE("repeat near the previous destination")
	{
		pf.updateGoalAngle(world.adapterFor(*middle), &dest, 0.0f, LAYER_GROUND);
	}
	SUBCASE("an unselected battalion already reserved the spot")
	{
		pf.updateGoalAngle(world.adapterFor(*other), &dest, 0.0f, LAYER_GROUND);
		occupied = true;
	}
	AIGroup group(*w.logic, { west->getID(), middle->getID(), east->getID() });
	group.planningMoveToPosition(dest, false, CMD_FROM_PLAYER);
	Coord3D reserved{};
	if (occupied)
	{
		REQUIRE(pf.goalPosition(world.adapterFor(*other), &reserved));
		CHECK(reserved.x == dest.x);
		CHECK(reserved.y == dest.y);
		for (auto *member : w.membersOf(other))
		{
			CHECK(pf.goalRegistered(member->getID()));
		}
		const Coord3D goal = w.aiOf(middle)->machineGoalPosition();
		CHECK_FALSE((goal.x == dest.x && goal.y == dest.y));
		return;
	}
	const Coord3D goal = w.aiOf(middle)->machineGoalPosition();
	CHECK(goal.x == dest.x);
	CHECK(goal.y == dest.y);
	REQUIRE(pf.goalPosition(world.adapterFor(*middle), &reserved));
	CHECK(reserved.x == dest.x);
	CHECK(reserved.y == dest.y);
	for (auto *member : w.membersOf(middle))
	{
		CHECK(pf.goalRegistered(member->getID()));
	}
	w.frames(180);
	CHECK(w.aiOf(middle)->isIdle());
	CHECK(middle->getPosition()->x == dest.x);
	CHECK(middle->getPosition()->y == dest.y);
}

TEST_CASE("enhanced gather: a short regroup keeps parallel ranks even with an individual unit in the selection")
{
	movetest::MoveWorld w(200, 200);
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	auto *left = w.spawn("Horde", 925, 955);
	auto *right = w.spawn("Horde", 1085, 1055);
	auto *single = w.spawn("Walker", 1005, 705);
	w.frames(5);
	const int player = w.playerIndex("Alice");
	w.select(player, { left, right, single });
	w.moveTo(player, 1005, 1005);
	w.frames(1);
	for (auto *horde : { left, right })
	{
		CHECK(w.aiOf(horde)->stateMachine().haveGoalAngle());
		CHECK(w.aiOf(horde)->stateMachine().goalAngle() == 0.0f);
	}
	CHECK_FALSE(w.aiOf(single)->stateMachine().haveGoalAngle());
}
