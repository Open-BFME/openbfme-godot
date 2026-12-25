// OpenBFME unit tests: the partition manager's per-thread queries (lane UBER-U2A, issue #624, docs/UBER.md U2 "Snapshot queries"; not retail). Queries asked
// from job pool chunks, each in a PartitionManager::ThreadQueries scope, return exactly what the same queries return one after another on the main thread.
// No game files. GPL-3.0.

#include "doctest.h"
#include "LogicTestUtil.h"

#include "Common/JobSystem.h"
#include "GameLogic/Object/PartitionManager.h"

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

using namespace logictest;

namespace
{
const char kObjects[] =
	"Object Peg\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 3\n"
	"  GeometryHeight = 10\n"
	"End\n"
	"Object Big\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 40\n"
	"  GeometryHeight = 10\n"
	"End\n"
	"Object Ball\n"
	"  Geometry = SPHERE\n"
	"  GeometryMajorRadius = 4\n"
	"  GeometryOffset = X:0 Y:0 Z:6\n"
	"End\n"
	"Object Ghost\n"
	"  KindOf = INERT\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 5\n"
	"  GeometryHeight = 10\n"
	"End\n";

struct Fx : LogicWorld
{
	std::uint32_t seed = 12345u;
	Fx()
	{
		REQUIRE_MESSAGE(loadError.empty(), loadError);
		const std::string err = w.load(kObjects);
		REQUIRE_MESSAGE(err.empty(), err);
		logic->partition().setRegion(0.0f, 0.0f, 1280.0f, 1280.0f);
	}
	// a fixed sequence (a test's own LCG: no logic RNG)
	std::uint32_t next()
	{
		seed = seed * 1664525u + 1013904223u;
		return seed >> 8;
	}
	float coord() { return (float)(next() % 128000u) / 100.0f; }
	void populate(int count)
	{
		static const char *const kinds[] = { "Peg", "Peg", "Big", "Ball" };
		for (int i = 0; i < count; ++i)
		{
			Object *o = make(kinds[next() % 4u], teamOf(next() % 2u ? "Alice" : "Bob"));
			const Coord3D p{ coord(), coord(), (float)(next() % 20u) };
			o->setPosition(&p);
		}
		logic->runLogicFrame(); // the partition row links the moved entries
	}
};

// one query of every kind the manager answers, as plain data (the object ids and the stored distances, in the order returned)
struct Query
{
	int kind = 0; // 0 range, 1 region, 2 every object, 3 closest
	Coord3D center{ 0.0f, 0.0f, 0.0f };
	float radius = 0.0f;
	DistanceCalculationType type = FROM_CENTER_2D;
	IterOrderType order = ITER_FASTEST;
	bool onlyAlice = false;
};

struct Answer
{
	std::vector<ObjectID> ids;
	std::vector<float> dist;
	bool operator==(const Answer &o) const { return ids == o.ids && dist == o.dist; }
};

// a filter that allows Alice's objects (a pure function of the object: safe on any thread)
struct AliceOnly : PartitionFilter
{
	Player *alice = nullptr;
	bool allow(Object &obj) override { return obj.getControllingPlayer() == alice; }
};

Answer ask(const PartitionManager &pm, const Query &q, AliceOnly &alice)
{
	Answer a;
	PartitionFilter *list[] = { &alice };
	const PartitionFilterList filters = q.onlyAlice ? PartitionFilterList(list, 1) : PartitionFilterList();
	if (q.kind == 3)
	{
		float d = -1.0f;
		Object *o = pm.getClosestObject(q.center, q.radius, q.type, filters, nullptr, &d);
		a.ids.push_back(o ? o->getID() : INVALID_ID);
		a.dist.push_back(o ? d : -1.0f);
		return a;
	}
	const PartitionHits hits = q.kind == 0 ? pm.iterateObjectsInRange(q.center, q.radius, q.type, filters, q.order)
	                         : q.kind == 1 ? pm.iterateObjectsInRegion(PartitionRegion{ q.center.x - q.radius, q.center.y - q.radius, q.center.x + q.radius,
	                                                                                     q.center.y + q.radius },
	                                                                     filters, q.order)
	                                       : pm.iterateAllObjects(filters);
	for (const PartitionHit &h : hits)
	{
		a.ids.push_back(h.object->getID());
		a.dist.push_back(h.distSqr);
	}
	return a;
}

std::vector<Query> queries(Fx &f, int count)
{
	static const DistanceCalculationType types[] = { FROM_CENTER_2D, FROM_CENTER_3D, FROM_BOUNDINGSPHERE_2D, FROM_BOUNDINGSPHERE_3D };
	static const IterOrderType orders[] = { ITER_FASTEST, ITER_SORTED_NEAR_TO_FAR, ITER_SORTED_FAR_TO_NEAR };
	std::vector<Query> out;
	for (int i = 0; i < count; ++i)
	{
		Query q;
		q.kind = (int)(f.next() % 8u);
		q.kind = q.kind < 4 ? 0 : q.kind < 6 ? 3 : q.kind < 7 ? 1 : 2; // mostly range and closest queries
		q.center = Coord3D{ f.coord(), f.coord(), (float)(f.next() % 20u) };
		q.radius = 20.0f + (float)(f.next() % 30000u) / 100.0f;
		q.type = types[f.next() % 4u];
		q.order = orders[f.next() % 3u];
		q.onlyAlice = (f.next() % 3u) == 0;
		out.push_back(q);
	}
	return out;
}

struct RestoreThreads
{
	int saved = JobSystem::logic().threadCount();
	~RestoreThreads() { JobSystem::logic().setThreadCount(saved); }
};
} // namespace

TEST_CASE("uber u2a partition: queries from job pool chunks in ThreadQueries scopes return the main thread's answers exactly (1, 4 and 8 threads)")
{
	Fx f;
	f.populate(600);
	PartitionManager &pm = f.logic->partition();
	AliceOnly alice;
	alice.alice = f.players.findPlayerWithName("Alice");
	const std::vector<Query> qs = queries(f, 400);
	std::vector<Answer> serial;
	for (const Query &q : qs)
	{
		serial.push_back(ask(pm, q, alice));
	}
	size_t nonEmpty = 0;
	for (const Answer &a : serial)
	{
		nonEmpty += (a.ids.size() > 1 || (a.ids.size() == 1 && a.ids[0] != INVALID_ID)) ? 1 : 0;
	}
	REQUIRE(nonEmpty > 200); // tolerance: the fixture must be dense enough that most queries find objects (the count is the LCG's, not a property)

	RestoreThreads restore;
	pm.prepareParallelQueries();
	for (int threads : { 1, 4, 8 })
	{
		CAPTURE(threads);
		JobSystem::logic().setThreadCount(threads);
		std::vector<Answer> parallel(qs.size());
		JobSystem::logic().parallelFor(qs.size(), 7, [&](size_t, size_t begin, size_t end) {
			PartitionManager::ThreadQueries scope(pm);
			AliceOnly mine = alice; // each chunk its own filter object
			for (size_t i = begin; i < end; ++i)
			{
				parallel[i] = ask(pm, qs[i], mine);
			}
		});
		for (size_t i = 0; i < qs.size(); ++i)
		{
			CAPTURE(i);
			CHECK(parallel[i] == serial[i]);
		}
	}
	// the main thread's own scratch still answers the same afterwards
	for (size_t i = 0; i < qs.size(); i += 37)
	{
		CHECK(ask(pm, qs[i], alice) == serial[i]);
	}
}

TEST_CASE("uber u2a partition: a query nested in another query's filter keeps the outer walk's pre-filter and answers (per-query walk options)")
{
	Fx f;
	f.populate(200);
	PartitionManager &pm = f.logic->partition();
	// the outer filter scans the partition itself for every object it is asked about (a filter that queries, as some module filters do)
	struct Nested : PartitionFilter
	{
		const PartitionManager *pm = nullptr;
		size_t innerHits = 0;
		std::vector<Object *> asked;
		bool allow(Object &obj) override
		{
			asked.push_back(&obj);
			innerHits += pm->iterateObjectsInRange(*obj.getPosition(), 30.0f, FROM_CENTER_2D, {}, ITER_FASTEST).size();
			return (obj.getID() % 2u) == 0;
		}
		bool beforeDistance() const override { return true; }
	} nested;
	nested.pm = &pm;
	struct Even : PartitionFilter
	{
		bool allow(Object &obj) override { return (obj.getID() % 2u) == 0; }
	} even;
	const Coord3D c{ 640.0f, 640.0f, 0.0f };
	std::vector<ObjectID> withNested, plain;
	for (const PartitionHit &h : pm.iterateObjectsInRange(c, 400.0f, FROM_BOUNDINGSPHERE_2D, { &nested }, ITER_SORTED_NEAR_TO_FAR))
	{
		withNested.push_back(h.object->getID());
	}
	for (const PartitionHit &h : pm.iterateObjectsInRange(c, 400.0f, FROM_BOUNDINGSPHERE_2D, { &even }, ITER_SORTED_NEAR_TO_FAR))
	{
		plain.push_back(h.object->getID());
	}
	CHECK(withNested == plain);
	// the inner queries answered what they answer on their own
	size_t expected = 0;
	for (Object *o : nested.asked)
	{
		expected += pm.iterateObjectsInRange(*o->getPosition(), 30.0f, FROM_CENTER_2D, {}, ITER_FASTEST).size();
	}
	REQUIRE_FALSE(nested.asked.empty());
	CHECK(nested.innerHits == expected);
}

TEST_CASE("uber u2a partition: in a ThreadQueries scope a lookup that would fill a shared geometry cache is refused with a named error; the cached one answers")
{
	Fx f;
	PartitionManager &pm = f.logic->partition();
	// an INERT object never enters the partition (RW 0x68E31F), so its template's geometry is not cached until someone asks for it
	Object *ghost = f.make("Ghost", f.teamOf("Alice"));
	const Coord3D p{ 100.0f, 100.0f, 0.0f };
	ghost->setPosition(&p);
	REQUIRE_FALSE(pm.isRegistered(*ghost));
	{
		PartitionManager::ThreadQueries scope(pm);
		std::string what;
		try
		{
			(void)pm.withinRange(FROM_BOUNDINGSPHERE_2D, p, *ghost, 10.0f);
		}
		catch (const std::logic_error &e)
		{
			what = e.what();
		}
		CHECK(what == "partition: a query in a ThreadQueries scope needs the geometry of template Ghost, which is not cached: ask for it before the parallel phase");
	}
	// asked once on the main thread, the cache holds it and the scope reads it
	CHECK(pm.withinRange(FROM_BOUNDINGSPHERE_2D, p, *ghost, 10.0f));
	PartitionManager::ThreadQueries scope(pm);
	CHECK(pm.withinRange(FROM_BOUNDINGSPHERE_2D, p, *ghost, 10.0f));
	CHECK(pm.geometryOf(*ghost).circle == 5.0f);
}
