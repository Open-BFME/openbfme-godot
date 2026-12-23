// OpenBFME. GPL-3.0.
// Unit tests for MoneyCrateCollide (RotWK RW 0x65AFAD / 0xC05E14; BFME2 0x004BC9E9).

#include "doctest.h"

#include "CombatTestUtil.h"
#include "Common/Player.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/MoneyCrateCollide.h"
#include "GameLogic/Object/Object.h"

namespace
{
const char *kMoneyCrateIni = R"(
Object TestMoneyCrate
  KindOf = PRELOAD CAN_CAST_REFLECTIONS IMMOBILE
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 50
  End
  Behavior = MoneyCrateCollide ModuleTag_MoneyCrate
    RequiredKindOf = INFANTRY
    MoneyProvided = 250
  End
End

Object TestMoneyCollector
  KindOf = PRELOAD SELECTABLE CAN_ATTACK SCORE INFANTRY
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 200
  End
  Behavior = AIUpdateInterface ModuleTag_AI
  End
End
)";

MoneyCrateCollide *findMoneyCrate(Object &obj)
{
	for (const std::unique_ptr<BehaviorModule> &m : obj.modules())
	{
		if (auto *c = dynamic_cast<MoneyCrateCollide *>(m.get()))
		{
			return c;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("MoneyCrateCollide: deposits MoneyProvided into collector's player and consumes crate")
{
	combattest::CombatWorld world("");
	const std::string err = world.w.load(kMoneyCrateIni, INI_LOAD_OVERWRITE, "money_crate.ini");
	REQUIRE_MESSAGE(err.empty(), err);

	Object *crate = world.unit("TestMoneyCrate", 'N', 100.0f, 100.0f);
	Object *collector = world.unit("TestMoneyCollector", 'A', 100.0f, 100.0f);
	REQUIRE(crate != nullptr);
	REQUIRE(collector != nullptr);

	Player *playerA = collector->getControllingPlayer();
	REQUIRE(playerA != nullptr);
	const std::uint32_t before = playerA->getMoney()->countMoney();

	MoneyCrateCollide *mod = findMoneyCrate(*crate);
	REQUIRE(mod != nullptr);
	CHECK(CrateCollide::isCrate(*crate) == true);

	mod->onCollide(collector, collector->getPosition(), nullptr);

	CHECK(mod->everExecuted() == true);
	CHECK(mod->executions() == 1u);
	CHECK(crate->isDestroyed() == true);
	CHECK(playerA->getMoney()->countMoney() == before + 250u);
}

TEST_CASE("MoneyCrateCollide: xfer and crc round-trip cleanly")
{
	combattest::CombatWorld world("");
	const std::string err = world.w.load(kMoneyCrateIni, INI_LOAD_OVERWRITE, "money_crate.ini");
	REQUIRE_MESSAGE(err.empty(), err);

	Object *crate = world.unit("TestMoneyCrate", 'N', 100.0f, 100.0f);
	REQUIRE(crate != nullptr);
	MoneyCrateCollide *mod = findMoneyCrate(*crate);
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
