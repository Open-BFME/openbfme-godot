// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "MoveTestUtil.h"
#include "GameLogic/AI/AIMove.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/SimMath.h"

#include <cmath>
#include <memory>

using namespace movetest;

TEST_CASE("formation obstacle: the middle files can turn around a nearby rotated building")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.spawn("Block", 505, 505, 0.6f);
	Object *rank = w.spawn("Horde", 440, 505);
	w.buildMap();
	w.frames(8);
	const auto members = w.membersOf(rank);
	REQUIRE(members.size() == 15);
	auto *contain = w.hordeOf(rank);
	w.aiOf(rank)->aiMoveToPosition({664, 505, 0}, CMD_FROM_PLAYER);

	int lost = 0, blocked = 0;
	for (int tick = 1; tick <= 65; ++tick)
	{
		w.frames(1);
		for (auto *soldier : members)
		{
			const auto *ai = w.aiOf(soldier);
			const auto &p = *soldier->getPosition();
			if (tick > 4 && !w.ai->pathfinder().validMovementPosition(&ai->adapter(), ai->locomotorInfo(), LAYER_GROUND, &p)) ++blocked;
			// After the leader clears the building, nobody should still be at its near face.
			if (tick == 36 && p.x < 550) ++lost;
		}
	}
	CHECK(lost == 0);
	CHECK(blocked == 0);
	for (Object *m : members)
	{
		const auto home = contain->getMemberFormationPosition(m);
		CHECK(std::lround(m->getPosition()->x) == std::lround(home.x));
		CHECK(std::lround(m->getPosition()->y) == std::lround(home.y));
	}
}

TEST_CASE("formation obstacle: a failed path cannot turn a distant slot into one stride")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	// An unbroken wall between the soldier and its rank.
	for (int y = 20; y < 1000; y += 60) w.spawn("Block", 485, y);
	w.buildMap();
	Object *rank = w.spawn("Horde", 685, 505);
	w.frames(9);
	const auto members = w.membersOf(rank);
	REQUIRE(members.size() == 15);
	auto *soldier = members[0];
	auto *ai = w.aiOf(soldier);
	const Coord3D start{437, 506, 0};
	soldier->setPosition(&start);
	w.logic->partition().update();
	auto &pf = w.ai->pathfinder();
	const Coord3D home{595, 506, 0};
	REQUIRE(pf.validMovementPosition(&ai->adapter(), ai->locomotorInfo(), LAYER_GROUND, &start));
	REQUIRE(pf.isLineBlocked(&ai->adapter(), ai->locomotorInfo().validSurfaces, LAYER_GROUND, start, home));
	ai->hordeMemberMoveTo(home);
	std::unique_ptr<Path> route(ai->mover().pathReachingGoal(start));
	REQUIRE(route == nullptr);
	int jumped = 0, blocked = 0;
	Coord3D previous = start;
	for (int i = 0; i < 12; ++i)
	{
		ai->hordeMemberMoveTo(home);
		ai->hordeMemberUpdate();
		const auto p = *soldier->getPosition();
		// The fixture's maximum stride is eleven units. Round the float displacement to map units.
		const auto distance = SimMath::length2d(SimMath::subf32(p.x, previous.x), SimMath::subf32(p.y, previous.y));
		if (std::lround(distance) > 11) ++jumped;
		if (!pf.validMovementPosition(&ai->adapter(), ai->locomotorInfo(), LAYER_GROUND, &p)) ++blocked;
		previous = p;
	}
	CHECK(jumped == 0);
	CHECK(blocked == 0);
}
