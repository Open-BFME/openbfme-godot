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
#include "Common/SpecialPower.h"
#include "GameClient/ControlBarCommands.h"
#include "GameLogic/AI/AICommands.h"
#include "GameLogic/GameLogicDispatch.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Module/SlavedUpdate.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"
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
#include <map>
#include <set>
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
	"  KindOf = STRUCTURE SELECTABLE CASTLE_KEEP\n" // as the farm of the Men has it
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
	"ChildObject StratRichFarm StratFarm\n"
	"  BuildCost = 1200\n"
	"End\n"
	"Object StratHole\n" // what a fallen building of the Goblins leaves; the building that fell says how many hit points it has
	"  KindOf = STRUCTURE SELECTABLE REBUILD_HOLE NOT_AUTOACQUIRABLE\n"
	"  BuildCost = 100\n"
	"  Body = StructureBody ModuleTag_Body\n"
	"    MaxHealth = 9999999.9\n"
	"    InitialHealth = 9999999.9\n"
	"  End\n"
	"End\n"
	"Object StratBarracks\n" // shoots when it has been built up, as those of every faction do on their last level
	"  KindOf = STRUCTURE SELECTABLE\n"
	"  BuildCost = 400\n"
	"  WeaponSet\n"
	"    Conditions = None\n"
	"  End\n"
	"  WeaponSet\n"
	"    Conditions = PLAYER_UPGRADE\n"
	"    Weapon = PRIMARY BowWeapon\n"
	"  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"    AutoAcquireEnemiesWhenIdle = Yes\n"
	"  End\n"
	"  Behavior = WeaponSetUpgrade ModuleTag_Arrows\n"
	"    TriggeredBy = Upgrade_Barracks2\n"
	"  End\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 3000\n"
	"    InitialHealth = 3000\n"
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
	"ChildObject StratThin StratInfantry\n" // falls in a moment: who comes later comes too late
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 60\n"
	"    InitialHealth = 60\n"
	"  End\n"
	"End\n"
	"ChildObject StratRam StratInfantry\n"
	"  KindOf = SIEGEENGINE SELECTABLE CAN_ATTACK SCORE\n"
	"  BuildCost = 400\n"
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
	std::map<ObjectID, std::set<ObjectID>> attacked; ///< who was ordered to attack it
	const AIActuator::Sink sink = [this](const GameMessage &m) {
		sent.push_back(m);
		if (m.getType() == MSG_DO_ATTACK_OBJECT)
		{
			const auto &who = playerOf('A')->selection();
			attacked[m.getArgument(0)->objectID].insert(who.begin(), who.end());
		}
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

// with a building that goes with a flag, and squads that have the button to take it
const char kStratFlagIni[] =
	"SpecialPower StratCapture\n"
	"  Enum = SPECIAL_INFANTRY_CAPTURE_BUILDING\n"
	"End\n"
	"CommandButton Command_StratCapture\n"
	"  Command = SPECIAL_POWER\n"
	"  SpecialPower = StratCapture\n"
	"End\n"
	"CommandSet StratTakerSet\n"
	"  1 = Command_StratCapture\n"
	"End\n"
	"ChildObject StratTaker StratInfantry\n"
	"  CommandSet = StratTakerSet\n"
	"  Behavior = SpecialPowerModule ModuleTag_Capture\n"
	"    SpecialPowerTemplate = StratCapture\n"
	"  End\n"
	"End\n"
	"Object StratFlag\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE CAPTURABLE CAPTUREFLAG UNATTACKABLE\n"
	"  Body = HighlanderBody ModuleTag_Body\n"
	"    MaxHealth = 1\n"
	"  End\n"
	"End\n"
	"Object StratOutpost\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE LINKED_TO_FLAG NOT_AUTOACQUIRABLE\n"
	"  BuildCost = 500\n"
	"  Behavior = AutoDepositUpdate ModuleTag_Pays\n"
	"    DepositTiming = 6000\n"
	"    DepositAmount = 36\n" // 360 a minute
	"  End\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 1000\n"
	"    InitialHealth = 1000\n"
	"  End\n"
	"End\n";

struct StratFlagWorld : StratMapWorld
{
	CommandStore commands;
	SpecialPowerStore powers;
	CommandStore *const savedCommands = TheCommandStore;
	SpecialPowerStore *const savedPowers = TheSpecialPowerStore;
	StratFlagWorld() : StratMapWorld(3300.0f, 3300.0f)
	{
		TheCommandStore = &commands;
		TheSpecialPowerStore = &powers;
		commands.setThingFactory(&w.things);
		w.fx.env.blocks.registerBlock("CommandButton", [](INI *ini) { CommandStore::parseCommandButtonDefinitionGlobal(ini); });
		w.fx.env.blocks.registerBlock("CommandSet", [](INI *ini) { CommandStore::parseCommandSetDefinitionGlobal(ini); });
		w.fx.env.blocks.registerBlock("SpecialPower", [](INI *ini) { SpecialPowerStore::parseSpecialPowerDefinitionGlobal(ini); });
		SpecialPowerModules::registerAll(w.modules);
		const std::string err = w.load(kStratFlagIni, INI_LOAD_OVERWRITE, "flags.ini");
		REQUIRE_MESSAGE(err.empty(), err);
	}
	~StratFlagWorld()
	{
		logic->reset();
		TheCommandStore = savedCommands;
		TheSpecialPowerStore = savedPowers;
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
	CHECK(!field.targets[0].fortress);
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

TEST_CASE("ai battlefield: a hole falls to its real hit points, and is no target while the building grows out of it")
{
	StratFogWorld w;
	w.unit("StratFortress", 'A', 400.0f, 400.0f);
	Object *hole = w.unit("StratHole", 'B', 1500.0f, 1500.0f);
	hole->getBodyModule()->setMaxHealth(500.0f, 0);
	w.show(1500.0f, 1500.0f, 300.0f);
	w.frames(6);
	w.known.update(*w.logic, *w.playerOf('A'));
	const AIBattlefield field(*w.logic, *w.playerOf('A'), w.known);
	REQUIRE(field.targets.size() == 1);
	CHECK(field.targets[0].hole);
	CHECK(field.targets[0].squad.hp == 500);

	hole->setStatus((unsigned)ObjectTemplateInfoBuilder::objectStatusIndex("UNATTACKABLE"), true);
	CHECK(AIBattlefield(*w.logic, *w.playerOf('A'), w.known).targets.empty());
}

TEST_CASE("ai battlefield: a barracks that was seen with arrows on its towers has them in the fog too, and what is built up there is not known")
{
	StratFogWorld w;
	Object *barracks = w.unit("StratBarracks", 'B', 1500.0f, 1500.0f);
	auto armed = [&w] {
		w.frames(3);
		w.known.update(*w.logic, *w.playerOf('A'));
		const AIBattlefield field(*w.logic, *w.playerOf('A'), w.known);
		REQUIRE(field.targets.size() == 1);
		return field.targets[0].armed;
	};
	auto hide = [&w] { w.shroud.revealCircle(1500.0f, 1500.0f, 300.0f, 1u << w.playerOf('A')->getPlayerIndex(), false); };
	w.show(1500.0f, 1500.0f, 300.0f);
	CHECK(!armed());
	hide();
	CHECK(!armed());
	barracks->giveUpgrade("Upgrade_Barracks2");
	CHECK(!armed());
	w.show(1500.0f, 1500.0f, 300.0f);
	CHECK(armed());
	hide();
	CHECK(armed());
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

TEST_CASE("ai strategy: squads that would lose one after the other gather in front of the enemy, and strike together")
{
	for (const int together : { 0, 1 })
	{
		INFO(together);
		StratFogWorld w;
		w.unit("StratFortress", 'A', 1300.0f, 800.0f);
		w.unit("StratFarm", 'A', 3000.0f, 400.0f);
		std::vector<Object *> ours;
		for (const float x : { 2200.0f, 1800.0f, 1400.0f, 1000.0f, 600.0f, 200.0f })
		{
			ours.push_back(w.unit("StratThin", 'A', x, 400.0f));
		}
		w.plan.raidShare = 0;
		w.plan.together = together;
		w.plan.guardLeft = 700;
		for (const float y : { 350.0f, 400.0f, 450.0f })
		{
			w.unit("StratThin", 'B', 3050.0f, y);
		}
		w.show(3000.0f, 400.0f, 600.0f);
		w.toDecision();
		AIStrategist strategist;
		w.turn(strategist);
		auto count = [&](Task task) {
			int n = 0;
			for (const auto &[id, m] : strategist.members())
			{
				n += m.band == Band::Errand && m.errand.task == task ? 1 : 0;
			}
			return n;
		};
		CHECK(count(Task::Defend) == (together == 1 ? 0 : 6));
		CHECK(count(Task::Meet) == (together == 1 ? 6 : 0));
		if (together == 0)
		{
			continue;
		}
		const AIStrategist::Order meeting = strategist.members().at(ours.front()->getID()).errand;
		for (size_t i = 0; i < ours.size(); ++i)
		{
			const Coord3D there{ (float)meeting.x, (float)meeting.y - 60.0f + 40.0f * (float)i, 0.0f };
			ours[i]->setPosition(&there);
		}
		w.toDecision();
		w.turn(strategist);
		CHECK(count(Task::Meet) == 0);
		CHECK(count(Task::Defend) == 6);
	}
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

TEST_CASE("ai strategy: a raid goes on while the farm is worth more than what the squads lose until it has fallen")
{
	for (const int sum : { 0, 1 })
	{
		for (const bool many : { false, true })
		{
			INFO(sum << many);
			StratFogWorld w;
			w.unit("StratFortress", 'A', 400.0f, 400.0f);
			w.unit("StratFarm", 'A', 600.0f, 300.0f);
			w.squads(4, 'A', 500.0f, 500.0f);
			w.unit("StratFortress", 'B', 3500.0f, 3500.0f);
			const Object *farm = w.unit("StratFarm", 'B', 2000.0f, 2600.0f);
			// too much for one squad by their price; but the first two fall in a moment
			auto guards = [&] {
				w.unit("StratThin", 'B', 2150.0f, 2600.0f);
				w.unit("StratThin", 'B', 2150.0f, 2650.0f);
				w.squads(many ? 6 : 0, 'B', 2150.0f, 2700.0f);
			};
			w.show(2000.0f, 2600.0f, 600.0f);
			w.plan.raidSum = sum;
			AIStrategist strategist;
			auto raider = [&] {
				return std::find_if(strategist.members().begin(), strategist.members().end(),
					[&](const auto &m) { return m.second.band == Band::Errand && m.second.errand.task == Task::Raid && m.second.errand.target == farm->getID(); });
			};
			w.toDecision();
			w.turn(strategist);
			REQUIRE(raider() != strategist.members().end());
			const Coord3D there{ 1950.0f, 2600.0f, 0.0f };
			w.logic->findObjectByID(raider()->first)->setPosition(&there);
			guards();
			w.toDecision();
			w.turn(strategist);
			CHECK((raider() != strategist.members().end()) == (sum == 1 && !many));

			AIStrategist another; // they were there before anybody set out
			w.turn(another);
			CHECK(std::any_of(another.members().begin(), another.members().end(), [&](const auto &m) { return m.second.errand.target == farm->getID(); }) == (sum == 1 && !many));
		}
	}
}

TEST_CASE("ai strategy: two squads go for the same farm when the plan has it so")
{
	for (const int party : { 1, 2 })
	{
		StratFogWorld w;
		w.unit("StratFortress", 'A', 400.0f, 400.0f);
		w.unit("StratFarm", 'A', 600.0f, 300.0f);
		w.squads(4, 'A', 500.0f, 500.0f);
		w.unit("StratFortress", 'B', 3500.0f, 3500.0f);
		const Object *farm = w.unit("StratFarm", 'B', 2000.0f, 2600.0f);
		w.show(2000.0f, 2600.0f, 300.0f);
		w.plan.raidShare = 1000;
		w.plan.raiders = 3;
		w.plan.raidParty = party;
		w.toDecision();
		AIStrategist strategist;
		w.turn(strategist);
		int there = 0, all = 0;
		for (const auto &[id, m] : strategist.members())
		{
			all += m.band == Band::Errand && m.errand.task == Task::Raid ? 1 : 0;
			there += m.errand.target == farm->getID() ? 1 : 0;
		}
		CHECK(there == party);
		CHECK(all == 3);
	}
}

TEST_CASE("ai strategy: a farm that a power makes pay more is the one to burn")
{
	StratFogWorld w;
	w.unit("StratFortress", 'A', 400.0f, 400.0f);
	w.unit("StratFarm", 'A', 600.0f, 300.0f);
	w.squads(4, 'A', 500.0f, 500.0f);
	w.unit("StratFortress", 'B', 3500.0f, 3500.0f);
	const Object *near = w.unit("StratFarm", 'B', 2000.0f, 2000.0f);
	const Object *far = w.unit("StratFarm", 'B', 2400.0f, 2400.0f);
	w.logic->economy().setAttributeModifierProvider([far](const Object &o, int type, float &out) {
		out = &o == far && type == Economy::ATTRIBUTE_MODIFIER_PRODUCTION ? 3.0f : 1.0f;
		return true;
	});
	for (const Object *seen : { near, far })
	{
		w.show(seen->getPosition()->x, seen->getPosition()->y, 200.0f);
	}
	w.toDecision();
	AIStrategist strategist;
	w.turn(strategist);
	const auto raider = std::find_if(strategist.members().begin(), strategist.members().end(), [](const auto &m) { return m.second.band == Band::Errand && m.second.errand.task == Task::Raid; });
	REQUIRE(raider != strategist.members().end());
	CHECK(raider->second.errand.target == far->getID());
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

TEST_CASE("ai strategy: who cannot hold the base waits at the fortress for more, and does not run into them one by one")
{
	for (const bool patient : { false, true })
	{
		INFO(patient);
		StratFogWorld w;
		w.plan.patience = patient ? 1500 : 0;
		w.unit("StratFortress", 'A', 400.0f, 400.0f);
		w.squads(2, 'A', 100.0f, 400.0f);
		w.squads(12, 'B', 900.0f, 700.0f);
		w.show(900.0f, 700.0f, 400.0f);
		w.toDecision();
		AIStrategist strategist;
		w.turn(strategist);
		const AIStrategist::Order &host = strategist.order(Band::Host);
		CHECK(host.task == (patient ? Task::Gather : Task::Defend));
		CHECK((host.x == 400) == patient);
	}
}

TEST_CASE("ai strategy: a host on its way is not turned round by a guess alone")
{
	for (const bool firm : { false, true })
	{
		INFO(firm);
		StratMapWorld w(3300.0f, 3300.0f);
		w.plan.raidShare = 0;
		w.plan.nerve = firm ? 400 : 1000;
		w.unit("StratFortress", 'A', 400.0f, 400.0f);
		w.squads(10, 'A', 500.0f, 500.0f);
		w.toDecision();
		AIStrategist strategist;
		w.turn(strategist);
		const AIStrategist::Order &host = strategist.order(Band::Host);
		REQUIRE(host.task == Task::Assault);
		CHECK(host.x == 3300);

		w.playerOf('A')->getScoreKeeper().setEnabled(true);
		w.playerOf('A')->getScoreKeeper().addMoneyEarned(9000); // and he as much, one has to think
		for (int i = 0; i < 5; ++i)
		{
			w.toDecision();
			w.turn(strategist);
		}
		CHECK(host.task == (firm ? Task::Assault : Task::Gather));
	}
}

TEST_CASE("ai strategy: when nearly all are at home, they are the army, and not the squad that is left out there")
{
	for (const bool swaps : { false, true })
	{
		INFO(swaps);
		StratFogWorld w;
		w.plan.raidShare = 0;
		w.plan.swap = swaps ? 1 : 0;
		w.unit("StratFortress", 'A', 400.0f, 400.0f);
		w.squads(1, 'A', 2500.0f, 2500.0f);
		w.squads(8, 'B', 3700.0f, 300.0f); // as long as his army is known, nobody runs about looking for him
		w.show(3700.0f, 300.0f, 300.0f);
		w.toDecision();
		AIStrategist strategist;
		w.turn(strategist);
		const ObjectID left = strategist.members().begin()->first;
		CHECK(strategist.members().at(left).band == Band::Host);
		w.squads(5, 'A', 500.0f, 500.0f);
		w.toDecision();
		w.turn(strategist);
		for (const auto &[id, m] : strategist.members())
		{
			CHECK(m.band == (id == left || swaps ? Band::Host : Band::Reserve)); // it is called to them, or they wait for it
		}
	}
}

TEST_CASE("ai strategy: less than the greater part of the army does not set out alone")
{
	for (const bool waits : { false, true })
	{
		INFO(waits);
		StratFogWorld w;
		w.plan.raidShare = 0;
		w.plan.mass = waits ? 600 : 0;
		w.unit("StratFortress", 'A', 400.0f, 400.0f);
		w.squads(6, 'A', 2000.0f, 2000.0f);
		w.plan.doubt = 0;
		w.squads(6, 'B', 3700.0f, 300.0f); // enough of them that nobody runs about looking for him
		w.show(3700.0f, 300.0f, 300.0f);
		w.toDecision();
		AIStrategist strategist;
		w.turn(strategist);
		w.unit("StratFortress", 'B', 500.0f, 3500.0f); // nobody guards it
		w.show(500.0f, 3500.0f, 300.0f);
		w.squads(7, 'A', 500.0f, 500.0f);
		w.toDecision();
		w.turn(strategist);
		CHECK(strategist.order(Band::Host).task == (waits ? Task::Gather : Task::Assault));
	}
}

TEST_CASE("ai strategy: an engine does not wait for a whole column while the army at the enemy's base has none")
{
	for (const int column : { 0, 600 })
	{
		INFO(column);
		StratFogWorld w;
		w.plan.raidShare = 0;
		w.plan.columnWorth = 100000;
		w.plan.engineColumn = column;
		w.unit("StratFortress", 'A', 400.0f, 400.0f);
		w.squads(8, 'A', 2900.0f, 2900.0f);
		w.unit("StratBarracks", 'B', 3200.0f, 3200.0f);
		w.show(3300.0f, 3300.0f, 500.0f);
		w.toDecision();
		AIStrategist strategist;
		w.turn(strategist);
		REQUIRE(strategist.order(Band::Host).task == Task::Assault);
		const ObjectID guard = w.unit("StratInfantry", 'A', 500.0f, 500.0f)->getID();
		w.toDecision();
		w.turn(strategist);
		CHECK(strategist.members().at(guard).band == Band::Reserve);
		w.unit("StratRam", 'A', 600.0f, 400.0f);
		w.toDecision();
		w.turn(strategist);
		const Band then = column > 0 ? Band::Column : Band::Reserve;
		CHECK(strategist.members().at(guard).band == then);
	}
}

TEST_CASE("ai strategy: a raider stamps out the hole before the building grows out of it")
{
	StratFogWorld w;
	w.unit("StratFortress", 'A', 400.0f, 400.0f);
	w.unit("StratFarm", 'A', 600.0f, 300.0f);
	w.squads(4, 'A', 500.0f, 500.0f);
	w.unit("StratFortress", 'B', 3500.0f, 3500.0f);
	w.squads(6, 'B', 3400.0f, 3400.0f);
	w.show(3500.0f, 3500.0f, 300.0f);
	Object *hole = w.unit("StratHole", 'B', 2000.0f, 2600.0f);
	hole->getBodyModule()->setMaxHealth(300.0f, 0);
	w.show(2000.0f, 2600.0f, 300.0f);
	w.toDecision();
	AIStrategist strategist;
	w.turn(strategist);
	CHECK(std::count_if(strategist.members().begin(), strategist.members().end(), [&](const auto &m) {
		return m.second.band == Band::Errand && m.second.errand.task == Task::Raid && m.second.errand.target == hole->getID();
	}) == 1);
}

TEST_CASE("ai strategy: a squad on its way to a flag that pays does not run from a few")
{
	for (const int dares : { 800, 2500 })
	{
		INFO(dares);
		StratFlagWorld w;
		w.plan.flagDares = dares;
		w.unit("StratFortress", 'A', 400.0f, 400.0f);
		w.unit("StratTaker", 'A', 700.0f, 400.0f);
		Object *flag = w.unit("StratFlag", 'B', 1800.0f, 400.0f);
		w.unit("StratOutpost", 'B', 1850.0f, 450.0f);
		w.squads(5, 'B', 3700.0f, 3700.0f);
		w.show(3700.0f, 3700.0f, 300.0f);
		w.show(1800.0f, 400.0f, 300.0f);
		w.toDecision();
		AIStrategist strategist;
		w.turn(strategist);
		auto goes = [&] {
			return std::count_if(strategist.members().begin(), strategist.members().end(), [&](const auto &m) {
				return m.second.band == Band::Errand && m.second.errand.task == Task::Capture && m.second.errand.target == flag->getID();
			});
		};
		REQUIRE(goes() == 1);
		w.squads(1, 'B', 850.0f, 550.0f); // it alone is worth as much
		w.frames(6);
		w.turn(strategist);
		CHECK(goes() == (dares == 800 ? 0 : 1));
	}
}

TEST_CASE("ai strategy: as many squads go for a flag that pays as win the fight there, and one of them raises it when the others are enough")
{
	for (const int most : { 1, 5 })
	{
		INFO(most);
		StratFlagWorld w;
		w.plan.flagParty = most;
		w.plan.raidShare = 0;
		w.unit("StratFortress", 'A', 400.0f, 400.0f);
		for (int i = 0; i < 5; ++i)
		{
			w.unit("StratTaker", 'A', 500.0f, 300.0f + 50.0f * (float)i);
		}
		Object *flag = w.unit("StratFlag", 'B', 1800.0f, 400.0f);
		w.unit("StratOutpost", 'B', 1850.0f, 450.0f);
		Object *guard = w.unit("StratInfantry", 'B', 1800.0f, 520.0f);
		w.squads(6, 'B', 3000.0f, 3000.0f); // the army stays at home for them
		w.show(3000.0f, 3000.0f, 500.0f);
		w.show(1800.0f, 400.0f, 500.0f);
		w.toDecision();
		AIStrategist strategist;
		AITactician tactician;
		w.turn(strategist, &tactician);
		std::vector<ObjectID> party;
		for (const auto &[id, m] : strategist.members())
		{
			if (m.band == Band::Errand && m.errand.task == Task::Capture && m.errand.target == flag->getID())
			{
				party.push_back(id);
			}
		}
		REQUIRE(party.size() == (most == 1 ? 0u : 2u)); // the first who win it
		if (most == 1)
		{
			continue;
		}
		auto takers = [&] {
			return std::count_if(party.begin(), party.end(), [&](ObjectID id) { return tactician.memos().at(id).actionKind == 6 && tactician.memos().at(id).target == flag->getID(); });
		};
		for (size_t i = 0; i < party.size(); ++i)
		{
			const Coord3D there{ 1700.0f, 380.0f + 40.0f * (float)i, 0.0f };
			w.logic->findObjectByID(party[i])->setPosition(&there);
		}
		w.attacked.clear();
		w.frames(6);
		w.turn(strategist, &tactician);
		CHECK(w.attacked[guard->getID()].size() == 2);
		CHECK(takers() == 0);
		w.logic->destroyObject(guard);
		w.frames(6);
		w.turn(strategist, &tactician);
		w.frames(6);
		w.turn(strategist, &tactician);
		CHECK(takers() == 1);
	}
}

TEST_CASE("ai strategy: the army at the flag it went for takes it, though an enemy is at a farm at home")
{
	for (const int grab : { 0, 1 })
	{
		INFO(grab);
		StratFlagWorld w;
		w.plan.grab = grab;
		w.plan.homeWorth = 0; // nobody turns back
		w.unit("StratFortress", 'A', 400.0f, 400.0f);
		w.unit("StratFarm", 'A', 400.0f, 1600.0f);
		for (const float y : { 300.0f, 350.0f, 400.0f })
		{
			w.unit("StratTaker", 'A', 500.0f, y);
		}
		w.plan.raidShare = 0;
		w.plan.guardMost = 0;
		Object *flag = w.unit("StratFlag", 'B', 2500.0f, 400.0f);
		w.unit("StratOutpost", 'B', 2550.0f, 450.0f);
		w.show(2500.0f, 400.0f, 300.0f);
		AIStrategist strategist;
		AITactician tactician;
		auto takers = [&] {
			return std::count_if(strategist.members().begin(), strategist.members().end(), [&](const auto &m) {
				return m.second.band == Band::Errand && m.second.errand.task == Task::Capture && m.second.errand.target == flag->getID();
			});
		};
		w.unit("StratInfantry", 'B', 450.0f, 1650.0f);
		w.toDecision();
		w.turn(strategist, &tactician);
		CHECK(takers() == 0);
		for (const auto &u : AIBattlefield(*w.logic, *w.playerOf('A'), w.known).own)
		{
			const Coord3D there{ 2300.0f, 300.0f + 40.0f * (float)(u.squad.id % 5), 0.0f };
			w.logic->findObjectByID(u.squad.id)->setPosition(&there);
		}
		for (int i = 0; i < 3; ++i)
		{
			w.toDecision();
			w.turn(strategist, &tactician);
		}
		CHECK(takers() == grab);
	}
}

TEST_CASE("ai strategy: when the army finds nothing to win, one squad looks at the enemy's base, and nobody does without the doubt")
{
	for (const int doubt : { 0, 60 })
	{
		INFO(doubt);
		StratMapWorld w(3300.0f, 3300.0f);
		w.plan.doubt = doubt;
		w.plan.raidShare = 0;
		w.unit("StratFortress", 'A', 400.0f, 400.0f);
		w.squads(3, 'A', 500.0f, 500.0f);
		w.playerOf('A')->getScoreKeeper().setEnabled(true);
		w.playerOf('A')->getScoreKeeper().addMoneyEarned(9000); // he has as much, and nobody has seen it
		AIStrategist strategist;
		auto lookers = [&] {
			return std::count_if(strategist.members().begin(), strategist.members().end(), [](const auto &m) {
				return m.second.band == Band::Errand && m.second.errand.task == Task::Scout && m.second.errand.x == 3300 && m.second.errand.y == 3300;
			});
		};
		w.toDecision();
		w.turn(strategist);
		REQUIRE(strategist.order(Band::Host).task == Task::Gather);
		CHECK(lookers() == 0); // the match has just begun
		w.frames(300);
		w.toDecision();
		w.turn(strategist);
		const int sent = doubt > 0 ? 1 : 0;
		CHECK(lookers() == sent);
	}
}

TEST_CASE("ai battlefield: a part of a building with a body of its own is no squad")
{
	StratFogWorld w;
	SlavedUpdate::registerClass(w.w.modules);
	const std::string err = w.w.load("ChildObject StratEngine StratInfantry\n"
									 "  Behavior = SlavedUpdate ModuleTag_Slave\n"
									 "    DieOnMastersDeath = Yes\n"
									 "    LeashRange = 0\n"
									 "    GuardMaxRange = 0\n"
									 "  End\n"
									 "End\n",
		INI_LOAD_OVERWRITE, "engine.ini");
	REQUIRE_MESSAGE(err.empty(), err);
	const Object *mine = w.unit("StratEngine", 'A', 400.0f, 400.0f), *his = w.unit("StratEngine", 'B', 1500.0f, 1500.0f);
	w.show(1500.0f, 1500.0f, 300.0f);
	w.frames(6);
	w.known.update(*w.logic, *w.playerOf('A'));
	const AIBattlefield field(*w.logic, *w.playerOf('A'), w.known);
	CHECK(field.own.empty());
	CHECK(field.foes.empty());
	REQUIRE(field.houses.size() == 1);
	CHECK(field.houses[0].id == mine->getID());
	REQUIRE(field.targets.size() == 1);
	CHECK(field.targets[0].id == his->getID());
}

TEST_CASE("ai tactician: with enough against the enemies who are there, the others go on razing")
{
	for (const int share : { 2000, 100000 })
	{
		INFO(share);
		StratFogWorld w;
		w.plan.fightShare = share;
		w.plan.raidShare = 0;
		w.unit("StratFortress", 'A', 400.0f, 400.0f);
		w.squads(3, 'A', 2000.0f, 1850.0f); // as many as find room at a building
		Object *farm = w.unit("StratFarm", 'B', 2050.0f, 2000.0f);
		w.show(2050.0f, 2000.0f, 500.0f);
		w.toDecision();
		AIStrategist strategist;
		AITactician tactician;
		w.turn(strategist, &tactician);
		REQUIRE(strategist.order(Band::Host).task == Task::Assault);
		REQUIRE(strategist.order(Band::Host).target == farm->getID());
		CHECK(w.attacked[farm->getID()].size() == 3);
		w.squads(1, 'B', 2050.0f, 2150.0f);
		w.frames(3);
		w.attacked.clear();
		w.turn(strategist, &tactician);
		std::set<ObjectID> fight;
		for (const auto &[target, who] : w.attacked)
		{
			fight.insert(who.begin(), who.end());
		}
		CHECK(w.attacked.count(farm->getID()) == 0);			  // who razes has his order
		CHECK(fight.size() == (share == 2000 ? 2 : 3)); // twice its worth
	}
}

TEST_CASE("ai tactician: a squad stays with the building it razes, and nobody takes its place there")
{
	for (const int hold : { 1400, 6000 })
	{
		INFO(hold);
		StratFogWorld w;
		w.plan.razeHold = hold;
		w.plan.raidShare = 0;
		w.unit("StratFortress", 'A', 400.0f, 400.0f);
		Object *late = w.unit("StratInfantry", 'A', 1900.0f, 700.0f); // the first to be asked
		w.squads(3, 'A', 2000.0f, 1850.0f);
		Object *farm = w.unit("StratFarm", 'B', 2050.0f, 2000.0f);
		w.show(2050.0f, 2000.0f, 900.0f);
		w.toDecision();
		AIStrategist strategist;
		AITactician tactician;
		w.turn(strategist, &tactician);
		REQUIRE(strategist.order(Band::Host).target == farm->getID());
		REQUIRE(w.attacked[farm->getID()].size() == 3);
		REQUIRE(w.attacked[farm->getID()].count(late->getID()) == 0);
		const Coord3D there{ 2000.0f, 1900.0f, 0.0f };
		late->setPosition(&there);
		Object *second = w.unit("StratFarm", 'B', 2050.0f, 2300.0f);
		w.frames(3);
		w.attacked.clear();
		w.turn(strategist, &tactician);
		CHECK(w.attacked[farm->getID()].count(late->getID()) == (hold == 1400 ? 1u : 0u));
		CHECK(w.attacked[second->getID()].size() == 1); // the one without a place
		CHECK(w.attacked[second->getID()].count(late->getID()) == (hold == 1400 ? 0u : 1u));
		Object *better = w.unit("StratRichFarm", 'B', 2050.0f, 1700.0f);
		w.frames(3);
		w.attacked.clear();
		w.turn(strategist, &tactician);
		CHECK(w.attacked[better->getID()].empty() == (hold == 6000));
	}
}

TEST_CASE("ai tactician: as many squads with swords as find room go for one building")
{
	for (const int crew : { 2, 3 })
	{
		INFO(crew);
		StratFogWorld w;
		w.plan.razeCrew = crew;
		w.plan.raidShare = 0;
		w.unit("StratFortress", 'A', 400.0f, 400.0f);
		w.squads(5, 'A', 2000.0f, 1850.0f);
		Object *farm = w.unit("StratFarm", 'B', 2050.0f, 2000.0f);
		w.show(2050.0f, 2000.0f, 500.0f);
		w.toDecision();
		AIStrategist strategist;
		AITactician tactician;
		w.turn(strategist, &tactician);
		CHECK((int)w.attacked[farm->getID()].size() == crew);
	}
}

TEST_CASE("ai tactician: those who have no building to raze are called to the fight first")
{
	for (const int hold : { 0, 300 })
	{
		INFO(hold);
		StratFogWorld w;
		w.plan.fightHold = hold;
		w.plan.raidShare = 0;
		w.unit("StratFortress", 'A', 400.0f, 400.0f);
		w.squads(5, 'A', 2000.0f, 1850.0f);
		Object *farm = w.unit("StratFarm", 'B', 2050.0f, 2000.0f);
		w.show(2050.0f, 2000.0f, 500.0f);
		w.toDecision();
		AIStrategist strategist;
		AITactician tactician;
		w.turn(strategist, &tactician);
		const std::set<ObjectID> razers(w.attacked[farm->getID()].begin(), w.attacked[farm->getID()].end());
		REQUIRE(razers.size() == 3);
		const Coord3D *at = w.logic->findObjectByID(*razers.begin())->getPosition();
		w.squads(1, 'B', at->x, at->y + 60.0f);
		w.frames(3);
		w.attacked.clear();
		w.turn(strategist, &tactician);
		int called = 0;
		for (const auto &[target, who] : w.attacked)
		{
			called += (int)std::count_if(who.begin(), who.end(), [&](ObjectID id) { return target != farm->getID() && razers.count(id) > 0; });
		}
		CHECK((called == 0) == (hold == 300));
	}
}

TEST_CASE("ai strategy: with many times his soldiers the army pays more for the buildings that keep him in the game")
{
	for (const int finish : { 0, 2000 })
	{
		for (const int guns : { 3, 6 })
		{
			INFO(finish << " " << guns);
			StratFogWorld w;
			w.plan.finish = finish;
			w.plan.raidShare = 0;
			w.unit("StratFortress", 'A', 400.0f, 400.0f);
			w.squads(8, 'A', 500.0f, 500.0f);
			w.unit("StratFortress", 'B', 3000.0f, 3000.0f);
			for (int i = 0; i < guns; ++i)
			{
				Object *b = w.unit("StratBarracks", 'B', 2800.0f + 60.0f * (float)i, 2850.0f);
				b->giveUpgrade("Upgrade_Barracks2");
			}
			w.show(3000.0f, 3000.0f, 500.0f);
			w.toDecision();
			AIStrategist strategist;
			w.turn(strategist);
			CHECK((strategist.order(Band::Host).task == Task::Assault) == (finish == 2000 && guns == 3));
		}
	}
}

TEST_CASE("ai strategy: engines are bought until the army razes his base fast enough, or until there are two")
{
	for (const int fast : { 0, 60, 200 })
	{
		INFO(fast);
		StratFogWorld w;
		w.plan.razeFast = fast;
		w.unit("StratFortress", 'A', 400.0f, 400.0f);
		w.squads(2, 'A', 500.0f, 500.0f);
		w.unit("StratRam", 'A', 700.0f, 500.0f);
		w.unit("StratRam", 'A', 700.0f, 560.0f);
		w.unit("StratBarracks", 'B', 3000.0f, 3000.0f); // takes them more than a minute
		w.show(3000.0f, 3000.0f, 300.0f);
		w.toDecision();
		AIStrategist strategist;
		w.turn(strategist);
		CHECK((strategist.economy().structureShareBoost == -200) == (fast != 60));
	}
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

TEST_CASE("ai strategy: where the army has lost a fight it does not go again at once, unless with many more")
{
	enum { AtOnce, Later, WithMore };
	for (const int when : { AtOnce, Later, WithMore })
	{
		INFO(when);
		StratFogWorld w;
		w.unit("StratFortress", 'A', 400.0f, 400.0f);
		w.squads(6, 'A', 2000.0f, 1700.0f);
		w.unit("StratFarm", 'B', 2000.0f, 2000.0f);
		w.show(2000.0f, 2000.0f, 600.0f);
		w.plan.raidShare = 0;
		w.plan.regret = when == AtOnce ? 0 : 60;
		w.toDecision();
		AIStrategist strategist;
		w.turn(strategist);
		REQUIRE(strategist.order(Band::Host).task == Task::Assault);
		w.squads(12, 'B', 2000.0f, 1900.0f);
		w.toDecision();
		w.turn(strategist);
		w.toDecision();
		w.turn(strategist);
		REQUIRE(strategist.order(Band::Host).task == Task::Retire);

		// they are home, and nobody is left at the farm
		int moved = 0;
		for (Object *o = w.logic->getFirstObject(); o; o = o->getNextObject())
		{
			if (o->getTemplate()->getName() == "StratInfantry" && o->getControllingPlayer() == w.playerOf('A'))
			{
				const Coord3D home{ 600.0f + 30.0f * (float)moved++, 600.0f, 0.0f };
				o->setPosition(&home);
			}
			else if (o->getTemplate()->getName() == "StratInfantry")
			{
				o->kill(DAMAGE_UNRESISTABLE, 0);
			}
		}
		if (when == WithMore)
		{
			w.squads(2, 'A', 600.0f, 650.0f);
		}
		w.toDecision();
		w.turn(strategist);
		w.toDecision();
		w.turn(strategist);
		CHECK((strategist.order(Band::Host).task == Task::Assault) == (when != Later));
		w.frames(300);
		w.toDecision();
		w.turn(strategist);
		CHECK(strategist.order(Band::Host).task == Task::Assault);
	}
}

TEST_CASE("ai strategy: a defence that costs the enemy enough goes on, and one that was given up needs a clear win")
{
	for (const int steady : { 0, 1 })
	{
		INFO(steady);
		StratFogWorld w;
		w.unit("StratFortress", 'A', 400.0f, 400.0f);
		w.unit("StratFarm", 'A', 2700.0f, 400.0f);
		w.squads(10, 'A', 2500.0f, 400.0f);
		w.plan.raidShare = 0;
		w.plan.steady = steady;
		w.squads(4, 'B', 2750.0f, 450.0f);
		w.show(2700.0f, 400.0f, 600.0f);
		w.toDecision();
		AIStrategist strategist;
		w.turn(strategist);
		CHECK(strategist.order(Band::Host).task == Task::Defend);
		w.squads(7, 'B', 2750.0f, 550.0f);
		w.toDecision();
		w.turn(strategist);
		CHECK((strategist.order(Band::Host).task == Task::Defend) == (steady == 1));
	}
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
