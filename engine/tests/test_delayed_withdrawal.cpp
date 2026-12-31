// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "MoveTestUtil.h"
#include "GameLogic/AI/AIMove.h"
#include "GameLogic/GameLogic.h"

#include <cmath>
#include <vector>

using namespace movetest;

namespace
{
int countPaths(MoveWorld &w, const AIMover &mover, int frames)
{
	int count = 0;
	unsigned last = mover.pathTimestamp();
	for (int i = 0; i < frames; ++i)
	{
		w.frames(1);
		const unsigned stamp = mover.pathTimestamp();
		if (stamp && stamp != last) ++count;
		last = stamp;
	}
	return count;
}
} // namespace

TEST_CASE("formation withdrawal: a late opening only resumes a live Enhanced order")
{
	enum class Order { Continue, Stop, Replace, Sealed, Original };
	for (const auto order : {Order::Continue, Order::Stop, Order::Replace, Order::Sealed, Order::Original})
	{
		CAPTURE(order);
		MoveWorld w;
		w.logic->setSimulationProfile(order == Order::Original ? SimulationProfile::Faithful : SimulationProfile::Uber);
		w.buildMap();
		Object *rank = w.spawn("Horde", 205, 505);
		std::vector<Object *> centre;
		for (int y = 5; y < 1000; y += 20)
		{
			auto *guard = w.spawn("Walker", 505, y, 0.0f, w.teamOf("Bob"));
			if (y >= 405 && y <= 605) centre.push_back(guard);
		}
		w.frames(10);
		auto *ai = w.aiOf(rank);
		ai->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
		// Reach the partial endpoint and exhaust the original single retry.
		const int first = countPaths(w, ai->mover(), 50);
		const float endpoint = order == Order::Original ? 454.999939f : 475.0f;
		REQUIRE(rank->getPosition()->x == endpoint);
		CHECK(ai->isMoving() == (order != Order::Original));
		if (order == Order::Stop) ai->aiIdle(CMD_FROM_PLAYER);
		if (order == Order::Replace) ai->aiMoveToPosition({205, 505, 0}, CMD_FROM_PLAYER);
		if (order != Order::Sealed)
			for (auto *guard : centre) w.logic->destroyObject(guard);

		const int total = first + countPaths(w, ai->mover(), 70);
		if (order == Order::Sealed) CHECK(total == 6); // initial search and five retries
		if (order == Order::Original) CHECK(total == 1);
		const int expected = order == Order::Continue ? 805 : order == Order::Replace ? 205 : order == Order::Original ? 455 : 475;
		CHECK_FALSE(ai->isMoving());
		CHECK(std::lround(rank->getPosition()->x) == expected);
		CHECK(std::lround(rank->getPosition()->y) == 505);
	}
}

TEST_CASE("formation withdrawal: a continuous cliff cannot clear like a line of defenders")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	for (int y = 0; y < 100; ++y) w.terrain.cliff.insert({50, y});
	w.buildMap();
	auto *rank = w.spawn("Horde", 205, 505);
	w.frames(10);
	auto *ai = w.aiOf(rank);
	ai->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
	const int paths = countPaths(w, ai->mover(), 100);
	CHECK(paths == 2);
	CHECK_FALSE(ai->isMoving());
	CHECK(std::lround(rank->getPosition()->x) == 485);
	CHECK(std::lround(rank->getPosition()->y) == 565);
}
