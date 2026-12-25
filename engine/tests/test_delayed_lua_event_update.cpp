// OpenBFME. GPL-3.0.
// Unit tests for DelayedLuaEventUpdate (BFME2 0x004A8E7B / 0x004A8F0B / 0x004A8F52, RotWK site RW 0x658E0A).

#include "doctest.h"

#include "CombatTestUtil.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/DelayedLuaEventUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SnapshotXfer.h"

#include <cstdint>
#include <string>
#include <vector>

namespace
{
const char *kDelayedLuaIni = R"(
Object DelayedEventEmitter
  KindOf = IMMOBILE NO_COLLIDE
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 100
  End
  Behavior = DelayedLuaEventUpdate ModuleTag_DelayedLua
  End
End

Object TestListenerUnit
  KindOf = PRELOAD SELECTABLE CAN_ATTACK SCORE INFANTRY
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 200
  End
End
)";

struct DispatchedEvent
{
	std::string name;
	ObjectID targetID = INVALID_ID;
	LuaEventArgs args;
};

DelayedLuaEventUpdate *findDelayedLua(Object &obj)
{
	for (const std::unique_ptr<BehaviorModule> &m : obj.modules())
	{
		if (DelayedLuaEventUpdate *typed = dynamic_cast<DelayedLuaEventUpdate *>(m.get()))
		{
			return typed;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("DelayedLuaEventUpdate: sleeps forever until setEvents, dispatches filtered events on wake, and destroys self")
{
	combattest::CombatWorld world("");
	DelayedLuaEventUpdate::registerClass(world.w.modules);
	REQUIRE(world.w.load(kDelayedLuaIni, INI_LOAD_OVERWRITE, "delayed_lua.ini").empty());

	std::vector<DispatchedEvent> received;
	world.logic->setNamedScriptEventProcs(
		[](const std::string &) { return true; },
		[&](const std::string &name, Object &self, const LuaEventArgs &args) {
			DispatchedEvent e;
			e.name = name;
			e.targetID = self.getID();
			e.args = args;
			received.push_back(e);
		});

	Object *emitter = world.unit("DelayedEventEmitter", 'A', 100.0f, 100.0f);
	Object *allyNear = world.unit("TestListenerUnit", 'A', 110.0f, 100.0f);
	Object *enemyNear = world.unit("TestListenerUnit", 'B', 115.0f, 100.0f);
	Object *enemyFar = world.unit("TestListenerUnit", 'B', 300.0f, 100.0f);
	Object *enemyDead = world.unit("TestListenerUnit", 'B', 105.0f, 100.0f);
	REQUIRE(emitter != nullptr);
	REQUIRE(allyNear != nullptr);
	REQUIRE(enemyNear != nullptr);
	REQUIRE(enemyFar != nullptr);
	REQUIRE(enemyDead != nullptr);

	enemyDead->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	REQUIRE(enemyDead->isEffectivelyDead() == true);

	const ObjectID emitterID = emitter->getID();
	const ObjectID enemyNearID = enemyNear->getID();
	DelayedLuaEventUpdate *mod = findDelayedLua(*emitter);
	REQUIRE(mod != nullptr);

	// Sleeps forever by default: running frames does nothing and does not destroy emitter.
	world.logic->runLogicFrame();
	world.logic->runLogicFrame();
	CHECK(world.logic->findObjectByID(emitterID) != nullptr);
	CHECK(received.empty());

	// Schedule event in 3 frames, enemies only (not allies), radius 50.
	LuaEventArgs args;
	args.arg[0] = LuaEventArg::makeReal(2.5f);
	args.arg[1] = LuaEventArg::makeBool(true);
	args.arg[2] = LuaEventArg::makeString("Wave2");
	mod->setEvents("OnDelayedTest", args, 3u, 50.0f, false, true);

	world.logic->runLogicFrame();
	world.logic->runLogicFrame();
	CHECK(received.empty());
	CHECK(world.logic->findObjectByID(emitterID) != nullptr);

	// Frame 3: fires on enemyNear (excludes self, allyNear, enemyFar, enemyDead) and destroys emitter.
	world.logic->runLogicFrame();
	REQUIRE(received.size() == 1u);
	CHECK(received[0].name == "OnDelayedTest");
	CHECK(received[0].targetID == enemyNearID);
	CHECK(received[0].args.arg[0].kind == LuaEventArg::REAL);
	CHECK(received[0].args.arg[0].real == 2.5f);
	CHECK(received[0].args.arg[1].kind == LuaEventArg::BOOLEAN);
	CHECK(received[0].args.arg[1].boolean == true);
	CHECK(received[0].args.arg[2].kind == LuaEventArg::STRING);
	CHECK(received[0].args.arg[2].text == "Wave2");
	CHECK(world.logic->findObjectByID(emitterID) == nullptr);
}

TEST_CASE("DelayedLuaEventUpdate: affectAllies dispatches to allies in near-to-far order and sleepFrames 0 clamps to 1")
{
	combattest::CombatWorld world("");
	DelayedLuaEventUpdate::registerClass(world.w.modules);
	REQUIRE(world.w.load(kDelayedLuaIni, INI_LOAD_OVERWRITE, "delayed_lua.ini").empty());

	std::vector<ObjectID> targets;
	world.logic->setNamedScriptEventProcs(
		[](const std::string &) { return true; },
		[&](const std::string &, Object &self, const LuaEventArgs &) {
			targets.push_back(self.getID());
		});

	Object *emitter = world.unit("DelayedEventEmitter", 'A', 100.0f, 100.0f);
	Object *allyFarther = world.unit("TestListenerUnit", 'A', 130.0f, 100.0f);
	Object *allyCloser = world.unit("TestListenerUnit", 'A', 108.0f, 100.0f);
	Object *enemy = world.unit("TestListenerUnit", 'B', 105.0f, 100.0f);
	REQUIRE(emitter != nullptr);
	REQUIRE(allyFarther != nullptr);
	REQUIRE(allyCloser != nullptr);
	REQUIRE(enemy != nullptr);

	const ObjectID emitterID = emitter->getID();
	const ObjectID closerID = allyCloser->getID();
	const ObjectID fartherID = allyFarther->getID();
	DelayedLuaEventUpdate *mod = findDelayedLua(*emitter);
	REQUIRE(mod != nullptr);

	mod->setEvents("OnAllyPulse", LuaEventArgs{}, 0u, 50.0f, true, false);
	world.logic->runLogicFrame();

	REQUIRE(targets.size() == 2u);
	CHECK(targets[0] == closerID);
	CHECK(targets[1] == fartherID);
	CHECK(world.logic->findObjectByID(emitterID) == nullptr);
}

TEST_CASE("DelayedLuaEventUpdate: xfer v2 round-trip and v1 legacy compatibility")
{
	combattest::CombatWorld world("");
	DelayedLuaEventUpdate::registerClass(world.w.modules);
	REQUIRE(world.w.load(kDelayedLuaIni, INI_LOAD_OVERWRITE, "delayed_lua.ini").empty());

	Object *emitter = world.unit("DelayedEventEmitter", 'A', 100.0f, 100.0f);
	REQUIRE(emitter != nullptr);
	DelayedLuaEventUpdate *mod = findDelayedLua(*emitter);
	REQUIRE(mod != nullptr);

	LuaEventArgs args;
	args.arg[0] = LuaEventArg::makeReal(1.5f);
	args.arg[1] = LuaEventArg::makeObject(42);
	args.arg[2] = LuaEventArg::makeString("Ping");
	mod->setEvents("OnSaveTest", args, 5u, 75.0f, true, true);

	StateHasher hashBefore;
	mod->crc(hashBefore);

	XferSave saved;
	mod->xfer(saved);

	// Load a legacy v1 UnportedUpdateModule payload and verify own fields reset to defaults.
	XferSave v1Saved;
	{
		XferVersion v{ 1, 1 };
		v1Saved.xferVersion(v);
		v1Saved.xferVersion(v);
		v1Saved.xferVersion(v);
		v1Saved.xferVersion(v);
		v1Saved.xferVersion(v);
		std::uint32_t nextCallFrame = 11;
		std::uint32_t legacyCalls = 2;
		v1Saved.xferUnsignedInt(&nextCallFrame);
		v1Saved.xferUnsignedInt(&legacyCalls);
	}
	{
		XferLoad loader(v1Saved.data());
		mod->xfer(loader);
		CHECK(loader.atEnd());
	}
	CHECK(mod->friend_getNextCallFrame() == 11u);
	CHECK(mod->eventName().empty());
	CHECK(mod->radius() == 0.0f);
	CHECK(mod->affectAllies() == false);
	CHECK(mod->affectEnemies() == false);
	CHECK(mod->eventArgs().arg[0].kind == LuaEventArg::NONE);

	// Restore v2 snapshot and verify exact field + CRC equality.
	{
		XferLoad loader(saved.data());
		mod->xfer(loader);
		CHECK(loader.atEnd());
	}
	StateHasher hashAfter;
	mod->crc(hashAfter);
	CHECK(hashAfter.value() == hashBefore.value());
	CHECK(mod->eventName() == "OnSaveTest");
	CHECK(mod->radius() == 75.0f);
	CHECK(mod->affectAllies() == true);
	CHECK(mod->affectEnemies() == true);
	CHECK(mod->eventArgs().arg[0].real == 1.5f);
	CHECK(mod->eventArgs().arg[1].objectId == 42);
	CHECK(mod->eventArgs().arg[2].text == "Ping");
}
