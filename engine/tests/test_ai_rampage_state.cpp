// OpenBFME unit tests. GPL-3.0.
// AIRampageState, both editions (BFME2 0x34BD1B / 0x34FE10 / 0x34BE57 has the same bodies): AI command 0x3A (privateRampage RW 0x662EB1), the state (onEnter
// RW 0x74D6EA, update RW 0x75187A, onExit RW 0x74D7C7), the script lock (AI + 0x3C6, RW 0x6671D5) and Lua ObjectEnterRampageState (RW 0x738A24). The retail
// cases run a real troll of a started skirmish through ScriptEvents.xml's ReallyDamaged -> GoIntoRampage; they SKIP without the installs.

#include "doctest.h"

#include "BuildTestUtil.h"
#include "MoveTestUtil.h"
#include "StartTestUtil.h"

#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/AI/AIRampageState.h"
#include "GameLogic/AI/AIRunOffMapState.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Damage.h"
#include "GameLogic/Module/StructureModules.h"

#include <string>
#include <vector>

namespace
{
// RampageTime 1000 ms = 5 frames, TimeToEjectPassengersOnRampage 400 ms = 2 frames (parseDurationUnsignedInt RW 0x73A429: ceil(ms * 0.005))
std::string rampager(const std::string &name, const std::string &body, const std::string &behaviors)
{
	return "Object " + name +
		"\n  KindOf = INFANTRY SELECTABLE\n  Body = " + body + "    MaxHealth = 100\n  End\n"
		"  Geometry = CYLINDER\n  GeometryMajorRadius = 8\n  GeometryMinorRadius = 8\n  GeometryHeight = 20\n"
		"  Behavior = AIUpdateInterface ModuleTag_AI\n    RampageTime = 1000\n    RampageRequiresAflame = Yes\n    TimeToEjectPassengersOnRampage = 400\n  End\n" +
		behaviors +
		"  LocomotorSet\n    Locomotor = WalkerLoco\n    Condition = SET_NORMAL\n    Speed = 55\n  End\nEnd\n";
}

const std::string kObjects = rampager("Rampager", "ActiveBody ModuleTag_Body\n", "") +
	rampager("RampageRunner", "DelayedDeathBody ModuleTag_Body\n    DoHealthCheck = No\n    DelayedDeathTime = 5000\n    CanRespawn = No\n    ImmortalUntilDeathTime = No\n",
		"  Behavior = LifetimeUpdate ModuleTag_Life\n    WaitForWakeUp = Yes\n  End\n"
		"  Behavior = RunOffMapBehavior ModuleTag_Run\n    RequiresSpecificTrigger = Yes\n    RunOffMapWaypointName = NoSuchWaypoint\n    DieOnMap = Yes\n  End\n");

struct RampageWorld : movetest::MoveWorld
{
	RampageWorld()
		: movetest::MoveWorld(200, 200, kObjects.c_str())
	{
		buildMap();
		frames(1);
	}
	Object *aflame(const char *name, float x, float y)
	{
		Object *o = spawn(name, x, y);
		o->setStatus((unsigned)CombatNames::status("AFLAME"), true);
		return o;
	}
	static bool rampageWeaponSet(const Object &o) { return BitFlagsTest(o.getWeaponSetFlags(), (size_t)CombatNames::weaponSetBit("RAMPAGE")); }
	static const AIRampageState &stateOf(AIUpdateInterface &ai)
	{
		const auto *st = dynamic_cast<const AIRampageState *>(ai.stateMachine().currentState());
		REQUIRE(st);
		return *st;
	}
};

bool has(const Object &o, const char *status) { return o.testStatus((unsigned)CombatNames::status(status)); }
} // namespace

TEST_CASE("rampage: command 0x3A enters state 0x2D with both locks, refuses script and player orders and ends in the unit's death after RampageTime (RW 0x74D6EA / 0x75187A / 0x74D7C7)")
{
	RampageWorld f;
	Object *u = f.spawn("Rampager", 500.0f, 500.0f);
	AIUpdateInterface *ai = f.aiOf(u);
	CHECK(ai->rampageTime() == 0u); // RW 0x664D5D: RampageRequiresAflame and not AFLAME
	u->setStatus((unsigned)CombatNames::status("AFLAME"), true);
	CHECK(ai->rampageTime() == 5u);
	const int p = f.playerIndex("Alice");
	f.select(p, { u });
	f.frames(1);
	REQUIRE(f.players.getNthPlayer(p)->selection().size() == 1);
	const unsigned start = f.logic->getFrame();
	REQUIRE(ai->aiRampage(CMD_FROM_SCRIPT));
	CHECK(ai->currentStateId() == (unsigned)AI_RAMPAGE);
	CHECK(ai->lastCommandSource() == CMD_FROM_SCRIPT);
	CHECK(has(*u, "RAMPAGING"));
	CHECK(has(*u, "UNSELECTABLE"));
	CHECK(RampageWorld::rampageWeaponSet(*u));
	CHECK(f.players.getNthPlayer(p)->selection().empty()); // RW 0x625759
	CHECK_FALSE(ai->allowedToRespondToCommand(CMD_FROM_SCRIPT, 0x3A)); // RW 0x6671D5 .. 0x6671E1
	CHECK_FALSE(ai->allowedToRespondToCommand(CMD_FROM_PLAYER, 0));
	CHECK(ai->allowedToRespondToCommand(CMD_FROM_AI, 0));
	CHECK_FALSE(ai->aiRampage(CMD_FROM_AI)); // RW 0x662EC8: already in the state
	CHECK(RampageWorld::stateOf(*ai).endFrame() == start + 5u);
	CHECK(RampageWorld::stateOf(*ai).ejectFrame() == start + 2u);
	f.frames(4);
	CHECK(ai->currentStateId() == (unsigned)AI_RAMPAGE);
	CHECK_FALSE(u->isEffectivelyDead());
	f.frames(3); // the exit's kill is made inside the unit's own AI update, so it lands one frame later (RW 0x695031)
	CHECK(u->isEffectivelyDead());
	CHECK_FALSE(has(*u, "RAMPAGING"));
	CHECK_FALSE(RampageWorld::rampageWeaponSet(*u));
	CHECK_FALSE(ai->scriptLock());
	CHECK_FALSE(ai->preventPlayerCommands());
	CHECK(u->testModelCondition(CombatNames::modelCondition("CHARGING")));
}

TEST_CASE("rampage: a RampageRequiresAflame unit that does not burn skips the rampage and dies at once (RW 0x664D5D)")
{
	RampageWorld f;
	Object *u = f.spawn("Rampager", 500.0f, 500.0f);
	Object *other = f.spawn("Rampager", 700.0f, 500.0f);
	AIUpdateInterface *ai = f.aiOf(u);
	const unsigned start = f.logic->getFrame();
	REQUIRE(ai->aiRampage(CMD_FROM_SCRIPT));
	CHECK(RampageWorld::stateOf(*ai).endFrame() == start);
	CHECK(RampageWorld::stateOf(*ai).ejectFrame() == start); // RW 0x74D7B0 .. 0x74D7BE: an eject time without a rampage time is now
	f.frames(3);
	CHECK(u->isEffectivelyDead());
	CHECK_FALSE(other->isEffectivelyDead());
	CHECK(f.aiOf(other)->allowedToRespondToCommand(CMD_FROM_SCRIPT, 0));
}

TEST_CASE("rampage: with RunOffMapBehavior the end of the rampage is the run off the map, and DelayedDeathBody lets the unit run until DelayedDeathTime (RW 0x7518C9 -> 0x699282)")
{
	RampageWorld f;
	Object *u = f.aflame("RampageRunner", 500.0f, 500.0f);
	const ObjectID id = u->getID();
	AIUpdateInterface *ai = f.aiOf(u);
	u->getBodyModule()->setChecked(true); // what ObjectEnterRampageState does first (RW 0x738A7A)
	REQUIRE(ai->aiRampage(CMD_FROM_SCRIPT));
	f.frames(7);
	CHECK(ai->currentStateId() == (unsigned)AI_MOVE_AND_DIE);
	CHECK(has(*u, "FLEE_OFF_MAP"));
	CHECK_FALSE(has(*u, "RAMPAGING"));
	CHECK_FALSE(u->isEffectivelyDead());
	const float x = u->getPosition()->x;
	f.frames(5);
	CHECK(f.logic->findObjectByID(id) == u);
	CHECK(u->getPosition()->x > x); // tolerance: only the direction (500 ahead at angle 0, RW 0x86540A) is retail's
	f.frames(25);                   // DelayedDeathTime 5000 ms = 25 frames
	const Object *after = f.logic->findObjectByID(id);
	CHECK((!after || after->isEffectivelyDead()));
}

TEST_CASE("rampage xfer: AIUpdateInterface version 9 keeps the script lock, a snapshot without it clears it")
{
	RampageWorld f;
	AIUpdateInterface *rampaging = f.aiOf(f.aflame("Rampager", 500.0f, 500.0f));
	AIUpdateInterface *fresh = f.aiOf(f.spawn("Rampager", 700.0f, 500.0f));
	AIUpdateInterface *target = f.aiOf(f.spawn("Rampager", 900.0f, 500.0f));
	REQUIRE(rampaging->aiRampage(CMD_FROM_SCRIPT));
	XferSave locked;
	rampaging->xferAIState(locked);
	XferLoad loadLocked(locked.data());
	target->xferAIState(loadLocked);
	CHECK(target->scriptLock());
	CHECK(RampageWorld::stateOf(*target).endFrame() == RampageWorld::stateOf(*rampaging).endFrame());
	CHECK(RampageWorld::stateOf(*target).ejectFrame() == RampageWorld::stateOf(*rampaging).ejectFrame());
	XferSave plain;
	fresh->xferAIState(plain);
	XferLoad loadPlain(plain.data());
	target->xferAIState(loadPlain);
	CHECK_FALSE(target->scriptLock());
}

namespace
{
bool startGame(starttest::Shared &s, buildtest::Game &out, std::string *error)
{
	static std::vector<MapCacheEntry> cache;
	if (cache.empty() && !IniSkirmishSetupSource::loadMapCache(*s.mount->fs, cache, error))
	{
		return false;
	}
	startgolden::Spec a{ 0 }, b{ 1 };
	a.tmpl = buildtest::templateIndex(s, "FactionMen");
	b.tmpl = buildtest::templateIndex(s, "FactionMordor");
	b.color = 1;
	b.start = 4;
	NewGameMessage message;
	message.game = startgolden::makeInfo({ a, b });
	message.game.slots[1].state = SLOT_EASY_AI;
	message.game.mapName = "maps/map mp evendim/map mp evendim.map";
	message.game.seed = 7401;
	message.game.startingCash = 5000;
	if (!NewGame::prepareNewGame(message, s.world->playerTemplates(), s.settings, cache, RandomAlgorithm::ZH_CarryChain, out.start, error))
	{
		return false;
	}
	out.source = std::make_unique<ArchiveW3DFileSource>(*s.mount->fs);
	out.assets = std::make_unique<WW3DAssetManager>(*out.source);
	out.live = std::make_unique<LiveGame>(*s.world, *s.mount->fs, *out.assets, s.options);
	LiveGame::Options o;
	o.start = &out.start;
	return out.live->load(o, error);
}

const Player *playerAtStart(GameLogic &logic, int start)
{
	for (int i = 0; i < logic.players().getPlayerCount(); ++i)
	{
		const Player *p = logic.players().getNthPlayer(i);
		if (p && p->getPlayerTemplate() && p->getPlayerTemplate()->m_playableSide && p->getMultiplayerStartIndex() == start)
		{
			return p;
		}
	}
	return nullptr;
}

Coord3D besideFortress(GameLogic &logic, const Player *owner, float dx, float dy)
{
	for (Object *x = logic.getFirstObject(); x; x = x->getNextObject())
	{
		if (x->getControllingPlayer() == owner && x->isKindOfName("COMMANDCENTER") && !x->isEffectivelyDead())
		{
			return Coord3D{ x->getPosition()->x + dx, x->getPosition()->y + dy, x->getPosition()->z };
		}
	}
	FAIL("no fortress");
	return Coord3D{};
}

void hurtTo(Object &victim, float health)
{
	DamageInfo d;
	d.m_input.m_damageType = DAMAGE_UNRESISTABLE;
	d.m_input.m_deathType = DEATH_NORMAL;
	d.m_input.m_amount = victim.getBodyModule()->getHealth() - health;
	victim.attemptDamage(d);
}
} // namespace

TEST_CASE("rampage retail: a really damaged troll rampages through ScriptEvents.xml's ReallyDamaged, hits its own side's and the enemy's soldiers and dies; a hurt mumakil does not rampage")
{
	OPENBFME_REQUIRE_START(s);
	buildtest::Game g;
	std::string err;
	REQUIRE_MESSAGE(startGame(*s, g, &err), err);
	GameLogic &logic = g.live->logic();
	const Player *human = playerAtStart(logic, 0);
	const Player *computer = playerAtStart(logic, 4);
	REQUIRE(human);
	REQUIRE(computer);
	const Coord3D at = besideFortress(logic, human, 500.0f, 0.0f);
	const auto make = [&](const char *name, const Player *owner, float dx, float dy) {
		Object *o = g.live->createObject(name, owner->getPlayerIndex(), Coord3D{ at.x + dx, at.y + dy, at.z }, 0.0f, &err);
		REQUIRE_MESSAGE(o, err);
		return o;
	};
	Object *troll = make("MordorAttackTroll", human, 0.0f, 0.0f);
	const ObjectID friendId = make("MordorFighter", human, 22.0f, 0.0f)->getID();
	const ObjectID enemyId = make("MordorFighter", computer, -22.0f, 0.0f)->getID();
	Object *mumakil = make("MordorMumakil", human, 0.0f, 250.0f);
	for (int i = 0; i < 5; ++i)
	{
		g.live->stepFrame(); // RW 0x663E32: a model condition event fires from logic frame 2 on
	}
	AIUpdateInterface *ai = troll->getAIUpdateInterface();
	CHECK(ai->rampageTime() == 23u); // RampageTime 4470 ms -> ceil(22.35) frames, no RampageRequiresAflame
	CHECK_FALSE(has(*troll, "RAMPAGING"));
	const ObjectID trollId = troll->getID();
	hurtTo(*troll, 50.0f); // MORDOR_ATTACKTROLL_HEALTH_RAMPAGE_DAMAGED 100: at or below it is REALLYDAMAGED
	hurtTo(*mumakil, 1.0f + 0.1f * mumakil->getBodyModule()->getMaxHealth());
	int began = -1, ended = -1, dead = -1;
	bool mumakilRampaged = false;
	const auto hit = [&](ObjectID id) {
		const Object *o = logic.findObjectByID(id);
		return !o || o->isEffectivelyDead() || o->getBodyModule()->getHealth() < o->getBodyModule()->getMaxHealth();
	};
	for (int i = 1; i <= 90 && dead < 0; ++i)
	{
		g.live->stepFrame();
		mumakilRampaged = mumakilRampaged || has(*mumakil, "RAMPAGING");
		const Object *t = logic.findObjectByID(trollId);
		if (!t || t->isEffectivelyDead())
		{
			dead = i;
			break;
		}
		const bool rampaging = has(*t, "RAMPAGING");
		if (rampaging && began < 0)
		{
			began = i;
			CHECK(RampageWorld::rampageWeaponSet(*t));
			CHECK_FALSE(hit(friendId));
		}
		if (!rampaging && began >= 0 && ended < 0)
		{
			ended = i;
		}
	}
	CHECK(began == 1);
	CHECK(ended == 24);
	// no RunOffMapBehavior: runOffMapOrDie's kill (RW 0x699325) starts DelayedDeathBody's delay and the exit's own kill (RW 0x74D81C) ends it at once, both
	// one frame after the troll's last rampage update
	CHECK(dead == 26);
	CHECK(hit(friendId));
	CHECK(hit(enemyId));
	CHECK_FALSE(mumakilRampaged); // MumakilFunctions binds no rampage in either edition's ScriptEvents.xml
}
