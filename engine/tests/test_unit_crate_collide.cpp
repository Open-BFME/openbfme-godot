// OpenBFME. GPL-3.0.
// Unit tests for UnitCrateCollide (RotWK RW 0x65B017 / 0xC05E4C; BFME2 0x004BCCBD).

#include "doctest.h"

#include "CombatTestUtil.h"
#include "Common/Audio/AudioEntryPoints.h"
#include "Common/Player.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/UnitCrateCollide.h"
#include "GameLogic/Object/Object.h"

namespace
{
const char *kUnitCrateIni = R"(
Object TestUnitCrate
  KindOf = PRELOAD CAN_CAST_REFLECTIONS IMMOBILE
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 50
  End
  Behavior = UnitCrateCollide ModuleTag_UnitCrate
    RequiredKindOf = INFANTRY
    UnitCount = 2
    UnitName = TestBonusSoldier
  End
End

Object TestCratePicker
  KindOf = PRELOAD SELECTABLE CAN_ATTACK SCORE INFANTRY
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 200
  End
  Behavior = AIUpdateInterface ModuleTag_AI
  End
End

Object TestBonusSoldier
  KindOf = PRELOAD SELECTABLE CAN_ATTACK SCORE INFANTRY
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 150
  End
End
)";

UnitCrateCollide *findUnitCrate(Object &obj)
{
	for (const std::unique_ptr<BehaviorModule> &m : obj.modules())
	{
		if (auto *c = dynamic_cast<UnitCrateCollide *>(m.get()))
		{
			return c;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("UnitCrateCollide: spawns UnitCount instances of UnitName for collector's player and consumes crate")
{
	combattest::CombatWorld world("");
	const std::string err = world.w.load(kUnitCrateIni, INI_LOAD_OVERWRITE, "unit_crate.ini");
	REQUIRE_MESSAGE(err.empty(), err);

	Object *crate = world.unit("TestUnitCrate", 'N', 100.0f, 100.0f);
	Object *picker = world.unit("TestCratePicker", 'A', 100.0f, 100.0f);
	REQUIRE(crate != nullptr);
	REQUIRE(picker != nullptr);
	picker->setOrientation(1.25f);

	UnitCrateCollide *mod = findUnitCrate(*crate);
	REQUIRE(mod != nullptr);
	CHECK(CrateCollide::isCrate(*crate) == true);

	const std::uint64_t audioCallsBefore = AudioApi::callsWithoutAudio();
	mod->onCollide(picker, picker->getPosition(), nullptr);

	CHECK(mod->everExecuted() == true);
	CHECK(mod->executions() == 1u);
	CHECK(crate->isDestroyed() == true);
	CHECK(AudioApi::callsWithoutAudio() == audioCallsBefore + 1u);

	int spawnedCount = 0;
	for (Object *obj = world.logic->getFirstObject(); obj; obj = obj->getNextObject())
	{
		if (obj->getTemplate() && obj->getTemplate()->getName() == "TestBonusSoldier")
		{
			++spawnedCount;
			CHECK(obj->getControllingPlayer() == picker->getControllingPlayer());
			CHECK(obj->getOrientation() == 1.25f);
			const float dx = obj->getPosition()->x - 100.0f;
			const float dy = obj->getPosition()->y - 100.0f;
			CHECK(dx * dx + dy * dy <= 20.0f * 20.0f + 0.01f); // tolerance: FindPosition::findPositionAround spreads spawns within maxRadius = 20.0 around (100, 100)
		}
	}
	CHECK(spawnedCount == 2);
}

TEST_CASE("UnitCrateCollide: xfer and crc round-trip cleanly")
{
	combattest::CombatWorld world("");
	const std::string err = world.w.load(kUnitCrateIni, INI_LOAD_OVERWRITE, "unit_crate.ini");
	REQUIRE_MESSAGE(err.empty(), err);

	Object *crate = world.unit("TestUnitCrate", 'N', 100.0f, 100.0f);
	REQUIRE(crate != nullptr);
	UnitCrateCollide *mod = findUnitCrate(*crate);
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
