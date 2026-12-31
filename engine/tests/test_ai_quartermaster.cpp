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
#include "GameLogic/Module/TerrainResourceBehavior.h"
#include "GameLogic/Object/AttributeModifierPool.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SkirmishAI/AIBuildSites.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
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
	int workers = 0; // one is left: a second one finds another place, and one near him is begun at once
	for (Object *o = g.logic().getFirstObject(); o; o = o->getNextObject())
	{
		if (o->getControllingPlayer() == &g.player() && g.logic().economy().templateKindOf(*o->getTemplate(), "DOZER") && ++workers > 1)
		{
			o->kill(DAMAGE_UNRESISTABLE, 0);
		}
	}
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

TEST_CASE("ai quartermaster retail: two workers who set out in the same moment do not go to the same place")
{
	OPENBFME_REQUIRE_START(s);
	for (const char *faction : { "FactionMen", "FactionWild", "FactionMordor" })
	{
		INFO(std::string(faction));
		commandertest::Game g(*s, faction);
		g.brain->quartermaster.plan.workers = 8;
		std::set<std::string> trips;
		int twice = 0;
		g.brain->quartermaster.setJournal([&](const std::string &line) {
			const size_t what = line.find("] go for ");
			twice += what != std::string::npos && !trips.insert(line.substr(0, line.find(' ')) + line.substr(what)).second ? 1 : 0;
		});
		g.player().getMoney()->deposit(6000);
		g.frames(1800);
		CHECK(twice == 0);
	}
}

TEST_CASE("ai quartermaster retail: the first production building is one, also while its worker is still on his way")
{
	OPENBFME_REQUIRE_START(s);
	commandertest::Game g(*s, "FactionMen", "maps/map wor celduin/map wor celduin.map");
	g.brain->quartermaster.plan.farmsFirst = 0; // so that one of the first two workers goes for it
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

TEST_CASE("ai quartermaster retail: both workers begin a farm, then comes the first soldiers' building")
{
	OPENBFME_REQUIRE_START(s);
	for (const char *faction : { "FactionMen", "FactionWild", "FactionAngmar" })
	{
		INFO(std::string(faction));
		commandertest::Game g(*s, faction, "maps/map wor celduin/map wor celduin.map");
		std::string begun, told; // a letter for each building that is paid: a farm or another
		g.brain->quartermaster.setJournal([&](const std::string &line) {
			const size_t at = line.find("] build ");
			if (at != std::string::npos && line.find(": sent") != std::string::npos)
			{
				const std::string name = line.substr(at + 8, line.find(' ', at + 8) - at - 8);
				begun += name == "GondorFarm" || name == "WildMineShaft" || name == "AngmarMill" ? 'f' : 'p';
			}
			told += line.substr(0, 160) + "\n";
		});
		g.frames(400);
		INFO(told);
		CHECK(begun.substr(0, 3) == "ffp");
	}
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
	worker = g.logic().findObjectByID(id);
	REQUIRE(worker != nullptr);
	const double before = fromHome(*worker);
	g.frames(10);
	CHECK(flights() == 1); // one order, not one every second
	REQUIRE(g.logic().findObjectByID(id) == worker);
	CHECK(fromHome(*worker) < before); // tolerance: a direction, not a distance
	g.logic().destroyObject(hero);
	g.frames(15);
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

TEST_CASE("ai quartermaster retail: nobody builds where somebody out of sight shot at a farm")
{
	OPENBFME_REQUIRE_START(s);
	for (const bool shot : { false, true })
	{
		INFO(shot);
		commandertest::Game g(*s, "FactionMen");
		int told = 0;
		g.brain->quartermaster.setJournal([&told](const std::string &line) { told += line.find("somebody out of sight shoots at ") != std::string::npos ? 1 : 0; });
		std::set<ObjectID> farms;
		auto next = [&](bool finished) -> Object * { // a farm that was not there before
			for (Object *o = g.logic().getFirstObject(); o; o = o->getNextObject())
			{
				const bool ready = !o->isUnderConstruction() && !o->isEffectivelyDead(); // one whose worker is still on his way is dead
				if (o->getControllingPlayer() == &g.player() && o->getTemplate()->getName() == "GondorFarm" && (ready || !finished) && farms.insert(o->getID()).second)
				{
					return o;
				}
			}
			return nullptr;
		};
		Object *farm = nullptr;
		for (int i = 0; i < 900 && !farm; ++i)
		{
			g.frames(1);
			farm = next(true);
		}
		REQUIRE(farm != nullptr);
		const Coord3D place = *farm->getPosition();
		g.frames(10); // it stands and is whole
		if (shot)
		{
			DamageInfo hit;
			hit.m_input.m_damageType = DAMAGE_UNRESISTABLE;
			hit.m_input.m_amount = 10.0f;
			farm->attemptDamage(hit);
			g.frames(5);
			CHECK(told == 1);
			std::vector<std::uint8_t> saved;
			std::string error;
			REQUIRE_MESSAGE(g.logic().saveSnapshot(saved, &error), error);
			const ObjectID id = farm->getID();
			const std::uint32_t then = g.logic().computeStateHash();
			g.load(saved);
			CHECK(g.logic().computeStateHash() == then);
			farm = g.logic().findObjectByID(id);
			REQUIRE(farm != nullptr);
			g.logic().destroyObject(farm);
		}
		else
		{
			for (int i = 0; i < g.logic().players().getPlayerCount(); ++i) // somebody with a sword did it
			{
				Player *p = g.logic().players().getNthPlayer(i);
				if (p != &g.player() && p->getPlayerTemplate() == g.player().getPlayerTemplate())
				{
					Object *hero = g.logic().newObject(g.logic().things().findTemplate("GondorBoromir"), p->getDefaultTeam(), {});
					hero->setPosition(&place);
					g.frames(5);
					g.logic().destroyObject(farm);
					g.frames(5);
					g.logic().destroyObject(hero);
				}
			}
			CHECK(told == 0);
		}
		g.frames(10);
		while (next(false))
		{
		}
		int again = 0;
		for (int i = 0; i < 1800; ++i)
		{
			g.frames(1);
			while (const Object *o = next(false))
			{
				again += std::hypot((double)(o->getPosition()->x - place.x), (double)(o->getPosition()->y - place.y)) < 300.0 ? 1 : 0;
			}
		}
		const bool comes = again > 0;
		CHECK(comes == !shot);
	}
}

TEST_CASE("ai quartermaster retail: a thrall master calls the battalion that is worth most, which stands in his place")
{
	OPENBFME_REQUIRE_START(s);
	for (const int afar : { 0, 1000 }) // whether who strikes from afar is worth more
	{
		INFO(afar);
		commandertest::Game g(*s, "FactionAngmar");
		AIPlan &plan = g.brain->quartermaster.plan;
		plan.afar = afar;
		plan.shootMore = 1000;
		std::string called;
		g.brain->quartermaster.setJournal([&called](const std::string &line) {
			const size_t from = line.find("] call "), to = line.find(" at ", from);
			called = called.empty() && from != std::string::npos ? line.substr(from + 7, to - from - 7) : called;
		});
		auto standing = [&](const std::string &name) {
			int n = 0;
			for (const Object *o = g.logic().getFirstObject(); o; o = o->getNextObject())
			{
				n += o->getControllingPlayer() == &g.player() && !o->isEffectivelyDead() && o->getTemplate()->getName() == name ? 1 : 0;
			}
			return n;
		};
		for (int i = 0; i < 1500 && called.empty(); ++i)
		{
			g.frames(1);
		}
		REQUIRE(called == (afar == 0 ? "AngmarOrcWarriors" : "AngmarRhudaurSlingers"));
		CHECK(standing("AngmarThrallMaster") == 1);
		CHECK(standing(called) == 0);
		g.frames(50);
		CHECK(standing("AngmarThrallMaster") == 0);
		CHECK(standing(called) == 1);
	}
}

TEST_CASE("ai quartermaster retail: where no more farms can earn, one is built for its command points")
{
	OPENBFME_REQUIRE_START(s);
	int farms[2] = {};
	for (const int room : { 0, 1 })
	{
		commandertest::Game g(*s, "FactionMen");
		AIPlan &plan = g.brain->quartermaster.plan;
		plan.roomFarms = room;
		plan.reach = 500; // soon there is no free ground left
		g.frames(600);
		g.player().getMoney()->deposit(10000);
		g.frames(1500);
		for (const Object *o = g.logic().getFirstObject(); o; o = o->getNextObject())
		{
			farms[room] += o->getControllingPlayer() == &g.player() && o->getTemplate()->getName() == "GondorFarm" ? 1 : 0;
		}
	}
	CHECK(farms[1] > farms[0]); // tolerance: how many fit is the map's, that there are more is the rule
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

TEST_CASE("ai quartermaster: what one of many farms earns is what TerrainResourceBehavior pays")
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
	REQUIRE(e.size() == numbers + 2 * 4 + 2 * 14 + 4 + 3 * 4 + 8 + 4 * 8); // no places and trips, two looks for a place, the wish, no farms that stand, burned or are shot at, what came back, four purses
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
