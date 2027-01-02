// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "Libraries/WWVegas/WW3D2/w3dshadergen.h"

TEST_CASE("Temporary tree snow accumulates independently and preserves leaf alpha")
{
	W3DShaderKey key;
	key.Texturing = key.Tex[0] = key.AlphaTest = true;
	CHECK(Generate_W3D_Shader_Code(key).find("wfx_tree_snow") == std::string::npos);
	CHECK(Generate_W3D_Shader_Code(key).find("wfx_tree_gust") == std::string::npos);
	key.Vegetation = true;
	const auto shader = Generate_W3D_Shader_Code(key);
	CHECK(shader.find("blizzard_eddy(point, wfx_time - 0.22)") != std::string::npos);
	CHECK(shader.find("height * smoothstep(0.0, 16.0, height)") != std::string::npos);
	CHECK(shader.find("global uniform float wfx_tree_snow;") != std::string::npos);
	CHECK(shader.find("if (wfx_tree_snow > 0.0)") != std::string::npos);
	CHECK(shader.find("wfx_blizzard") == std::string::npos);
	CHECK(shader.find("float cover = min(wfx_tree_snow, v_tree_exposure.w) * mix(0.055, 0.72,") != std::string::npos);
	CHECK(shader.find("t0.rgb = mix(t0.rgb, max(t0.rgb, winter), cover)") != std::string::npos);
	CHECK(shader.find("t0.a =") == std::string::npos);
	key.Tex[0] = false;
	CHECK(Generate_W3D_Shader_Code(key).find("wfx_tree_snow") == std::string::npos);
}
