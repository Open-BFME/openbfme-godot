// OpenBFME unit tests. GPL-3.0.
//
// The script engine's edition rows (GameLogic/ScriptEngine/ScriptEngineEditionRules.h): every rule is run in a BFME2 1.06 game, in a RotWK 2.01 game and, where a
// BFME1 world exists, on BFME1 data (which keeps RotWK's rules, S-5017). Synthetic data only. The expected values are the retail branches cited in that header,
// never this engine's own output.
//
// Audited in both game.dat files, the same behaviour, so no row and no test here (RotWK / BFME2):
//   * ScriptEngine::addObjectToCache (RW 0x60A1D5 / BFME2 0x60A5FF): RotWK's third argument ("Overriding named object", RW 0x60A308 .. 0x60A362) is 0 in
//     all 14 callers the two games share. Only the mount replacement (RW 0x8B158E) and the summon replacement (RW 0x8B240D) pass 1, outside the scripts (S-861).
//   * Team::notifyTeamOfObjectDeath (RW 0x7A2589 / BFME2 0x79F835): differs by the same SUPPORT-only hand-over; this engine has no port of it in either edition.
//   * AttackPriority's combat chain: RW 0x6A94C1 has 17 entries, BFME2 0x6A8A9C has 16; the AI threat categories: 18 (RW 0x7EE1D3), 17 (BFME2 0x7ED131).
//     The scripts read neither count.
//   * CommandButtonHuntUpdate::setCommandButton (RW 0x898F57 walks 33 slots, BFME2 0x8957C9 32): only TEAM_HUNT_WITH_COMMAND_BUTTON calls it, after its own walk
//     (tested below) found the button, so the module's bound never decides anything.
//   * VictoryConditions::update (RW 0x808F53 / BFME2 0x820388): RotWK also tests a missing strategic player for null (RW 0x8092F4) and takes the four banners
//     off the screen before the defeat movie (RW 0x8091CE .. 0x8091E8, client only). testDefeat (RW 0x809404 / BFME2 0x8207D4) is the same.
//   * The ScriptEngine constructor's extra string, the __LINE__ values of the random draws, the struct offsets, the folded accessors the census counts as
//     RotWK-only (doBorderSwitch RW 0x7BCE69 / BFME2 0x7BC3A8, GetFrame RW 0x73461B / 0x732CFB, doModifyBuildableStatus RW 0x7BCF6C / 0x7BC4AB,
//     notifyOfAcquiredScience RW 0x759A4E / 0x757F43): layout only.
//   * The four kinds RotWK added to KindOf (SUPPORT, TROLL, SIEGEENGINE, HORDE_MONSTER, RW 0xDA0E68 / BFME2 0xDBBE18) as a script's parameter: BFME2's parser stops
//     the map on an unknown kind, as RotWK's does (S-7710), and no BFME2 object can have one of them (IniEditionRules.h), so nothing matches.
//   * Lua's ObjectStatusEvent names (RW 0x73543E / BFME2 0x7339CE) come from the same two status lists; the port keeps the records but fires none (S-129).
//
// Different, by the row of another header:
//   * UNIT_TELEPORT_TO_WAYPOINT (tested below) stops the unit by the structures' row (StructureEditionRules::teleportIdleIsAlwaysTheAIs), inside Object::teleportTo.
//   * The script action that gives a unit to a player (RW 0x7BC11C / BFME2 0x7BD884) moves command points by the economy's row (EconomyEditionRules.h).

#include "doctest.h"

#include "CombatTestUtil.h"
#include "ProdTestUtil.h"
#include "ScriptTestUtil.h"

#include "Common/GameEdition.h"
#include "Common/IniEditionRules.h"
#include "Common/SpecialPower.h"
#include "Common/Team.h"
#include "GameClient/ControlBarCommands.h"
#include "GameLogic/ActionManager.h"
#include "GameLogic/BitFlags.h"
#include "GameLogic/Damage.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Map/CastleTemplates.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/CastleModules.h"
#include "GameLogic/Module/CommandButtonHuntUpdate.h"
#include "GameLogic/Module/HeroAbilityModules.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/ScriptEngine/ScriptActions.h"
#include "GameLogic/ScriptEngine/ScriptConditions.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"
#include "GameLogic/ScriptEngine/ScriptEngineEditionRules.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

using namespace scripttest;

namespace
{
enum class Game
{
	RotWK,
	BFME2,
	BFME1
};
constexpr Game kGames[] = { Game::RotWK, Game::BFME2, Game::BFME1 };
std::string nameOf(Game g) { return g == Game::RotWK ? "RotWK 2.01" : g == Game::BFME2 ? "BFME2 1.06" : "BFME1 data"; }
constexpr GameEdition editionOf(Game g) { return g == Game::BFME2 ? GameEdition::BFME2_106 : GameEdition::RotWK201; }

// one button per walk of a command set, in slot 32 (Set32) or slot 33 (Set33)
std::string commandIni()
{
	std::string s = "CommandButton Command_Halt\n Command = STOP\nEnd\n"
					"CommandButton Command_Shot\n Command = FIRE_WEAPON\n WeaponSlot = PRIMARY\n AutoAbility = Yes\nEnd\n";
	for (const char *slot : { "32", "33" })
	{
		s += std::string("CommandSet HaltSet") + slot + "\n " + slot + " = Command_Halt\nEnd\n";
		s += std::string("CommandSet ShotSet") + slot + "\n " + slot + " = Command_Shot\nEnd\n";
	}
	return s;
}

// a walking soldier worth 12, with the modules the walks need; a wall worth 7 that cannot attack (worth 0 in RotWK); a SUPPORT unit
std::string objectIni()
{
	const std::string body = " Geometry = CYLINDER\n GeometryMajorRadius = 8\n GeometryHeight = 20\n"
							 " ArmorSet\n  Conditions = None\n  Armor = PlainArmor\n End\n"
							 " WeaponSet\n  Conditions = None\n  Weapon = PRIMARY SwordWeapon\n End\n"
							 " Body = ActiveBody ModuleTag_Body\n  MaxHealth = 100\n End\n"
							 " Behavior = AIUpdateInterface ModuleTag_AI\n End\n"
							 " Behavior = PhysicsBehavior ModuleTag_Physics\n End\n"
							 " LocomotorSet\n  Locomotor = WalkerLoco\n  Condition = SET_NORMAL\n  Speed = 55\n End\n";
	std::string s;
	for (const char *set : { "HaltSet32", "HaltSet33", "ShotSet32", "ShotSet33" })
	{
		s += std::string("Object Soldier_") + set + "\n KindOf = INFANTRY SELECTABLE CAN_ATTACK\n CommandSet = " + set + "\n" + body +
			" Behavior = AutoAbilityBehavior ModuleTag_Auto\n End\n"
			" Behavior = CommandButtonHuntUpdate ModuleTag_Hunt\n End\n"
			"End\n";
	}
	s += "Object ValueSoldier\n KindOf = INFANTRY SELECTABLE CAN_ATTACK\n ThreatLevel = 12\n" + body + "End\n";
	s += "Object ValueWall\n KindOf = STRUCTURE SELECTABLE IMMOBILE\n ThreatLevel = 7\n Body = ActiveBody ModuleTag_Body\n  MaxHealth = 100\n End\nEnd\n";
	s += "Object SupportWagon\n KindOf = SELECTABLE SUPPORT\n" + body + "End\n";
	return s;
}

MapObject waypoint(int id, const char *name, float x, float y)
{
	MapObject a;
	a.m_objectName = "*Waypoints/Waypoint";
	a.m_location = { x, y, 0.0f };
	a.m_properties.setInt("waypointID", id);
	a.m_properties.setAsciiString("waypointName", name);
	a.m_isWaypoint = true;
	return a;
}

WorldHeightMap flatMap(int w, int h)
{
	WorldHeightMap m;
	m.m_width = w;
	m.m_height = h;
	m.m_borderSize = 0;
	m.m_dataSize = w * h;
	m.m_data.assign((size_t)w * h, 0);
	m.m_hasBlendTileData = true;
	m.m_tileNdxes.assign((size_t)w * h, 0);
	m.m_blendTileNdxes.assign((size_t)w * h, 0);
	m.m_extraBlendTileNdxes.assign((size_t)w * h, 0);
	m.m_cliffInfoNdxes.assign((size_t)w * h, 0);
	m.m_planeStride = (w + 7) / 8;
	m.m_blendedTiles.assign(1, TBlendTileInfo());
	m.m_cliffInfo.assign(1, TCliffInfo());
	m.m_boundaries = { { w, h } };
	return m;
}

// a battle world of one game: the waypoint "Post" at (600, 300), the trigger area "Box" (0, 0) .. (100, 100), Alice's and Bob's default teams
struct ParityWorld
{
	combattest::CombatWorld w;
	CommandStore store;
	CommandStore *savedStore = TheCommandStore;
	WorldHeightMap map = flatMap(101, 101);
	MapChunks chunks;
	TerrainLogic terrain;
	std::vector<TriggerArea> triggers;
	ScriptList empty;

	explicit ParityWorld(Game g, bool enhanced = false)
		: w("", 100, g == Game::BFME1)
	{
		TheCommandStore = &store;
		store.setThingFactory(&w.w.things);
		w.w.fx.env.blocks.registerBlock("CommandButton", [](INI *ini) { CommandStore::parseCommandButtonDefinitionGlobal(ini); });
		w.w.fx.env.blocks.registerBlock("CommandSet", [](INI *ini) { CommandStore::parseCommandSetDefinitionGlobal(ini); });
		std::string err = w.w.load(commandIni(), INI_LOAD_OVERWRITE, "parity_commands.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		err = w.w.load(objectIni(), INI_LOAD_OVERWRITE, "parity_objects.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		w.logic->setEdition(editionOf(g));
		w.logic->setSimulationProfile(enhanced ? SimulationProfile::Uber : SimulationProfile::Faithful);
		w.logic->partition().setRegion(0.0f, 0.0f, 1000.0f, 1000.0f);
		chunks.objects = { waypoint(1, "Post", 600.0f, 300.0f) };
		std::vector<std::string> problems;
		terrain.init(map, chunks, &problems);
		REQUIRE(problems.empty());
		w.logic->setTerrain(&terrain);
		TriggerArea box;
		box.name = "Box";
		box.points = { { 0.0f, 0.0f }, { 100.0f, 0.0f }, { 100.0f, 100.0f }, { 0.0f, 100.0f } };
		triggers.push_back(box);
		std::vector<ScriptEngine::SideScripts> sides(3);
		const char *names[] = { "", "Alice", "Bob" };
		for (size_t i = 0; i < 3; ++i)
		{
			sides[i].sideName = names[i];
			sides[i].lists.push_back(&empty);
		}
		engine().newGame(sides, &triggers, nullptr, false);
		w.combat().setAutoAcquireEnabled(false);
	}
	~ParityWorld()
	{
		w.logic->setTerrain(nullptr);
		TheCommandStore = savedStore;
	}
	ScriptEngine &engine() { return w.logic->scriptEngine(); }
	Object *unit(const std::string &type, char side, float x, float y, const char *name)
	{
		Object *o = w.unit(type, side, x, y);
		REQUIRE(o != nullptr);
		o->setName(name);
		return o;
	}
	// a unit under way: an order that stops it shows as AI_IDLE
	AIUpdateInterface *walking(Object *o)
	{
		AIUpdateInterface *ai = o->getAIUpdateInterface();
		REQUIRE(ai != nullptr);
		ai->aiMoveToPosition(Coord3D{ 800.0f, 800.0f, 0.0f }, CMD_FROM_PLAYER);
		REQUIRE(ai->currentStateId() != (unsigned)AI_IDLE);
		return ai;
	}
	std::string teamName(Team *t) { return t->getControllingPlayer()->getPlayerName() + "/" + t->getName(); }
	void run(const char *action, std::vector<ScriptParameter> params) { engine().executeAction(act(action, std::move(params))); }
	unsigned long long noteCount(const std::string &prefix)
	{
		unsigned long long n = 0;
		for (const auto &kv : engine().stats().notes)
		{
			n += kv.first.rfind(prefix, 0) == 0 ? kv.second : 0;
		}
		return n;
	}
	static void hurt(Object &o, float amount)
	{
		DamageInfo info;
		info.m_input.m_damageType = DAMAGE_UNRESISTABLE;
		info.m_input.m_deathType = DEATH_NORMAL;
		info.m_input.m_sourceID = o.getID();
		info.m_input.m_amount = amount;
		o.getBodyModule()->attemptDamage(info);
	}
};
} // namespace

TEST_CASE("bfme2 script rules: the table of both editions")
{
	using namespace ScriptEngineEditionRules;
	constexpr GameEdition rw = GameEdition::RotWK201, b2 = GameEdition::BFME2_106;
	CHECK(actionCount(rw) == 600);
	CHECK(actionCount(b2) == 599);
	CHECK(conditionCount(rw) == 203);
	CHECK(conditionCount(b2) == 202);
	// the registry (RotWK's, generated from its game.dat) ends with the two entries BFME2 lacks
	REQUIRE((int)ScriptTemplates::actions().size() == actionCount(rw));
	REQUIRE((int)ScriptTemplates::conditions().size() == conditionCount(rw));
	CHECK(ScriptTemplates::findAction("NAMED_STOP_FLUSH") == actionCount(b2));
	CHECK(ScriptTemplates::findCondition("PLAYER_HAS_UNIT_TYPE_IN_TRIGGER_AREA_UNDER_ATTACK") == conditionCount(b2));
	CHECK(hasAction(rw, 599));
	CHECK_FALSE(hasAction(b2, 599));
	CHECK(hasAction(b2, 598));
	CHECK_FALSE(hasAction(rw, 600));
	CHECK_FALSE(hasAction(rw, -1));
	CHECK(hasCondition(rw, 202));
	CHECK_FALSE(hasCondition(b2, 202));
	CHECK(hasCondition(b2, 201));
	CHECK_FALSE(hasCondition(rw, 203));
	CHECK_FALSE(hasCondition(b2, -1));
	CHECK(commandSetSlots(rw) == (int)CommandSet::MAX_BUTTONS);
	CHECK(commandSetSlots(rw) == 33);
	CHECK(commandSetSlots(b2) == 32);
	CHECK_FALSE(threatSumUsesTemplateLevel(rw));
	CHECK(threatSumUsesTemplateLevel(b2));
	CHECK(supportOnlyTeamJoinsDefaultTeam(rw));
	CHECK_FALSE(supportOnlyTeamJoinsDefaultTeam(b2));
	CHECK(teamsKeepOrders(rw));
	CHECK_FALSE(teamsKeepOrders(b2));
}

TEST_CASE("bfme2 script rules: NAMED_STOP_FLUSH (599) stops the unit in RotWK (RW 0x7C9CA2); BFME2 has no such action and the record is a NO_OP (BFME2 0x7B5FB4)")
{
	for (Game g : kGames)
	{
		CAPTURE(nameOf(g));
		ParityWorld f(g);
		AIUpdateInterface *ai = f.walking(f.unit("ValueSoldier", 'A', 200.0f, 200.0f, "Walker"));
		f.run("NAMED_STOP_FLUSH", { sp(14, "Walker") });
		CHECK((ai->currentStateId() == (unsigned)AI_IDLE) == (g != Game::BFME2));
		CHECK(f.noteCount("[edition] NAMED_STOP_FLUSH") == (g == Game::BFME2 ? 1u : 0u));
		// NAMED_STOP is in both games
		f.run("NAMED_STOP", { sp(14, "Walker") });
		CHECK(ai->currentStateId() == (unsigned)AI_IDLE);
	}
}

TEST_CASE("bfme2 script rules: condition 202 is a CONDITION_FALSE in BFME2 (BFME2 0x7B6E07), which the NOT flag does not turn into true")
{
	for (Game g : kGames)
	{
		CAPTURE(nameOf(g));
		ParityWorld f(g);
		ScriptCondition c = cond("PLAYER_HAS_UNIT_TYPE_IN_TRIGGER_AREA_UNDER_ATTACK", { sp(11, "Alice"), sp(61, "ValueSoldier"), sp(9, "Box") });
		CHECK_FALSE(f.engine().evaluateCondition(c)); // nobody is under attack
		c.flagB4D = true;
		CHECK(f.engine().evaluateCondition(c) == (g != Game::BFME2)); // RW 0x7ED72C inverts its answer
		CHECK(f.noteCount("[edition] PLAYER_HAS_UNIT_TYPE_IN_TRIGGER_AREA_UNDER_ATTACK") == (g == Game::BFME2 ? 2u : 0u));
		// a condition of both games keeps its NOT
		ScriptCondition both = cond("NAMED_INSIDE_AREA", { sp(14, "Nobody"), sp(9, "Box") });
		CHECK_FALSE(f.engine().evaluateCondition(both));
		both.flagB4D = true;
		CHECK(f.engine().evaluateCondition(both));
	}
}

TEST_CASE("bfme2 script rules: the scripts walk 33 slots of a command set in RotWK and 32 in BFME2")
{
	for (Game g : kGames)
	{
		for (int slot : { 32, 33 })
		{
			CAPTURE(nameOf(g));
			CAPTURE(slot);
			const bool found = slot == 32 || g != Game::BFME2;
			const std::string halt = "Soldier_HaltSet" + std::to_string(slot), shot = "Soldier_ShotSet" + std::to_string(slot);
			{
				ParityWorld f(g);
				Object *o = f.unit(halt, 'A', 200.0f, 200.0f, "User");
				f.unit("ValueSoldier", 'B', 400.0f, 200.0f, "Target");
				AIUpdateInterface *ai = f.walking(o);
				f.run("NAMED_USE_COMMANDBUTTON_ABILITY", { sp(14, "User"), sp(34, "Command_Halt") }); // RW 0x7C62B3 / BFME2 0x7C5819
				CHECK((ai->currentStateId() == (unsigned)AI_IDLE) == found);
				f.walking(o);
				f.run("NAMED_USE_COMMANDBUTTON_ABILITY_ON_NAMED", { sp(14, "User"), sp(34, "Command_Halt"), sp(14, "Target") }); // RW 0x7C6356 / BFME2 0x7C58BC
				CHECK((ai->currentStateId() == (unsigned)AI_IDLE) == found);
				f.walking(o);
				f.run("NAMED_USE_COMMANDBUTTON_ABILITY_AT_WAYPOINT", { sp(14, "User"), sp(34, "Command_Halt"), sp(7, "Post") }); // RW 0x7C63F7 / BFME2 0x7C595D
				CHECK((ai->currentStateId() == (unsigned)AI_IDLE) == found);
				CHECK(f.engine().stats().unportedActions.empty());
			}
			{
				ParityWorld f(g);
				Object *o = f.unit(shot, 'A', 200.0f, 200.0f, "Shooter");
				f.unit("ValueSoldier", 'B', 400.0f, 200.0f, "Target");
				const std::string team = f.teamName(o->getTeam());
				// a FIRE_WEAPON button's readiness is counted when it is asked: after the button was found (RW 0x692ABB / BFME2 0x69231F), for the unit whose set has
				// one (RW 0x76FE65 / BFME2 0x76E1A7)
				const unsigned long long before = ActionManager::stats().fireWeaponButtons;
				f.run("NAMED_USE_COMMANDBUTTON_ON_NEAREST_ENEMY_UNIT", { sp(14, "Shooter"), sp(42, "Command_Shot") });
				CHECK(ActionManager::stats().fireWeaponButtons == before + (found ? 1u : 0u));
				f.run("TEAM_ALL_USE_COMMANDBUTTON_ON_NEAREST_ENEMY_UNIT", { sp(3, team), sp(42, "Command_Shot") });
				CHECK(ActionManager::stats().fireWeaponButtons == before + (found ? 2u : 0u));

				AutoAbilityBehavior *autoAbility = AutoAbilityBehavior::first(*o);
				REQUIRE(autoAbility != nullptr);
				REQUIRE(autoAbility->autoButton().empty());
				f.run("NAME_SET_AUTO_ABILITY", { sp(14, "Shooter"), sp(34, "Command_Shot"), ip(5, 1) }); // RW 0x7C3D4B / BFME2 0x7C32B6
				CHECK(autoAbility->autoButton() == (found ? "Command_Shot" : ""));
				f.run("NAME_SET_AUTO_ABILITY", { sp(14, "Shooter"), sp(34, "Command_Shot"), ip(5, 0) });
				CHECK(autoAbility->autoButton().empty());
				f.run("TEAM_SET_AUTO_ABILITY", { sp(3, team), sp(34, "Command_Shot"), ip(5, 1) }); // RW 0x7C3E39 / BFME2 0x7C33A4
				CHECK(autoAbility->autoButton() == (found ? "Command_Shot" : ""));

				const CommandButtonHuntUpdate *hunt = dynamic_cast<const CommandButtonHuntUpdate *>(o->findModule("CommandButtonHuntUpdate"));
				REQUIRE(hunt != nullptr);
				f.run("TEAM_HUNT_WITH_COMMAND_BUTTON", { sp(3, team), sp(42, "Command_Shot") }); // RW 0x7C47AC / BFME2 0x7C3D16
				CHECK(hunt->commandButtonName() == (found ? "Command_Shot" : ""));
				CHECK(f.noteCount("Error - Team hunt with command button - unit type") == (found ? 0u : 1u));
				CHECK(f.engine().stats().unportedActions.empty());
			}
		}
	}
}

TEST_CASE("bfme2 script rules: COMMANDBAR_ADD_ / REMOVE_BUTTON edit 33 slots in RotWK and 32 in BFME2")
{
	for (Game g : kGames)
	{
		CAPTURE(nameOf(g));
		ParityWorld f(g);
		const CommandButton *halt = f.store.findCommandButton("Command_Halt");
		const CommandSet *set = f.store.findCommandSet("ShotSet32"), *last = f.store.findCommandSet("ShotSet33");
		REQUIRE(halt != nullptr);
		REQUIRE(set != nullptr);
		REQUIRE(last != nullptr);
		auto add = [&](int slot) { f.run("COMMANDBAR_ADD_BUTTON_OBJECTTYPE_SLOT", { sp(39, "Command_Halt"), sp(15, "Soldier_ShotSet32"), ip(0, slot) }); };
		add(31);
		CHECK(set->getCommandButton(30) == halt);
		add(33); // RW 0x7BD68A / BFME2 0x7BCBA9
		CHECK(set->getCommandButton(32) == (g == Game::BFME2 ? nullptr : halt));
		f.run("COMMANDBAR_REMOVE_BUTTON_OBJECTTYPE", { sp(39, "Command_Shot"), sp(15, "Soldier_ShotSet32") });
		CHECK(set->getCommandButton(31) == nullptr);
		REQUIRE(last->getCommandButton(32) != nullptr);
		f.run("COMMANDBAR_REMOVE_BUTTON_OBJECTTYPE", { sp(39, "Command_Shot"), sp(15, "Soldier_ShotSet33") }); // RW 0x7C67FE / BFME2 0x7C5D64
		CHECK((last->getCommandButton(32) == nullptr) == (g != Game::BFME2));
	}
}

namespace
{
const char kBaseObjects[] = "Object UExplicitBase\n  KindOf = STRUCTURE IMMOBILE\n  BuildCost = 200\nEnd\n"
							"Object UHall32\n  KindOf = STRUCTURE SELECTABLE\n  CommandSet = UHallSet32\n"
							"  Behavior = ProductionUpdate ModuleTag_PU\n    MaxQueueEntries = 3\n  End\nEnd\n"
							"Object UHall33\n  KindOf = STRUCTURE SELECTABLE\n  CommandSet = UHallSet33\n"
							"  Behavior = ProductionUpdate ModuleTag_PU\n    MaxQueueEntries = 3\n  End\nEnd\n"
							"Object UFlag32\n  KindOf = IMMOBILE BASE_FOUNDATION CASTLE_CENTER\n  CommandSet = UFlagSet32\n"
							"  Behavior = CastleBehavior ModuleTag_castle\n    CastleToUnpackForFaction = Alpha Base_U 300\n"
							"    FilterValidOwnedEntries = ANY +STRUCTURE\n  End\nEnd\n"
							"Object UFlag33\n  KindOf = IMMOBILE BASE_FOUNDATION CASTLE_CENTER\n  CommandSet = UFlagSet33\n"
							"  Behavior = CastleBehavior ModuleTag_castle\n    CastleToUnpackForFaction = Alpha Base_U 300\n"
							"    FilterValidOwnedEntries = ANY +STRUCTURE\n  End\nEnd\n";
const char kBaseCommands[] = "CommandButton Command_UnpackExplicit\n  Command = CASTLE_UNPACK_EXPLICIT_OBJECT\n  Object = UExplicitBase\nEnd\n"
							 "CommandButton Command_HallBasic\n  Command = PLAYER_UPGRADE\n  Upgrade = Upgrade_Basic\nEnd\n"
							 "CommandSet UFlagSet32\n  32 = Command_UnpackExplicit\nEnd\nCommandSet UFlagSet33\n  33 = Command_UnpackExplicit\nEnd\n"
							 "CommandSet UHallSet32\n  32 = Command_HallBasic\nEnd\nCommandSet UHallSet33\n  33 = Command_HallBasic\nEnd\n";

// a base world: Alice's castle flag whose command set sells an explicit base for 200 (below the side's price 300), Bob's (a computer player's) upgrade hall
struct BaseWorld : prodtest::ProdWorld
{
	std::vector<ScriptList> lists = std::vector<ScriptList>(3);
	Object *flag = nullptr;
	Object *hall = nullptr;
	BaseWorld(GameEdition e, int slot)
	{
		load(kBaseObjects);
		load(kBaseCommands);
		logic->setEdition(e);
		logic->settings().buildRulesLoaded = true;
		CastleTemplate layout;
		layout.name = "Base_U";
		layout.version = 5;
		logic->castleTemplates().add(layout);
		flag = make("UFlag" + std::to_string(slot), teamOf("Alice"));
		hall = make("UHall" + std::to_string(slot), teamOf("Bob"));
		REQUIRE(flag != nullptr);
		REQUIRE(hall != nullptr);
		std::vector<ScriptEngine::SideScripts> sides(3);
		const char *names[] = { "", "Alice", "Bob" };
		for (size_t i = 0; i < 3; ++i)
		{
			sides[i].sideName = names[i];
			sides[i].lists.push_back(&lists[i]);
		}
		logic->scriptEngine().newGame(sides, nullptr, nullptr, false);
		flag->setName("Center1"); // after newGame, which clears the named cache
	}
};
} // namespace

TEST_CASE("bfme2 script rules: NAMED_BASE_UNPACKABLE_FOR_PLAYER and AI_PLAYER_BUILD_UPGRADE look for their button in 33 slots in RotWK and in 32 in BFME2")
{
	for (GameEdition e : { GameEdition::RotWK201, GameEdition::BFME2_106 })
	{
		for (int slot : { 32, 33 })
		{
			CAPTURE(e == GameEdition::BFME2_106);
			CAPTURE(slot);
			const bool found = slot == 32 || e == GameEdition::RotWK201;
			BaseWorld f(e, slot);
			ScriptEngine &engine = f.logic->scriptEngine();
			Money *money = f.alice()->getMoney();
			money->withdraw(money->countMoney(), false);
			money->deposit(250, false); // below the side's 300, enough for the explicit base: only the command set's button answers
			CHECK(engine.evaluateCondition(cond("NAMED_BASE_UNPACKABLE_FOR_PLAYER", { sp(14, "Center1"), sp(11, "Alice") })) == found); // RW 0x7E5248 / BFME2 0x7E466B
			const UpgradeTemplate *basic = Player::resolveUpgrade("Upgrade_Basic", true);
			REQUIRE(basic != nullptr);
			engine.executeAction(act("AI_PLAYER_BUILD_UPGRADE", { sp(11, "Bob"), sp(33, "Upgrade_Basic") })); // RW 0x8F77D0 / BFME2 0x8F2E4B
			CHECK(f.pu(f.hall)->isUpgradeInQueue(basic) == found);
		}
	}
}

TEST_CASE("bfme2 script rules: SKIRMISH_VALUE_IN_AREA adds the units' own threat in RotWK (RW 0x7E7EDB) and their templates' ThreatLevel in BFME2 (BFME2 0x7E7303)")
{
	for (Game g : kGames)
	{
		CAPTURE(nameOf(g));
		ParityWorld f(g);
		auto valueIs = [&](float v) { return f.engine().evaluateCondition(cond("SKIRMISH_VALUE_IN_AREA", { sp(11, "Alice"), ip(6, 2), rp(v), sp(9, "Box") })); };
		Object *soldier = f.unit("ValueSoldier", 'A', 50.0f, 50.0f, "Fresh");
		CHECK(valueIs(12.0f));
		ParityWorld::hurt(*soldier, 50.0f);
		REQUIRE(soldier->getBodyModule()->getHealth() == 50.0f);
		CHECK(valueIs(g == Game::BFME2 ? 12.0f : 6.0f)); // half its health: half its worth in RotWK (RW 0x68F0EC)
		f.unit("ValueWall", 'A', 20.0f, 20.0f, "Wall");
		CHECK(valueIs(g == Game::BFME2 ? 19.0f : 6.0f)); // a structure that cannot attack is worth 0 in RotWK
		f.unit("ValueSoldier", 'A', 300.0f, 300.0f, "Outside");
		CHECK(valueIs(g == Game::BFME2 ? 19.0f : 6.0f));
	}
}

TEST_CASE("bfme2 script rules: a team of SUPPORT units goes to its owner's default team in RotWK (RW 0x7A2508 .. 0x7A2560) and stays together in BFME2 (BFME2 0x79F0E3)")
{
	for (Game g : kGames)
	{
		for (bool enhanced : { false, true })
		{
			CAPTURE(nameOf(g));
			CAPTURE(enhanced);
			ParityWorld f(g, enhanced);
			Player *alice = f.w.playerOf('A');
			TeamPrototype *proto = f.w.teams.initTeam("Wagons", alice, false);
			Team *wagons = f.w.teams.createTeam(proto, true);
			REQUIRE(wagons != nullptr);
			Object *first = f.unit("SupportWagon", 'A', 200.0f, 200.0f, "W1"), *second = f.unit("SupportWagon", 'A', 260.0f, 200.0f, "W2");
			Object *guard = f.unit("ValueSoldier", 'A', 320.0f, 200.0f, "G");
			for (Object *o : { first, second, guard })
			{
				o->setTeam(wagons);
			}
			f.w.frames(2);
			CHECK(first->getTeam() == wagons); // the guard is no SUPPORT unit: the team stays in both games
			guard->setTeam(alice->getDefaultTeam());
			f.w.frames(2);
			Team *expected = g == Game::BFME2 ? wagons : alice->getDefaultTeam();
			CHECK(first->getTeam() == expected);
			CHECK(second->getTeam() == expected);
			CHECK(guard->getTeam() == alice->getDefaultTeam());
		}
	}
}

TEST_CASE("bfme2 script rules: a fighting, hurt team writes a threat order in RotWK (RW 0x7A2577) and has no order list in BFME2; the save and its hash follow")
{
	for (Game g : kGames)
	{
		for (bool enhanced : { false, true })
		{
			CAPTURE(nameOf(g));
			CAPTURE(enhanced);
			ParityWorld f(g, enhanced);
			Object *own = f.unit("ValueSoldier", 'A', 200.0f, 200.0f, "Own"), *foe = f.unit("ValueSoldier", 'B', 400.0f, 200.0f, "Foe");
			Team *team = own->getTeam();
			team->setActive();
			f.w.frames(1);
			REQUIRE(own->getAIUpdateInterface()->aiAttackObject(foe, CMD_FROM_PLAYER));
			ParityWorld::hurt(*own, 60.0f); // a deficit of 60: above 50, below 1500 (RW 0x7A5A3E): the order 0x11
			REQUIRE(own->getBodyModule()->getHealth() == 40.0f);
			REQUIRE(team->orders().empty());
			f.w.frames(1); // the attack's first update writes its victim (RW 0x75131F), after this frame's pass over the teams
			REQUIRE(own->getAIUpdateInterface()->currentVictim() == foe);
			f.w.frames(1);
			if (g == Game::BFME2)
			{
				CHECK(team->orders().empty());
			}
			else
			{
				REQUIRE(team->orders().size() == 1);
				CHECK(team->orders()[0].command == 0x11);
				CHECK(team->orders()[0].target == own->getID());
			}
			const std::string name = f.teamName(team);
			const size_t orders = team->orders().size();
			const std::uint32_t hash = f.w.hash();
			std::vector<std::uint8_t> saved;
			std::string error;
			REQUIRE_MESSAGE(f.w.logic->saveSnapshot(saved, &error), error);
			f.w.frames(3);
			REQUIRE_MESSAGE(f.w.logic->loadSnapshot(saved, &error), error);
			CHECK(f.w.hash() == hash);
			Team *loaded = ScriptConditions::team(f.engine(), name);
			REQUIRE(loaded != nullptr);
			CHECK(loaded->orders().size() == orders);
			f.w.frames(1);
			CHECK(ScriptConditions::team(f.engine(), name)->orders().size() == orders);
		}
	}
}

TEST_CASE("bfme2 script rules: the object statuses RotWK added (from 101 on, RW 0xD8AFF0) are unknown names to BFME2's map scripts (BFME2 0xDA5F30)")
{
	using ScriptEngineEditionRules::objectStatus;
	// the same names as the INI data's edition variant, over the whole list
	int count = 0, inBothGames = 0;
	for (; TheObjectStatusNames[count]; ++count)
	{
		CAPTURE(TheObjectStatusNames[count]);
		const bool inBfme2 = IniEditionRules::hasListName(GameEdition::BFME2_106, TheObjectStatusNames[0], TheObjectStatusNames[count]);
		inBothGames += inBfme2 ? 1 : 0;
		CHECK(objectStatus(GameEdition::BFME2_106, count) == (inBfme2 ? count : -1));
		CHECK(objectStatus(GameEdition::RotWK201, count) == count);
	}
	CHECK(count == 106);
	CHECK(inBothGames == 101);
	CHECK(objectStatus(GameEdition::BFME2_106, -1) == -1);
	CHECK(objectStatus(GameEdition::RotWK201, -1) == -1);

	for (Game g : kGames)
	{
		CAPTURE(nameOf(g));
		ParityWorld f(g);
		Object *o = f.unit("ValueSoldier", 'A', 200.0f, 200.0f, "Keeper");
		const std::string team = f.teamName(o->getTeam());
		auto status = [](int index) { // the map parser's parameter: the name and its place in the list
			ScriptParameter p = sp(41, TheObjectStatusNames[index]);
			p.intValue = index;
			return p;
		};
		auto holds = [&](const char *condition, int index) {
			const bool named = std::string(condition) == "UNIT_HAS_OBJECT_STATUS";
			return f.engine().evaluateCondition(cond(condition, { named ? sp(14, "Keeper") : sp(3, team), status(index) }));
		};
		for (int index : { 100, 101, 104, 105 }) // the last name of both lists; IGNORE_PARALYZE_NUGGET; USER_DEFINED_1 and _2
		{
			CAPTURE(TheObjectStatusNames[index]);
			const bool known = index == 100 || g != Game::BFME2;
			for (bool byTeam : { false, true })
			{
				CAPTURE(byTeam);
				const char *action = byTeam ? "TEAM_CHANGE_OBJECT_STATUS" : "UNIT_CHANGE_OBJECT_STATUS";
				const unsigned long long notes = f.noteCount(std::string(action) + ": an unknown status name");
				REQUIRE_FALSE(o->testStatus((unsigned)index));
				f.run(action, { byTeam ? sp(3, team) : sp(14, "Keeper"), status(index), ip(8, 1) });
				CHECK(o->testStatus((unsigned)index) == known);
				CHECK(f.noteCount(std::string(action) + ": an unknown status name") == notes + (known ? 0 : 1));
				o->setStatus((unsigned)index, false);
			}
			o->setStatus((unsigned)index, true); // the conditions' own lookup
			for (const char *condition : { "UNIT_HAS_OBJECT_STATUS", "TEAM_ALL_HAS_OBJECT_STATUS", "TEAM_SOME_HAVE_OBJECT_STATUS" })
			{
				CAPTURE(condition);
				CHECK(holds(condition, index) == known);
			}
			o->setStatus((unsigned)index, false);
			CHECK_FALSE(holds("UNIT_HAS_OBJECT_STATUS", index));
		}
	}
}

TEST_CASE("bfme2 script rules: UNIT_TELEPORT_TO_WAYPOINT stops the unit as the player in RotWK (RW 0x696EF7) and always as the AI in BFME2 (BFME2 0x69668B)")
{
	const int leavingFactory = ObjectTemplateInfoBuilder::objectStatusIndex("IS_LEAVING_FACTORY");
	REQUIRE(leavingFactory == 0x5A);
	for (Game g : kGames)
	{
		CAPTURE(nameOf(g));
		ParityWorld f(g);
		Object *o = f.unit("ValueSoldier", 'A', 200.0f, 200.0f, "Traveller");
		AIUpdateInterface *ai = f.walking(o);
		f.run("UNIT_TELEPORT_TO_WAYPOINT", { sp(14, "Traveller"), sp(7, "Post") });
		CHECK(o->getPosition()->x == 600.0f);
		CHECK(o->getPosition()->y == 300.0f);
		CHECK(ai->currentStateId() == (unsigned)AI_IDLE);
		CHECK(ai->lastCommandSource() == (g == Game::BFME2 ? CMD_FROM_AI : CMD_FROM_PLAYER));
		CHECK_FALSE(ai->mover().path());

		// a unit that leaves its factory hears the AI in both games (RW 0x696EF3)
		f.walking(o);
		o->setStatus((unsigned)leavingFactory, true);
		f.run("UNIT_TELEPORT_TO_WAYPOINT", { sp(14, "Traveller"), sp(7, "Post") });
		CHECK(ai->currentStateId() == (unsigned)AI_IDLE);
		CHECK(ai->lastCommandSource() == CMD_FROM_AI);
		o->setStatus((unsigned)leavingFactory, false);

		// an attack-move ends with it
		REQUIRE(ai->aiAttackMoveToPosition(Coord3D{ 800.0f, 800.0f, 0.0f }, CMD_FROM_PLAYER));
		REQUIRE(ai->attackMoveActive());
		f.run("UNIT_TELEPORT_TO_WAYPOINT", { sp(14, "Traveller"), sp(7, "Post") });
		CHECK_FALSE(ai->attackMoveActive());
		f.w.frames(5);
		CHECK(ai->currentStateId() == (unsigned)AI_IDLE);
		CHECK(o->getPosition()->x == 600.0f);
		CHECK(o->getPosition()->y == 300.0f);
	}
}
