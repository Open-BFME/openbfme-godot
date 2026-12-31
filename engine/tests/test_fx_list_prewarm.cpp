// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "HudTestUtil.h"

#include "Common/AsciiString.h"
#include "GameClient/FXListPrewarm.h"
#include "GameClient/FXPlayback.h"
#include "GameClient/TimedPayloadPrewarm.h"

#include <set>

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
	auto payload = [&](const char *name, const char *expected) {
		const auto *thing = s.world->things().findTemplate(name);
		REQUIRE(thing != nullptr);
		std::vector<std::string> lists;
		const bool timed = visitTimedPayloadFX(*thing->getFinalOverride(), [&](const std::string &fx) {
			lists.push_back(fx);
			collect(fx.c_str());
		});
		CHECK(timed == (expected != nullptr));
		if (expected) CHECK(lists == std::vector<std::string>{ expected });
		else CHECK(lists.empty());
	};
	payload("SpellBookBombardSeed", nullptr);
	payload("SpellBookBombardProjectile", "FX_BombardExplosion");
	CHECK(models == std::set<std::string>{ "de_barragechnk" });
	CHECK(decals == std::set<std::string>{ "SCCCracks+add" });
	payload("SpellBookBombardProjectileMith", "FX_BombardExplosionMith");
	CHECK(playback.particles().particleCount() == 0u);
	CHECK(playback.decals().empty());
}
