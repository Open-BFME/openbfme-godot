// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "MoveTestUtil.h"
#include "GameLogic/AI/AIMove.h"
#include "GameLogic/AI/AIWorld.h"

#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/PartitionManager.h"

#include <cmath>
#include <memory>
#include <vector>

using namespace movetest;

TEST_CASE("formation withdrawal: a rear contact cannot brake a marching rank")
{
	for (const auto profile : {SimulationProfile::Faithful, SimulationProfile::Uber})
	{
		CAPTURE(profile);
		for (const bool ahead : {false, true})
		{
			CAPTURE(ahead);
			MoveWorld w;
			w.logic->setSimulationProfile(profile);
			w.buildMap();
			Object *rank = w.spawn("Horde", 255, 505);
			w.frames(8);
			auto *ai = w.aiOf(rank);
			ai->aiMoveToPosition({855, 505, 0}, CMD_FROM_PLAYER);
			w.frames(3);
			REQUIRE(ai->isMoving());
			REQUIRE_FALSE(ai->mover().isBlocked());
			// The formation envelopes touch. Its members have room to leave.
			Object *enemy = w.spawn("Horde", 185, 505, 3.14159265f, w.teamOf("Bob"));
			Coord3D p = *rank->getPosition();
			p.x += ahead ? 55.0f : -55.0f;
			enemy->setPosition(&p);
			ai->mover().onCollide(w.aiOf(enemy)->adapter());
			const bool blocked = ahead || profile == SimulationProfile::Faithful;
			CHECK(ai->mover().isBlocked() == blocked);
			CHECK(ai->mover().blockedFrames() == (blocked ? 1 : 0));
		}
	}
}

TEST_CASE("formation withdrawal: an open file between enemy ranks leads out of the pocket")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	auto *rank = w.spawn("Horde", 305, 505);
	auto *team = w.teamOf("Bob");
	// Two files on the flanks and three guards behind. The centre is
	// clear, but their occupied cells touch the search's outside columns.
	for (int i = -1; i <= 1; ++i)
	{
		w.spawn("Walker", 305 + 20 * i, 485, 0.0f, team);
		w.spawn("Walker", 305 + 20 * i, 525, 0.0f, team);
		w.spawn("Walker", 265, 505 + 20 * i, 0.0f, team);
	}
	w.frames(9);
	auto *ai = w.aiOf(rank);
	const Coord3D goal{825, 505, 0};
	bool partial = false;
	std::unique_ptr<Path> route(w.ai->pathfinder().findPath(&ai->adapter(), ai->locomotorInfo(), rank->getPosition(), &goal, &partial));
	REQUIRE(route != nullptr);
	REQUIRE(route->getLastNode() != nullptr);
	CHECK_FALSE(partial);
	CHECK(route->getLastNode()->getPosition()->x == goal.x);
	CHECK(route->getLastNode()->getPosition()->y == goal.y);
}

TEST_CASE("formation withdrawal: a free shoulder beside a tight enemy line")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	auto *rank = w.spawn("Horde", 205, 505);
	auto *team = w.teamOf("Bob");
	auto *left = w.spawn("Walker", 510, 514, 0.0f, team);
	auto *right = w.spawn("Walker", 510, 496, 0.0f, team);
	auto *front = w.spawn("Walker", 515, 505, 0.0f, team);
	w.frames(9);
	w.aiOf(rank)->aiMoveToPosition({855, 505, 0}, CMD_FROM_PLAYER);
	w.frames(3);
	REQUIRE(w.aiOf(rank)->isMoving());
	auto *member = w.membersOf(rank).front();
	auto *ai = w.aiOf(member);
	Coord3D start{505, 505, 0}, goal{785, 505, 0};
	member->setPosition(&start);
	w.logic->partition().update();
	ai->hordeMemberMoveTo(goal);
	ai->hordeMemberUpdate();
	const Coord3D p = *member->getPosition();
	// The only exit goes diagonally back past the right shoulder.
	CHECK(std::lround(p.x) == 499);
	CHECK(std::lround(p.y) == 496);
	CHECK(left->getPosition()->x == 510.0f);
	CHECK(right->getPosition()->x == 510.0f);
	CHECK(front->getPosition()->x == 515.0f);
}

TEST_CASE("formation withdrawal: retry a partial march when the gap opens")
{
	for (bool opens : {true, false})
	{
		CAPTURE(opens);
		MoveWorld w;
		w.logic->setSimulationProfile(SimulationProfile::Uber);
		w.buildMap();
		Object *rank = w.spawn("Horde", 205, 505);
		std::vector<Object *> centre;
		for (int y = 5; y < 1000; y += 20)
		{
			auto *g = w.spawn("Walker", 505, y, 0.0f, w.teamOf("Bob"));
			if (y >= 405 && y <= 605) centre.push_back(g);
		}
		w.frames(10);
		auto *ai = w.aiOf(rank);
		ai->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
		w.frames(4);
		Path *route = ai->mover().path();
		REQUIRE(route != nullptr);
		REQUIRE(route->getLastNode() != nullptr);
		REQUIRE(route->getLastNode()->getPosition()->x == 475.0f);
		if (opens)
			for (auto *guard : centre) w.logic->destroyObject(guard);
		w.frames(96);
		CHECK_FALSE(ai->isMoving());
		CHECK(std::lround(rank->getPosition()->x) == (opens ? 805 : 475));
		CHECK(std::lround(rank->getPosition()->y) == 505);
	}
}
