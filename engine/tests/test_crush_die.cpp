// OpenBFME. GPL-3.0.
// Unit tests for CrushDie (RotWK RW 0x65888F / 0xC06B00; BFME2 Tier-A 0x0048619A / 0x00486327).

#include "doctest.h"

#include "CombatTestUtil.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Damage.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/CrushDie.h"
#include "GameLogic/Object/Object.h"

namespace
{
const char *kCrushDieIni = R"(
Object CrushableCart
  KindOf = PRELOAD SELECTABLE SCORE VEHICLE
  Geometry = BOX
  GeometryMajorRadius = 40.0
  GeometryMinorRadius = 20.0
  GeometryHeight = 15.0
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 100
  End
  Behavior = CrushDie ModuleTag_CrushDie
    TotalCrushSound = Sound_CrushTotal
    FrontEndCrushSound = Sound_CrushFront
    BackEndCrushSound = Sound_CrushBack
    TotalCrushSoundPercent = 100
    FrontEndCrushSoundPercent = 100
    BackEndCrushSoundPercent = 100
  End
End

Object HeavyCrusher
  KindOf = PRELOAD SELECTABLE CAN_ATTACK SCORE CAVALRY
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 500
  End
End
)";

CrushDie *findCrushDie(Object &obj)
{
	for (const std::unique_ptr<BehaviorModule> &m : obj.modules())
	{
		if (auto *d = dynamic_cast<CrushDie *>(m.get()))
		{
			return d;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("CrushDie: front, back, and total crush set model conditions, emit crush sound, and ignore non-crush damage")
{
	combattest::CombatWorld world("");
	const std::string err = world.w.load(kCrushDieIni, INI_LOAD_OVERWRITE, "crush_die.ini");
	REQUIRE_MESSAGE(err.empty(), err);

	const int kFront = CombatNames::modelCondition("FRONTCRUSHED");
	const int kBack = CombatNames::modelCondition("BACKCRUSHED");

	// Non-crush damage is ignored.
	Object *nonCrushed = world.unit("CrushableCart", 'A', 100.0f, 100.0f);
	REQUIRE(nonCrushed != nullptr);
	world.logic->fxEvents().beginFrame();
	nonCrushed->kill(DAMAGE_SLASH, DEATH_NORMAL);
	CHECK(nonCrushed->testModelCondition(kFront) == false);
	CHECK(nonCrushed->testModelCondition(kBack) == false);
	CHECK(world.logic->fxEvents().frameEvents().empty());

	// Front crush: cart faces +X (orientation 0), crusher is at +X (front).
	Object *frontCart = world.unit("CrushableCart", 'A', 200.0f, 100.0f);
	Object *frontCrusher = world.unit("HeavyCrusher", 'B', 225.0f, 100.0f);
	REQUIRE(frontCart != nullptr);
	REQUIRE(frontCrusher != nullptr);
	frontCart->setOrientation(0.0f);
	world.logic->fxEvents().beginFrame();
	DieModuleInterface::Event frontEv{};
	frontEv.sourceId = frontCrusher->getID();
	frontEv.damageType = DAMAGE_CRUSH;
	frontEv.deathType = DEATH_CRUSHED;
	findCrushDie(*frontCart)->onDie(frontEv);
	CHECK(frontCart->testModelCondition(kFront) == true);
	CHECK(frontCart->testModelCondition(kBack) == false);
	int frontSounds = 0;
	for (const FXEvent &ev : world.logic->fxEvents().frameEvents())
	{
		if (ev.kind == FXEvent::OBJECT_SOUND && ev.fxList && *ev.fxList == "Sound_CrushFront")
		{
			++frontSounds;
		}
	}
	CHECK(frontSounds == 1);

	// Back crush: cart faces +X (orientation 0), crusher is at -X (back).
	Object *backCart = world.unit("CrushableCart", 'A', 300.0f, 100.0f);
	Object *backCrusher = world.unit("HeavyCrusher", 'B', 275.0f, 100.0f);
	REQUIRE(backCart != nullptr);
	REQUIRE(backCrusher != nullptr);
	backCart->setOrientation(0.0f);
	world.logic->fxEvents().beginFrame();
	DieModuleInterface::Event backEv{};
	backEv.sourceId = backCrusher->getID();
	backEv.damageType = DAMAGE_CRUSH;
	backEv.deathType = DEATH_CRUSHED;
	findCrushDie(*backCart)->onDie(backEv);
	CHECK(backCart->testModelCondition(kFront) == false);
	CHECK(backCart->testModelCondition(kBack) == true);
	int backSounds = 0;
	for (const FXEvent &ev : world.logic->fxEvents().frameEvents())
	{
		if (ev.kind == FXEvent::OBJECT_SOUND && ev.fxList && *ev.fxList == "Sound_CrushBack")
		{
			++backSounds;
		}
	}
	CHECK(backSounds == 1);

	// Total crush when no crusher source is present.
	Object *totalCart = world.unit("CrushableCart", 'A', 400.0f, 100.0f);
	REQUIRE(totalCart != nullptr);
	world.logic->fxEvents().beginFrame();
	totalCart->kill(DAMAGE_CRUSH, DEATH_CRUSHED);
	CHECK(totalCart->testModelCondition(kFront) == true);
	CHECK(totalCart->testModelCondition(kBack) == true);
	int totalSounds = 0;
	for (const FXEvent &ev : world.logic->fxEvents().frameEvents())
	{
		if (ev.kind == FXEvent::OBJECT_SOUND && ev.fxList && *ev.fxList == "Sound_CrushTotal")
		{
			++totalSounds;
		}
	}
	CHECK(totalSounds == 1);
}

TEST_CASE("CrushDie: xfer and crc round-trip cleanly")
{
	combattest::CombatWorld world("");
	const std::string err = world.w.load(kCrushDieIni, INI_LOAD_OVERWRITE, "crush_die.ini");
	REQUIRE_MESSAGE(err.empty(), err);

	Object *cart = world.unit("CrushableCart", 'A', 100.0f, 100.0f);
	REQUIRE(cart != nullptr);
	CrushDie *mod = findCrushDie(*cart);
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
