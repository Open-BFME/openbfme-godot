// OpenBFME unit tests. GPL-3.0.
// TheCollisionManager (GameLogic/Object/CollisionManager.h; RW 0xDE4360, update RW 0xB6E6B0 / BFME2 0xB5A490): which objects are registered, which pairs touch, who is
// told and in which order, what happens to an object that comes or goes while the others are told, the grab's ignored object, and the saved state. The expected
// values follow the RotWK functions cited at each check. Synthetic data (no retail files).

#include "doctest.h"

#include "CombatTestUtil.h"
#include "Horde2TestUtil.h"

#include "Common/SpecialPower.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Module/CollideModule.h"
#include "GameLogic/Module/NotifyCrushModules.h"
#include "GameLogic/Module/SpecialAbilityModules.h"
#include "GameLogic/Object/CollisionManager.h"
#include "GameLogic/Object/PartitionManager.h"

#include <algorithm>
#include <array>
#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace
{
// what the collide modules of the test objects were told, in order: "self<other#n", n the module's place among its object's contact modules
struct Told
{
	std::vector<std::string> lines;
	std::function<void(Object &self, Object &other, int module)> act; // runs inside the call
};
Told *g_told = nullptr;

class ToldCollide : public BehaviorModule, public CollideModuleInterface
{
public:
	OBFME_MODULE_XFER(ToldCollide)
	ToldCollide(Thing *thing, const ModuleData *data)
		: BehaviorModule(thing, data)
	{
	}
	CollideModuleInterface *getCollide() override { return this; }
	bool wouldLikeToCollideWith(const Object &) const override { return false; }
	void onCollide(Object *other, const Coord3D *, const Coord3D *) override
	{
		Object *self = getObject();
		int place = 0;
		for (size_t i = 0; i < self->contactModules().size(); ++i)
		{
			if (self->contactModules()[i] == this)
			{
				place = (int)i + 1;
			}
		}
		g_told->lines.push_back(std::to_string(self->getID()) + "<" + std::to_string(other->getID()) + "#" + std::to_string(place));
		if (g_told->act)
		{
			g_told->act(*self, *other, place);
		}
	}
};
void ToldCollide::xfer(Xfer &x) { xferBehaviorModule(x); }

std::string body(const char *name, const char *kindOf, int radius, int modules)
{
	std::string s = std::string("Object ") + name + "\n  KindOf = " + kindOf + "\n  Geometry = CYLINDER\n  GeometryMajorRadius = " + std::to_string(radius) +
		"\n  GeometryMinorRadius = " + std::to_string(radius) + "\n  GeometryHeight = 20\n";
	for (int i = 0; i < modules; ++i)
	{
		s += "  Behavior = SquishCollide ModuleTag_Told" + std::to_string(i) + "\n  End\n";
	}
	return s + "End\n";
}

const std::string &bodies()
{
	static const std::string s = body("Two", "INFANTRY SELECTABLE", 10, 2) + body("One", "INFANTRY SELECTABLE", 10, 1) + body("Rock", "STRUCTURE IMMOBILE", 10, 1) +
		body("Inert", "INFANTRY INERT", 10, 1) + body("NoTouch", "INFANTRY NO_COLLIDE", 10, 1) + body("HordeBody", "HORDE", 10, 1) +
		body("Wide", "INFANTRY SELECTABLE", 1000, 1);
	return s;
}

// the objects have no AI and no physics: nothing moves them but the test
struct TouchWorld : movetest::MoveWorld
{
	Told told;
	Told *saved = g_told;

	TouchWorld()
		: movetest::MoveWorld(100, 100, bodies().c_str())
	{
		g_told = &told;
		w.modules.bindModuleProc("SquishCollide", MODULETYPE_BEHAVIOR,
			[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> { return std::make_unique<ToldCollide>(thing, data); });
		buildMap();
	}
	~TouchWorld() { g_told = saved; }

	Object *put(const char *name, ObjectID id, float x, float y, float z = 0.0f)
	{
		Object *o = make(name, teamOf("Alice"), id, false);
		move(o, x, y, z);
		return o;
	}
	static void move(Object *o, float x, float y, float z = 0.0f)
	{
		const Coord3D p{ x, y, z };
		o->setPosition(&p);
	}
	CollisionManager &collision() { return logic->collision(); }
	// one logic frame; what was told in it
	std::vector<std::string> frame()
	{
		told.lines.clear();
		frames(1);
		return told.lines;
	}
	std::uint32_t managerHash()
	{
		StateHasher h;
		collision().crc(h);
		return h.value();
	}
};

using namespace horde2test;
using Lines = std::vector<std::string>;
using Contacts = std::vector<std::array<std::uint32_t, 3>>;
constexpr std::uint32_t kUntested = 0, kTouching = 1, kApart = 2;
} // namespace

// RW 0xB6D060: bucket by bucket ((lower << 16) + higher) % 1171 (RW 0xB6D616): (102, 103) 707, (101, 102) 746, (101, 103) 747. In a contact the lower id's object is told
// first; RW 0x68EEC3: every collide module of one object in module order, then the other's. A contact that lasts is told every frame
TEST_CASE("collision manager: the objects that touch are told each frame, bucket by bucket, the lower id first, every module in module order")
{
	TouchWorld w;
	w.put("Two", 101, 500.0f, 500.0f);
	w.put("Two", 102, 515.0f, 500.0f);
	w.put("One", 103, 507.0f, 510.0f);
	const Lines expected = { "102<103#1", "102<103#2", "103<102#1", "101<102#1", "101<102#2", "102<101#1", "102<101#2", "101<103#1", "101<103#2", "103<101#1" };
	for (int frame = 0; frame < 3; ++frame)
	{
		CAPTURE(frame);
		CHECK(w.frame() == expected);
		CHECK(w.collision().touchingLastUpdate() == 3);
	}
	CHECK(w.collision().contacts() == Contacts{ { 102, 103, kTouching }, { 101, 102, kTouching }, { 101, 103, kTouching } });
	CHECK(w.ai->collisionPairsLastFrame() == 3);
}

// RW 0xB6D5E0 links a new contact at the head of its bucket. (101, 102) and (101, 1273) share bucket 746, so which one is told first is what happened to them: the full sort
// of the first update finds them in the order of the lower y ends; after that, the one that touched last
TEST_CASE("collision manager: of two contacts in one bucket the newer one is told first")
{
	TouchWorld w;
	w.put("One", 101, 500.0f, 501.0f);
	Object *b = w.put("One", 102, 500.0f, 502.0f);
	w.put("One", 1273, 500.0f, 500.0f);
	w.frame();
	CHECK(w.collision().contacts() == Contacts{ { 102, 1273, kTouching }, { 101, 102, kTouching }, { 101, 1273, kTouching } });
	// 102 leaves by 25 (one of three records moved, less than 50: the insertion sort) and comes back: its contacts are new ones
	w.move(b, 525.0f, 502.0f);
	CHECK(w.frame() == Lines{ "101<1273#1", "1273<101#1" });
	w.move(b, 500.0f, 502.0f);
	CHECK(w.frame() == Lines{ "102<1273#1", "1273<102#1", "101<102#1", "102<101#1", "101<1273#1", "1273<101#1" });
	// the same places, but 1273 is the one that left and came back
	Object *c = w.logic->findObjectByID(1273);
	w.move(c, 525.0f, 500.0f);
	CHECK(w.frame() == Lines{ "101<102#1", "102<101#1" });
	w.move(c, 500.0f, 500.0f);
	CHECK(w.frame() == Lines{ "102<1273#1", "1273<102#1", "101<1273#1", "1273<101#1", "101<102#1", "102<101#1" });
	CHECK(w.collision().rebuilds() == 1);
	// a load keeps the order in the bucket
	XferSave saved;
	w.collision().xfer(saved);
	XferLoad load(saved.data());
	w.collision().xfer(load);
	w.collision().loadPostProcess();
	CHECK(w.frame() == Lines{ "102<1273#1", "1273<102#1", "101<1273#1", "1273<101#1", "101<102#1", "102<101#1" });
}

// RW 0xB6CF90 / 0xB6D060: a contact is tested with the two geometries when one of them moved; overlapping bounds alone tell nobody
TEST_CASE("collision manager: a pair whose bounds overlap is tested with its geometry, once after each move")
{
	TouchWorld w;
	Object *a = w.put("One", 101, 500.0f, 500.0f);
	Object *b = w.put("One", 102, 515.0f, 515.0f); // 21.2 apart, radii 10 + 10
	CHECK(w.frame().empty());
	CHECK(w.collision().contacts() == Contacts{ { 101, 102, kApart } });
	w.move(b, 514.0f, 514.0f); // 19.8
	CHECK(w.collision().contacts() == Contacts{ { 101, 102, kApart } }); // looked at again in the next update
	CHECK(w.frame() == Lines{ "101<102#1", "102<101#1" });
	w.move(a, 500.0f, 500.0f, 21.0f); // above the other's 20
	CHECK(w.frame().empty());
	CHECK(w.collision().contacts() == Contacts{ { 101, 102, kApart } });
	w.move(a, 500.0f, 500.0f, 19.0f);
	CHECK(w.frame() == Lines{ "101<102#1", "102<101#1" });
	w.move(a, 490.0f, 500.0f); // 24 apart on x: no bounds overlap there, on y they do
	CHECK(w.frame().empty());
	CHECK(w.collision().contactCount() == 0);
	CHECK(w.collision().pairCount() == 1);
	w.move(a, 490.0f, 490.0f); // nor on y
	CHECK(w.frame().empty());
	CHECK(w.collision().pairCount() == 0);
}

// RW 0x68E3C7 .. 0x68E411: not INERT, not NO_COLLIDE; a HORDE only with AIData HordesWaitForHordes. RW 0xB6CB80: an object that has a record keeps it. RW 0x68C18F: out with the world
TEST_CASE("collision manager: an object is registered while it is in the world, unless it is INERT, NO_COLLIDE or a HORDE without HordesWaitForHordes")
{
	TouchWorld w;
	Object *a = w.put("One", 101, 500.0f, 500.0f);
	Object *b = w.put("One", 102, 505.0f, 500.0f);
	Object *inert = w.put("Inert", 103, 505.0f, 500.0f);
	Object *noTouch = w.put("NoTouch", 104, 505.0f, 500.0f);
	w.logic->settings().hordesWaitForHordes = false;
	Object *horde = w.put("HordeBody", 105, 505.0f, 500.0f);
	w.logic->settings().hordesWaitForHordes = true;
	Object *waiting = w.put("HordeBody", 106, 700.0f, 700.0f);
	CHECK(w.collision().isRegistered(*a));
	CHECK(w.collision().isRegistered(*b));
	CHECK_FALSE(w.collision().isRegistered(*inert));
	CHECK_FALSE(w.collision().isRegistered(*noTouch));
	CHECK_FALSE(w.collision().isRegistered(*horde));
	CHECK(w.collision().isRegistered(*waiting));
	CHECK(w.collision().recordCount() == 3);
	w.collision().registerObject(*a);
	CHECK(w.collision().recordCount() == 3);
	CHECK(w.frame() == Lines{ "101<102#1", "102<101#1" });

	w.logic->friend_containLeaveWorld(*b);
	CHECK_FALSE(w.collision().isRegistered(*b));
	CHECK(w.collision().recordCount() == 2);
	CHECK(w.collision().contactCount() == 0);
	CHECK(w.collision().pairCount() == 0);
	CHECK(w.frame().empty());
	w.logic->friend_containEnterWorld(*b);
	CHECK(w.collision().isRegistered(*b));
	CHECK(w.frame() == Lines{ "101<102#1", "102<101#1" });

	w.logic->destroyObject(a);
	w.frame();
	CHECK(w.collision().recordCount() == 2);
	CHECK(w.collision().contactCount() == 0);
	w.logic->reset();
	CHECK(w.collision().recordCount() == 0);
}

// RW 0x69A89D: ~Object takes the object out of the manager whether it is in the world or not (a CritterEmitterUpdate, RW 0x8CD24C, registers without looking)
TEST_CASE("collision manager: an object registered while it is out of the world leaves with its destructor")
{
	TouchWorld w;
	w.put("One", 101, 500.0f, 500.0f);
	Object *b = w.put("One", 102, 505.0f, 500.0f);
	w.logic->friend_containLeaveWorld(*b);
	w.collision().registerObject(*b);
	CHECK(w.collision().recordCount() == 2);
	w.logic->destroyObject(b);
	w.frames(1);
	CHECK(w.logic->findObjectByID(102) == nullptr);
	CHECK(w.collision().recordCount() == 1);
	CHECK(w.frame().empty());
}

// RW 0x68EEA5: the group is 1 for IMMOBILE, else the container, else the object itself; two of one group never pair (RW 0xB6D730). A changed group places the record anew (RW 0xB6C7D0)
TEST_CASE("collision manager: buildings never pair with each other, nor a container with what it holds, nor its passengers among themselves")
{
	TouchWorld w;
	w.put("Rock", 101, 500.0f, 500.0f);
	w.put("Rock", 102, 505.0f, 500.0f);
	w.put("One", 103, 510.0f, 500.0f);
	CHECK(w.frame() == Lines{ "102<103#1", "103<102#1", "101<103#1", "103<101#1" });
	CHECK(w.collision().pairCount() == 2);

	Object *box = w.put("One", 201, 800.0f, 500.0f);
	Object *in1 = w.put("One", 202, 805.0f, 500.0f);
	Object *in2 = w.put("One", 203, 810.0f, 500.0f);
	in1->friend_setContainedBy(box);
	in2->friend_setContainedBy(box);
	w.frame();
	CHECK(w.collision().contactCount() == 2); // the first three objects'
	for (Object *o : { in1, in2 })
	{
		o->friend_setContainedBy(nullptr);
		w.logic->markMoved(*o);
	}
	w.told.lines.clear();
	w.frames(1);
	CHECK(w.collision().contactCount() == 5);
	CHECK(std::count(w.told.lines.begin(), w.told.lines.end(), "202<203#1") == 1);
	CHECK(std::count(w.told.lines.begin(), w.told.lines.end(), "201<202#1") == 1);
	in1->friend_setContainedBy(box);
	in2->friend_setContainedBy(box);
	w.logic->markMoved(*in1);
	w.logic->markMoved(*in2);
	w.frame();
	CHECK(w.collision().contactCount() == 2);
	in1->friend_setContainedBy(nullptr);
	in2->friend_setContainedBy(nullptr);
}

// RW 0xB6D560 during an update only takes the object off its record: the rest of the walk skips it (RW 0xB6D060), the next update drops it (RW 0xB6CF90 / 0xB6D8A0). A new
// object waits for the next update too
TEST_CASE("collision manager: an object that leaves while the others are told is told nothing more; one that comes is met in the next frame")
{
	TouchWorld w;
	w.put("Two", 101, 500.0f, 500.0f);
	w.put("Two", 102, 505.0f, 500.0f);
	Object *c = w.put("Two", 103, 510.0f, 500.0f);
	w.told.act = [&](Object &self, Object &other, int module) {
		if (self.getID() == 102 && other.getID() == 103 && module == 1)
		{
			w.logic->friend_containLeaveWorld(*c);
			CHECK_FALSE(w.collision().isRegistered(*c));
			CHECK(w.collision().recordCount() == 3);
			w.put("One", 104, 500.0f, 500.0f);
			CHECK(w.collision().recordCount() == 4);
		}
	};
	// (102, 103) is the first contact: 102 finishes its modules, 103 is not told, nor is (101, 103) met
	CHECK(w.frame() == Lines{ "102<103#1", "102<103#2", "101<102#1", "101<102#2", "102<101#1", "102<101#2" });
	w.told.act = nullptr;
	// buckets: (102, 104) 708, (101, 102) 746, (101, 104) 748
	CHECK(w.frame() == Lines{ "102<104#1", "102<104#2", "104<102#1", "101<102#1", "101<102#2", "102<101#1", "102<101#2", "101<104#1", "101<104#2", "104<101#1" });
	CHECK(w.collision().recordCount() == 3);
}

// RW 0x68EEC3: the status NO_COLLISIONS (4) is asked before every module of the object that is told; the other side is still told
TEST_CASE("collision manager: NO_COLLISIONS stops an object's modules, also from inside a call")
{
	TouchWorld w;
	Object *a = w.put("Two", 101, 500.0f, 500.0f);
	w.put("Two", 102, 505.0f, 500.0f);
	const unsigned noCollisions = (unsigned)CombatNames::statuses().noCollisions;
	w.told.act = [&](Object &self, Object &, int) {
		if (&self == a)
		{
			a->setStatus(noCollisions, true);
		}
	};
	CHECK(w.frame() == Lines{ "101<102#1", "102<101#1", "102<101#2" });
	w.told.act = nullptr;
	CHECK(w.frame() == Lines{ "102<101#1", "102<101#2" });
	a->setStatus(noCollisions, false);
	CHECK(w.frame() == Lines{ "101<102#1", "101<102#2", "102<101#1", "102<101#2" });
}

// RW 0x68EECA .. 0x68EEE2 (BFME2 0x68E868): an object is not told of the one it ignores (+ 0x4A4), and nobody is told of an object that ignores anything
TEST_CASE("collision manager: an object that ignores another is told of the rest, and the rest is not told of it")
{
	TouchWorld w;
	Object *a = w.put("One", 101, 500.0f, 500.0f);
	w.put("One", 102, 505.0f, 500.0f);
	w.put("One", 103, 495.0f, 500.0f);
	const std::uint32_t before = w.logic->computeStateHash();
	a->setIgnoredCollider(102);
	CHECK(w.logic->computeStateHash() != before);
	CHECK(w.frame() == Lines{ "102<103#1", "103<102#1", "101<103#1" });
	a->setIgnoredCollider(INVALID_ID);
	CHECK(w.frame() == Lines{ "102<103#1", "103<102#1", "101<102#1", "102<101#1", "101<103#1", "103<101#1" });
}

// both ways to keep the pairs (the insertion sort RW 0xB6D8A0 of small moves, the full sort RW 0xB6C930 when many records or one far move) find exactly the pairs a test of
// every pair against every other finds
TEST_CASE("collision manager: over 150 frames of moves the told pairs are exactly the pairs whose geometry overlaps")
{
	TouchWorld w;
	std::vector<Object *> objects;
	std::uint32_t seed = 12345;
	const auto random = [&seed](std::uint32_t n) {
		seed = seed * 1664525u + 1013904223u;
		return (seed >> 16) % n;
	};
	for (ObjectID id = 101; id <= 150; ++id)
	{
		objects.push_back(w.put("One", id, 400.0f + (float)random(2000) * 0.1f, 400.0f + (float)random(2000) * 0.1f));
	}
	size_t most = 0;
	for (int frame = 0; frame < 150; ++frame)
	{
		CAPTURE(frame);
		const std::uint32_t movers = frame % 10 == 0 ? 50 : random(8);
		for (std::uint32_t i = 0; i < movers; ++i)
		{
			Object *o = objects[random(50)];
			const Coord3D p = *o->getPosition();
			const bool far = random(40) == 0;
			const float x = far ? 400.0f + (float)random(2000) * 0.1f : p.x + (float)random(200) * 0.1f - 10.0f;
			const float y = far ? 400.0f + (float)random(2000) * 0.1f : p.y + (float)random(200) * 0.1f - 10.0f;
			w.move(o, x, y);
		}
		std::set<std::pair<ObjectID, ObjectID>> expected;
		std::vector<std::string> lines;
		for (Object *a : objects)
		{
			for (Object *b : objects)
			{
				if (a->getID() < b->getID() && NotifyCrushModules::geometriesOverlap(a->geometryShapes(), *a->getPosition(), a->getOrientation(), b->geometryShapes(),
				                                                                     *b->getPosition(), b->getOrientation()))
				{
					expected.emplace(a->getID(), b->getID());
					lines.push_back(std::to_string(a->getID()) + "<" + std::to_string(b->getID()) + "#1");
					lines.push_back(std::to_string(b->getID()) + "<" + std::to_string(a->getID()) + "#1");
				}
			}
		}
		Lines told = w.frame();
		std::set<std::pair<ObjectID, ObjectID>> touching;
		for (const std::array<std::uint32_t, 3> &c : w.collision().contacts())
		{
			REQUIRE(c[2] != kUntested);
			if (c[2] == kTouching)
			{
				touching.emplace(c[0], c[1]);
			}
		}
		REQUIRE(touching == expected);
		std::sort(told.begin(), told.end());
		std::sort(lines.begin(), lines.end());
		REQUIRE(told == lines);
		most = std::max(most, expected.size());
	}
	CHECK(most > 20);                        // tolerance: a crowd, so that the comparison means something
	CHECK(w.collision().rebuilds() > 1);     // tolerance: both ways ran: a full sort more than the first one
	CHECK(w.collision().rebuilds() < 100);   // tolerance: and frames without one
}

// from a coordinate of 2^24 on, "lower + 1" (RW 0xB6C7D0) can be lower itself, and the full sort, which is not stable, can then put the upper end first. The target writes through
// a null link there (RW 0xB6D8A0's sweep); here the record is met like any other
TEST_CASE("collision manager: an object so far out that both its ends have one value is still met")
{
	TouchWorld w;
	const float far = 268435520.0f; // 2^28 + 64: the next float is 32 away, so 102's lower and upper x are both this
	w.put("Wide", 101, far, 500.0f);
	Object *b = w.put("One", 102, far, 500.0f);
	CHECK(w.frame() == Lines{ "101<102#1", "102<101#1" });
	w.move(b, far, 800.0f); // 300: weight 13 of 2 records, a full sort from the lists' present order: 102's upper x comes before its lower
	CHECK(w.frame() == Lines{ "101<102#1", "102<101#1" });
	CHECK(w.collision().rebuilds() == 2);
	w.move(b, far, 500.0f);
	CHECK(w.frame() == Lines{ "101<102#1", "102<101#1" });
	CHECK(w.collision().rebuilds() == 3);
}

// SquishCollide of a body without an AI: the Uber passes pair AI units only, the target's manager every registered object
TEST_CASE("collision manager: a charging rider tramples a footman that has no AI")
{
	const auto run = [](SimulationProfile profile) {
		std::string stump = "Object Stump\n  KindOf = INFANTRY SELECTABLE SCORE\n  CrushableLevel = 0\n  Geometry = CYLINDER\n  GeometryMajorRadius = 8\n  GeometryMinorRadius = 8\n"
							"  GeometryHeight = 20\n  ArmorSet\n    Conditions = None\n    Armor = NoArmor\n  End\n  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n"
							"  Behavior = SquishCollide ModuleTag_Squish\n  End\nEnd\n";
		combattest::CombatWorld w((std::string(kCrushObjects) + stump).c_str());
		w.logic->setSimulationProfile(profile);
		REQUIRE(w.w.load(kCrushWeapons, INI_LOAD_OVERWRITE, "weapon2.ini").empty());
		w.combat().setAutoAcquireEnabled(false);
		Object *rider = w.unit("Rider", 'A', 200, 300);
		w.unit("Stump", 'B', 300, 300);
		w.frames(2);
		rider->getAIUpdateInterface()->aiMoveToPosition(Coord3D{ 400.0f, 300.0f, 0.0f }, CMD_FROM_PLAYER);
		w.runUntil([&] { return w.combat().counters().crushes > 0; }, 100);
		return w.combat().counters().crushes;
	};
	CHECK(run(SimulationProfile::Faithful) == 1);
	CHECK(run(SimulationProfile::Uber) == 0);
}

TEST_CASE("collision manager: the Uber profile neither updates nor hashes it; a game that changes to Faithful has every object in it")
{
	TouchWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.put("One", 101, 500.0f, 500.0f);
	w.put("One", 102, 505.0f, 500.0f);
	for (int i = 0; i < 3; ++i)
	{
		CHECK(w.frame().empty());
	}
	CHECK(w.collision().recordCount() == 2);
	CHECK(w.collision().contactCount() == 0);
	w.logic->setSimulationProfile(SimulationProfile::Faithful);
	CHECK(w.frame() == Lines{ "101<102#1", "102<101#1" });
	const std::uint32_t faithful = w.logic->computeStateHash();
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	const std::uint32_t uber = w.logic->computeStateHash();
	w.collision().reset(); // whatever it holds
	CHECK(w.logic->computeStateHash() == uber);
	CHECK(uber != faithful);
}

// ---- the snapshot -------------------------------------------------------------------------------------------------------------------------------------------

namespace
{
// ten frames of a crowd: small moves, a far one, an object that leaves for good and one that comes
Lines crowdFrames(TouchWorld &w, int from, int count)
{
	Lines all;
	for (int f = from; f < from + count; ++f)
	{
		for (ObjectID id = 101; id <= 112; ++id)
		{
			Object *o = w.logic->findObjectByID(id);
			if (o && (f + (int)id) % 3 == 0)
			{
				const Coord3D p = *o->getPosition();
				w.move(o, p.x + (float)((f * 7 + (int)id * 5) % 11) - 5.0f, p.y + (float)((f * 5 + (int)id * 3) % 9) - 4.0f);
			}
		}
		if (f == 4)
		{
			w.move(w.logic->findObjectByID(104), 560.0f, 560.0f);
		}
		for (const std::string &line : w.frame())
		{
			all.push_back(std::to_string(f) + ":" + line);
		}
	}
	return all;
}

void crowd(TouchWorld &w)
{
	for (ObjectID id = 101; id <= 112; ++id)
	{
		w.put(id % 2 ? "Two" : "One", id, 500.0f + (float)(id % 4) * 9.0f, 500.0f + (float)(id % 5) * 9.0f);
	}
}
} // namespace

TEST_CASE("collision manager: a loaded game has the saved hash and tells the same objects in the same order as the game that went on")
{
	Lines went;
	std::uint32_t wentHash = 0;
	{
		TouchWorld w;
		crowd(w);
		crowdFrames(w, 0, 10);
		went = crowdFrames(w, 10, 10);
		wentHash = w.logic->computeStateHash();
	}
	REQUIRE(went.size() > 100); // tolerance: a crowd that touches

	TouchWorld w;
	crowd(w);
	crowdFrames(w, 0, 10);
	const Contacts contacts = w.collision().contacts();
	const std::uint32_t manager = w.managerHash(), total = w.logic->computeStateHash();
	std::vector<std::uint8_t> bytes;
	std::string error;
	REQUIRE_MESSAGE(w.logic->saveSnapshot(bytes, &error), error);
	crowdFrames(w, 10, 4); // the game goes elsewhere before the load
	CHECK(w.managerHash() != manager);
	REQUIRE_MESSAGE(w.logic->loadSnapshot(bytes, &error), error);
	CHECK(w.collision().contacts() == contacts);
	CHECK(w.managerHash() == manager);
	CHECK(w.logic->computeStateHash() == total);
	std::vector<std::uint8_t> again;
	REQUIRE_MESSAGE(w.logic->saveSnapshot(again, &error), error);
	CHECK(again == bytes);
	CHECK(crowdFrames(w, 10, 10) == went);
	CHECK(w.logic->computeStateHash() == wentHash);
}

// a save between an object's leaving in the update and the next one holds its record without an object; the moved ones wait on the dirty list. Both are saved
TEST_CASE("collision manager: a save keeps the record of an object that left in the last update and the records that wait for the next")
{
	TouchWorld w;
	Object *a = w.put("One", 101, 500.0f, 500.0f);
	Object *b = w.put("One", 102, 505.0f, 500.0f);
	w.put("One", 103, 510.0f, 500.0f);
	w.told.act = [&](Object &self, Object &, int) {
		if (&self == b && w.collision().isRegistered(*b))
		{
			w.logic->friend_containLeaveWorld(*b);
		}
	};
	w.frame();
	w.told.act = nullptr;
	w.move(a, 503.0f, 500.0f);
	CHECK(w.collision().recordCount() == 3);
	const std::uint32_t manager = w.managerHash();
	const Contacts contacts = w.collision().contacts();
	CHECK(contacts.size() == 3);
	std::vector<std::uint8_t> bytes;
	std::string error;
	REQUIRE_MESSAGE(w.logic->saveSnapshot(bytes, &error), error);
	for (int run = 0; run < 2; ++run)
	{
		CAPTURE(run);
		REQUIRE_MESSAGE(w.logic->loadSnapshot(bytes, &error), error);
		CHECK(w.collision().recordCount() == 3);
		CHECK_FALSE(w.collision().isRegistered(*w.logic->findObjectByID(102)));
		CHECK(w.managerHash() == manager);
		CHECK(w.collision().contacts() == contacts);
		CHECK(w.frame() == Lines{ "101<103#1", "103<101#1" });
		CHECK(w.collision().recordCount() == 2);
		CHECK(w.collision().rebuilds() == 1);
	}
}

// PartitionManager::xfer version 1: every save made before the collision manager, and the Uber profile's. The objects are registered anew, as the target does after every load
// (its CHUNK_Partition saves nothing of it), and the hash is the one that save recorded
TEST_CASE("collision manager: a save made before it loads with its own hash, and every object in the world is met again")
{
	TouchWorld w;
	w.put("One", 101, 500.0f, 500.0f);
	w.put("One", 102, 505.0f, 500.0f);
	Object *away = w.put("One", 103, 505.0f, 505.0f);
	w.frames(3);
	w.logic->friend_containLeaveWorld(*away);
	std::vector<std::uint8_t> current, uber;
	std::string error;
	REQUIRE_MESSAGE(w.logic->saveSnapshot(current, &error), error);
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	REQUIRE_MESSAGE(w.logic->saveSnapshot(uber, &error), error);
	w.logic->setSimulationProfile(SimulationProfile::Faithful);
	// the older save: the Uber profile's bytes with the profile put back to Faithful (the first difference of the two saves, in the core block)
	size_t profile = 0;
	while (profile < uber.size() && uber[profile] == current[profile])
	{
		++profile;
	}
	XferSave manager;
	w.collision().xfer(manager);
	REQUIRE(current.size() == uber.size() + manager.data().size()); // the manager's state is all that a Faithful save adds
	REQUIRE(uber[profile] == (std::uint8_t)SimulationProfile::Uber);
	REQUIRE(current[profile] == (std::uint8_t)SimulationProfile::Faithful);
	std::vector<std::uint8_t> older = uber;
	older[profile] = current[profile];

	StateHasher partition;
	w.logic->partition().crc(partition);
	REQUIRE_MESSAGE(w.logic->loadSnapshot(older, &error), error);
	CHECK_FALSE(w.logic->uber());
	std::vector<GameLogic::StateHashSection> sections;
	w.logic->computeStateHashBreakdown(sections, nullptr);
	int found = 0;
	for (const GameLogic::StateHashSection &s : sections)
	{
		if (s.name == "partition manager")
		{
			++found;
			CHECK(s.value == partition.value()); // nothing of the collision manager in it
		}
	}
	CHECK(found == 1);
	CHECK(w.collision().isRegistered(*w.logic->findObjectByID(101)));
	CHECK(w.collision().isRegistered(*w.logic->findObjectByID(102)));
	CHECK_FALSE(w.collision().isRegistered(*w.logic->findObjectByID(103)));
	CHECK(w.collision().contactCount() == 0);
	CHECK(w.frame() == Lines{ "101<102#1", "102<101#1" });

	// a CritterEmitterUpdate that is reloading has taken its object out of the manager: it stays out (the module saves that)
	w.logic->findObjectByID(102)->friend_setOutOfCollisionManager(true);
	w.collision().loadWithoutState();
	w.collision().loadPostProcess();
	CHECK(w.collision().isRegistered(*w.logic->findObjectByID(101)));
	CHECK_FALSE(w.collision().isRegistered(*w.logic->findObjectByID(102)));
	CHECK(w.frame().empty());
}

TEST_CASE("collision manager: a damaged state is refused by name and changes nothing")
{
	TouchWorld w;
	w.put("One", 101, 500.0f, 500.0f);
	w.put("One", 102, 505.0f, 500.0f);
	w.put("One", 103, 540.0f, 500.0f); // on y only
	w.frames(2);
	XferSave saved;
	w.collision().xfer(saved);
	const std::vector<std::uint8_t> good = saved.data();
	const std::uint32_t before = w.managerHash();
	const auto load = [&](const std::vector<std::uint8_t> &bytes) -> std::string {
		try
		{
			XferLoad x(bytes);
			w.collision().xfer(x);
			w.collision().loadPostProcess();
		}
		catch (const XferException &e)
		{
			w.collision().loadWithoutState(); // GameState drops the load; the next one starts clean
			return e.what();
		}
		return "";
	};
	const auto with = [&](size_t at, std::uint32_t value) {
		std::vector<std::uint8_t> bytes = good;
		for (size_t i = 0; i < 4; ++i)
		{
			bytes[at + i] = (std::uint8_t)(value >> (8 * i));
		}
		return bytes;
	};
	CHECK(load(good).empty());
	CHECK(w.managerHash() == before);
	// version, rebuild, the record count, then per record id, group, gone, placed and four bounds (26 bytes); the dirty list (empty); two axis lists of six ends; the pairs
	// (101, 102) on both axes, (101, 103) and (102, 103) on y; the one contact
	const size_t records = 6, dirty = records + 3 * 26, axes = dirty + 4, pairs = axes + 2 * (4 + 6 * 4), contacts = pairs + 4 + 3 * 12;
	REQUIRE(good.size() == contacts + 4 + 12);
	const std::pair<std::vector<std::uint8_t>, const char *> damaged[] = {
		{ with(records, 999), "the record of object 999 has no object in the loaded game" },
		{ with(records, 102), "object 102 has two records" },
		{ with(axes + 4, 6), "an axis list names end 6 twice or without a placed record" },
		{ with(axes + 4, 5), "an axis list names end 5 twice or without a placed record" },
		{ with(pairs + 4, 3), "a pair is out of range or listed twice" },
		{ with(pairs + 12, 3), "a pair is out of range or listed twice" },
		{ with(contacts + 4, 3), "a contact is out of range or listed twice" },
		{ with(contacts + 12, 3), "a contact is out of range or listed twice" },
	};
	for (const auto &d : damaged)
	{
		CAPTURE(d.second);
		CHECK(load(d.first) == std::string("collision manager: ") + d.second);
		CHECK(w.managerHash() == before);
	}
	std::vector<std::uint8_t> cut = good;
	cut.pop_back();
	CHECK_FALSE(load(cut).empty());
	CHECK(w.managerHash() == before);
	std::vector<std::uint8_t> later = good;
	later[0] = 2;
	CHECK_FALSE(load(later).empty());
	CHECK(w.managerHash() == before);
	CHECK(w.frame() == Lines{ "101<102#1", "102<101#1" });
}

// ---- the grab (RW 0x853A47 .. 0x853A71, RW 0x85325A) ------------------------------------------------------------------------------------------------------------

namespace
{
const char kGrabPowers[] = "SpecialPower CollisionTestGrab\n Enum = SPECIAL_GRAB_PASSENGER\n ReloadTime = 0\nEnd\n"
						   "SpecialPower CollisionTestKnife\n Enum = SPECIAL_KNIFE_ATTACK\n ReloadTime = 0\nEnd\n";

std::string grabber(const std::string &name, const std::string &power)
{
	return "Object " + name + "\n KindOf = MONSTER SELECTABLE CAN_ATTACK\n Geometry = CYLINDER\n GeometryMajorRadius = 10\n GeometryHeight = 30\n"
							  " Body = ActiveBody ModuleTag_Body\n  MaxHealth = 500\n End\n Behavior = AIUpdateInterface ModuleTag_AI\n End\n"
							  " Behavior = PhysicsBehavior ModuleTag_Physics\n End\n"
							  " LocomotorSet\n  Locomotor = WalkerLoco\n  Condition = SET_NORMAL\n  Speed = 30\n End\n"
							  " Behavior = SpecialAbilityUpdate ModuleTag_Ability\n  SpecialPowerTemplate = " +
		power + "\n  StartAbilityRange = 8\n  UnpackTime = 300\n  PackTime = 300\n End\nEnd\n";
}

struct GrabWorld : combattest::CombatWorld
{
	SpecialPowerStore powers;
	SpecialPowerStore *savedPowers = TheSpecialPowerStore;

	GrabWorld()
	{
		TheSpecialPowerStore = &powers;
		w.fx.env.blocks.registerBlock("SpecialPower", [](INI *ini) { SpecialPowerStore::parseSpecialPowerDefinitionGlobal(ini); });
		std::string err = w.load(kGrabPowers, INI_LOAD_OVERWRITE, "grabpowers.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		err = w.load(grabber("Grabber", "CollisionTestGrab") + grabber("Knifer", "CollisionTestKnife"), INI_LOAD_OVERWRITE, "grabbers.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		combat().setAutoAcquireEnabled(false);
	}
	~GrabWorld() { TheSpecialPowerStore = savedPowers; }

	SpecialAbilityUpdate *start(Object *caster, Object *target)
	{
		SpecialAbilityUpdate *ability = dynamic_cast<SpecialAbilityUpdate *>(caster->findModule("SpecialAbilityUpdate"));
		REQUIRE(ability);
		ability->initiateIntentToDoSpecialPower(ability->abilityData()->m_specialPowerTemplate, target, nullptr, 0, 0);
		return ability;
	}
};
} // namespace

TEST_CASE("collision manager grab: a grabber ignores the target it walks up to, a horde for one of its men, and nothing once the grab has ended; other powers ignore nothing")
{
	GrabWorld w;
	Object *grab = w.unit("Grabber", 'A', 200, 200);
	Object *grab2 = w.unit("Grabber", 'A', 200, 500);
	Object *grab3 = w.unit("Grabber", 'A', 200, 800);
	Object *knife = w.unit("Knifer", 'A', 600, 200);
	Object *prey = w.unit("Dummy", 'B', 400, 200);
	Object *horde = w.unit("ArcherHorde", 'B', 400, 500);
	Object *prey3 = w.unit("Dummy", 'B', 400, 800);
	w.frames(2);
	REQUIRE(horde->getContain());
	REQUIRE_FALSE(horde->getContain()->getContainedItemsList()->empty());
	Object *man = horde->getContain()->getContainedItemsList()->front();
	SpecialAbilityUpdate *ability = w.start(grab, prey);
	SpecialAbilityUpdate *ability2 = w.start(grab2, man);
	w.start(grab3, prey3);
	w.start(knife, prey);
	CHECK(grab->ignoredCollider() == INVALID_ID); // the walk has not begun
	w.frames(2);
	CHECK(grab->ignoredCollider() == prey->getID());
	CHECK(grab2->ignoredCollider() == horde->getID());
	CHECK(grab3->ignoredCollider() == prey3->getID());
	CHECK(knife->ignoredCollider() == INVALID_ID);
	ability->finishAbility(false, true);
	CHECK(grab->ignoredCollider() == INVALID_ID);
	ability2->finishAbility(false, false);
	CHECK(grab2->ignoredCollider() == INVALID_ID);
	w.logic->destroyObject(prey3); // RW 0x85325A comes before the test for a target that is gone
	w.frames(2);
	CHECK(grab3->ignoredCollider() == INVALID_ID);
}

// Object::xfer version 7, written only while an object is ignored: every other object keeps its block
TEST_CASE("collision manager grab: the ignored object is saved and hashed while there is one")
{
	GrabWorld w;
	Object *grab = w.unit("Grabber", 'A', 200, 200);
	Object *prey = w.unit("Dummy", 'B', 400, 200);
	w.frames(2);
	const ObjectID id = grab->getID(), preyId = prey->getID();
	XferSave none;
	grab->xfer(none);
	CHECK((int)none.data().front() == 2); // as before: this object has none of what versions 3 to 6 add
	w.start(grab, prey);
	w.frames(2);
	REQUIRE(grab->ignoredCollider() == preyId);
	XferSave some;
	grab->xfer(some);
	CHECK((int)some.data().front() == 7);
	const std::uint32_t hash = w.hash();
	std::vector<std::uint8_t> bytes, again;
	std::string error;
	REQUIRE_MESSAGE(w.logic->saveSnapshot(bytes, &error), error);
	w.byId(id)->setIgnoredCollider(INVALID_ID);
	CHECK(w.hash() != hash);
	REQUIRE_MESSAGE(w.logic->loadSnapshot(bytes, &error), error);
	CHECK(w.byId(id)->ignoredCollider() == preyId);
	CHECK(w.hash() == hash);
	REQUIRE_MESSAGE(w.logic->saveSnapshot(again, &error), error);
	CHECK(again == bytes);
}
