// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "W3DDrawTestUtil.h"
#include "W3dSynth.h"
#include "Common/AsciiString.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DScriptedModelDraw.h"

TEST_CASE("A missing splat clip cannot keep a corpse running when an authored landing exists")
{
	using namespace drawtest;
	using namespace w3dsynth;
	MemoryFileSource files;
	files.Add("art\\w3d\\ab\\abunitsk.w3d", hierarchyChunk("ABUNITSK",
		{ pivot("ROOTTRANSFORM", 0xFFFFFFFFu, 0, 0, 0), pivot("BASE", 0, 0, 0, 0) }));
	SynthMesh part;
	part.Name = "BODY";
	part.Container = "ABUNIT";
	part.Vertices = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } };
	part.Triangles = { 0, 1, 2 };
	auto model = meshChunk(part);
	append(model, hlodChunk("ABUNIT", "ABUNITSK", { { "ABUNIT.BODY", 1 } }));
	files.Add("art\\w3d\\ab\\abunit.w3d", model);
	files.Add("art\\w3d\\ab\\abunitan.w3d", rawAnimChunk("ABUNITAN", "ABUNITSK", 31, 32, { { ANIM_CHANNEL_Z, 1, 0, 1, { 0 } } }));
	for (const std::string clip : { "run", "die", "splat" })
	{
		files.Add("art\\w3d\\ab\\abunit" + clip + ".w3d", rawAnimChunk(("ABUNIT" + clip).c_str(), "ABUNITSK", 31, 32, { { ANIM_CHANNEL_Z, 1, 0, 1, { 0 } } }));
	}
	WW3DAssetManager assets(files);
	WW3DDrawAssets drawAssets(assets);
	W3DClientRandom random(RandomAlgorithm::RotWK_GameDat_LCG);
	auto check = [&](const char *splat, const char *landingMode, const char *expected, float frameAt250ms, const char *landingModel) {
		Harness harness;
		const std::string text = std::string("DefaultModelConditionState\n Model = ABUnit\nEnd\n") +
			"ModelConditionState = DYING\n Model = ABUnit\nEnd\n"
			"ModelConditionState = STUNNED\n Model = " + landingModel + "\nEnd\n"
			"AnimationState = MOVING\n Animation = Run\n AnimationName = ABUNITSK.ABUNITRUN\n AnimationMode = LOOP\n End\nEnd\n"
			"AnimationState = STUNNED\n Animation = Land\n AnimationName = ABUNITSK.ABUNITAN\n AnimationSpeedFactorRange = 2 2\n FadeBeginFrame = 8\n FadeEndFrame = 24\n AnimationMode = " + landingMode + "\n End\nEnd\n"
			"AnimationState = DYING SPLATTED\n Animation = Splat\n AnimationName = " + splat + "\n AnimationMode = ONCE\n End\nEnd\n"
			"AnimationState = DYING\n Animation = Fall\n AnimationName = ABUNITSK.ABUNITDIE\n AnimationSpeedFactorRange = 2 2\n FadeBeginFrame = 8\n FadeEndFrame = 24\n AnimationMode = ONCE\n End\nEnd\nEnd\n";
		auto *data = harness.parse(text);
		REQUIRE_MESSAGE(data, harness.error);
		W3DScriptedModelDraw draw(*data, drawAssets, random);
		draw.setModelConditionFlags(flagsOf({ "MOVING" }));
		draw.advance(100.0);
		REQUIRE(AsciiStringUtil::lowered(draw.frame().tracks[0].clipName) == "abunitsk.abunitrun");
		draw.setModelConditionFlags(flagsOf({ "DYING", "SPLATTED" }));
		// At 32 fps a quarter second gives exactly 8 frames for the splat and 16 for either replacement.
		draw.advance(250.0);
		CHECK(draw.frame().tracks[0].frame == frameAt250ms);
		const bool repaired = std::string(expected) != "abunitsk.abunitsplat";
		CHECK(draw.animationOpacity() == (repaired ? 0.5f : 1.0f));
		int reports = 0;
		for (const auto &hit : draw.stops())
		{
			if (hit.Id == "S-7781") ++reports;
		}
		CHECK(reports == (repaired ? 1 : 0));
		draw.advance(1750.0);
		const auto result = draw.frame();
		CHECK(AsciiStringUtil::lowered(result.tracks[0].clipName) == std::string(expected));
		CHECK(result.tracks[0].frame == 30.0f);
	};
	check("ABUNITSK.MISSING", "ONCE", "abunitsk.abunitan", 16.0f, "ABUnit");
	check("ABUNITSK.MISSING", "LOOP", "abunitsk.abunitdie", 16.0f, "ABUnit");
	check("ABUNITSK.MISSING", "ONCE", "abunitsk.abunitdie", 16.0f, "ABOther");
	check("ABUNITSK.ABUNITSPLAT", "ONCE", "abunitsk.abunitsplat", 8.0f, "ABUnit");
}
