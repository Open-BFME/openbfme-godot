// OpenBFME. GPL-3.0.
// Unit tests for UnleashSpecialPower (BFME2 0x004CE0D9 / 0x004CE18A, RotWK registration RW 0x65AA48).

#include "doctest.h"

#include "CombatTestUtil.h"
#include "Common/SpecialPower.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/AI/AIHunt.h"
#include "GameLogic/AI/AIStateMachine.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/SlaveWatcherBehavior.h"
#include "GameLogic/Module/SlavedUpdate.h"
#include "GameLogic/Module/UnleashSpecialPower.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SnapshotXfer.h"

#include <cstdint>
#include <vector>

namespace
{
const char *kUnleashSpecialPowerIni = R"(
SpecialPower SpecialAbilityUnleash
  Enum = SPECIAL_GENERAL_TARGETLESS
  ReloadTime = 1000
End
)";

const char *kUnleashObjectsIni = R"(
Locomotor TestSlaveLoco
  Surfaces = GROUND
  Speed = 60
  Acceleration = 200
  Braking = 200
End

Object NoWatcherTower
  KindOf = STRUCTURE SELECTABLE
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 500
  End
  Behavior = UnleashSpecialPower ModuleTag_Unleash
    SpecialPowerTemplate = SpecialAbilityUnleash
    StartAbilityRange = 1000.0
    UnpackTime = 0
    PackTime = 0
    PreparationTime = 0
    IgnoreFacingCheck = Yes
  End
End

Object MasterTower
  KindOf = STRUCTURE SELECTABLE
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 500
  End
  Behavior = AIUpdateInterface ModuleTag_AI
  End
  Behavior = SlaveWatcherBehavior ModuleTag_Watcher
    LetSlaveLive = Yes
  End
  Behavior = UnleashSpecialPower ModuleTag_Unleash
    SpecialPowerTemplate = SpecialAbilityUnleash
    StartAbilityRange = 1000.0
    UnpackTime = 0
    PackTime = 0
    PreparationTime = 0
    IgnoreFacingCheck = Yes
  End
End

Object LeashedBeast
  KindOf = PRELOAD SELECTABLE CAN_ATTACK SCORE INFANTRY
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 200
  End
  LocomotorSet
    Locomotor = TestSlaveLoco
    Condition = SET_NORMAL
    Speed = 60
  End
  Behavior = AIUpdateInterface ModuleTag_AI
  End
  Behavior = SlavedUpdate ModuleTag_Slaved
    GuardMaxRange = 40
    LeashRange = 80
    MarkUnselectable = No
  End
End

Object EnemyTarget
  KindOf = PRELOAD SELECTABLE CAN_ATTACK SCORE INFANTRY
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 200
  End
End
)";

struct UnleashWorld
{
	SpecialPowerStore specialPowers;
	combattest::CombatWorld world;

	UnleashWorld() : world("")
	{
		TheSpecialPowerStore = &specialPowers;
		world.w.fx.env.blocks.registerBlock("SpecialPower", [](INI *ini) { SpecialPowerStore::parseSpecialPowerDefinitionGlobal(ini); });
		SlaveWatcherBehavior::registerModule(world.w.modules);
		SlavedUpdate::registerClass(world.w.modules);
		UnleashSpecialPower::registerClass(world.w.modules);
		std::string err = world.w.load(kUnleashSpecialPowerIni, INI_LOAD_OVERWRITE, "unleash_sp.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		err = world.w.load(kUnleashObjectsIni, INI_LOAD_OVERWRITE, "unleash_obj.ini");
		REQUIRE_MESSAGE(err.empty(), err);
	}

	~UnleashWorld()
	{
		if (TheSpecialPowerStore == &specialPowers)
		{
			TheSpecialPowerStore = nullptr;
		}
	}
};

template <class T>
T *findModule(Object &obj)
{
	for (const std::unique_ptr<BehaviorModule> &m : obj.modules())
	{
		if (T *typed = dynamic_cast<T *>(m.get()))
		{
			return typed;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("UnleashSpecialPower: allowsSpecialPowerUse gates on watcher, live slave, and selfTaskFlag")
{
	UnleashWorld uw;

	Object *noWatcher = uw.world.unit("NoWatcherTower", 'A', 50.0f, 50.0f);
	REQUIRE(noWatcher != nullptr);
	UnleashSpecialPower *noWatcherUnleash = findModule<UnleashSpecialPower>(*noWatcher);
	REQUIRE(noWatcherUnleash != nullptr);
	CHECK(noWatcherUnleash->allowsSpecialPowerUse() == false);

	Object *tower = uw.world.unit("MasterTower", 'A', 100.0f, 100.0f);
	Object *beast = uw.world.unit("LeashedBeast", 'A', 110.0f, 100.0f);
	REQUIRE(tower != nullptr);
	REQUIRE(beast != nullptr);

	UnleashSpecialPower *unleash = findModule<UnleashSpecialPower>(*tower);
	SlaveWatcherBehavior *watcher = SlaveWatcherBehavior::of(*tower);
	SlavedUpdate *slaved = findModule<SlavedUpdate>(*beast);
	REQUIRE(unleash != nullptr);
	REQUIRE(watcher != nullptr);
	REQUIRE(slaved != nullptr);

	// No slave assigned yet.
	CHECK(unleash->allowsSpecialPowerUse() == false);

	// Assign live, leashed slave -> allowed.
	watcher->setSlave(beast->getID());
	slaved->onEnslave(tower);
	CHECK(slaved->selfTaskFlag() == false);
	CHECK(unleash->allowsSpecialPowerUse() == true);

	// Kill slave -> no longer allowed.
	beast->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	CHECK(beast->isEffectivelyDead() == true);
	CHECK(unleash->allowsSpecialPowerUse() == false);
}

TEST_CASE("UnleashSpecialPower: triggerAbilityEffect sets selfTaskFlag and orders aiHunt")
{
	UnleashWorld uw;

	Object *tower = uw.world.unit("MasterTower", 'A', 100.0f, 100.0f);
	Object *beast = uw.world.unit("LeashedBeast", 'A', 110.0f, 100.0f);
	Object *enemy = uw.world.unit("EnemyTarget", 'B', 160.0f, 100.0f);
	REQUIRE(tower != nullptr);
	REQUIRE(beast != nullptr);
	REQUIRE(enemy != nullptr);

	UnleashSpecialPower *unleash = findModule<UnleashSpecialPower>(*tower);
	SlaveWatcherBehavior *watcher = SlaveWatcherBehavior::of(*tower);
	SlavedUpdate *slaved = findModule<SlavedUpdate>(*beast);
	AIUpdateInterface *beastAI = beast->getAIUpdateInterface();
	REQUIRE(unleash != nullptr);
	REQUIRE(watcher != nullptr);
	REQUIRE(slaved != nullptr);
	REQUIRE(beastAI != nullptr);

	watcher->setSlave(beast->getID());
	slaved->onEnslave(tower);
	REQUIRE(unleash->allowsSpecialPowerUse() == true);
	REQUIRE(slaved->selfTaskFlag() == false);
	REQUIRE(beastAI->isIdle() == true);

	const SpecialPowerTemplate *sp = uw.specialPowers.findSpecialPowerTemplate("SpecialAbilityUnleash");
	REQUIRE(sp != nullptr);
	unleash->initiateIntentToDoSpecialPower(sp, nullptr, tower->getPosition(), 0, 0);
	uw.world.logic->runLogicFrame();

	CHECK(unleash->abilitiesTriggered() == 1u);
	CHECK(slaved->selfTaskFlag() == true);
	CHECK(unleash->allowsSpecialPowerUse() == false);
	CHECK(beastAI->isIdle() == false);
	CHECK(beastAI->currentStateId() == (unsigned)AI_HUNT);
}

TEST_CASE("UnleashSpecialPower: xfer v2 round-trip and v1 legacy compatibility")
{
	UnleashWorld uwA;
	Object *towerA = uwA.world.unit("MasterTower", 'A', 100.0f, 100.0f);
	REQUIRE(towerA != nullptr);
	UnleashSpecialPower *unleashA = findModule<UnleashSpecialPower>(*towerA);
	REQUIRE(unleashA != nullptr);

	const SpecialPowerTemplate *sp = uwA.specialPowers.findSpecialPowerTemplate("SpecialAbilityUnleash");
	REQUIRE(sp != nullptr);
	unleashA->initiateIntentToDoSpecialPower(sp, nullptr, towerA->getPosition(), 0, 0);
	REQUIRE(unleashA->isActive() == true);

	StateHasher hashBefore;
	unleashA->crc(hashBefore);

	XferSave saved;
	unleashA->xfer(saved);

	// Advance so state diverges, then restore from snapshot.
	uwA.world.logic->runLogicFrame();
	CHECK(unleashA->isActive() == false);

	{
		XferLoad loader(saved.data());
		unleashA->xfer(loader);
	}

	StateHasher hashAfter;
	unleashA->crc(hashAfter);
	CHECK(hashAfter.value() == hashBefore.value());
	CHECK(unleashA->isActive() == true);

	// Legacy v1 UnportedUpdateModule payload (mask 1 = Update):
	// outer v1, UpdateModule v1, BehaviorModule v1, ObjectModule v1, Module v1, nextCallFrame, legacyCalls.
	XferSave v1Saved;
	{
		XferVersion v{ 1, 1 };
		v1Saved.xferVersion(v);
		v1Saved.xferVersion(v);
		v1Saved.xferVersion(v);
		v1Saved.xferVersion(v);
		v1Saved.xferVersion(v);
		std::uint32_t nextCallFrame = 7;
		std::uint32_t legacyCalls = 3;
		v1Saved.xferUnsignedInt(&nextCallFrame);
		v1Saved.xferUnsignedInt(&legacyCalls);
	}
	{
		XferLoad loader(v1Saved.data());
		unleashA->xfer(loader);
	}
	CHECK(unleashA->friend_getNextCallFrame() == 7u);
	CHECK(unleashA->isActive() == false);
	CHECK(unleashA->abilitiesTriggered() == 0u);
}
