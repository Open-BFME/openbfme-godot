// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "HudTestUtil.h"

#include "GameClient/FXPlayback.h"
#include "GameClient/LiveFX.h"
#include "GameClient/MapObjectRuntime.h"
#include "GameLogic/Module/SpellEffectModules.h"

TEST_CASE("Bombard impact follows contact in Enhanced and the final death event in Original")
{
	if (!hudtest::haveWorld("Bombard contact"))
	{
		return;
	}
	hudtest::SharedWorld &s = hudtest::shared();
	hudtest::Rig rig(s);
	FXPlayback playback(*s.mount->fs, RandomAlgorithm::RotWK_GameDat_LCG);
	REQUIRE(playback.loadRetailData().empty());
	LiveFX fx(*rig.game, playback);
	const auto context = s.world->enterContext();
	auto &logic = rig.game->logic();
	auto countFinal = [](const auto &sites) {
		const auto it = sites.find("SlowDeath FINAL");
		return it == sites.end() ? 0ull : it->second;
	};
	auto check = [&](SimulationProfile profile, const char *name, bool contact) {
		CAPTURE(name);
		logic.setSimulationProfile(profile);
		const auto events = countFinal(logic.fxEvents().perSite());
		const auto played = countFinal(fx.stats().played);
		std::string err;
		Object *o = rig.game->createObject(name, rig.index(), Coord3D{ 1500, 1500, 0 }, 0.0f, &err);
		REQUIRE_MESSAGE(o, err);
		const auto id = o->getID();
		for (int step = 1; step <= 6; ++step)
		{
			CAPTURE(step);
			rig.game->advance(0.2);
			fx.flushPending();
			fx.updateAttachedSystems();
			fx.updateAttachedSystems(); // two render samples in one tick must still play only once
			CHECK(countFinal(logic.fxEvents().perSite()) == events + (step == 6));
			CHECK(countFinal(fx.stats().played) == played + (step == 6 || (step == 5 && contact)));
			if (step == 4)
			{
				REQUIRE(logic.findObjectByID(id) == o);
				const auto *fire = dynamic_cast<const FireWeaponUpdate *>(o->findModule("FireWeaponUpdate"));
				REQUIRE(fire != nullptr);
				CHECK(fire->shots() == 2u);
			}
		}
		CHECK(logic.findObjectByID(id) == nullptr);
	};
	check(SimulationProfile::Faithful, "SpellBookBombardProjectile", false);
	check(SimulationProfile::Uber, "SpellBookBombardProjectile", true);
	check(SimulationProfile::Uber, "SpellBookBombardProjectileMith", true);
	// Same modules and timers, but this animation ends at expiry instead of descending below the ground.
	check(SimulationProfile::Uber, "AngmarNecroCorpseRainProjectile", false);
}
