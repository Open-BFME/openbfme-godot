// OpenBFME unit tests. GPL-3.0.
// Repulsors (GameLogic/AI/AIRepulsors.h): a civilian runs from an enemy that can attack (RW 0x66195E, 0x6FF3A2, state 0x28 RW 0x74E48A) and from another civilian
// that was just hurt (RW 0x8C4747 .. 0x8C4767, the RepulsorHelper RW 0x8E3C12), standing (RW 0x7554A2), wandering (RW 0x74BBE2) or wandering in place (RW 0x750DC1).
#include "doctest.h"
#include "CombatTestUtil.h"
#include "ScriptTestUtil.h"

#include "Common/Player.h"
#include "Common/Team.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameClient/MapChunks.h"
#include "GameLogic/AI/AIRepulsors.h"
#include "GameLogic/AI/AIWaypointPath.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Damage.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/RepulsorHelper.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ScriptEngine/ScriptActions.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"

#include <cmath>
#include <string>

namespace
{
std::string person(const char *name, const char *kinds, const char *more = "")
{
	return std::string("Object ") + name + "\n  KindOf = INFANTRY SELECTABLE " + kinds + "\n  VisionRange = 150\n" + more +
		"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n"
		"  Behavior = AIUpdateInterface ModuleTag_AI\n  End\n"
		"  LocomotorSet\n    Locomotor = WalkerLoco\n    Condition = SET_NORMAL\n    Speed = 30\n  End\n"
		"  LocomotorSet\n    Locomotor = WalkerLoco\n    Condition = SET_WANDER\n    Speed = 10\n  End\n"
		"  LocomotorSet\n    Locomotor = WalkerLoco\n    Condition = SET_PANIC\n    Speed = 60\n  End\nEnd\n";
}

const char *const kArmed = "  WeaponSet\n    Conditions = None\n    Weapon = PRIMARY SwordWeapon\n  End\n";

std::string villagers()
{
	return person("Townsman", "CAN_BE_REPULSED") + person("Brave", "") + person("Watchman", "IMMOBILE", kArmed) + person("Unarmed", "IMMOBILE") +
		person("Statue", "IMMOBILE INERT", kArmed);
}

struct Village : combattest::CombatWorld
{
	WorldHeightMap map;
	MapChunks chunks;
	TerrainLogic ground;

	Village() : combattest::CombatWorld(villagers().c_str(), 101)
	{
		logic->settings().enableRepulsors = true;
		logic->settings().repulsedDistance = 120.0f;
		map.m_width = map.m_height = 101;
		map.m_dataSize = 101 * 101;
		map.m_data.assign(101 * 101, 0);
		map.m_hasBlendTileData = true;
		map.m_tileNdxes.assign(101 * 101, 0);
		map.m_blendTileNdxes.assign(101 * 101, 0);
		map.m_extraBlendTileNdxes.assign(101 * 101, 0);
		map.m_cliffInfoNdxes.assign(101 * 101, 0);
		map.m_planeStride = 13;
		map.m_blendedTiles.assign(1, TBlendTileInfo());
		map.m_cliffInfo.assign(1, TCliffInfo());
		map.m_boundaries = { { 101, 101 } };
		for (int i = 0; i < 2; ++i)
		{
			MapObject a;
			a.m_objectName = "*Waypoints/Waypoint";
			a.m_location = { i ? 900.0f : 520.0f, 500.0f, 0.0f };
			a.m_properties.setInt("waypointID", i + 1);
			a.m_properties.setAsciiString("waypointName", i ? "B" : "A");
			a.m_isWaypoint = true;
			chunks.objects.push_back(a);
		}
		chunks.waypointLinks = { { 1, 2 } };
		std::vector<std::string> problems;
		ground.init(map, chunks, &problems);
		REQUIRE(problems.empty());
		logic->setTerrain(&ground);
		logic->partition().setRegion(0.0f, 0.0f, 1000.0f, 1000.0f); // the terrain's extent (RW 0x62FCCD), as a new game sets it
	}
	~Village() { logic->setTerrain(nullptr); }
	void frames(int n)
	{
		for (int i = 0; i < n; ++i)
		{
			logic->runLogicFrame();
		}
	}
};

unsigned state(Object *o)
{
	return o->getAIUpdateInterface()->currentStateId();
}

bool panicking(Object *o)
{
	const int bit = CombatNames::modelCondition("PANICKING");
	return (o->getModelConditionBits()[(size_t)bit / 32u] & (1u << (bit % 32))) != 0;
}

float distance(Object *a, Object *b)
{
	return std::hypot(a->getPosition()->x - b->getPosition()->x, a->getPosition()->y - b->getPosition()->y);
}

// frames until the townsman runs, at most `most`; -1: never
int runsAfter(Village &v, Object *o, int most)
{
	for (int i = 0; i < most; ++i)
	{
		if (state(o) == (unsigned)AI_MOVE_AWAY_FROM_REPULSORS)
		{
			return i;
		}
		v.frames(1);
	}
	return -1;
}
} // namespace

TEST_CASE("repulsors: a standing townsman runs in panic from an armed enemy he sees, out of its reach, and wanders there")
{
	Village v;
	Object *man = v.unit("Townsman", 'A', 500.0f, 500.0f);
	Object *enemy = v.unit("Watchman", 'B', 400.0f, 500.0f);
	v.frames(1); // the partition takes the new objects in
	CHECK(findClosestRepulsor(*man, 150.0f) == enemy);
	CHECK(findClosestRepulsor(*man, 90.0f) == nullptr);
	REQUIRE(runsAfter(v, man, 40) != -1);
	CHECK(panicking(man));
	CHECK(man->getAIUpdateInterface()->curLocomotorSet() == LOCOMOTORSET_PANIC);
	for (int i = 0; i < 200 && state(man) == (unsigned)AI_MOVE_AWAY_FROM_REPULSORS; ++i)
	{
		v.frames(1);
	}
	CHECK(state(man) == (unsigned)AI_WANDER_IN_PLACE);
	CHECK_FALSE(panicking(man));
	CHECK(distance(man, enemy) > 250.0f); // tolerance: the safe cell is farther than VisionRange 150 + RepulsedDistance 120, less one cell and the wander
}

TEST_CASE("repulsors: nobody runs from a friend, an unarmed enemy, an inert one or a dead one, nor without EnableRepulsors, and only a CAN_BE_REPULSED unit runs")
{
	const char *other = "Watchman", *who = "Townsman";
	char side = 'B';
	bool dead = false, enabled = true;
	SUBCASE("a friend") { side = 'A'; }
	SUBCASE("an unarmed enemy") { other = "Unarmed"; }
	SUBCASE("an inert enemy") { other = "Statue"; }
	SUBCASE("a dead enemy") { dead = true; }
	SUBCASE("EnableRepulsors = No") { enabled = false; }
	SUBCASE("not CAN_BE_REPULSED") { who = "Brave"; }
	Village v;
	v.logic->settings().enableRepulsors = enabled;
	Object *man = v.unit(who, 'A', 500.0f, 500.0f);
	Object *enemy = v.unit(other, side, 400.0f, 500.0f);
	if (dead)
	{
		enemy->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	}
	CHECK(runsAfter(v, man, 40) == -1);
}

TEST_CASE("repulsors: a hurt townsman frightens his neighbour for 2 seconds (RW 0x8C4767, 0x68D4AD, 0x8E3C12)")
{
	Village v;
	Object *man = v.unit("Townsman", 'A', 500.0f, 500.0f);
	Object *hurt = v.unit("Townsman", 'A', 440.0f, 500.0f);
	Object *brave = v.unit("Brave", 'A', 440.0f, 560.0f);
	v.frames(5);
	CHECK(findClosestRepulsor(*man, 150.0f) == nullptr);
	DamageInfo d;
	d.m_input.m_amount = 10.0f;
	d.m_input.m_damageType = DAMAGE_UNRESISTABLE;
	brave->attemptDamage(d);
	CHECK_FALSE(brave->testStatus(OBJECT_STATUS_REPULSOR));
	hurt->attemptDamage(d);
	CHECK(hurt->testStatus(OBJECT_STATUS_REPULSOR));
	CHECK(findClosestRepulsor(*man, 150.0f) == hurt);
	CHECK(findClosestRepulsor(*hurt, 150.0f) == nullptr); // never himself
	v.frames(9);
	CHECK(hurt->testStatus(OBJECT_STATUS_REPULSOR));
	v.frames(2);
	CHECK_FALSE(hurt->testStatus(OBJECT_STATUS_REPULSOR));
	CHECK(findClosestRepulsor(*man, 150.0f) == nullptr);
}

TEST_CASE("repulsors: a townsman who wanders, along a path or in place, runs when he sees an enemy")
{
	Village v;
	Object *man = v.unit("Townsman", 'A', 500.0f, 500.0f);
	bool path = false;
	SUBCASE("along a path") { path = true; }
	SUBCASE("in place") {}
	AIUpdateInterface *ai = man->getAIUpdateInterface();
	REQUIRE((path ? ai->aiWander(1, CMD_FROM_SCRIPT) : ai->aiWanderInPlace(CMD_FROM_SCRIPT)));
	const unsigned wandering = path ? (unsigned)AI_WANDER : (unsigned)AI_WANDER_IN_PLACE;
	v.frames(3);
	REQUIRE(state(man) == wandering);
	v.unit("Watchman", 'B', 420.0f, 500.0f);
	CHECK(runsAfter(v, man, 20) != -1); // the scan comes every (id & 7) + 10 frames
}

TEST_CASE("repulsors: a game saved while a townsman runs goes on the same")
{
	Village v;
	Object *man = v.unit("Townsman", 'A', 500.0f, 500.0f);
	v.unit("Watchman", 'B', 400.0f, 500.0f);
	AIState *run = man->getAIUpdateInterface()->stateMachine().findState(AI_MOVE_AWAY_FROM_REPULSORS);
	REQUIRE(run);
	XferSave before;
	run->xfer(before);
	REQUIRE(runsAfter(v, man, 40) != -1);
	v.frames(4);
	XferSave saved;
	run->xfer(saved);
	CHECK_FALSE(saved.data() == before.data()); // only a state that ran keeps fields
	StateHasher was, now;
	run->crc(was);
	XferLoad load(saved.data());
	run->xfer(load);
	CHECK(load.atEnd());
	run->crc(now);
	CHECK(now.value() == was.value());
	CHECK(state(man) == (unsigned)AI_MOVE_AWAY_FROM_REPULSORS);
	// the goal kept after the flight stays in the machine's hash
	const AIStateMachine &machine = man->getAIUpdateInterface()->stateMachine();
	for (int i = 0; i < 200 && state(man) == (unsigned)AI_MOVE_AWAY_FROM_REPULSORS; ++i)
	{
		v.frames(1);
	}
	REQUIRE(state(man) == (unsigned)AI_WANDER_IN_PLACE);
	StateHasher after, reset;
	machine.crc(after);
	XferLoad unused(before.data());
	run->xfer(unused);
	machine.crc(reset);
	CHECK(after.value() != reset.value());
}

TEST_CASE("repulsors: a townsman with his RepulsorHelper is saved and loaded, frightening or not")
{
	Village v;
	Object *man = v.unit("Townsman", 'A', 500.0f, 500.0f);
	v.frames(3);
	man->setStatus(OBJECT_STATUS_REPULSOR, true);
	XferSave saved;
	REQUIRE_NOTHROW(man->xfer(saved)); // Object::xfer refuses a module without an xfer of its own
	man->setStatus(OBJECT_STATUS_REPULSOR, false);
	XferLoad load(saved.data());
	REQUIRE_NOTHROW(man->xfer(load));
	CHECK(load.atEnd());
	CHECK(man->testStatus(OBJECT_STATUS_REPULSOR));
	// a save made when the helper was still the shell loads: the same bytes
	ObjectHelperShell shell(man, "RepulsorHelper", "ModuleTag_RepulsorHelper");
	RepulsorHelper helper(man);
	XferSave old, own;
	shell.xfer(old);
	helper.xfer(own);
	CHECK(own.data() == old.data());
}

TEST_CASE("repulsors: NAMED_SET_REPULSOR and TEAM_SET_REPULSOR (RW 0x7BF941, 0x7BF964) make a unit or a team frightening, and end it")
{
	using namespace scripttest;
	Village v;
	ScriptEngine::SideScripts side;
	static ScriptList empty;
	static const std::vector<TriggerArea> noAreas;
	side.lists.push_back(&empty);
	ScriptEngine &e = v.logic->scriptEngine();
	e.newGame({ side }, &noAreas, nullptr, false);
	Object *man = v.unit("Townsman", 'A', 500.0f, 500.0f);
	Object *ghost = v.unit("Unarmed", 'B', 420.0f, 500.0f);
	Object *other = v.unit("Unarmed", 'B', 420.0f, 540.0f);
	ghost->setName("Ghost");
	v.frames(1); // the partition takes the new objects in
	const std::string team = v.teamB()->getControllingPlayer()->getPlayerName() + "/" + v.teamB()->getName();

	ScriptActions::execute(e, act("NAMED_SET_REPULSOR", { sp(14, "Nobody"), ip(8, 1) }));
	CHECK(findClosestRepulsor(*man, 150.0f) == nullptr);
	ScriptActions::execute(e, act("NAMED_SET_REPULSOR", { sp(14, "Ghost"), ip(8, 1) }));
	CHECK(ghost->testStatus(OBJECT_STATUS_REPULSOR));
	CHECK_FALSE(other->testStatus(OBJECT_STATUS_REPULSOR));
	CHECK(findClosestRepulsor(*man, 150.0f) == ghost);
	ScriptActions::execute(e, act("NAMED_SET_REPULSOR", { sp(14, "Ghost"), ip(8, 0) }));
	CHECK_FALSE(ghost->testStatus(OBJECT_STATUS_REPULSOR));

	ScriptActions::execute(e, act("TEAM_SET_REPULSOR", { sp(3, team), ip(8, 1) }));
	CHECK(ghost->testStatus(OBJECT_STATUS_REPULSOR));
	CHECK(other->testStatus(OBJECT_STATUS_REPULSOR));
	CHECK_FALSE(man->testStatus(OBJECT_STATUS_REPULSOR));
	ScriptActions::execute(e, act("TEAM_SET_REPULSOR", { sp(3, team), ip(8, 0) }));
	CHECK_FALSE(other->testStatus(OBJECT_STATUS_REPULSOR));
	CHECK(e.stats().unportedActions.empty());
}
