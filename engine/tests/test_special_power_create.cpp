// OpenBFME. GPL-3.0.
// Unit tests for SpecialPowerCreate (RotWK RW 0x65AC92; BFME2 0x004B93EF).

#include "doctest.h"

#include "CombatTestUtil.h"
#include "Common/SpecialPower.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/SpecialPowerCreate.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameLogic/Object/Object.h"

namespace
{
const char *kSpecialPowerCreateIni = R"(
SpecialPower SpecialAbilityTestCreatePower
  ReloadTime = 10000
End

Object PowerTower
  KindOf = PRELOAD SELECTABLE STRUCTURE SCORE
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 500
  End
  Behavior = SpecialPowerCreate ModuleTag_SPCreate
  End
  Behavior = SpecialPowerModule ModuleTag_SP
    SpecialPowerTemplate = SpecialAbilityTestCreatePower
  End
End
)";

SpecialPowerCreate *findSpecialPowerCreate(Object &obj)
{
	for (const std::unique_ptr<BehaviorModule> &m : obj.modules())
	{
		if (auto *c = dynamic_cast<SpecialPowerCreate *>(m.get()))
		{
			return c;
		}
	}
	return nullptr;
}

SpecialPowerModuleInterface *findSpecialPower(Object &obj)
{
	for (const std::unique_ptr<BehaviorModule> &m : obj.modules())
	{
		if (SpecialPowerModuleInterface *sp = m->getSpecialPower())
		{
			return sp;
		}
	}
	return nullptr;
}
} // namespace

struct ScopedSpecialPowers
{
	SpecialPowerStore powers;
	SpecialPowerStore *saved = TheSpecialPowerStore;
	explicit ScopedSpecialPowers(combattest::CombatWorld &world)
	{
		TheSpecialPowerStore = &powers;
		world.w.fx.env.blocks.registerBlock("SpecialPower", [](INI *ini) { SpecialPowerStore::parseSpecialPowerDefinitionGlobal(ini); });
	}
	~ScopedSpecialPowers() { TheSpecialPowerStore = saved; }
};

TEST_CASE("SpecialPowerCreate: onBuildComplete starts special power recharge once and ignores repeat calls")
{
	combattest::CombatWorld world("");
	ScopedSpecialPowers scopedPowers(world);
	const std::string err = world.w.load(kSpecialPowerCreateIni, INI_LOAD_OVERWRITE, "sp_create.ini");
	REQUIRE_MESSAGE(err.empty(), err);

	for (int i = 0; i < 5; ++i)
	{
		world.logic->runLogicFrame();
	}
	const unsigned buildFrame = world.logic->getFrame();

	Object *tower = world.unit("PowerTower", 'A', 100.0f, 100.0f);
	REQUIRE(tower != nullptr);

	SpecialPowerCreate *createMod = findSpecialPowerCreate(*tower);
	SpecialPowerModuleInterface *power = findSpecialPower(*tower);
	REQUIRE(createMod != nullptr);
	REQUIRE(power != nullptr);

	// Before onBuildComplete: flag is true and power is ready at buildFrame.
	CHECK(createMod->needToRunOnBuildComplete() == true);
	CHECK(power->getReadyFrame() == buildFrame);

	// First onBuildComplete triggers onSpecialPowerCreation: starts 10000 ms (50 frames at 5 Hz) recharge.
	createMod->onBuildComplete();
	CHECK(createMod->needToRunOnBuildComplete() == false);
	CHECK(power->getReadyFrame() == buildFrame + 50u);

	// Advancing and invoking onBuildComplete again must be a no-op because m_needToRunOnBuildComplete is false.
	for (int i = 0; i < 10; ++i)
	{
		world.logic->runLogicFrame();
	}
	createMod->onBuildComplete();
	CHECK(power->getReadyFrame() == buildFrame + 50u);
}

TEST_CASE("SpecialPowerCreate: xfer and crc round-trip cleanly")
{
	combattest::CombatWorld world("");
	ScopedSpecialPowers scopedPowers(world);
	const std::string err = world.w.load(kSpecialPowerCreateIni, INI_LOAD_OVERWRITE, "sp_create.ini");
	REQUIRE_MESSAGE(err.empty(), err);

	Object *tower = world.unit("PowerTower", 'A', 100.0f, 100.0f);
	REQUIRE(tower != nullptr);
	SpecialPowerCreate *createMod = findSpecialPowerCreate(*tower);
	REQUIRE(createMod != nullptr);

	StateHasher before;
	createMod->crc(before);

	XferSave saved;
	createMod->xfer(saved);

	XferLoad loader(saved.data());
	CHECK_NOTHROW(createMod->xfer(loader));
	CHECK(loader.atEnd());

	StateHasher after;
	createMod->crc(after);
	CHECK(after.value() == before.value());
}
