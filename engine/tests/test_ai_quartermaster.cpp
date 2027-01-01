// OpenBFME unit tests. GPL-3.0.
// AIQuartermaster and AISpellbook (Commander v2): what the commander builds and buys with every retail faction, alone on a map. How much it earns is measured by
// tools/ai_v2; here: that it does all of it, only with orders the game accepts, and goes on after a load as if nothing had happened.
// SKIPs without ROTWK_INSTALL / BFME2_INSTALL.

#include "doctest.h"

#include "CommanderTestUtil.h"
#include "EconTestUtil.h"
#include "MoveTestUtil.h"

#include "Common/Player.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/Economy.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SkirmishAI/AIBuildSites.h"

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
	catalog.build(g.logic(), *g.player().getPlayerTemplate(), {});
	AIHoldings have;
	have.scan(g.logic(), g.player(), catalog);
	for (const AIHoldings::Building &b : have.buildings)
	{
		const AICatalog::Item &item = catalog.items()[(size_t)b.item];
		t.farms += b.finished && item.claimRadius > 0.0f && !item.income.empty() ? 1 : 0;
		t.factories += b.finished && item.factory && item.commandPointBonus == 0 ? 1 : 0;
	}
	t.workers = (int)have.workers.size();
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
	g.frames(600);
	const int workersBefore = tallyOf(g).workers;
	g.frames(300);
	const std::uint32_t hash = g.logic().computeStateHash();

	const Tally t = tallyOf(g);
	INFO(std::string(faction));
	CHECK(t.farms >= 6); // tolerance: exact count depends on map ground and creeps; checks economy is built
	CHECK(t.factories >= 1); // tolerance: exact count depends on map ground and creeps; checks production is built
	// pin: accuracy/attack-approach-move-ability: Angmar's last worker dies to a goblin lair's guards at frame 1749, and the AI has two new ones by frame 2100: 2 -> 0 at the end
	CHECK(std::max(workersBefore, t.workers) >= 1); // tolerance: creeps may just have killed a worker; checks workers stay active in the last minute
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

TEST_CASE("ai build sites: open ground for a farm is found on an empty map, and no site with BFME1's data, which has no farm grid")
{
	for (const bool bfme1 : { false, true })
	{
		CAPTURE(bfme1);
		movetest::MoveWorld w(100, 100, "", bfme1);
		WorldHeightMap map;
		map.m_width = map.m_height = 201;
		map.m_boundaries = { { 200, 200 } };
		map.m_data.assign(201 * 201, 0);
		TerrainLogic terrain;
		std::vector<std::string> problems;
		terrain.init(map, MapChunks(), &problems);
		w.logic->setTerrain(&terrain);
		w.logic->economy().resources().init(econtest::FlatTerrain(2000.0f, 2000.0f), 20.0f);
		const float radius = 300.0f;
		const Coord3D middle{ 1000.0f, 1000.0f, 0.0f };
		const AIBuildSites sites(*w.logic, *w.players.findPlayerWithName("Alice"), middle, 400);
		CHECK(sites.shapeOf(radius).cells == (bfme1 ? 0 : 709)); // the points (x, y) with x * x + y * y <= 15 * 15: 300 is 15 cells of 20
		const std::vector<AIBuildSites::Site> found = sites.best(radius, 40, 1, [](const Coord3D &, int ground) { return ground + 1; }); // also a place without ground is worth something
		CHECK(found.size() == (bfme1 ? 0u : 1u));
		CHECK((bfme1 || found.at(0).ground == 1000));
		const AIBuildSites corner(*w.logic, *w.players.findPlayerWithName("Alice"), Coord3D{ 0.0f, 0.0f, 0.0f }, 400); // a home whose reach takes in the point (0, 0)
		CHECK(corner.best(radius, 40, 1, [](const Coord3D &, int) { return 1; }).size() == (bfme1 ? 0u : 1u));
		w.logic->setTerrain(nullptr);
	}
}

TEST_CASE("ai quartermaster: what one of many farms earns follows ResourceModifierValues, two per cent less for each one after the list")
{
	const std::vector<int> values{ 100, 100, 95, 90 };
	CHECK(AIQuartermaster::farmFactor(values, 1) == 100);
	CHECK(AIQuartermaster::farmFactor(values, 3) == 90);
	CHECK(AIQuartermaster::farmFactor(values, 4) == 90); // the first behind the list: two per cent less for each one after it
	CHECK(AIQuartermaster::farmFactor(values, 6) == 86);
	CHECK(AIQuartermaster::farmFactor(values, 49) == 0);
	CHECK(AIQuartermaster::farmFactor(values, 60) == 0);
	CHECK(AIQuartermaster::farmFactor({}, 0) == 0); // a filter without values: the engine pays each farm its least, 1
	CHECK(AIQuartermaster::farmFactor({}, 5) == 0);
}

TEST_CASE("ai quartermaster: a save with many places where nothing came to stand loads again")
{
	XferSave empty;
	AIQuartermaster().xfer(empty);
	const size_t numbers = AIPlan::fields().size() * 4 + 4; // the plan and the count of the (no) roots come before the places
	const std::vector<std::uint8_t> &e = empty.data();
	REQUIRE(e.size() == numbers + 4 + 2 * 14 + 4 + 3 * 8); // no places, two looks for one, how long hands were short, three purses
	XferSave places;
	std::uint32_t count = 200;
	places.xferUnsignedInt(&count);
	for (std::uint32_t i = 0; i < count; ++i)
	{
		float x = (float)(10 * i), y = 5.0f;
		std::uint32_t frame = 100 + i;
		std::string nothing; // the name of what should have risen is cleared when it did not
		ObjectID worker = (ObjectID)7;
		std::int32_t shunned = 100;
		places.xferReal(&x);
		places.xferReal(&y);
		places.xferUnsignedInt(&frame);
		places.xferAsciiString(&nothing);
		places.xferObjectID(&worker);
		places.xferInt(&shunned);
	}
	std::vector<std::uint8_t> saved(e.begin(), e.begin() + (std::ptrdiff_t)numbers);
	saved.insert(saved.end(), places.data().begin(), places.data().end());
	saved.insert(saved.end(), e.begin() + (std::ptrdiff_t)numbers + 4, e.end());
	AIQuartermaster loaded;
	XferLoad load(saved);
	REQUIRE_NOTHROW(loaded.xfer(load));
	XferSave again;
	loaded.xfer(again);
	CHECK(again.data() == saved);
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
