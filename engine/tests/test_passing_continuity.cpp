// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "MoveTestUtil.h"
#include "GameLogic/AI/AIMove.h"
#include "GameLogic/AI/AIWorld.h"

#include <cmath>

using namespace movetest;

TEST_CASE("friendly passage: a small bend keeps opposing ranks in the files already open")
{
	for (int scene : {-2, -1, 1, 2})
	{
		CAPTURE(scene);
		const float side = scene < 0 ? -1.0f : 1.0f;
		const bool exchange = std::abs(scene) == 1;
		MoveWorld w;
		w.logic->setSimulationProfile(SimulationProfile::Uber);
		w.buildMap();
		const float y = 505.0f + side * 20.0f;
		Object *a = w.spawn("Horde", 205, 505);
		Object *b = w.spawn("Horde", 805, exchange ? y - side * 7.0f : y, 3.14159265f);
		w.frames(9);
		const auto left = w.membersOf(a), right = w.membersOf(b);
		REQUIRE(left.size() == 15);
		REQUIRE(right.size() == 15);
		w.aiOf(a)->aiMoveToPosition({845, 505, 0}, CMD_FROM_PLAYER);
		w.aiOf(b)->aiMoveToPosition({165, y, 0}, CMD_FROM_PLAYER);
		w.frames(28);
		for (int tick = 0; tick < 5; ++tick)
		{
			CAPTURE(tick);
			w.frames(1);
			// Isolate a two-unit course correction from pathfinder goal rounding.
			// At 18 units the old targets flipped from an exchange to a side pass.
			Coord3D p = *b->getPosition();
			p.y = 505.0f + side * (tick % 2 ? 19.0f : 17.0f);
			b->setPosition(&p);
			w.hordeOf(a)->runMemberPass();
			w.hordeOf(b)->runMemberPass();
			for (int i : {0, 5, 10})
			{
				const float one = w.aiOf(left[i])->mover().goalPosition().y;
				const float two = w.aiOf(right[i])->mover().goalPosition().y;
				// The centre files are 12 units apart when interleaved, 52
				// when the battalions have already opened an outside pass.
				const int expected = exchange ? 12 : scene < 0 ? -52 : 52;
				CHECK(std::lround(two - one) == expected);
			}
		}
	}
}
