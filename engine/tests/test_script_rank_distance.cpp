// OpenBFME unit tests. GPL-3.0.
// Lane RANK-DIST: the map script conditions NAMED_RANK_LEVEL (172, RW 0x7E9EB0), ANY_HERO_REACHED_RANK (176, RW 0x7E91B1) and
// PLAYER_HAS_NUMBER_UNITS_DISTANCE_FROM_OBJECT (161, RW 0x7E6C7C with its callback RW 0x7E6C0F). Synthetic INI only; no game data.
//
// Every expectation is the retail branch it is ported from (ScriptConditions.cpp cites them), never this engine's own output. The ranks are set through
// RW 0x79D72A (ExperienceTracker::setRank), as the other fixtures without ExperienceLevel data do (Horde2TestUtil.h).

#include "doctest.h"
#include "Horde2TestUtil.h"
#include "LogicTestUtil.h"
#include "ScriptTestUtil.h"

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/Team.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/LogicModules.h"
#include "GameLogic/Object/ExperienceTracker.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ScriptEngine/ScriptConditions.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"
#include "GameLogic/ScriptEngine/ScriptTemplates.h"

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

using namespace scripttest;

namespace
{
// one template per KindOf case of ThingTemplate::isKindOfUnit (RW 0x6618E6): the five unit kinds count, a unit kind with STRUCTURE / INERT / HORDE and an
// object with no unit kind do not; RDHero is an INFANTRY HERO (KindOf 90, template + 0x113 bit 2)
std::string object(const char *name, const char *kinds)
{
	return std::string("Object ") + name + "\n  KindOf = " + kinds +
		"\n  Geometry = CYLINDER\n  GeometryMajorRadius = 8\n  GeometryHeight = 20\n  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\nEnd\n";
}

const std::string kRankDistObjects = object("RDSoldier", "INFANTRY SELECTABLE") + object("RDRider", "CAVALRY SELECTABLE") +
	object("RDMonster", "MONSTER SELECTABLE") + object("RDMachine", "MACHINE SELECTABLE") + object("RDBird", "AIRCRAFT SELECTABLE") +
	object("RDHero", "INFANTRY HERO SELECTABLE") + object("RDKeep", "STRUCTURE SELECTABLE") + object("RDTower", "INFANTRY STRUCTURE SELECTABLE") +
	object("RDInert", "INFANTRY INERT") + object("RDHordeKind", "INFANTRY HORDE SELECTABLE") + object("RDPlain", "SELECTABLE");

struct RankDistWorld : ScriptGame
{
	RankDistWorld()
	{
		LogicModules::registerAll(lw.w.modules);
		const std::string err = lw.w.load(kRankDistObjects, INI_LOAD_OVERWRITE, "rankdist.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		lw.logic->partition().setRegion(0.0f, 0.0f, 1000.0f, 1000.0f);
		lw.logic->settings().bodyThresholdsLoaded = true; // test-world convention (MoveTestUtil, test_script_threat.cpp)
		lw.logic->settings().unitDamagedThreshold = 0.65f;
		lw.logic->settings().unitReallyDamagedThreshold = 0.4f;
		start();
	}
	// an object of `team` at (x, y, z), named when `name` is given; not completed as a horde (RDHordeKind has no contain)
	Object *put(const char *templateName, Team *team, float x, float y, float z = 0.0f, const char *name = nullptr)
	{
		Object *o = lw.make(templateName, team, INVALID_ID, false);
		const Coord3D p{ x, y, z };
		o->setPosition(&p);
		if (name)
		{
			o->setName(name);
		}
		return o;
	}
	Object *put(const char *templateName, const char *player, float x, float y, float z = 0.0f, const char *name = nullptr)
	{
		return put(templateName, lw.teamOf(player), x, y, z, name);
	}
	static void rank(Object *o, int r)
	{
		REQUIRE(o->getExperienceTracker());
		ExperienceTrackerTestAccess::setRank(*o->getExperienceTracker(), r);
		REQUIRE(o->getExperienceTracker()->getRank() == r);
	}
	void frames(int n)
	{
		for (int i = 0; i < n; ++i)
		{
			lw.logic->runLogicFrame();
		}
	}
	bool eval(const ScriptCondition &c) { return ScriptConditions::evaluate(engine(), c); }
	bool rankLevel(const std::string &unit, int level) { return eval(cond("NAMED_RANK_LEVEL", { sp(14, unit), ip(0, level) })); }
	bool heroes(const std::string &player, int count, int rank) { return eval(cond("ANY_HERO_REACHED_RANK", { sp(11, player), ip(0, count), ip(0, rank) })); }
	bool away(const std::string &player, int op, int count, float distance, const std::string &unit)
	{
		return eval(cond("PLAYER_HAS_NUMBER_UNITS_DISTANCE_FROM_OBJECT", { sp(11, player), ip(6, op), ip(0, count), rp(distance), sp(14, unit) }));
	}
	// the count the condition saw: the one n with (n == count) true (op 2), searched over 0 .. 63
	int awayCount(const std::string &player, float distance, const std::string &unit)
	{
		int found = -1;
		for (int n = 0; n < 64; ++n)
		{
			if (away(player, 2, n, distance, unit))
			{
				CHECK(found == -1); // tolerance: exactly one n compares equal
				found = n;
			}
		}
		return found;
	}
	int notes(const std::string &text) const
	{
		const auto &m = lw.logic->scriptEngine().stats().notes;
		const auto it = m.find(text);
		return it == m.end() ? 0 : it->second;
	}
	bool nothingUnported() const { return lw.logic->scriptEngine().stats().unportedConditions.empty(); }
};

const char kNotFound[] = "ScriptConditions::evaluateNamedUnitRankLevel: Unit not found: ";
} // namespace

TEST_CASE("RANK-DIST templates: ordinals 161, 172 and 176 are the three conditions, each with a retail case (RW 0x7ED414 + (ordinal - 5) * 4)")
{
	REQUIRE(ScriptTemplates::condition(161));
	REQUIRE(ScriptTemplates::condition(172));
	REQUIRE(ScriptTemplates::condition(176));
	CHECK(ScriptTemplates::condition(161)->name == "PLAYER_HAS_NUMBER_UNITS_DISTANCE_FROM_OBJECT");
	CHECK(ScriptTemplates::condition(172)->name == "NAMED_RANK_LEVEL");
	CHECK(ScriptTemplates::condition(176)->name == "ANY_HERO_REACHED_RANK");
	CHECK(ScriptTemplates::condition(161)->retailCase);
	CHECK(ScriptTemplates::condition(172)->retailCase);
	CHECK(ScriptTemplates::condition(176)->retailCase);
}

TEST_CASE("RANK-DIST NAMED_RANK_LEVEL: the named unit's rank is at least the level (RW 0x7E9EB0: tracker + 0x24, setge); a dead unit still answers")
{
	RankDistWorld w;
	Object *king = w.put("RDHero", "Alice", 300.0f, 300.0f, 0.0f, "IW - Goblin King");
	w.frames(1);
	// a fresh tracker: rank 0 (+ 0x24 zeroed, RW 0x79D5E7)
	CHECK(w.rankLevel("IW - Goblin King", 0));
	CHECK_FALSE(w.rankLevel("IW - Goblin King", 1));
	CHECK(w.rankLevel("IW - Goblin King", -1));
	w.rank(king, 3);
	CHECK(w.rankLevel("IW - Goblin King", 2));
	CHECK(w.rankLevel("IW - Goblin King", 3)); // the census form: "_Intro - Goblin King - Mount" (map evil shire) asks level 3
	CHECK_FALSE(w.rankLevel("IW - Goblin King", 4));
	// any unit with a tracker, not only heroes
	Object *s = w.put("RDSoldier", "Bob", 600.0f, 600.0f, 0.0f, "Grunt");
	w.rank(s, 2);
	CHECK(w.rankLevel("Grunt", 2));
	CHECK_FALSE(w.rankLevel("Grunt", 3));
	// no alive test: the dead king (still in the world, no death module) keeps his rank
	king->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	w.frames(1);
	REQUIRE(king->isEffectivelyDead());
	REQUIRE(w.engine().getUnitNamed("IW - Goblin King") == king);
	CHECK(w.rankLevel("IW - Goblin King", 3));
	CHECK(w.notes(std::string(kNotFound) + "IW - Goblin King") == 0);
	CHECK(w.nothingUnported());
}

TEST_CASE("RANK-DIST NAMED_RANK_LEVEL: no unit of that name, or a destroyed one, is false and notes the retail warning (RW 0x7E9ED6)")
{
	RankDistWorld w;
	CHECK_FALSE(w.rankLevel("Nobody", 0));
	CHECK_FALSE(w.rankLevel("Nobody", -5)); // even a level every rank reaches
	CHECK(w.notes(std::string(kNotFound) + "Nobody") == 2);
	CHECK_FALSE(w.rankLevel("", 0));
	CHECK(w.notes(kNotFound) == 1);
	Object *gone = w.put("RDHero", "Alice", 300.0f, 300.0f, 0.0f, "Gone");
	w.frames(1);
	CHECK(w.rankLevel("Gone", 0));
	w.lw.logic->destroyObject(gone);
	w.frames(1);
	REQUIRE(w.engine().getUnitNamed("Gone") == nullptr);
	CHECK_FALSE(w.rankLevel("Gone", 0));
	CHECK(w.notes(std::string(kNotFound) + "Gone") == 1);
	CHECK(w.nothingUnported());
}

TEST_CASE("RANK-DIST ANY_HERO_REACHED_RANK: the one player's HERO members at the rank or above, counted against parameter 1 (RW 0x7E91B1)")
{
	RankDistWorld w;
	Player *alice = w.lw.players.findPlayerWithName("Alice");
	REQUIRE(alice);
	Object *h1 = w.put("RDHero", "Alice", 100.0f, 100.0f);
	Object *h2 = w.put("RDHero", "Alice", 120.0f, 100.0f);
	Object *vet = w.put("RDSoldier", "Alice", 140.0f, 100.0f); // no HERO: never counted
	Object *bobHero = w.put("RDHero", "Bob", 800.0f, 800.0f);
	// a hero in another team of Alice's (the walk goes over every team of every prototype she owns, Player + 0x34C)
	TeamPrototype *proto = w.lw.logic->players().teams().initTeam("Raiders", alice, false);
	REQUIRE(proto);
	Team *raiders = w.lw.logic->players().teams().createTeam(proto);
	REQUIRE(raiders);
	Object *h3 = w.put("RDHero", raiders, 160.0f, 100.0f);
	w.frames(1);
	w.rank(h1, 2);
	w.rank(h2, 5);
	w.rank(vet, 9);
	w.rank(bobHero, 9);
	w.rank(h3, 7);
	// (player, count, rank): rank >= parameter 2 counted, then counted >= parameter 1
	CHECK(w.heroes("Alice", 1, 5));       // h2, h3
	CHECK(w.heroes("Alice", 2, 5));
	CHECK_FALSE(w.heroes("Alice", 3, 5));
	CHECK(w.heroes("Alice", 3, 2));       // h1, h2, h3: rank 2 is enough for h1 (jl skips only below)
	CHECK_FALSE(w.heroes("Alice", 4, 2));
	CHECK(w.heroes("Alice", 1, 7));       // h3 alone, in the second team
	CHECK_FALSE(w.heroes("Alice", 1, 8)); // the rank 9 soldier is no HERO; Bob's rank 9 hero is not Alice's
	CHECK(w.heroes("Bob", 1, 9));
	CHECK_FALSE(w.heroes("Bob", 2, 0));
	CHECK(w.heroes("Alice", 0, 99));      // 0 >= 0
	CHECK(w.heroes("Alice", -1, 99));
	CHECK(w.heroes("Alice", 3, 0));       // rank 0 asks nothing of the rank: the three heroes
	// the census form: "Bonus Obj - Rank One Hero to Level 10" (map mp adorn river) asks (PlayerHuman, 1, 10)
	CHECK_FALSE(w.heroes("Alice", 1, 10));
	w.rank(h1, 10);
	CHECK(w.heroes("Alice", 1, 10));
	// no alive test: a dead hero (still in his team) counts
	h2->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	w.frames(1);
	REQUIRE(h2->isEffectivelyDead());
	CHECK(w.heroes("Alice", 3, 5)); // h1 (10), h2 (5, dead), h3 (7)
	// only a mask of exactly one player names a player (RW 0x6A85B6); none: false even where the count asked is 0
	CHECK_FALSE(w.heroes("<All Players>", 0, 0));
	CHECK_FALSE(w.heroes("NoSuchPlayer", 0, 0));
	CHECK_FALSE(w.heroes("<This Player>", 0, 0)); // no current player outside a running script
	// a destroyed hero leaves the team
	w.lw.logic->destroyObject(h2);
	w.frames(1);
	CHECK_FALSE(w.heroes("Alice", 3, 5));
	CHECK(w.heroes("Alice", 2, 5));
	CHECK(w.nothingUnported());
}

TEST_CASE("RANK-DIST PLAYER_HAS_NUMBER_UNITS_DISTANCE_FROM_OBJECT: the units strictly farther than the distance in 3D, by each op (RW 0x7E6C7C / 0x7E6C0F)")
{
	RankDistWorld w;
	w.put("RDKeep", "Alice", 500.0f, 500.0f, 0.0f, "Home"); // a STRUCTURE: not a unit, never counted
	w.put("RDSoldier", "Alice", 530.0f, 540.0f);           // 50 away (30, 40)
	Object *raised = w.put("RDSoldier", "Alice", 500.0f, 530.0f, 40.0f); // 50 away in 3D (30 along y, 40 high), 30 in 2D
	w.put("RDRider", "Alice", 700.0f, 500.0f);             // 200 away
	w.put("RDSoldier", "Alice", 503.0f, 504.0f);           // 5 away
	w.put("RDSoldier", "Bob", 900.0f, 900.0f);             // another player's
	w.frames(1);
	REQUIRE(raised->getPosition()->z == 40.0f); // nothing moves it to the ground in this world
	// the boundary: squared distance above the parameter squared (comiss, jbe skips): 2500 > 2500 is false
	CHECK(w.awayCount("Alice", 50.0f, "Home") == 1);
	CHECK(w.awayCount("Alice", 49.5f, "Home") == 3);
	// 3D: at 40 the raised soldier (squared 2500 > 1600) counts; in 2D (900) it would not
	CHECK(w.awayCount("Alice", 40.0f, "Home") == 3);
	CHECK(w.awayCount("Alice", 30.0f, "Home") == 3); // 2D 900 > 900 would drop it again; 3D keeps it
	CHECK(w.awayCount("Alice", 5.0f, "Home") == 3);   // the near soldier at exactly 5: 25 > 25 false
	CHECK(w.awayCount("Alice", 4.99f, "Home") == 4);
	CHECK(w.awayCount("Alice", 250.0f, "Home") == 0);
	// a distance below 0 becomes 0 before it is squared (RW 0x7E6CAD): the near soldier counts (25 > 0); squaring -5 would give 25 and drop it
	CHECK(w.awayCount("Alice", -5.0f, "Home") == 4);
	CHECK(w.awayCount("Alice", 0.0f, "Home") == 4);
	// a NaN distance stays (comiss unordered); nothing is above a NaN square
	CHECK(w.awayCount("Alice", std::numeric_limits<float>::quiet_NaN(), "Home") == 0);
	// every op at the count 3 (distance 40): 0 <, 1 <=, 2 ==, 3 >=, 4 >, 5 !=, anything else false (RW 0x7E6D36)
	struct Row
	{
		int limit;
		bool expect[7];
	};
	const Row rows[] = {
		{ 2, { false, false, false, true, true, true, false } },
		{ 3, { false, true, true, true, false, false, false } },
		{ 4, { true, true, false, false, false, true, false } },
	};
	for (const Row &r : rows)
	{
		for (int op = 0; op < 7; ++op)
		{
			CAPTURE(r.limit);
			CAPTURE(op);
			CHECK(w.away("Alice", op, r.limit, 40.0f, "Home") == r.expect[op]);
		}
	}
	CHECK_FALSE(w.away("Alice", -1, 3, 40.0f, "Home"));
	CHECK(w.nothingUnported());
}

TEST_CASE("RANK-DIST PLAYER_HAS_NUMBER_UNITS_DISTANCE_FROM_OBJECT: only ThingTemplate::isKindOfUnit members count (RW 0x6618E6), of any team, dead ones too")
{
	RankDistWorld w;
	Player *alice = w.lw.players.findPlayerWithName("Alice");
	REQUIRE(alice);
	w.put("RDKeep", "Alice", 100.0f, 100.0f, 0.0f, "Home");
	const char *counted[] = { "RDSoldier", "RDRider", "RDMonster", "RDMachine", "RDBird", "RDHero" };
	const char *skipped[] = { "RDKeep", "RDTower", "RDInert", "RDHordeKind", "RDPlain" };
	float x = 400.0f;
	for (const char *t : counted)
	{
		w.put(t, "Alice", x, 400.0f);
		x += 30.0f;
	}
	for (const char *t : skipped)
	{
		w.put(t, "Alice", x, 400.0f);
		x += 30.0f;
	}
	w.frames(1);
	CHECK(w.awayCount("Alice", 10.0f, "Home") == 6);
	// a member of another team of Alice's
	TeamPrototype *proto = w.lw.logic->players().teams().initTeam("Raiders", alice, false);
	REQUIRE(proto);
	Team *raiders = w.lw.logic->players().teams().createTeam(proto);
	REQUIRE(raiders);
	Object *raider = w.put("RDRider", raiders, 600.0f, 600.0f);
	w.frames(1);
	CHECK(w.awayCount("Alice", 10.0f, "Home") == 7);
	// no alive test in RW 0x7E6C0F: a dead member (still in its team) counts
	raider->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	w.frames(1);
	REQUIRE(raider->isEffectivelyDead());
	CHECK(w.awayCount("Alice", 10.0f, "Home") == 7);
	// a destroyed one has left its team
	w.lw.logic->destroyObject(raider);
	w.frames(1);
	CHECK(w.awayCount("Alice", 10.0f, "Home") == 6);
	CHECK(w.nothingUnported());
}

TEST_CASE("RANK-DIST PLAYER_HAS_NUMBER_UNITS_DISTANCE_FROM_OBJECT: without the unit every member counts (centre 0, squared distance -1.0, RW 0xBD19DC); "
		  "a dead centre still gives its position; the player mask")
{
	RankDistWorld w;
	Object *home = w.put("RDKeep", "Alice", 0.0f, 0.0f, 0.0f, "Home"); // at the origin, so only the -1.0 tells a missing unit apart
	w.put("RDSoldier", "Alice", 0.0f, 0.0f);   // on the origin
	w.put("RDSoldier", "Alice", 300.0f, 0.0f); // 300 away
	w.put("RDSoldier", "Bob", 0.0f, 0.0f);
	w.put("RDSoldier", "Bob", 0.0f, 500.0f);
	w.frames(1);
	CHECK(w.awayCount("Alice", 0.0f, "Home") == 1);       // 0 > 0 is false for the one on the origin
	CHECK(w.awayCount("Alice", 0.0f, "Nobody") == 2);     // 0 > -1
	CHECK(w.awayCount("Alice", 1000.0f, "Nobody") == 2);  // the distance does not matter then
	CHECK(w.awayCount("Alice", 1000.0f, "") == 2);
	// the mask: every player of it, in index order; an unknown player is an empty mask (count 0)
	CHECK(w.awayCount("<All Players>", 0.0f, "Home") == 2); // Alice's 300 and Bob's 500
	CHECK(w.awayCount("<All Players>", 0.0f, "Nobody") == 4);
	CHECK(w.awayCount("Bob", 400.0f, "Home") == 1);
	CHECK(w.awayCount("NoSuchPlayer", 0.0f, "Nobody") == 0);
	CHECK(w.away("NoSuchPlayer", 3, 0, 0.0f, "Nobody")); // 0 >= 0: an empty mask still compares
	// the centre's owner does not matter, nor whether it is alive
	home->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	w.frames(1);
	REQUIRE(home->isEffectivelyDead());
	CHECK(w.awayCount("Alice", 0.0f, "Home") == 1);
	w.lw.logic->destroyObject(home);
	w.frames(1);
	REQUIRE(w.engine().getUnitNamed("Home") == nullptr);
	CHECK(w.awayCount("Alice", 0.0f, "Home") == 2);
	// the census form: the music library's "___MusicScript_ConsiderMovingToExplorePhaseGood" asks (<Local Player>, >=, 70, 1000, ___MusicScript_HomeBase)
	w.lw.players.setLocalPlayer(w.lw.players.findPlayerWithName("Alice"));
	w.put("RDKeep", "Alice", 0.0f, 0.0f, 0.0f, "___MusicScript_HomeBase");
	w.frames(1);
	CHECK_FALSE(w.away("<Local Player>", 3, 70, 1000.0f, "___MusicScript_HomeBase"));
	CHECK(w.away("<Local Player>", 3, 1, 100.0f, "___MusicScript_HomeBase"));
	CHECK(w.nothingUnported());
}
