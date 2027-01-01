// OpenBFME unit tests. GPL-3.0.
// RunOffMapBehavior, both editions: onObjectCreated RW 0x865321 / BFME2 0x862213, triggerFlee RW 0x86540A / BFME2 0x8622FC, the two states of the run
// (0x1E destroys, 0x37 kills) and Object::runOffMapOrDie RW 0x699282. The retail case SKIPs without the installs.

#include "doctest.h"

#include "CombatTestUtil.h"
#include "HudTestUtil.h"

#include "Common/ScoreKeeper.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameClient/MapChunks.h"
#include "GameEngineDevice/W3DDevice/GameClient/WorldHeightMap.h"
#include "GameLogic/AI/AIRunOffMapState.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Module/RunOffMapBehavior.h"
#include "GameLogic/Module/UnportedModule.h"

#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace
{
const unsigned kFleeOffMap = 0x32;    // OBJECT_STATUS_FLEE_OFF_MAP
const int kRunningOffMap = 0xFC;      // MODELCONDITION_RUNNING_OFF_MAP
const Coord3D kExit{ 400.0f, 300.0f, 0.0f };
const Coord3D kIsland{ 700.0f, 700.0f, 0.0f };

std::string runner(const std::string &name, const std::string &fields)
{
	return "Object " + name +
		"\n KindOf = CAVALRY SELECTABLE\n Body = ActiveBody BodyTag\n  MaxHealth = 100\n End\n"
		" Behavior = AIUpdateInterface AITag\n End\n"
		" Behavior = RunOffMapBehavior RunTag\n" + fields + " End\n"
		" Geometry = CYLINDER\n GeometryMajorRadius = 8\n GeometryMinorRadius = 8\n GeometryHeight = 20\n"
		" LocomotorSet\n  Locomotor = WalkerLoco\n  Condition = SET_NORMAL\n  Speed = 55\n End\nEnd\n";
}

MapObject waypoint(int id, const char *name, const Coord3D &at)
{
	MapObject o;
	o.m_objectName = "*Waypoints/Waypoint";
	o.m_location = at;
	o.m_properties.setInt("waypointID", id);
	o.m_properties.setAsciiString("waypointName", name);
	o.m_isWaypoint = true;
	return o;
}

struct RunWorld : combattest::CombatWorld
{
	WorldHeightMap heights;
	MapChunks chunks;
	TerrainLogic terrainLogic;

	explicit RunWorld(GameEdition edition = GameEdition::RotWK201)
	{
		logic->setEdition(edition);
		const std::string error = w.load(runner("TestFreeHorse", "") +
			runner("TestExitRunner", "  RunToLocation = X:11 Y:22\n  RequiresSpecificTrigger = Yes\n  RunOffMapWaypointName = TestExit\n  DieOnMap = Yes\n") +
			runner("TestIslandRunner", "  RequiresSpecificTrigger = Yes\n  RunOffMapWaypointName = TestIsland\n") +
			runner("TestAheadRunner", "  RequiresSpecificTrigger = Yes\n  RunOffMapWaypointName = NoSuchWaypoint\n"));
		REQUIRE_MESSAGE(error.empty(), error);
		const std::string plain = w.load("Object TestPlainUnit\n KindOf = CAVALRY SELECTABLE\n Body = ActiveBody BodyTag\n  MaxHealth = 100\n End\nEnd\n");
		REQUIRE_MESSAGE(plain.empty(), plain);
		heights.m_borderSize = 0;
		heights.m_width = heights.m_height = 100;
		heights.m_dataSize = 100 * 100;
		heights.m_data.assign((size_t)heights.m_dataSize, 0);
		heights.m_boundaries.push_back(ICoord2D{ 100, 100 });
		chunks.objects = { waypoint(1, "TestExit", kExit), waypoint(2, "TestIsland", kIsland) };
		terrainLogic.init(heights, chunks);
		logic->setTerrain(&terrainLogic);
		// a wall of cliff cells around TestIsland: no ground way in
		for (int i = 60; i <= 80; ++i)
		{
			for (int t = 0; t < 3; ++t)
			{
				terrain.cliff.insert({ i, 60 + t });
				terrain.cliff.insert({ i, 78 + t });
				terrain.cliff.insert({ 60 + t, i });
				terrain.cliff.insert({ 78 + t, i });
			}
		}
		buildMap();
	}
	~RunWorld() { logic->setTerrain(nullptr); }
	unsigned long long killsOf(const char *player) { return players.findPlayerWithName(player)->getScoreKeeper().counters().destroyedCalls; }
	static unsigned stateOf(Object *o) { return o->getAIUpdateInterface()->stateMachine().currentState()->id(); }
	static void hurt(Object &victim, Object &by)
	{
		DamageInfo d;
		d.m_input.m_sourceID = by.getID();
		d.m_input.m_amount = 1.0f;
		d.m_input.m_damageType = DAMAGE_SLASH;
		d.m_input.m_deathType = DEATH_NORMAL;
		victim.attemptDamage(d);
	}
	static RunOffMapBehavior &module(Object *o)
	{
		auto *m = dynamic_cast<RunOffMapBehavior *>(o->findModule("RunOffMapBehavior"));
		REQUIRE(m);
		return *m;
	}
	// runs until the object is gone or dead; its last living position in `last`
	int runToEnd(ObjectID id, Coord3D &last, int limit = 400)
	{
		for (int i = 0; i < limit; ++i)
		{
			Object *o = byId(id);
			if (!o || o->isEffectivelyDead())
			{
				return i;
			}
			last = *o->getPosition();
			frames(1);
		}
		return -1;
	}
};
} // namespace

TEST_CASE("run off map: without RequiresSpecificTrigger the unit runs from its creation, toward 500 ahead of the map's origin, and is destroyed there (both editions)")
{
	for (GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 })
	{
		CAPTURE((int)edition);
		RunWorld w(edition);
		Object *horse = w.unit("TestFreeHorse", 'A', 400, 100);
		const ObjectID id = horse->getID();
		CHECK(horse->testStatus(kFleeOffMap));
		CHECK(horse->testModelCondition(kRunningOffMap));
		CHECK(RunWorld::stateOf(horse) == AI_MOVE_AND_DELETE);
		CHECK(horse->getAIUpdateInterface()->stateMachine().isLocked());
		CHECK(horse->getAIUpdateInterface()->stateMachine().goalPosition().x == 500.0f);
		CHECK(horse->getAIUpdateInterface()->stateMachine().goalPosition().y == 0.0f);
		Coord3D last{ 0, 0, 0 };
		// pin: accuracy/attack-approach-move-ability: its order of frame 0 gets its path at once (RW 0x667F94's compare is unsigned: nothing waits in frames 0 and 1): 21 -> 19
		CHECK(w.runToEnd(id, last) == 19);
		CHECK(w.byId(id) == nullptr); // destroyed, not killed: no corpse
		CHECK(last.x == 500.0f);
		CHECK(last.y == 0.0f);
		CHECK(w.killsOf("Bob") == 0);
	}
}

TEST_CASE("run off map: a triggered unit waits, runs to its waypoint deaf to orders, and with DieOnMap dies there; its last attacker gets the kill")
{
	for (GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 })
	{
		CAPTURE((int)edition);
		RunWorld w(edition);
		Object *unit = w.unit("TestExitRunner", 'A', 300, 300);
		Object *enemy = w.unit("TestAheadRunner", 'B', 300, 500);
		const ObjectID id = unit->getID();
		w.frames(5);
		CHECK_FALSE(unit->testStatus(kFleeOffMap));
		CHECK(RunWorld::stateOf(unit) == AI_IDLE);
		RunWorld::hurt(*unit, *enemy);

		RunWorld::module(unit).triggerFlee();
		CHECK(unit->testStatus(kFleeOffMap));
		CHECK(unit->testModelCondition(kRunningOffMap));
		CHECK(RunWorld::stateOf(unit) == AI_MOVE_AND_DIE);
		w.frames(3);
		unit->getAIUpdateInterface()->aiMoveToPosition(Coord3D{ 100, 300, 0 }, CMD_FROM_PLAYER);
		CHECK(RunWorld::stateOf(unit) == AI_MOVE_AND_DIE);
		Coord3D last{ 0, 0, 0 };
		CHECK(w.runToEnd(id, last) == 13);
		CHECK(std::lround(last.x) == 399);
		CHECK(last.y == 300.0f);
		CHECK(w.killsOf("Bob") == 1);
	}
}

TEST_CASE("run off map: an unknown waypoint means 500 ahead of the unit's facing")
{
	RunWorld w;
	Object *unit = w.unit("TestAheadRunner", 'A', 300, 300);
	RunWorld::module(unit).triggerFlee();
	CHECK(RunWorld::stateOf(unit) == AI_MOVE_AND_DELETE);
	CHECK(unit->getAIUpdateInterface()->stateMachine().goalPosition().x == 800.0f);
	CHECK(unit->getAIUpdateInterface()->stateMachine().goalPosition().y == 300.0f);
}

TEST_CASE("run off map: with no way to the target the unit dies where it stands and its last attacker gets the kill")
{
	RunWorld w;
	Object *unit = w.unit("TestIslandRunner", 'A', 300, 300);
	Object *enemy = w.unit("TestAheadRunner", 'B', 300, 500);
	RunWorld::hurt(*unit, *enemy);
	RunWorld::module(unit).triggerFlee();
	CHECK(unit->isEffectivelyDead());
	CHECK_FALSE(unit->testStatus(kFleeOffMap));
	CHECK(w.killsOf("Bob") == 1);
}

TEST_CASE("run off map: runOffMapOrDie sends a unit with the module running and kills one without; the last attacker gets the kill either way")
{
	RunWorld w;
	Object *enemy = w.unit("TestAheadRunner", 'B', 300, 500);
	Object *runs = w.unit("TestExitRunner", 'A', 300, 300);
	RunWorld::hurt(*runs, *enemy);
	CHECK(RunOffMapBehavior::runOffMapOrDie(*runs));
	CHECK_FALSE(runs->isEffectivelyDead());
	CHECK(RunWorld::stateOf(runs) == AI_MOVE_AND_DIE);
	CHECK(w.killsOf("Bob") == 1);

	Object *dies = w.unit("TestPlainUnit", 'A', 300, 350);
	RunWorld::hurt(*dies, *enemy);
	CHECK_FALSE(RunOffMapBehavior::runOffMapOrDie(*dies));
	CHECK(dies->isEffectivelyDead());
	CHECK(w.killsOf("Bob") == 2);
}

TEST_CASE("run off map: runOffMapOrDie takes a horde's member out of the horde before it runs")
{
	RunWorld w;
	const std::string error = w.w.load("Object TestRunnerHorde\n KindOf = HORDE MELEE_HORDE LARGE_RECTANGLE_PATHFIND SELECTABLE\n"
		" Geometry = BOX\n GeometryMajorRadius = 30\n GeometryMinorRadius = 45\n GeometryHeight = 20\n"
		" Behavior = HordeAIUpdate AITag\n End\n"
		" Behavior = HordeContain ContainTag\n"
		"  RankInfo = RankNumber:1 UnitType:TestExitRunner Position:X:10 Y:0 Position:X:10 Y:20\n  InitialPayload = TestExitRunner 2\n End\n"
		" LocomotorSet\n  Locomotor = HordeLoco\n  Condition = SET_NORMAL\n  Speed = 50\n End\nEnd\n");
	REQUIRE_MESSAGE(error.empty(), error);
	Object *horde = w.unit("TestRunnerHorde", 'A', 300, 300);
	const std::vector<Object *> members = w.membersOf(horde);
	REQUIRE(members.size() == 2);
	CHECK(RunOffMapBehavior::runOffMapOrDie(*members[0]));
	CHECK(members[0]->getContainedBy() == nullptr);
	CHECK(RunWorld::stateOf(members[0]) == AI_MOVE_AND_DIE);
	CHECK(w.membersOf(horde) == std::vector<Object *>{ members[1] });
}

TEST_CASE("run off map: a game saved during the run loads to the same state and runs on exactly as the unsaved game")
{
	std::uint32_t running[2] = { 0, 0 }, ended[2] = { 0, 0 };
	for (bool saves : { false, true })
	{
		CAPTURE(saves);
		RunWorld w;
		const ObjectID horse = w.unit("TestFreeHorse", 'A', 400, 100)->getID();
		const ObjectID runs = w.unit("TestExitRunner", 'A', 300, 300)->getID();
		const ObjectID waits = w.unit("TestExitRunner", 'A', 300, 400)->getID();
		RunWorld::module(w.byId(runs)).triggerFlee();
		w.frames(8);
		if (saves)
		{
			const std::uint32_t hash = w.logic->computeStateHash();
			std::string error;
			std::vector<std::uint8_t> saved;
			REQUIRE_MESSAGE(w.logic->saveSnapshot(saved, &error), error);
			REQUIRE_MESSAGE(w.logic->loadSnapshot(saved, &error), error);
			CHECK(w.logic->computeStateHash() == hash);
			REQUIRE(w.byId(horse));
			REQUIRE(w.byId(runs));
			REQUIRE(w.byId(waits));
			CHECK(RunWorld::stateOf(w.byId(horse)) == AI_MOVE_AND_DELETE);
			CHECK(RunWorld::stateOf(w.byId(runs)) == AI_MOVE_AND_DIE);
			CHECK(RunWorld::stateOf(w.byId(waits)) == AI_IDLE);
			CHECK_FALSE(w.byId(waits)->testStatus(kFleeOffMap));
		}
		w.frames(3);
		CHECK_FALSE(w.byId(runs)->isEffectivelyDead());
		running[saves] = w.logic->computeStateHash();
		w.frames(30);
		ended[saves] = w.logic->computeStateHash();
		CHECK(w.byId(horse) == nullptr);
		CHECK(w.byId(runs)->isEffectivelyDead());
	}
	CHECK(running[1] == running[0]);
	CHECK(ended[1] == ended[0]);
}

TEST_CASE("run off map: xfer is the unported shell's block, so older saves load; a later version is refused")
{
	RunWorld w;
	Object *unit = w.unit("TestExitRunner", 'A', 300, 300);
	RunOffMapBehavior &m = RunWorld::module(unit);
	UnportedBehaviorModule shell(unit, nullptr, 0);
	XferSave old, now;
	shell.xfer(old);
	m.xfer(now);
	REQUIRE_FALSE(now.data().empty());
	CHECK(now.data() == old.data());
	XferLoad load(old.data());
	m.xfer(load);
	CHECK(load.atEnd());
	std::vector<std::uint8_t> later = now.data();
	later.front() = 2;
	XferLoad laterLoad(later);
	CHECK_THROWS_AS(m.xfer(laterLoad), XferException);
}

TEST_CASE("run off map: the four fields parse (RunToLocation is a Coord2D: RW 0x42F298)")
{
	RunWorld w;
	const auto *d = dynamic_cast<const RunOffMapBehaviorModuleData *>(RunWorld::module(w.unit("TestExitRunner", 'A', 300, 300)).getModuleData());
	REQUIRE(d);
	CHECK(d->m_runToLocation.x == 11.0f);
	CHECK(d->m_runToLocation.y == 22.0f);
	CHECK(d->m_requiresSpecificTrigger);
	CHECK(d->m_runOffMapWaypointName == "TestExit");
	CHECK(d->m_dieOnMap);
}

// mumakil.ini, goodfactionsubobjects.ini
TEST_CASE("run off map retail: the mumakil waits for a trigger to die at MumakilExit, the riderless horses run at once")
{
	if (!hudtest::haveWorld("run off map retail"))
	{
		return;
	}
	const auto context = hudtest::shared().world->enterContext();
	const auto dataOf = [](const char *name) -> const RunOffMapBehaviorModuleData * {
		const ThingTemplate *t = hudtest::shared().world->things().findTemplate(name);
		REQUIRE(t);
		for (const ThingTemplate::Nugget &n : t->getFinalOverride()->behaviorModules().nuggets())
		{
			if (n.name == "RunOffMapBehavior")
			{
				return dynamic_cast<const RunOffMapBehaviorModuleData *>(n.data.get());
			}
		}
		return nullptr;
	};
	const RunOffMapBehaviorModuleData *mumakil = dataOf("MordorMumakil");
	REQUIRE(mumakil);
	CHECK(mumakil->m_requiresSpecificTrigger);
	CHECK(mumakil->m_runOffMapWaypointName == "MumakilExit");
	CHECK(mumakil->m_dieOnMap);
	for (const char *name : { "GondorCavalryRiderless", "TheodenCavalryRiderless" })
	{
		CAPTURE(name);
		const RunOffMapBehaviorModuleData *horse = dataOf(name);
		REQUIRE(horse);
		CHECK_FALSE(horse->m_requiresSpecificTrigger);
		CHECK(horse->m_runOffMapWaypointName.empty());
		CHECK_FALSE(horse->m_dieOnMap);
	}
}
