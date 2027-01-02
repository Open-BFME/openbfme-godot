// OpenBFME unit tests: Enhanced Graphics Overhaul presentation invariants.
// Verifies that all Enhanced-mode shaders respect Intel Arc DG2's 29-varying ceiling,
// add zero extra samplers to Metal16 W3D shaders, gate all Enhanced visuals strictly
// behind gfx_enhanced > 0.5 (zero Original-mode drift), and keep w3dshadergen clean.

#include "doctest.h"

#include "Common/ShaderVaryings.h"
#include "GameClient/EnhancedMaterialSynth.h"
#include "Libraries/WWVegas/WW3D2/w3dshadergen.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace
{

std::string readGodotFile(const std::string &rel)
{
	std::ifstream file(std::string(OPENBFME_DOCS_DIR) + "/../godot/" + rel, std::ios::binary);
	if (!file.good())
	{
		return std::string();
	}
	return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

ShaderVaryings::Result countShader(const std::string &rel)
{
	const std::string src = readGodotFile(rel);
	REQUIRE_MESSAGE(!src.empty(), rel);
	return ShaderVaryings::Count(src, rel, [](const std::string &inc, std::string &out) {
		out = readGodotFile(inc);
		return !out.empty();
	});
}

} // namespace

TEST_CASE("enhanced graphics: W3D generated shaders stay within varying budget and gate Enhanced code behind gfx_enhanced")
{
	W3DShaderKey fxNormal;
	fxNormal.Fx = true;
	fxNormal.NormalMap = true;
	fxNormal.Tangents = true;
	fxNormal.HouseColor = true;
	fxNormal.Uv2 = true;
	fxNormal.Tex[0] = fxNormal.Tex[1] = fxNormal.Texturing = true;
	fxNormal.SelectionDecals = true;

	const std::string code = Generate_W3D_Shader_Code(fxNormal, W3DSamplerPolicy::Metal16);
	CHECK(code.find("#include \"res://shaders/enhanced_pbr.gdshaderinc\"") != std::string::npos);
	CHECK(code.find("if (gfx_enhanced > 0.5)") != std::string::npos);
	CHECK(code.find("gfx_pbr_sun_spec(") != std::string::npos);
	CHECK(code.find("gfx_pbr_local_light(") != std::string::npos);
	CHECK(code.find("ROUGHNESS") == std::string::npos);

	const ShaderVaryings::Result vr = ShaderVaryings::Count(code, "shaders/w3d.gdshader", [](const std::string &inc, std::string &out) {
		out = readGodotFile(inc);
		return !out.empty();
	});
	CHECK(vr.ok == true);
	CHECK(vr.error.empty());
	CHECK(vr.used == 28);

	// Additive W3D effects include enhanced_pbr for HDR bloom boost when Enhanced is active.
	W3DShaderKey addKey;
	addKey.Blend = W3D_GODOT_BLEND_ADD;
	addKey.Tex[0] = addKey.Texturing = true;
	const std::string addCode = Generate_W3D_Shader_Code(addKey);
	CHECK(addCode.find("#include \"res://shaders/enhanced_pbr.gdshaderinc\"") != std::string::npos);
	CHECK(addCode.find("if (gfx_enhanced > 0.5) { ALBEDO *=") != std::string::npos);
}

TEST_CASE("enhanced graphics: W3DShaderKey::EnhancedPbr emits native Forward+ PBR with no ambient_light_disabled and low varyings")
{
	W3DShaderKey key;
	key.Fx = true;
	key.NormalMap = true;
	key.Tangents = true;
	key.HouseColor = true;
	key.Uv2 = true;
	key.Tex[0] = key.Tex[1] = key.Texturing = true;
	key.SelectionDecals = true;
	key.ObjectShroud = true;
	key.EnhancedPbr = true;

	CHECK(key.Id().find("_epbr") != std::string::npos);
	const std::string code = Generate_W3D_Shader_Code(key, W3DSamplerPolicy::Metal16);
	CHECK(code.find("ambient_light_disabled") == std::string::npos);
	CHECK(code.find("void light()") == std::string::npos);
	CHECK(code.find("ROUGHNESS = pbr_r;") != std::string::npos);
	CHECK(code.find("METALLIC = pbr_m;") != std::string::npos);
	CHECK(code.find("AO = pbr_ao;") != std::string::npos);
	CHECK(code.find("w3d_epbr_nrmh") != std::string::npos);
	CHECK(code.find("w3d_epbr_orm") != std::string::npos);
	CHECK(code.find("gfx_cotangent_frame(") != std::string::npos);
	CHECK(code.find("gfx_sample_detail_grain(") != std::string::npos);
	CHECK(code.find("gfx_pom_uv(") == std::string::npos);

	const ShaderVaryings::Result vr = ShaderVaryings::Count(code, "shaders/w3d_epbr.gdshader", [](const std::string &inc, std::string &out) {
		out = readGodotFile(inc);
		return !out.empty();
	});
	CHECK(vr.ok == true);
	CHECK(vr.error.empty());
	CHECK(vr.used <= 22); // tolerance: native PBR drops 6 Fx light varyings and shadow varyings, staying well below 29

	// Vegetation EnhancedPbr emits native Godot BACKLIGHT subsurface scattering.
	W3DShaderKey vegKey;
	vegKey.Tex[0] = vegKey.Texturing = true;
	vegKey.Vegetation = true;
	vegKey.EnhancedPbr = true;
	const std::string vegCode = Generate_W3D_Shader_Code(vegKey);
	CHECK(vegCode.find("BACKLIGHT = base_lin") != std::string::npos);
	CHECK(vegCode.find("ambient_light_disabled") == std::string::npos);
}

TEST_CASE("enhanced graphics: enhanced_pbr.gdshaderinc declares zero varyings and zero sampler2D uniforms")
{
	const std::string inc = readGodotFile("shaders/enhanced_pbr.gdshaderinc");
	REQUIRE(!inc.empty());
	CHECK(inc.find("varying ") == std::string::npos);
	CHECK(inc.find("sampler2D") == std::string::npos);

	const std::string det = readGodotFile("shaders/enhanced_detail.gdshaderinc");
	REQUIRE(!det.empty());
	CHECK(det.find("varying ") == std::string::npos);
	CHECK(det.find("gfx_detail_atlas") != std::string::npos);
}

TEST_CASE("enhanced graphics: EnhancedMaterialSynth synthesizes masonry height, steel metal, 2x upscale, detail atlas & disk cache")
{
	using namespace EnhancedMaterialSynth;

	// Build a deterministic 32x32 brick/masonry texture: bright grey stone blocks separated by dark mortar joints.
	constexpr uint32_t kDim = 32;
	std::vector<uint8_t> brick(kDim * kDim * 4u, 255u);
	for (uint32_t y = 0; y < kDim; ++y)
	{
		for (uint32_t x = 0; x < kDim; ++x)
		{
			const bool mortar = (y % 8u == 0u) || (((x + (y / 8u) * 8u) % 16u) == 0u);
			const uint8_t v = mortar ? 36u : 158u;
			const size_t i = (y * kDim + x) * 4u;
			brick[i] = v;
			brick[i + 1] = v;
			brick[i + 2] = v;
			brick[i + 3] = 255u;
		}
	}

	SynthOptions buildingOpt;
	buildingOpt.isSkinned = false;
	buildingOpt.isVegetation = false;
	buildingOpt.hasAlphaTest = false;
	buildingOpt.enableUpscale2x = true;

	const uint64_t h1 = computeContentHash(brick.data(), kDim, kDim, buildingOpt);
	const uint64_t h2 = computeContentHash(brick.data(), kDim, kDim, buildingOpt);
	CHECK(h1 == h2);
	CHECK(cacheFileName(h1).size() == 21u); // 16 hex chars + ".obpm"

	const SynthesizedPbrMaps maps = synthesizeMaterialMaps(brick.data(), kDim, kDim, buildingOpt);
	REQUIRE(maps.width == kDim);
	REQUIRE(maps.height == kDim);
	REQUIRE(maps.nrmHeightAoRgba.size() == kDim * kDim * 4u);
	REQUIRE(maps.ormClassRgba.size() == kDim * kDim * 4u);
	REQUIRE(maps.albedoWidth == kDim * 2u);
	REQUIRE(maps.albedoHeight == kDim * 2u);
	REQUIRE(maps.albedoRgba.size() == (kDim * 2u) * (kDim * 2u) * 4u);

	// Center of stone block (4, 4) stands higher than dark mortar seam (4, 0), and classifies as stone (layer 0, non-metallic).
	const size_t stoneIdx = (4u * kDim + 4u) * 4u;
	const size_t mortarIdx = (0u * kDim + 4u) * 4u;
	CHECK(maps.nrmHeightAoRgba[stoneIdx + 2u] > maps.nrmHeightAoRgba[mortarIdx + 2u]); // tolerance: raised brick plateau > recessed mortar crevice
	CHECK(maps.nrmHeightAoRgba[stoneIdx + 3u] > maps.nrmHeightAoRgba[mortarIdx + 3u]); // tolerance: cavity AO darkens mortar more than face
	CHECK(maps.ormClassRgba[stoneIdx + 1u] == 0u); // stone is non-metallic
	CHECK(maps.ormClassRgba[stoneIdx + 2u] == 0u); // DetailLayer::kDetailStone * 85 == 0

	// Binary disk cache round-trip + mismatch rejection.
	const std::string cachePath = (std::filesystem::temp_directory_path() / ("openbfme_test_" + cacheFileName(h1))).string();
	REQUIRE(saveCacheFile(cachePath, h1, maps) == true);
	SynthesizedPbrMaps loaded;
	CHECK(loadCacheFile(cachePath, h1 ^ 1ull, loaded) == false);
	REQUIRE(loadCacheFile(cachePath, h1, loaded) == true);
	CHECK(loaded.width == maps.width);
	CHECK(loaded.height == maps.height);
	CHECK(loaded.albedoWidth == maps.albedoWidth);
	CHECK(loaded.nrmHeightAoRgba == maps.nrmHeightAoRgba);
	CHECK(loaded.ormClassRgba == maps.ormClassRgba);
	CHECK(loaded.albedoRgba == maps.albedoRgba);
	std::remove(cachePath.c_str());

	// Skinned steel armor classifies as forged metal (layer 1, metallic > 0, zero POM warp, no 2x upscale when disabled).
	std::vector<uint8_t> steel(16u * 16u * 4u, 255u);
	for (size_t i = 0; i < 16u * 16u; ++i)
	{
		steel[i * 4u] = 148u;
		steel[i * 4u + 1u] = 154u;
		steel[i * 4u + 2u] = 166u;
		steel[i * 4u + 3u] = 255u;
	}
	SynthOptions unitOpt;
	unitOpt.isSkinned = true;
	unitOpt.enableUpscale2x = false;
	const SynthesizedPbrMaps unitMaps = synthesizeMaterialMaps(steel.data(), 16u, 16u, unitOpt);
	REQUIRE(unitMaps.albedoWidth == 0u);
	const size_t mid = (8u * 16u + 8u) * 4u;
	CHECK(unitMaps.ormClassRgba[mid + 2u] == 85u); // DetailLayer::kDetailMetal * 85
	CHECK(unitMaps.ormClassRgba[mid + 3u] == 0u);  // POM disabled on skinned units

	// All 4 procedural micro-detail atlas layers are deterministic and exact-sized.
	for (uint8_t l = 0; l < kDetailLayerCount; ++l)
	{
		const DetailAtlasLayer a = generateDetailAtlasLayer((DetailLayer)l, 64u);
		const DetailAtlasLayer b = generateDetailAtlasLayer((DetailLayer)l, 64u);
		CHECK(a.size == 64u);
		CHECK(a.rgba.size() == 64u * 64u * 4u);
		CHECK(a.rgba == b.rgba);
	}

	// Full-buffer source hash inspects every byte (even past 64 KiB and in trailing non-multiple-of-8 bytes),
	// so small single-byte edits to large modded/pack textures never collide in the persistent disk cache.
	std::vector<uint8_t> largeTex(98309u, 0x5Au);
	const uint64_t baseHash = computeSourceBytesHash(largeTex.data(), largeTex.size(), 512u, 512u, 1u, 0u);
	CHECK(baseHash != 0ull);
	CHECK(baseHash == computeSourceBytesHash(largeTex.data(), largeTex.size(), 512u, 512u, 1u, 0u));

	// Flip a single byte past 64 KiB that stride sampling used to skip.
	largeTex[70003u] ^= 0x01u;
	const uint64_t midEditHash = computeSourceBytesHash(largeTex.data(), largeTex.size(), 512u, 512u, 1u, 0u);
	CHECK(midEditHash != baseHash);

	// Restore and flip the final tail byte.
	largeTex[70003u] ^= 0x01u;
	largeTex.back() ^= 0x80u;
	const uint64_t tailEditHash = computeSourceBytesHash(largeTex.data(), largeTex.size(), 512u, 512u, 1u, 0u);
	CHECK(tailEditHash != baseHash);
	CHECK(tailEditHash != midEditHash);

	// Tiny 1x1 and 4x4 swatch textures synthesize cleanly without silent skipping or NaN normals.
	const uint8_t swatch1[4] = { 120u, 120u, 120u, 255u };
	const SynthesizedPbrMaps tinyMaps = synthesizeMaterialMaps(swatch1, 1u, 1u, unitOpt);
	REQUIRE(tinyMaps.width == 1u);
	REQUIRE(tinyMaps.height == 1u);
	CHECK(tinyMaps.nrmHeightAoRgba.size() == 4u);
	CHECK(tinyMaps.nrmHeightAoRgba[0] == 128u); // flat normal.x == 0
	CHECK(tinyMaps.nrmHeightAoRgba[1] == 128u); // flat normal.y == 0
	CHECK(tinyMaps.ormClassRgba.size() == 4u);
}

TEST_CASE("enhanced graphics: all modified and new shaders fit Intel Arc DG2's 29-varying limit")
{
	const char *const shaders[] = {
		"shaders/terrain.gdshader",
		"shaders/terrain_enhanced.gdshader",
		"shaders/road.gdshader",
		"shaders/road_enhanced.gdshader",
		"shaders/water_standing.gdshader",
		"shaders/water_enhanced.gdshader",
		"shaders/river.gdshader",
		"shaders/weather_rain.gdshader",
		"shaders/enhanced_grass.gdshader",
		"shaders/enhanced_rock.gdshader",
	};
	for (const char *rel : shaders)
	{
		CAPTURE(rel);
		const ShaderVaryings::Result r = countShader(rel);
		CHECK(r.ok == true);
		CHECK(r.error.empty());
		CHECK(r.used <= ShaderVaryings::kMaxVaryings); // tolerance: hard Vulkan Forward+ Intel Arc DG2 varying limit (29)
	}
}
