// OpenBFME unit tests. GPL-3.0.
// Phase 4 (Commander v2): AIBattlefield (what counts), AIForecast (what would come of a fight), AIStrategist (where the bands go), AITactician::carryOut (one order for a
// band) and the whole brain in a retail game. Nothing in the fog may change a decision.

#include "doctest.h"

#include "CombatTestUtil.h"
#include "CommanderTestUtil.h"
#include "HordeCompleteTestUtil.h"
#include "StartTestUtil.h"

#include "Common/MapObject.h"
#include "Common/Player.h"
#include "Common/PlayerTemplate.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/AI/AICommands.h"
#include "GameLogic/GameLogicDispatch.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/PlayerCommands.h"
#include "GameLogic/SkirmishAI/AIActuator.h"
#include "GameLogic/SkirmishAI/AIBattlefield.h"
#include "GameLogic/SkirmishAI/AIForecast.h"
#include "GameLogic/SkirmishAI/AIKnowledge.h"
#include "GameLogic/SkirmishAI/AIPlan.h"
#include "GameLogic/SkirmishAI/AIStrategist.h"
#include "GameLogic/SkirmishAI/AITactician.h"
#include "GameLogic/System/ShroudManager.h"

#include <algorithm>
#include <string>
#include <vector>

namespace
{
const char kStratIni[] =
	"Object StratFortress\n"
	"  KindOf = STRUCTURE SELECTABLE COMMANDCENTER IMMUNE_TO_CAPTURE\n"
	"  BuildCost = 5000\n"
	"  VisionRange = 350\n"
	"  ShroudClearingRange = 350\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 7500\n"
	"    InitialHealth = 7500\n"
	"  End\n"
	"End\n"
	"Object StratFoundation\n" // in some factions' data it has the price, and the fortress on it has none
	"  KindOf = STRUCTURE SELECTABLE BASE_FOUNDATION\n"
	"  BuildCost = 5000\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"    InitialHealth = 100\n"
	"  End\n"
	"End\n"
	"ChildObject StratFreeFortress StratFortress\n"
	"  BuildCost = 0\n"
	"End\n"
	"Object StratFarm\n"
	"  KindOf = STRUCTURE SELECTABLE\n"
	"  BuildCost = 300\n"
	"  VisionRange = 200\n"
	"  ShroudClearingRange = 200\n"
	"  Behavior = TerrainResourceBehavior ModuleTag_Farm\n"
	"    Radius = 200\n"
	"    MaxIncome = 25\n"
	"    IncomeInterval = 30\n"
	"  End\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 300\n" // falls to one squad in half a minute
	"    InitialHealth = 300\n"
	"  End\n"
	"End\n"
	"ChildObject StratInfantry Swordsman\n"
	"  BuildCost = 350\n"
	"  VisionRange = 300\n"
	"  ShroudClearingRange = 300\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 600\n"
	"    InitialHealth = 600\n"
	"  End\n"
	"End\n"
	"ChildObject StratRaider Swordsman\n"
	"  BuildCost = 500\n"
	"  VisionRange = 350\n"
	"  ShroudClearingRange = 350\n"
	"  LocomotorSet\n"
	"    Locomotor = WalkerLoco\n"
	"    Condition = SET_NORMAL\n"
	"    Speed = 85\n"
	"  End\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 700\n"
	"    InitialHealth = 700\n"
	"  End\n"
	"End\n";

struct StratFogWorld : combattest::CombatWorld
{
	ShroudManager shroud;
	GameLogicDispatch dispatch;
	AICommands orders;
	PlayerCommands groups;
	AIKnowledge known;
	AIPlan plan;
	std::vector<GameMessage> sent;
	const AIActuator::Sink sink = [this](const GameMessage &m) {
		sent.push_back(m);
		dispatch.dispatch(m);
	};
	StratFogWorld() : CombatWorld(kStratIni, 400), shroud(*logic), dispatch(*logic)
	{
		shroud.init(40.0f, 1);
		shroud.setExtent(0.0f, 0.0f, 4000.0f, 4000.0f);
		shroud.attach();
		shroud.revealMapForPlayer(playerOf('A')->getPlayerIndex());
		shroud.revealMapForPlayer(playerOf('B')->getPlayerIndex());
		// Mark both sides playable so that B is an opponent and not a creep
		const_cast<PlayerTemplate *>(playerOf('A')->getPlayerTemplate())->m_playableSide = true;
		const_cast<PlayerTemplate *>(playerOf('B')->getPlayerTemplate())->m_playableSide = true;
		orders.registerHandlers(dispatch);
		groups.registerHandlers(dispatch);
	}
	~StratFogWorld()
	{
		logic->reset();
	}
	void show(float x, float y, float radius)
	{
		shroud.revealCircle(x, y, radius, 1u << playerOf('A')->getPlayerIndex(), true);
	}
	void squads(int n, char side, float x, float y)
	{
		for (int i = 0; i < n; ++i)
		{
			unit("StratInfantry", side, x + (float)(i % 5) * 30.0f, y + (float)(i / 5) * 30.0f);
		}
	}
	// the next frame at which the strategist looks at everything
	void toDecision()
	{
		do
		{
			frames(1);
		} while (logic->getFrame() % 30 != 0);
	}
	// one turn of player A: what he knows, what he decides and what he orders
	void turn(AIStrategist &strategist, AITactician *tactician = nullptr)
	{
		const Player &a = *playerOf('A');
		known.update(*logic, a);
		AIActuator act(*logic, *playerOf('A'), known, sink);
		const AIBattlefield field(*logic, a, known);
		strategist.think(*logic, a, field, plan, act);
		if (tactician)
		{
			tactician->carryOut(*logic, a, known, field, strategist, plan, act);
		}
	}
	std::uint32_t hashOf(const AIStrategist &s) const
	{
		StateHasher h;
		s.crc(h);
		return h.value();
	}
};

// a flat map on which the enemy's start position is known
struct StratMapWorld : StratFogWorld
{
	WorldHeightMap heights;
	MapChunks chunks;
	TerrainLogic ground;
	StratMapWorld(float x, float y)
	{
		heights.m_width = heights.m_height = 400;
		heights.m_dataSize = heights.m_width * heights.m_height;
		heights.m_data.assign((size_t)heights.m_dataSize, 0);
		heights.m_boundaries.push_back(ICoord2D{ 400, 400 });
		MapObject start;
		start.m_isWaypoint = true;
		start.m_location = Coord3D{ x, y, 0.0f };
		start.m_properties.setInt("waypointID", 1);
		start.m_properties.setAsciiString("waypointName", "Player_2_Start");
		chunks.objects.push_back(start);
		ground.init(heights, chunks);
		logic->setTerrain(&ground);
	}
	~StratMapWorld()
	{
		logic->setTerrain(nullptr);
	}
};

using Band = AIStrategist::Band;
using Task = AIStrategist::Task;
} // namespace

TEST_CASE("ai battlefield: farms earn and houses shoot by their data, the fog hides the rest")
{
	StratFogWorld w;
	w.unit("StratFortress", 'A', 400.0f, 400.0f);
	Object *own = w.unit("StratInfantry", 'A', 500.0f, 400.0f);
	Object *farm = w.unit("StratFarm", 'B', 1500.0f, 1500.0f);
	Object *foe = w.unit("StratInfantry", 'B', 1450.0f, 1500.0f);
	w.unit("StratInfantry", 'B', 3000.0f, 3000.0f);
	w.show(1500.0f, 1500.0f, 300.0f);
	w.frames(6);
	w.known.update(*w.logic, *w.playerOf('A'));
	const AIBattlefield field(*w.logic, *w.playerOf('A'), w.known);
	REQUIRE(field.own.size() == 1);
	CHECK(field.own[0].squad.id == own->getID());
	CHECK(field.own[0].worth == 350);
	CHECK(field.hasHome);
	CHECK(field.homeX == 400);
	REQUIRE(field.houses.size() == 1);
	CHECK(!field.houses[0].farm);
	CHECK(!field.houses[0].armed);
	REQUIRE(field.foes.size() == 1);
	CHECK(field.foes[0].id == foe->getID());
	CHECK(field.foes[0].visible);
	REQUIRE(field.targets.size() == 1);
	CHECK(field.targets[0].id == farm->getID());
	CHECK(field.targets[0].farm);
}

TEST_CASE("ai battlefield: the fortress is home and worth its foundation, whatever its own price")
{
	StratFogWorld w;
	w.unit("StratFarm", 'A', 2000.0f, 1500.0f); // dearer than the fortress itself, and far away
	w.unit("StratFoundation", 'A', 400.0f, 400.0f);
	w.unit("StratFreeFortress", 'A', 400.0f, 400.0f);
	w.unit("StratFoundation", 'B', 3000.0f, 3000.0f);
	Object *his = w.unit("StratFreeFortress", 'B', 3000.0f, 3000.0f);
	w.show(3000.0f, 3000.0f, 300.0f);
	w.frames(6);
	w.known.update(*w.logic, *w.playerOf('A'));
	const AIBattlefield field(*w.logic, *w.playerOf('A'), w.known);
	CHECK(field.hasHome);
	CHECK(field.homeX == 400);
	CHECK(field.homeY == 400);
	REQUIRE(field.houses.size() == 2); // the foundation is none
	const auto fortress = std::find_if(field.houses.begin(), field.houses.end(), [](const AIBattlefield::House &h) { return h.fortress; });
	REQUIRE(fortress != field.houses.end());
	CHECK(fortress->cost == 5000);
	REQUIRE(field.targets.size() == 1);
	CHECK(field.targets[0].id == his->getID());
	CHECK(field.targets[0].cost == 5000);
}

TEST_CASE("ai forecast: numbers decide, old sightings weigh less, and who is far away comes in part")
{
	StratFogWorld w;
	w.squads(6, 'A', 500.0f, 400.0f);
	w.squads(2, 'B', 1500.0f, 1500.0f);
	w.show(1500.0f, 1500.0f, 300.0f);
	w.frames(6);
	w.known.update(*w.logic, *w.playerOf('A'));
	const AIBattlefield field(*w.logic, *w.playerOf('A'), w.known);
	const AIForecast ask(*w.logic, field, w.plan, AIForecast::Unseen{});
	AIForecast::Question q;
	q.x = q.y = 1500;
	for (const AIBattlefield::Own &u : field.own)
	{
		q.who.push_back(&u);
	}
	const AIForecast::Result six = ask.fight(q);
	CHECK(six.met == 700);
	CHECK(six.foeLeft == 0);
	CHECK(six.won());
	CHECK(six.ownLeft > 700); // tolerance: three to one leaves most of the larger side
	q.who.resize(1);
	const AIForecast::Result one = ask.fight(q);
	CHECK(one.ownLeft == 0);
	CHECK(one.foeLeft > 300); // tolerance: one against two loses clearly
	CHECK(!one.won());

	// soldiers nobody has seen get bodies
	const AIForecast rumour(*w.logic, field, w.plan, AIForecast::Unseen{ 1400, 1500, 1500 });
	CHECK(rumour.fight(q).met == 2100);
	q.rumours = 0;
	CHECK(rumour.fight(q).met == 700);

	AIBattlefield::Foe lost = field.foes.front();
	lost.visible = false;
	lost.age = (std::uint32_t)w.plan.foeMemory;
	CHECK(AIForecast::weightOf(lost, w.plan) == 1000);
	lost.age = (std::uint32_t)(w.plan.foeMemory + w.plan.foeFade / 2);
	CHECK(AIForecast::weightOf(lost, w.plan) == 500);
	lost.age = (std::uint32_t)(w.plan.foeMemory + w.plan.foeFade);
	CHECK(AIForecast::weightOf(lost, w.plan) == 0);
}

TEST_CASE("ai strategy: what is in the fog changes nothing")
{
	std::uint32_t hashes[2];
	for (int hidden = 0; hidden < 2; ++hidden) // the enemy stands here or there, and nobody can see it
	{
		StratFogWorld w;
		w.unit("StratFortress", 'A', 400.0f, 400.0f);
		w.squads(3, 'A', 500.0f, 400.0f);
		w.show(450.0f, 400.0f, 350.0f);
		w.squads(5, 'B', hidden ? 3200.0f : 1400.0f, 3200.0f);
		AIStrategist strategist;
		for (int i = 0; i < 4; ++i)
		{
			w.toDecision();
			w.turn(strategist);
		}
		CHECK(!strategist.economy().underAttack);
		CHECK(strategist.order(Band::Host).task == Task::Gather);
		hashes[hidden] = w.hashOf(strategist);
	}
	CHECK(hashes[0] == hashes[1]);
}

TEST_CASE("ai strategy: the host goes where it wins, a raid at home is for a few")
{
	StratFogWorld w;
	w.unit("StratFortress", 'A', 400.0f, 400.0f);
	w.squads(10, 'A', 700.0f, 700.0f);
	w.plan.raidShare = 0;
	Object *farm = w.unit("StratFarm", 'B', 2000.0f, 2000.0f);
	w.squads(1, 'B', 1950.0f, 1950.0f);
	w.show(2000.0f, 2000.0f, 300.0f);
	w.toDecision();
	AIStrategist strategist;
	AITactician tactician;
	w.turn(strategist, &tactician);
	const AIStrategist::Order &host = strategist.order(Band::Host);
	CHECK(host.task == Task::Assault);
	CHECK(host.target == farm->getID());
	CHECK(strategist.members().size() == 10);

	// the whole band gets one march order: its slowest squad sets the pace
	int marches = 0;
	for (const GameMessage &m : w.sent)
	{
		marches += m.getType() == MSG_DO_ATTACKMOVETO || m.getType() == MSG_DO_MOVETO ? 1 : 0;
	}
	CHECK(marches == 1);

	// a raid: a few squads turn on it, the others stay on the farm
	Object *raider = w.unit("StratInfantry", 'B', 500.0f, 650.0f);
	w.show(500.0f, 600.0f, 300.0f);
	w.toDecision();
	w.turn(strategist, &tactician);
	CHECK(w.known.find(raider->getID()) != nullptr);
	CHECK(strategist.economy().underAttack);
	CHECK(!strategist.economy().emergencyDefense);
	int guards = 0;
	for (const auto &[id, m] : strategist.members())
	{
		guards += m.band == Band::Errand && m.errand.task == Task::Defend ? 1 : 0;
	}
	CHECK(guards == 2);
	CHECK(strategist.order(Band::Host).task == Task::Assault);
}

TEST_CASE("ai strategy: an army at the enemy's base sends a few squads home, not everybody")
{
	StratFogWorld w;
	w.unit("StratFortress", 'A', 400.0f, 400.0f);
	w.unit("StratFarm", 'A', 700.0f, 300.0f);
	w.squads(10, 'A', 2800.0f, 2800.0f);
	w.plan.raidShare = 0;
	w.unit("StratFortress", 'B', 3300.0f, 3300.0f);
	w.show(3300.0f, 3300.0f, 400.0f);
	w.toDecision();
	AIStrategist strategist;
	w.turn(strategist);
	REQUIRE(strategist.order(Band::Host).task == Task::Assault);

	w.plan.killWorth = AIPlan::kMost; // these two are worth the way
	w.squads(2, 'B', 750.0f, 350.0f); // nobody is at home
	w.show(700.0f, 300.0f, 400.0f);
	w.toDecision();
	w.turn(strategist);
	CHECK(strategist.economy().underAttack);
	CHECK(strategist.order(Band::Host).task == Task::Assault);
	int host = 0;
	for (const auto &[id, m] : strategist.members())
	{
		host += m.band == Band::Host ? 1 : 0;
	}
	CHECK(host == 6); // three against two would lose too many
}

TEST_CASE("ai strategy: a farm far from the base is weighed against what the army can win elsewhere, the base is not")
{
	enum { FarmForNothing, FarmForAll, Base };
	for (const int at : { FarmForNothing, FarmForAll, Base })
	{
		INFO(at);
		StratFogWorld w;
		w.unit("StratFortress", 'A', 400.0f, 400.0f);
		w.unit("StratFarm", 'A', at == Base ? 700.0f : 1700.0f, 400.0f);
		w.squads(12, 'A', 500.0f, 500.0f);
		w.plan.raidShare = 0;
		w.plan.homeWorth = at == FarmForAll ? AIPlan::kMost : 0;
		w.squads(6, 'B', at == Base ? 750.0f : 1700.0f, 450.0f); // nearly everybody has to go to beat them
		w.show(at == Base ? 700.0f : 1700.0f, 400.0f, 400.0f);
		w.unit("StratFortress", 'B', 1800.0f, 2600.0f); // nobody guards it
		w.show(1800.0f, 2600.0f, 400.0f);
		w.toDecision();
		AIStrategist strategist;
		w.turn(strategist);
		int guards = 0;
		for (const auto &[id, m] : strategist.members())
		{
			guards += m.band == Band::Errand && m.errand.task == Task::Defend ? 1 : 0;
		}
		CHECK(strategist.economy().underAttack);
		CHECK((strategist.order(Band::Host).task == Task::Assault) == (at == FarmForNothing));
		CHECK((guards == 0) == (at == FarmForNothing));
	}
}

TEST_CASE("ai strategy: enemies at two farms are met at both, and one place is given up when there are too many")
{
	StratFogWorld w;
	w.unit("StratFortress", 'A', 1000.0f, 1000.0f);
	w.unit("StratFarm", 'A', 300.0f, 1000.0f);
	w.unit("StratFarm", 'A', 1700.0f, 1000.0f);
	w.squads(3, 'A', 600.0f, 1000.0f);
	w.squads(3, 'A', 1300.0f, 1000.0f);
	w.plan.raidShare = 0;
	w.squads(1, 'B', 200.0f, 1000.0f);
	w.squads(1, 'B', 1800.0f, 1000.0f);
	w.show(1000.0f, 1000.0f, 1500.0f);
	w.toDecision();
	AIStrategist strategist;
	AITactician tactician;
	w.turn(strategist, &tactician);
	auto guards = [&](bool west) {
		int n = 0;
		for (const auto &[id, m] : strategist.members())
		{
			n += m.band == Band::Errand && m.errand.task == Task::Defend && (m.errand.x < 1000) == west ? 1 : 0;
		}
		return n;
	};
	CHECK(guards(true) == 2);
	CHECK(guards(false) == 2);
	for (const auto &[id, m] : strategist.members())
	{
		const bool west = w.logic->findObjectByID(id)->getPosition()->x < 1000.0f;
		CHECK((m.band != Band::Errand || (m.errand.x < 1000) == west)); // tolerance: a side of the map, not a number; the nearest go
	}

	// ten of them in the west: that farm is lost, the other one is not
	w.squads(9, 'B', 200.0f, 1050.0f);
	w.toDecision();
	w.turn(strategist, &tactician);
	CHECK(guards(false) == 2);
	CHECK(guards(true) == 0);
}

TEST_CASE("ai strategy: a squad on its own burns a farm nobody guards, and leaves when the guards come")
{
	StratFogWorld w;
	w.unit("StratFortress", 'A', 400.0f, 400.0f);
	w.unit("StratFarm", 'A', 600.0f, 300.0f);
	w.squads(4, 'A', 500.0f, 500.0f);
	w.unit("StratFortress", 'B', 3500.0f, 3500.0f);
	Object *open = w.unit("StratFarm", 'B', 2000.0f, 2600.0f);
	Object *guarded = w.unit("StratFarm", 'B', 2600.0f, 2000.0f);
	w.squads(6, 'B', 2600.0f, 1900.0f);
	for (const Object *seen : { open, guarded })
	{
		w.show(seen->getPosition()->x, seen->getPosition()->y, 300.0f);
	}
	w.toDecision();
	AIStrategist strategist;
	AITactician tactician;
	w.turn(strategist, &tactician);
	auto raiders = [&](ObjectID target) {
		int n = 0;
		for (const auto &[id, m] : strategist.members())
		{
			n += m.band == Band::Errand && m.errand.task == Task::Raid && (target == INVALID_ID || m.errand.target == target) ? 1 : 0;
		}
		return n;
	};
	CHECK(raiders(open->getID()) == 1);
	CHECK(raiders(guarded->getID()) == 0);
	CHECK(raiders(INVALID_ID) == 1); // a third of four squads is one

	// it walks there and attacks it
	auto attacks = [&] { return w.sent.back().getType() == MSG_DO_ATTACK_OBJECT; };
	for (int i = 0; i < 200 && !attacks(); ++i)
	{
		w.frames(3);
		w.turn(strategist, &tactician);
	}
	CHECK(attacks());
	CHECK(raiders(open->getID()) == 1);

	w.squads(6, 'B', 2050.0f, 2500.0f);
	w.toDecision();
	w.turn(strategist, &tactician);
	CHECK(raiders(open->getID()) == 0);
	CHECK(raiders(guarded->getID()) == 0);

	// somebody stronger comes at the squad itself
	const auto out = std::find_if(strategist.members().begin(), strategist.members().end(), [](const auto &m) { return m.second.band == Band::Errand; });
	REQUIRE(out != strategist.members().end());
	const Coord3D *at = w.logic->findObjectByID(out->first)->getPosition();
	w.squads(3, 'B', at->x + 150.0f, at->y);
	w.toDecision();
	w.turn(strategist, &tactician);
	CHECK(std::any_of(strategist.members().begin(), strategist.members().end(), [](const auto &m) { return m.second.band == Band::Errand && m.second.errand.task == Task::Retire; }));
}

TEST_CASE("ai strategy: when nothing of the enemy is known any more, the army goes where he lived, stays there, and comes back when nobody has looked for a while")
{
	for (const bool returns : { false, true })
	{
		INFO(returns);
		StratMapWorld w(3300.0f, 3300.0f);
		w.plan.raidShare = 0;
		w.plan.revisit = returns ? 30 : 0;
		w.unit("StratFortress", 'A', 400.0f, 400.0f);
		w.squads(10, 'A', 3200.0f, 3250.0f); // they have razed it all
		w.toDecision();
		AIStrategist strategist;
		w.turn(strategist);
		const AIStrategist::Order &host = strategist.order(Band::Host);
		CHECK(host.task == Task::Gather);
		CHECK((host.x == 3300) == returns);

		// new squads at home; at the old base nobody is left who sees what he builds
		std::vector<ObjectID> old;
		for (const auto &[id, m] : strategist.members())
		{
			old.push_back(id);
		}
		for (const ObjectID id : old)
		{
			w.logic->destroyObject(w.logic->findObjectByID(id));
		}
		w.squads(10, 'A', 500.0f, 500.0f);
		w.toDecision();
		w.turn(strategist);
		CHECK(host.task == Task::Gather);
		for (int i = 0; i < 6; ++i)
		{
			w.toDecision();
			w.turn(strategist);
		}
		CHECK((host.task == Task::Assault) == returns);
		CHECK((host.x == 3300) == returns);
	}
}

TEST_CASE("ai strategy: the enemy is taken to have the farms that are known, and on ground nobody has seen as many as we have")
{
	StratMapWorld w(3300.0f, 3300.0f);
	w.unit("StratFortress", 'A', 400.0f, 400.0f);
	for (int i = 0; i < 4; ++i)
	{
		w.unit("StratFarm", 'A', 700.0f + (float)i * 100.0f, 300.0f);
	}
	w.squads(3, 'A', 500.0f, 500.0f);
	w.toDecision();
	AIStrategist strategist;
	w.turn(strategist);
	CHECK(strategist.economy().foeFarms == 4);

	// all of his side is in sight, and there is one
	w.unit("StratFarm", 'B', 3000.0f, 3000.0f);
	w.show(3000.0f, 3000.0f, 4000.0f);
	w.toDecision();
	w.turn(strategist);
	CHECK(strategist.economy().foeFarms == 1);
}

TEST_CASE("ai strategy: nobody marches into a fight that is lost")
{
	StratFogWorld w;
	w.unit("StratFortress", 'A', 400.0f, 400.0f);
	w.squads(3, 'A', 700.0f, 700.0f);
	w.unit("StratFarm", 'B', 2000.0f, 2000.0f);
	w.squads(8, 'B', 1900.0f, 1950.0f);
	w.show(2000.0f, 2000.0f, 300.0f);
	w.toDecision();
	AIStrategist strategist;
	w.turn(strategist);
	CHECK(strategist.order(Band::Host).task == Task::Gather);
}

TEST_CASE("ai strategy: a save carries the bands, the orders and the memory, and refuses what no game can have written")
{
	StratFogWorld w;
	w.unit("StratFortress", 'A', 400.0f, 400.0f);
	w.squads(6, 'A', 700.0f, 700.0f);
	w.unit("StratFarm", 'B', 2000.0f, 2000.0f);
	w.squads(1, 'B', 1950.0f, 1950.0f);
	w.show(2000.0f, 2000.0f, 300.0f);
	w.toDecision();
	AIStrategist strategist;
	w.turn(strategist);
	XferSave save;
	strategist.xfer(save);
	AIStrategist loaded;
	XferLoad load(save.data());
	loaded.xfer(load);
	CHECK(w.hashOf(loaded) == w.hashOf(strategist));

	XferSave wrong;
	std::uint32_t one = 1;
	ObjectID squad = 1;
	std::int32_t band = 9;
	std::uint8_t rest[64] = {};
	wrong.xferUnsignedInt(&one);
	wrong.xferObjectID(&squad);
	wrong.xferInt(&band);
	wrong.xferUser(rest, sizeof(rest));
	AIStrategist refused;
	XferLoad bad(wrong.data());
	CHECK_THROWS_WITH(refused.xfer(bad), "commander: strategist band 9 is outside 0 .. 3");
}

TEST_CASE("ai strategy retail: full CommanderBrain in a game, saved and loaded in the middle")
{
	OPENBFME_REQUIRE_START(s);
	commandertest::Game g(*s, "FactionIsengard");
	g.frames(180);

	std::vector<std::uint8_t> saved;
	std::string error;
	REQUIRE_MESSAGE(g.logic().saveSnapshot(saved, &error), error);
	g.frames(180);
	const std::uint32_t expectedHash = g.logic().computeStateHash();

	g.load(saved);
	g.frames(180);
	CHECK(g.logic().computeStateHash() == expectedHash);
}
