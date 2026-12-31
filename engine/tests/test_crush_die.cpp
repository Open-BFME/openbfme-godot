// OpenBFME. GPL-3.0.
// Unit tests for CrushDie (RotWK RW 0x65888F / 0xC06B00; onDie RW 0x8895D8, location check RW 0x88944B).

#include "doctest.h"

#include "CombatTestUtil.h"
#include "Common/RandomValue.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/ContainParseHooks.h"
#include "GameLogic/Damage.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/CrushDie.h"
#include "GameLogic/Object/Object.h"

#include <functional>
#include <string>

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

// the INI's audio lookup for the synthetic world (restored at the end)
struct SoundTable
{
	std::function<bool(const std::string &)> saved = TheContainParseHooks().audioEventExists;
	SoundTable()
	{
		TheContainParseHooks().audioEventExists = [](const std::string &n) { return n == "Sound_CrushTotal" || n == "Sound_CrushFront" || n == "Sound_CrushBack"; };
	}
	~SoundTable() { TheContainParseHooks().audioEventExists = saved; }
};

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
	SoundTable sounds;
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
	SoundTable sounds;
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

TEST_CASE("CrushDie: the crush sounds are audio events (RW 0x73B217): NoSound clears and draws nothing, an unknown event fails the load")
{
	SoundTable sounds;
	const auto objectWith = [](const std::string &sound) {
		return "Object SoundCart\n  KindOf = PRELOAD SELECTABLE SCORE VEHICLE\n  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n"
			   "  Behavior = CrushDie ModuleTag_CrushDie\n    TotalCrushSound = " + sound + "\n  End\nEnd\n";
	};
	{
		combattest::CombatWorld world("");
		const std::string err = world.w.load(objectWith("nosound"), INI_LOAD_OVERWRITE, "crush_die.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		Object *cart = world.unit("SoundCart", 'A', 100.0f, 100.0f);
		Object *twin = world.unit("SoundCart", 'A', 200.0f, 100.0f);
		REQUIRE(cart != nullptr);
		REQUIRE(twin != nullptr);
		world.logic->fxEvents().beginFrame();
		DieModuleInterface::Event ev{};
		ev.damageType = DAMAGE_CRUSH;
		ev.deathType = DEATH_CRUSHED;
		const GameLogicRandom::Seed before = world.logic->random().seedArray();
		findCrushDie(*cart)->onDie(ev);
		CHECK(world.logic->random().seedArray() == before); // RW 0x889639: no sound, no draw
		CHECK(world.logic->fxEvents().frameEvents().empty());
		CHECK(cart->testModelCondition(CombatNames::modelCondition("FRONTCRUSHED")) == true);
	}
	{
		combattest::CombatWorld world("");
		const std::string err = world.w.load(objectWith("Sound_Misspelled"), INI_LOAD_OVERWRITE, "crush_die.ini");
		CHECK_MESSAGE(err.find("Invalid Sound 'Sound_Misspelled'") != std::string::npos, err);
	}
}

TEST_CASE("CrushDie: the crush points lie at half the victim's bounding circle (RW 0x889486), 0.005 for a victim without a shape (RW 0xAD2874)")
{
	SoundTable sounds;
	combattest::CombatWorld world("");
	const std::string err = world.w.load(std::string(kCrushDieIni) +
		"Object WideCart\n  KindOf = VEHICLE\n  Geometry = BOX\n  GeometryMajorRadius = 10.0\n  GeometryMinorRadius = 30.0\n  GeometryHeight = 15.0\n"
		"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n  Behavior = CrushDie ModuleTag_CrushDie\n  End\nEnd\n"
		"Object ShapelessCart\n  KindOf = VEHICLE\n"
		"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n  Behavior = CrushDie ModuleTag_CrushDie\n  End\nEnd\n",
		INI_LOAD_OVERWRITE, "crush_die.ini");
	REQUIRE_MESSAGE(err.empty(), err);
	const int kFront = CombatNames::modelCondition("FRONTCRUSHED"), kBack = CombatNames::modelCondition("BACKCRUSHED");
	struct Case
	{
		const char *cart;
		float ahead;
		bool back; ///< crushed as a whole, not only in front
	};
	float y = 100.0f;
	// WideCart: circle sqrt(10^2 + 30^2) = 31.6, its front point 15.8 ahead: nearer than the centre from 7.9 on (from 2.5 with the major radius)
	for (const Case &c : { Case{ "WideCart", 6.0f, true }, Case{ "WideCart", 9.0f, false }, Case{ "ShapelessCart", 0.25f, false } })
	{
		CAPTURE(c.cart);
		CAPTURE(c.ahead);
		Object *cart = world.unit(c.cart, 'A', 200.0f, y);
		Object *crusher = world.unit("HeavyCrusher", 'B', 200.0f + c.ahead, y);
		y += 100.0f;
		REQUIRE(cart != nullptr);
		REQUIRE(crusher != nullptr);
		cart->setOrientation(0.0f);
		DieModuleInterface::Event ev{};
		ev.sourceId = crusher->getID();
		ev.damageType = DAMAGE_CRUSH;
		ev.deathType = DEATH_CRUSHED;
		findCrushDie(*cart)->onDie(ev);
		CHECK(cart->testModelCondition(kFront) == true);
		CHECK(cart->testModelCondition(kBack) == c.back);
	}
}
