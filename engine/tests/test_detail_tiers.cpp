// OpenBFME unit tests. GPL-3.0.
// The Options menu's Terrain Detail and Shader Detail reach the renderer (stop S-3402): the terrain.fx technique each TerrainLOD draws with, and which
// advanced rows the Options screen leaves usable. The expected values are the Custom record's rules (RW 0x6019D1: UseTerrainNormalMap = TerrainLOD >= 2,
// ShowProps = TerrainLOD >= 1, ShaderMaterialReplacement = ShaderLOD >= 2), the technique request (RW 0x4E0E5A .. 0x4E0E80) and terrain.fxo's three
// techniques. No retail file is read.

#include "doctest.h"

#include "IniTestUtil.h"

#include "GameClient/GameLODManager.h"
#include "GameClient/MapChunks.h"
#include "GameClient/OptionPreferences.h"
#include "GameEngineDevice/W3DDevice/GameClient/TerrainLightScale.h"

#include <cstring>
#include <string>

namespace
{
StaticLODState customState(const std::string &settings)
{
	OptionPreferences prefs;
	prefs.parse(settings);
	GameLODManager lod;
	lod.setCustomFromPreferences(prefs);
	REQUIRE(lod.setStaticLODLevel(GameLODManager::kCustomLevel, prefs));
	return lod.state();
}

int terrainModeOf(const StaticLODState &s)
{
	TerrainLightScale::Lod lod;
	lod.useTerrainNormalMap = s.useTerrainNormalMap;
	lod.terrainLOD = s.terrainLOD;
	lod.shaderLOD = s.shaderLOD;
	std::string error;
	const int mode = TerrainLightScale::terrainRenderingMode(lod, &error);
	CHECK_MESSAGE(error.empty(), error);
	return mode;
}

// a GameLOD.ini with one Low level, read as the data of the game `legend` says is mounted, and that level (or Custom) applied
StaticLODState appliedState(const initest::FileList &legend, const std::string &rows, const std::string &options)
{
	initest::Fixture fixture(legend);
	GameLODManager lod;
	lod.registerBlocks(fixture.env.blocks);
	const std::string error = initest::loadError(fixture.env, "Data\\INI\\GameLOD.ini", "StaticGameLOD = Low\n" + rows + "End\n");
	REQUIRE_MESSAGE(error.empty(), error);
	OptionPreferences prefs;
	prefs.parse(options);
	lod.init(prefs);
	return lod.state();
}
} // namespace

TEST_CASE("detail tiers: terrain.fxo's techniques lose the normal map at Default_M and the clouds and macro texture at Default_L")
{
	const TerrainLightScale::TechniqueInputs high = TerrainLightScale::techniqueInputs(2);
	CHECK(high.normalMap);
	CHECK(high.cloudAndMacro);
	const TerrainLightScale::TechniqueInputs medium = TerrainLightScale::techniqueInputs(1);
	CHECK_FALSE(medium.normalMap);
	CHECK(medium.cloudAndMacro);
	const TerrainLightScale::TechniqueInputs low = TerrainLightScale::techniqueInputs(0);
	CHECK_FALSE(low.normalMap);
	CHECK_FALSE(low.cloudAndMacro);
	CHECK(std::strcmp(TerrainLightScale::techniqueName(2), "Default") == 0);
	CHECK(std::strcmp(TerrainLightScale::techniqueName(1), "Default_M") == 0);
	CHECK(std::strcmp(TerrainLightScale::techniqueName(0), "Default_L") == 0);
}

TEST_CASE("detail tiers: Terrain Detail Low / Medium / High draws Default_L / Default_M / Default, the props from Medium")
{
	const StaticLODState low = customState("StaticGameLOD = Custom\nTerrainLOD = Low\n");
	CHECK(terrainModeOf(low) == 0);
	CHECK_FALSE(low.showProps);
	const StaticLODState medium = customState("StaticGameLOD = Custom\nTerrainLOD = Medium\n");
	CHECK(terrainModeOf(medium) == 1);
	CHECK(medium.showProps);
	const StaticLODState high = customState("StaticGameLOD = Custom\nTerrainLOD = High\n");
	CHECK(terrainModeOf(high) == 2);
	CHECK(high.showProps);
}

TEST_CASE("detail tiers: Shader Detail scales the object lights below High and replaces the classic materials from High")
{
	GlobalLightingData lighting;
	lighting.version = 8;
	lighting.hasTerrainLightScale = true;
	for (float &v : lighting.terrainLightScale)
	{
		v = 0.5f;
	}
	const struct
	{
		const char *name;
		int shaderLOD;
		bool replaced;
		float objectScale;
	} rows[] = { { "Low", 0, false, 0.5f }, { "Medium", 1, false, 0.5f }, { "High", 2, true, 1.0f }, { "UltraHigh", 3, true, 1.0f } };
	for (const auto &row : rows)
	{
		CAPTURE(row.name);
		const StaticLODState s = customState("StaticGameLOD = Custom\nTerrainLOD = High\nShaderLOD = " + std::string(row.name) + "\n");
		CHECK(s.shaderLOD == row.shaderLOD);
		CHECK(s.shaderMaterialReplacement == row.replaced);
		TerrainLightScale::Lod lod;
		lod.useTerrainNormalMap = s.useTerrainNormalMap;
		lod.terrainLOD = s.terrainLOD;
		lod.shaderLOD = s.shaderLOD;
		TerrainLightScale::Scales scales;
		std::string error;
		REQUIRE_MESSAGE(TerrainLightScale::resolve(lighting, lod, scales, &error), error);
		CHECK(scales.objects[0] == row.objectScale);
		CHECK(scales.terrain[0] == 1.0f); // Shader Detail alone leaves the terrain
	}
}

TEST_CASE("detail tiers: BFME1's levels, which have no model, terrain or shader rows, keep the full tier, water and horde animations; RotWK's record defaults still apply to RotWK")
{
	const initest::FileList bfme1 = { { "Data\\INI\\Default\\SubsystemLegend.ini", "; BFME1's legend\r\n" } };
	const initest::FileList rotwk = { { "Data\\INI\\Default\\SubsystemLegend.ini", "; the legend\r\n" },
		{ "Data\\INI\\Default\\SubsystemLegendExpansion1.ini", "; RotWK's legend\r\n" } };
	const std::string low = "StaticGameLOD = Low\n";
	const std::string custom = "StaticGameLOD = Custom\n"; // without the advanced page's keys, which BFME1's Options.ini never has
	for (const std::string &options : { low, custom })
	{
		CAPTURE(options);
		const StaticLODState s = appliedState(bfme1, "  UsePixelShaders = No\n  ShowProps = No\n  AnimationDetail = Low\n", options);
		CHECK(s.modelLOD == 3);
		CHECK_FALSE(s.lowestModelLOD);
		CHECK(s.animationDetail == 4);
		CHECK(s.waterLOD == 3);
		CHECK(terrainModeOf(s) == 2);
		CHECK(s.shaderLOD == 2);
		CHECK(s.shaderMaterialReplacement);
		CHECK(s.showProps);
	}
	const StaticLODState preset = appliedState(rotwk, "  ShowProps = No\n", low);
	CHECK(preset.shaderLOD == 0);
	CHECK_FALSE(preset.shaderMaterialReplacement);
	CHECK_FALSE(preset.showProps);
	const StaticLODState page = appliedState(rotwk, "", custom);
	CHECK(page.modelLOD == 0);
	CHECK(terrainModeOf(page) == 0);
	CHECK_FALSE(page.shaderMaterialReplacement);
	CHECK_FALSE(page.showProps);
}

TEST_CASE("detail tiers: the Options screen greys no advanced row (S-3402)")
{
	for (int i = 0; i < GameLODManager::kAdvancedOptionCount; ++i)
	{
		CAPTURE(i);
		CHECK(GameLODManager::advancedOptionDrawn(i));
	}
	CHECK_FALSE(GameLODManager::advancedOptionDrawn(-1));
	CHECK_FALSE(GameLODManager::advancedOptionDrawn(GameLODManager::kAdvancedOptionCount));
	const std::string stop = GameLODManager::unappliedEffects();
	const std::size_t split = stop.find("not drawn:");
	REQUIRE(split != std::string::npos);
	CHECK(stop.substr(0, split).find("the terrain's technique") != std::string::npos);
	CHECK(stop.substr(0, split).find("Water Detail's grid") != std::string::npos);
	CHECK(stop.substr(split).find("the water's reflections and soft edge") != std::string::npos);
	CHECK(stop.substr(0, split).find("the technique of the FX materials") != std::string::npos);
	CHECK(stop.substr(split).find("the lower technique of the GPU particles") != std::string::npos); // what Shader Detail still leaves out
}
