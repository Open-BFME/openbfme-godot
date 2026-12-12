// OpenBFME. GPL-3.0.
// Narrow test for TEAM_WANDER and AIWanderState (RW 0x7CC3FF -> 0x7C955B, 0x74469E), TEAM_WANDER_IN_PLACE and AIWanderInPlaceState (RW 0x7CC424 -> 0x7C95FE, 0x7446C6).

#include "doctest.h"
#include "CombatTestUtil.h"
#include "ScriptTestUtil.h"

#include "Common/Player.h"
#include "Common/Team.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameClient/MapChunks.h"
#include "GameLogic/AI/AIWaypointPath.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/DeployStyleAIUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ScriptEngine/ScriptActions.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace
{
WorldHeightMap flatWanderMap(int w, int h)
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

MapObject makeWaypoint(int id, const char *name, float x, float y, const char *label)
{
	MapObject a;
	a.m_objectName = "*Waypoints/Waypoint";
	a.m_location = { x, y, 0.0f };
	a.m_properties.setInt("waypointID", id);
	a.m_properties.setAsciiString("waypointName", name);
	a.m_properties.setAsciiString("waypointPathLabel1", label);
	a.m_isWaypoint = true;
	return a;
}
} // namespace

TEST_CASE("LOCAL-57 synthetic: TEAM_WANDER enters AI_WANDER, sets LOCOMOTORSET_WANDER and WANDER flag, xfers, and restores on exit (RW 0x7C955B, 0x750B75, 0x74BD02)")
{
	const char *extraIni = R"(
Locomotor WanderLoco
  Surfaces = GROUND
  Speed = 25
  WanderWidthFactor = 1.5
End
Object WanderCivilian
  KindOf = INFANTRY SELECTABLE
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 100
  End
  Behavior = AIUpdateInterface ModuleTag_AI
  End
  LocomotorSet
    Locomotor = WalkerLoco
    Condition = SET_NORMAL
    Speed = 10
  End
  LocomotorSet
    Locomotor = WanderLoco
    Condition = SET_WANDER
    Speed = 25
  End
End
Object ImmobileProp
  KindOf = STRUCTURE IMMOBILE
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 100
  End
  Behavior = AIUpdateInterface ModuleTag_AI
  End
End
)";
	combattest::CombatWorld w(extraIni, 101);
	WorldHeightMap hmap = flatWanderMap(101, 101);
	MapChunks chunks;
	chunks.objects = {
		makeWaypoint(1, "WP1", 200.0f, 200.0f, "WanderPath"),
		makeWaypoint(2, "WP2", 400.0f, 200.0f, "WanderPath"),
		makeWaypoint(3, "WP3", 600.0f, 200.0f, "WanderPath"),
	};
	chunks.waypointLinks = { { 1, 2 }, { 2, 3 } };
	TerrainLogic terrain;
	std::vector<std::string> problems;
	terrain.init(hmap, chunks, &problems);
	REQUIRE(problems.empty());
	w.logic->setTerrain(&terrain);

	std::vector<ScriptList> lists(w.players.getPlayerCount());
	std::vector<ScriptEngine::SideScripts> sides((size_t)w.players.getPlayerCount());
	for (int i = 0; i < w.players.getPlayerCount(); ++i)
	{
		sides[(size_t)i].sideName = w.players.getNthPlayer(i)->getPlayerName();
		sides[(size_t)i].lists.push_back(&lists[(size_t)i]);
	}
	w.logic->scriptEngine().newGame(sides, nullptr, nullptr, false);

	Object *civ = w.unit("WanderCivilian", 'A', 380.0f, 200.0f);
	Object *prop = w.unit("ImmobileProp", 'A', 100.0f, 100.0f);
	AIUpdateInterface *ai = civ->getAIUpdateInterface();
	AIUpdateInterface *propAi = prop->getAIUpdateInterface();
	REQUIRE(ai != nullptr);
	REQUIRE(propAi != nullptr);
	CHECK(ai->curLocomotorSet() == LOCOMOTORSET_NORMAL);
	// RW 0x664858: immobile objects refuse aiWander
	CHECK(!propAi->aiWander(2, CMD_FROM_SCRIPT));

	// Issue TEAM_WANDER on teamA along "WanderPath" (RW 0x7CC3FF -> 0x7C955B)
	Team *t = w.teamA();
	const std::string teamQual = "Alice/" + t->getPrototype()->getName();
	ScriptActionRec act = scripttest::act("TEAM_WANDER", { scripttest::sp(3, teamQual), scripttest::sp(24, "WanderPath") });
	ScriptActions::execute(w.logic->scriptEngine(), act);
	CHECK(w.logic->scriptEngine().stats().unportedActions.empty());

	w.logic->runLogicFrame();
	CHECK(ai->curLocomotorSet() == LOCOMOTORSET_WANDER);
	CHECK(ai->currentStateId() == (unsigned)AI_WANDER);
	const int wanderBit = CombatNames::modelCondition("WANDER");
	const bool wanderBitValid = wanderBit >= 0;
	REQUIRE(wanderBitValid);
	const bool wanderSet = (civ->getModelConditionBits()[(size_t)wanderBit / 32u] & (1u << (wanderBit % 32))) != 0;
	CHECK(wanderSet);

	// xfer round-trip mid-wander (RW 0x742BB6)
	std::vector<std::uint8_t> bytes;
	{
		XferSave save;
		ai->stateMachine().xfer(save);
		bytes = save.data();
	}
	{
		XferLoad load(bytes);
		ai->stateMachine().xfer(load);
		REQUIRE(load.atEnd());
	}
	CHECK(ai->currentStateId() == (unsigned)AI_WANDER);

	// Step until end of WanderPath (WP3 has no links) -> AI_IDLE, WANDER cleared, LOCOMOTORSET_NORMAL restored (RW 0x74BD02)
	for (int i = 0; i < 150; ++i)
	{
		w.logic->runLogicFrame();
	}
	CHECK(ai->currentStateId() == (unsigned)AI_IDLE);
	CHECK(ai->curLocomotorSet() == LOCOMOTORSET_NORMAL);
	CHECK(((civ->getModelConditionBits()[(size_t)wanderBit / 32u] & (1u << (wanderBit % 32))) == 0));
	CHECK(civ->getPosition()->x > 550.0f); // tolerance: WanderWidthFactor 1.5 adds +/-20 cell offset around WP3 (x=600)

	w.logic->setTerrain(nullptr);
}

namespace
{
// the three-waypoint "WanderPath" on a flat 101 x 101 map, as the test above builds it
struct WanderTerrain
{
	WorldHeightMap hmap = flatWanderMap(101, 101);
	MapChunks chunks;
	TerrainLogic terrain;
	explicit WanderTerrain(combattest::CombatWorld &w)
	{
		chunks.objects = {
			makeWaypoint(1, "WP1", 200.0f, 200.0f, "WanderPath"),
			makeWaypoint(2, "WP2", 400.0f, 200.0f, "WanderPath"),
			makeWaypoint(3, "WP3", 600.0f, 200.0f, "WanderPath"),
		};
		chunks.waypointLinks = { { 1, 2 }, { 2, 3 } };
		std::vector<std::string> problems;
		terrain.init(hmap, chunks, &problems);
		REQUIRE(problems.empty());
		w.logic->setTerrain(&terrain);
	}
};

// the whole stop line, not a prefix: a truncated explanation fails
bool stopNotedExactly(GameLogic &logic, const std::string &line)
{
	for (const std::string &l : logic.report().stops)
	{
		if (l == line)
		{
			return true;
		}
	}
	return false;
}

bool stopNoted(GameLogic &logic, const char *id)
{
	for (const std::string &l : logic.report().stops)
	{
		if (l.rfind(id, 0) == 0)
		{
			return true;
		}
	}
	return false;
}
} // namespace

TEST_CASE("LOCAL-57 synthetic: a wander kept while a DeployStyleAIUpdate unit unpacks runs once it is deployed instead of aborting the match (RW 0x891F9B replays through aiDoCommand)")
{
	const char *extraIni = R"(
Object WanderDeployer
  KindOf = VEHICLE SELECTABLE
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 100
  End
  Behavior = DeployStyleAIUpdate ModuleTag_AI
    UnpackTime = 1000
    PackTime = 1000
    MustDeployToAttack = No
  End
  LocomotorSet
    Locomotor = WalkerLoco
    Condition = SET_NORMAL
    Speed = 10
  End
End
)";
	combattest::CombatWorld w(extraIni, 101);
	WanderTerrain terrain(w);
	Object *unit = w.unit("WanderDeployer", 'A', 380.0f, 200.0f);
	DeployStyleAIUpdate *ai = DeployStyleAIUpdate::of(*unit);
	REQUIRE(ai != nullptr);
	ai->requestDeploy(); // RW 0x891D3B
	int f = 0;
	for (; f < 10 && ai->state() != DeployStyleAIUpdate::DEPLOY; ++f)
	{
		w.logic->runLogicFrame();
	}
	REQUIRE(ai->state() == DeployStyleAIUpdate::DEPLOY); // unpacking: a command now waits (RW 0x892120)
	CHECK(ai->aiWander(1, CMD_FROM_SCRIPT));
	CHECK(ai->hasPendingCommand());
	bool wandered = false;
	CHECK_NOTHROW([&] {
		for (int i = 0; i < 40; ++i)
		{
			w.logic->runLogicFrame();
			wandered = wandered || ai->currentStateId() == (unsigned)AI_WANDER;
		}
	}());
	CHECK_FALSE(ai->hasPendingCommand());
	CHECK(ai->replays() == 2u); // once deployed (state 2), once packed again for the wander's path (state 0), as the kept move of siege1 demolisher
	CHECK(wandered); // the kept wander ran (AICMD_WANDER 0x2B through the replay)
	w.logic->setTerrain(nullptr);
}

TEST_CASE("LOCAL-57 synthetic: a CAN_BE_REPULSED wanderer reaching the unported repulsor scan reports S-7581 (RW 0x74BBCA)")
{
	const char *extraIni = R"(
Object RepulsedWanderer
  KindOf = INFANTRY SELECTABLE CAN_BE_REPULSED
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 100
  End
  Behavior = AIUpdateInterface ModuleTag_AI
  End
  LocomotorSet
    Locomotor = WalkerLoco
    Condition = SET_NORMAL
    Speed = 10
  End
End
Object PlainWanderer
  KindOf = INFANTRY SELECTABLE
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 100
  End
  Behavior = AIUpdateInterface ModuleTag_AI
  End
  LocomotorSet
    Locomotor = WalkerLoco
    Condition = SET_NORMAL
    Speed = 10
  End
End
)";
	{
		combattest::CombatWorld w(extraIni, 101);
		WanderTerrain terrain(w);
		Object *plain = w.unit("PlainWanderer", 'A', 380.0f, 200.0f);
		REQUIRE(plain->getAIUpdateInterface()->aiWander(1, CMD_FROM_SCRIPT));
		for (int i = 0; i < 20; ++i)
		{
			w.logic->runLogicFrame();
		}
		CHECK_FALSE(stopNoted(*w.logic, "[S-7581]")); // a unit that cannot be repulsed never reaches the scan
		w.logic->setTerrain(nullptr);
	}
	combattest::CombatWorld w(extraIni, 101);
	WanderTerrain terrain(w);
	Object *civ = w.unit("RepulsedWanderer", 'A', 380.0f, 200.0f);
	REQUIRE(civ->getAIUpdateInterface()->aiWander(1, CMD_FROM_SCRIPT));
	for (int i = 0; i < 20; ++i)
	{
		w.logic->runLogicFrame();
	}
	CHECK(civ->getAIUpdateInterface()->currentStateId() == (unsigned)AI_WANDER);
	CHECK(stopNoted(*w.logic, "[S-7581]"));
	w.logic->setTerrain(nullptr);
}

TEST_CASE("LOCAL-57 synthetic: a wander that fails at once (no or an absent waypoint) reports S-7581's failure substitution (RW 0x753E1F)")
{
	const char *extraIni = R"(
Object PlainWanderer
  KindOf = INFANTRY SELECTABLE
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 100
  End
  Behavior = AIUpdateInterface ModuleTag_AI
  End
  LocomotorSet
    Locomotor = WalkerLoco
    Condition = SET_NORMAL
    Speed = 10
  End
End
)";
	const char *failure = "[S-7581] AIWanderState: a failed wander goes to AI_PANIC";
	for (const int waypoint : { -1, 999 })
	{
		CAPTURE(waypoint);
		combattest::CombatWorld w(extraIni, 101);
		WanderTerrain terrain(w);
		Object *unit = w.unit("PlainWanderer", 'A', 380.0f, 200.0f);
		REQUIRE(unit->getAIUpdateInterface()->aiWander(waypoint, CMD_FROM_SCRIPT));
		w.logic->runLogicFrame();
		CHECK(unit->getAIUpdateInterface()->currentStateId() != (unsigned)AI_WANDER);
		CHECK(stopNoted(*w.logic, failure));
		w.logic->setTerrain(nullptr);
	}
	// a wander on a real path never fails, so it never notes the substitution
	combattest::CombatWorld w(extraIni, 101);
	WanderTerrain terrain(w);
	Object *unit = w.unit("PlainWanderer", 'A', 380.0f, 200.0f);
	REQUIRE(unit->getAIUpdateInterface()->aiWander(1, CMD_FROM_SCRIPT));
	for (int i = 0; i < 20; ++i)
	{
		w.logic->runLogicFrame();
	}
	CHECK(unit->getAIUpdateInterface()->currentStateId() == (unsigned)AI_WANDER);
	CHECK_FALSE(stopNoted(*w.logic, failure));
	w.logic->setTerrain(nullptr);
}

namespace
{
// TEAM_WANDER_IN_PLACE's world: two civilians whose wander locomotors differ only in WanderAboutPointRadius, an object without an AI on the same team
const char *kWanderInPlaceIni = R"(
Locomotor InPlaceLoco
  Surfaces = GROUND
  Speed = 25
  WanderAboutPointRadius = 25
End
Locomotor StillLoco
  Surfaces = GROUND
  Speed = 25
  WanderAboutPointRadius = 4.9
End
Object InPlaceCivilian
  KindOf = INFANTRY SELECTABLE
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 100
  End
  Behavior = AIUpdateInterface ModuleTag_AI
  End
  LocomotorSet
    Locomotor = WalkerLoco
    Condition = SET_NORMAL
    Speed = 10
  End
  LocomotorSet
    Locomotor = InPlaceLoco
    Condition = SET_WANDER
    Speed = 25
  End
End
Object StillCivilian
  KindOf = INFANTRY SELECTABLE
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 100
  End
  Behavior = AIUpdateInterface ModuleTag_AI
  End
  LocomotorSet
    Locomotor = WalkerLoco
    Condition = SET_NORMAL
    Speed = 10
  End
  LocomotorSet
    Locomotor = StillLoco
    Condition = SET_WANDER
    Speed = 25
  End
End
Object RepulsedInPlace
  KindOf = INFANTRY SELECTABLE CAN_BE_REPULSED
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 100
  End
  Behavior = AIUpdateInterface ModuleTag_AI
  End
  LocomotorSet
    Locomotor = WalkerLoco
    Condition = SET_NORMAL
    Speed = 10
  End
End
Object NoAiMarker
  KindOf = STRUCTURE
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 100
  End
End
Object ImmobileInPlace
  KindOf = STRUCTURE IMMOBILE
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 100
  End
  Behavior = AIUpdateInterface ModuleTag_AI
  End
End
)";

void wanderTeamInPlace(combattest::CombatWorld &w)
{
	const std::string teamQual = "Alice/" + w.teamA()->getPrototype()->getName();
	ScriptActions::execute(w.logic->scriptEngine(), scripttest::act("TEAM_WANDER_IN_PLACE", { scripttest::sp(3, teamQual) }));
}

bool hasModelCondition(const Object &o, int bit)
{
	return bit >= 0 && (o.getModelConditionBits()[(size_t)bit / 32u] & (1u << (bit % 32))) != 0;
}
} // namespace

TEST_CASE("TEAM_WANDER_IN_PLACE (RW 0x7C95FE): every team member with an AI enters AIWanderInPlaceState (0x29) on LOCOMOTORSET_WANDER without the WANDER "
		  "condition; it walks goals within 10 * delta of the spot it started on (delta = floor(WanderAboutPointRadius * 0.1f + 0.5f), RW 0x750C8B), "
		  "keeps that origin on every new goal (RW 0x750D7F), never ends by itself, and LOCOMOTORSET_NORMAL comes back on exit (RW 0x74BD43)")
{
	combattest::CombatWorld w(kWanderInPlaceIni, 101);
	WanderTerrain terrain(w);
	Object *civ = w.unit("InPlaceCivilian", 'A', 380.0f, 200.0f);
	Object *still = w.unit("StillCivilian", 'A', 300.0f, 300.0f);
	Object *marker = w.unit("NoAiMarker", 'A', 100.0f, 100.0f);
	Object *immobile = w.unit("ImmobileInPlace", 'A', 150.0f, 150.0f);
	REQUIRE(marker->getAIUpdateInterface() == nullptr);
	AIUpdateInterface *ai = civ->getAIUpdateInterface();
	AIUpdateInterface *stillAi = still->getAIUpdateInterface();
	AIUpdateInterface *immobileAi = immobile->getAIUpdateInterface();
	const Coord3D origin = *civ->getPosition();
	const Coord3D stillOrigin = *still->getPosition();

	wanderTeamInPlace(w);
	CHECK(w.logic->scriptEngine().stats().unportedActions.empty());
	// no early exit: the member without an AI is skipped, the immobile one refuses the command (RW 0x664890)
	CHECK(ai->currentStateId() == (unsigned)AI_WANDER_IN_PLACE);
	CHECK(stillAi->currentStateId() == (unsigned)AI_WANDER_IN_PLACE);
	CHECK(immobileAi->currentStateId() != (unsigned)AI_WANDER_IN_PLACE);
	CHECK(ai->curLocomotorSet() == LOCOMOTORSET_WANDER);
	CHECK(stillAi->curLocomotorSet() == LOCOMOTORSET_WANDER);
	const int wanderBit = CombatNames::modelCondition("WANDER");
	REQUIRE(wanderBit == 130); // 4 * 32 + 2 (RW 0x74BBAA)

	float civFar = 0.0f, stillFar = 0.0f;
	bool stayed = true;
	for (int i = 0; i < 400; ++i)
	{
		w.logic->runLogicFrame();
		stayed = stayed && ai->currentStateId() == (unsigned)AI_WANDER_IN_PLACE && stillAi->currentStateId() == (unsigned)AI_WANDER_IN_PLACE;
		CHECK_FALSE(hasModelCondition(*civ, wanderBit));
		const Coord3D &p = *civ->getPosition(), &q = *still->getPosition();
		civFar = std::max(civFar, std::max(std::abs(p.x - origin.x), std::abs(p.y - origin.y)));
		stillFar = std::max(stillFar, std::max(std::abs(q.x - stillOrigin.x), std::abs(q.y - stillOrigin.y)));
	}
	CHECK(stayed);
	// radius 25: delta 3, goals up to 30 from the origin on each axis (plus the pathfinder's snap to a cell, 10); radius 4.9: delta 0, the goal is
	// the origin itself
	CHECK(civFar > 10.0f);  // tolerance: the walk's farthest point depends on the draws; delta 3 reaches at least one goal 10 or more away
	CHECK(civFar <= 40.0f); // tolerance: goals at most 30 from the origin on each axis, plus the pathfinder's snap to a 10 cell
	CHECK(stillFar <= 10.0f); // tolerance: delta 0 puts the goal on the origin; the pathfinder may snap it within a 10 cell

	ai->aiIdle(CMD_FROM_SCRIPT);
	CHECK(ai->currentStateId() != (unsigned)AI_WANDER_IN_PLACE);
	CHECK(ai->curLocomotorSet() == LOCOMOTORSET_NORMAL);
	w.logic->setTerrain(nullptr);
}

TEST_CASE("TEAM_WANDER_IN_PLACE: AIWanderInPlaceState saves and loads mid-walk (RW 0x742B6E: the move, the origin, the wait frames, the timer) and "
		  "hashes the same after the load")
{
	combattest::CombatWorld w(kWanderInPlaceIni, 101);
	WanderTerrain terrain(w);
	Object *civ = w.unit("InPlaceCivilian", 'A', 380.0f, 200.0f);
	AIUpdateInterface *ai = civ->getAIUpdateInterface();
	wanderTeamInPlace(w);
	for (int i = 0; i < 7; ++i)
	{
		w.logic->runLogicFrame();
	}
	REQUIRE(ai->currentStateId() == (unsigned)AI_WANDER_IN_PLACE);
	const std::uint32_t before = w.logic->computeStateHash();
	std::vector<std::uint8_t> bytes;
	{
		XferSave save;
		ai->stateMachine().xfer(save);
		bytes = save.data();
	}
	{
		XferLoad load(bytes);
		ai->stateMachine().xfer(load);
		REQUIRE(load.atEnd());
	}
	CHECK(ai->currentStateId() == (unsigned)AI_WANDER_IN_PLACE);
	CHECK(w.logic->computeStateHash() == before);
	for (int i = 0; i < 60; ++i)
	{
		w.logic->runLogicFrame();
	}
	CHECK(ai->currentStateId() == (unsigned)AI_WANDER_IN_PLACE);
	w.logic->setTerrain(nullptr);
}

TEST_CASE("TEAM_WANDER_IN_PLACE: a wander in place kept while a DeployStyleAIUpdate unit unpacks runs once it is deployed (AICMD 0x2C through the "
		  "replay, RW 0x891F9B) instead of throwing")
{
	const char *extraIni = R"(
Object InPlaceDeployer
  KindOf = VEHICLE SELECTABLE
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 100
  End
  Behavior = DeployStyleAIUpdate ModuleTag_AI
    UnpackTime = 1000
    PackTime = 1000
    MustDeployToAttack = No
  End
  LocomotorSet
    Locomotor = WalkerLoco
    Condition = SET_NORMAL
    Speed = 10
  End
End
)";
	combattest::CombatWorld w(extraIni, 101);
	WanderTerrain terrain(w);
	Object *unit = w.unit("InPlaceDeployer", 'A', 380.0f, 200.0f);
	DeployStyleAIUpdate *ai = DeployStyleAIUpdate::of(*unit);
	REQUIRE(ai != nullptr);
	ai->requestDeploy();
	for (int f = 0; f < 10 && ai->state() != DeployStyleAIUpdate::DEPLOY; ++f)
	{
		w.logic->runLogicFrame();
	}
	REQUIRE(ai->state() == DeployStyleAIUpdate::DEPLOY);
	CHECK(ai->aiWanderInPlace(CMD_FROM_SCRIPT));
	CHECK(ai->hasPendingCommand());
	bool wandered = false;
	CHECK_NOTHROW([&] {
		for (int i = 0; i < 40; ++i)
		{
			w.logic->runLogicFrame();
			wandered = wandered || ai->currentStateId() == (unsigned)AI_WANDER_IN_PLACE;
		}
	}());
	CHECK_FALSE(ai->hasPendingCommand());
	CHECK(wandered);
	w.logic->setTerrain(nullptr);
}

TEST_CASE("TEAM_WANDER_IN_PLACE: a CAN_BE_REPULSED member reaching the unported repulsor scan reports S-7581 and keeps wandering in place "
		  "(RW 0x750DAC .. 0x750DDB); one that cannot be repulsed never reaches it")
{
	{
		combattest::CombatWorld w(kWanderInPlaceIni, 101);
		WanderTerrain terrain(w);
		w.unit("InPlaceCivilian", 'A', 380.0f, 200.0f);
		wanderTeamInPlace(w);
		for (int i = 0; i < 20; ++i)
		{
			w.logic->runLogicFrame();
		}
		CHECK_FALSE(stopNoted(*w.logic, "[S-7581] AIWanderInPlaceState"));
		w.logic->setTerrain(nullptr);
	}
	combattest::CombatWorld w(kWanderInPlaceIni, 101);
	WanderTerrain terrain(w);
	Object *civ = w.unit("RepulsedInPlace", 'A', 380.0f, 200.0f);
	wanderTeamInPlace(w);
	for (int i = 0; i < 20; ++i)
	{
		w.logic->runLogicFrame();
	}
	CHECK(civ->getAIUpdateInterface()->currentStateId() == (unsigned)AI_WANDER_IN_PLACE);
	CHECK(stopNotedExactly(*w.logic, "[S-7581] AIWanderInPlaceState: the repulsor scan (AI::findClosestRepulsor RW 0x6FF3A2) and the flee to state 0x28 "
									 "are not ported; a CAN_BE_REPULSED unit keeps wandering in place"));
	w.logic->setTerrain(nullptr);
}

TEST_CASE("TEAM_WANDER_IN_PLACE: a WanderAboutPointRadius past the int range wraps as retail's fistp, neg and imul do (delta 0x80000000, offset "
		  "0x80000000 * 10 = 0 in 32 bits): the goal is the origin, with no signed overflow")
{
	const char *extraIni = R"(
Locomotor HugeLoco
  Surfaces = GROUND
  Speed = 25
  WanderAboutPointRadius = 100000000000
End
Object HugeCivilian
  KindOf = INFANTRY SELECTABLE
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 100
  End
  Behavior = AIUpdateInterface ModuleTag_AI
  End
  LocomotorSet
    Locomotor = WalkerLoco
    Condition = SET_NORMAL
    Speed = 10
  End
  LocomotorSet
    Locomotor = HugeLoco
    Condition = SET_WANDER
    Speed = 25
  End
End
)";
	combattest::CombatWorld w(extraIni, 101);
	WanderTerrain terrain(w);
	Object *civ = w.unit("HugeCivilian", 'A', 300.0f, 300.0f);
	const Coord3D origin = *civ->getPosition();
	wanderTeamInPlace(w);
	REQUIRE(civ->getAIUpdateInterface()->currentStateId() == (unsigned)AI_WANDER_IN_PLACE);
	float far = 0.0f;
	for (int i = 0; i < 100; ++i)
	{
		w.logic->runLogicFrame();
		const Coord3D &p = *civ->getPosition();
		far = std::max(far, std::max(std::abs(p.x - origin.x), std::abs(p.y - origin.y)));
	}
	CHECK(civ->getAIUpdateInterface()->currentStateId() == (unsigned)AI_WANDER_IN_PLACE);
	CHECK(far <= 10.0f); // tolerance: the goal is the origin; the pathfinder may snap it within a 10 cell
	w.logic->setTerrain(nullptr);
}
