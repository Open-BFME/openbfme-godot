// OpenBFME unit tests. GPL-3.0.
// Both editions. Enhanced move orders must reserve the footprint they searched.

#include "doctest.h"

#include "PathfindTestUtil.h"

TEST_CASE("order footprint: the standing heading survives a same-cell reservation and refresh")
{
	using namespace pathtest;
	SyntheticTerrain terrain(100, 100);
	TestWorld world;
	struct Barge : TestObject
	{
		bool getAILocomotorInfo(PathfindLocomotorInfo &out) const override
		{
			out = pathtest::groundLoco();
			return true;
		}
	} barge;
	TestObject peer;
	barge.id = 1;
	barge.mobile = true;
	barge.pos = { 505.0f, 505.0f, 0.0f };
	barge.kinds = { PK_LARGE_RECTANGLE_PATHFIND };
	barge.geometry.type = PATHFIND_GEOMETRY_BOX;
	barge.geometry.majorRadius = 60.0f;
	barge.geometry.minorRadius = 10.0f;
	peer.id = 2;
	peer.mobile = true;
	peer.diameter = 10.0f;
	peer.pos = { 545.0f, 505.0f, 0.0f };
	world.objects[1] = &barge;
	world.objects[2] = &peer;
	Pathfinder pf(testConfig(), &world);
	pf.newMap(terrain);
	REQUIRE(pf.updatePos(barge));
	const float turn = 1.5707964f;

	SUBCASE("Original still uses the current orientation")
	{
		pf.updateGoalAngle(barge, &barge.pos, turn, LAYER_GROUND);
		CHECK(pf.goalAngle(barge.id) == 0.0f);
		CHECK(pf.cellAt(54, 50)->hasOccupants(OCC_GROUND_GOAL));
	}
	SUBCASE("Enhanced still uses orientation for a new goal without a heading")
	{
		pf.setUberLimits(true);
		barge.angle = turn;
		pf.updateGoal(barge, &barge.pos, LAYER_GROUND);
		CHECK(pf.goalAngle(barge.id) == turn);
		CHECK(pf.cellAt(50, 54)->hasOccupants(OCC_GROUND_GOAL));
	}
	SUBCASE("Enhanced reserves the current rectangle without overlapping the peer")
	{
		pf.setUberLimits(true);
		barge.angle = turn;
		const float east = 0.0f;
		pf.updateGoal(peer, &peer.pos, LAYER_GROUND);
		Coord3D dest = barge.pos;
		REQUIRE(pf.adjustDestinationForOrder(barge, groundLoco(), &dest, nullptr, &east));
		REQUIRE(dest.x == barge.pos.x);
		REQUIRE(dest.y == barge.pos.y);
		pf.updateGoalAngle(barge, &dest, east, LAYER_GROUND);
		auto check = [&]() {
			CHECK(pf.goalAngle(barge.id) == turn);
			const auto *side = pf.cellAt(54, 50)->occupants(OCC_GROUND_GOAL);
			REQUIRE(side != nullptr);
			CHECK(side->owner == peer.id);
			CHECK(side->next == nullptr);
			CHECK(pf.cellAt(50, 54)->hasOccupants(OCC_GROUND_GOAL));
		};
		check();
		pf.updateGoal(barge, &dest, LAYER_GROUND);
		check();
	}
}

TEST_CASE("order footprint: a cliff under the outside rank prevents a wider horde search")
{
	using namespace pathtest;
	struct PassageTerrain : SyntheticTerrain
	{
		using SyntheticTerrain::SyntheticTerrain;
		bool passage = false;
		bool passagePlane(const Coord3D &) const override { return passage; }
	} terrain(100, 100);
	bool cliff = false;
	SUBCASE("passage narrows the footprint even with a cliff beside it")
	{
		terrain.passage = true;
		terrain.cliff.insert({ 53, 50 });
	}
	SUBCASE("clear but occupied") {}
	SUBCASE("outer rank on a cliff")
	{
		cliff = true;
		terrain.cliff.insert({ 53, 50 });
	}
	TestWorld world;
	TestObject horde, wide;
	horde.id = 1;
	horde.mobile = true;
	horde.pos = { 55.0f, 55.0f, 0.0f };
	horde.kinds = { PK_HORDE };
	horde.diameter = 70.0f;
	// Cover the whole local search with a 26 x 26 reservation.
	wide.id = 2;
	wide.mobile = true;
	wide.pos = { 505.0f, 505.0f, 0.0f };
	wide.kinds = { PK_LARGE_RECTANGLE_PATHFIND };
	wide.geometry.type = PATHFIND_GEOMETRY_BOX;
	wide.geometry.majorRadius = wide.geometry.minorRadius = 128.0f;
	world.objects[1] = &horde;
	world.objects[2] = &wide;
	Pathfinder pf(testConfig(), &world);
	pf.newMap(terrain);
	pf.setUberLimits(true);
	// The ordinary ignore-units query still uses the narrow travel footprint.
	REQUIRE(pf.checkDestination(&horde, 50, 50, LAYER_GROUND, 3, true, nullptr, true));
	CHECK(pf.checkDestination(&horde, 50, 50, LAYER_GROUND, 3, true) == !cliff);
	pf.updateGoal(wide, &wide.pos, LAYER_GROUND);
	Coord3D dest = wide.pos;
	CHECK(pf.adjustDestinationForOrder(horde, groundLoco(), &dest) == !cliff);
	if (cliff)
	{
		CHECK(dest.x == wide.pos.x);
		CHECK(dest.y == wide.pos.y);
	}
}
