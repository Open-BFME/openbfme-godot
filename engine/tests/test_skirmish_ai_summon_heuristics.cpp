// OpenBFME unit tests. GPL-3.0.
// The skirmish AI's four summon heuristics (GameLogic/SkirmishAI/AIUpgradeHeuristicSummon.h; RW 0x9ECF7F ANTICAVALRY, 0x9ECC0D ANTIARCHER, 0x9EC8A1 ANTISPECIAL,
// 0x9EC539 ANTIINFANTRY), in a synthetic world without game files. The expected answers (2 buy, 3 wait), distances, categories and draw lines are read from the RotWK
// binary. The retail Thrall Master of an Angmar computer is in test_skirmish_ai_upgrades.cpp.

#include "doctest.h"
#include "CombatTestUtil.h"

#include "Common/INI.h"
#include "Common/Player.h"
#include "Common/Team.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SkirmishAI/AIStatCollector.h"
#include "GameLogic/SkirmishAI/AITacticalAI.h"
#include "GameLogic/SkirmishAI/AIThreatFinder.h"
#include "GameLogic/SkirmishAI/AIUpgradeHeuristicSummon.h"
#include "GameLogic/SkirmishAI/SkirmishAIData.h"
#include "GameLogic/SkirmishAI/SkirmishAIManager.h"

#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr int kAntiCavalry = 4, kAntiArcher = 5, kAntiSpecial = 6, kAntiInfantry = 7;
constexpr int kBuy = 2, kWait = 3;

std::string fighter(const char *name, const char *kinds)
{
	return std::string("Object ") + name + "\n KindOf = " + kinds + "\n"
		" VisionRange = 300\n Geometry = CYLINDER\n GeometryMajorRadius = 8\n GeometryMinorRadius = 8\n GeometryHeight = 20\n"
		" ArmorSet\n  Conditions = None\n  Armor = PlainArmor\n End\n"
		" WeaponSet\n  Conditions = None\n  Weapon = PRIMARY SumShot\n End\n"
		" Body = ActiveBody ModuleTag_Body\n  MaxHealth = 100000\n End\n"
		" Behavior = AIUpdateInterface ModuleTag_AI\n  AutoAcquireEnemiesWhenIdle = No\n End\n"
		" LocomotorSet\n  Locomotor = WalkerLoco\n  Condition = SET_NORMAL\n  Speed = 55\n End\n"
		"End\n";
}

std::string objects()
{
	return "Weapon SumShot\n AttackRange = 200\n WeaponSpeed = 100\n DelayBetweenShots = 400\n NoVictimNeeded = Yes\n"
		   " ProjectileNugget\n  ProjectileTemplateName = Arrow\n  WarheadTemplateName = BowWarhead\n End\nEnd\n" +
		fighter("SumCaller", "SELECTABLE CAN_ATTACK") + fighter("SumFoot", "INFANTRY SELECTABLE CAN_ATTACK") + fighter("SumBow", "ARCHER SELECTABLE CAN_ATTACK") +
		fighter("SumPike", "PIKE SELECTABLE CAN_ATTACK") + fighter("SumHorse", "CAVALRY SELECTABLE CAN_ATTACK") + fighter("SumBeast", "MONSTER SELECTABLE CAN_ATTACK") +
		"Object SumHut\n KindOf = STRUCTURE IMMOBILE SELECTABLE\n Geometry = BOX\n GeometryMajorRadius = 15\n GeometryMinorRadius = 15\n GeometryHeight = 20\n"
		" ArmorSet\n  Conditions = None\n  Armor = PlainArmor\n End\n Body = ActiveBody ModuleTag_Body\n  MaxHealth = 100000\n End\nEnd\n";
}

// Bob is the computer; the caller is his
struct SummonHeuristicWorld : combattest::CombatWorld
{
	SkirmishAIStore store{ w.keys };
	AISkirmishPlayer *bot = nullptr;
	Object *caller = nullptr;

	SummonHeuristicWorld() : CombatWorld(objects().c_str())
	{
		combat().setAutoAcquireEnabled(false);
		INIEnvironment env;
		store.registerBlocks(env.blocks);
		INI ini(env);
		const std::string text = "SkirmishAIData\nEnd\n";
		ini.loadMemory("skirmishaidata.ini", std::vector<std::uint8_t>(text.begin(), text.end()), INI_LOAD_OVERWRITE);
		logic->skirmishAI().setStore(&store);
		caller = unit("SumCaller", 'B', 300, 300);
		frames(2);
	}
	// the caller attacks it, before the AI is there to give orders of its own
	void attack(Object *victim)
	{
		REQUIRE(aiOf(caller)->aiAttackObject(victim, CMD_FROM_PLAYER));
		frames(3);
		REQUIRE(aiOf(caller)->currentVictimId() == victim->getID());
	}
	void begin(int phase)
	{
		REQUIRE(logic->skirmishAI().newGame(true) == 1);
		bot = logic->skirmishAI().findAI(playerIndex("Bob"));
		REQUIRE(bot != nullptr);
		bot->build.phase = phase;
		logic->random().enableCallLog(true);
	}
	void attackedAt(float x, float y, int category)
	{
		AIAttackedAt a;
		a.position = Coord3D{ x, y, 0.0f };
		AIThreatFinder::accumulate(a.enemies, category, 100.0f);
		bot->brain.attackedAt.push_back(a);
	}
	// the answer without a draw
	int sure(int type)
	{
		logic->random().clearCallLog();
		const int r = AIUpgradeHeuristicSummon::evaluate(*logic, type, caller->getID());
		CHECK(logic->random().callLog().empty());
		return r;
	}
	// nothing decided it: one draw in [0, 1] at the heuristic's own line, bought below 0.0005
	void drawn(int type)
	{
		static const std::pair<const char *, int> at[] = { { "AIUpgradeHeuristicSummonAntiCavalry.cpp", 0xA1 }, { "AIUpgradeHeuristicSummonAntiArcher.cpp", 0x97 },
			{ "AIUpgradeHeuristicSummonAntiSpecial.cpp", 0x98 }, { "AIUpgradeHeuristicSummonAntiInfantry.cpp", 0x97 } };
		logic->random().clearCallLog();
		const int r = AIUpgradeHeuristicSummon::evaluate(*logic, type, caller->getID());
		REQUIRE(logic->random().callLog().size() == 1);
		const auto &c = logic->random().callLog()[0];
		CHECK(c.real);
		CHECK(c.rlo == 0.0f);
		CHECK(c.rhi == 1.0f);
		CHECK(c.file == at[type - 4].first);
		CHECK(c.line == at[type - 4].second);
		const int expected = 0.0005f > c.rresult ? kBuy : kWait;
		CHECK(r == expected);
	}
};
} // namespace

TEST_CASE("summon heuristics: the strongest category of a threat record (RW 0x7EDAED): the first of equal ones, and 0 while the total is 0")
{
	AIThreatFinder::ThreatRecord r;
	CHECK(AIThreatFinder::strongestCategory(r) == 0);
	AIThreatFinder::accumulate(r, 3, 50.0f);
	CHECK(AIThreatFinder::strongestCategory(r) == 3);
	AIThreatFinder::accumulate(r, 1, 50.0f);
	CHECK(AIThreatFinder::strongestCategory(r) == 1);
	AIThreatFinder::accumulate(r, 16, 51.0f);
	CHECK(AIThreatFinder::strongestCategory(r) == 16);
	r.v[0] = 0.0f;
	CHECK(AIThreatFinder::strongestCategory(r) == 0);
}

TEST_CASE("summon heuristics: in the Rush a battalion is bought while less than a quarter of the army is of its kind (RW 0x9EC5B1)")
{
	SummonHeuristicWorld w;
	w.unit("SumBow", 'B', 340, 300);
	w.unit("SumFoot", 'B', 380, 300);
	w.unit("SumFoot", 'B', 420, 300);
	w.begin(0);
	REQUIRE(w.logic->skirmishAI().record(w.playerIndex("Bob"))->army().size() == 4);
	CHECK(w.sure(kAntiCavalry) == kBuy);    // no pike
	CHECK(w.sure(kAntiArcher) == kBuy);     // no rider
	CHECK(w.sure(kAntiSpecial) == kWait);   // two of four on foot
	CHECK(w.sure(kAntiInfantry) == kWait);  // one archer of four: 0.25 is not less than 0.25
	w.unit("SumHorse", 'B', 460, 300);
	CHECK(w.sure(kAntiInfantry) == kBuy);   // one of five
	CHECK(w.sure(kAntiArcher) == kBuy);     // one rider of five
}

TEST_CASE("summon heuristics: later the one the caller attacks decides, when it is no building (RW 0x9EC64D)")
{
	const std::pair<const char *, int> beaten[] = { { "SumHorse", kAntiCavalry }, { "SumBow", kAntiArcher }, { "SumPike", kAntiSpecial }, { "SumFoot", kAntiInfantry } };
	for (const auto &[name, type] : beaten)
	{
		CAPTURE(name);
		SummonHeuristicWorld w;
		w.attack(w.unit(name, 'A', 420, 300));
		w.begin(1);
		for (int t = kAntiCavalry; t <= kAntiInfantry; ++t)
		{
			CAPTURE(t);
			if (t == type)
			{
				CHECK(w.sure(t) == kBuy);
			}
			else
			{
				w.drawn(t); // it is the nearest stranger too, and of no other kind
			}
		}
	}
}

TEST_CASE("summon heuristics: then the attacked-at record within 600 whose strongest enemies are of the kind it beats (RW 0x9EC680)")
{
	SummonHeuristicWorld w;
	w.unit("SumFoot", 'A', 400, 300); // never asked while there is a record
	w.begin(1);
	SUBCASE("the categories")
	{
		const int category[] = { 3, 1, 2, 0 }; // AI_KINDOF CAVALRY, ARCHER, PIKEMAN, INFANTRY
		for (int t = kAntiCavalry; t <= kAntiInfantry; ++t)
		{
			for (int c = 0; c < 5; ++c)
			{
				CAPTURE(t);
				CAPTURE(c);
				w.bot->brain.attackedAt.clear();
				w.attackedAt(500, 300, c);
				CHECK(w.sure(t) == (c == category[t - kAntiCavalry] ? kBuy : kWait));
			}
		}
	}
	SUBCASE("600 away is too far")
	{
		w.attackedAt(900, 300, 3);
		w.drawn(kAntiCavalry);
		w.attackedAt(300, 899, 3); // measured from (300 - 900, 300 - 300): 900 and 899 away
		w.drawn(kAntiCavalry);
		w.bot->brain.attackedAt.erase(w.bot->brain.attackedAt.begin());
		CHECK(w.sure(kAntiCavalry) == kBuy);
	}
	SUBCASE("each record that is measured moves the place the next one is measured from (RW 0x9EC732)")
	{
		w.attackedAt(500, 300, 1); // 200 away
		w.attackedAt(310, 300, 3); // 10 away, but measured from (-200, 0)
		CHECK(w.sure(kAntiArcher) == kBuy);
		CHECK(w.sure(kAntiCavalry) == kWait);
	}
}

TEST_CASE("summon heuristics: with a goal a record on the other side of the map's origin is passed over (RW 0x9EC6D2, the dot product of the two positions)")
{
	SummonHeuristicWorld w;
	SUBCASE("no goal")
	{
		w.begin(1);
		w.attackedAt(-100, -100, 3);
		CHECK(w.sure(kAntiCavalry) == kBuy);
	}
	SUBCASE("a goal")
	{
		w.attack(w.unit("SumHut", 'A', 420, 300));
		w.begin(1);
		w.attackedAt(-100, -100, 3);
		w.drawn(kAntiCavalry);
	}
}

TEST_CASE("summon heuristics: then the nearest living stranger within 400 (RW 0x9EC79C)")
{
	SummonHeuristicWorld w;
	w.unit("SumHorse", 'B', 320, 300); // his own does not count
	SUBCASE("a rider in front of a man on foot")
	{
		w.unit("SumHorse", 'A', 400, 300);
		w.unit("SumFoot", 'A', 500, 300);
		w.begin(1);
		CHECK(w.sure(kAntiCavalry) == kBuy);
		w.drawn(kAntiInfantry);
		w.playerOf('B')->setPlayerRelationship(w.playerOf('A'), NEUTRAL); // mask 0xC: enemies and neutral ones
		CHECK(w.sure(kAntiCavalry) == kBuy);
		w.playerOf('B')->setPlayerRelationship(w.playerOf('A'), ALLIES);
		w.drawn(kAntiCavalry);
	}
	SUBCASE("a monster is one for the riders, too")
	{
		w.unit("SumBeast", 'A', 400, 300);
		w.begin(1);
		CHECK(w.sure(kAntiArcher) == kBuy);
		w.drawn(kAntiCavalry);
	}
	SUBCASE("nobody within 400")
	{
		w.unit("SumHorse", 'A', 701, 300);
		w.begin(1);
		w.drawn(kAntiCavalry);
		// one draw in 2,000 buys all the same
		w.logic->random().clearCallLog();
		int bought = 0, lucky = 0;
		for (int i = 0; i < 20000; ++i)
		{
			bought += AIUpgradeHeuristicSummon::evaluate(*w.logic, kAntiCavalry, w.caller->getID()) == kBuy ? 1 : 0;
		}
		for (const auto &c : w.logic->random().callLog())
		{
			lucky += 0.0005f > c.rresult ? 1 : 0;
		}
		CHECK(bought == lucky);
		CHECK(bought != 0); // tolerance: about 10 of the 20,000 draws of the fixture's seed; which ones is the generator's business
	}
}

TEST_CASE("summon heuristics: pikes also for a team that razes a building within 600 (RW 0x9ED277), and its target stays stored (RW 0x7A3E9B)")
{
	SummonHeuristicWorld w;
	Object *hut = w.unit("SumHut", 'A', 420, 300);
	w.attack(hut);
	w.begin(1);
	w.drawn(kAntiCavalry); // the team has no target
	w.teamB()->setTeamTargetId(hut->getID());
	CHECK(w.sure(kAntiCavalry) == kBuy);
	w.drawn(kAntiArcher);
	w.teamB()->setTeamTargetId(99999u);
	w.drawn(kAntiCavalry);
	CHECK(w.teamB()->teamTargetId() == 99999u);
}

TEST_CASE("summon heuristics: nobody is called by one who is not there, leaves his building, or is being replaced (RW 0x9EC55F)")
{
	SummonHeuristicWorld w;
	w.begin(0);
	REQUIRE(w.sure(kAntiCavalry) == kBuy);
	CHECK(AIUpgradeHeuristicSummon::evaluate(*w.logic, kAntiCavalry, INVALID_ID) == kWait);
	for (const char *status : { "IS_LEAVING_FACTORY", "SUMMONING_REPLACEMENT" })
	{
		CAPTURE(status);
		const unsigned bit = (unsigned)ObjectTemplateInfoBuilder::objectStatusIndex(status);
		w.caller->setStatus(bit, true);
		CHECK(w.sure(kAntiCavalry) == kWait);
		w.caller->setStatus(bit, false);
		CHECK(w.sure(kAntiCavalry) == kBuy);
	}
	// a player without a skirmish AI
	Object *human = w.unit("SumCaller", 'A', 600, 600);
	CHECK(AIUpgradeHeuristicSummon::evaluate(*w.logic, kAntiCavalry, human->getID()) == kWait);
}
