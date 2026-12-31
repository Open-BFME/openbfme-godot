// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "MoveTestUtil.h"
#include "GameLogic/AI/AIMove.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/SimMath.h"

using namespace movetest;

TEST_CASE("straggler clearance: defenders block the whole stride during a march and after the leader stops")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	auto *rank = w.spawn("Horde", 205, 505);
	auto *enemy = w.spawn("Walker", 515, 505, 0.0f, w.teamOf("Bob"));
	w.frames(9);
	auto *leader = w.aiOf(rank);
	auto *ai = w.aiOf(w.membersOf(rank).front());
	const Coord3D start{505, 505, 0}, goal{565, 505, 0};
	for (bool marching : {false, true})
	{
		CAPTURE(marching);
		if (marching)
		{
			leader->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
			w.frames(3);
		}
		REQUIRE(leader->isMoving() == marching);
		for (int ticks : {0, 74, 75, 76})
		{
			CAPTURE(ticks);
			ai->mover().clearBlocked();
			for (int i = 0; i < ticks; ++i) ai->mover().countBlockedFrame();
			Coord3D step = *enemy->getPosition();
			CHECK(ai->stepBesideModels(start, goal, step));
			// For two radius-eight models the first clear turn is 1.2 radians.
			CHECK(step.x == SimMath::addf32(start.x, SimMath::mulf32(10.0f, SimMath::cosf32(-1.2f))));
			CHECK(step.y == SimMath::addf32(start.y, SimMath::mulf32(10.0f, SimMath::sinf32(-1.2f))));
			CHECK(ai->mover().blockedFrames() == 0);
		}
	}
}

TEST_CASE("straggler clearance: wait inside a ring of enemies and return to the same slot when a gap opens")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	auto *rank = w.spawn("Horde", 705, 505);
	w.frames(9);
	auto *soldier = w.membersOf(rank).front();
	const Coord3D home = w.hordeOf(rank)->getMemberFormationPosition(soldier);
	const Coord3D start{home.x - 200, home.y, home.z};
	soldier->setPosition(&start);
	auto *team = w.teamOf("Bob");
	auto *front = w.spawn("Walker", start.x + 10, start.y, 0.0f, team);
	w.spawn("Walker", start.x - 10, start.y, 0.0f, team);
	for (int x : {-5, 5})
		for (int y : {-9, 9})
			w.spawn("Walker", start.x + x, start.y + y, 0.0f, team);
	w.logic->partition().update();
	w.hordeOf(rank)->markDirty();
	for (int tick = 0; tick < 90; ++tick)
	{
		CAPTURE(tick);
		w.frames(1);
		REQUIRE(soldier->getPosition()->x == start.x);
		REQUIRE(soldier->getPosition()->y == start.y);
	}
	CHECK(w.aiOf(soldier)->mover().blockedFrames() == 26);
	// The remaining two shoulders are nine units off the centre line.
	w.logic->destroyObject(front);
	w.frames(40);
	CHECK(soldier->getPosition()->x == home.x);
	CHECK(soldier->getPosition()->y == home.y);
	CHECK(w.aiOf(soldier)->mover().blockedFrames() == 0);
}
