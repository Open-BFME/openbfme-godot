// OpenBFME unit tests. GPL-3.0.
// The Options menu's Shader Detail (ShaderLOD) picks the technique of the GPU particles (stop S-3402). The expected technique follows from the binary's
// rule (BFME2 1.06: 0x55288F, called with "gpuparticle.fx" and "Default" at 0x5F481A) applied by hand to the effect's technique list; the expected
// formulas are Default_L's programs (gpuparticle.fxo blobs 10 and 11 of tools/render/d3d9_disasm.py). No retail file is read.

#include "doctest.h"

#include "Common/ShaderVaryings.h"
#include "GameClient/FXParticleSystem.h"
#include "Libraries/WWVegas/WW3D2/fxshadergen.h"
#include "Libraries/WWVegas/WW3D2/fxtechnique.h"

#include <string>

namespace
{
using namespace FXParticleSystem;

const int kShaders[] = { PARTICLE_SHADER_ADDITIVE, PARTICLE_SHADER_ALPHA, PARTICLE_SHADER_MULTIPLY };

bool has(const std::string &code, const std::string &text)
{
	return code.find(text) != std::string::npos;
}

std::string from(const std::string &code, const std::string &text)
{
	const std::size_t at = code.find(text);
	REQUIRE(at != std::string::npos);
	return code.substr(at);
}
} // namespace

TEST_CASE("gpu particle detail: Low and Medium draw Default_L, High and Ultra High Default")
{
	CHECK(FX_GpuParticle_Low(0));
	CHECK(FX_GpuParticle_Low(1)); // no Default_M
	CHECK_FALSE(FX_GpuParticle_Low(2));
	CHECK_FALSE(FX_GpuParticle_Low(3));
}

TEST_CASE("gpu particle detail: Default_L moves, grows and turns the particles by its own formulas")
{
	for (int shader : kShaders)
	{
		CAPTURE(shader);
		const std::string vertex = from(FXShaderGen::GpuShader(shader, false, true), "void vertex()");
		CHECK(has(vertex, "vec3 d = age * (vel + drift + age * gravity);"));
		CHECK(has(vertex, "float size = age * sr0 + size0;"));
		CHECK(has(vertex, "float thz = wrap_angle((seed - 8.0) * z_rot_rate.x * age * 0.1 + zrot0);"));
		CHECK(has(vertex, "float thxy = wrap_angle((seed - 5.0) * xy_rot_rate.x * age * 0.1 + xyrot0);"));
		for (const char *unused : { "vel_damp", "size_rate_damp", "xy_rot_damp", "z_rot_damp", "xy_rot_rate.y", "z_rot_rate.y", "color_scale", "0.5 * gravity" })
		{
			CAPTURE(unused);
			CHECK_FALSE(has(vertex, unused));
		}
	}
}

TEST_CASE("gpu particle detail: Default_L shows one frame, from the first on, without the random colour")
{
	for (int shader : kShaders)
	{
		CAPTURE(shader);
		const std::string code = FXShaderGen::GpuShader(shader, false, true);
		CHECK(has(code, "float g_cur = fract(floor(age * speed_mult) * inv_tf) * tf_m1;"));
		CHECK(has(code, "vec4 k1 = color_keys[1];"));
		CHECK(has(code, "vec4 k2 = color_keys[2];"));
		CHECK(has(code, "vcol = clamp(col, 0.0, 1.0);"));
		CHECK(has(from(code, "void fragment()"), "vec4 c = texture(tex, uv0) * vcol;"));
		CHECK_FALSE(has(code, "uv1"));
		CHECK_FALSE(has(code, "lerp_t"));
	}
}

TEST_CASE("gpu particle detail: Default_L keeps the blend states and takes no fog")
{
	for (int shader : kShaders)
	{
		CAPTURE(shader);
		for (bool soft : { false, true })
		{
			CAPTURE(soft);
			const std::string low = FXShaderGen::GpuShader(shader, soft, true);
			const std::string high = FXShaderGen::GpuShader(shader, soft, false);
			CHECK(low.substr(0, low.find("uniform")) == high.substr(0, high.find("uniform"))); // shader type and render modes
			CHECK(low.substr(low.rfind("\tALBEDO")) == high.substr(high.rfind("\tALBEDO")));       // the output of the blend mode, soft or not
			CHECK(has(high, "w3d_apply_fog") == (shader == PARTICLE_SHADER_ALPHA));
			CHECK_FALSE(has(low, "fog_range"));
			CHECK_FALSE(has(low, "w3d_apply_fog"));
			const ShaderVaryings::Result count = ShaderVaryings::Count(low, "gpu low", [](const std::string &, std::string &) { return false; });
			REQUIRE(count.ok);
			CHECK(count.used == 15 + 2 + (soft ? 1 : 0)); // vcol, uv0 (+ soft_dist)
		}
	}
}
