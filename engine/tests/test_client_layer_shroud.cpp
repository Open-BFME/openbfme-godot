// OpenBFME unit tests. GPL-3.0.
//
// The local player's shroud over the map's client-only layer (trees, shrubs, props):
//   * Shaders.big vegetation.fxo (both editions), ps_2_0: `mul r0, r1, r0` is the last operation before oC0, r1 = the ShroudSampler texel: the fogged
//     colour times the texel's red and the alpha times its alpha, which the alpha test then reads
//   * RW 0x4EE041 (BFME2 0x4EE680), the prop buffer's draw loop: a SHROUDED prop is skipped, a fogged one is drawn with the shroud material pass

#include "doctest.h"

#include "Common/ShaderVaryings.h"
#include "GameClient/ShroudTexel.h"
#include "GameEngineDevice/W3DDevice/GameClient/W3DHardwareFog.h"
#include "Libraries/WWVegas/WW3D2/w3dshadergen.h"

#include <fstream>
#include <iterator>
#include <string>

namespace
{
std::string shaderFile(const std::string &rel)
{
	std::ifstream file(std::string(OPENBFME_DOCS_DIR) + "/../godot/" + rel, std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

int varyings(const W3DShaderKey &key)
{
	const ShaderVaryings::Result r = ShaderVaryings::Count(Generate_W3D_Shader_Code(key, W3DSamplerPolicy::Anisotropic), "shaders/w3d.gdshader",
		[](const std::string &rel, std::string &out) {
			out = shaderFile(rel);
			return !out.empty();
		});
	REQUIRE(r.ok);
	return (int)r.used;
}

W3DShaderKey surface()
{
	W3DShaderKey k;
	k.Texturing = true;
	k.Tex[0] = true;
	k.AlphaTest = true;
	k.Fog = W3DHardwareFog::FOG_ENABLE;
	return k;
}
} // namespace

TEST_CASE("client layer shroud: foliage multiplies colour and alpha by the shroud texel as vegetation.fxo, a prop its colour only (RW 0x4EE041)")
{
	W3DShaderKey tree = surface();
	tree.Vegetation = true;
	tree.ObjectShroud = true;
	W3DShaderKey prop = surface();
	prop.ObjectShroud = true;
	const std::string treeCode = Generate_W3D_Shader_Code(tree);
	const std::string propCode = Generate_W3D_Shader_Code(prop);

	// in the effect's order: the alpha before its test, the colour after the fog and saturated last; its shadow technique has no shroud
	size_t at = 0;
	for (const char *step : { "!IN_SHADOW_PASS", "cur.a *= w3d_shroud.a;", "cur.a < 95.5 / 255.0", "a < w3d_alpha_ref", "w3d_apply_fog(cur.rgb,",
			 "cur.rgb = cur.rgb * w3d_shroud.r;",
			 "ALBEDO = w3d_to_linear(clamp(cur.rgb" })
	{
		INFO(step);
		at = treeCode.find(step, at);
		REQUIRE(at != std::string::npos);
	}

	CHECK(propCode.find("cur.a *= w3d_shroud.a;") == std::string::npos);
	CHECK(propCode.find("cur.rgb = clamp(cur.rgb, 0.0, 1.0) * w3d_shroud.r;") != std::string::npos);
	CHECK(propCode.find("if (w3d_shroud.a <= 0.0) { discard; }") != std::string::npos);

	// a mesh without an alpha test of its own (PTree13) is still cut by the effect's
	W3DShaderKey untested = tree;
	untested.AlphaTest = false;
	CHECK(Generate_W3D_Shader_Code(untested).find("if (w3d_shroud.a < 1.0 && cur.a < 95.5 / 255.0) { discard; }") != std::string::npos);

	// two worlds have two shrouds: the texels belong to the material
	CHECK(treeCode.find("global uniform sampler2D w3d_shroud_tex") == std::string::npos);
	CHECK(treeCode.find("\nuniform sampler2D w3d_shroud_tex") != std::string::npos);

	// the texel is read at the pixel's world point: no varying more (Intel's 29)
	W3DShaderKey plain = tree;
	plain.ObjectShroud = false;
	CHECK(varyings(tree) == varyings(plain));
}

TEST_CASE("client layer shroud: every other surface keeps its shader")
{
	const W3DShaderKey plain = surface();
	CHECK(plain.Id().find("_shr") == std::string::npos);
	CHECK(Generate_W3D_Shader_Code(plain).find("w3d_shroud") == std::string::npos);

	W3DShaderKey shrouded = plain;
	shrouded.ObjectShroud = true;
	CHECK(shrouded.Id() != plain.Id());

	// what a multiplying surface darkens lies under the shroud already
	W3DShaderKey multiply = shrouded;
	multiply.Blend = W3D_GODOT_BLEND_MUL;
	CHECK(Generate_W3D_Shader_Code(multiply).find("w3d_shroud") == std::string::npos);
}

TEST_CASE("client layer shroud: the texel's alpha byte (RW 0x47266B: min((level - 4) * 255 / 46, 255), its high nibble)")
{
	const ShroudTexel::Colour white;
	CHECK(ShroudTexel::alphaByte(0, white) == 0); // ShroudAlpha: foliage fails its alpha test
	CHECK(ShroudTexel::alphaByte(4, white) == 0);
	CHECK(ShroudTexel::alphaByte(27, white) == 119); // 23 * 255 / 46 = 127 -> nibble 7
	CHECK(ShroudTexel::alphaByte(50, white) == 255);
	CHECK(ShroudTexel::alphaByte(127, white) == 255); // FogAlpha: darker, not cut
	CHECK(ShroudTexel::alphaByte(255, white) == 255);
}
