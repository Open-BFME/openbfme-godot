// OpenBFME unit tests. GPL-3.0.
#include "doctest.h"
#include "IniTestUtil.h"
#include "GameLogic/Module/SpawnBehavior.h"

TEST_CASE("SpawnBehavior uses authored client frames and limits the Enhanced fade to mounted defenders")
{
	SpawnBehaviorModuleData data;
	initest::Fixture fx;
	fx.env.blocks.registerBlock("Body", [&data](INI *ini) {
		MultiIniFieldParse fields;
		SpawnBehaviorModuleData::buildFieldParse(fields);
		ini->initFromINIMulti(&data, fields);
	});
	const auto parse = [&](const std::string &fields) {
		REQUIRE(initest::loadError(fx.env, "spawn.ini", "Body\n" + fields + "\nEnd\n").empty());
	};
	const auto original = SimulationProfile::Faithful;
	const auto enhanced = SimulationProfile::Uber;
	parse("SpawnedRequireSpawner = Yes\nKillSpawnsBasedOnModelConditionState = Yes");
	CHECK(data.fadeInFrames(original, true, true) == 0);
	CHECK(data.fadeInFrames(enhanced, true, true) == 30);
	CHECK(data.fadeInFrames(enhanced, false, true) == 0);
	CHECK(data.fadeInFrames(enhanced, true, false) == 0);
	data.m_spawnedRequireSpawner = false;
	CHECK(data.fadeInFrames(enhanced, true, true) == 0);
	data.m_spawnedRequireSpawner = true;
	data.m_killSpawnsBasedOnModelConditionState = false;
	CHECK(data.fadeInFrames(enhanced, true, true) == 0);
	data.m_killSpawnsBasedOnModelConditionState = true;
	parse("FadeInTime = 0");
	CHECK(data.fadeInFrames(enhanced, true, true) == 0);
	parse("FadeInTime = 33");
	CHECK(data.fadeInFrames(original, true, true) == 0);
	parse("FadeInTime = 500");
	CHECK(data.fadeInFrames(original, false, false) == 15);
	CHECK(data.fadeInFrames(enhanced, true, true) == 15);
	parse("FadeInTime = 1000");
	CHECK(data.fadeInFrames(original, false, false) == 30);
}
