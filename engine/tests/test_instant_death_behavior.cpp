// OpenBFME. GPL-3.0.
// Unit tests for InstantDeathBehavior (RotWK RW 0x657ED2 / 0xC587A8; onDie RW 0x85FFC9, BFME2 0x85CF9B).

#include "doctest.h"

#include "CombatTestUtil.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/ContainParseHooks.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/InstantDeathBehavior.h"
#include "GameLogic/Object/Object.h"

#include <functional>
#include <string>
#include <vector>

namespace
{
const char *kInstantDeathIni = R"(
Object InstantVictim
  KindOf = PRELOAD SELECTABLE CAN_ATTACK SCORE INFANTRY
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 100
  End
  Behavior = InstantDeathBehavior ModuleTag_InstantDie
    DeathTypes = ALL -BURNED
    FX = FX_TestInstantBoom
    Sound = Sound_TestInstantPop
  End
End
)";

// the INI's audio lookup for the synthetic world (restored at the end)
struct SoundTable
{
	std::function<bool(const std::string &)> saved = TheContainParseHooks().audioEventExists;
	SoundTable()
	{
		TheContainParseHooks().audioEventExists = [](const std::string &n) { return n == "Sound_TestInstantPop"; };
	}
	~SoundTable() { TheContainParseHooks().audioEventExists = saved; }
};

InstantDeathBehavior *findInstantDeath(Object &obj)
{
	for (const std::unique_ptr<BehaviorModule> &m : obj.modules())
	{
		if (auto *d = dynamic_cast<InstantDeathBehavior *>(m.get()))
		{
			return d;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("InstantDeathBehavior: emits FX and Sound, destroys object on matching death, and skips excluded DeathTypes")
{
	SoundTable sounds;
	combattest::CombatWorld world("");
	const std::string err = world.w.load(kInstantDeathIni, INI_LOAD_OVERWRITE, "instant_death.ini");
	REQUIRE_MESSAGE(err.empty(), err);

	// Excluded death type (DEATH_BURNED): InstantDeathBehavior does not run and object is not queued for destruction.
	Object *burned = world.unit("InstantVictim", 'A', 100.0f, 100.0f);
	REQUIRE(burned != nullptr);
	const ObjectID burnedID = burned->getID();
	world.logic->fxEvents().beginFrame();
	burned->kill(DAMAGE_UNRESISTABLE, DEATH_BURNED);
	CHECK(burned->isDestroyed() == false);
	CHECK(world.logic->fxEvents().frameEvents().empty());
	world.logic->runLogicFrame();
	CHECK(world.logic->findObjectByID(burnedID) != nullptr);

	// Matching death type (DEATH_NORMAL): emits OBJECT_FX and OBJECT_SOUND and destroys the object.
	Object *victim = world.unit("InstantVictim", 'A', 140.0f, 100.0f);
	REQUIRE(victim != nullptr);
	const ObjectID victimID = victim->getID();
	world.logic->fxEvents().beginFrame();
	victim->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);

	int fxCount = 0;
	int soundCount = 0;
	for (const FXEvent &ev : world.logic->fxEvents().frameEvents())
	{
		if (ev.kind == FXEvent::OBJECT_FX && ev.fxList && *ev.fxList == "FX_TestInstantBoom" && ev.primary == victimID)
		{
			++fxCount;
		}
		if (ev.kind == FXEvent::OBJECT_SOUND && ev.fxList && *ev.fxList == "Sound_TestInstantPop" && ev.primary == victimID)
		{
			++soundCount;
		}
	}
	CHECK(fxCount == 1);
	CHECK(soundCount == 1);
	CHECK(victim->isDestroyed() == true);

	world.logic->runLogicFrame();
	CHECK(world.logic->findObjectByID(victimID) == nullptr);
}

TEST_CASE("InstantDeathBehavior: xfer and crc round-trip cleanly")
{
	SoundTable sounds;
	combattest::CombatWorld world("");
	const std::string err = world.w.load(kInstantDeathIni, INI_LOAD_OVERWRITE, "instant_death.ini");
	REQUIRE_MESSAGE(err.empty(), err);

	Object *victim = world.unit("InstantVictim", 'A', 100.0f, 100.0f);
	REQUIRE(victim != nullptr);
	InstantDeathBehavior *mod = findInstantDeath(*victim);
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

TEST_CASE("InstantDeathBehavior: an unknown list or weapon is reported and skipped, None is silent, NoSound plays nothing, an unknown sound fails the load")
{
	SoundTable sounds;
	const auto objectWith = [](const std::string &fields) {
		return "Object NamedVictim\n  KindOf = PRELOAD SELECTABLE SCORE INFANTRY\n  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n"
			   "  Behavior = InstantDeathBehavior ModuleTag_InstantDie\n" + fields + "  End\nEnd\n";
	};
	const auto errorsOf = [&](const std::string &fields) {
		combattest::CombatWorld world("");
		const std::string err = world.w.load(objectWith(fields), INI_LOAD_OVERWRITE, "instant_death.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		Object *victim = world.unit("NamedVictim", 'A', 100.0f, 100.0f);
		REQUIRE(victim != nullptr);
		const size_t first = world.logic->report().errors.size();
		world.logic->fxEvents().beginFrame();
		victim->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
		CHECK(victim->isDestroyed() == true);
		CHECK(world.logic->fxEvents().frameEvents().empty());
		const std::vector<std::string> all = world.logic->report().errors;
		return std::vector<std::string>(all.begin() + (std::ptrdiff_t)first, all.end());
	};
	CHECK(errorsOf("    OCL = OCL_Misspelled\n    Weapon = MisspelledWeapon\n") ==
		std::vector<std::string>{ "InstantDeathBehavior of NamedVictim: the ObjectCreationList 'OCL_Misspelled' is not defined: nothing is made",
			"InstantDeathBehavior of NamedVictim: the Weapon 'MisspelledWeapon' is not defined: nothing is made" });
	CHECK(errorsOf("    OCL = None\n    Weapon = NONE\n    Sound = NoSound\n") == std::vector<std::string>{});

	combattest::CombatWorld world("");
	const std::string err = world.w.load(objectWith("    Sound = Sound_Misspelled\n"), INI_LOAD_OVERWRITE, "instant_death.ini");
	CHECK_MESSAGE(err.find("Invalid Sound 'Sound_Misspelled'") != std::string::npos, err);
}
