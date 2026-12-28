// OpenBFME unit tests. GPL-3.0.
// The Options menu's Shader Detail (ShaderLOD) picks the technique of the normalmapped.fx materials (stops S-3402, S-023). The expected techniques follow
// from the binary's rule (BFME2 1.06: 0x55288F, 0x552E4D) applied by hand to the effect's technique list; the expected formulas are the compiled programs'
// (normalmapped.fxo blobs 24, 26, 28 and 30 of tools/render/d3d9_disasm.py). No retail file is read.

#include "doctest.h"

#include "Common/ShaderVaryings.h"
#include "Libraries/WWVegas/WW3D2/fxtechnique.h"
#include "Libraries/WWVegas/WW3D2/w3dshadergen.h"

#include <array>
#include <fstream>
#include <iterator>
#include <string>

namespace
{
bool has(const std::string &code, const std::string &text)
{
	return code.find(text) != std::string::npos;
}

W3DShaderKey fxKey(int technique)
{
	W3DShaderKey k;
	k.Fx = k.Texturing = k.Tex[0] = k.NormalMap = k.Tangents = true;
	k.PriGradient = W3D_GRADIENT_MODULATE;
	k.FxTechnique = technique;
	return k;
}

std::array<int, 4> byLevel(int index)
{
	std::array<int, 4> out{};
	for (int level = 0; level < 4; ++level)
	{
		std::string error;
		out[(size_t)level] = W3D_NormalMapped_Technique(index, level, &error);
		CHECK(error == "");
	}
	return out;
}

ShaderVaryings::Result varyings(const W3DShaderKey &key)
{
	return ShaderVaryings::Count(Generate_W3D_Shader_Code(key), "shaders/w3d.gdshader", [](const std::string &rel, std::string &out) {
		std::ifstream file(std::string(OPENBFME_DOCS_DIR) + "/../godot/" + rel, std::ios::binary);
		out.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
		return !out.empty();
	});
}
} // namespace

TEST_CASE("fx material detail: Shader Detail picks the technique and the material's own technique caps it")
{
	using Levels = std::array<int, 4>; // Low, Medium, High, Ultra High
	CHECK(byLevel(2) == Levels{ W3D_FX_TECHNIQUE_LOW, W3D_FX_TECHNIQUE_MEDIUM, W3D_FX_TECHNIQUE_HIGH, W3D_FX_TECHNIQUE_HIGH }); // Default
	CHECK(byLevel(1) == Levels{ W3D_FX_TECHNIQUE_LOW, W3D_FX_TECHNIQUE_MEDIUM, W3D_FX_TECHNIQUE_MEDIUM, W3D_FX_TECHNIQUE_MEDIUM }); // Default_M
	CHECK(byLevel(0) == Levels{ W3D_FX_TECHNIQUE_LOW, W3D_FX_TECHNIQUE_LOW, W3D_FX_TECHNIQUE_LOW, W3D_FX_TECHNIQUE_LOW }); // Default_L
}

TEST_CASE("fx material detail: an index that names no lighting technique is reported and drawn as High")
{
	for (int index : { -1, 3, 4, 255 }) // 3 is _CreateShadowMap
	{
		for (int level = 0; level < 4; ++level)
		{
			CAPTURE(index);
			CAPTURE(level);
			std::string error;
			CHECK(W3D_NormalMapped_Technique(index, level, &error) == W3D_FX_TECHNIQUE_HIGH);
			CHECK(error == "technique index " + std::to_string(index) + " is no lighting technique of normalmapped.fxo, drawn as Default");
		}
	}
}

TEST_CASE("fx material detail: Low lights per vertex, without the normal map and the specular")
{
	const std::string code = Generate_W3D_Shader_Code(fxKey(W3D_FX_TECHNIQUE_LOW));
	// blob 30: the three lights, * DiffuseColor + ambient, * 0.5, in a colour register (saturated); blob 28: * tex * 2
	CHECK(has(code, "vec3 dsum = lc[0] * max(dot(wn, ld[0]), 0.0) + lc[2] * max(dot(wn, ld[2]), 0.0);"));
	CHECK(has(code, "dsum += lc[1] * max(dot(wn, ld[1]), 0.0);"));
	CHECK(has(code, "v_fxlit = clamp((dsum * w3d_diffuse.rgb + amb * w3d_ambient_mat) * 0.5, 0.0, 1.0);"));
	CHECK(has(code, "cur = vec4(t0.rgb * v_fxlit * 2.0, t0.a);"));
	const std::string fragment = code.substr(code.find("void fragment()"));
	CHECK_FALSE(has(fragment, "w3d_normal"));
	CHECK_FALSE(has(fragment, "w3d_spec_color"));
	CHECK_FALSE(has(code, "v_lt1"));
}

TEST_CASE("fx material detail: Medium lights light 1 per pixel and takes the highlight from light 0")
{
	const std::string code = Generate_W3D_Shader_Code(fxKey(W3D_FX_TECHNIQUE_MEDIUM));
	// blob 26: lights 0 and 2 per vertex (a texture coordinate, not saturated), L of light 1, H of light 0, in the frame of the High technique
	CHECK(has(code, "vec3 fx = -normalize(mat3(MODEL_MATRIX) * w3d_to_godot(bn));"));
	CHECK(has(code, "vec3 fy = -normalize(mat3(MODEL_MATRIX) * w3d_to_godot(tg));"));
	CHECK(has(code, "vec3 dsum = lc[0] * max(dot(wn, ld[0]), 0.0) + lc[2] * max(dot(wn, ld[2]), 0.0);"));
	CHECK_FALSE(has(code, "dsum += lc[1]"));
	CHECK(has(code, "v_fxlit = dsum * w3d_diffuse.rgb + amb * w3d_ambient_mat;"));
	CHECK(has(code, "v_lt1 = vec3(dot(ld[1], fx), dot(ld[1], fy), dot(ld[1], wn));"));
	CHECK(has(code, "v_ht0 = normalize(vec3(dot(vv + ld[0], fx), dot(vv + ld[0], fy), dot(vv + ld[0], wn)));"));
	// blob 24
	CHECK(has(code, "nt.xy *= w3d_bump;"));
	CHECK(has(code, "float ndl = dot(nt, v_lt1);"));
	CHECK(has(code, "float ndh = dot(nt, v_ht0);"));
	CHECK(has(code, "float sp = (ndh > 0.0 && ndl > 0.0) ? pow(ndh, w3d_shininess) : 0.0;"));
	CHECK(has(code, "cur = vec4(t0.rgb * (v_fxlit + lc[1] * w3d_diffuse.rgb * max(ndl, 0.0)) + lc[0] * w3d_spec_color * sp, t0.a);"));
}

TEST_CASE("fx material detail: each technique is its own shader, and only an FX material has one")
{
	const W3DShaderKey low = fxKey(W3D_FX_TECHNIQUE_LOW), medium = fxKey(W3D_FX_TECHNIQUE_MEDIUM), high = fxKey(W3D_FX_TECHNIQUE_HIGH);
	CHECK(low.Id() == high.Id() + "_fxl");
	CHECK(medium.Id() == high.Id() + "_fxm");
	W3DShaderKey classic = high, classicLow = low;
	classic.Fx = classicLow.Fx = false;
	CHECK(classicLow.Id() == classic.Id());
	CHECK(Generate_W3D_Shader_Code(classicLow) == Generate_W3D_Shader_Code(classic));
}

TEST_CASE("fx material detail: the lower techniques need fewer of Intel's 29 varying locations than High")
{
	for (int occlusion : { 0, 1, 2 })
	{
		for (int blend = W3D_GODOT_BLEND_OPAQUE; blend <= W3D_GODOT_BLEND_APPROX_ADD; ++blend)
		{
			for (bool alphaOverride : { false, true })
			{
				CAPTURE(occlusion);
				CAPTURE(blend);
				CAPTURE(alphaOverride);
				const int shadow = occlusion == 0 && blend == W3D_GODOT_BLEND_OPAQUE && !alphaOverride ? 2 : 0;
				const int expected[] = { 1, 3, 5 }; // Low, Medium, High: beside Forward+'s 15 and the generator's 6
				for (int technique = 0; technique < 3; ++technique)
				{
					CAPTURE(technique);
					W3DShaderKey key = fxKey(technique);
					key.OcclusionPass = occlusion;
					key.Blend = blend;
					key.AlphaOverride = alphaOverride;
					const ShaderVaryings::Result result = varyings(key);
					REQUIRE(result.ok);
					CHECK(result.used == 15 + 6 + expected[technique] + shadow);
				}
			}
		}
	}
}
