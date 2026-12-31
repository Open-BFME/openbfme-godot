// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "HudTestUtil.h"
#include "GameClient/LiveFX.h"
#include "GameClient/MapObjectRuntime.h"

TEST_CASE("Enhanced ambient FX resolve a joined FollowBone option on the summoned wolf")
{
	if (!hudtest::haveWorld("ambient follow")) return;
	auto &s = hudtest::shared();
	hudtest::Rig rig(s);
	rig.game->logic().setSimulationProfile(SimulationProfile::Uber);
	FXPlayback playback(*s.mount->fs, RandomAlgorithm::RotWK_GameDat_LCG);
	REQUIRE(playback.loadRetailData().empty());
	LiveFX fx(*rig.game, playback);
	const auto context = s.world->enterContext();
	Object *wolf = rig.make("AngmarShadeWolf", 1500, 1500);
	REQUIRE(wolf);
	bool snow = false;
	for (int tick = 0; tick < 20; ++tick)
	{
		rig.game->advance(0.2);
		fx.flushPending();
		fx.updateAttachedSystems();
		playback.particles().forEachSystem([&](const auto &system) {
			if (system.getTemplate().getName() == "SoWolf_Ambient_snow") snow = true;
		});
	}
	CHECK(snow);
}
