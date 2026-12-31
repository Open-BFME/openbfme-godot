// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "W3DDrawTestUtil.h"
#include "W3dSynth.h"
#include "Common/AsciiString.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DScriptedModelDraw.h"

TEST_CASE("Draw runtime recovers only matching split one-shot destruction clips")
{
	using namespace drawtest;
	using namespace w3dsynth;
	MemoryFileSource files;
	bool alternate = false;
	SUBCASE("Matching SK hierarchy") { alternate = false; }
	SUBCASE("Other hierarchy keeps the missing clip diagnosis") { alternate = true; }
	const char *hierarchy = alternate ? "ABTOWER_SKL" : "ABTOWERSK";
	files.Add(alternate ? "art\\w3d\\ab\\abtower_skl.w3d" : "art\\w3d\\ab\\abtowersk.w3d", hierarchyChunk(hierarchy,
		{ pivot("ROOTTRANSFORM", 0xFFFFFFFFu, 0, 0, 0), pivot("BASE", 0, 0, 0, 0) }));
	SynthMesh part;
	part.Name = "BODY";
	part.Container = "ABTOWER";
	part.Vertices = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } };
	part.Triangles = { 0, 1, 2 };
	auto model = meshChunk(part);
	append(model, hlodChunk("ABTOWER", hierarchy, { { "ABTOWER.BODY", 1 } }));
	files.Add("art\\w3d\\ab\\abtower.w3d", model);
	files.Add("art\\w3d\\ab\\abtoweran.w3d", rawAnimChunk("ABTOWERAN", "ABTOWERSK", 31, 30, { { ANIM_CHANNEL_Z, 1, 0, 1, { 0 } } }));
	WW3DAssetManager assets(files);
	WW3DDrawAssets drawAssets(assets);
	W3DClientRandom random(RandomAlgorithm::RotWK_GameDat_LCG);
	auto check = [&](const char *condition, const char *mode, const char *name, bool recover) {
		INFO(condition << " " << mode << " " << name);
		Harness harness;
		const std::string text = std::string("DefaultModelConditionState\n Model = ABTower\nEnd\nAnimationState = ") + condition +
			"\n Animation = A\n  AnimationName = " + name + "\n  AnimationMode = " + mode + "\n End\nEnd\nEnd\n";
		auto *data = harness.parse(text);
		REQUIRE_MESSAGE(data, harness.error);
		W3DScriptedModelDraw draw(*data, drawAssets, random);
		draw.setModelConditionFlags(flagsOf({ condition }));
		REQUIRE(draw.errors().size() == (alternate && recover ? 2u : 1u));
		CHECK(draw.errors().front().find(name) != std::string::npos);
		if (alternate && recover)
			CHECK(draw.errors().back() == "unverified split destruction animation for ABTower on hierarchy ABTOWER_SKL: no compatible MODELSK.MODELAN pair");
		draw.advance(2000.0); // ONCE clamps at the last frame, independent of fractional playback rounding.
		const auto frame = draw.frame();
		REQUIRE(frame.trackCount == (recover && !alternate ? 1 : 0));
		if (recover && !alternate)
		{
			CHECK(AsciiStringUtil::lowered(frame.tracks[0].clipName) == "abtowersk.abtoweran");
			CHECK(frame.tracks[0].frame == 30.0f);
		}
	};
	check("RUBBLE", "ONCE", "ABTower.ABTower", true);
	check("REALLYDAMAGED", "ONCE", "ABTower.ABTower", true);
	check("DAMAGED", "ONCE", "ABTower.ABTower", false);
	check("RUBBLE", "LOOP", "ABTower.ABTower", false);
	check("RUBBLE", "ONCE", "ABTower.Other", false);
}
