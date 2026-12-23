// OpenBFME unit tests. GPL-3.0.
// AICompetence (Commander v2): the effect percentage is the share of a shot's damage the game really takes off the victim.

#include "doctest.h"

#include "StealthArena.h"

#include "GameLogic/Combat/CombatState.h"
#include "GameLogic/SkirmishAI/AICompetence.h"

#include <string>
#include <vector>

using AICompetence::Tier;

TEST_CASE("ai competence: the tiers' limits")
{
	CHECK(AICompetence::tierOf(34) == Tier::Weak);
	CHECK(AICompetence::tierOf(35) == Tier::Normal);
	CHECK(AICompetence::tierOf(149) == Tier::Normal);
	CHECK(AICompetence::tierOf(150) == Tier::Strong);
	CHECK(AICompetence::tierOf(-1) == Tier::Weak);
}

TEST_CASE("ai competence retail: the counters of the loaded data: pikes beat cavalry, arrows do not break walls, siege does")
{
	if (!hudtest::haveWorld("ai competence"))
	{
		return;
	}
	stealthtest::Arena a(hudtest::shared());
	Object *pikes = a.place("GondorTowerShieldGuardHorde", 0, 300.0f, 300.0f);
	Object *swords = a.place("GondorFighterHorde", 0, 300.0f, 500.0f);
	Object *archers = a.place("GondorArcherHorde", 0, 300.0f, 700.0f);
	Object *trebuchet = a.place("GondorTrebuchet", 0, 300.0f, 900.0f);
	Object *orcs = a.place("MordorFighterHorde", 1, 900.0f, 300.0f);
	Object *riders = a.place("RohanRohirrimHorde", 1, 900.0f, 500.0f);
	Object *keep = a.place("GondorKeep", 1, 900.0f, 800.0f);
	a.run(2);
	auto percent = [](Object *attacker, Object *victim) { return AICompetence::effectPercent(*attacker, *victim); };
	// RotWK 2.01's armor tables with the weapons' own scalars, e.g. arrows on a keep: PIERCE 10 % of FortressExpansionArmor
	CHECK(percent(pikes, riders) == 159);
	CHECK(percent(swords, riders) == 79);
	CHECK(percent(pikes, orcs) == 39);
	CHECK(percent(riders, pikes) == 25);
	CHECK(percent(archers, orcs) == 84);
	CHECK(percent(archers, keep) == 10);
	CHECK(percent(trebuchet, keep) == 100);
	CHECK(AICompetence::tierOf(percent(pikes, riders)) == Tier::Strong);
	CHECK(AICompetence::tierOf(percent(archers, keep)) == Tier::Weak);
}
