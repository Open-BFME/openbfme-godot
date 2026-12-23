// OpenBFME unit tests. GPL-3.0.
// OathbreakersFadeAwayBehavior (RW 0x6506f8 / 0x65469c / 0xc6ff84; BFME2 0x004B8A28 / 0x004B8A8A / 0x004B8AE1 / 0x004B8B0F / 0x004B8B41):
// FadeOutTime parsing, sleep cadence before/during OATH_FULLFILLED, unselectable + aiBusy on non-horde-member,
// deterministic opacity countdown and destruction with producer horde notification, crc sensitivity, v2 xfer
// round-trip, and v1 pre-port UnportedUpdateModule save-migration load.

#include "doctest.h"

#include "CombatTestUtil.h"

#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/Construction.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/OathbreakersFadeAwayBehavior.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"

#include <string>

namespace
{
const char kFadeAwayINI[] =
	"Object TestFadingUnit\n"
	"  KindOf = INFANTRY SELECTABLE CAN_ATTACK\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 200\n"
	"  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"  End\n"
	"  Behavior = OathbreakersFadeAwayBehavior ModuleTag_Fade\n"
	"    FadeOutTime = 800\n"
	"  End\n"
	"End\n"
	"Object TestFadingHordeMember\n"
	"  KindOf = INFANTRY SELECTABLE CAN_ATTACK\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 200\n"
	"  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"  End\n"
	"  Behavior = OathbreakersFadeAwayBehavior ModuleTag_Fade\n"
	"    FadeOutTime = 400\n"
	"  End\n"
	"End\n"
	"Object TestFadingHorde\n"
	"  KindOf = HORDE MELEE_HORDE SELECTABLE CAN_ATTACK\n"
	"  Body = ImmortalBody ModuleTag_Body\n"
	"    MaxHealth = 1\n"
	"  End\n"
	"  Behavior = HordeAIUpdate ModuleTag_AI\n"
	"  End\n"
	"  Behavior = HordeContain ModuleTag_HordeContain\n"
	"    Slots = 2\n"
	"    InitialPayload = TestFadingHordeMember 2\n"
	"    RankInfo = RankNumber:1 UnitType:TestFadingHordeMember Position:X:10 Y:0 Position:X:-10 Y:0\n"
	"  End\n"
	"End\n";

struct FadeAwayWorld : combattest::CombatWorld
{
	FadeAwayWorld()
	{
		const std::string err = w.load(kFadeAwayINI);
		REQUIRE_MESSAGE(err.empty(), err);
	}
};

OathbreakersFadeAwayBehavior *findFadeModule(Object &o)
{
	for (const std::unique_ptr<BehaviorModule> &m : o.modules())
	{
		if (auto *f = dynamic_cast<OathbreakersFadeAwayBehavior *>(m.get()))
		{
			return f;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("OathbreakersFadeAwayBehavior: parses FadeOutTime, marks non-horde unit unselectable, counts down opacity, and destroys object")
{
	FadeAwayWorld world;
	Object *unit = world.unit("TestFadingUnit", 'A', 100.0f, 100.0f);
	REQUIRE(unit != nullptr);
	OathbreakersFadeAwayBehavior *fade = findFadeModule(*unit);
	REQUIRE(fade != nullptr);

	// 800 ms at 5 logic frames/sec = 4 frames (exact 0.25f step).
	CHECK(fade->fadeData()->m_fadeOutTime == 4u);
	CHECK(fade->isFading() == false);
	CHECK(fade->opacity() == 1.0f);

	const int oathBit = Construction::modelConditionIndex("OATH_FULLFILLED");
	const int unselBit = ObjectTemplateInfoBuilder::objectStatusIndex("UNSELECTABLE");
	REQUIRE(oathBit == 215);
	REQUIRE(unselBit == 3);

	// Before OATH_FULLFILLED, update keeps opacity at 1.0f and sleeps 5 frames.
	CHECK(fade->update() == (UpdateSleepTime)LOGICFRAMES_PER_SECOND);
	CHECK(fade->isFading() == false);
	CHECK(fade->opacity() == 1.0f);
	CHECK(unit->testStatus((unsigned)unselBit) == false);

	// Set OATH_FULLFILLED: first update marks fading + UNSELECTABLE and decrements opacity by 0.25f.
	unit->setModelConditionState(oathBit, true);
	CHECK(fade->update() == UPDATE_SLEEP_NONE);
	CHECK(fade->isFading() == true);
	CHECK(unit->testStatus((unsigned)unselBit) == true);
	CHECK(fade->opacity() == 0.75f);
	CHECK(unit->isDestroyed() == false);

	// 3 more updates bring opacity down to 0.0f (still alive until strictly < 0.0f per BFME2 0x004B8B41).
	for (int i = 0; i < 3; ++i)
	{
		fade->update();
	}
	CHECK(fade->opacity() == 0.0f);
	CHECK(unit->isDestroyed() == false);

	// Next update crosses below 0.0f, clamps to 0.0f, and destroys the object.
	fade->update();
	CHECK(fade->opacity() == 0.0f);
	CHECK(unit->isDestroyed() == true);
}

TEST_CASE("OathbreakersFadeAwayBehavior: horde member keeps selectability and notifies producer horde contain on fade completion")
{
	FadeAwayWorld world;
	Object *horde = world.unit("TestFadingHorde", 'A', 100.0f, 100.0f);
	REQUIRE(horde != nullptr);
	ContainModuleInterface *contain = horde->getContain();
	REQUIRE(contain != nullptr);
	REQUIRE(contain->getContainCount() == 2u);

	Object *member = const_cast<Object *>(contain->getContainedItemsList()->front());
	REQUIRE(member != nullptr);
	OathbreakersFadeAwayBehavior *fade = findFadeModule(*member);
	REQUIRE(fade != nullptr);
	CHECK(fade->fadeData()->m_fadeOutTime == 2u); // 400 ms = 2 frames

	const int oathBit = Construction::modelConditionIndex("OATH_FULLFILLED");
	const int unselBit = ObjectTemplateInfoBuilder::objectStatusIndex("UNSELECTABLE");
	REQUIRE(oathBit == 215);
	REQUIRE(unselBit == 3);

	member->setModelConditionState(oathBit, true);
	// Update 1: 1.0 -> 0.5; HORDE_MEMBER skips UNSELECTABLE (BFME2 0x004B8B0F).
	fade->update();
	CHECK(fade->isFading() == true);
	CHECK(member->testStatus((unsigned)unselBit) == false);
	CHECK(fade->opacity() == 0.5f);

	// Update 2: 0.5 -> 0.0; still alive.
	fade->update();
	CHECK(fade->opacity() == 0.0f);
	CHECK(contain->getContainCount() == 2u);

	// Update 3: 0.0 -> -0.5 -> clamped 0.0, removes member from producer horde and destroys it.
	fade->update();
	CHECK(fade->opacity() == 0.0f);
	CHECK(member->isDestroyed() == true);
	CHECK(contain->getContainCount() == 1u);
}

TEST_CASE("OathbreakersFadeAwayBehavior: crc sensitivity, v2 xfer round-trip, and v1 legacy UnportedUpdateModule load")
{
	FadeAwayWorld world;
	Object *unit = world.unit("TestFadingUnit", 'A', 120.0f, 120.0f);
	REQUIRE(unit != nullptr);
	OathbreakersFadeAwayBehavior *fade = findFadeModule(*unit);
	REQUIRE(fade != nullptr);

	StateHasher hBefore;
	fade->crc(hBefore);

	const int oathBit = Construction::modelConditionIndex("OATH_FULLFILLED");
	REQUIRE(oathBit == 215);
	unit->setModelConditionState(oathBit, true);
	fade->update();
	CHECK(fade->isFading() == true);
	CHECK(fade->opacity() == 0.75f);

	StateHasher hAfter;
	fade->crc(hAfter);
	CHECK(hBefore.value() != hAfter.value());

	// Save v2, advance state, then load v2 back.
	XferSave saver;
	fade->xfer(saver);

	fade->update();
	CHECK(fade->opacity() == 0.5f);

	XferLoad loader(saver.data());
	fade->xfer(loader);
	CHECK(loader.atEnd());
	CHECK(fade->isFading() == true);
	CHECK(fade->opacity() == 0.75f);

	// Version 1 pre-port UnportedUpdateModule shell load compatibility.
	XferSave legacy;
	UnportedUpdateModule legacyShell(unit, nullptr, 1);
	legacyShell.xfer(legacy);

	XferLoad legacyLoader(legacy.data());
	CHECK_NOTHROW(fade->xfer(legacyLoader));
	CHECK(legacyLoader.atEnd());
	CHECK(fade->isFading() == false);
	CHECK(fade->opacity() == 1.0f);
}
