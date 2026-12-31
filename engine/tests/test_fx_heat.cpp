// OpenBFME. GPL-3.0.
#include "FxTestUtil.h"
#include "GameClient/ParticleDraw.h"
#include "Libraries/WWVegas/WW3D2/fxshadergen.h"

using namespace fxtest;

TEST_CASE("heat distortion: both smudge selectors bypass normal textures and respect the detail gate")
{
	const std::string system = "    Lifetime = 20 20\n    Size = 8 8\n    BurstCount = 1 1\n";
	const std::string modules = std::string(kPointOrtho) +
		"  Update = DefaultUpdate\n    AngleZ = 0.125 0.125\n  End\n"
		"  Alpha = DefaultAlpha\n    Alpha1 = 1 1 0\n  End\n"
		"  Color = DefaultColor\n    Color1 = R:255 G:255 B:255 0\n  End\n";
	Sim sim(systemText("ByName", system + "    ParticleName = SMUDGE.tga\n", modules)
		+ systemText("ByType", system + "    Type = SMUDGE\n", modules));
	sim.spawn("ByName");
	sim.spawn("ByType");
	sim.step();
	const auto before = sim.env.rng.calls.size();
	RecordingRandom render(99);
	ParticleDrawBuilder builder(render);
	using Heat = ParticleDrawBuilder::Heat;
	CHECK(builder.build(*sim.mgr, DrawCamera(), Heat::Disabled).empty());
	CHECK(render.calls.empty());
	CHECK(builder.unverified().empty());
	const auto batches = builder.build(*sim.mgr, DrawCamera(), Heat::Enabled);
	REQUIRE(batches.size() == 1u);
	CHECK(batches.front().kind == DrawBatch::SMUDGE);
	CHECK(batches.front().texture.empty());
	REQUIRE(batches.front().sprites.size() == 2u);
	// RW 0x44caf7 and 0x44cb29 consume two draws per particle.
	REQUIRE(render.calls.size() == 4u);
	CHECK(render.calls[0].lo == -0.125f);
	CHECK(render.calls[1].hi == 0.25f);
	CHECK(batches.front().sprites[0].heatOffset == render.calls[1].result);
	CHECK(batches.front().sprites[1].heatOffset == render.calls[3].result);
	CHECK(batches.front().sprites[0].size == 8.0f);
	CHECK(batches.front().sprites[0].a == 1.0f);
	builder.setVisibilityTest([](const float *, const float *) { return false; });
	CHECK(builder.build(*sim.mgr, DrawCamera(), Heat::Enabled).empty());
	CHECK(render.calls.size() == 4u);
	CHECK(sim.env.rng.calls.size() == before);
	const auto notes = builder.unverified();
	REQUIRE(notes.size() == 1u);
	CHECK(notes.front().find("S-194: SMUDGE samples only the opaque scene") == 0u);
}

TEST_CASE("Heat diagnostics keep system order and distinguish unsupported from disabled")
{
	const std::string system = "    Lifetime = 20 20\n    Size = 8 8\n    BurstCount = 1 1\n";
	const auto modules = std::string(kPointOrtho) +
		"  Update = DefaultUpdate\n    AngleZ = 0.125 0.125\n  End\n"
		"  Alpha = DefaultAlpha\n    Alpha1 = 1 1 0\n  End\n"
		"  Color = DefaultColor\n    Color1 = R:255 G:255 B:255 0\n  End\n";
	Sim sim(systemText("Terrain", system + "    Type = TERRAIN_PARTICLE\n", modules)
		+ systemText("Haze", system + "    Type = SMUDGE\n", modules));
	sim.spawn("Terrain");
	sim.spawn("Haze");
	sim.step();
	using Heat = ParticleDrawBuilder::Heat;
	for (auto mode : { Heat::Unsupported, Heat::Enabled, Heat::Disabled })
	{
		RecordingRandom render(99);
		ParticleDrawBuilder builder(render);
		builder.build(*sim.mgr, DrawCamera(), mode);
		const auto &notes = builder.unverified();
		CAPTURE(static_cast<int>(mode));
		REQUIRE_FALSE(notes.empty());
		CAPTURE(notes.front());
		REQUIRE(notes.size() == (mode == Heat::Disabled ? 1u : 2u));
		CHECK(notes.front().find("S-195:") == 0u);
		if (mode == Heat::Unsupported) CHECK(notes.back().find("S-194: this client") == 0u);
		if (mode == Heat::Enabled) CHECK(notes.back().find("S-194: SMUDGE") == 0u);
	}
}

TEST_CASE("Heat distortion encodes linear screen samples before tint and transparent blending")
{
	const auto code = FXShaderGen::HeatShader();
	CHECK(code.find("ALBEDO = heat_to_gamma(textureLod(scene, sample_uv, 0.0).rgb) * COLOR.rgb;") != std::string::npos);
	CHECK(code.find("mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c))") != std::string::npos);
	CHECK(code.find("ALPHA = COLOR.a * weight;") != std::string::npos);
}
