// OpenBFME unit tests. GPL-3.0.
// The Options menu's Animation Detail (AnimationDetail, stop S-3402): the LodOptions row a horde member's draw module takes (BFME2 0x0007912D) and where its
// RANDOMSTART animations begin (BFME2 0x4BF5BA .. 0x4BF5FE). No retail file is read.

#include "doctest.h"

#include "ObjectTestUtil.h"
#include "W3DDrawTestUtil.h"
#include "W3dSynth.h"

#include "GameClient/Drawable.h"
#include "GameClient/GameLODManager.h"
#include "GameClient/OptionPreferences.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DDrawModules.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DScriptedModelDraw.h"

#include <memory>
#include <string>
#include <vector>

using namespace w3dsynth;

namespace
{
constexpr int kFrames = 31;

// the last frame, every time
struct LastFrame : W3DDrawRandom
{
	int value(int, int hi) override { return hi; }
	float real(float, float hi) override { return hi; }
	std::vector<std::string> unverified() const override { return {}; }
};

void addFiles(MemoryFileSource &fs)
{
	fs.Add("art\\w3d\\ab\\abunit_skl.w3d", hierarchyChunk("ABUNIT_SKL", { pivot("ROOTTRANSFORM", 0xFFFFFFFFu, 0, 0, 0) }));
	std::vector<std::uint8_t> bytes;
	SynthMesh body;
	body.Vertices = { { 0, 0, 0 }, { 1, 0, 0 }, { 1, 1, 0 } };
	body.Triangles = { 0, 1, 2 };
	body.Container = "ABUNIT_SKN";
	body.Name = "BODY";
	append(bytes, meshChunk(body));
	append(bytes, hlodChunk("ABUNIT_SKN", "ABUNIT_SKL", { { "ABUNIT_SKN.BODY", 0 } }));
	fs.Add("art\\w3d\\ab\\abunit_skn.w3d", bytes);
	fs.Add("art\\w3d\\ab\\abunit_idla.w3d", rawAnimChunk("ABUNIT_IDLA", "ABUNIT_SKL", kFrames, 30, { { ANIM_CHANNEL_Z, 0, 0, 1, { 0 } } }));
	fs.Add("art\\w3d\\ab\\abunit_run.w3d", rawAnimChunk("ABUNIT_RUN", "ABUNIT_SKL", kFrames, 30, { { ANIM_CHANNEL_Z, 0, 0, 1, { 0 } } }));
}

// no RandomStartFramePercent: the constructor's 0 / 50 / 100, as in the retail INIs
const char *const kBody =
	"DefaultModelConditionState\n  Model = ABUNIT_SKN\n  Skeleton = ABUNIT_SKL\nEnd\n"
	"IdleAnimationState\n  Flags = RANDOMSTART\n  Animation = A\n    AnimationName = ABUNIT_IDLA\n    AnimationMode = LOOP\n  End\nEnd\n"
	"AnimationState = MOVING\n  Flags = RANDOMSTART\n  Animation = B\n    AnimationName = ABUNIT_RUN\n    AnimationMode = LOOP\n  End\nEnd\n"
	"End\n";

const struct
{
	int animationDetail;
	int row;
	bool idleStartsAnywhere;
	float idleStart, movingStart;
} kRows[] = {
	{ 0, 0, false, 0.0f, 0.0f },
	{ 1, 0, true, 30.0f, 0.0f },
	{ 2, 1, true, 30.0f, 15.0f },
	{ 3, 2, true, 30.0f, 30.0f },
	{ 4, 2, true, 30.0f, 30.0f },
};
} // namespace

TEST_CASE("animation detail: the level picks the horde's LodOptions row and where its RANDOMSTART animations begin; an idle member starts anywhere above Very Low")
{
	MemoryFileSource fs;
	addFiles(fs);
	WW3DAssetManager assets(fs);
	WW3DDrawAssets drawAssets(assets);
	drawtest::Harness harness;
	const auto *data = dynamic_cast<const W3DHordeModelDrawModuleData *>(harness.parse(kBody, W3D_DRAW_HORDE_MODEL));
	REQUIRE_MESSAGE(data, harness.error);
	for (const auto &row : kRows)
	{
		CAPTURE(row.animationDetail);
		CHECK(W3DHordeModelDraw::rowOf(row.animationDetail) == row.row);
		LastFrame random;
		W3DScriptedModelDraw::Options o;
		o.buildBones = false;
		o.idleStartsAnywhere = row.idleStartsAnywhere;
		W3DHordeModelDraw draw(*data, W3DHordeModelDraw::rowOf(row.animationDetail), drawAssets, random, nullptr, o);
		CHECK(draw.frame().tracks[0].frame == row.idleStart);
		draw.setModelConditionFlags(drawtest::flagsOf({ "MOVING" }));
		CHECK(draw.frame().tracks[1].frame == row.movingStart);
		CHECK(draw.errors().empty());
	}
}

TEST_CASE("animation detail: the game's drawables make their horde draw modules with the level's row")
{
	MemoryFileSource fs;
	addFiles(fs);
	WW3DAssetManager assets(fs);
	objtest::World w;
	W3DDrawModules::registerTypedDrawModuleData(w.modules);
	const std::string error = w.load("Object DetailSoldier\n  Draw = W3DHordeModelDraw ModuleTag_01\n" + std::string(kBody) + "End\n");
	REQUIRE_MESSAGE(error.empty(), error);
	const ThingTemplate *tt = w.things.findTemplate("DetailSoldier");
	REQUIRE(tt);
	for (const auto &row : kRows)
	{
		CAPTURE(row.animationDetail);
		DrawServices services(assets, w.modules, W3DLuaDrawScriptHost::Options{});
		services.animationDetail = row.animationDetail;
		std::vector<std::string> problems;
		Drawable drawable(services, tt, (DrawableID)1, (ObjectID)1, std::vector<ClientEvent::ClientModule>{}, problems);
		CHECK(problems.empty());
		REQUIRE(drawable.entries().size() == 1);
		const auto *draw = dynamic_cast<const W3DHordeModelDraw *>(drawable.entries()[0].draw.get());
		REQUIRE(draw);
		CHECK(draw->lodLevel() == row.row);
		if (row.animationDetail == 0)
		{
			CHECK(draw->frame().tracks[0].frame == 0.0f); // Very Low: every member's idle animation begins at its first frame
		}
	}
}

TEST_CASE("animation detail: Custom's AnimationLOD reaches the renderer, and the Options screen offers the setting")
{
	const AdvancedOptionInfo &row = GameLODManager::advancedOption(1);
	for (int level = 0; level < 5; ++level)
	{
		CAPTURE(row.choices[level]);
		OptionPreferences prefs;
		prefs.parse(std::string("StaticGameLOD = Custom\nAnimationLOD = ") + row.choices[level] + "\n");
		GameLODManager lod;
		lod.init(prefs);
		CHECK(lod.state().animationDetail == level);
	}
	CHECK(GameLODManager::advancedOptionDrawn(1));
}
