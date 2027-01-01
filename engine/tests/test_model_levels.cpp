// OpenBFME unit tests: the lighter versions of horde members' models (Libraries/WWVegas/WW3D2/modellevels.h, stop S-7777). GPL-3.0.
// Every mesh and archive here is written by the test (no retail bytes).

#include "doctest.h"
#include "BigTestUtil.h"
#include "W3dSynth.h"

#include "Common/ArchiveFile.h"
#include "GameClient/AssetPacks.h"
#include "GameEngineDevice/Win32Device/Common/Win32BIGFileSystem.h"
#include "Libraries/WWVegas/WW3D2/modellevels.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>

using namespace bigtest;
namespace fs = std::filesystem;

namespace
{

// two pivots, the second 10 units up
HTreePose twoBones()
{
	HTreePose pose;
	pose.Resize(2);
	pose.Transform[0] = Matrix3D();
	pose.Transform[1] = Matrix3D();
	pose.Transform[1].Set_Translation(Vector3(0.0f, 0.0f, 10.0f));
	return pose;
}

// a right triangle with legs of 3 and 4 units: 6 square units
MeshRenderData triangle(bool skin)
{
	MeshRenderData mesh;
	mesh.Skin = skin;
	mesh.NumVertices = 3;
	mesh.NumTriangles = 1;
	mesh.Position = { 0, 0, 0, 3, 0, 0, 0, 4, 0 };
	if (skin)
	{
		mesh.Bone0 = { 0, 0, 1 };
		mesh.Bone1 = { 0, 0, 0 };
		mesh.Weight0 = { 1, 1, 1 };
		mesh.Weight1 = { 0, 0, 0 };
	}
	MeshDrawSurface surface;
	surface.Triangles = { 0 };
	surface.Indices = { 0, 1, 2 };
	mesh.Surfaces.push_back(surface);
	return mesh;
}

std::vector<int> pairs(const std::vector<ModelLevelMesh> &full, const std::vector<ModelLevelMesh> &lighter, std::string &why)
{
	std::vector<int> out;
	why.clear();
	if (!W3D_Pair_Level_Meshes(full, lighter, out, why)) out.clear();
	return out;
}

} // namespace

TEST_CASE("model levels: the version is the most detailed one whose average triangle covers enough pixels")
{
	ModelLevels levels;
	CHECK(levels.Choose(1.0, 1.0) == 0); // no version: the full model
	REQUIRE(levels.Add(3200, 200.0)); // 1/16 of a square unit per triangle: covers a pixel at 4 pixels per unit
	CHECK(levels.Choose(0.01, 1.0) == 0);
	REQUIRE(levels.Add(800, 200.0)); // 1/4: at 2 pixels per unit
	REQUIRE(levels.Add(200, 200.0)); // 1: at 1 pixel per unit
	CHECK(levels.Count() == 3);
	CHECK(levels.Choose(100.0, 1.0) == 0);
	CHECK(levels.Choose(4.0, 1.0) == 0);
	CHECK(levels.Choose(3.99, 1.0) == 1);
	CHECK(levels.Choose(2.0, 1.0) == 1);
	CHECK(levels.Choose(1.99, 1.0) == 2);
	CHECK(levels.Choose(1.0, 1.0) == 2);
	CHECK(levels.Choose(0.01, 1.0) == 2); // nothing is lighter than the last one
	CHECK_FALSE(levels.Add(100, 200.0)); // no fourth
	CHECK(levels.Count() == 3);
}

TEST_CASE("model levels: the picture asks for 4 pixels per triangle, a shadow map for one texel")
{
	CHECK(W3D_MODEL_LEVEL_PIXELS == 4.0);
	CHECK(W3D_MODEL_LEVEL_TEXELS == 1.0);
	ModelLevels levels;
	REQUIRE(levels.Add(3200, 200.0));
	REQUIRE(levels.Add(800, 200.0));
	REQUIRE(levels.Add(200, 200.0));
	// four times the pixels at twice the scale
	CHECK(levels.PixelsPerUnit(0, W3D_MODEL_LEVEL_PIXELS) == 8.0);
	CHECK(levels.PixelsPerUnit(1, W3D_MODEL_LEVEL_PIXELS) == 4.0);
	CHECK(levels.PixelsPerUnit(2, W3D_MODEL_LEVEL_PIXELS) == 2.0);
	CHECK(levels.PixelsPerUnit(0, W3D_MODEL_LEVEL_TEXELS) == 4.0);
	CHECK(levels.PixelsPerUnit(3, W3D_MODEL_LEVEL_PIXELS) == 0.0); // no such version
	CHECK(levels.Choose(8.0, W3D_MODEL_LEVEL_PIXELS) == 0);
	CHECK(levels.Choose(7.99, W3D_MODEL_LEVEL_PIXELS) == 1);
	CHECK(levels.Choose(4.0, W3D_MODEL_LEVEL_PIXELS) == 1);
	CHECK(levels.Choose(3.99, W3D_MODEL_LEVEL_PIXELS) == 2);
	CHECK(levels.Choose(4.0, W3D_MODEL_LEVEL_TEXELS) == 0); // the same scale in a shadow map keeps the full model
}

TEST_CASE("model levels: a version that is no lighter is left out")
{
	// GUMAArms_SKNM has the full model's 386 solid triangles; only the L file is lighter
	ModelLevels levels;
	REQUIRE(levels.Add(386, 400.0));
	CHECK_FALSE(levels.Add(386, 400.0));
	CHECK_FALSE(levels.Add(400, 400.0));
	CHECK_FALSE(levels.Add(0, 400.0));
	CHECK_FALSE(levels.Add(222, 0.0));
	CHECK(levels.Count() == 1);
	REQUIRE(levels.Add(222, 390.0));
	CHECK(levels.Count() == 2);
	CHECK(levels.Choose(1.0, 1.0) == 0);
	CHECK(levels.Choose(0.9, 1.0) == 1);
}

TEST_CASE("model levels: stop S-7777 names what differs from retail")
{
	const W3DStopHit hit = W3D_Model_Levels_Stop();
	CHECK(hit.Id == "S-7777");
	CHECK(hit.Message == "[S-7777] horde members are drawn with the M or L version of their model where the full model's triangles are smaller than 4 pixels "
		"(shadows: than a texel of the shadow map); retail draws one version for the whole game");
}

TEST_CASE("model levels: the surface is measured in the bind pose")
{
	const HTreePose bind = twoBones();
	auto area = [&](const MeshRenderData &mesh, int bone) {
		double out = 1.0; // it adds to what is there
		REQUIRE(W3D_Mesh_Surface_Area(mesh, bind, bone, out));
		return out - 1.0;
	};
	CHECK(area(triangle(false), 0) == 6.0);
	CHECK(area(triangle(false), 1) == 6.0); // moved, not stretched
	// the third corner hangs on the second bone: (3, 0, 0) and (0, 4, 10) span half of |(0, -30, 12)|
	CHECK(area(triangle(true), 0) == (1.0 + 0.5 * std::sqrt(30.0 * 30.0 + 12.0 * 12.0)) - 1.0);
}

TEST_CASE("model levels: a mesh with a bone outside the skeleton is refused, not measured")
{
	const HTreePose bind = twoBones();
	double area = 5.0;
	CHECK_FALSE(W3D_Mesh_Surface_Area(triangle(false), bind, 2, area));
	CHECK_FALSE(W3D_Mesh_Surface_Area(triangle(false), bind, -1, area));
	MeshRenderData skin = triangle(true);
	skin.Bone0[2] = 2; // a file made for a larger skeleton
	CHECK_FALSE(W3D_Mesh_Surface_Area(skin, bind, 0, area));
	skin = triangle(true);
	skin.Bone1[0] = 9; // the second bone of a vertex counts only with a weight
	CHECK(W3D_Mesh_Surface_Area(skin, bind, 0, area));
	area = 5.0;
	skin.Weight0[0] = 0.5f;
	skin.Weight1[0] = 0.5f;
	CHECK_FALSE(W3D_Mesh_Surface_Area(skin, bind, 0, area));
	CHECK(area == 5.0); // as it was
}

TEST_CASE("model levels: each surface needs a surface of its own with the same material")
{
	auto compare = [](const std::vector<std::string> &full, const std::vector<std::string> &lighter) {
		return W3D_Pair_Level_Surfaces(full.size(), lighter.size(), [&](std::size_t i, std::size_t k) { return full[i] == lighter[k] ? std::string() : std::string("texture"); });
	};
	CHECK(compare({}, {}) == "");
	CHECK(compare({ "steel", "cloth" }, { "cloth", "steel" }) == ""); // in any order
	CHECK(compare({ "steel", "steel", "cloth" }, { "steel", "cloth", "steel" }) == "");
	CHECK(compare({ "steel", "cloth" }, { "steel", "wood" }) == "texture");
	CHECK(compare({ "steel", "steel" }, { "steel" }) == "number of surfaces"); // one lost
	CHECK(compare({ "steel" }, { "steel", "steel" }) == "number of surfaces"); // one more
	CHECK(compare({ "steel", "steel", "cloth" }, { "steel", "cloth", "cloth" }) == "texture"); // as many, but one steel surface became cloth
	CHECK(compare({ "steel", "cloth", "cloth" }, { "steel", "steel", "cloth" }) == "texture");
}

TEST_CASE("model levels: the parts of two versions pair one to one")
{
	const std::vector<ModelLevelMesh> full = { { "BAT_SHIELD", 22, false }, { "MANATARMS", 0, true } };
	std::string why;
	CHECK(pairs(full, { { "manatarms", 0, true }, { "BAT_SHIELD", 22, false } }, why) == std::vector<int>{ 1, 0 }); // by name, in any order and case
	CHECK(pairs(full, { { "BAT_SHIELD", 22, false }, { "MANATARMS_03", 0, true } }, why) == std::vector<int>{ 0, 1 }); // one part has another name
	// a part missing, one too many, one on another bone, one no longer a skin, two renamed: which is which cannot be known
	CHECK(pairs(full, { { "MANATARMS", 0, true } }, why).empty());
	CHECK(why == "it has 1 solid parts, the full model 2");
	CHECK(pairs(full, { { "BAT_SHIELD", 22, false }, { "MANATARMS", 0, true }, { "CLOAK", 0, true } }, why).empty());
	CHECK(why == "it has 3 solid parts, the full model 2");
	CHECK(pairs(full, { { "BAT_SHIELD", 21, false }, { "MANATARMS", 0, true } }, why).empty());
	CHECK(why == "it has no part for BAT_SHIELD");
	CHECK(pairs(full, { { "BAT_SHIELD", 22, false }, { "MANATARMS_03", 0, false } }, why).empty());
	CHECK(why == "it has no part for MANATARMS");
	CHECK(pairs(full, { { "SHIELD_03", 22, false }, { "MANATARMS_03", 0, true } }, why).empty());
}

TEST_CASE("model levels: files are known by who supplies them")
{
	std::mt19937_64 rng((unsigned long long)std::chrono::steady_clock::now().time_since_epoch().count());
	const fs::path root = fs::temp_directory_path() / ("openbfme-levels-" + std::to_string(rng()));
	struct Remove
	{
		fs::path path;
		~Remove() { std::error_code ec; fs::remove_all(path, ec); }
	} remove{ root };
	Win32BIGFileSystem big;
	auto mount = [&](const std::string &folder, const std::string &name, const std::vector<std::pair<std::string, std::string>> &entries, bool overwrite) {
		fs::create_directories(root / folder);
		const std::string path = (root / folder / name).u8string();
		std::ofstream(path, std::ios::binary) << asString(makeBig("BIG4", entries));
		std::string error;
		std::unique_ptr<ArchiveFile> archive = big.openArchiveFile(path, &error);
		REQUIRE_MESSAGE(archive, error);
		big.mountArchive(std::move(archive), path, overwrite);
	};
	const std::string near = "art\\w3d\\zz\\zzman_skn.w3d", far = "art\\w3d\\zz\\zzman_sknl.w3d", other = "art\\w3d\\zz\\zzorc_skn.w3d";
	mount("game", "w3d.big", { { near, "a" }, { far, "b" }, { other, "c" } }, false);
	mount("game", "patch.big", { { "art\\w3d\\zz\\zzorc_sknl.w3d", "d" } }, false);
	ArchiveW3DFileSource source(big);
	const std::string game = (root / "game").u8string();
	CHECK(source.Origin(near) == game);
	CHECK(source.Origin(near) == source.Origin(far));
	CHECK(source.Origin(other) == source.Origin("art\\w3d\\zz\\zzorc_sknl.w3d")); // two archives of one install belong together
	CHECK(source.Origin("art\\w3d\\zz\\none.w3d").empty());
	// a mod that replaces the full model only, from the game's own folder: the game's far file no longer belongs to it
	mount("game", "mymod.big", { { near, "e" } }, true);
	CHECK(source.Origin(near) == "mod:" + game);
	CHECK(source.Origin(far) == game);

	// BFME1's folder is not checked against the game's own files: an archive next to the game's may be a mod's, so only files of one archive belong together
	mount("game", "ini.big", { { "Data\\INI\\Default\\SubsystemLegend.ini", "; legend" } }, false);
	CHECK(source.Origin(far) == (root / "game" / "w3d.big").u8string());
	CHECK(source.Origin(far) == source.Origin(other));
	CHECK(source.Origin("art\\w3d\\zz\\zzorc_sknl.w3d") == (root / "game" / "patch.big").u8string());
	CHECK(source.Origin(near) == "mod:" + game);
	CHECK(source.Origin("art\\w3d\\zz\\none.w3d").empty());
	mount("game", "expansion.big", { { "Data\\INI\\Default\\SubsystemLegendExpansion1.ini", "; legend" } }, false); // RotWK's data again
	CHECK(source.Origin(far) == game);

	// an asset pack with the full model of one unit and all of another's
	for (const char *file : { "zzorc_skn.w3d", "zzorc_sknl.w3d", "zzman_skn.w3d" })
	{
		fs::create_directories(root / "MyPack" / "models");
		std::ofstream((root / "MyPack" / "models" / file).u8string(), std::ios::binary) << "x";
	}
	AssetPacks packs;
	std::vector<std::string> errors;
	REQUIRE_MESSAGE(packs.addPack((root / "MyPack").u8string(), errors), (errors.empty() ? std::string() : errors.front()));
	const AssetPackW3DFileSource packed(std::make_unique<ArchiveW3DFileSource>(big), packs);
	CHECK(packed.Origin(other) == "pack:MyPack");
	CHECK(packed.Origin("art\\w3d\\zz\\zzorc_sknl.w3d") == "pack:MyPack");
	CHECK(packed.Origin(near) == "pack:MyPack");
	CHECK(packed.Origin(far) == game);
}
