// OpenBFME unit tests. GPL-3.0.
// Both editions, Enhanced. Skipping known refusals must preserve the first
// nearest legal cell, even as reservations and the requested heading change.

#include "doctest.h"

#include "Common/StateHash.h"
#include "GameLogic/AI/AIPathfindRectangle.h"
#include "GameLogic/SimMath.h"
#include "PathfindTestUtil.h"

#include <vector>

namespace
{
struct Formation : pathtest::TestObject
{
	bool getAILocomotorInfo(PathfindLocomotorInfo &out) const override
	{
		out = pathtest::groundLoco();
		return true;
	}
	int members = 0;
	bool hordeFill(int &count, int &slots) const override
	{
		count = members;
		slots = 15;
		return members != 0;
	}
};

// Compare every row in visit order, including any extra cell on the last
// sloped row. A valid offset list must work at every corner of the window.
bool sameCells(ICoord2D cell, int width, int height, float angle, const std::vector<ICoord2D> &offsets)
{
	size_t i = 0;
	const int result = PathfindRectangle::fill(cell, width, height, angle, [&](int x, int y) {
		if (i == offsets.size()) return 1;
		const auto &p = offsets[i++];
		return (x == cell.x + p.x && y == cell.y + p.y) ? 0 : 1;
	});
	return result == 0 && i == offsets.size();
}
} // namespace

TEST_CASE("enhanced destination search: offsets represent exactly the rotated cells throughout the search window")
{
	using namespace PathfindRectangle;
	std::vector<ICoord2D> offsets;
	for (float angle : { 0.0f, 0.5235988f, -0.5235988f, 1.0471976f })
	{
		CAPTURE(angle);
		REQUIRE(translatedCells({ 150, 151 }, 6, 9, angle, offsets));
		int different = 0;
		for (int x = -kGoalWindow; x <= kGoalWindow; ++x)
		{
			for (int y = -kGoalWindow; y <= kGoalWindow; ++y)
			{
				if (!sameCells({ 150 + x, 151 + y }, 6, 9, angle, offsets)) ++different;
			}
		}
		CHECK(different == 0);
	}
	CHECK_FALSE(translatedCells({ 51, 51 }, 6, 9, 0.0f, offsets));
	CHECK(offsets.empty());
	CHECK_FALSE(translatedCells({ 150, 150 }, 1, 9, 0.0f, offsets));
	CHECK(offsets.empty());
	CHECK_FALSE(translatedCells({ 150, 150 }, 2 * kGoalWindow + 1, 8, 0.0f, offsets));
	CHECK(offsets.empty());
}

TEST_CASE("enhanced destination search: rotated cells agree up to the edge of the translated area")
{
	using namespace PathfindRectangle;
	std::vector<ICoord2D> cells;
	ICoord2D first;
	// Even an axis-aligned 6 by 9 box may not translate to a negative
	// left edge or past the first row. Only the last few cells need fill.
	REQUIRE(translatedCells({51, 51}, 6, 9, 0.0f, cells, &first));
	CHECK(first.x == -48);
	CHECK(first.y == -47);
	CHECK_FALSE(translatedCells({-1, 0}, 6, 9, 0.0f, cells, &first));
	CHECK(cells.empty());
	for (const ICoord2D origin : { ICoord2D{14, 20}, ICoord2D{43, 41}, ICoord2D{50, 50} })
	{
		for (int k = 0; k < 12; ++k)
		{
			const float angle = SimMath::mulf32(SimMath::sseFromInt32(k), 0.5235988f);
			CAPTURE(k);
			CAPTURE(origin.x);
			CAPTURE(origin.y);
			REQUIRE(translatedCells(origin, 6, 9, angle, cells, &first));
			int different = 0;
			for (int x = first.x; x <= kGoalWindow; ++x)
			{
				for (int y = first.y; y <= kGoalWindow; ++y)
				{
					if (!sameCells({ origin.x + x, origin.y + y }, 6, 9, angle, cells)) ++different;
				}
			}
			CHECK(different == 0);
		}
	}
}

TEST_CASE("enhanced destination search: crowded orders match the full spiral for every reservation")
{
	using namespace pathtest;
	SyntheticTerrain terrain(240, 240);
	for (int y = 96; y < 140; ++y) terrain.cliff.insert({ 135, y });
	for (int x = 94; x < 125; ++x) terrain.bit18.insert({ x, 108 });
	TestWorld world;
	Coord3D point{};
	bool collide = false;
	SUBCASE("same cache slot with ignored, enemy and heavy owners")
	{
		point = {1205, 1225, 0};
		collide = true;
	}
	SUBCASE("middle") { point = {1205, 1225, 0}; }
	SUBCASE("low corner") { point = {145, 205, 0}; }
	SUBCASE("high corner") { point = {2275, 2295, 0}; }
	std::vector<Formation> units(48);
	Pathfinder full(testConfig(), &world), fast(testConfig(), &world);
	for (Pathfinder *pf : { &full, &fast })
	{
		pf->newMap(terrain);
		pf->setUberLimits(true);
		pf->setSearchShortcuts(pf == &fast);
	}
	for (int i = 0; i < (int)units.size(); ++i)
	{
		CAPTURE(i);
		Formation &o = units[i];
		o.id = collide ? 64 * i + 1 : i + 1;
		if (collide)
		{
			o.team = i % 5 == 1 ? 1 : 0;
			if (i % 6 == 2) o.kinds.insert(PK_HEAVY_MELEE_HITTER);
			if (i % 4 == 3) o.ignored = units[i - 1].id;
		}
		o.mobile = true;
		o.computer = i % 2 != 0;
		o.pos = { 145.0f, 155.0f, 0.0f };
		o.geometry.majorRadius = 30.0f;
		o.geometry.minorRadius = 45.0f;
		if (i % 4 != 3)
		{
			// A horde would reserve through its members. Use real rectangle
			// reservations for the blockers and a depleted horde as a seeker.
			if (i % 4 == 2) o.kinds.insert(PK_HORDE);
			o.kinds.insert(PK_LARGE_RECTANGLE_PATHFIND);
			o.members = i % 4 == 2 ? 9 : 0;
		}
		else o.diameter = i % 8 == 3 ? 20.0f : 30.0f;
		world.objects[o.id] = &o;
		const float angle = SimMath::mulf32((float)(i % 12), 0.5235988f);
		Coord3D a = point, b = point;
		REQUIRE(full.adjustDestinationForOrder(o, groundLoco(), &a, nullptr, &angle));
		REQUIRE(fast.adjustDestinationForOrder(o, groundLoco(), &b, nullptr, &angle));
		CHECK(a.x == b.x);
		CHECK(a.y == b.y);
		CHECK(a.z == b.z);
		full.updateGoalAngle(o, &a, angle, LAYER_GROUND);
		fast.updateGoalAngle(o, &b, angle, LAYER_GROUND);
		CHECK(full.goalAngle(o.id) == fast.goalAngle(o.id));
		if (i == 0)
		{
			REQUIRE(a.x == point.x);
			REQUIRE(a.y == point.y);
			const ICoord2D cell = Pathfinder::worldToCellUnclamped(&point, true);
			REQUIRE(full.cellAt(cell.x, cell.y)->hasOccupants(OCC_GROUND_GOAL));
			REQUIRE(fast.cellAt(cell.x, cell.y)->hasOccupants(OCC_GROUND_GOAL));
		}
	}
	StateHasher a, b;
	full.crc(a);
	fast.crc(b);
	CHECK(a.value() == b.value());
}
