// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "HudTestUtil.h"

#include "Common/AsciiString.h"
#include "GameClient/FXListPrewarm.h"
#include "GameClient/FXPlayback.h"
#include "GameClient/SummonDependencies.h"

#include <set>

TEST_CASE("Particle prewarm visits every collision and lifetime event in order")
{
	using namespace FXParticleSystem;
	ParticleSystemTemplate particle("TestProjectile");
	auto collision = std::make_shared<TerrainCollisionModuleData>();
	collision->m_eventFX = "Impact";
	particle.setModule(MODULE_CATEGORY_EVENT, collision);
	particle.setModule(MODULE_CATEGORY_EVENT, std::make_shared<LifeEventModuleData>());
	auto lifetime = std::make_shared<LifeEventModuleData>();
	lifetime->m_eventFX = "Expire";
	particle.setModule(MODULE_CATEGORY_EVENT, lifetime);
	std::vector<std::string> visited;
	visitParticleEventFX(particle, [&](const std::string &effect) { visited.push_back(effect); });
	CHECK(visited == std::vector<std::string>{ "Impact", "Expire" });
}

TEST_CASE("Summon prewarm visits drawable and decal resources without playing the spell")
{
	if (!hudtest::haveWorld("summon effect resources")) return;
	hudtest::SharedWorld &s = hudtest::shared();
	FXPlayback playback(*s.mount->fs, RandomAlgorithm::RotWK_GameDat_LCG);
	REQUIRE(playback.loadRetailData().empty());
	std::set<std::string> models, decals;
	auto collect = [&](const char *name) {
		const auto *list = playback.fxLists().findFXList(name);
		REQUIRE(list != nullptr);
		visitFXListResources(*list, playback.particleTemplates(),
			[&](const std::string &model) { models.insert(AsciiStringUtil::lowered(model)); },
			[&](const std::string &texture, bool additive) { decals.insert(texture + (additive ? "+add" : "+alpha")); });
	};
	collect("FX_BalrogSummoningStart");
	collect("FX_BalrogSummoningFinish");
	CHECK(models == std::set<std::string>{ "exground01", "exground02", "exlight01", "exwatersphere" });
	CHECK(decals == std::set<std::string>{ "SCCBalrogScorch+alpha" });
	models.clear();
	decals.clear();
	collect("FX_TaintSpellFX");
	CHECK(models == std::set<std::string>{ "exvapor01" });
	CHECK(decals.empty());
	models.clear();
	const auto context = s.world->enterContext();
	REQUIRE(TheObjectCreationListStore != nullptr);
	auto payload = [&](const char *name) {
		std::vector<std::string> lists;
		const bool complete = visitSummonDependencies(s.world->things(), *TheObjectCreationListStore, name, false,
			[](const ThingTemplate &, bool) {}, [&](const std::string &fx) {
				lists.push_back(fx);
				collect(fx.c_str());
			});
		CHECK(complete);
		return lists;
	};
	CHECK(payload("SpellBookBombardProjectile") == std::vector<std::string>{ "FX_BombardExplosion" });
	CHECK(models == std::set<std::string>{ "de_barragechnk" });
	CHECK(decals == std::set<std::string>{ "SCCCracks+add" });
	CHECK(payload("SpellBookBombardProjectileMith") == std::vector<std::string>{ "FX_BombardExplosionMith" });
	CHECK(payload("SpellBookBombardSeed") == std::vector<std::string>{ "FX_BombardExplosion", "FX_BombardExplosionMith" });
	CHECK(playback.particles().particleCount() == 0u);
	CHECK(playback.decals().empty());
}
