// OpenBFME. GPL-3.0.
// Unit tests for AnnounceBirthAndDeathBehavior (RW 0x888439 / 0x888453 -> RW 0x6A03A9). The HUD's half is in test_coverage_in_game_hud.cpp.

#include "doctest.h"

#include "CombatTestUtil.h"
#include "Common/Audio/AudioEntryPoints.h"
#include "Common/Player.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameClient/ClientEvents.h"
#include "GameClient/DrawableManager.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AnnounceBirthAndDeathBehavior.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/Object/Object.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"

#include <string>
#include <utility>
#include <vector>

namespace
{
const char *kAnnounceIni = R"(
Object AnnouncedHero
  KindOf = PRELOAD SELECTABLE CAN_ATTACK SCORE HERO
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 300
  End
  Behavior = AnnounceBirthAndDeathBehavior ModuleTag_Announce
  End
End
Object AnnouncedSoldier
  KindOf = PRELOAD SELECTABLE CAN_ATTACK SCORE
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 300
  End
  Behavior = AnnounceBirthAndDeathBehavior ModuleTag_Announce
  End
End
)";

struct RecordingHooks : ObjectClientHooks
{
	std::vector<ObjectID> births;
	std::vector<ObjectID> deaths;

	void objectCreated(Object &) override {}
	void objectDestroyed(Object &) override {}
	void announceBirth(Object &obj) override { births.push_back(obj.getID()); }
	void announceDeath(Object &obj) override { deaths.push_back(obj.getID()); }
};

AnnounceBirthAndDeathBehavior *findAnnounce(Object &obj)
{
	for (const std::unique_ptr<BehaviorModule> &m : obj.modules())
	{
		if (auto *a = dynamic_cast<AnnounceBirthAndDeathBehavior *>(m.get()))
		{
			return a;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("AnnounceBirthAndDeathBehavior: announces birth on creation and death on kill")
{
	combattest::CombatWorld world("");
	AnnounceBirthAndDeathBehavior::registerClass(world.w.modules);
	REQUIRE(world.w.load(kAnnounceIni, INI_LOAD_OVERWRITE, "announce.ini").empty());

	RecordingHooks hooks;
	world.logic->setClientHooks(&hooks);

	Object *hero = world.unit("AnnouncedHero", 'A', 100.0f, 100.0f);
	REQUIRE(hero != nullptr);
	const ObjectID heroID = hero->getID();

	REQUIRE(hooks.births.size() == 1u);
	CHECK(hooks.births[0] == heroID);
	CHECK(hooks.deaths.empty());

	hero->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	REQUIRE(hooks.deaths.size() == 1u);
	CHECK(hooks.deaths[0] == heroID);

	world.logic->setClientHooks(nullptr);
}

TEST_CASE("AnnounceBirthAndDeathBehavior: null clientHooks is safe, and v2/v1 xfer round-trip cleanly")
{
	combattest::CombatWorld world("");
	AnnounceBirthAndDeathBehavior::registerClass(world.w.modules);
	REQUIRE(world.w.load(kAnnounceIni, INI_LOAD_OVERWRITE, "announce.ini").empty());

	// No client hooks installed: creation and death do not crash.
	Object *hero = world.unit("AnnouncedHero", 'A', 120.0f, 120.0f);
	REQUIRE(hero != nullptr);
	AnnounceBirthAndDeathBehavior *mod = findAnnounce(*hero);
	REQUIRE(mod != nullptr);

	StateHasher hashBefore;
	mod->crc(hashBefore);

	XferSave v2Saved;
	mod->xfer(v2Saved);

	XferSave legacy;
	UnportedBehaviorModule legacyShell(hero, nullptr, 0x0A);
	legacyShell.xfer(legacy);

	{
		XferLoad legacyLoader(legacy.data());
		CHECK_NOTHROW(mod->xfer(legacyLoader));
		CHECK(legacyLoader.atEnd());
	}
	{
		XferLoad v2Loader(v2Saved.data());
		CHECK_NOTHROW(mod->xfer(v2Loader));
		CHECK(v2Loader.atEnd());
	}

	StateHasher hashAfter;
	mod->crc(hashAfter);
	CHECK(hashAfter.value() == hashBefore.value());

	hero->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	CHECK(hero->isEffectivelyDead() == true);
}

namespace
{
std::vector<ClientEvent> notices(ClientEventRecorder &recorder)
{
	std::vector<ClientEvent> out;
	for (const ClientEvent &ev : recorder.take())
	{
		if (ev.kind == ClientEvent::HERO_NOTICE)
		{
			out.push_back(ev);
		}
	}
	return out;
}
} // namespace

TEST_CASE("AnnounceBirthAndDeathBehavior: a hero's notices carry the type and the controlling player; another kind has none (RW 0x6A03BD)")
{
	combattest::CombatWorld world("");
	AnnounceBirthAndDeathBehavior::registerClass(world.w.modules);
	REQUIRE(world.w.load(kAnnounceIni, INI_LOAD_OVERWRITE, "announce.ini").empty());

	ClientEventRecorder recorder(*world.logic);
	world.logic->setClientHooks(&recorder);

	Object *hero = world.unit("AnnouncedHero", 'B', 150.0f, 225.0f);
	REQUIRE(hero != nullptr);
	REQUIRE(hero->getControllingPlayer() != nullptr);
	const int owner = hero->getControllingPlayer()->getPlayerIndex();
	const std::vector<ClientEvent> birth = notices(recorder);
	REQUIRE(birth.size() == 1u);
	CHECK(birth[0].object == hero->getID());
	CHECK(birth[0].name == "HeroInitialSpawn");
	CHECK(birth[0].ownerIndex == owner);

	hero->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	const std::vector<ClientEvent> death = notices(recorder);
	REQUIRE(death.size() == 1u);
	CHECK(death[0].object == hero->getID());
	CHECK(death[0].name == "HeroDeath");
	CHECK(death[0].ownerIndex == owner);

	Object *soldier = world.unit("AnnouncedSoldier", 'B', 100.0f, 100.0f);
	REQUIRE(soldier != nullptr);
	soldier->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	CHECK(notices(recorder).empty());

	ArchiveW3DFileSource source(world.w.fx.fsys);
	WW3DAssetManager assets(source);
	DrawableManager dm(assets, *world.logic);
	std::vector<std::pair<std::string, int>> got;
	dm.setHeroNoticeHandler([&got](const std::string &type, int ownerIndex) { got.emplace_back(type, ownerIndex); });
	const std::uint64_t sounds = AudioApi::callsWithoutAudio();
	dm.applyEvents(birth);
	dm.applyEvents(death);
	REQUIRE(got.size() == 2u);
	CHECK(got[0] == std::make_pair(std::string("HeroInitialSpawn"), owner));
	CHECK(got[1] == std::make_pair(std::string("HeroDeath"), owner));
	CHECK(AudioApi::callsWithoutAudio() == sounds); // a notice on the screen, not an Eva event

	world.logic->setClientHooks(nullptr);
}

TEST_CASE("AnnounceBirthAndDeathBehavior: a loaded snapshot makes its hero without a birth notice (RW 0x630BEC); a death after the load is told")
{
	combattest::CombatWorld world("");
	AnnounceBirthAndDeathBehavior::registerClass(world.w.modules);
	REQUIRE(world.w.load(kAnnounceIni, INI_LOAD_OVERWRITE, "announce.ini").empty());

	ClientEventRecorder recorder(*world.logic);
	world.logic->setClientHooks(&recorder);
	Object *hero = world.unit("AnnouncedHero", 'A', 150.0f, 225.0f);
	REQUIRE(hero != nullptr);
	const ObjectID heroID = hero->getID();
	REQUIRE(notices(recorder).size() == 1u);

	std::vector<std::uint8_t> bytes;
	std::string error;
	REQUIRE_MESSAGE(world.logic->saveSnapshot(bytes, &error), error);
	REQUIRE_MESSAGE(world.logic->loadSnapshot(bytes, &error), error);
	CHECK_FALSE(world.logic->creatingSnapshotObjects());
	CHECK(notices(recorder).empty());

	Object *loaded = world.logic->findObjectByID(heroID);
	REQUIRE(loaded != nullptr);
	loaded->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	const std::vector<ClientEvent> death = notices(recorder);
	REQUIRE(death.size() == 1u);
	CHECK(death[0].name == "HeroDeath");

	Object *second = world.unit("AnnouncedHero", 'A', 100.0f, 100.0f); // a hero made after the load is announced again
	REQUIRE(second != nullptr);
	const std::vector<ClientEvent> birth = notices(recorder);
	REQUIRE(birth.size() == 1u);
	CHECK(birth[0].name == "HeroInitialSpawn");
	world.logic->setClientHooks(nullptr);
}
