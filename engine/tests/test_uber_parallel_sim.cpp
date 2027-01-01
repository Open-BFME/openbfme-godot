// OpenBFME unit tests. GPL-3.0.
// Lane UBER-MT (docs/UBER.md, "UBER-MT"): the Enhanced simulation's work on the logic job pool. The path searches of a batch (AIPathfindParallel.h) answer
// exactly as the same searches one by one, on the ground and over raised layers, with any number of threads; a path whose end was taken is searched again;
// the battle is the same game with 1, 4 and 16 threads while those searches, the prepared modules and the per-object passes really run.

#include "doctest.h"

#include "PathfindTestUtil.h"
#include "StartTestUtil.h"
#include "UberScenarios.h"

#include "Common/JobSystem.h"
#include "Common/StateHash.h"
#include "GameEngineDevice/Win32Device/Common/Win32BIGFileSystem.h"
#include "GameLogic/AI/AIPathfindParallel.h"

#include <cstring>
#include <memory>
#include <vector>

using namespace pathtest;

namespace
{
struct LogicThreadsGuard
{
	int before = JobSystem::logic().threadCount();
	~LogicThreadsGuard() { JobSystem::logic().setThreadCount(before); }
};

// what a search answered, bit for bit
struct Answer
{
	bool found = false, partial = false;
	int cells = 0;
	std::vector<std::uint32_t> words; ///< every node: position, layer, optimised link distance
	bool operator==(const Answer &o) const { return found == o.found && partial == o.partial && cells == o.cells && words == o.words; }
};

std::uint32_t bitsOf(float f)
{
	std::uint32_t u = 0;
	std::memcpy(&u, &f, sizeof(u));
	return u;
}

// the call itself, as the mover makes it
Answer ask(Pathfinder &pf, const PathfindSearchPlan &p)
{
	Answer a;
	const int before = pf.cumulativeCellsAllocated();
	std::unique_ptr<Path> path(p.kind == PathfindSearchPlan::PATH ? pf.findPath(p.obj, p.loco, &p.from, &p.to, &a.partial)
																  : pf.findClosestPath(p.obj, p.loco, &p.from, &p.to, p.blocked, p.costMultiplier, p.moveAllies));
	a.found = path != nullptr;
	a.cells = pf.cumulativeCellsAllocated() - before;
	for (const PathNode *n = path ? path->getFirstNode() : nullptr; n; n = n->getNext())
	{
		const Coord3D &at = *n->getPosition();
		for (std::uint32_t w : { bitsOf(at.x), bitsOf(at.y), bitsOf(at.z), (std::uint32_t)n->getLayer() })
		{
			a.words.push_back(w);
		}
	}
	return a;
}

PathfindSearchPlan plan(PathfindSearchPlan::Kind kind, TestObject &obj, const Coord3D &to)
{
	PathfindSearchPlan p;
	p.kind = kind;
	p.obj = &obj;
	p.loco = groundLoco();
	p.from = obj.pos;
	p.to = to;
	return p;
}

std::uint32_t hashOf(const Pathfinder &pf)
{
	StateHasher h;
	pf.crc(h);
	return h.value();
}

// a field of 128 x 96 cells: a cliff wall with two gaps, a lake, a block of rock, and `count` units standing in two groups with goals reserved
struct Field
{
	SyntheticTerrain terrain{ 128, 96 };
	TestWorld world;
	std::vector<std::unique_ptr<TestObject>> units;
	std::unique_ptr<Pathfinder> pf;
	explicit Field(int count)
	{
		for (int y = 0; y < 96; ++y)
		{
			for (int x = 60; x < 63; ++x)
			{
				if ((y < 20 || y > 23) && (y < 70 || y > 72))
				{
					terrain.cliff.insert({ x, y });
				}
			}
		}
		for (int y = 40; y < 52; ++y)
		{
			for (int x = 84; x < 98; ++x)
			{
				terrain.cliff.insert({ x, y });
			}
		}
		pf = std::make_unique<Pathfinder>(testConfig(), &world);
		pf->newMap(terrain);
		pf->setUberLimits(true);
		for (int i = 0; i < count; ++i)
		{
			auto u = std::make_unique<TestObject>();
			u->id = (PathfindObjectID)(i + 1);
			u->pos = Coord3D{ 105.0f + 30.0f * (float)(i % 8), 125.0f + 30.0f * (float)(i / 8), 0.0f };
			u->mobile = true;
			u->team = i % 3;
			u->geometry.type = PATHFIND_GEOMETRY_CYLINDER;
			u->geometry.majorRadius = (i % 4) == 3 ? 14.0f : 6.0f;
			world.objects[u->id] = u.get();
			units.push_back(std::move(u));
		}
		for (const auto &u : units)
		{
			pf->updatePos(*u);
			if (u->id % 2)
			{
				const Coord3D goal = goalOf((int)u->id);
				pf->updateGoal(*u, &goal, LAYER_GROUND);
			}
		}
	}
	static Coord3D goalOf(int k) { return Coord3D{ 705.0f + 37.0f * (float)(k % 13), 95.0f + 61.0f * (float)(k % 11), 0.0f }; }
	std::vector<PathfindSearchPlan> plans()
	{
		std::vector<PathfindSearchPlan> out;
		for (size_t i = 0; i < units.size(); ++i)
		{
			// every third goal is inside the rock (no path reaches it: the partial and the closest path)
			const Coord3D to = (i % 3) == 2 ? Coord3D{ 905.0f, 455.0f, 0.0f } : goalOf((int)i + 40);
			out.push_back(plan((i % 4) == 1 ? PathfindSearchPlan::CLOSEST_PATH : PathfindSearchPlan::PATH, *units[i], to));
			out.back().costMultiplier = (i % 4) == 1 ? 0.5f : 0.0f;
		}
		return out;
	}
};
} // namespace

TEST_CASE("uber-mt: a batch of path searches answers bit for bit as the same searches one by one, with 1, 4 and 16 threads, and leaves the pathfinder as it was")
{
	LogicThreadsGuard guard;
	const int count = 40;
	Field serial(count);
	std::vector<Answer> want;
	const std::vector<PathfindSearchPlan> serialPlans = serial.plans();
	for (const PathfindSearchPlan &p : serialPlans)
	{
		want.push_back(ask(*serial.pf, p));
	}
	// a search leaves its corridor's block marks behind (they are in the hash; every search sets its own first), so the hashes are compared after one more
	// ordinary search on both sides
	const Coord3D corner{ 1205.0f, 905.0f, 0.0f };
	const Answer wantLast = ask(*serial.pf, plan(PathfindSearchPlan::PATH, *serial.units[0], corner));
	const std::uint32_t wantHash = hashOf(*serial.pf);
	int partial = 0, found = 0;
	for (const Answer &a : want)
	{
		partial += a.partial ? 1 : 0;
		found += a.found ? 1 : 0;
	}
	REQUIRE(found == count);
	REQUIRE(partial == 15); // the fixture has both kinds of answer: paths that arrive and paths that end as near as they can
	for (int threads : { 1, 4, 16 })
	{
		INFO("logic threads " << threads);
		JobSystem::logic().setThreadCount(threads);
		Field field(count);
		const std::vector<PathfindSearchPlan> plans = field.plans();
		const std::uint32_t before = hashOf(*field.pf);
		field.pf->solveSearchesForTest(plans);
		CHECK(hashOf(*field.pf) == before); // the searches ran in the workers' pathfinders
		// asked in the opposite order: an answer belongs to its call, not to its turn
		for (size_t i = plans.size(); i-- > 0;)
		{
			INFO("search " << i);
			CHECK(ask(*field.pf, plans[i]) == want[i]);
		}
		REQUIRE(field.pf->parallelSearches() != nullptr);
		const PathfindParallel::Stats &s = field.pf->parallelSearches()->stats();
		CHECK(s.batches == 1u);
		CHECK(s.solved == (std::uint64_t)count);
		CHECK(s.taken == (std::uint64_t)count); // every answer above came from the batch
		CHECK(s.dropped == 0u);
		CHECK(ask(*field.pf, plan(PathfindSearchPlan::PATH, *field.units[0], corner)) == wantLast);
		CHECK(s.taken == (std::uint64_t)count); // that one searched on its own
		CHECK(hashOf(*field.pf) == wantHash);
		// the workers are used again: a second batch on the same state is the same
		field.pf->solveSearchesForTest(plans);
		CHECK(ask(*field.pf, plans[7]) == want[7]);
		CHECK(ask(*field.pf, plans[2]) == want[2]);
	}
}

TEST_CASE("uber-mt: a search with other arguments is not answered from the batch, and a path whose end another unit took meanwhile is searched again")
{
	Field field(12), serial(12);
	std::vector<PathfindSearchPlan> plans = field.plans();
	field.pf->solveSearchesForTest(plans);
	PathfindSearchPlan other = plans[0];
	other.to.x += 0.25f;
	PathfindSearchPlan same = other;
	same.obj = serial.units[0].get();
	CHECK(ask(*field.pf, other) == ask(*serial.pf, same));
	CHECK(field.pf->parallelSearches()->stats().taken == 0u);
	// unit 12 reserves the place where unit 1's solved path ends
	const Coord3D end = plans[0].to;
	field.pf->updateGoal(*field.units[11], &end, LAYER_GROUND);
	serial.pf->updateGoal(*serial.units[11], &end, LAYER_GROUND);
	same = plans[0];
	same.obj = serial.units[0].get();
	const Answer again = ask(*field.pf, plans[0]);
	CHECK(again == ask(*serial.pf, same)); // the search of this moment, not the batch's
	CHECK(field.pf->parallelSearches()->stats().endTaken == 1u);
	CHECK(field.pf->parallelSearches()->stats().taken == 0u);
	CHECK(ask(*field.pf, plans[4]).found);
	CHECK(field.pf->parallelSearches()->stats().taken == 1u);
}

namespace
{
PathfindWallSurface quad(float x0, float y0, float x1, float y1, float z0, float z1)
{
	PathfindWallSurface s;
	PathfindWallTriangle a, b;
	a.v[0] = { x0, y0, z0 };
	a.v[1] = { x1, y0, z1 };
	a.v[2] = { x1, y1, z1 };
	b.v[0] = { x0, y0, z0 };
	b.v[1] = { x1, y1, z1 };
	b.v[2] = { x0, y1, z0 };
	s.triangles = { a, b };
	s.loX = x0;
	s.loY = y0;
	s.hiX = x1;
	s.hiY = y1;
	s.height = z0 > z1 ? z0 : z1;
	return s;
}

struct WallPiece : TestObject
{
	PathfindWallGeometry walls;
	const PathfindWallGeometry *getWallGeometry() const override { return walls.empty() ? nullptr : &walls; }
};

struct LayeredUnit : TestObject
{
	PathfindLayerEnum layer = LAYER_GROUND;
	PathfindLayerEnum getLayer() const override { return layer; }
	bool canPathThroughGates() const override { return true; }
};

// test_wall2_raised.cpp's gatehouse: two wall tops at z 60 with ramps, joined by a walkway (raised layer 2) over the passage
struct Gatehouse
{
	SyntheticTerrain terrain{ 60, 20 };
	TestWorld world;
	WallPiece pieces[3];
	LayeredUnit units[4];
	std::unique_ptr<Pathfinder> pf;
	Gatehouse()
	{
		const float x[3] = { 145.0f, 300.0f, 455.0f };
		for (int i = 0; i < 3; ++i)
		{
			WallPiece &p = pieces[i];
			p.id = (PathfindObjectID)(50 + i);
			p.pos = Coord3D{ x[i], i == 1 ? 10.0f : 100.0f, 0.0f };
			p.structure = true;
			p.kinds.insert(PK_WALK_ON_TOP_OF_WALL);
			p.geometry.type = PATHFIND_GEOMETRY_BOX;
			p.geometry.majorRadius = p.geometry.minorRadius = 1.0f;
			world.objects[p.id] = &p;
		}
		pieces[0].walls.walls.push_back(quad(100.0f, 90.0f, 190.0f, 110.0f, 60.0f, 60.0f));
		pieces[0].walls.ramps.push_back(quad(40.0f, 90.0f, 100.0f, 110.0f, 0.0f, 60.0f));
		pieces[0].walls.ramps.push_back(quad(185.0f, 90.0f, 215.0f, 110.0f, 59.5f, 60.0f));
		pieces[1].walls.raised.push_back(quad(200.0f, 90.0f, 400.0f, 110.0f, 60.0f, 60.0f));
		pieces[2].walls.walls.push_back(quad(410.0f, 90.0f, 500.0f, 110.0f, 60.0f, 60.0f));
		pieces[2].walls.ramps.push_back(quad(500.0f, 90.0f, 560.0f, 110.0f, 60.0f, 0.0f));
		pieces[2].walls.ramps.push_back(quad(385.0f, 90.0f, 415.0f, 110.0f, 60.0f, 59.5f));
		pf = std::make_unique<Pathfinder>(testConfig(), &world);
		pf->newMap(terrain);
		pf->setUberLimits(true);
		for (int i : { 0, 2, 1 })
		{
			pf->addObjectToPathfindMap(pieces[i]);
		}
		zones();
		// on the left wall top, on the ground under it, on the walkway, before the left ramp
		const Coord3D at[4] = { { 145.0f, 105.0f, 60.0f }, { 145.0f, 45.0f, 0.0f }, { 305.0f, 105.0f, 60.0f }, { 25.0f, 105.0f, 0.0f } };
		const PathfindLayerEnum on[4] = { LAYER_WALL_FIRST, LAYER_GROUND, LAYER_TOP, LAYER_GROUND };
		for (int i = 0; i < 4; ++i)
		{
			LayeredUnit &u = units[i];
			u.id = (PathfindObjectID)(i + 1);
			u.pos = at[i];
			u.layer = on[i];
			u.mobile = true;
			u.geometry.type = PATHFIND_GEOMETRY_SPHERE;
			u.geometry.majorRadius = 5.0f;
			world.objects[u.id] = &u;
			pf->updatePos(u);
		}
	}
	void zones()
	{
		struct None : PathfindRequestHandler
		{
			void doPathfind(PathfindObjectID) override {}
		} none;
		pf->processPathfindQueue(none);
	}
	std::vector<PathfindSearchPlan> plans()
	{
		const Coord3D right{ 455.0f, 105.0f, 60.0f }, under{ 305.0f, 105.0f, 0.0f };
		return { plan(PathfindSearchPlan::PATH, units[0], right), plan(PathfindSearchPlan::PATH, units[1], under),
			plan(PathfindSearchPlan::PATH, units[2], right), plan(PathfindSearchPlan::PATH, units[3], right) };
	}
};
} // namespace

TEST_CASE("uber-mt: a batch's searches over wall tops, ramps and a raised walkway are the serial ones, also after the walkway went")
{
	LogicThreadsGuard guard;
	for (int threads : { 1, 4 })
	{
		INFO("logic threads " << threads);
		JobSystem::logic().setThreadCount(threads);
		Gatehouse serial, batch;
		REQUIRE(batch.pf->raisedLayerInUse(LAYER_TOP));
		for (int round = 0; round < 2; ++round)
		{
			INFO("round " << round);
			std::vector<PathfindSearchPlan> a = serial.plans(), b = batch.plans();
			batch.pf->solveSearchesForTest(b);
			bool raised = false;
			for (size_t i = 0; i < a.size(); ++i)
			{
				INFO("search " << i);
				const Answer want = ask(*serial.pf, a[i]), got = ask(*batch.pf, b[i]);
				CHECK(want.found);
				CHECK(got == want);
				for (size_t k = 3; k < got.words.size(); k += 4)
				{
					raised = raised || got.words[k] == (std::uint32_t)LAYER_TOP;
				}
			}
			CHECK(raised == (round == 0)); // over the walkway while it stands
			CHECK(batch.pf->parallelSearches()->stats().taken == (std::uint64_t)(4 * (round + 1)));
			if (round == 0)
			{
				for (Gatehouse *g : { &serial, &batch })
				{
					g->units[2].pos = Coord3D{ 145.0f, 95.0f, 60.0f }; // the walkway's own unit steps onto the wall
					g->units[2].layer = LAYER_WALL_FIRST;
					g->pf->updatePos(g->units[2]);
					g->pf->removeObjectFromPathfindMap(g->pieces[1]);
					g->zones();
				}
				REQUIRE_FALSE(batch.pf->raisedLayerInUse(LAYER_TOP));
			}
		}
	}
}

// the armies of the bench in contact (a warm-up first: the path requests of the melee and its scans are there), every frame's state hash
TEST_CASE("uber-mt: a battle of 2,000 troops hashes the same in every frame with 1, 4 and 16 logic threads while its searches and modules run on the pool")
{
	OPENBFME_REQUIRE_START(s);
	LogicThreadsGuard guard;
	const int units = 2000, warmUp = 40, frames = 30;
	uberbench::Run reference;
	for (int threads : { 1, 4, 16 })
	{
		INFO("logic threads " << threads);
		JobSystem::logic().setThreadCount(threads);
		uberbench::Run run;
		uberbench::runBattle(*s->mount->fs, *s->world, s->options, s->settings, units, frames, SimulationProfile::Uber, true, run, warmUp);
		REQUIRE(run.hashes.size() == (size_t)frames);
		CHECK(run.troopsEnd < units); // tolerance: they fight; how many fall moves with every combat rule, and every frame's hash is compared below
		CHECK(run.searchesSolved > 0); // tolerance: the pool path ran; the exact counts are compared between the thread counts below
		CHECK(run.searchesTaken > 0); // tolerance: as above
		CHECK(run.modulesPrepared > 0); // tolerance: as above
		if (threads == 1)
		{
			reference = run;
			continue;
		}
		for (int f = 0; f < frames; ++f)
		{
			INFO("frame " << f);
			CHECK(run.hashes[(size_t)f] == reference.hashes[(size_t)f]);
		}
		// the same work, not only the same result: what is prepared may not depend on the machine
		CHECK(run.searchesSolved == reference.searchesSolved);
		CHECK(run.searchesTaken == reference.searchesTaken);
		CHECK(run.modulesPrepared == reference.modulesPrepared);
	}
	JobSystem::logic().setThreadCount(4);
	uberbench::Run faithful;
	uberbench::runBattle(*s->mount->fs, *s->world, s->options, s->settings, units, 2, SimulationProfile::Faithful, true, faithful, 2);
	CHECK(faithful.searchesSolved == 0u); // an Original game serves its requests one after another
	CHECK(faithful.modulesPrepared == 0u);
}
