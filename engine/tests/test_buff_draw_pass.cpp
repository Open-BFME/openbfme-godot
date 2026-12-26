// OpenBFME unit tests. GPL-3.0.
// W3DBuffBuffer's draw (RW 0x4D20C6 and its fill 0x4D1ACD; BFME2 0x4D28FA / 0x4D2301): W3D_Apply_Buff_Pass and the shader made from its key. The buffs
// themselves are in test_spell4_buffs.cpp.

#include "doctest.h"

#include "Libraries/WWVegas/WW3D2/w3dshadergen.h"

#include <string>

namespace
{
bool has(const std::string &text, const std::string &needle)
{
	return text.find(needle) != std::string::npos;
}

std::string renderModes(const std::string &code)
{
	const std::string head = "render_mode ";
	const size_t at = code.find(head);
	return at == std::string::npos ? std::string() : code.substr(at + head.size(), code.find(';', at) - at - head.size());
}

// a classic surface as EXHealbuff's PLANE06: a texture, the primary gradient MODULATE2X, an additive blend that writes no depth
W3DShaderKey glowSurface()
{
	W3DShaderKey k;
	k.Texturing = true;
	k.Tex[0] = true;
	k.PriGradient = W3D_GRADIENT_MODULATE2X;
	k.Blend = W3D_GODOT_BLEND_APPROX_ADD;
	k.DepthWrite = false;
	k.Fog = 2;
	return k;
}
} // namespace

TEST_CASE("buff draw pass: additive, unlit, no fog, no culling; the depth test only with PreDraw (RW 0x4D20C6)")
{
	W3DShaderKey over = glowSurface();
	over.AlphaTest = true;
	over.DepthWrite = true;
	over.HouseColor = true;
	W3DShaderKey pre = over;
	W3D_Apply_Buff_Pass(over, W3D_BUFF_PASS_OVER);
	W3D_Apply_Buff_Pass(pre, W3D_BUFF_PASS_PREDRAW);
	CHECK(renderModes(Generate_W3D_Shader_Code(over)) == "blend_add, depth_draw_never, depth_test_disabled, cull_disabled, unshaded, shadows_disabled");
	CHECK(renderModes(Generate_W3D_Shader_Code(pre)) == "blend_add, depth_draw_never, cull_disabled, unshaded, shadows_disabled");
	CHECK(over.Id() != pre.Id()); // each its own cached shader
	W3DShaderKey same = pre; // keys that differ in the pass alone: the Id must name it
	same.BuffPass = over.BuffPass;
	CHECK(same.Id() != pre.Id());
	same.BuffPass = 0;
	CHECK(same.Id() != pre.Id());
	for (const W3DShaderKey &k : { over, pre })
	{
		const std::string code = Generate_W3D_Shader_Code(k);
		CHECK_FALSE(has(code, "cur.rgb = v_instance.x > 1.5")); // the fog stage
		CHECK_FALSE(has(code, "discard"));
		CHECK_FALSE(has(code, "w3d_hc_tex"));
		CHECK(has(code, "\tALPHA = 1.0;\n"));
		CHECK(has(code, "\tp = w3d_point(base, b, vec3(0.0)) + VERTEX;\n")); // the pivot's translation only (RW 0x4D1D40)
	}
}

TEST_CASE("buff draw pass: the colour is texture * emissive * vertex colour * opacity, a stage doubled for MODULATE2X / SCALE2X (RW 0x4D28C2, 0x4D2BBF)")
{
	const std::string diffuse = "\tcur = vec4(v_lit0.rgb * 2.0 * v_fade, 1.0);\n";
	W3DShaderKey k = glowSurface();
	W3D_Apply_Buff_Pass(k, W3D_BUFF_PASS_OVER);
	CHECK(has(Generate_W3D_Shader_Code(k), diffuse + "\tcur.rgb = clamp(t0.rgb * cur.rgb * 2.0, 0.0, 1.0);\n\tfloat a = cur.a;\n"));
	k.PriGradient = W3D_GRADIENT_MODULATE;
	CHECK(has(Generate_W3D_Shader_Code(k), diffuse + "\tcur.rgb = clamp(t0.rgb * cur.rgb, 0.0, 1.0);\n\tfloat a = cur.a;\n"));
	// the second texture: a plain product for every detail colour but SCALE2X
	k.Tex[1] = true;
	k.DetailColor = W3D_DETAILCOLOR_ADD;
	CHECK(has(Generate_W3D_Shader_Code(k), diffuse + "\tcur.rgb = clamp(t0.rgb * cur.rgb, 0.0, 1.0);\n\tcur.rgb = clamp(t1.rgb * cur.rgb, 0.0, 1.0);\n\tfloat a = cur.a;\n"));
	k.DetailColor = W3D_DETAILCOLOR_SCALE2X;
	CHECK(has(Generate_W3D_Shader_Code(k), diffuse + "\tcur.rgb = clamp(t0.rgb * cur.rgb, 0.0, 1.0);\n\tcur.rgb = clamp(t1.rgb * cur.rgb * 2.0, 0.0, 1.0);\n\tfloat a = cur.a;\n"));
}

TEST_CASE("buff draw pass: the same surface outside a buff keeps its shader")
{
	const W3DShaderKey k = glowSurface();
	CHECK(k.BuffPass == 0);
	CHECK_FALSE(has(k.Id(), "_buff"));
	const std::string code = Generate_W3D_Shader_Code(k);
	CHECK(renderModes(code) == "blend_add, depth_draw_never, cull_back, unshaded, shadows_disabled");
	CHECK(has(code, "\tcur = vec4(t0.rgb * diff.rgb * 2.0, t0.a * diff.a);\n"));
	CHECK(has(code, "cur.rgb = v_instance.x > 1.5")); // fogged
	CHECK(has(code, "\tALPHA = v_fade;\n"));
	CHECK(has(code, "\tp = w3d_point(base, b, VERTEX);\n"));
}
