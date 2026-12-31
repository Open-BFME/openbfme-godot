// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "MoveTestUtil.h"
#include "GameLogic/Object/PartitionManager.h"

TEST_CASE("enhanced stride clearance: overlapping bodies keep their starting distance and a clear endpoint cannot bypass a blocker")
{
	movetest::MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	w.logic->partition().setRegion(0, 0, 1000, 1000);
	Object *horde = w.spawn("Horde", 205, 505);
	Object *other = w.spawn("Walker", 508, 511);
	w.frames(9);
	const auto members = w.membersOf(horde);
	REQUIRE(members.size() == 15);
	auto *ai = w.aiOf(members.front());
	const Coord3D from{505, 505, 0};
	const auto changed = [&](float x) {
		const Coord3D goal{x, 505, 0};
		Coord3D step = goal;
		return ai->stepBesideModels(from, goal, step);
	};

	// Initial separation squared is 45. The closest approach along
	// either forward stride is 36, above the slip threshold of 31.5.
	// Only the first stride ends closer (40) than it started.
	CHECK(changed(510));
	CHECK_FALSE(changed(511));
	CHECK_FALSE(changed(500)); // moving away

	// Both endpoints are clear. Radius-eight infantry need 8.96 units
	// between centres, so the middle of the step decides the outcome.
	const Coord3D blocked{514, 513, 0}, clear{514, 514, 0};
	other->setPosition(&blocked);
	CHECK(changed(523));
	other->setPosition(&clear);
	CHECK_FALSE(changed(523));
}
