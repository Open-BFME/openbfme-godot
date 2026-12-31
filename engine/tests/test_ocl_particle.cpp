// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "HudTestUtil.h"
#include "GameClient/LiveFX.h"
#include "GameClient/MapObjectRuntime.h"
#include "GameLogic/ObjectCreationList.h"

TEST_CASE("Vision of the Palantir attaches one delayed reveal to the spawned ping")
{
	if (!hudtest::haveWorld("OCL ParticleSystem")) return;
	auto &s = hudtest::shared();
	hudtest::Rig rig(s);
	FXPlayback playback(*s.mount->fs, RandomAlgorithm::RotWK_GameDat_LCG);
	REQUIRE(playback.loadRetailData().empty());
	LiveFX fx(*rig.game, playback);
	const auto context = s.world->enterContext();
	Object *source = rig.make("GondorFighter", 1000, 1000);
	REQUIRE(source);
	REQUIRE(TheObjectCreationListStore);
	const auto *ocl = TheObjectCreationListStore->findObjectCreationList("SpecialPowerPalantirVision");
	REQUIRE(ocl);
	auto &logic = rig.game->logic();
	const auto spawned = ocl->create(logic, source, Coord3D{ 1500, 1500, 0 });
	REQUIRE(spawned.size() == 1);
	fx.flushPending();
	fx.flushPending();
	const FXParticleSystem::ParticleSystem *reveal = nullptr;
	int count = 0;
	playback.particles().forEachSystem([&](const auto &system) {
		if (system.getTemplate().getName() == "PalantirVisionReveal")
		{
			++count;
			reveal = &system;
		}
	});
	REQUIRE(count == 1);
	CHECK(reveal->initialDelayLeft() == 6);
	for (int i = 0; i < 6; ++i) playback.step();
	CHECK(reveal->particleCount() == 0);
	playback.step();
	CHECK(reveal->particleCount() == 1);
	CHECK(reveal->position().x == spawned.front()->getPosition()->x);
	CHECK(reveal->position().y == spawned.front()->getPosition()->y);
}
