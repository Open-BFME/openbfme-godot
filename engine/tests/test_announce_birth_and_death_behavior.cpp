// OpenBFME. GPL-3.0.
// Unit tests for AnnounceBirthAndDeathBehavior (RotWK RW 0x64C4CA / 0x6587E7; BFME2 0x004851AD / 0x004851C7).

#include "doctest.h"

#include "CombatTestUtil.h"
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

TEST_CASE("AnnounceBirthAndDeathBehavior: ClientEventRecorder records ANNOUNCE_BIRTH and ANNOUNCE_DEATH for DrawableManager")
{
	combattest::CombatWorld world("");
	AnnounceBirthAndDeathBehavior::registerClass(world.w.modules);
	REQUIRE(world.w.load(kAnnounceIni, INI_LOAD_OVERWRITE, "announce.ini").empty());

	ClientEventRecorder recorder(*world.logic);
	world.logic->setClientHooks(&recorder);

	Object *hero = world.unit("AnnouncedHero", 'A', 150.0f, 225.0f);
	REQUIRE(hero != nullptr);
	const ObjectID heroID = hero->getID();

	const std::vector<ClientEvent> createEvents = recorder.take();
	int birthCount = 0;
	for (const ClientEvent &ev : createEvents)
	{
		if (ev.kind == ClientEvent::ANNOUNCE_BIRTH)
		{
			++birthCount;
			CHECK(ev.object == heroID);
			// onCreate runs inside newObject before world.unit sets the spawn coordinates
			CHECK(ev.position.x == 0.0f);
			CHECK(ev.position.y == 0.0f);
		}
	}
	CHECK(birthCount == 1);

	hero->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	const std::vector<ClientEvent> deathEvents = recorder.take();
	int deathCount = 0;
	for (const ClientEvent &ev : deathEvents)
	{
		if (ev.kind == ClientEvent::ANNOUNCE_DEATH)
		{
			++deathCount;
			CHECK(ev.object == heroID);
			CHECK(ev.position.x == 150.0f);
			CHECK(ev.position.y == 225.0f);
		}
	}
	CHECK(deathCount == 1);

	ArchiveW3DFileSource source(world.w.fx.fsys);
	WW3DAssetManager assets(source);
	DrawableManager dm(assets, *world.logic);
	dm.applyEvents(createEvents);
	dm.applyEvents(deathEvents);

	world.logic->setClientHooks(nullptr);
}
