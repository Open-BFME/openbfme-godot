// OpenBFME unit tests. GPL-3.0.
// DynamicShroudClearingRangeUpdate (RW 0x64CAE2 / RW 0xC62648; BFME2 0x0048B067 / 0x0048B33F / 0x0048B505):
// tests INI parsing (including GridDecalTemplate), grow -> sustain -> shrink -> done -> sleeping transitions,
// Object::setShroudClearingRange updates, and xfer round-trip.

#include "doctest.h"

#include "CombatTestUtil.h"

#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/DynamicShroudClearingRangeUpdate.h"
#include "GameLogic/Object/Object.h"

#include <cstdint>
#include <string>
#include <vector>

namespace
{
// At 5 Hz (200 ms/frame):
//   GrowDelay = 200 ms (1 frame), GrowTime = 400 ms (2 frames)
//   ShrinkDelay = 800 ms (4 frames), ShrinkTime = 400 ms (2 frames)
//   Total m_stateCountDown = 4 + 2 = 6 frames:
//     m_growStartDeadline   = 6 - 1 = 5
//     m_sustainDeadline     = 5 - 2 = 3
//     m_shrinkStartDeadline = 6 - 4 = 2
//   FinalVision = 50.0, native ShroudClearingRange = 100.0
//   ChangeInterval = 0, GrowInterval = 0 (update every frame)
const char kDynamicShroudINI[] =
	"Object TestDynamicReveal\n"
	"  KindOf = IMMOBILE NO_COLLIDE\n"
	"  VisionRange = 100.0\n"
	"  ShroudClearingRange = 100.0\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"  Behavior = DynamicShroudClearingRangeUpdate ModuleTag_DSCRU\n"
	"    ChangeInterval = 0\n"
	"    GrowInterval = 0\n"
	"    GrowDelay = 200\n"
	"    GrowTime = 400\n"
	"    ShrinkDelay = 800\n"
	"    ShrinkTime = 400\n"
	"    FinalVision = 50.0\n"
	"    GridDecalTemplate\n"
	"      Texture = SCCSpySat\n"
	"      Style = SHADOW_ALPHA_DECAL\n"
	"      OpacityMin = 50%\n"
	"      OpacityMax = 100%\n"
	"      OnlyVisibleToOwningPlayer = Yes\n"
	"    End\n"
	"  End\n"
	"End\n";

struct DynamicShroudWorld : combattest::CombatWorld
{
	DynamicShroudWorld()
	{
		const std::string err = w.load(kDynamicShroudINI);
		REQUIRE_MESSAGE(err.empty(), err);
	}
};

DynamicShroudClearingRangeUpdate *findDscru(Object &o)
{
	for (const std::unique_ptr<BehaviorModule> &m : o.modules())
	{
		if (auto *u = dynamic_cast<DynamicShroudClearingRangeUpdate *>(m.get()))
		{
			return u;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("DynamicShroudClearingRangeUpdate: grow, sustain, shrink, done, and sleeping state machine")
{
	DynamicShroudWorld world;
	Object *obj = world.spawn("TestDynamicReveal", 0, 50.0f, 50.0f);
	REQUIRE(obj != nullptr);

	DynamicShroudClearingRangeUpdate *mod = findDscru(*obj);
	REQUIRE(mod != nullptr);

	CHECK(mod->state() == DynamicShroudClearingRangeUpdate::DSCRU_NOT_STARTED_YET);
	CHECK(mod->nativeClearingRange() == 100.0f);
	CHECK(mod->currentClearingRange() == 0.0f);
	CHECK(mod->stateCountDown() == 6);

	// Frame 1 (countdown 6 > 5): NOT_STARTED_YET, range stays 0, countdown -> 5.
	world.logic->runLogicFrame();
	CHECK(mod->state() == DynamicShroudClearingRangeUpdate::DSCRU_NOT_STARTED_YET);
	CHECK(mod->currentClearingRange() == 0.0f);

	// Frame 2 (countdown 5 <= growStartDeadline 5): GROWING, +100/2 = 50, countdown -> 4.
	world.logic->runLogicFrame();
	CHECK(mod->state() == DynamicShroudClearingRangeUpdate::DSCRU_GROWING);
	CHECK(mod->currentClearingRange() == 50.0f);
	CHECK(obj->hasShroudClearingRange() == true);
	CHECK(obj->shroudClearingRangeOverride() == 50.0f);

	// Frame 3 (countdown 4 <= 5): GROWING, +50 = 100 >= native -> transitions to SUSTAINING, countdown -> 3.
	world.logic->runLogicFrame();
	CHECK(mod->state() == DynamicShroudClearingRangeUpdate::DSCRU_SUSTAINING);
	CHECK(mod->currentClearingRange() == 100.0f);
	CHECK(obj->shroudClearingRangeOverride() == 100.0f);

	// Frame 4 (countdown 3 <= sustainDeadline 3): SUSTAINING, range stays 100, countdown -> 2.
	world.logic->runLogicFrame();
	CHECK(mod->state() == DynamicShroudClearingRangeUpdate::DSCRU_SUSTAINING);
	CHECK(mod->currentClearingRange() == 100.0f);
	CHECK(obj->shroudClearingRangeOverride() == 100.0f);

	// Frame 5 (countdown 2 <= shrinkStartDeadline 2): SHRINKING, 100 - (100-50)/2 = 75, countdown -> 1.
	world.logic->runLogicFrame();
	CHECK(mod->state() == DynamicShroudClearingRangeUpdate::DSCRU_SHRINKING);
	CHECK(mod->currentClearingRange() == 75.0f);
	CHECK(obj->shroudClearingRangeOverride() == 75.0f);

	// Frame 6 (countdown 1 <= 2): SHRINKING, 75 - 25 = 50, countdown -> 0.
	world.logic->runLogicFrame();
	CHECK(mod->state() == DynamicShroudClearingRangeUpdate::DSCRU_SHRINKING);
	CHECK(mod->currentClearingRange() == 50.0f);
	CHECK(obj->shroudClearingRangeOverride() == 50.0f);

	// Frame 7 (countdown 0 <= 0): DONE_FOREVER -> sets FinalVision (50) and transitions to SLEEPING.
	world.logic->runLogicFrame();
	CHECK(mod->state() == DynamicShroudClearingRangeUpdate::DSCRU_SLEEPING);
	CHECK(mod->currentClearingRange() == 50.0f);
	CHECK(obj->shroudClearingRangeOverride() == 50.0f);

	// Subsequent frame stays SLEEPING with range unchanged.
	world.logic->runLogicFrame();
	CHECK(mod->state() == DynamicShroudClearingRangeUpdate::DSCRU_SLEEPING);
	CHECK(mod->currentClearingRange() == 50.0f);
}

TEST_CASE("DynamicShroudClearingRangeUpdate: xfer round-trips live state mid-transition")
{
	DynamicShroudWorld world;
	Object *obj = world.spawn("TestDynamicReveal", 0, 50.0f, 50.0f);
	REQUIRE(obj != nullptr);
	DynamicShroudClearingRangeUpdate *mod = findDscru(*obj);
	REQUIRE(mod != nullptr);

	// Advance 2 frames into GROWING (range 50, countdown 4).
	world.logic->runLogicFrame();
	world.logic->runLogicFrame();
	CHECK(mod->state() == DynamicShroudClearingRangeUpdate::DSCRU_GROWING);
	CHECK(mod->currentClearingRange() == 50.0f);
	CHECK(mod->stateCountDown() == 4);

	XferSave saver;
	mod->xfer(saver);
	const std::vector<std::uint8_t> bytes = saver.data();

	// Advance to SLEEPING, then restore the saved GROWING state.
	for (int i = 0; i < 6; ++i)
	{
		world.logic->runLogicFrame();
	}
	CHECK(mod->state() == DynamicShroudClearingRangeUpdate::DSCRU_SLEEPING);

	XferLoad loader(bytes);
	mod->xfer(loader);
	CHECK(loader.atEnd() == true);
	CHECK(mod->state() == DynamicShroudClearingRangeUpdate::DSCRU_GROWING);
	CHECK(mod->currentClearingRange() == 50.0f);
	CHECK(mod->stateCountDown() == 4);
}

TEST_CASE("DynamicShroudClearingRangeUpdate: GridDecalTemplate takes RotWK's 17 shadow names and the RadiusDecalTemplate defaults")
{
	combattest::CombatWorld world("");
	const auto decalOf = [&](const std::string &name, const std::string &fields) {
		const std::string err = world.w.load("Object " + name + "\n  KindOf = STRUCTURE\n  Behavior = DynamicShroudClearingRangeUpdate ModuleTag_DSCRU\n    GridDecalTemplate\n" +
			fields + "    End\n  End\nEnd\n");
		REQUIRE_MESSAGE(err.empty(), err);
		Object *obj = world.spawn(name.c_str(), 0, 50.0f, 50.0f);
		REQUIRE(obj != nullptr);
		DynamicShroudClearingRangeUpdate *mod = findDscru(*obj);
		REQUIRE(mod != nullptr);
		return static_cast<const DynamicShroudClearingRangeUpdateModuleData *>(mod->getModuleData())->m_gridDecalTemplate;
	};
	const DynamicShroudGridDecalData defaults = decalOf("TestDecalDefaults", "      Texture = SCCSpySat\n"); // RW 0x732888
	CHECK(defaults.style == 0x20u);
	CHECK(defaults.onlyVisibleToOwningPlayer == true);
	CHECK(defaults.opacityThrobTime == 1000.0f);
	// RW 0xDA37F8: the names' bits
	CHECK(decalOf("TestDecalDynamic", "      Style = SHADOW_ALPHA_DECAL_DYNAMIC\n").style == 0x400u);
	CHECK(decalOf("TestDecalAdditive", "      Style = SHADOW_ADDITIVE_DECAL_DYNAMIC\n").style == 0x800u);
	CHECK(decalOf("TestDecalMerge", "      Style = SHADOW_VOLUME_NEW SHADOW_MERGE_DECAL\n").style == 0x1004u);
	CHECK(decalOf("TestDecalLast", "      Style = SHADOW_SUBTRACT_DECAL_DYNAMIC\n").style == 0x10000u);
	// a Zero Hour name RotWK does not have
	const std::string err = world.w.load("Object TestDecalZH\n  KindOf = STRUCTURE\n  Behavior = DynamicShroudClearingRangeUpdate ModuleTag_DSCRU\n    GridDecalTemplate\n"
										 "      Style = SHADOW_PROJECTION\n    End\n  End\nEnd\n");
	CHECK_MESSAGE(!err.empty(), "SHADOW_PROJECTION is not a RotWK shadow name");
}

TEST_CASE("DynamicShroudClearingRangeUpdate: without a shroud manager the plain template range is used and reported (S-7778); a finished module still wakes every frame (RW 0x88EB70)")
{
	DynamicShroudWorld world;
	REQUIRE(world.logic->shroud() == nullptr);
	Object *obj = world.spawn("TestDynamicReveal", 0, 50.0f, 50.0f);
	REQUIRE(obj != nullptr);
	DynamicShroudClearingRangeUpdate *mod = findDscru(*obj);
	REQUIRE(mod != nullptr);
	CHECK(mod->nativeClearingRange() == 100.0f);
	int noted = 0;
	for (const auto &hit : world.logic->notedStopHits())
	{
		noted += hit.first.rfind("[S-7778]", 0) == 0 ? (int)hit.second : 0;
	}
	CHECK(noted == 1); // read once, by the constructor (RW 0x88E7A5)

	for (int i = 0; i < 20; ++i)
	{
		world.logic->runLogicFrame();
	}
	REQUIRE(mod->state() == DynamicShroudClearingRangeUpdate::DSCRU_SLEEPING);
	noted = 0;
	for (const auto &hit : world.logic->notedStopHits())
	{
		noted += hit.first.rfind("[S-7779]", 0) == 0 ? (int)hit.second : 0;
	}
	CHECK(noted == 1); // once a module, at its first update
	const UnsignedInt next = mod->friend_getNextCallFrame();
	world.logic->runLogicFrame();
	CHECK(mod->friend_getNextCallFrame() == next + 1u);
}
