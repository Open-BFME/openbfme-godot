// OpenBFME unit tests. GPL-3.0.
// Lane UBER-MT (docs/UBER.md, "UBER-MT"): what the Enhanced logic frame keeps to answer a question sooner gives the answers of the objects themselves: the
// partition entries' copies of their objects' position and geometry, the splash hit's candidates, the contact pairs passed over. No game files.

#include "doctest.h"
#include "LogicTestUtil.h"

#include "Common/JobSystem.h"
#include "GameLogic/Module/CollideModule.h"
#include "GameLogic/Object/EvaDamageNotice.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ParallelUpdate.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

using namespace logictest;

namespace
{
struct LogicThreadsGuard
{
	int before = JobSystem::logic().threadCount();
	~LogicThreadsGuard() { JobSystem::logic().setThreadCount(before); }
};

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
	"End\n";

struct Field : LogicWorld
{
	std::uint32_t seed = 4711u;
	std::vector<ObjectID> ids;
	Field()
	{
		REQUIRE_MESSAGE(loadError.empty(), loadError);
		const std::string err = w.load(kObjects);
		REQUIRE_MESSAGE(err.empty(), err);
		logic->partition().setRegion(0.0f, 0.0f, 1280.0f, 1280.0f);
	}
	std::uint32_t next(std::uint32_t n)
	{
		seed = seed * 1664525u + 1013904223u;
		return (seed >> 12) % n;
	}
	Coord3D place() { return Coord3D{ (float)next(12800u) / 10.0f, (float)next(12800u) / 10.0f, (float)next(20u) }; }
	void populate(int count)
	{
		static const char *const kinds[] = { "Peg", "Peg", "Big", "Ball" };
		for (int i = 0; i < count; ++i)
		{
			Object *o = make(kinds[next(4u)], teamOf(next(2u) ? "Alice" : "Bob"));
			const Coord3D p = place();
			o->setPosition(&p);
			ids.push_back(o->getID());
		}
		logic->runLogicFrame();
	}
	Object &any() { return *logic->findObjectByID(ids[next((std::uint32_t)ids.size())]); }
};

// a round of questions as one list of ids and distance bits
std::vector<std::uint32_t> answers(Field &f, std::uint32_t seed)
{
	const PartitionManager &pm = f.logic->partition();
	const std::uint32_t kept = f.seed;
	f.seed = seed;
	std::vector<std::uint32_t> out;
	const auto add = [&](const Object *o, float d) {
		std::uint32_t bits = 0;
		std::memcpy(&bits, &d, sizeof(bits));
		out.push_back(o ? o->getID() : 0u);
		out.push_back(bits);
	};
	for (int i = 0; i < 300; ++i)
	{
		const Coord3D c = f.place();
		const float radius = 5.0f + (float)f.next(2500u) / 10.0f;
		const DistanceCalculationType type = (DistanceCalculationType)f.next(4u);
		for (const PartitionHit &h : pm.iterateObjectsInRange(c, radius, type, {}, ITER_FASTEST))
		{
			add(h.object, h.distSqr);
		}
		for (const PartitionHit &h : pm.iterateObjectsInRegion(PartitionRegion{ c.x - radius, c.y - radius, c.x + radius, c.y + radius }, {}, ITER_FASTEST))
		{
			add(h.object, h.distSqr);
		}
		float d = -1.0f;
		const Object *o = pm.getClosestObject(c, radius, type, {}, nullptr, &d);
		add(o, o ? d : -1.0f);
	}
	f.seed = kept;
	return out;
}
} // namespace

TEST_CASE("uber-mt: the partition entries' own copies answer like the objects, whatever moved, changed its shape or was overridden since they were made")
{
	Field f;
	f.populate(500);
	PartitionManager &pm = f.logic->partition();
	// reset drops the copies (and the geometries), so the second round reads the objects
	const auto compare = [&](std::uint32_t seed) {
		const std::vector<std::uint32_t> withCopies = answers(f, seed);
		pm.reset();
		const bool same = withCopies == answers(f, seed);
		pm.prepareParallelQueries();
		return same && withCopies == answers(f, seed);
	};
	pm.prepareParallelQueries();
	CHECK(compare(1u));
	for (std::uint32_t round = 0; round < 6; ++round)
	{
		CAPTURE(round);
		for (int i = 0; i < 40; ++i)
		{
			const Coord3D p = f.place();
			f.any().setPosition(&p); // the entry keeps its old cells until the partition's next update, the distance is the new place's
		}
		for (int i = 0; i < 10; ++i)
		{
			f.any().setGeometryInfoFrom(f.any()); // the shape of another object
		}
		CHECK(compare(10u + round));
		if (round % 2u == 0)
		{
			f.logic->runLogicFrame();
			CHECK(compare(20u + round));
		}
	}
	// a map's override of a template: every Peg is wider from now on
	const std::vector<std::uint32_t> before = answers(f, 99u);
	const std::string err = f.w.load("Object Peg\n  GeometryMajorRadius = 30\nEnd\n", INI_LOAD_CREATE_OVERRIDES, "map.ini");
	REQUIRE_MESSAGE(err.empty(), err);
	CHECK(answers(f, 99u) != before);
	CHECK(compare(99u));
}

TEST_CASE("uber-mt: the objects near a splash hit, found on the job pool, hold everything the walk of the whole object list accepts, in the list's order")
{
	LogicThreadsGuard guard;
	Field f;
	f.logic->setSimulationProfile(SimulationProfile::Uber);
	f.populate(3000);
	PartitionManager &pm = f.logic->partition();
	for (const int threads : { 1, 4 })
	{
		JobSystem::logic().setThreadCount(threads);
		for (int i = 0; i < 60; ++i)
		{
			CAPTURE(i);
			if (i % 20 == 0)
			{
				pm.prepareParallelQueries();
			}
			const Coord3D p = f.place();
			f.any().setPosition(&p); // some stand elsewhere than their copies say
			const Coord3D c = f.place();
			const float radius = 1.0f + (float)f.next(1200u) / 10.0f;
			const DistanceCalculationType type = i % 2 ? FROM_BOUNDINGSPHERE_2D : FROM_BOUNDINGSPHERE_3D;
			std::vector<Object *> near;
			f.logic->parallelUpdate().nearObjects(type, c, radius, near);
			std::vector<ObjectID> picked, walked;
			for (const Object *o : near)
			{
				if (pm.withinRange(type, c, *o, radius))
				{
					picked.push_back(o->getID());
				}
			}
			for (const Object *o = f.logic->getFirstObject(); o; o = o->getNextObject())
			{
				if (pm.withinRange(type, c, *o, radius))
				{
					walked.push_back(o->getID());
				}
			}
			CHECK(picked == walked);
			CHECK(near.size() < 1500u); // tolerance: a selection of the 3,000 objects, not the list; how many more than the hits it holds is free
		}
	}
}

TEST_CASE("uber-mt: a contact pair is passed over only when neither side's collide modules can act on the other")
{
	ObjectCollide::PairFacts rider, soldier;
	rider.known = soldier.known = true;
	rider.id = 1;
	soldier.id = 2;
	rider.crusher = 2;
	soldier.crushable = 1;
	CHECK_FALSE(ObjectCollide::pairIsInert(rider, soldier)); // an enemy, as far as the caller says: a crush
	CHECK_FALSE(ObjectCollide::pairIsInert(rider, soldier, true, true));
	CHECK_FALSE(ObjectCollide::pairIsInert(rider, soldier, true, false)); // the rider hates the soldier
	CHECK_FALSE(ObjectCollide::pairIsInert(soldier, rider, false, true)); // the same, the other way round
	CHECK(ObjectCollide::pairIsInert(rider, soldier, false, true)); // the soldier's feelings crush nobody
	CHECK(ObjectCollide::pairIsInert(rider, soldier, false, false));
	rider.crushesAllies = true; // a charge, a rampage
	CHECK_FALSE(ObjectCollide::pairIsInert(rider, soldier, false, false));
	soldier.crushable = 3;
	CHECK(ObjectCollide::pairIsInert(rider, soldier, true, true));

	// HordeMemberCollide: a contact refreshes a horde's melee until it is in it; then only the target itself does
	const Object *const hordeA = reinterpret_cast<const Object *>(std::uintptr_t(64)), *const hordeB = reinterpret_cast<const Object *>(std::uintptr_t(128));
	ObjectCollide::PairFacts a, b;
	a.known = b.known = true;
	a.id = 10;
	b.id = 20;
	a.container = hordeA; // compared, never followed
	b.container = hordeB;
	CHECK(ObjectCollide::pairIsInert(a, b));
	a.meleeHorde = true;
	a.meleeTarget = 30;
	CHECK_FALSE(ObjectCollide::pairIsInert(a, b));
	a.meleeSettled = true;
	CHECK(ObjectCollide::pairIsInert(a, b));
	b.id = 30;
	CHECK_FALSE(ObjectCollide::pairIsInert(a, b));
}

TEST_CASE("uber-mt: the Eva's far frame scan is made once a second for an event and a piece of ground its last scan covered")
{
	EvaDamage::ScanMemory memory;
	const Coord3D here{ 150.0f, 150.0f, 0.0f }, near{ 270.0f, 160.0f, 0.0f }, away{ 510.0f, 150.0f, 0.0f }; // pieces of 140
	CHECK(memory.due("SoldiersUnderAttack", here, 200.0f, 100));
	CHECK_FALSE(memory.due("SoldiersUnderAttack", here, 200.0f, 100));
	CHECK_FALSE(memory.due("SoldiersUnderAttack", near, 200.0f, 104));
	CHECK(memory.due("BuildingUnderAttack", here, 200.0f, 104));
	CHECK(memory.due("SoldiersUnderAttack", away, 200.0f, 104));
	CHECK(memory.due("SoldiersUnderAttack", here, 200.0f, 105));
	CHECK_FALSE(memory.due("SoldiersUnderAttack", here, 200.0f, 109));
	CHECK(memory.due("SoldiersUnderAttack", here, 200.0f, 3)); // an earlier frame: a loaded or a new game
	memory.clear();
	CHECK(memory.due("SoldiersUnderAttack", here, 200.0f, 3));
}
