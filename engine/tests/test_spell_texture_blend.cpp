#include "doctest.h"
#include "Libraries/WWVegas/WW3D2/w3dshadergen.h"

TEST_CASE("Spell texture swaps blend only replaced stages before alpha testing")
{
	W3DShaderKey key;
	key.Tex[0] = key.Tex[1] = key.AlphaTest = true;
	const auto id = key.Id();
	const auto regular = Generate_W3D_Shader_Code(key);
	CHECK(regular.find("w3d_source") == std::string::npos);
	CHECK(regular.find("v_source_weight") == std::string::npos);
	for (int stage : { 0, 1 })
	{
		auto spell = key;
		spell.BlendSource[stage] = true;
		CHECK(spell.Id() != id);
		const auto code = Generate_W3D_Shader_Code(spell);
		const auto sampler = "w3d_source" + std::to_string(stage);
		CHECK(code.find("uniform sampler2D " + sampler) != std::string::npos);
		CHECK(code.find("uniform sampler2D w3d_source" + std::to_string(1 - stage)) == std::string::npos);
		CHECK(code.find("v_source_weight = tint_slot") != std::string::npos);
		CHECK(code.find("v_source_weight = 2.0 * (v_fade - 1.0)") != std::string::npos);
		CHECK(code.find("v_fade = min(v_fade, 1.0)") != std::string::npos);
		const auto mix = code.find("texture(" + sampler);
		REQUIRE(mix != std::string::npos);
		CHECK(code.find("discard", mix) != std::string::npos);
	}
}