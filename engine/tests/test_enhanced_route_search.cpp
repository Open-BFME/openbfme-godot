// OpenBFME unit tests. GPL-3.0.
// Both editions. Verify shared pool cleanup and compare Enhanced searches to the same
// searches without memoisation, including the actual route and work budget.

#include "doctest.h"

#include "Common/StateHash.h"
#include "PathfindTestUtil.h"

#include <memory>

namespace
{
Coord3D at(int x, int y)
{
	return { (float)(x * 10 + 5), (float)(y * 10 + 5), 0.0f };
}

struct SearchPair
{
	pathtest::TestWorld world;
	pathtest::TestObject mover, occupant;
	Pathfinder full{ pathtest::testConfig(), &world }, fast{ pathtest::testConfig(), &world };

	explicit SearchPair(pathtest::SyntheticTerrain &terrain)
	{
		mover.id = 1;
		mover.kinds.insert(PK_HORDE);
		occupant.id = 2;
		for (auto *o : { &mover, &occupant })
		{
			o->mobile = true;
			o->geometry.majorRadius = o->geometry.minorRadius = 9.0f;
			world.objects[o->id] = o;
		}
		for (Pathfinder *pf : { &full, &fast })
		{
			pf->newMap(terrain);
			pf->setUberLimits(true);
			pf->setSearchShortcuts(pf == &fast);
		}
	}

	void checkComplete(const Coord3D &end)
	{
		bool partialA = false, partialB = false;
		std::unique_ptr<Path> a(full.findPath(&mover, pathtest::groundLoco(), &mover.pos, &end, &partialA));
		std::unique_ptr<Path> b(fast.findPath(&mover, pathtest::groundLoco(), &mover.pos, &end, &partialB));
		REQUIRE(a != nullptr);
		REQUIRE(b != nullptr);
		CHECK_FALSE(partialA);
		CHECK_FALSE(partialB);
		const PathNode *v = b->getFirstNode();
		for (const PathNode *u = a->getFirstNode(); u; u = u->getNext(), v = v->getNext())
		{
			REQUIRE(v != nullptr);
			CHECK(u->getPosition()->x == v->getPosition()->x);
			CHECK(u->getPosition()->y == v->getPosition()->y);
			CHECK(u->getPosition()->z == v->getPosition()->z);
			CHECK(u->getLayer() == v->getLayer());
		}
		CHECK(v == nullptr);
		CHECK(full.cumulativeCellsAllocated() == fast.cumulativeCellsAllocated());
	}

	bool line(Pathfinder &pf, Coord3D a, Coord3D b)
	{
		return pf.isLinePassableForOptimize(&mover, LOCOMOTORSURFACE_GROUND, LAYER_GROUND, a, b, true);
	}
};
} // namespace

TEST_CASE("pathfinding pool: closing a search preserves goal occupants and the order of reusable records")
{
	PathfindCellInfoPool pool;
	pool.allocate(3);
	PathfindCell a, b, c;
	REQUIRE(a.allocateInfo(pool, { 0, 0 }));
	b.addOccupant(pool, OCC_GROUND_GOAL, 7, { 0, 1 });
	REQUIRE(b.hasInfo());
	REQUIRE(c.allocateInfo(pool, { 0, 2 }));
	auto *first = a.info();
	auto *last = c.info();
	auto *head = c.putOnClosedList(b.putOnClosedList(a.putOnClosedList(nullptr)));
	CHECK(PathfindCell::releaseClosedList(pool, head) == 3);
	CHECK_FALSE(a.hasInfo());
	CHECK_FALSE(c.hasInfo());
	REQUIRE(b.hasInfo());
	CHECK_FALSE(b.getClosed());
	CHECK(b.hasOccupants(OCC_GROUND_GOAL));
	CHECK(pool.occupantsInUse() == 1);
	CHECK(pool.freeCount() == 2);
	REQUIRE(c.allocateInfo(pool, { 0, 2 }));
	REQUIRE(a.allocateInfo(pool, { 0, 0 }));
	CHECK(c.info() == first);
	CHECK(a.info() == last);
	CHECK(b.removeOccupant(pool, OCC_GROUND_GOAL, 7));
	CHECK_FALSE(b.hasInfo());
	CHECK(pool.occupantsInUse() == 0);
	CHECK(PathfindCell::releaseClosedList(pool, nullptr) == 0);
}

TEST_CASE("enhanced route search: crossing rays keep the full footprint, layer checks and extra-pass latch")
{
	pathtest::SyntheticTerrain terrain(64, 64);
	terrain.bit21.insert({ 25, 30 });
	SearchPair p(terrain);
	p.occupant.pos = at(34, 31);
	const Coord3D goal = at(35, 27);
	for (Pathfinder *pf : { &p.full, &p.fast })
	{
		pf->updatePos(p.occupant);
		pf->updateGoal(p.occupant, &goal, LAYER_GROUND);
		REQUIRE(pf->cellAt(35, 27)->hasOccupants(OCC_GROUND_GOAL));
		pf->getCell(LAYER_GROUND, 38, 35)->setLayer(LAYER_RAMP);
		pf->getCell(LAYER_GROUND, 38, 36)->setLayer(LAYER_WALL_FIRST);
		pf->getCell(LAYER_GROUND, 32, 37)->setPinched(true);
	}
	for (int pass = 0; pass < 2; ++pass)
	{
		Pathfinder::LineMemoScope memo(p.fast);
		CHECK(p.line(p.fast, at(26, 30), at(31, 30)));
		// The optimiser alone checks reservations and the extra-pass latch.
		CHECK(p.fast.isLinePassable(&p.mover, LOCOMOTORSURFACE_GROUND, LAYER_GROUND, at(24, 30), at(31, 30), true, false));
		CHECK(p.fast.isLinePassable(&p.mover, LOCOMOTORSURFACE_GROUND, LAYER_GROUND, at(35, 27), at(36, 28), true, false));
		CHECK_FALSE(p.line(p.fast, at(24, 30), at(31, 30)));
		CHECK_FALSE(p.line(p.fast, at(35, 27), at(36, 28)));
		CHECK_FALSE(p.line(p.fast, at(30, 37), at(34, 37)));
		int differences = 0;
		for (int x = 24; x <= 40; x += 2)
		{
			for (int y = 24; y <= 40; y += 2)
			{
				Coord3D a = at(x, y), b = at(64 - x, 64 - y);
				if (pass) std::swap(a, b);
				if (p.line(p.full, a, b) != p.line(p.fast, a, b)) ++differences;
			}
		}
		CHECK(differences == 0);
	}
}

TEST_CASE("enhanced route search: clear runs cannot bridge a gap or outlive a line scan")
{
	pathtest::SyntheticTerrain terrain(64, 64);
	SearchPair p(terrain);
	for (Pathfinder *pf : { &p.full, &p.fast })
	{
		const auto from = at(16, 24), to = at(42, 24);
		auto *centre = pf->getCell(LAYER_GROUND, 30, 24);
		REQUIRE(centre != nullptr);
		centre->setPinched(true);
		{
			Pathfinder::LineMemoScope memo(*pf);
			// Two disjoint strips in the same columns, each built in
			// both directions. The untouched row stays blocked.
			for (int y : { 20, 21, 28, 27 })
			{
				CHECK(p.line(*pf, at(16, y), at(42, y)));
				CHECK(p.line(*pf, at(42, y), at(16, y)));
			}
			CHECK_FALSE(p.line(*pf, from, to));
			CHECK(pf->isLinePassable(&p.mover, LOCOMOTORSURFACE_GROUND, LAYER_GROUND, from, to, true, true));
			CHECK_FALSE(p.line(*pf, to, from));
		}
		centre->setPinched(false);
		{
			Pathfinder::LineMemoScope memo(*pf);
			CHECK(p.line(*pf, from, to));
		}
		const auto goal = at(30, 24);
		pf->updateGoal(p.occupant, &goal, LAYER_GROUND);
		{
			Pathfinder::LineMemoScope memo(*pf);
			CHECK_FALSE(p.line(*pf, from, to));
		}
	}
}

TEST_CASE("enhanced route search: a clear centre does not excuse a blocked edge or an incompatible surface")
{
	pathtest::SyntheticTerrain terrain(64, 64);
	SearchPair p(terrain);
	// The horde's three-cell-wide footprint reaches a gate beside the line.
	for (Pathfinder *pf : { &p.full, &p.fast })
	{
		auto *edge = pf->getCell(LAYER_GROUND, 30, 31);
		REQUIRE(edge != nullptr);
		CHECK(edge->emptyClearGround());
		edge->setBit17(true);
		CHECK_FALSE(edge->emptyClearGround());
		{
			Pathfinder::LineMemoScope memo(*pf);
			CHECK_FALSE(p.line(*pf, at(24, 30), at(38, 30)));
		}
		edge->setBit17(false);
		edge->setImpassableToPlayers(true);
		{
			Pathfinder::LineMemoScope memo(*pf);
			CHECK_FALSE(p.line(*pf, at(24, 30), at(38, 30)));
		}
		edge->setImpassableToPlayers(false);
		{
			Pathfinder::LineMemoScope memo(*pf);
			CHECK(p.line(*pf, at(24, 30), at(38, 30)));
		}
		// A channel one cell too narrow has water down its middle. Its
		// clear ground edge must still count against a water-only mover.
		for (int x = 23; x <= 39; ++x)
		{
			for (int y = 29; y <= 31; ++y)
			{
				if (x != 30 || y != 31) pf->getCell(LAYER_GROUND, x, y)->setType(PathfindCell::CELL_WATER);
			}
		}
		const auto channel = [&]() {
			Pathfinder::LineMemoScope memo(*pf);
			return pf->isLinePassableForOptimize(&p.mover, LOCOMOTORSURFACE_WATER, LAYER_GROUND, at(24, 30), at(38, 30), true);
		};
		CHECK_FALSE(channel());
		edge->setType(PathfindCell::CELL_WATER);
		CHECK(channel());
	}
}

TEST_CASE("enhanced route search: goals in overlapping footprints preserve detours and search work")
{
	pathtest::SyntheticTerrain terrain(128, 96);
	for (int y = 32; y < 65; ++y) terrain.cliff.insert({ 63, y });
	SearchPair p(terrain);
	p.mover.pos = at(16, 48);
	const Coord3D end = at(111, 48);
	p.occupant.pos = at(60, 20);
	for (int y : { 30, 66, 48, 29, 31 })
	{
		CAPTURE(y);
		const Coord3D goal = at(62, y);
		for (Pathfinder *pf : { &p.full, &p.fast })
		{
			pf->updateGoal(p.occupant, &goal, LAYER_GROUND);
			REQUIRE(pf->cellAt(62, y)->hasOccupants(OCC_GROUND_GOAL));
		}
		p.checkComplete(end);
	}
	StateHasher a, b;
	p.full.crc(a);
	p.fast.crc(b);
	CHECK(a.value() == b.value());
}

TEST_CASE("enhanced route search: distant cells sharing a scratch slot retain separate terrain and goal costs")
{
	// A column has 1024 cells. Columns 32 apart therefore share the
	// same low 15 address bits but have different goals and obstacles.
	pathtest::SyntheticTerrain terrain(160, 1024);
	for (int y = 502; y <= 514; ++y) terrain.cliff.insert({80, y});
	for (int y = 511; y <= 522; ++y) terrain.cliff.insert({112, y});
	SearchPair p(terrain);
	p.occupant.pos = at(32, 500);
	pathtest::TestObject other;
	other.id = 3;
	other.pos = at(96, 500);
	other.mobile = true;
	other.geometry.majorRadius = other.geometry.minorRadius = 9.0f;
	p.world.objects[other.id] = &other;
	for (int y : {512, 515, 509, 512})
	{
		CAPTURE(y);
		const Coord3D nearGoal = at(32, y), farGoal = at(96, y);
		for (Pathfinder *pf : {&p.full, &p.fast})
		{
			pf->updateGoal(p.occupant, &nearGoal, LAYER_GROUND);
			pf->updateGoal(other, &farGoal, LAYER_GROUND);
			REQUIRE(pf->cellAt(32, y)->hasOccupants(OCC_GROUND_GOAL));
			REQUIRE(pf->cellAt(96, y)->hasOccupants(OCC_GROUND_GOAL));
		}
		p.mover.pos = at(16, y);
		p.checkComplete(at(142, y));
		p.mover.pos = at(142, y);
		p.checkComplete(at(16, y));
	}
}

TEST_CASE("enhanced route search: a wide unit passes reservations along either map edge")
{
	pathtest::SyntheticTerrain terrain(128, 96);
	for (int y = 13; y < 83; ++y) terrain.cliff.insert({ 63, y });
	SearchPair p(terrain);
	// A battalion uses a small footprint for A*. Exercise the full
	// square used for a wide individual unit, including the map edges.
	p.mover.kinds.clear();
	p.mover.kinds.insert(PK_INFANTRY);
	p.mover.geometry.majorRadius = p.mover.geometry.minorRadius = 28.0f;
	p.mover.stationary = false;
	p.occupant.pos = at(43, 20);
	p.occupant.geometry.majorRadius = p.occupant.geometry.minorRadius = 28.0f;
	for (int y : { 6, 89, 8, 87 })
	{
		CAPTURE(y);
		const Coord3D goal = at(63, y);
		for (Pathfinder *pf : { &p.full, &p.fast })
		{
			pf->updateGoal(p.occupant, &goal, LAYER_GROUND);
			REQUIRE(pf->cellAt(63, y)->hasOccupants(OCC_GROUND_GOAL));
		}
		const int row = y < 48 ? 18 : 77;
		p.mover.pos = at(20, row);
		p.checkComplete(at(107, row));
		p.mover.pos = at(107, row);
		p.checkComplete(at(20, row));
	}
}
