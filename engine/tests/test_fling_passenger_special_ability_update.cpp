// OpenBFME unit tests. GPL-3.0.
// FlingPassengerSpecialAbilityUpdate (RW 0x64db10 / 0x64db4b / 0xc0556c; BFME2 0x00494FCC / 0x004CE0BE):
// INI parsing of FlingPassengerVelocity & FlingPassengerLandingWarhead, firing landing warhead on flung
// passenger, standUp() on surviving passenger, DYING + SPLATTED on killed passenger, empty-contain safety,
// v2 xfer round-trip, and v1 pre-port UnportedUpdateModule save-migration load.

#include "doctest.h"

#include "CombatTestUtil.h"

#include "Common/SpecialPower.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/Construction.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Module/FlingPassengerSpecialAbilityUpdate.h"
#include "GameLogic/Module/PhysicsBehavior.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/Object/Object.h"

#include <string>

namespace
{
const char kFlingPassengerINI[] =
	"SpecialPower SpecialAbilityFlingPassenger\n"
	"  Enum = SPECIAL_GRAB_PASSENGER\n"
	"  ReloadTime = 1000\n"
	"End\n"
	"Weapon TestFlingWarhead\n"
	"  AttackRange = 100\n"
	"  DamageNugget\n"
	"    Damage = 120.0\n"
	"    Radius = 0.0\n"
	"    DamageType = CRUSH\n"
	"    DeathType = NORMAL\n"
	"  End\n"
	"End\n"
	"Object TestFlingMonster\n"
	"  KindOf = MONSTER SELECTABLE CAN_ATTACK\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 1000\n"
	"  End\n"
	"  Behavior = TransportContain ModuleTag_Contain\n"
	"    Slots = 1\n"
	"  End\n"
	"  Behavior = SpecialPowerModule ModuleTag_Power\n"
	"    SpecialPowerTemplate = SpecialAbilityFlingPassenger\n"
	"  End\n"
	"  Behavior = FlingPassengerSpecialAbilityUpdate ModuleTag_Fling\n"
	"    SpecialPowerTemplate = SpecialAbilityFlingPassenger\n"
	"    FlingPassengerVelocity = X:10.0 Y:20.0 Z:30.0\n"
	"    FlingPassengerLandingWarhead = TestFlingWarhead\n"
	"  End\n"
	"End\n"
	"Object TestFlingVictimTough\n"
	"  KindOf = INFANTRY SELECTABLE CAN_ATTACK\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 300\n"
	"  End\n"
	"  Behavior = PhysicsBehavior ModuleTag_Phys\n"
	"    ShockStandingTime = 1000\n"
	"  End\n"
	"End\n"
	"Object TestFlingVictimFragile\n"
	"  KindOf = INFANTRY SELECTABLE CAN_ATTACK\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 50\n"
	"  End\n"
	"  Behavior = PhysicsBehavior ModuleTag_Phys\n"
	"  End\n"
	"End\n";

struct FlingPassengerWorld : combattest::CombatWorld
{
	SpecialPowerStore powers;
	SpecialPowerStore *savedPowers = TheSpecialPowerStore;

	FlingPassengerWorld()
	{
		TheSpecialPowerStore = &powers;
		w.fx.env.blocks.registerBlock("SpecialPower", [](INI *ini) { SpecialPowerStore::parseSpecialPowerDefinitionGlobal(ini); });
		const std::string err = w.load(kFlingPassengerINI);
		REQUIRE_MESSAGE(err.empty(), err);
	}
	~FlingPassengerWorld()
	{
		TheSpecialPowerStore = savedPowers;
	}
};

FlingPassengerSpecialAbilityUpdate *findFlingModule(Object &o)
{
	for (const std::unique_ptr<BehaviorModule> &m : o.modules())
	{
		if (auto *f = dynamic_cast<FlingPassengerSpecialAbilityUpdate *>(m.get()))
		{
			return f;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("FlingPassengerSpecialAbilityUpdate: parses fields, fires landing warhead, stands up survivor, and splats killed passenger")
{
	FlingPassengerWorld world;
	Object *monster = world.unit("TestFlingMonster", 'A', 100.0f, 100.0f);
	Object *tough = world.unit("TestFlingVictimTough", 'B', 110.0f, 100.0f);
	Object *fragile = world.unit("TestFlingVictimFragile", 'B', 120.0f, 100.0f);
	REQUIRE(monster != nullptr);
	REQUIRE(tough != nullptr);
	REQUIRE(fragile != nullptr);

	FlingPassengerSpecialAbilityUpdate *fling = findFlingModule(*monster);
	REQUIRE(fling != nullptr);
	CHECK(fling->flingData()->m_flingPassengerVelocity.x == 10.0f);
	CHECK(fling->flingData()->m_flingPassengerVelocity.y == 20.0f);
	CHECK(fling->flingData()->m_flingPassengerVelocity.z == 30.0f);
	CHECK(fling->flingData()->m_flingPassengerLandingWarhead == "TestFlingWarhead");

	ContainModuleInterface *contain = monster->getContain();
	REQUIRE(contain != nullptr);

	// Empty contain is a safe no-op.
	CHECK_NOTHROW(fling->triggerForTest());
	CHECK(contain->getContainCount() == 0u);

	// Surviving passenger: removed from contain, takes warhead damage (300 - 120 = 180), and PhysicsBehavior::standUp() runs.
	REQUIRE(contain->addToContain(tough));
	REQUIRE(contain->getContainCount() == 1u);
	fling->triggerForTest();
	CHECK(contain->getContainCount() == 0u);
	CHECK(tough->getBodyModule()->getHealth() == 180.0f);
	PhysicsBehavior *toughPhys = PhysicsBehavior::find(*tough);
	REQUIRE(toughPhys != nullptr);
	CHECK(toughPhys->isStunned() == true);
	CHECK(toughPhys->isFlying() == false); // RW 0x89875A never reads the velocity: it stands up where it left the contain

	// Killed passenger: removed from contain, killed by warhead (50 - 120 <= 0), and gets DYING + SPLATTED model conditions.
	const int dyingBit = Construction::modelConditionIndex("DYING");
	const int splatBit = Construction::modelConditionIndex("SPLATTED");
	REQUIRE(dyingBit == 62);
	REQUIRE(splatBit == 122);

	REQUIRE(contain->addToContain(fragile));
	REQUIRE(contain->getContainCount() == 1u);
	fling->triggerForTest();
	CHECK(contain->getContainCount() == 0u);
	CHECK(fragile->isEffectivelyDead() == true);
	CHECK(fragile->testModelCondition((unsigned)dyingBit) == true);
	CHECK(fragile->testModelCondition((unsigned)splatBit) == true);
}

TEST_CASE("FlingPassengerSpecialAbilityUpdate: v2 xfer round-trip and v1 legacy UnportedUpdateModule load")
{
	FlingPassengerWorld world;
	Object *monster = world.unit("TestFlingMonster", 'A', 100.0f, 100.0f);
	REQUIRE(monster != nullptr);
	FlingPassengerSpecialAbilityUpdate *fling = findFlingModule(*monster);
	REQUIRE(fling != nullptr);

	XferSave saver;
	fling->xfer(saver);

	XferLoad loader(saver.data());
	CHECK_NOTHROW(fling->xfer(loader));
	CHECK(loader.atEnd());

	// Version 1 pre-port UnportedUpdateModule shell load compatibility.
	XferSave legacy;
	UnportedUpdateModule legacyShell(monster, nullptr, 1);
	legacyShell.xfer(legacy);

	XferLoad legacyLoader(legacy.data());
	CHECK_NOTHROW(fling->xfer(legacyLoader));
	CHECK(legacyLoader.atEnd());
}

TEST_CASE("FlingPassengerSpecialAbilityUpdate: a landing warhead that is not a weapon is reported and the passenger still leaves the contain")
{
	FlingPassengerWorld world;
	const std::string err = world.w.load("Object TestFlingBadWarhead\n  KindOf = MONSTER\n  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 1000\n  End\n"
										 "  Behavior = TransportContain ModuleTag_Contain\n    Slots = 1\n  End\n"
										 "  Behavior = FlingPassengerSpecialAbilityUpdate ModuleTag_Fling\n    SpecialPowerTemplate = SpecialAbilityFlingPassenger\n"
										 "    FlingPassengerLandingWarhead = MisspelledWarhead\n  End\nEnd\n");
	REQUIRE_MESSAGE(err.empty(), err);
	Object *monster = world.unit("TestFlingBadWarhead", 'A', 100.0f, 100.0f);
	Object *victim = world.unit("TestFlingVictimTough", 'A', 100.0f, 100.0f);
	REQUIRE(monster != nullptr);
	REQUIRE(victim != nullptr);
	monster->getContain()->addToContain(victim);
	REQUIRE(monster->getContain()->getContainCount() == 1u);
	const size_t errors = world.logic->report().errors.size();
	findFlingModule(*monster)->triggerForTest();
	CHECK(monster->getContain()->getContainCount() == 0u);
	CHECK(victim->getBodyModule()->getHealth() == 300.0f);
	REQUIRE(world.logic->report().errors.size() == errors + 1u);
	CHECK(world.logic->report().errors.back() ==
		"FlingPassengerSpecialAbilityUpdate of TestFlingBadWarhead: the FlingPassengerLandingWarhead 'MisspelledWarhead' is not a weapon: nothing is fired");
}
