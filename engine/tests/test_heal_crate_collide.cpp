// OpenBFME. GPL-3.0.
// Unit tests for HealCrateCollide (RotWK RW 0x65AF78; execute RW 0x8C0A02, BFME2 0x8BC8B9).

#include "doctest.h"

#include "CombatTestUtil.h"
#include "Common/Audio/AudioEntryPoints.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Module/HealCrateCollide.h"
#include "GameLogic/Object/Object.h"

namespace
{
const char *kHealCrateIni = R"(
Object TestHealCrate
  KindOf = PRELOAD CAN_CAST_REFLECTIONS IMMOBILE
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 50
  End
  Behavior = HealCrateCollide ModuleTag_HealCrate
    RequiredKindOf = INFANTRY
  End
End

Object TestSoldier
  KindOf = PRELOAD SELECTABLE CAN_ATTACK SCORE INFANTRY
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 200
  End
  Behavior = AIUpdateInterface ModuleTag_AI
  End
End
)";

HealCrateCollide *findHealCrate(Object &obj)
{
	for (const std::unique_ptr<BehaviorModule> &m : obj.modules())
	{
		if (auto *c = dynamic_cast<HealCrateCollide *>(m.get()))
		{
			return c;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("HealCrateCollide: heals all player units on collision, leaves enemy units damaged, and consumes crate")
{
	combattest::CombatWorld world("");
	const std::string err = world.w.load(kHealCrateIni, INI_LOAD_OVERWRITE, "heal_crate.ini");
	REQUIRE_MESSAGE(err.empty(), err);

	Object *crate = world.unit("TestHealCrate", 'N', 100.0f, 100.0f);
	Object *picker = world.unit("TestSoldier", 'A', 100.0f, 100.0f);
	Object *ally = world.unit("TestSoldier", 'A', 250.0f, 100.0f);
	Object *enemy = world.unit("TestSoldier", 'B', 300.0f, 100.0f);
	REQUIRE(crate != nullptr);
	REQUIRE(picker != nullptr);
	REQUIRE(ally != nullptr);
	REQUIRE(enemy != nullptr);

	picker->getBodyModule()->setInitialHealth(40);
	ally->getBodyModule()->setInitialHealth(50);
	enemy->getBodyModule()->setInitialHealth(50);
	CHECK(picker->getBodyModule()->getHealth() == 80.0f);
	CHECK(ally->getBodyModule()->getHealth() == 100.0f);
	CHECK(enemy->getBodyModule()->getHealth() == 100.0f);

	HealCrateCollide *mod = findHealCrate(*crate);
	REQUIRE(mod != nullptr);
	CHECK(CrateCollide::isCrate(*crate) == true);

	const std::uint64_t soundsBefore = AudioApi::callsWithoutAudio();
	mod->onCollide(picker, picker->getPosition(), nullptr);
	CHECK(AudioApi::callsWithoutAudio() == soundsBefore + 1u); // MiscAudio's CrateHeal (no audio is bound here: the request is counted)

	CHECK(mod->everExecuted() == true);
	CHECK(mod->executions() == 1u);
	CHECK(crate->isDestroyed() == true);
	CHECK(picker->getBodyModule()->getHealth() == 200.0f);
	CHECK(ally->getBodyModule()->getHealth() == 200.0f);
	CHECK(enemy->getBodyModule()->getHealth() == 100.0f);
}

TEST_CASE("HealCrateCollide: xfer and crc round-trip cleanly")
{
	combattest::CombatWorld world("");
	const std::string err = world.w.load(kHealCrateIni, INI_LOAD_OVERWRITE, "heal_crate.ini");
	REQUIRE_MESSAGE(err.empty(), err);

	Object *crate = world.unit("TestHealCrate", 'N', 100.0f, 100.0f);
	REQUIRE(crate != nullptr);
	HealCrateCollide *mod = findHealCrate(*crate);
	REQUIRE(mod != nullptr);

	StateHasher before;
	mod->crc(before);

	XferSave saved;
	mod->xfer(saved);

	XferLoad loader(saved.data());
	CHECK_NOTHROW(mod->xfer(loader));
	CHECK(loader.atEnd());

	StateHasher after;
	mod->crc(after);
	CHECK(after.value() == before.value());
}
