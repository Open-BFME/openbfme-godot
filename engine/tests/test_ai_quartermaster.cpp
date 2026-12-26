// OpenBFME unit tests. GPL-3.0.
// AIQuartermaster and AISpellbook (Commander v2): what the commander builds and buys with every retail faction, alone on a map. How much it earns is measured by
// tools/ai_v2; here: that it does all of it, only with orders the game accepts, and goes on after a load as if nothing had happened.
// SKIPs without ROTWK_INSTALL / BFME2_INSTALL.

#include "doctest.h"

#include "CommanderTestUtil.h"

#include "Common/Player.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/Economy.h"
#include "GameLogic/Object/Object.h"

#include <algorithm>
#include <string>
#include <vector>

namespace
{
struct Tally
{
	int farms = 0, factories = 0, workers = 0, fighters = 0;
};

Tally tallyOf(commandertest::Game &g)
{
	Tally t;
	AICatalog catalog;
	AIHoldings have;
	std::vector<std::string> roots;
	do
	{
		roots.insert(roots.end(), have.unknown.begin(), have.unknown.end()); // a fortress whose citadel makes the workers
		catalog.build(g.logic(), *g.player().getPlayerTemplate(), roots);
		have.scan(g.logic(), g.player(), catalog);
	} while (!have.unknown.empty());
	for (const AIHoldings::Building &b : have.buildings)
	{
		const AICatalog::Item &item = catalog.items()[(size_t)b.item];
		t.farms += b.finished && item.claimRadius > 0.0f && !item.income.empty() ? 1 : 0;
		t.factories += b.finished && item.factory && item.commandPointBonus == 0 ? 1 : 0;
	}
	t.workers = (int)have.workers.size();
	for (size_t i = 0; i < catalog.items().size(); ++i)
	{
		t.workers += catalog.items()[i].worker ? have.coming[i] : 0;
	}
	t.fighters = (int)have.units.size();
	return t;
}

void sixMinutesOf(const char *faction)
{
	OPENBFME_REQUIRE_START(s);
	commandertest::Game g(*s, faction);
	std::vector<std::string> journal;
	g.brain->quartermaster.setJournal([&journal](const std::string &line) { journal.push_back(line); });
	g.frames(900);
	std::vector<std::uint8_t> saved;
	std::string error;
	REQUIRE_MESSAGE(g.logic().saveSnapshot(saved, &error), error);
	g.frames(900);
	const std::uint32_t hash = g.logic().computeStateHash();

	const Tally t = tallyOf(g);
	INFO(std::string(faction));
	CHECK(t.farms >= 6); // tolerance: exact count depends on map ground and creeps; checks economy is built
	CHECK(t.factories >= 1); // tolerance: exact count depends on map ground and creeps; checks production is built
	CHECK(t.workers >= 1); // tolerance: creeps kill some, and lost ones are replaced (one in the queue counts); without any the economy is over
	CHECK(t.fighters >= 2); // tolerance: exact count depends on faction cost and creeps; checks army is built
	CHECK(g.player().science().sciences().size() == 2); // the faction's own, and what the points of the start buy
	CHECK(g.player().getScoreKeeper().moneyEarned() > 5000);       // tolerance: the fortress alone earns 1500 in this time
	int orders = 0;
	for (const std::string &line : journal)
	{
		const size_t end = line.rfind(": ");
		if (line.find("] build ") == std::string::npos && line.find("] buy ") == std::string::npos)
		{
			continue;
		}
		++orders;
		CHECK_MESSAGE(line.substr(end + 2) == "sent", line);
	}
	CHECK(orders >= 12); // tolerance: at least the farms, a factory, a worker and the units above

	g.load(saved);
	g.frames(900);
	CHECK(g.logic().computeStateHash() == hash);
}
} // namespace

TEST_CASE("ai quartermaster retail: six minutes of the Men") { sixMinutesOf("FactionMen"); }
TEST_CASE("ai quartermaster retail: six minutes of the Elves") { sixMinutesOf("FactionElves"); }
TEST_CASE("ai quartermaster retail: six minutes of the Dwarves") { sixMinutesOf("FactionDwarves"); }
TEST_CASE("ai quartermaster retail: six minutes of Isengard") { sixMinutesOf("FactionIsengard"); }
TEST_CASE("ai quartermaster retail: six minutes of Mordor") { sixMinutesOf("FactionMordor"); }
TEST_CASE("ai quartermaster retail: six minutes of the Goblins") { sixMinutesOf("FactionWild"); }
TEST_CASE("ai quartermaster retail: six minutes of Angmar") { sixMinutesOf("FactionAngmar"); }

TEST_CASE("ai quartermaster retail: the worker goes first, and the building is paid when he is there")
{
	OPENBFME_REQUIRE_START(s);
	commandertest::Game g(*s, "FactionMen");
	g.brain->quartermaster.plan.payThere = 1;
	std::vector<std::string> journal;
	g.brain->quartermaster.setJournal([&journal](const std::string &line) { journal.push_back(line); });
	auto lineWith = [&](const std::string &what) { return std::find_if(journal.begin(), journal.end(), [&](const std::string &l) { return l.find(what) != std::string::npos; }); };
	auto spent = [&] { return g.player().getScoreKeeper().moneySpent(); };
	auto until = [&](const std::string &what) {
		for (int i = 0; i < 600 && lineWith(what) == journal.end(); ++i)
		{
			g.frames(1);
		}
		REQUIRE_MESSAGE(lineWith(what) != journal.end(), what);
	};
	until("] go for GondorFarm to ");
	CHECK(lineWith("] build GondorFarm ") == journal.end());
	const auto before = spent();
	std::vector<std::uint8_t> saved;
	std::string error;
	REQUIRE_MESSAGE(g.logic().saveSnapshot(saved, &error), error); // on his way
	journal.clear();
	until("] build GondorFarm ");
	g.frames(5);
	CHECK(spent() - before == 300);
	const std::uint32_t frame = g.logic().getFrame(), hash = g.logic().computeStateHash();
	g.load(saved);
	g.frames((int)(frame - g.logic().getFrame()));
	CHECK(g.logic().computeStateHash() == hash);
}

TEST_CASE("ai quartermaster retail: a thrall master calls a battalion, which stands in his place")
{
	OPENBFME_REQUIRE_START(s);
	commandertest::Game g(*s, "FactionAngmar");
	std::vector<std::string> journal;
	g.brain->quartermaster.setJournal([&journal](const std::string &line) { journal.push_back(line); });
	auto standing = [&](const std::string &name) {
		int n = 0;
		for (const Object *o = g.logic().getFirstObject(); o; o = o->getNextObject())
		{
			n += o->getControllingPlayer() == &g.player() && !o->isEffectivelyDead() && o->getTemplate()->getName() == name ? 1 : 0;
		}
		return n;
	};
	auto called = [&] {
		return std::find_if(journal.begin(), journal.end(), [](const std::string &l) { return l.find("] call AngmarOrcWarriors at 0: sent") != std::string::npos; }) != journal.end();
	};
	for (int i = 0; i < 600 && !called(); ++i)
	{
		g.frames(1);
	}
	REQUIRE(called());
	CHECK(standing("AngmarThrallMaster") == 1);
	CHECK(standing("AngmarOrcWarriors") == 0);
	g.frames(50);
	CHECK(standing("AngmarThrallMaster") == 0);
	CHECK(standing("AngmarOrcWarriors") == 1);
}

TEST_CASE("ai quartermaster retail: the plan is state, and its numbers have limits")
{
	OPENBFME_REQUIRE_START(s);
	commandertest::Game g(*s, "FactionMen");
	g.frames(10);
	const std::uint32_t before = g.logic().computeStateHash();
	for (const AIPlan::Field &f : AIPlan::fields())
	{
		INFO(f.name);
		int &value = g.brain->quartermaster.plan.*(f.value);
		CHECK(value >= 0); // tolerance: closed-set lower bound invariant over every AIPlan field
		CHECK(value <= AIPlan::kMost); // tolerance: closed-set upper bound invariant over every AIPlan field
		++value;
		CHECK(g.logic().computeStateHash() != before);
		--value;
	}
	CHECK(g.logic().computeStateHash() == before);
	g.brain->quartermaster.plan.workers = -1;
	std::vector<std::uint8_t> saved;
	std::string error;
	CHECK_FALSE(g.logic().saveSnapshot(saved, &error)); // the same check reads and writes
	CHECK(error.find("commander: a number of the plan -1 is outside 0 .. 100000") != std::string::npos);
}

TEST_CASE("ai spellbook retail: it saves for the power it wants and buys the cheapest way to it")
{
	OPENBFME_REQUIRE_START(s);
	commandertest::Game g(*s, "FactionMen");
	AIPlan &plan = g.brain->quartermaster.plan;
	for (int AIPlan::*spell : { &AIPlan::spellHeal, &AIPlan::spellRebuild, &AIPlan::spellBuff, &AIPlan::spellStrike, &AIPlan::spellSky, &AIPlan::spellGround, &AIPlan::spellEconomy,
			 &AIPlan::spellHarm, &AIPlan::spellSight, &AIPlan::spellOther })
	{
		plan.*spell = 0;
	}
	plan.spellSiege = 1000;
	PlayerScience &science = g.player().science();
	auto has = [&](const char *name) { return science.hasScience(TheScienceStore->getScienceFromInternalName(name)); };
	science.resetSciences(); // the first turn came with the load
	const size_t atStart = science.sciences().size();
	science.addSciencePurchasePoints(55 - science.getSciencePurchasePoints()); // Earthquake costs 25; the way to it at least 5 + 10 + 15
	g.frames(30);
	CHECK(has("SCIENCE_Earthquake"));
	CHECK(science.sciences().size() == atStart + 4);
	CHECK(science.getSciencePurchasePoints() == 0);
}
