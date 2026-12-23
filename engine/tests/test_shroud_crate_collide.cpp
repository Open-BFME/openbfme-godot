// OpenBFME. GPL-3.0.
// Unit tests for ShroudCrateCollide (RotWK RW 0x65AFE2; BFME2 0x004BCB26).

#include "doctest.h"

#include "CombatTestUtil.h"
#include "Common/Player.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/ShroudCrateCollide.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/System/ShroudManager.h"

namespace
{
const char *kShroudCrateIni = R"(
Object TestShroudCrate
  KindOf = PRELOAD CAN_CAST_REFLECTIONS IMMOBILE
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 50
  End
  Behavior = ShroudCrateCollide ModuleTag_ShroudCrate
    RequiredKindOf = INFANTRY
  End
End

Object TestScout
  KindOf = PRELOAD SELECTABLE CAN_ATTACK SCORE INFANTRY
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 200
  End
  Behavior = AIUpdateInterface ModuleTag_AI
  End
End
)";

ShroudCrateCollide *findShroudCrate(Object &obj)
{
	for (const std::unique_ptr<BehaviorModule> &m : obj.modules())
	{
		if (auto *c = dynamic_cast<ShroudCrateCollide *>(m.get()))
		{
			return c;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("ShroudCrateCollide: reveals map for collector's player, leaves enemy shrouded, and consumes crate")
{
	combattest::CombatWorld world("");
	const std::string err = world.w.load(kShroudCrateIni, INI_LOAD_OVERWRITE, "shroud_crate.ini");
	REQUIRE_MESSAGE(err.empty(), err);

	ShroudManager shroud(*world.logic);
	shroud.init(50.0f, 0);
	shroud.setExtent(0.0f, 0.0f, 1000.0f, 1000.0f, 50.0f);
	shroud.attach();

	Object *crate = world.unit("TestShroudCrate", 'N', 100.0f, 100.0f);
	Object *scout = world.unit("TestScout", 'A', 100.0f, 100.0f);
	Object *enemy = world.unit("TestScout", 'B', 900.0f, 900.0f);
	REQUIRE(crate != nullptr);
	REQUIRE(scout != nullptr);
	REQUIRE(enemy != nullptr);

	const int playerA = scout->getControllingPlayer()->getPlayerIndex();
	const int playerB = enemy->getControllingPlayer()->getPlayerIndex();
	CHECK(shroud.getStatusAt(playerA, 800.0f, 800.0f) == CELLSHROUD_SHROUDED);
	CHECK(shroud.getStatusAt(playerB, 800.0f, 800.0f) == CELLSHROUD_SHROUDED);

	ShroudCrateCollide *mod = findShroudCrate(*crate);
	REQUIRE(mod != nullptr);
	CHECK(CrateCollide::isCrate(*crate) == true);

	mod->onCollide(scout, scout->getPosition(), nullptr);

	CHECK(mod->everExecuted() == true);
	CHECK(mod->executions() == 1u);
	CHECK(crate->isDestroyed() == true);
	CHECK(shroud.getStatusAt(playerA, 800.0f, 800.0f) == CELLSHROUD_FOGGED);
	CHECK(shroud.getStatusAt(playerB, 800.0f, 800.0f) == CELLSHROUD_SHROUDED);

	shroud.detach();
}

TEST_CASE("ShroudCrateCollide: xfer and crc round-trip cleanly")
{
	combattest::CombatWorld world("");
	const std::string err = world.w.load(kShroudCrateIni, INI_LOAD_OVERWRITE, "shroud_crate.ini");
	REQUIRE_MESSAGE(err.empty(), err);

	Object *crate = world.unit("TestShroudCrate", 'N', 100.0f, 100.0f);
	REQUIRE(crate != nullptr);
	ShroudCrateCollide *mod = findShroudCrate(*crate);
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
