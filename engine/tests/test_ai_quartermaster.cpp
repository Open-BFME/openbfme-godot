// OpenBFME unit tests. GPL-3.0.
// AIQuartermaster and AISpellbook (Commander v2): what the commander builds and buys with every retail faction, alone on a map. How much it earns is measured by
// tools/ai_v2; here: that it does all of it, only with orders the game accepts, and goes on after a load as if nothing had happened.
// SKIPs without ROTWK_INSTALL / BFME2_INSTALL.

#include "doctest.h"

#include "CommanderTestUtil.h"

#include "Common/Player.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/Economy.h"
#include "GameLogic/Module/TerrainResourceBehavior.h"
#include "GameLogic/Object/AttributeModifierPool.h"
#include "GameLogic/Object/Object.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <string>
#include <tuple>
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
		t.farms += b.finished && item.livesOnGround() ? 1 : 0;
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
	std::vector<std::uint8_t> saved;
	std::string error;
	REQUIRE_MESSAGE(g.logic().saveSnapshot(saved, &error), error); // on his way
	journal.clear();
	auto last = spent();
	for (int i = 0; i < 600 && lineWith("] build GondorFarm ") == journal.end(); ++i)
	{
		last = spent(); // others pay meanwhile
		g.frames(1);
	}
	REQUIRE(lineWith("] build GondorFarm ") != journal.end());
	CHECK(spent() - last == 300);
	const std::uint32_t frame = g.logic().getFrame(), hash = g.logic().computeStateHash();
	g.load(saved);
	g.frames((int)(frame - g.logic().getFrame()));
	CHECK(g.logic().computeStateHash() == hash);
}

TEST_CASE("ai quartermaster retail: the first production building is one, also while its worker is still on his way")
{
	OPENBFME_REQUIRE_START(s);
	commandertest::Game g(*s, "FactionMen", "maps/map wor celduin/map wor celduin.map");
	std::vector<std::string> ordered;
	g.brain->quartermaster.setJournal([&](const std::string &line) {
		for (const char *deed : { "] go for ", "] build " })
		{
			if (const size_t at = line.find(deed); at != std::string::npos)
			{
				const size_t from = at + std::string(deed).size();
				ordered.push_back(line.substr(from, line.find(' ', from) - from));
			}
		}
	});
	g.frames(10);
	REQUIRE(ordered.size() >= 2); // tolerance: both workers have been given something; who stands beside the place has built already
	CHECK(std::count_if(ordered.begin(), ordered.end(), [](const std::string &what) { return what != "GondorFarm"; }) == 1);
	CHECK(std::count(ordered.begin(), ordered.end(), "GondorFarm") >= 1); // tolerance: the same
}

TEST_CASE("ai quartermaster retail: a worker who meets an enemy goes home, and a farm that fell is remembered in the saved game")
{
	OPENBFME_REQUIRE_START(s);
	commandertest::Game g(*s, "FactionMen");
	std::vector<std::string> journal;
	g.brain->quartermaster.setJournal([&journal](const std::string &line) { journal.push_back(line); });
	auto flights = [&] { return std::count_if(journal.begin(), journal.end(), [](const std::string &l) { return l.find("a worker flees from ") != std::string::npos; }); };
	auto mine = [&](const char *name, bool finished) {
		std::vector<Object *> all;
		for (Object *o = g.logic().getFirstObject(); o; o = o->getNextObject())
		{
			if (o->getControllingPlayer() == &g.player() && !o->isEffectivelyDead() && o->getTemplate()->getName() == name && !(finished && o->isUnderConstruction()))
			{
				all.push_back(o);
			}
		}
		return all;
	};
	REQUIRE(mine("MenFortress", true).size() == 1);
	const Coord3D home = *mine("MenFortress", true)[0]->getPosition();
	auto fromHome = [&](const Object &o) { return std::hypot((double)(o.getPosition()->x - home.x), (double)(o.getPosition()->y - home.y)); };
	auto afield = [&]() -> Object * { // a worker on his way
		for (Object *o : mine("MenPorter", true))
		{
			if (o->isInWorld() && fromHome(*o) > 500.0)
			{
				return o;
			}
		}
		return nullptr;
	};
	for (int i = 0; i < 900 && !afield(); ++i)
	{
		g.frames(1);
	}
	Object *worker = afield();
	REQUIRE(worker != nullptr);
	CHECK(flights() == 0);
	Player *human = g.logic().players().getNthPlayer(g.player().getPlayerIndex() == 0 ? 1 : 0);
	for (int i = 0; i < g.logic().players().getPlayerCount(); ++i)
	{
		Player *p = g.logic().players().getNthPlayer(i);
		human = p != &g.player() && p->getPlayerTemplate() == g.player().getPlayerTemplate() ? p : human;
	}
	REQUIRE(human->getPlayerTemplate() == g.player().getPlayerTemplate());
	Object *hero = g.logic().newObject(g.logic().things().findTemplate("GondorBoromir"), human->getDefaultTeam(), {});
	Coord3D beside = *worker->getPosition();
	beside.x += (beside.x > home.x ? 180.0f : -180.0f); // farther out than he is
	beside.z = g.logic().terrain()->getGroundHeight(beside.x, beside.y);
	hero->setPosition(&beside);
	const ObjectID id = worker->getID();
	for (int i = 0; i < 60 && flights() == 0; ++i)
	{
		g.frames(1);
	}
	g.frames(10);
	CHECK(flights() == 1); // one order, not one every second
	g.logic().destroyObject(hero);
	worker = g.logic().findObjectByID(id);
	REQUIRE(worker != nullptr);
	const double before = fromHome(*worker);
	g.frames(15);
	CHECK(fromHome(*worker) < before); // tolerance: a direction, not a distance
	const std::vector<Object *> farms = mine("GondorFarm", true);
	REQUIRE(!farms.empty());
	g.logic().destroyObject(farms[0]);
	g.frames(10);
	std::vector<std::uint8_t> saved;
	std::string error;
	REQUIRE_MESSAGE(g.logic().saveSnapshot(saved, &error), error);
	const std::uint32_t then = g.logic().computeStateHash();
	g.frames(300);
	const std::uint32_t hash = g.logic().computeStateHash();
	g.load(saved);
	CHECK(g.logic().computeStateHash() == then);
	g.frames(300);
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

TEST_CASE("ai quartermaster retail: behind those who fight hand to hand a battalion that shoots is called, when such battalions count as what they are")
{
	OPENBFME_REQUIRE_START(s);
	for (const int counts : { 0, 1 })
	{
		INFO(counts);
		commandertest::Game g(*s, "FactionAngmar");
		AIPlan &plan = g.brain->quartermaster.plan;
		plan.callShooters = counts;
		plan.shootMore = 5000;
		bool called = false;
		g.brain->quartermaster.setJournal([&called](const std::string &line) { called = called || line.find("] call AngmarRhudaurSlingers ") != std::string::npos; });
		for (int i = 0; i < 1500 && !called; ++i)
		{
			g.frames(1);
		}
		CHECK(called == (counts == 1));
	}
}

TEST_CASE("ai quartermaster retail: money that soldiers cannot use goes into upgrades and heroes")
{
	OPENBFME_REQUIRE_START(s);
	int better[2] = {}, left[2] = {};
	for (const int overflow : { 0, 1000 })
	{
		commandertest::Game g(*s, "FactionMen");
		g.brain->quartermaster.plan.overflow = overflow;
		g.frames(1500);
		g.player().getMoney()->deposit(20000);
		int &bought = better[overflow > 0 ? 1 : 0];
		g.brain->quartermaster.setJournal([&bought](const std::string &line) {
			const bool upgrade = line.find("pgrade") != std::string::npos, hero = line.find("Boromir") != std::string::npos || line.find("Faramir") != std::string::npos || line.find("Gandalf") != std::string::npos;
			bought += line.find("] buy ") != std::string::npos && line.rfind(": sent") != std::string::npos && (upgrade || hero) ? 1 : 0;
		});
		g.frames(900);
		left[overflow > 0 ? 1 : 0] = (int)g.player().getMoney()->countMoney();
	}
	CHECK(better[1] > better[0]); // tolerance: how many there are to buy is the retail data's, that there are more is the rule
	CHECK(left[1] < left[0]); // tolerance: as above, the prices are the data's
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

TEST_CASE("ai spellbook retail: a power that makes farms pay more for good is bought first, and every cast falls on farms that do not have it")
{
	OPENBFME_REQUIRE_START(s);
	for (const auto &[faction, needed, science, list] : { std::array<const char *, 4>{ "FactionIsengard", "SCIENCE_Crebain", "SCIENCE_Industry", "SpellBookIndustry" },
			 std::array<const char *, 4>{ "FactionDwarves", "SCIENCE_Heal", "SCIENCE_DwarvenRiches", "SpellBookDwarvenRiches" } })
	{
		INFO(std::string(faction));
		commandertest::Game g(*s, faction);
		AIPlan &plan = g.brain->quartermaster.plan;
		plan.spellIndustry = 3000;
		std::vector<std::string> casts;
		g.brain->quartermaster.setJournal([&](const std::string &line) {
			if (line.find(std::string("] cast ") + list + " for ") != std::string::npos)
			{
				casts.push_back(line);
			}
		});
		PlayerScience &sciences = g.player().science();
		auto has = [&](const char *name) { return sciences.hasScience(TheScienceStore->getScienceFromInternalName(name)); };
		auto touched = [&] {
			std::vector<ObjectID> ids;
			for (const Object *o = g.logic().getFirstObject(); o; o = o->getNextObject())
			{
				const auto *pool = o->getControllingPlayer() == &g.player() ? static_cast<const AttributeModifierPool *>(o->attributeModifierPoolModule()) : nullptr;
				if (pool && pool->hasList(list))
				{
					ids.push_back(o->getID());
				}
			}
			return ids;
		};
		g.frames(60);
		CHECK(has(needed));
		g.frames(1140);
		CHECK(touched().empty());
		sciences.addSciencePurchasePoints(10 - sciences.getSciencePurchasePoints());
		while (casts.empty() && g.logic().getFrame() < 1500)
		{
			g.frames(1);
		}
		CHECK(has(science));
		REQUIRE(casts.size() == 1);
		g.frames(5);
		const std::vector<ObjectID> first = touched();
		REQUIRE(!first.empty()); // how many farms stand together depends on the map's ground
		// what the journal says they pay more is what they pay: three times as much, so two thirds of it is new
		const size_t from = casts[0].find(" for ") + 5;
		const int more = std::stoi(casts[0].substr(from));
		std::map<ObjectID, int> paid;
		g.logic().economy().setIncomeListener([&](const Economy::IncomeEvent &e) { paid[e.object] = e.amount; });
		g.frames(60);
		int all = 0;
		for (const ObjectID id : first)
		{
			const Object *farm = g.logic().findObjectByID(id);
			REQUIRE(farm != nullptr);
			const auto *data = dynamic_cast<const TerrainResourceBehavior *>(farm->findModule("TerrainResourceBehavior"));
			REQUIRE(data != nullptr);
			all += farm->isUnderConstruction() ? 0 : paid[id] * 300 / 30;
		}
		CHECK(more >= all * 2 / 3 * 8 / 10);  // tolerance: more farms, so less for each; rounded payments; farms that rise
		CHECK(more <= all * 2 / 3 * 14 / 10); // tolerance: the same
		g.logic().economy().setIncomeListener(nullptr);

		while (casts.size() < 2 && g.logic().getFrame() < 3600)
		{
			g.frames(1);
		}
		REQUIRE(casts.size() == 2);
		g.frames(5);
		const std::vector<ObjectID> then = touched();
		CHECK(then.size() > first.size()); // tolerance: some of the first may have burned; none got it twice
	}
}

TEST_CASE("ai quartermaster: a way that is safe when a worker sets out does not become dangerous with his first step")
{
	const Coord3D enemy{ 0.0f, 0.0f, 0.0f }, inside{ 450.0f, 0.0f, 0.0f }, outside{ 510.0f, 20.0f, 0.0f }, beyond{ -900.0f, 0.0f, 0.0f }, away{ 900.0f, 300.0f, 0.0f }, beside{ 520.0f, 900.0f, 0.0f };
	auto clear = [&](const Coord3D &from, const Coord3D &place, bool going) { return AIQuartermaster::keepsClear(from, place, enemy, 500, going); };
	for (const bool going : { false, true })
	{
		INFO(going);
		CHECK_FALSE(clear(inside, beyond, going));
		CHECK_FALSE(clear(outside, beyond, going));
		CHECK(clear(inside, away, going));
		CHECK(clear(outside, away, going));
		CHECK(clear(inside, beside, going));
	}
	// an enemy who comes a little nearer does not turn him round, one who comes near does
	const Coord3D from{ 900.0f, 0.0f, 0.0f }, place{ 900.0f, 900.0f, 0.0f };
	for (const auto &[x, sets, goes] : { std::tuple<float, bool, bool>{ 390.0f, true, true }, { 450.0f, false, true }, { 560.0f, false, false } })
	{
		INFO(x);
		const Coord3D foe{ x, 450.0f, 0.0f };
		CHECK(AIQuartermaster::keepsClear(from, place, foe, 500, false) == sets);
		CHECK(AIQuartermaster::keepsClear(from, place, foe, 500, true) == goes);
	}
}

// what the goblins buy in 600 frames with 2000 resources more than they had, with one number of the plan at 0 and at `value`, when they take the enemies to be `parity` as strong as they know
static void withMoney(starttest::Shared &s, int AIPlan::*number, int value, int parity, std::vector<std::string> (&bought)[2])
{
	for (const int on : { 0, 1 })
	{
		commandertest::Game g(s, "FactionWild");
		g.frames(900);
		g.brain->quartermaster.plan.*number = on * value;
		g.brain->quartermaster.plan.parity = parity;
		g.player().getMoney()->deposit(2000);
		g.brain->quartermaster.setJournal([&, on](const std::string &line) {
			const size_t what = line.find("] buy ") != std::string::npos ? line.find("] buy ") + 6 : line.find("] build ") != std::string::npos ? line.find("] build ") + 8 : std::string::npos;
			if (what != std::string::npos && line.rfind(": sent") != std::string::npos)
			{
				bought[on].push_back(line.substr(what, line.find(' ', what) - what));
			}
		});
		g.frames(600);
	}
}

TEST_CASE("ai quartermaster retail: with more money than the caves can spend on cheap goblins they make dearer ones")
{
	OPENBFME_REQUIRE_START(s);
	std::vector<std::string> bought[2];
	withMoney(*s, &AIPlan::tempo, 1, AIPlan().parity, bought);
	int cheap[2] = {};
	for (const int on : { 0, 1 })
	{
		std::string all;
		for (const std::string &what : bought[on])
		{
			cheap[on] += what == "GoblinFighterHorde" ? 1 : 0;
			all += " " + what;
		}
	}
	CHECK(cheap[1] < cheap[0]); // tolerance: how many fit into the time is the retail data's, that there are fewer is the rule
}

TEST_CASE("ai quartermaster retail: money that waits for a free cave builds another one, or pays who can")
{
	OPENBFME_REQUIRE_START(s);
	std::vector<std::string> bought[2];
	withMoney(*s, &AIPlan::kept, 100, AIPlan::kMost, bought);
	int caves[2] = {}; // and the workers who build them
	for (const int on : { 0, 1 })
	{
		std::string all;
		for (const std::string &what : bought[on])
		{
			caves[on] += what == "GoblinCave" || what == "GoblinFissure" || what == "WildSpiderPit" || what == "WildPorter" ? 1 : 0;
			all += " " + what;
		}
	}
	CHECK(caves[1] > caves[0]); // tolerance: how many workers there are is the game's, that there are more caves is the rule
}
