// OpenBFME. GPL-3.0.
// Construction, builders and repair orders against both binaries (RotWK 2.01 "RW 0x", BFME2 1.06 "BFME2 0x"; caveat S-001): who may repair what
// (ActionManager::canRepairObject RW 0x82D7F2), the update of a build plot (RW 0x8584DB), the structure a plot or a castle makes (RW 0x858701), the builder of an
// unfinished structure (RW 0x857DEA), the bored builder of an AI player (RW 0x88E17F), the base builder's request (RW 0x97DCC4, 0x96190B), the exit of a produced
// unit (RW 0x8A4156, 0x8A3C4A) and the toppling arithmetic (RW 0x8A92EA, 0x8A950A, 0x8A96A0). Synthetic INI only: no retail data.
#include "doctest.h"

#include "CombatTestUtil.h"
#include "ProdTestUtil.h"

#include "Common/Player.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameClient/ControlBarCommands.h"
#include "GameLogic/ActionManager.h"
#include "GameLogic/Combat/CombatQueries.h"
#include "GameLogic/Construction.h"
#include "GameLogic/Damage.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/Module/CastleModules.h"
#include "GameLogic/Module/ConstructionModules.h"
#include "GameLogic/Module/DozerAIUpdate.h"
#include "GameLogic/Module/HordeWorkerAIUpdate.h"
#include "GameLogic/Module/QueueProductionExitUpdate.h"
#include "GameLogic/Module/StructureToppleUpdate.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SkirmishAI/AIBaseBuilder.h"
#include "GameLogic/SkirmishAI/SkirmishAIData.h"
#include "GameLogic/SkirmishAI/SkirmishAIManager.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace
{
const char kParityObjects[] =
	"Object CdpWorker\n"
	"  KindOf = INFANTRY SELECTABLE DOZER\n"
	"  VisionRange = 300\n"
	"  CommandSet = CdpWorkerSet\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 8\n"
	"  GeometryMinorRadius = 8\n"
	"  GeometryHeight = 20\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 200\n"
	"  End\n"
	"  Behavior = DozerAIUpdate ModuleTag_AI\n"
	"    RepairHealthPercentPerSecond = 10%\n"
	"    BoredTime = 1000\n"
	"    BoredRange = 150\n"
	"  End\n"
	"  LocomotorSet\n"
	"    Locomotor = WalkerLoco\n"
	"    Condition = SET_NORMAL\n"
	"    Speed = 55\n"
	"  End\n"
	"End\n"
	"Object MordorWorker\n"
	"  KindOf = INFANTRY SELECTABLE DOZER\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 8\n"
	"  GeometryMinorRadius = 8\n"
	"  GeometryHeight = 20\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 200\n"
	"  End\n"
	"End\n"
	"Object CdpHouse\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE\n"
	"  BuildCost = 100\n"
	"  BuildTime = 2.0\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 20\n"
	"  GeometryMinorRadius = 20\n"
	"  GeometryHeight = 20\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 400\n"
	"  End\n"
	"  Behavior = KeepObjectDie ModuleTag_Keep\n"
	"  End\n"
	"End\n"
	"ChildObject CdpRuin CdpHouse\n"
	"  KeepSelectableWhenDead = Yes\n"
	"End\n"
	"ChildObject CdpBridge CdpHouse\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE BRIDGE\n"
	"End\n"
	"ChildObject CdpBridgeTower CdpHouse\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE BRIDGE_TOWER\n"
	"End\n"
	"ChildObject CdpHole CdpHouse\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE REBUILD_HOLE\n"
	"End\n"
	"ChildObject CdpWallUpgrade CdpHouse\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE WALL_UPGRADE\n"
	"End\n"
	"ChildObject CdpCart CdpHouse\n"
	"  KindOf = SELECTABLE IMMOBILE\n"
	"End\n"
	"ChildObject CdpSelfBuilt CdpHouse\n"
	"  Behavior = GettingBuiltBehavior ModuleTag_GB\n"
	"    SpawnTimer = -1\n"
	"  End\n"
	"End\n"
	"ChildObject CdpWorkerBuilt CdpHouse\n"
	"  Behavior = GettingBuiltBehavior ModuleTag_GB\n"
	"    WorkerName = CdpWorker\n"
	"    SpawnTimer = -1\n"
	"  End\n"
	"End\n"
	"Object CdpGlow\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 20\n"
	"  GeometryMinorRadius = 20\n"
	"  GeometryHeight = 20\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 400\n"
	"  End\n"
	"  Behavior = BuildingBehavior ModuleTag_Building\n"
	"  End\n"
	"End\n"
	// plots, the structures that stand on them and a castle
	"Object CdpPlot\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE BASE_FOUNDATION\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 30\n"
	"  GeometryMinorRadius = 30\n"
	"  GeometryHeight = 10\n"
	"  Behavior = FoundationAIUpdate ModuleTag_FA\n"
	"  End\n"
	"  Behavior = CastleMemberBehavior ModuleTag_CM\n"
	"  End\n"
	"End\n"
	"ChildObject CdpDefencePlot CdpPlot\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE BASE_DEFENSE_FOUNDATION\n"
	"End\n"
	"Object CdpHall\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE NEED_BASE_FOUNDATION\n"
	"  BuildCost = 300\n"
	"  BuildTime = 20.0\n"
	"  PlacementViewAngle = 30\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 20\n"
	"  GeometryMinorRadius = 20\n"
	"  GeometryHeight = 20\n"
	"  Behavior = GettingBuiltBehavior ModuleTag_GB\n"
	"    WorkerName = CdpWorker\n"
	"    SpawnTimer = -1\n"
	"  End\n"
	"  Behavior = CastleMemberBehavior ModuleTag_CM\n"
	"  End\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 1000\n"
	"  End\n"
	"  Behavior = DestroyDie ModuleTag_Destroy\n"
	"  End\n"
	"End\n"
	"ChildObject CdpTurret CdpHall\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE NEED_BASE_FOUNDATION FS_BASE_DEFENSE\n"
	"End\n"
	"ChildObject CdpOutward CdpHall\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE NEED_BASE_FOUNDATION FACE_AWAY_FROM_CASTLE_KEEP\n"
	"End\n"
	"Object CdpKeep\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE CASTLE_KEEP\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 10\n"
	"  GeometryMinorRadius = 10\n"
	"  GeometryHeight = 20\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 1000\n"
	"  End\n"
	"  Behavior = CastleMemberBehavior ModuleTag_CM\n"
	"  End\n"
	"End\n"
	"Object CdpCastle\n"
	"  KindOf = STRUCTURE IMMOBILE BASE_FOUNDATION CASTLE_CENTER\n"
	"  Behavior = CastleBehavior ModuleTag_castle\n"
	"    CastleToUnpackForFaction = Alpha Base_Cdp\n"
	"    FilterValidOwnedEntries = ANY +STRUCTURE\n"
	"    InstantUnpack = Yes\n"
	"  End\n"
	"End\n"
	"Object CdpFixedCastle\n"
	"  KindOf = STRUCTURE IMMOBILE BASE_FOUNDATION CASTLE_CENTER\n"
	"  Behavior = CastleBehavior ModuleTag_castle\n"
	"    CastleToUnpackForFaction = Alpha Base_Cdp\n"
	"    FilterValidOwnedEntries = ANY +STRUCTURE\n"
	"    InstantUnpack = Yes\n"
	"    DisableStructureRotation = Yes\n"
	"  End\n"
	"End\n"
	// a lair that rebuilds itself unless a structure is near
	"Object CdpLair\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE\n"
	"  BuildCost = 100\n"
	"  BuildTime = 10.0\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 10\n"
	"  GeometryMinorRadius = 10\n"
	"  GeometryHeight = 10\n"
	"  Behavior = GettingBuiltBehavior ModuleTag_GB\n"
	"    RebuildWhenDead = Yes\n"
	"    UseSpawnTimerWithoutWorker = Yes\n"
	"    SpawnTimer = 3\n"
	"    DisallowRebuildFilter = ANY +STRUCTURE\n"
	"    DisallowRebuildRange = 100\n"
	"  End\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 500\n"
	"  End\n"
	"  Behavior = KeepObjectDie ModuleTag_Keep\n"
	"  End\n"
	"End\n"
	// the exit of a barracks, off the cell grid
	"Object CdpBarracks\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 10\n"
	"  GeometryMinorRadius = 10\n"
	"  GeometryHeight = 10\n"
	"  Behavior = QueueProductionExitUpdate ModuleTag_Q\n"
	"    UnitCreatePoint = X:0.0 Y:0.0 Z:0.0\n"
	"    NaturalRallyPoint = X:60.0 Y:0.0 Z:0.0\n"
	"    ExitDelay = 400\n"
	"    UseReturnToFormation = No\n"
	"  End\n"
	"End\n"
	// a tower that falls where it looks
	"Object CdpTower\n"
	"  KindOf = STRUCTURE IMMOBILE SELECTABLE\n"
	"  Geometry = BOX\n"
	"  GeometryMajorRadius = 17\n"
	"  GeometryMinorRadius = 13\n"
	"  GeometryHeight = 97\n"
	"  Body = StructureBody ModuleTag_Body\n"
	"    MaxHealth = 1000\n"
	"  End\n"
	"  Behavior = StructureToppleUpdate ModuleTag_Topple\n"
	"    MinToppleDelay = 50\n"
	"    MaxToppleDelay = 50\n"
	"    MinToppleBurstDelay = 1500\n"
	"    MaxToppleBurstDelay = 2500\n"
	"    StructuralIntegrity = 0.75\n"
	"    StructuralDecay = 0.9\n"
	"    ToppleAccelerationFactor = 0.25\n"
	"    CrushingWeaponName = CdpCrush\n"
	"    CrushingFX = FX_CdpCrush\n"
	"    ForceToppleAngle = 0\n"
	"  End\n"
	"End\n"
	"Object CdpWorkerHorde\n"
	"  KindOf = HORDE MELEE_HORDE SELECTABLE DOZER\n"
	"  Geometry = BOX\n"
	"  GeometryMajorRadius = 20\n"
	"  GeometryMinorRadius = 20\n"
	"  GeometryHeight = 20\n"
	"  Body = ImmortalBody ModuleTag_Body\n"
	"    MaxHealth = 1\n"
	"  End\n"
	"  Behavior = HordeWorkerAIUpdate ModuleTag_AI\n"
	"  End\n"
	"  Behavior = HordeContain ModuleTag_Contain\n"
	"    RankInfo = RankNumber:1 UnitType:CdpWorker Position:X:20 Y:0 Position:X:20 Y:20 Position:X:20 Y:-20\n"
	"    InitialPayload = CdpWorker 3\n"
	"  End\n"
	"  LocomotorSet\n"
	"    Locomotor = HordeLoco\n"
	"    Condition = SET_NORMAL\n"
	"    Speed = 50\n"
	"  End\n"
	"End\n";

const char kParityWeapons[] =
	"Weapon CdpCrush\n"
	"  RadiusDamageAffects = ALLIES ENEMIES NEUTRALS\n"
	"  DamageNugget\n"
	"    Damage = 1\n"
	"    Radius = 5.0\n"
	"    DamageType = PIERCE\n"
	"    DeathType = NORMAL\n"
	"  End\n"
	"End\n";

const char kParityCommands[] =
	"CommandButton Command_CdpHouse\n  Command = DOZER_CONSTRUCT\n  Object = CdpHouse\nEnd\n"
	"CommandSet CdpWorkerSet\n  1 = Command_CdpHouse\nEnd\n";

struct ParityWorld : combattest::CombatWorld
{
	CommandStore buttons;
	CommandStore *savedButtons;
	SkirmishAIStore aiStore{ w.keys };

	explicit ParityWorld(bool bfme1 = false)
		: combattest::CombatWorld("", 100, bfme1)
		, savedButtons(TheCommandStore)
	{
		TheCommandStore = &buttons;
		buttons.setThingFactory(&w.things);
		w.fx.env.blocks.registerBlock("CommandButton", [](INI *ini) { CommandStore::parseCommandButtonDefinitionGlobal(ini); });
		w.fx.env.blocks.registerBlock("CommandSet", [](INI *ini) { CommandStore::parseCommandSetDefinitionGlobal(ini); });
		for (const char *text : { kParityWeapons, kParityObjects, kParityCommands })
		{
			const std::string err = w.load(text, INI_LOAD_OVERWRITE, "parity.ini");
			REQUIRE_MESSAGE(err.empty(), err);
		}
		logic->productionSettings() = prodtest::defaultSettings();
		logic->settings().buildRulesLoaded = true;
		logic->partition().setRegion(0.0f, 0.0f, 1000.0f, 1000.0f); // the terrain's extent (RW 0x62FCCD)
		combat().setAutoAcquireEnabled(false);
		CastleTemplate layout;
		layout.name = "Base_Cdp";
		layout.version = 5;
		layout.entries.push_back({ "", "CdpKeep", 0.0f, 80.0f, 0.0f, 0.0f, 40, 1 }); // not where the castle's centre is
		layout.entries.push_back({ "", "CdpPlot", 100.0f, 0.0f, 0.0f, 0.0f, 40, 1 });
		layout.entries.push_back({ "", "CdpHall", -100.0f, 0.0f, 0.0f, 1.0f, 40, 1 });
		logic->castleTemplates().add(layout);
		frames(3); // a task ordered on frame 0 has no "most recent" order frame (RW 0x88BE47)
	}
	~ParityWorld()
	{
		logic->reset();
		logic->skirmishAI().setStore(nullptr);
		TheCommandStore = savedButtons;
	}
	void ally()
	{
		playerOf('A')->setPlayerRelationship(playerOf('B'), ALLIES);
		playerOf('B')->setPlayerRelationship(playerOf('A'), ALLIES);
	}
	static void hit(Object &o, float amount)
	{
		DamageInfo info;
		info.m_input.m_damageType = DAMAGE_UNRESISTABLE;
		info.m_input.m_amount = amount;
		info.m_input.m_sourceID = 0;
		o.attemptDamage(info);
	}
	Object *damaged(const char *name, char side, float x, float y)
	{
		Object *o = unit(name, side, x, y);
		REQUIRE(o != nullptr);
		hit(*o, 200.0f);
		REQUIRE(health(o) == 200.0f);
		return o;
	}
	static DozerAIUpdate &dozer(Object *o)
	{
		DozerAIUpdate *d = dynamic_cast<DozerAIUpdate *>(o->getAIUpdateInterface());
		REQUIRE(d != nullptr);
		return *d;
	}
	template <class T> static T &module(Object *o, const char *name)
	{
		T *m = dynamic_cast<T *>(o->findModule(name));
		REQUIRE(m != nullptr);
		return *m;
	}
	static CastleMemberBehavior &member(Object *o) { return module<CastleMemberBehavior>(o, "CastleMemberBehavior"); }
	static FoundationAIUpdate &foundation(Object *o) { return module<FoundationAIUpdate>(o, "FoundationAIUpdate"); }
	// every living object of a template, in the logic's list order
	std::vector<Object *> all(const char *name)
	{
		std::vector<Object *> out;
		for (Object *o = logic->getFirstObject(); o; o = o->getNextObject())
		{
			if (o->getTemplate()->getName() == name)
			{
				out.push_back(o);
			}
		}
		return out;
	}
	// Alice's castle, unpacked by its own update
	Object *castle(const char *name, float x, float y, float angle = 0.0f)
	{
		Object *c = spawn(name, x, y, angle, teamA());
		REQUIRE(c != nullptr);
		c->friend_onBuildComplete();
		CastleBehavior &cb = module<CastleBehavior>(c, "CastleBehavior");
		runUntil([&] { return cb.state() == CastleBehavior::STATE_UNPACKED; }, 20);
		REQUIRE(cb.state() == CastleBehavior::STATE_UNPACKED);
		INFO(cb.lastError());
		REQUIRE(cb.ownedObjects().size() == 3);
		return c;
	}
	// Bob becomes a skirmish AI with no army: its builder only works off the requests a test gives it
	AISkirmishPlayer &computer()
	{
		INIEnvironment env;
		aiStore.registerBlocks(env.blocks);
		INI ini(env);
		const std::string text = "SkirmishAIData\nEnd\n";
		ini.loadMemory("skirmishaidata.ini", std::vector<std::uint8_t>(text.begin(), text.end()), INI_LOAD_OVERWRITE);
		logic->skirmishAI().setStore(&aiStore);
		Player *bob = playerOf('B');
		bob->setPlayerType(PLAYER_COMPUTER, true);
		bob->setSkirmishDifficulty(0);
		REQUIRE(logic->skirmishAI().newGame(true) == 1);
		AISkirmishPlayer *ai = logic->skirmishAI().findAI(bob->getPlayerIndex());
		REQUIRE(ai != nullptr);
		return *ai;
	}
};

unsigned statusOf(const char *name)
{
	const int i = ObjectTemplateInfoBuilder::objectStatusIndex(name);
	REQUIRE(i != -1);
	return (unsigned)i;
}
int conditionOf(const char *name) { return Construction::modelConditionIndex(name); }
} // namespace

// ---- RW 0x82D7F2 / BFME2 0x81CE99 -----------------------------------------------------------------------------------------------------------------------------------------
TEST_CASE("repair parity: canRepairObject asks retail's questions, and an ally's structure passes them (RW 0x82D7F2 / BFME2 0x81CE99)")
{
	ParityWorld w;
	Object *worker = w.unit("CdpWorker", 'A', 300, 300);
	const auto can = [&](const Object *who, const Object *what) { return ActionManager::canRepairObject(who, what, CMD_FROM_PLAYER); };
	Object *house = w.damaged("CdpHouse", 'A', 500, 300);
	CHECK(can(worker, house));
	CHECK_FALSE(can(nullptr, house));
	CHECK_FALSE(can(worker, nullptr));
	CHECK_FALSE(can(w.unit("MordorWorker", 'A', 300, 340), house)); // by its template's name (RW 0xC523D0)
	CHECK_FALSE(can(w.unit("Dummy", 'A', 300, 380), house));        // no DOZER

	// the relationship, not the owner
	Object *theirs = w.damaged("CdpHouse", 'B', 500, 400);
	w.playerOf('A')->setPlayerRelationship(w.playerOf('B'), ENEMIES);
	CHECK_FALSE(can(worker, theirs));
	w.playerOf('A')->setPlayerRelationship(w.playerOf('B'), NEUTRAL);
	CHECK_FALSE(can(worker, theirs));
	w.ally();
	CHECK(can(worker, theirs));

	// the kinds that are never repaired
	CHECK_FALSE(can(worker, w.damaged("CdpBridge", 'A', 600, 300)));
	CHECK_FALSE(can(worker, w.damaged("CdpBridgeTower", 'A', 600, 360)));
	CHECK_FALSE(can(worker, w.damaged("CdpHole", 'A', 600, 420)));
	CHECK_FALSE(can(worker, w.damaged("CdpWallUpgrade", 'A', 600, 480)));
	CHECK_FALSE(can(worker, w.damaged("CdpCart", 'A', 600, 540))); // no STRUCTURE

	// a whole structure; one under construction; a builder under construction
	CHECK_FALSE(can(worker, w.unit("CdpHouse", 'A', 700, 300)));
	house->setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, true);
	CHECK_FALSE(can(worker, house));
	house->setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, false);
	worker->setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, true);
	CHECK_FALSE(can(worker, house));
	worker->setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, false);
	CHECK(can(worker, house));

	// a dead one only with KeepSelectableWhenDead
	Object *dead = w.damaged("CdpHouse", 'A', 700, 400);
	dead->friend_setEffectivelyDead(true);
	CHECK_FALSE(can(worker, dead));
	Object *ruin = w.damaged("CdpRuin", 'A', 700, 460);
	ruin->friend_setEffectivelyDead(true);
	CHECK(can(worker, ruin));

	// a structure that builds itself repairs itself (RW 0x8564F6)
	CHECK_FALSE(can(worker, w.damaged("CdpSelfBuilt", 'A', 800, 300)));
	CHECK(can(worker, w.damaged("CdpWorkerBuilt", 'A', 800, 360)));

	// a builder inside something
	worker->friend_setContainedBy(theirs);
	CHECK_FALSE(can(worker, house));
	worker->friend_setContainedBy(nullptr);

	// one healer at a time, while its claim of 7 frames runs (RW 0x68B8D3)
	Object *other = w.unit("CdpWorker", 'A', 340, 340);
	REQUIRE(house->attemptHealingFromSoleBenefactor(0.0f, other, 7));
	const UnsignedInt expires = house->soleHealingBenefactorExpiry();
	CHECK_FALSE(can(worker, house));
	CHECK(can(other, house));
	while (w.logic->getFrame() < expires)
	{
		w.frames(1);
	}
	CHECK_FALSE(can(worker, house)); // the claim's last frame
	w.frames(1);
	CHECK(can(worker, house));
}

TEST_CASE("repair parity: the builder's repair order follows canRepairObject (RW 0x88E552, 0x88BD8D / BFME2 0x88B00E, 0x888AC9)")
{
	ParityWorld w;
	w.ally();
	Object *worker = w.unit("CdpWorker", 'A', 300, 300);
	DozerAIUpdate &d = w.dozer(worker);

	CHECK_FALSE(d.repair(*w.unit("CdpHouse", 'A', 500, 500))); // nothing to repair
	CHECK(d.taskTarget() == INVALID_ID);

	Object *theirs = w.damaged("CdpHouse", 'B', 600, 300);
	CHECK(d.repair(*theirs)); // an ally's
	w.frames(2);
	CHECK(d.getCurrentTask() == DozerAIUpdate::DOZER_TASK_REPAIR);
	CHECK(d.getTaskTarget(DozerAIUpdate::DOZER_TASK_REPAIR) == theirs->getID());
	CHECK_FALSE(d.repair(*theirs)); // slot 0x50, RW 0x88CB8A: it repairs that one already
	CHECK(d.getCurrentTask() == DozerAIUpdate::DOZER_TASK_REPAIR);
	CHECK(d.getTaskTarget(DozerAIUpdate::DOZER_TASK_REPAIR) == theirs->getID());

	// RW 0x88CB41 .. 0x88CB73: the running task ends on the frame the repair is no longer allowed: another healed it meanwhile
	ActiveBody &body = dynamic_cast<ActiveBody &>(*theirs->getBodyModule());
	REQUIRE(d.taskWorkFrames() == 0u);
	body.internalChangeHealth(200.0f);
	w.frames(1);
	CHECK(d.getCurrentTask() == -1);
	CHECK(d.taskTarget() == INVALID_ID);

	// and when its owner is no ally any more
	w.hit(*theirs, 200.0f);
	CHECK(d.repair(*theirs));
	w.frames(2);
	REQUIRE(d.getCurrentTask() == DozerAIUpdate::DOZER_TASK_REPAIR);
	w.playerOf('A')->setPlayerRelationship(w.playerOf('B'), ENEMIES);
	w.frames(1);
	CHECK(d.taskTarget() == INVALID_ID);
}

TEST_CASE("repair parity: a battalion of workers repairs an ally's structure (RW 0x89E990 -> 0x82D7F2)")
{
	ParityWorld w;
	w.ally();
	Object *horde = w.unit("CdpWorkerHorde", 'A', 300, 300);
	w.frames(5);
	REQUIRE(w.membersOf(horde).size() == 3u);
	Object *theirs = w.damaged("CdpHouse", 'B', 420, 300);
	HordeWorkerAIUpdate *ai = dynamic_cast<HordeWorkerAIUpdate *>(horde->getAIUpdateInterface());
	REQUIRE(ai != nullptr);
	CHECK(ai->aiRepair(*theirs, CMD_FROM_PLAYER));
	w.runUntil([&] { return w.health(theirs) > 200.0f; }, 300);
	CHECK(w.health(theirs) > 200.0f); // tolerance: only that the members' work arrives; its rate is the dozer's own test
	w.runUntil([&] { return w.health(theirs) == 400.0f; }, 600);
	CHECK(w.health(theirs) == 400.0f);
}

// ---- RW 0x858217, 0x8584DB, 0x8583E3 / BFME2 0x8551B3, 0x855477, 0x85537F ----------------------------------------------------------------------------------------------
TEST_CASE("construction parity: a build plot is updated every frame from the frame after its creation (RW 0x85826C, 0x8584DB / BFME2 0x855477)")
{
	ParityWorld w;
	Object *plot = w.spawn("CdpPlot", 300, 300, 0.0f, w.teamA());
	FoundationAIUpdate &f = w.foundation(plot);
	CHECK(f.friend_getNextCallFrame() == w.logic->getFrame() + 1u);
	for (int i = 0; i < 5; ++i)
	{
		w.frames(1);
		CHECK(f.friend_getNextCallFrame() == w.logic->getFrame() + 1u);
	}
}

TEST_CASE("construction parity: the first update of a plot adopts the structure standing on it, a defence plot only a base defence (RW 0x8583E3 / BFME2 0x85537F)")
{
	ParityWorld w;
	const auto occupantOf = [&](const char *plotName, const char *structureName, float x, float y, float offset) {
		Object *structure = structureName ? w.spawn(structureName, x + offset, y, 0.0f, w.teamA()) : nullptr;
		Object *plot = w.spawn(plotName, x, y, 0.0f, w.teamA());
		w.frames(1);
		const ObjectID id = w.member(plot).occupantId();
		if (structure)
		{
			CHECK(structure->getProducerID() == (id == structure->getID() ? plot->getID() : (ObjectID)INVALID_ID));
			CHECK((id == structure->getID() || id == INVALID_ID));
		}
		return id != INVALID_ID;
	};
	CHECK(occupantOf("CdpPlot", "CdpHall", 200, 200, 0.0f));
	CHECK(occupantOf("CdpPlot", "CdpHall", 200, 400, 45.0f));       // the footprints (30 and 20) still overlap
	CHECK_FALSE(occupantOf("CdpPlot", "CdpHall", 200, 600, 52.0f)); // they do not
	CHECK_FALSE(occupantOf("CdpPlot", "CdpHouse", 400, 200, 0.0f)); // no NEED_BASE_FOUNDATION
	CHECK_FALSE(occupantOf("CdpPlot", "CdpTurret", 400, 400, 0.0f));
	CHECK(occupantOf("CdpDefencePlot", "CdpTurret", 400, 600, 0.0f));
	CHECK_FALSE(occupantOf("CdpDefencePlot", "CdpHall", 600, 200, 0.0f));

	// only the first update looks
	Object *plot = w.spawn("CdpPlot", 600, 400, 0.0f, w.teamA());
	w.frames(1);
	w.spawn("CdpHall", 600, 400, 0.0f, w.teamA());
	w.frames(3);
	CHECK(w.member(plot).occupantId() == INVALID_ID);
}

TEST_CASE("construction parity: a plot takes its castle's keep on its first update and forgets an occupant that is gone (RW 0x858543, 0x8585EC / BFME2 0x855477)")
{
	ParityWorld w;
	Object *castle = w.castle("CdpCastle", 400, 400);
	const CastleBehavior &cb = w.module<CastleBehavior>(castle, "CastleBehavior");
	REQUIRE(cb.keepId() != INVALID_ID);
	Object *plot = w.spawn("CdpPlot", 700, 700, 0.0f, w.teamA());
	w.member(plot).setCastleId(castle->getID());
	REQUIRE(w.member(plot).keepId() == INVALID_ID);
	w.frames(1);
	CHECK(w.member(plot).keepId() == cb.keepId());

	Object *occupant = w.spawn("CdpHouse", 800, 800, 0.0f, w.teamA());
	w.member(plot).setOccupantId(occupant->getID());
	w.frames(2);
	CHECK(w.member(plot).occupantId() == occupant->getID());
	w.logic->destroyObject(occupant);
	w.frames(2);
	CHECK(w.member(plot).occupantId() == INVALID_ID);
}

TEST_CASE("construction parity: whether a plot's first update is still to come is hashed and saved (version 2); a version 1 save has none to come")
{
	ParityWorld w;
	Object *plot = w.spawn("CdpPlot", 300, 300, 0.0f, w.teamA());
	FoundationAIUpdate &f = w.foundation(plot);
	const auto hash = [&] {
		StateHasher h;
		f.crc(h);
		return h.value();
	};
	const auto save = [&] {
		XferSave s;
		f.xfer(s);
		return s.data();
	};
	const auto load = [&](const std::vector<std::uint8_t> &bytes) {
		XferLoad l(bytes);
		f.xfer(l);
	};
	const std::vector<std::uint8_t> fresh = save();
	const std::uint32_t freshHash = hash();
	REQUIRE(fresh.size() == 10u);
	CHECK(fresh.front() == 2); // the version byte
	CHECK(fresh.back() == 1);  // the flag
	std::vector<std::uint8_t> done = fresh;
	done.back() = 0;
	load(done);
	CHECK(save() == done);
	CHECK(hash() != freshHash);
	load(fresh);
	CHECK(save() == fresh);
	CHECK(hash() == freshHash);
	// version 1: the same bytes without the flag
	std::vector<std::uint8_t> old = fresh;
	old.front() = 1;
	old.pop_back();
	load(old);
	CHECK(save() == done);
	// and the plot of such a save adopts nothing
	w.spawn("CdpHall", 300, 300, 0.0f, w.teamA());
	w.frames(2);
	CHECK(w.member(plot).occupantId() == INVALID_ID);
}

TEST_CASE("construction parity: BuildingBehavior stays in the update list until its structure is dead and no phantom (RW 0x8592BE, 0x85935C / BFME2 0x8562F8)")
{
	ParityWorld w;
	Object *o = w.spawn("CdpGlow", 300, 300, 0.0f, w.teamA());
	BuildingBehavior &b = w.module<BuildingBehavior>(o, "BuildingBehavior");
	CHECK(b.friend_getNextCallFrame() == w.logic->getFrame() + 1u);
	w.frames(3);
	CHECK(b.friend_getNextCallFrame() == w.logic->getFrame() + 1u);
	o->setStatus(statusOf("PHANTOM_STRUCTURE"), true);
	o->friend_setEffectivelyDead(true);
	w.frames(2);
	CHECK(b.friend_getNextCallFrame() == w.logic->getFrame() + 1u);
	o->setStatus(statusOf("PHANTOM_STRUCTURE"), false);
	w.frames(1);
	CHECK(b.friend_getNextCallFrame() == (UnsignedInt)UPDATE_SLEEP_FOREVER);
}

TEST_CASE("construction parity: a castle polls once a second from its creation; its completion does not move the poll (RW 0x79AA32, 0x798238)")
{
	ParityWorld w;
	Object *c = w.spawn("CdpCastle", 400, 400, 0.0f, w.teamA());
	CastleBehavior &cb = w.module<CastleBehavior>(c, "CastleBehavior");
	const UnsignedInt made = w.logic->getFrame();
	CHECK(cb.friend_getNextCallFrame() == made + 1u);
	w.frames(1);
	CHECK(cb.friend_getNextCallFrame() == made + 6u);
	w.frames(2);
	c->friend_onBuildComplete();
	CHECK(cb.friend_getNextCallFrame() == made + 6u);
	w.frames(2);
	CHECK(cb.state() == CastleBehavior::STATE_IDLE);
	w.frames(1);
	CHECK(w.logic->getFrame() == made + 6u);
	CHECK(cb.state() == CastleBehavior::STATE_UNPACKED);

	// a module that still sleeps (loaded from an older save) is woken by the completion
	Object *late = w.spawn("CdpCastle", 700, 700, 0.0f, w.teamA());
	CastleBehavior &sleeping = w.module<CastleBehavior>(late, "CastleBehavior");
	sleeping.wakeFromInterface(UPDATE_SLEEP_FOREVER);
	REQUIRE(sleeping.friend_getNextCallFrame() == (UnsignedInt)UPDATE_SLEEP_FOREVER);
	late->friend_onBuildComplete();
	CHECK(sleeping.friend_getNextCallFrame() == w.logic->getFrame() + 1u);
}

// ---- RW 0x858701 / BFME2 0x85569D ---------------------------------------------------------------------------------------------------------------------------------------
TEST_CASE("construction parity: a plot's structure gets the plot's keep, castle and upgrades (RW 0x858ADF, 0x858AE5, 0x858B67 / BFME2 0x855A7B, 0x855A81)")
{
	ParityWorld w;
	Object *castle = w.castle("CdpCastle", 400, 400);
	CastleBehavior &cb = w.module<CastleBehavior>(castle, "CastleBehavior");
	REQUIRE(cb.foundations().size() == 1u);
	Object *plot = w.byId(cb.foundations()[0]);
	REQUIRE(plot != nullptr);
	REQUIRE(w.member(plot).keepId() == cb.keepId());
	UpgradeMaskType mask;
	mask.set(5);
	plot->friend_orUpgradeMask(mask);
	for (const bool instant : { false, true })
	{
		CAPTURE(instant);
		w.member(plot).setOccupantId(INVALID_ID);
		w.playerOf('A')->getMoney()->deposit(1000, false);
		Object *hall = Construction::constructOnPlot(*plot, *w.w.get("CdpHall"), *plot->getPosition(), 0.0f, *w.playerOf('A'), instant);
		REQUIRE(hall != nullptr);
		CHECK(w.member(hall).keepId() == cb.keepId());
		CHECK(w.member(hall).castleId() == castle->getID());
		CHECK(hall->getUpgradeMask().test(5));
		CHECK(hall->getProducerID() == plot->getID());
		CHECK(hall->isInWorld());
		CHECK(hall->isUnderConstruction() == !instant);
		CHECK(w.member(plot).occupantId() == hall->getID());
		w.logic->destroyObject(hall);
		w.frames(1);
	}
}

TEST_CASE("construction parity: FACE_AWAY_FROM_CASTLE_KEEP looks away from the keep unless the castle has DisableStructureRotation (RW 0x8587EC .. 0x8588FD)")
{
	ParityWorld w;
	const float view = SimMath::mulf32(30.0f, 3.14159265f / 180.0f);
	const auto built = [&](const char *castleName, float x, float y) {
		Object *castle = w.castle(castleName, x, y);
		CastleBehavior &cb = w.module<CastleBehavior>(castle, "CastleBehavior");
		Object *plot = w.byId(cb.foundations()[0]);
		REQUIRE(plot != nullptr);
		Object *o = Construction::constructOnPlot(*plot, *w.w.get("CdpOutward"), *plot->getPosition(), 0.5f, *w.playerOf('A'), true);
		REQUIRE(o != nullptr);
		return o->getOrientation();
	};
	// what getOrientation answers for an object turned to `angle`
	Object *probe = w.spawn("CdpHouse", 900, 900, 0.0f, w.teamA());
	const auto turned = [&](float angle) {
		probe->setOrientation(angle);
		return probe->getOrientation();
	};
	// the keep stands at (0, 80) and the plot at (100, 0) of the castle: away is atan2(-80, 100); the castle's own centre would give 0
	CHECK(built("CdpCastle", 300, 300) == turned(SimMath::addf32(view, (float)SimMath::atan2d(-80.0f, 100.0f))));
	CHECK(built("CdpFixedCastle", 300, 700) == turned(0.5f)); // the angle of the order stays
}

TEST_CASE("construction parity: a castle's member is made as a plot's structure is, the castle as its plot (RW 0x79899A -> 0x859198 -> 0x858701 / BFME2 0x796311)")
{
	ParityWorld w;
	const size_t workers = w.all("CdpWorker").size();
	Object *castle = w.castle("CdpCastle", 400, 400, 0.25f);
	const std::vector<Object *> halls = w.all("CdpHall");
	REQUIRE(halls.size() == 1u);
	Object *hall = halls[0];
	CHECK(hall->getProducerID() == castle->getID());
	CHECK_FALSE(hall->isUnderConstruction());
	CHECK(hall->getConstructionPercent() == -1.0f);
	// NEED_BASE_FOUNDATION: PlacementViewAngle plus the castle's orientation; the layout entry's own angle (1.0) is not used
	Object *probe = w.spawn("CdpHouse", 900, 900, 0.0f, w.teamA());
	probe->setOrientation(SimMath::addf32(SimMath::mulf32(30.0f, 3.14159265f / 180.0f), castle->getOrientation()));
	CHECK(hall->getOrientation() == probe->getOrientation());
	// Player::onStructureCreated (RW 0x858A50) reaches the member's GettingBuiltBehavior, which makes its worker
	const std::vector<Object *> made = w.all("CdpWorker");
	REQUIRE(made.size() == workers + 1);
	CHECK(made.front()->getProducerID() == hall->getID());
	// the keep is a member without a foundation kind: it keeps the entry's angle
	const std::vector<Object *> keeps = w.all("CdpKeep");
	REQUIRE(keeps.size() == 1u);
	CHECK(keeps[0]->getProducerID() == castle->getID());
}

TEST_CASE("construction parity: an angle of exactly -pi becomes pi (normalizeAngle RW 0x644FD0 / BFME2 0x638954)")
{
	ParityWorld w;
	CastleTemplate layout;
	layout.name = "Base_Cdp";
	layout.version = 5;
	layout.entries.push_back({ "", "CdpKeep", 0.0f, 80.0f, 0.0f, 0.0f, 40, 1 });
	layout.entries.push_back({ "", "CdpPlot", 100.0f, 0.0f, 0.0f, 0.0f, 40, 1 });
	layout.entries.push_back({ "", "CdpHouse", -100.0f, 0.0f, 0.0f, -3.14159265f, 40, 1 });
	w.logic->castleTemplates().add(layout);
	w.castle("CdpCastle", 400, 400);
	const std::vector<Object *> houses = w.all("CdpHouse");
	REQUIRE(houses.size() == 1u);
	Object *probe = w.spawn("CdpHouse", 900, 900, 0.0f, w.teamA());
	// the basis is built from the angle as passed (RW 0x70C31E), so its sine tells the two apart
	probe->setOrientation(-3.14159265f);
	const float wrong = probe->getBasis()[3];
	probe->setOrientation(3.14159265f);
	REQUIRE(wrong != probe->getBasis()[3]);
	CHECK(houses[0]->getBasis()[3] == probe->getBasis()[3]);
}

// ---- GettingBuiltBehavior -----------------------------------------------------------------------------------------------------------------------------------------------
TEST_CASE("construction parity: a lair's rebuild is blocked within DisallowRebuildRange of a structure's bounding circle, measured in 2D (RW 0x857873 / BFME2 0x8547F5)")
{
	// distance type 1 (RW 0xA3AE50): the distance between the centres in 2D less the blocker's bounding circle radius (20)
	const auto rebuilds = [](float distance, float z) {
		ParityWorld w;
		Object *lair = w.unit("CdpLair", 'A', 300, 300);
		Object *blocker = w.unit("CdpHouse", 'A', 300 + distance, 300);
		Coord3D at{ 300 + distance, 300.0f, z };
		blocker->setPosition(&at);
		w.frames(10);
		w.hit(*lair, 1000.0f);
		w.frames(1);
		REQUIRE(lair->isEffectivelyDead());
		REQUIRE_FALSE(lair->isDestroyed());
		w.runUntil([&] { return !lair->isEffectivelyDead(); }, 100);
		return !lair->isEffectivelyDead();
	};
	CHECK_FALSE(rebuilds(119.0f, 0.0f));
	CHECK(rebuilds(121.0f, 0.0f));
	CHECK_FALSE(rebuilds(50.0f, 400.0f));
}

TEST_CASE("construction parity: the idle builder of an unfinished structure is DEPLOYED when it is away and turns to the structure (RW 0x857DEA / BFME2 0x854D6C)")
{
	struct Seen
	{
		bool deployed = false;
		std::vector<float> yaw;      // each new orientation
		std::vector<int> frames;     // and the frame it came on
	};
	const auto run = [](float distance, bool ownTurn) {
		ParityWorld w;
		Object *builder = w.spawn("Dummy", 300 + distance, 300, 0.0f, w.teamA()); // it looks away from the structure
		Seen seen;
		const auto note = [&](int frame) {
			if (seen.yaw.empty() || seen.yaw.back() != builder->getOrientation())
			{
				seen.yaw.push_back(builder->getOrientation());
				seen.frames.push_back(frame);
			}
		};
		note(0);
		if (!ownTurn)
		{
			// the same steps by hand: the locomotor's own turn (RW 0x5E6810 -> 0x5E60C7), once a poll
			w.frames(1);
			AIUpdateInterface *ai = builder->getAIUpdateInterface();
			const Coord3D goal{ 300.0f, 300.0f, 0.0f };
			for (int i = 0; i < 6; ++i)
			{
				ai->curLocomotor()->rotateTowardsWrapper(ai->locomotorHost(), goal, nullptr);
				ai->locomotorHost().setTransform(ai->curLocomotor()->matrix());
				note(0);
			}
			return seen;
		}
		Object *site = w.spawn("CdpSelfBuilt", 300, 300, 0.0f, w.teamA());
		site->setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, true);
		site->setConstructionPercent(50.0f);
		w.hit(*site, 200.0f);
		site->setBuilder(builder);
		for (int i = 1; i <= 30; ++i)
		{
			w.frames(1);
			note(i);
		}
		seen.deployed = builder->testModelCondition(conditionOf("DEPLOYED"));
		return seen;
	};
	const Seen near = run(30.0f, true), far = run(100.0f, true), byHand = run(100.0f, false);
	CHECK_FALSE(near.deployed); // the edges are 2 apart, nearer than 1.5 of the builder's radius (8)
	CHECK(far.deployed);
	REQUIRE(byHand.yaw.size() == 7u); // it takes more than one turn to face it
	CHECK(far.yaw == byHand.yaw);
	for (size_t i = 2; i < far.frames.size(); ++i)
	{
		CHECK(far.frames[i] - far.frames[i - 1] == 5); // once a second
	}
}

// ---- the bored builder (RW 0x88E582, 0x88E17F / BFME2 0x88876B) -----------------------------------------------------------------------------------------------------------
TEST_CASE("dozer parity: a bored builder of an AI player that sees an enemy walks back to 200 from its base in RotWK 2.01; BFME2 1.06's stays (RW 0x88E17F / BFME2 0x888871)")
{
	struct Case
	{
		GameEdition edition = GameEdition::RotWK201;
		char side = 'B';         // Bob is the AI
		bool enemy = true;
		float base = 800.0f;     // x of the AI's base, on the builder's line
		bool status3A = false;
		float enemyDistance = 100.0f;
		bool bfme1 = false;
	};
	const auto goalOf = [](const Case &c, bool &moved) {
		ParityWorld w(c.bfme1);
		w.logic->setEdition(c.edition);
		AISkirmishPlayer &ai = w.computer();
		ai.build.startPosition = Coord3D{ c.base, 300.0f, 0.0f };
		w.playerOf('A')->setPlayerRelationship(w.playerOf('B'), ENEMIES);
		w.playerOf('B')->setPlayerRelationship(w.playerOf('A'), ENEMIES);
		Object *worker = w.unit("CdpWorker", c.side, 300, 300);
		REQUIRE(worker->getTemplate()->bfme1Data() == c.bfme1);
		if (c.enemy)
		{
			w.unit("Dummy", c.side == 'B' ? 'A' : 'B', 300, 300 + c.enemyDistance);
		}
		if (c.status3A)
		{
			worker->setStatus(0x3A, true);
		}
		moved = false;
		Coord3D goal{ 0.0f, 0.0f, 0.0f };
		for (int i = 0; i < 12 && !moved; ++i)
		{
			w.frames(1);
			moved = !worker->getAIUpdateInterface()->isIdle();
			goal = worker->getAIUpdateInterface()->stateMachine().goalPosition();
		}
		return goal;
	};
	bool moved = false;
	Coord3D goal = goalOf(Case{}, moved);
	CHECK(moved);
	// 500 from the base: 300 along the line to it
	CHECK(goal.x == 600.0f);
	CHECK(goal.y == 300.0f);
	Case c;
	c.edition = GameEdition::BFME2_106;
	goalOf(c, moved);
	CHECK_FALSE(moved);
	c = Case{};
	c.side = 'A'; // a human's
	goalOf(c, moved);
	CHECK_FALSE(moved);
	c = Case{};
	c.enemy = false;
	goalOf(c, moved);
	CHECK_FALSE(moved);
	c = Case{};
	c.enemyDistance = 470.0f; // beyond 1.5 times the vision range of 300
	goalOf(c, moved);
	CHECK_FALSE(moved);
	c = Case{};
	c.enemyDistance = 430.0f;
	goalOf(c, moved);
	CHECK(moved);
	c = Case{};
	c.status3A = true;
	goalOf(c, moved);
	CHECK_FALSE(moved);
	c = Case{};
	c.base = 550.0f; // 250 from the base: no more than 50 to walk
	goalOf(c, moved);
	CHECK_FALSE(moved);
	c = Case{};
	c.bfme1 = true; // BFME1 templates stay on the non-retreating path even under GameEdition::RotWK201
	goalOf(c, moved);
	CHECK_FALSE(moved);
}

// ---- the AI's base builder ----------------------------------------------------------------------------------------------------------------------------------------------
TEST_CASE("base builder parity: a request waits for an idle builder and draws only the missing money from the reserve (RW 0x97DCC4, 0x96190B / BFME2 0x973D26, 0x95ADE2)")
{
	const auto run = [](std::uint32_t money, bool walking, std::uint32_t &moneyAfter, std::uint32_t &reserveAfter) {
		ParityWorld w;
		AISkirmishPlayer &ai = w.computer();
		AIStatCollector *rec = w.logic->skirmishAI().record(w.playerOf('B')->getPlayerIndex());
		REQUIRE(rec != nullptr);
		Object *worker = w.unit("CdpWorker", 'B', 300, 300);
		w.frames(1);
		if (ai.build.freeDozers.empty())
		{
			ai.build.freeDozers.push_back(worker->getID());
		}
		if (walking)
		{
			worker->getAIUpdateInterface()->aiMoveToPosition(Coord3D{ 800.0f, 800.0f, 0.0f }, CMD_FROM_AI); // on its way, without a task
			w.frames(1);
			REQUIRE(w.dozer(worker).taskTarget() == INVALID_ID);
			REQUIRE_FALSE(w.dozer(worker).isIdle());
		}
		Money *purse = w.playerOf('B')->getMoney();
		purse->withdraw(purse->countMoney(), false);
		purse->deposit(money, false);
		rec->setReserve(500);
		const auto req = std::make_shared<AIBuildRequest>();
		req->templateName = "CdpHouse";
		req->plain = true;
		req->offset = Coord3D{ 500.0f, 300.0f, 0.0f };
		req->reserveMoney = true;
		AIBaseBuilder::startPlainRequest(ai.build, req);
		AIBaseBuilder::update(*w.logic, ai);
		moneyAfter = purse->countMoney();
		reserveAfter = rec->reserve();
		return req->lastCheck;
	};
	std::uint32_t money = 0, reserve = 0;
	CHECK(run(30, false, money, reserve) == 0); // the house costs 100: 70 come from the reserve
	CHECK(money == 0u);
	CHECK(reserve == 430u);
	CHECK(run(250, false, money, reserve) == 0); // nothing is missing
	CHECK(money == 150u);
	CHECK(reserve == 500u);
	CHECK(run(250, true, money, reserve) == 8); // no idle builder
	CHECK(money == 250u);
	CHECK(reserve == 500u);
}

// ---- QueueProductionExitUpdate ------------------------------------------------------------------------------------------------------------------------------------------
TEST_CASE("exit parity: the natural rally point of a produced unit is snapped to its cell (RW 0x8A4156, 0x8A4285 / BFME2 0x8A0A8A, 0x8A0BB9)")
{
	ParityWorld w;
	Object *barracks = w.unit("CdpBarracks", 'A', 303.0f, 404.0f);
	QueueProductionExitUpdate &exit = w.module<QueueProductionExitUpdate>(barracks, "QueueProductionExitUpdate");
	Coord3D raw{ 0.0f, 0.0f, 0.0f };
	REQUIRE(exit.getNaturalRallyPoint(&raw, true));
	CHECK(raw.x == 383.0f); // 303 + 60 + the 20 beyond it
	CHECK(raw.y == 404.0f);
	const auto pathOf = [&](const char *name) {
		Object *o = w.unit(name, 'A', 303.0f, 404.0f);
		w.logic->aiCommands().clearRecorded();
		exit.exitObjectViaDoor(o, DOOR_1);
		for (const AICommand &c : w.logic->aiCommands().issued())
		{
			if (c.type == AICMD_FOLLOW_EXIT_PRODUCTION_PATH && c.object == o->getID())
			{
				REQUIRE(c.path.size() == 1u);
				return std::make_pair(o, c.path[0]);
			}
		}
		FAIL("no exit command");
		return std::make_pair(o, Coord3D{ 0.0f, 0.0f, 0.0f });
	};
	// an even footprint (2 cells): the corner (38, 40) of its cells, as (cell + 0.05) * 10
	const auto walker = pathOf("Dummy");
	CHECK(walker.second.x == 380.5f);
	CHECK(walker.second.y == 400.5f);
	// an odd one (a horde's 11): the middle of the cell (38, 40); the horde itself is put there at once
	const auto horde = pathOf("SwordHorde");
	CHECK(horde.second.x == 385.0f);
	CHECK(horde.second.y == 405.0f);
	CHECK(horde.first->getPosition()->x == 385.0f);
	CHECK(horde.first->getPosition()->y == 405.0f);
}

TEST_CASE("exit parity: a horde of a skirmish AI's player keeps its place without UseReturnToFormation, as a human's does (RW 0x8A3C4A, 0x6A950B / BFME2 0x6A8AB1)")
{
	const auto returns = [](char side, bool skirmishAI, bool bfme1 = false) { // Alice is a human, Bob a computer player
		ParityWorld w(bfme1);
		REQUIRE(w.playerOf(side)->getPlayerType() == (side == 'A' ? PLAYER_HUMAN : PLAYER_COMPUTER));
		if (skirmishAI)
		{
			w.computer();
		}
		Object *barracks = w.unit("CdpBarracks", side, 303.0f, 404.0f);
		REQUIRE(barracks->getTemplate()->bfme1Data() == bfme1);
		QueueProductionExitUpdate &exit = w.module<QueueProductionExitUpdate>(barracks, "QueueProductionExitUpdate");
		Object *horde = w.unit("SwordHorde", side, 500.0f, 404.0f);
		exit.exitObjectViaDoor(horde, DOOR_1);
		w.logic->aiCommands().clearRecorded();
		exit.releaseLastExit();
		size_t n = 0;
		for (const AICommand &c : w.logic->aiCommands().issued())
		{
			n += c.type == AICMD_HORDE_RETURN_TO_FORMATION && c.object == horde->getID() ? 1 : 0;
		}
		return n;
	};
	CHECK(returns('A', false) == 0u);       // a human
	CHECK(returns('B', false) == 1u);       // a campaign's computer player
	CHECK(returns('B', true) == 0u);        // a skirmish AI (RW/BFME2)
	CHECK(returns('B', true, true) == 1u);  // BFME1 data stays on the prior rule
}

// ---- StructureToppleUpdate ------------------------------------------------------------------------------------------------------------------------------------------------
namespace
{
// RW 0x8A950A with its lines RW 0x8A8FA5 for the CdpTower (box 17 x 13, height 97) after a frame of the fall: the points `exact` in retail's arithmetic (fsin / fcos
// stay in the 24-bit FPU's register), `rounded` with the sine and cosine stored as floats first
void crushPoints(const StructureToppleUpdate &t, const Coord3D &at, float look, float from, std::vector<Coord3D> &exact, std::vector<Coord3D> &rounded)
{
	using NumericState::pc24Add;
	using NumericState::pc24Div;
	using NumericState::pc24Mul;
	using NumericState::pc24Sub;
	const float theta = pc24Sub(0x1.921fb6p+0f, t.accumulatedAngle());
	if (theta > 0x1.0c1524p-1f)
	{
		return;
	}
	const float dx = t.toppleDirectionX(), dy = t.toppleDirectionY();
	const float length = SimMath::fstpDword(SimMath::sqrtPC24((double)pc24Add(pc24Mul(dx, dx), pc24Mul(dy, dy))));
	const float ratio = pc24Div(dx, length);
	const float acos = (float)SimMath::acosDet((double)(ratio < -1.0f ? -1.0f : ratio > 1.0f ? 1.0f : ratio));
	const float fall = dy < 0.0f ? -acos : acos;
	for (const bool round : { false, true })
	{
		const auto sine = [&](float a) { return round ? (double)SimMath::sinf32(a) : SimMath::sind(a); };
		const auto cosine = [&](float a) { return round ? (double)SimMath::cosf32(a) : SimMath::cosd(a); };
		std::vector<Coord3D> &out = round ? rounded : exact;
		const float side = pc24Sub(look, fall);
		const float minor = SimMath::pc24MulD(cosine(side), 13.0), major = SimMath::pc24MulD(sine(side), 17.0);
		const float width = pc24Div(SimMath::fstpDword(SimMath::sqrtPC24((double)pc24Add(pc24Mul(major, major), pc24Mul(minor, minor)))), 2.0f);
		const float reach = SimMath::fstpDword(SimMath::pc24MulD(97.0, SimMath::pc24SubD(1.0, sine(theta))));
		const auto lineAt = [&](float j) {
			const float jcos = SimMath::pc24MulD(cosine(fall), (double)j), jsin = SimMath::pc24MulD(sine(fall), (double)j);
			const auto point = [&](float i) {
				out.push_back(Coord3D{ pc24Add(pc24Add(SimMath::pc24MulD(sine(fall), (double)i), at.x), jcos),
					pc24Add(pc24Add(SimMath::pc24MulD(cosine(fall), (double)i), at.y), jsin), 0.0f });
			};
			for (float i = -width; i < width; i = pc24Add(i, 25.0f))
			{
				point(i);
			}
			point(width);
		};
		for (float j = from; j < reach; j = pc24Add(j, 25.0f))
		{
			lineAt(j);
		}
		lineAt(reach);
	}
}
} // namespace

TEST_CASE("topple parity: the sine and cosine stay unrounded in the products (RW 0x8A92EA, 0x8A96A0, 0x8A950A, 0x8A8FA5 / BFME2 0x8A5C8C, 0x8A6042, 0x8A5EAC, 0x8A5947)")
{
	using NumericState::pc24Add;
	using NumericState::pc24Mul;
	using NumericState::pc24Sub;
	ParityWorld w;
	// each of the three sums is checked against the register form; `moved` counts where rounding the sine or cosine first would have given other bits
	int burst = 0, velocity = 0, line = 0;
	for (int k = 0; k < 24; ++k)
	{
		CAPTURE(k);
		const float facing = (float)k * 0.26f - 3.0f;
		Object *tower = w.unit("CdpTower", 'B', 307.0f + (float)k, 411.0f);
		tower->setOrientation(facing);
		const float angle = tower->getOrientation(); // ForceToppleAngle 0: it falls where it looks
		const Coord3D at = *tower->getPosition();
		StructureToppleUpdate &t = w.module<StructureToppleUpdate>(tower, "StructureToppleUpdate");
		w.hit(*tower, 100000.0f);
		REQUIRE(t.state() == TOPPLESTATE_WAITINGFORTOPPLESTART);
		const float radius = SimMath::fstpDword(SimMath::pc24MulD(15.0, 0.90)); // (17 + 13) / 2
		CHECK(t.delayBurstLocation().x == pc24Add(at.x, SimMath::pc24MulD(SimMath::cosd(angle), (double)radius)));
		CHECK(t.delayBurstLocation().y == pc24Add(at.y, SimMath::pc24MulD(SimMath::sind(angle), (double)radius)));
		burst += SimMath::pc24MulD(SimMath::cosd(angle), (double)radius) != pc24Mul(radius, SimMath::cosf32(angle)) ? 1 : 0;
		for (int f = 0; f < 400 && t.state() != TOPPLESTATE_DONE; ++f)
		{
			const StructureToppleStateType state = t.state();
			const float a = t.accumulatedAngle(), v = t.toppleVelocity(), s = t.structuralIntegrity(), crushed = t.lastCrushedLocation();
			const float look = tower->getOrientation();
			w.frames(1);
			if (state != TOPPLESTATE_TOPPLING || t.state() != TOPPLESTATE_TOPPLING)
			{
				continue; // the last frame takes the overshoot back from the velocity
			}
			const float kept = pc24Add(v, pc24Mul(0.25f, SimMath::pc24MulD(SimMath::sind(a), (double)pc24Sub(1.0f, s))));
			CHECK(t.toppleVelocity() == kept);
			velocity += kept != pc24Add(v, pc24Mul(0.25f, pc24Mul(SimMath::sinf32(a), pc24Sub(1.0f, s)))) ? 1 : 0;
			// the lines this frame crushed (RW 0x8A950A, 0x8A8FA5), as the CrushingFX calls give their points
			std::vector<Coord3D> points, rounded;
			crushPoints(t, at, look, crushed, points, rounded);
			std::vector<Coord3D> made;
			for (const FXEvent &e : w.logic->fxEvents().frameEvents())
			{
				if (e.fxList && *e.fxList == "FX_CdpCrush")
				{
					made.push_back(e.position);
				}
			}
			REQUIRE(made.size() == points.size());
			for (size_t i = 0; i < made.size(); ++i)
			{
				CHECK(made[i].x == points[i].x);
				CHECK(made[i].y == points[i].y);
				line += points[i].x != rounded[i].x || points[i].y != rounded[i].y ? 1 : 0;
			}
		}
		REQUIRE(t.state() == TOPPLESTATE_DONE);
		w.logic->destroyObject(tower);
		w.frames(1);
	}
	// how many of the compared values the rounded sine and cosine would have changed
	CHECK(burst == 4);
	CHECK(velocity == 48);
	CHECK(line == 4);
}
