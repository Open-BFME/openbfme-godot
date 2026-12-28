// OpenBFME unit tests. GPL-3.0.
// The map's hardware fog on the GPU particles (stop S-198). gpuparticle.fxo picks the pixel program of `Default` by the index
// (Fog is on) * (1 + (ShaderType is 1 or 2)): 1 fades to the fog colour, 2 to black. The expected mode of every shader type is that rule applied by hand;
// tools/render/test_gpu_particle_fog_binary_facts.py reads the rule from the effect. No retail file is read here.

#include "doctest.h"

#include "GameClient/FXParticleSystem.h"
#include "GameClient/ParticleDraw.h"
#include "GameEngineDevice/W3DDevice/GameClient/W3DHardwareFog.h"
#include "Libraries/WWVegas/WW3D2/fxshadergen.h"

#include <algorithm>
#include <string>
#include <vector>

namespace
{
using namespace FXParticleSystem;

std::size_t only(const std::string &code, const std::string &text)
{
	const std::size_t at = code.find(text);
	REQUIRE(at != std::string::npos);
	REQUIRE(code.find(text, at + 1) == std::string::npos);
	return at;
}
} // namespace

TEST_CASE("gpu particle fog: the additive shader types fade to black, every other one to the fog colour")
{
	const struct
	{
		int shader;
		W3DHardwareFog::FogMode mode;
	} kExpected[] = {
		{ PARTICLE_SHADER_NONE, W3DHardwareFog::FOG_ENABLE },
		{ PARTICLE_SHADER_ADDITIVE, W3DHardwareFog::FOG_SCALE_FRAGMENT },            // 1
		{ PARTICLE_SHADER_ADDITIVE_ALPHA_TEST, W3DHardwareFog::FOG_SCALE_FRAGMENT }, // 2
		{ PARTICLE_SHADER_ALPHA, W3DHardwareFog::FOG_ENABLE },
		{ PARTICLE_SHADER_ALPHA_TEST, W3DHardwareFog::FOG_ENABLE },
		{ PARTICLE_SHADER_MULTIPLY, W3DHardwareFog::FOG_ENABLE }, // not toward white, as the CPU particles' multiply
		{ PARTICLE_SHADER_ADDITIVE_NO_DEPTH_TEST, W3DHardwareFog::FOG_ENABLE },
		{ PARTICLE_SHADER_ALPHA_NO_DEPTH_TEST, W3DHardwareFog::FOG_ENABLE },
	};
	for (const auto &e : kExpected)
	{
		CAPTURE(e.shader);
		for (bool soft : { false, true })
		{
			CAPTURE(soft);
			only(FXShaderGen::GpuShader(e.shader, soft), W3DHardwareFog::GlslFor(e.mode));
		}
	}
}

TEST_CASE("gpu particle fog: it takes the vertex's eye range, after the texture and before the soft edge")
{
	for (int shader : { PARTICLE_SHADER_ADDITIVE, PARTICLE_SHADER_ALPHA, PARTICLE_SHADER_MULTIPLY })
	{
		CAPTURE(shader);
		for (bool soft : { false, true })
		{
			CAPTURE(soft);
			const std::string code = FXShaderGen::GpuShader(shader, soft);
			std::vector<std::size_t> order = {
				only(code, "\tVERTEX = (VIEW_MATRIX * vec4(pg, 1.0)).xyz;\n"),
				only(code, "\tfog_range = length(VERTEX);\n"),
				only(code, "\tvec4 c = mix(texture(tex, uv0), texture(tex, uv1), lerp_t) * vcol;\n"),
				only(code, "\tc.rgb = w3d_apply_fog(c.rgb, fog_range);\n"),
			};
			if (soft)
			{
				order.push_back(only(code, "\tfloat soft = soft_fade("));
			}
			order.push_back(only(code, "\tALBEDO = "));
			CHECK(std::is_sorted(order.begin(), order.end()));
		}
	}
}

TEST_CASE("gpu particle fog: the reported S-198 line names both fades")
{
	const std::string text = FogOmissionText();
	CHECK(text.find("additive GPU particles toward black") != std::string::npos);
	CHECK(text.find("the other GPU particles toward the fog colour") != std::string::npos);
	CHECK(text.find("without fog") == std::string::npos);
}
