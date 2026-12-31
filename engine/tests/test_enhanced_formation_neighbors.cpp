// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "MoveTestUtil.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SimMath.h"

#include <algorithm>

namespace
{
using Kind = PartitionManager::FormationKind;

// Compare every hit, including the stored distance and its position in
// the node walk. A set of ids would miss errors in restored list order.
void compare(PartitionManager &pm, Coord3D centre, float radius, Object *skip = nullptr, float limitSqr = FLT_MAX)
{
	const int bit = ObjectTemplateInfoBuilder::kindOfIndex("HORDE");
	for (Kind kind : {Kind::Leaders, Kind::Models})
	{
		const bool leaders = kind == Kind::Leaders;
		CAPTURE(centre.x);
		CAPTURE(centre.y);
		CAPTURE(radius);
		CAPTURE(leaders);
		CAPTURE(limitSqr);
		PartitionFilterFn which([&](Object &o) {
			if (o.isKindOf((unsigned)bit) != leaders || &o == skip) return false;
			const auto &p = *o.getPosition();
			const float dx = SimMath::subf32(p.x, centre.x), dy = SimMath::subf32(p.y, centre.y);
			return SimMath::addf32(SimMath::mulf32(dx, dx), SimMath::mulf32(dy, dy)) <= limitSqr;
		});
		const auto expected = pm.iterateObjectsInRange(centre, radius, FROM_CENTER_2D, {&which}, ITER_FASTEST);
		const auto hits = pm.formationNeighbors(centre, radius, kind, skip, limitSqr);
		REQUIRE(hits.size() == expected.size());
		for (size_t i = 0; i < hits.size(); ++i)
		{
			CHECK(hits[i].object->getID() == expected[i].object->getID());
			CHECK(hits[i].distSqr == expected[i].distSqr);
		}
		if (leaders) continue;
		// The stride solver needs exactly the same live models and squared
		// distances. Its tile order may differ after a removal or a reload.
		const auto stride = pm.formationNeighbors(centre, radius, Kind::StrideModels, skip, limitSqr);
		REQUIRE(stride.size() == expected.size());
		for (const auto &hit : expected)
		{
			const auto same = [&](const PartitionHit &other) { return hit.object == other.object && hit.distSqr == other.distSqr; };
			CHECK(std::count_if(stride.begin(), stride.end(), same) == 1);
		}
	}
}

void sample(PartitionManager &pm, Object *skip)
{
	for (const Coord3D centre : {Coord3D{512, 512, 0}, Coord3D{576, 505, 0}, Coord3D{195, 255, 0}, Coord3D{767, 768, 0}})
	{
		for (float r : {0.0f, 10.0f, 60.0f, 360.0f, 512.0f, 600.0f}) compare(pm, centre, r, skip);
		compare(pm, centre, 60, skip, 400);
	}
}

void place(Object *o, float x, float y)
{
	const Coord3D p{x, y, 0};
	o->setPosition(&p);
}
} // namespace

TEST_CASE("enhanced formation neighbors: see every live move but respect the stored node and its list order")
{
	movetest::MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	auto &pm = w.logic->partition();
	pm.setRegion(0, 0, 1024, 1024);
	Object *a = w.spawn("Horde", 512, 512);
	Object *b = w.spawn("Horde", 505, 512, 0, w.teamOf("Bob"));
	Object *c = w.spawn("Walker", 572, 512);
	Object *d = w.spawn("Walker", 572, 512);
	pm.update();
	const auto before = w.logic->computeStateHash();
	sample(pm, nullptr);
	CHECK(w.logic->computeStateHash() == before);
	// One object moves twice before a tree update. Its current centre
	// crosses two tiles while its original node stays the same.
	place(c, 701, 505);
	sample(pm, d);
	place(c, 516, 505);
	place(d, 195, 255);
	place(b, 767, 768);
	sample(pm, a);
	pm.update();
	sample(pm, nullptr);
	pm.unRegisterObject(*d);
	sample(pm, c);
	pm.registerObject(*d);
	sample(pm, b);
	pm.setRegion(-512, -512, 2048, 2048);
	sample(pm, nullptr);
	{
		PartitionManager::ThreadQueries scope(pm);
		compare(pm, *a->getPosition(), 360, c);
		compare(pm, *a->getPosition(), 600, b);
		compare(pm, *a->getPosition(), 60, c, 400);
	}
}

TEST_CASE("enhanced formation neighbors: a shared front spans six leader tiles and keeps both edges")
{
	movetest::MoveWorld w(220, 220);
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	auto &pm = w.logic->partition();
	pm.setRegion(0, 0, 2200, 2200);
	const Coord3D mid{1020, 1020, 0};
	Object *west = w.spawn("Horde", 420, 1020);
	Object *east = w.spawn("Horde", 1620, 1020);
	w.spawn("Horde", 1020, 420);
	w.spawn("Horde", 1020, 1620);
	w.spawn("Horde", 1380, 1500); // 360 by 480, exactly on the circle
	w.spawn("Horde", 1621, 1020);
	pm.update();
	CHECK(pm.formationNeighbors(mid, 600, Kind::Leaders).size() == 5u);
	compare(pm, mid, 600);
	compare(pm, mid, 600, west);
	compare(pm, mid, 601);
	place(east, 1536, 1020);
	place(west, 1537, 1020);
	compare(pm, mid, 600);
	pm.update();
	compare(pm, mid, 600, east);
}

TEST_CASE("enhanced formation neighbors: tile boundaries, aliases and large queries match the quadtree")
{
	movetest::MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	auto &pm = w.logic->partition();
	pm.setRegion(-16384, -16384, 16384, 16384);
	w.spawn("Walker", 64, 64);
	w.spawn("Walker", 124, 64);
	w.spawn("Walker", -64, -64);
	w.spawn("Walker", -124, -64);
	w.spawn("Walker", 8256, 64);
	w.spawn("Walker", 1048576, 0);
	w.spawn("Walker", 1048586, 0);
	pm.update();
	for (const Coord3D q : {Coord3D{64, 64, 0}, Coord3D{-64, -64, 0}, Coord3D{8256, 64, 0},
							Coord3D{1048576, 0, 0}, Coord3D{1048586, 0, 0}})
	{
		compare(pm, q, 60);
		compare(pm, q, 600);
		compare(pm, q, 60, nullptr, 100);
	}
}

TEST_CASE("enhanced formation neighbors: a small stride keeps the full search window for a dirty node")
{
	movetest::MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	auto &pm = w.logic->partition();
	pm.setRegion(0, 0, 1024, 1024);
	Object *self = w.spawn("Walker", 511, 511);
	Object *moved = w.spawn("Walker", 565, 511);
	w.spawn("Walker", 518, 520);
	pm.update();
	place(moved, 517, 519);
	const Coord3D p{511, 511, 0};
	const auto hits = pm.formationNeighbors(p, 60, Kind::Models, self, 100);
	REQUIRE(hits.size() == 1);
	CHECK(hits[0].object == moved);
	CHECK(hits[0].distSqr == 100);
	compare(pm, p, 60, self, 100);
	compare(pm, p, 60, self, 99);
	compare(pm, p, 60, self, 0);
	pm.update();
	compare(pm, p, 60, self, 100);
}

TEST_CASE("enhanced formation neighbors: restores dirty nodes and search order without saving the index")
{
	movetest::MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	auto &pm = w.logic->partition();
	pm.setRegion(0, 0, 1024, 1024);
	w.spawn("Horde", 512, 512);
	w.spawn("Horde", 512, 512);
	Object *walker = w.spawn("Walker", 257, 255);
	pm.update();
	sample(pm, nullptr);
	place(walker, 767, 768);
	XferSave saved;
	pm.xfer(saved);
	sample(pm, nullptr);
	pm.update();
	pm.setRegion(0, 0, 2048, 2048);
	sample(pm, nullptr);
	XferLoad load(saved.data());
	pm.xfer(load);
	pm.loadPostProcess();
	sample(pm, nullptr);
	XferSave restored;
	pm.xfer(restored);
	CHECK(saved.data() == restored.data());
	place(walker, 512, 512);
	pm.update();
	sample(pm, nullptr);
}

TEST_CASE("enhanced formation neighbors: inclusive distance at tile edges and PC24 underflow")
{
	movetest::MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	auto &pm = w.logic->partition();
	pm.setRegion(-512, -512, 2048, 2048);
	w.spawn("Walker", 256, 256);
	w.spawn("Walker", 259, 260);
	w.spawn("Walker", 256, 261);
	w.spawn("Walker", 256, 261.00003f);
	Object *tiny = w.spawn("Walker", 64, 64);
	pm.update();
	const Coord3D edge{256, 256, 0};
	compare(pm, edge, 5);
	compare(pm, edge, 60, nullptr, 25);
	compare(pm, edge, 60, nullptr, 24.999998f);
	// A nonzero PC24 square can round to binary32 zero. A radius
	// of zero must still exclude this model, even in a dirty node.
	place(tiny, 0x1p-80f, 0);
	pm.update();
	compare(pm, {0, 0, 0}, 0);
	compare(pm, {0, 0, 0}, 1, nullptr, 0);
	place(tiny, -32, -64);
	compare(pm, {-35, -68, 0}, 5);
	pm.update();
	compare(pm, {-35, -68, 0}, 5);
}

TEST_CASE("enhanced stride neighbors: shared tiles keep the moved tail live through several changes in one tick")
{
	movetest::MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	auto &pm = w.logic->partition();
	pm.setRegion(-512, -512, 2048, 2048);
	auto *a = w.spawn("Walker", 260, 260);
	auto *b = w.spawn("Walker", 262, 260);
	auto *c = w.spawn("Walker", 264, 260);
	auto *d = w.spawn("Walker", 266, 260);
	pm.update();
	const Coord3D centre{260, 260, 0};
	compare(pm, centre, 60, a, 1024);
	place(b, 293, 260);
	place(d, 307, 260);
	place(c, 261, 260);
	compare(pm, centre, 60, a, 1024);
	place(b, 265, 260);
	pm.unRegisterObject(*c);
	compare(pm, *b->getPosition(), 60, b, 1024);
	pm.registerObject(*c);
	place(d, 261, 260);
	compare(pm, centre, 60, a, 1024);
	pm.update();
	compare(pm, centre, 60, d, 1024);
}
