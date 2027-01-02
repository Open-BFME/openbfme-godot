// OpenBFME. GPL-3.0. See w3dshadergen.h.

#include "Libraries/WWVegas/WW3D2/w3dshadergen.h"
#include "GameEngineDevice/W3DDevice/GameClient/W3DHardwareFog.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace
{

// Expression of ZH shader.cpp:690-910 stage 1 colour ops: l = current (stage 0 result), o = this stage's texture.
// D3D operands: Arg1 = TEXTURE, Arg2 = CURRENT unless a case says otherwise (SUBR, MODALPHAADDCOLOR).
std::string detailColorExpr(int func)
{
	switch (func)
	{
	case W3D_DETAILCOLOR_DETAIL: return "o.rgb";
	case W3D_DETAILCOLOR_SCALE: return "l.rgb * o.rgb";
	case W3D_DETAILCOLOR_INVSCALE: return "o.rgb + l.rgb * (vec3(1.0) - o.rgb)"; // D3DTOP_ADDSMOOTH
	case W3D_DETAILCOLOR_ADD: return "o.rgb + l.rgb";
	case W3D_DETAILCOLOR_SUB: return "o.rgb - l.rgb";   // D3DTOP_SUBTRACT, Arg1 = TEXTURE (the code, not the enum's comment)
	case W3D_DETAILCOLOR_SUBR: return "l.rgb - o.rgb";  // Arg1 = CURRENT
	case W3D_DETAILCOLOR_BLEND: return "o.rgb * o.a + l.rgb * (1.0 - o.a)"; // D3DTOP_BLENDTEXTUREALPHA
	case W3D_DETAILCOLOR_DETAILBLEND: return "o.rgb * l.a + l.rgb * (1.0 - l.a)"; // D3DTOP_BLENDCURRENTALPHA
	case W3D_DETAILCOLOR_ADDSIGNED: return "o.rgb + l.rgb - vec3(0.5)";
	case W3D_DETAILCOLOR_ADDSIGNED2X: return "(o.rgb + l.rgb - vec3(0.5)) * 2.0";
	case W3D_DETAILCOLOR_SCALE2X: return "l.rgb * o.rgb * 2.0";
	case W3D_DETAILCOLOR_MODALPHAADDCOLOR: return "l.rgb + l.a * o.rgb"; // D3DTOP_MODULATEALPHA_ADDCOLOR, Arg1 = CURRENT
	}
	return "l.rgb";
}

std::string detailAlphaExpr(int func)
{
	switch (func)
	{
	case W3D_DETAILALPHA_DETAIL: return "o.a";
	case W3D_DETAILALPHA_SCALE: return "l.a * o.a";
	case W3D_DETAILALPHA_INVSCALE: return "o.a + l.a * (1.0 - o.a)";
	}
	return "l.a";
}

std::string fmt(float v)
{
	char buf[32];
	std::snprintf(buf, sizeof(buf), "%.6f", (double)v);
	return buf;
}

} // namespace

float W3D_Lit_Specular(float ndl, float ndh, float power)
{
	const float p = std::max(-W3D_LIT_POWER_LIMIT, std::min(W3D_LIT_POWER_LIMIT, power));
	return (ndl > 0.0f && ndh > 0.0f) ? std::pow(ndh, p) : 0.0f;
}

float W3D_NormalMapped_Specular(const float nt[3], const float lt[3], const float ht[3], float exponent)
{
	const float ndl = nt[0] * lt[0] + nt[1] * lt[1] + nt[2] * lt[2];
	const float ndh = nt[0] * ht[0] + nt[1] * ht[1] + nt[2] * ht[2];
	return (ndh > 0.0f && ndl > 0.0f) ? std::pow(ndh, exponent) : 0.0f;
}

void W3D_FixedFunction_House_Color(const float t0[4], const float diffuse[3], float diffuseAlpha, const float specular[3], bool secondaryGradient,
	const float hc[4], float rgb[3], float *alpha)
{
	float a = t0[3] * diffuseAlpha;
	for (int i = 0; i < 3; ++i)
	{
		const float lit = t0[i] * diffuse[i] * 2.0f;
		rgb[i] = lit + (hc[i] - lit) * hc[3];
	}
	if (secondaryGradient)
	{
		for (int i = 0; i < 3; ++i)
		{
			const float spec = std::min(specular[i] * 2.0f, 1.0f);
			rgb[i] += a * spec; // stage 2: MODULATEALPHA_ADDCOLOR(CURRENT, SPECULAR)
			rgb[i] += spec;     // D3DRS_SPECULARENABLE
		}
	}
	*alpha = a;
}

std::string W3D_FixedFunction_House_Color_Stop(bool converted, bool lit, int secGradient)
{
	if (converted || !lit || secGradient == 0)
	{
		return std::string();
	}
	return "[S-6023] fixed-function house colour with the secondary gradient set: the specular is added after the BLENDTEXTUREALPHA blend twice (stage 2 "
		"MODULATEALPHA_ADDCOLOR(CURRENT, SPECULAR) scaled by the current alpha, then D3DRS_SPECULARENABLE), as RW 0x53764F-0x5376A4 / 0x537AE5 set up; the caps "
		"(Max_Textures_Per_Pass > 2, ModAlphaAddClr) are assumed set and D3D9's fixed-function specular rules are taken from the runtime's documentation";
}

void W3D_SimpleFx_Uv_Matrix(const float transform[4], float timeSeconds, float row0[4], float row1[4])
{
	row0[0] = transform[0];
	row0[1] = 0.0f;
	row0[2] = timeSeconds * transform[2];
	row0[3] = 0.0f;
	row1[0] = 0.0f;
	row1[1] = transform[1];
	row1[2] = timeSeconds * transform[3];
	row1[3] = 0.0f;
}

float W3D_Pack_Particle_Material(W3DParticleMaterial what, float r, float g, float b, float opacity)
{
	auto unit = [](float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }; // a NaN gives 0
	auto byte = [&](float v) { return (int)(unit(v) * 255.0f + 0.5f); };
	switch (what)
	{
	case W3DParticleMaterial::Diffuse: return W3D_Pack_House_Color(byte(r), byte(g), byte(b));
	case W3DParticleMaterial::Emissive: return -W3D_Pack_House_Color(byte(r), byte(g), byte(b));
	case W3DParticleMaterial::Opacity: return 0.25f + 0.5f * unit(opacity);
	case W3DParticleMaterial::Authored: break;
	}
	return 0.0f;
}

void W3D_Apply_Floor_State(W3DShaderKey &key)
{
	key.Blend = W3D_GODOT_BLEND_MIX;
	key.DepthWrite = false;
	key.DepthTestDisabled = false;
	key.AlphaTest = false;
	key.AlphaTestLessEqual = false;
	key.ClampU[0] = true;
	key.ClampV[0] = true;
	key.Fog = W3DHardwareFog::FOG_ENABLE;
}

std::string W3DShaderKey::Id() const
{
	char buf[256];
	std::snprintf(buf, sizeof(buf), "s%d%d%d_c%d_b%d_dw%d%d_at%d%d_u%d_t%d_g%d_dc%d_da%d_dcg%d_fx%d%d_tx%d%d_uv2%d_gen%d%d_vd%d%d_pj%d%d_cl%d%d%d%d_nl%d%d_tg%d", Skin, Dual, CullDisabled, Camera,
		Blend, DepthWrite, DepthTestDisabled, AlphaTest, AlphaTestLessEqual, Unshaded, Texturing, PriGradient, DetailColor, DetailAlpha, HasDCG, Fx,
		NormalMap, Tex[0], Tex[1], Uv2, TexGen[0], TexGen[1], ViewDependent[0], ViewDependent[1], Projection[0], Projection[1], ClampU[0], ClampV[0],
		ClampU[1], ClampV[1], NoLod[0], NoLod[1], Tangents);
	std::string id = buf;
	if (HouseColor) id += "_hc1"; // appended only when set: every existing id stays what it was
	if (HouseColorBaked) id += "_hcb"; // lane CAH-2
	if (SimpleFx) id += "_sfx1";
	if (ConvertedFx) id += "_cfx1"; // retail's DefaultW3D.fx replacement of a classic material (w3dfxconvert.h)
	if (SecGradient && HouseColor) id += "_sg" + std::to_string(SecGradient); // D3DRS_SPECULARENABLE: only the house colour combine reads it
	if (Fog) id += "_fog" + std::to_string(Fog); // lane RENDER-4
	if (OpaqueFade) id += "_fade";
	if (AlphaOverride) id += "_ao"; // lane BUILD-5 r3
	if (OcclusionPass) id += "_occl" + std::to_string(OcclusionPass); // lane OCCLUDE-1
	if (SelectionDecals) id += "_sel"; // lane SELWALL-1
	if (Vegetation) id += "_veg";
	if (ObjectShroud) id += "_shr";
	if (BuffPass) id += "_buff" + std::to_string(BuffPass);
	if (ParticleMaterial) id += "_prt";
	if (EnhancedPbr) id += "_epbr";
	return id;
}

void W3D_Apply_Buff_Pass(W3DShaderKey &key, int pass)
{
	key.BuffPass = pass;
	key.Blend = W3D_GODOT_BLEND_ADD;
	key.DepthWrite = false;
	key.DepthTestDisabled = pass != W3D_BUFF_PASS_PREDRAW;
	key.CullDisabled = true;
	key.AlphaTest = false;
	key.Fog = W3DHardwareFog::FOG_DISABLE;
	key.Uv2 = false;
	key.ConvertedFx = false; // the pass sets its own fixed-function stages
	key.HouseColor = false;
	key.HouseColorBaked = false;
}

namespace
{
// Enhanced-only native Godot 4.7 Forward+ PBR spatial shader generator for opaque W3D surfaces.
// Runs with ZERO ambient_light_disabled and ZERO custom light() so every unit, hero, fortress,
// bridge, rock, and tree receives native ProceduralSkyMaterial IBL cubemap reflections & hemisphere
// ambient, native SSAO/SSIL/SSR/VolumetricFog, 4096 PCSS DirectionalLight3D shadows, and 64 clustered
// OmniLight3D lights — while using only 6 user varyings (well inside Intel Arc DG2's 29-slot budget).
std::string generateEnhancedPbrW3DShader(const W3DShaderKey &k, W3DSamplerPolicy samplers)
{
	std::string c;
	auto line = [&](const std::string &s) { c += s; c += "\n"; };
	const std::string repeatMipFilter = samplers == W3DSamplerPolicy::Metal16 ? "filter_linear_mipmap" : "filter_linear_mipmap_anisotropic";

	line("shader_type spatial;");
	std::string modes = k.CullDisabled ? "cull_disabled" : "cull_back";
	if (!k.DepthWrite) modes += ", depth_draw_never";
	if (k.DepthTestDisabled) modes += ", depth_test_disabled";
	line("render_mode " + modes + ";");

	line("#include \"res://shaders/enhanced_pbr.gdshaderinc\"");
	line("#include \"res://shaders/enhanced_detail.gdshaderinc\"");
	line("#include \"res://shaders/selection_decals.gdshaderinc\"");
	line("#include \"res://shaders/radius_cursor.gdshaderinc\"");
	line("instance uniform bool w3d_receive_shadows : instance_index(1) = false;");
	line("uniform sampler2D w3d_palette : filter_nearest, repeat_disable;");
	line("uniform vec4 w3d_diffuse = vec4(1.0);");
	line("uniform vec3 w3d_ambient_mat = vec3(1.0);");
	line("uniform vec3 w3d_emissive = vec3(0.0);");
	line("uniform vec3 w3d_spec_color = vec3(0.0);");
	line("uniform float w3d_shininess = 1.0;");
	line("uniform float w3d_alpha_ref = 0.376;");
	line("uniform float w3d_bump = 1.0;");
	line("instance uniform vec3 w3d_tint : instance_index(0) = vec3(0.0);");
	line("global uniform float w3d_fogged_frac;");

	const bool objectShroud = k.ObjectShroud;
	if (objectShroud)
	{
		line("uniform sampler2D w3d_shroud_tex : filter_linear, repeat_disable, hint_default_white;");
		line("uniform vec4 w3d_shroud_rect = vec4(0.0);");
	}
	if (!k.Skin && k.Camera == 0)
	{
		for (int i = 1; i <= 10; ++i)
		{
			line("global uniform vec4 w3d_sway" + std::to_string(i) + ";");
		}
	}
	for (int s = 0; s < 2; ++s)
	{
		if (k.Tex[s])
		{
			const bool clamp = k.ClampU[s] && k.ClampV[s];
			std::string hint = k.NoLod[s] ? "filter_linear" : (clamp ? "filter_linear_mipmap_anisotropic" : repeatMipFilter);
			hint += clamp ? ", repeat_disable" : ", repeat_enable";
			line("uniform sampler2D w3d_tex" + std::to_string(s) + " : " + hint + ";");
		}
		line("uniform vec4 w3d_m" + std::to_string(s) + "r0 = vec4(1.0, 0.0, 0.0, 0.0);");
		line("uniform vec4 w3d_m" + std::to_string(s) + "r1 = vec4(0.0, 1.0, 0.0, 0.0);");
	}
	if (k.NormalMap)
	{
		line("uniform sampler2D w3d_normal : " + repeatMipFilter + ", repeat_enable;");
	}
	if (k.HouseColor)
	{
		line("uniform sampler2D w3d_hc_tex : " + repeatMipFilter + ", repeat_enable;");
	}
	if (k.Tex[0] && !k.Vegetation)
	{
		// Synthesized per-texture PBR + multi-scale Height/Normal/AO/Roughness/Metallic/Class maps (cached on disk).
		line("uniform sampler2D w3d_epbr_nrmh : " + repeatMipFilter + ", repeat_enable, hint_default_black;");
		line("uniform sampler2D w3d_epbr_orm : " + repeatMipFilter + ", repeat_enable, hint_default_black;");
		line("uniform float w3d_epbr_has_maps = 0.0;");
	}

	// Only 6 user varyings total (18/29 on Intel Arc DG2).
	line("varying vec4 v_uv;");
	line("varying vec4 v_pack_pos;"); // xyz: v_vpos, w: v_fade
	line("#define v_vpos v_pack_pos.xyz");
	line("#define v_fade v_pack_pos.w");
	line("varying vec3 v_vnrm;");
	line("varying vec3 v_wnrm;");
	line("varying vec3 v_tint;");
	line("varying flat vec4 v_instance;"); // x: flags, y: fogged_frac, z: house/particle packed, w: unused

	line("vec4 w3d_row(int base, int bone, int r) {");
	line("\tint idx = base + bone * 3 + r;");
	line("\treturn texelFetch(w3d_palette, ivec2(idx & " + std::to_string(W3D_PALETTE_WIDTH - 1) + ", idx >> " + std::to_string(W3D_PALETTE_WIDTH_LOG2) + "), 0);");
	line("}");
	line("vec3 w3d_point(int base, int bone, vec3 p) {");
	line("\tvec4 a = w3d_row(base, bone, 0); vec4 b = w3d_row(base, bone, 1); vec4 c = w3d_row(base, bone, 2);");
	line("\treturn vec3(dot(a.xyz, p) + a.w, dot(b.xyz, p) + b.w, dot(c.xyz, p) + c.w);");
	line("}");
	line("vec3 w3d_dir(int base, int bone, vec3 d) {");
	line("\tvec4 a = w3d_row(base, bone, 0); vec4 b = w3d_row(base, bone, 1); vec4 c = w3d_row(base, bone, 2);");
	line("\treturn vec3(dot(a.xyz, d), dot(b.xyz, d), dot(c.xyz, d));");
	line("}");
	line("vec3 w3d_to_godot(vec3 v) { return vec3(v.x, v.z, -v.y); }");
	line("vec3 w3d_to_linear(vec3 c) { return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(0.04045, c)); }");
	for (int s = 0; s < 2; ++s)
	{
		if (k.Tex[s] && (k.ClampU[s] != k.ClampV[s]))
		{
			line("vec2 w3d_fix" + std::to_string(s) + "(vec2 uv) {");
			line("\tvec2 h = 0.5 / vec2(textureSize(w3d_tex" + std::to_string(s) + ", 0));");
			line(std::string("\t") + (k.ClampU[s] ? "uv.x = clamp(uv.x, h.x, 1.0 - h.x);" : "uv.y = clamp(uv.y, h.y, 1.0 - h.y);"));
			line("\treturn uv;");
			line("}");
		}
	}

	// ---- vertex ----
	line("void vertex() {");
	line("\tfloat px = INSTANCE_CUSTOM.x;");
	line("\tint base = px < 0.0 ? int(-px + 0.5) - 1 : int(px + 0.5);");
	line("\tint wi = int(INSTANCE_CUSTOM.w + 0.5);");
	line("\tv_instance.x = (px < 0.0 ? 1.0 : 0.0) + ((wi & " + std::to_string(W3D_NO_SCENE_FOG_BIT) + ") != 0 ? 2.0 : 0.0);");
	line("\tv_instance.y = (wi & 16384) != 0 ? w3d_fogged_frac : 1.0;");
	line("\tv_instance.z = " + std::string((k.HouseColor || k.ParticleMaterial) ? "INSTANCE_CUSTOM.z;" : "0.0;"));
	line("\tv_instance.w = 0.0;");
	line("\tvec3 p; vec3 n;");
	if (k.Skin)
	{
		line("\tint b0 = int(CUSTOM0.x + 0.5);");
		line("\tfloat w0 = CUSTOM0.z;");
		line("\tp = w3d_point(base, b0, VERTEX) * w0;");
		line("\tn = w3d_dir(base, b0, NORMAL) * w0;");
		if (k.Tangents)
		{
			line("\tvec3 tg = w3d_dir(base, b0, TANGENT) * w0;");
			line("\tvec3 bn = w3d_dir(base, b0, BINORMAL) * w0;");
		}
		if (k.Dual)
		{
			line("\tif (CUSTOM0.w > 0.0) {");
			line("\t\tint b1 = int(CUSTOM0.y + 0.5);");
			line("\t\tp += w3d_point(base, b1, CUSTOM1.xyz) * CUSTOM0.w;");
			line("\t\tn += w3d_dir(base, b1, CUSTOM2.xyz) * CUSTOM0.w;");
			line("\t}");
		}
	}
	else
	{
		line("\tint b = wi & 1023;");
		if (k.Camera != 0)
		{
			line("\tvec3 pos = w3d_point(base, b, vec3(0.0));");
			line("\tvec3 camg = (inverse(MODEL_MATRIX) * (MAIN_CAM_INV_VIEW_MATRIX * vec4(0.0, 0.0, 0.0, 1.0))).xyz;");
			line("\tvec3 camw = vec3(camg.x, -camg.z, camg.y);");
			if (k.Camera == MESH_CAMERA_ORIENTED)
			{
				line("\tvec3 fx = normalize(camw - pos);");
			}
			else
			{
				line("\tvec3 zg = (inverse(MODEL_MATRIX) * (MAIN_CAM_INV_VIEW_MATRIX * vec4(0.0, 0.0, 1.0, 0.0))).xyz;");
				line("\tvec3 fx = normalize(vec3(zg.x, -zg.z, zg.y));");
			}
			line("\tvec3 zz = normalize(vec3(0.0, 0.0, 1.0) - fx * fx.z);");
			line("\tvec3 yy = cross(zz, fx);");
			line("\tp = pos + fx * VERTEX.x + yy * VERTEX.y + zz * VERTEX.z;");
			line("\tn = fx * NORMAL.x + yy * NORMAL.y + zz * NORMAL.z;");
		}
		else
		{
			line("\tp = w3d_point(base, b, VERTEX);");
			line("\tn = w3d_dir(base, b, NORMAL);");
			if (k.Tangents)
			{
				line("\tvec3 tg = w3d_dir(base, b, TANGENT);");
				line("\tvec3 bn = w3d_dir(base, b, BINORMAL);");
			}
		}
	}
	line("\tVERTEX = w3d_to_godot(p);");
	if (!k.Skin && k.Camera == 0)
	{
		line("\tint sway = (wi >> 10) & 15;");
		line("\tif (sway > 0) {");
		line("\t\tvec4 sw = sway == 1 ? w3d_sway1 : sway == 2 ? w3d_sway2 : sway == 3 ? w3d_sway3 : sway == 4 ? w3d_sway4 : sway == 5 ? w3d_sway5 : sway == 6 ? w3d_sway6 : sway == 7 ? w3d_sway7 : sway == 8 ? w3d_sway8 : sway == 9 ? w3d_sway9 : w3d_sway10;");
		line("\t\tfloat h = (MODEL_MATRIX * vec4(VERTEX, 1.0)).y - MODEL_MATRIX[3].y;");
		line("\t\tVERTEX += inverse(mat3(MODEL_MATRIX)) * (w3d_to_godot(sw.xyz) * h);");
		line("\t}");
	}
	line("\tNORMAL = normalize(w3d_to_godot(n));");
	if (k.Tangents)
	{
		line("\tTANGENT = normalize(w3d_to_godot(tg));");
		line("\tBINORMAL = normalize(w3d_to_godot(bn));");
	}
	line(k.Uv2 ? "\tv_uv = vec4(UV, UV2);" : "\tv_uv = vec4(UV, UV);");
	line("\tint tint_slot = int(INSTANCE_CUSTOM.y * 0.5);");
	line("\tv_fade = INSTANCE_CUSTOM.y - 2.0 * float(tint_slot);");
	line("\tvec3 tint = w3d_tint;");
	line("\tif (tint_slot > 0) { tint += texelFetch(w3d_palette, ivec2(tint_slot, 0), 0).rgb; }");
	line("\tv_tint = tint;");
	line("\tv_vpos = (MODELVIEW_MATRIX * vec4(VERTEX, 1.0)).xyz;");
	line("\tv_vnrm = normalize((MODELVIEW_NORMAL_MATRIX * NORMAL));");
	line("\tv_wnrm = normalize(MODEL_NORMAL_MATRIX * NORMAL);");
	line("}");

	// ---- fragment ----
	line("void fragment() {");
	for (int s = 0; s < 2; ++s)
	{
		if (!k.Tex[s]) continue;
		const std::string ss = std::to_string(s);
		std::string in;
		switch ((W3DTexGen)k.TexGen[s])
		{
		case W3D_TEXGEN_UV:
			in = std::string("vec4(") + (s == 0 ? "v_uv.xy" : "v_uv.zw") + ", 1.0, 0.0)";
			break;
		case W3D_TEXGEN_CAMERA_NORMAL:
			in = k.ViewDependent[s] ? "vec4(vec3(v_wnrm.x, -v_wnrm.z, v_wnrm.y), 1.0)" : "vec4(v_vnrm.x, v_vnrm.y, -v_vnrm.z, 1.0)";
			break;
		case W3D_TEXGEN_CAMERA_REFLECTION:
			if (k.ViewDependent[s])
			{
				line("\tvec3 wv" + ss + " = mat3(INV_VIEW_MATRIX) * normalize(v_vpos);");
				line("\tvec3 rw" + ss + " = reflect(wv" + ss + ", normalize(v_wnrm));");
				in = "vec4(rw" + ss + ".x, -rw" + ss + ".z, rw" + ss + ".y, 1.0)";
			}
			else
			{
				line("\tvec3 rv" + ss + " = reflect(normalize(v_vpos), normalize(v_vnrm));");
				in = "vec4(rv" + ss + ".x, rv" + ss + ".y, -rv" + ss + ".z, 1.0)";
			}
			break;
		case W3D_TEXGEN_CAMERA_POSITION_PROJECTED:
			line("\tvec4 clip" + ss + " = PROJECTION_MATRIX * vec4(v_vpos, 1.0);");
			in = "vec4(clip" + ss + ".xy / clip" + ss + ".w, 1.0, 0.0)";
			break;
		}
		line("\tvec4 in" + ss + " = " + in + ";");
		line("\tvec2 uvs" + ss + " = vec2(dot(w3d_m" + ss + "r0, in" + ss + "), dot(w3d_m" + ss + "r1, in" + ss + "));");
		if (k.ClampU[s] != k.ClampV[s]) line("\tuvs" + ss + " = w3d_fix" + ss + "(uvs" + ss + ");");
	}
	line("\tvec4 t0 = vec4(1.0);");
	line("\tvec4 t1 = vec4(1.0);");
	if (k.Tex[0] && !k.Vegetation)
	{
		// Compute exact UV-aligned screen-space derivatives and view distance unconditionally before branches.
		// Never shift UVs with POM on packed 2006 W3D building atlases (keeps stonework, arches & emblems razor-sharp).
		line("\tvec2 epbr_uv0 = uvs0;");
		line("\tvec2 epbr_uv0_dx = dFdx(uvs0);");
		line("\tvec2 epbr_uv0_dy = dFdy(uvs0);");
		line("\tfloat epbr_cam_d = length(v_vpos);");
		line("\tt0 = textureGrad(w3d_tex0, epbr_uv0, epbr_uv0_dx, epbr_uv0_dy);");
	}
	else if (k.Tex[0])
	{
		line("\tt0 = texture(w3d_tex0, uvs0);");
	}
	if (k.Tex[1]) line("\tt1 = texture(w3d_tex1, uvs1);");
	line(k.HasDCG ? "\tvec4 vc = COLOR;" : "\tvec4 vc = vec4(1.0);");
	line("\tvec4 pd = w3d_diffuse; vec3 pe = w3d_emissive;");
	if (k.ParticleMaterial)
	{
		line("\tfloat pz = v_instance.z;");
		line("\tif (abs(pz) > 0.875) {");
		line("\t\tfloat pv = abs(pz) - 1.0;");
		line("\t\tvec3 pc = vec3(floor(pv / 65536.0), floor(mod(pv, 65536.0) / 256.0), mod(pv, 256.0)) / 255.0;");
		line("\t\tif (pz > 0.0) { pd.rgb = pc; } else { pe = pc; }");
		line("\t} else if (pz > 0.0) { pd.a = (pz - 0.25) * 2.0; }");
	}

	const bool houseColor = k.HouseColor && k.Tex[0] && k.Texturing && !k.Fx && !k.SimpleFx;
	const std::string hcUv = (k.Tex[0] && !k.Vegetation) ? "epbr_uv0" : "uvs0";
	if (houseColor && k.HouseColorBaked)
	{
		line("\tvec4 hc = texture(w3d_hc_tex, " + hcUv + ");");
	}
	else if (houseColor)
	{
		line("\tvec4 hc = vec4(0.0);");
		line("\tbool hc_on = v_instance.z > 0.5;");
		line("\tif (hc_on) {");
		line("\t\tfloat hv = v_instance.z - 1.0;");
		line("\t\tvec3 team = vec3(floor(hv / 65536.0), floor(mod(hv, 65536.0) / 256.0), mod(hv, 256.0));");
		line("\t\tvec4 hr = texture(w3d_hc_tex, " + hcUv + ");");
		line("\t\thc = vec4(floor(hr.r * 255.0 * team / 256.0) / 255.0, hr.a);");
		line("\t}");
	}

	line("\tfloat a = " + std::string(k.Fx || k.SimpleFx ? "t0.a;" : (k.Vegetation ? "t0.a * vc.a;" : "t0.a * vc.a * pd.a;")));
	if (k.Tex[1] && k.Texturing && !houseColor && k.DetailAlpha != W3D_DETAILALPHA_DISABLE)
	{
		line("\t{ vec4 l = vec4(t0.rgb, a); vec4 o = t1; a = " + detailAlphaExpr(k.DetailAlpha) + "; }");
	}
	if (objectShroud)
	{
		line("\tvec4 w3d_shroud = vec4(1.0);");
		line("\tif (w3d_shroud_rect.z > 0.0 && !IN_SHADOW_PASS) {");
		line("\t\tvec3 shroud_world = (INV_VIEW_MATRIX * vec4(v_vpos, 1.0)).xyz;");
		line("\t\tw3d_shroud = textureLod(w3d_shroud_tex, (vec2(shroud_world.x, -shroud_world.z) - w3d_shroud_rect.xy) / w3d_shroud_rect.zw, 0.0);");
		line("\t\tif (w3d_shroud.a <= 0.0) { discard; }");
		if (k.Vegetation)
		{
			line("\t\ta *= w3d_shroud.a;");
			line("\t\tif (w3d_shroud.a < 1.0 && a < 95.5 / 255.0) { discard; }");
		}
		line("\t}");
	}
	if (k.AlphaTest)
	{
		line(std::string("\tif (") + (k.AlphaTestLessEqual ? "a > w3d_alpha_ref" : "a < w3d_alpha_ref") + ") { discard; }");
	}

	// Build true unlit gamma albedo (no 2006 Gouraud baking!).
	line("\tvec3 base = " + std::string(k.Texturing ? "t0.rgb;" : "vec3(1.0);"));
	if (!k.Vegetation && !k.SimpleFx && k.PriGradient != W3D_GRADIENT_DISABLE)
	{
		line("\tbase *= clamp(pd.rgb, vec3(0.0), vec3(1.0)) * vc.rgb;");
	}
	else if (k.Vegetation)
	{
		line("\tbase *= vc.rgb;");
	}
	if (k.Tex[1] && k.Texturing && !houseColor && k.DetailColor != W3D_DETAILCOLOR_DISABLE)
	{
		line("\t{ vec4 l = vec4(base, a); vec4 o = t1; base = clamp(" + detailColorExpr(k.DetailColor) + ", 0.0, 1.0); }");
	}
	if (houseColor)
	{
		line(k.HouseColorBaked ? "\t{" : "\tif (hc_on) {");
		line("\t\tbase = mix(base, hc.rgb, hc.a);");
		line("\t}");
	}

	line("\tvec3 wpos = (INV_VIEW_MATRIX * vec4(v_vpos, 1.0)).xyz;");
	line("\tvec3 wnrm = normalize(v_wnrm);");
	line(std::string("\tbase = gfx_apply_snow_dust(base, wpos, wnrm, gfx_snow_dust * ") + (k.Skin ? "0.22" : "0.82") + ");");
	line("\tvec3 base_lin = w3d_to_linear(clamp(base, 0.0, 1.0));");

	// Per-texel PBR properties + synthesized multi-scale normal/height/AO + hardware-mipmapped micro-detail grain!
	line("\tfloat pbr_r; float pbr_m; vec3 pbr_em;");
	line(std::string("\tgfx_classify_w3d_surface(base, base, w3d_spec_color, w3d_shininess, pe, ") +
		(k.NormalMap ? "true" : "false") + ", " + (k.Vegetation ? "true" : "false") + ", " + (k.Skin ? "true" : "false") + ", pbr_r, pbr_m, pbr_em);");
	line("\tfloat pbr_ao = mix(" + std::string(k.Vegetation ? "0.72" : "0.68") + ", 1.0, smoothstep(0.04, 0.38, gfx_luma(base)));");

	if (k.Tex[0] && !k.Vegetation)
	{
		if (k.Fx && k.NormalMap && k.Tangents)
		{
			line("\tvec3 nt = textureGrad(w3d_normal, epbr_uv0, epbr_uv0_dx, epbr_uv0_dy).rgb * 2.0 - 1.0;");
			line("\tnt.xy *= w3d_bump;");
			line("\tnt = normalize(nt);");
			line("\tvec3 base_vn = normalize(-BINORMAL * nt.x - TANGENT * nt.y + v_vnrm * nt.z);");
		}
		else
		{
			line("\tvec3 base_vn = normalize(v_vnrm);");
		}
		// Build a UV-aligned cotangent frame outside the branch so synthesized normals & micro-detail
		// always align strictly with diffuse +u/+v axes on both classic and FX meshes.
		line("\tmat3 epbr_uv_tbn = gfx_cotangent_frame(base_vn, v_vpos, epbr_uv0);");
		line("\tvec3 pbr_vn = base_vn;");
		line("\tif (w3d_epbr_has_maps > 0.5) {");
		line("\t\tvec4 synth_nh = textureGrad(w3d_epbr_nrmh, epbr_uv0, epbr_uv0_dx, epbr_uv0_dy);");
		line("\t\tvec4 synth_orm = textureGrad(w3d_epbr_orm, epbr_uv0, epbr_uv0_dx, epbr_uv0_dy);");
		line("\t\tvec2 snxy = synth_nh.rg * 2.0 - 1.0;");
		line("\t\tvec3 synth_nt = normalize(vec3(snxy * " + std::string((k.Fx && k.NormalMap && k.Tangents) ? "0.28" : "1.0") + ", sqrt(max(1.0 - dot(snxy, snxy), 0.08))));");
		// Sample fine high-frequency hardware-mipmapped micro-detail atlas matching this texel's material class.
		line("\t\tfloat det_layer = floor(synth_orm.b * 3.0 + 0.5);");
		line("\t\tfloat det_tile = " + std::string(k.Skin ? "12.0" : "16.0") + ";");
		line("\t\tfloat det_w = smoothstep(380.0, 75.0, epbr_cam_d) * gfx_enhanced_detail;");
		line("\t\tvec3 det_nt; float det_h; float det_rd;");
		line("\t\tgfx_sample_detail_grain(epbr_uv0 * det_tile, epbr_uv0_dx * det_tile, epbr_uv0_dy * det_tile, det_layer, det_nt, det_h, det_rd);");
		line("\t\tvec3 det_scaled = normalize(vec3(det_nt.xy * (" + std::string(k.Skin ? "0.16" : "0.26") + " * det_w), max(det_nt.z, 0.35)));");
		line("\t\tvec3 final_nt = gfx_blend_rnm(synth_nt, det_scaled);");
		line("\t\tpbr_vn = normalize(epbr_uv_tbn * final_nt);");
		// Blend synthesized per-texel roughness & metallic cleanly with subtle close-up micro-grain!
		line("\t\tpbr_r = clamp(mix(pbr_r, synth_orm.r, 0.78) + det_rd * (0.07 * det_w), 0.14, 0.96);");
		line("\t\tpbr_m = clamp(mix(pbr_m, synth_orm.g, 0.75), 0.0, 0.92);");
		line("\t\tpbr_ao = clamp(min(pbr_ao, mix(0.72, 1.0, synth_nh.a)) * mix(1.0, mix(0.95, 1.03, det_h), det_w), 0.52, 1.0);");
		line("\t\tbase_lin = max(base_lin * mix(1.0, mix(0.96, 1.04, det_h), det_w * 0.65), vec3(0.0));");
		line("\t} else {");
		if (k.Fx && k.NormalMap && k.Tangents)
		{
			line("\t\tpbr_vn = gfx_cotangent_bump(v_vpos, base_vn, gfx_luma(base), 0.14 * gfx_enhanced_detail);");
		}
		else
		{
			line(std::string("\t\tpbr_vn = gfx_cotangent_bump(v_vpos, base_vn, gfx_luma(base), ") +
				(k.Skin ? "0.38" : "0.36") + " * gfx_enhanced_detail);");
		}
		line("\t}");
	}
	else if (k.Vegetation)
	{
		line("\tvec3 up_vn = normalize((VIEW_MATRIX * vec4(0.0, 1.0, 0.0, 0.0)).xyz);");
		line("\tvec3 soft_vn = normalize(mix(v_vnrm, up_vn, 0.28));");
		line("\tvec3 pbr_vn = gfx_cotangent_bump(v_vpos, soft_vn, gfx_luma(base), 0.16 * gfx_enhanced_detail);");
	}
	else
	{
		line("\tvec3 pbr_vn = gfx_cotangent_bump(v_vpos, v_vnrm, gfx_luma(base), 0.42 * gfx_enhanced_detail);");
	}

	line("\tNORMAL = pbr_vn;");
	line("\tROUGHNESS = pbr_r;");
	line("\tMETALLIC = pbr_m;");
	line("\tSPECULAR = " + std::string(k.Vegetation ? "0.24;" : (k.Skin ? "0.52;" : "0.38;")));
	line("\tAO = pbr_ao;");
	line("\tAO_LIGHT_AFFECT = 0.35;");

	const bool selfUnlit = k.SimpleFx || k.PriGradient == W3D_GRADIENT_DISABLE;
	if (selfUnlit)
	{
		line("\tvec3 self_col = w3d_to_linear(clamp(base * " + std::string(k.SimpleFx ? "clamp(pe, 0.0, 1.0)" : "vec3(1.0)") + ", 0.0, 1.0));");
		line("\tALBEDO = self_col * 0.18;");
		line("\tEMISSION = self_col * (1.25 + 1.45 * gfx_night_factor) + pbr_em;");
	}
	else
	{
		line("\tALBEDO = base_lin;");
		line("\tEMISSION = pbr_em;");
	}
	if (k.Vegetation)
	{
		// Real native Godot 4.7 backlit subsurface scattering through tree & shrub canopies.
		line("\tBACKLIGHT = base_lin * vec3(0.55, 0.68, 0.28) * (1.0 - 0.72 * gfx_night_factor);");
	}
	// Apply drawable tint (hit flash, heal shimmer, frost/poison tint).
	line("\tEMISSION += max(v_tint, vec3(0.0)) * base_lin * 1.4;");
	line("\tALBEDO *= clamp(vec3(1.0) + min(v_tint, vec3(0.0)), vec3(0.25), vec3(1.0));");

	// Fog-of-war dim & object shroud.
	line(objectShroud ? "\tfloat vis_mul = v_instance.y * w3d_shroud.r;" : "\tfloat vis_mul = v_instance.y;");
	line("\tALBEDO *= vis_mul;");
	line("\tEMISSION *= vis_mul;");
	if (k.Vegetation)
	{
		line("\tBACKLIGHT *= vis_mul;");
	}

	// Selection decals & targeting radius cursor on walkable wall tops & bridges (always crisp above shadows).
	line("\tbool sel_up = wnrm.y >= SEL_WALL_MIN_UP;");
	line("\tvec3 sel_at = vec3(wpos.x, -wpos.z, wpos.y);");
	if (k.Vegetation) line("\tvec4 sela = vec4(0.0);");
	else line(std::string("\tvec4 sela = sel_up ? sel_alpha_projected_at(sel_at, ") + (k.SelectionDecals ? "true" : "false") + ", true, clamp(base, 0.0, 1.0)) : vec4(0.0);");
	if (k.SelectionDecals) line("\tvec4 sel = sel_up ? sel_merge_at(sel_at, true) : vec4(0.0);");
	else line("\tvec4 sel = vec4(0.0);");
	line("\tif (sela.a > 0.0 || any(greaterThan(sela.rgb, vec3(0.0)))) { ALBEDO *= (1.0 - sela.a); EMISSION += w3d_to_linear(clamp(sela.rgb, 0.0, 1.0)); }");
	line("\tif (sel.a > 0.0) { ALBEDO *= (1.0 - sel.a); EMISSION = mix(EMISSION, w3d_to_linear(clamp(sel.rgb, 0.0, 1.0)), sel.a); }");
	line("\tvec4 cursor = sel_up ? radius_cursor_sample(sel_at.xy) : vec4(0.0);");
	line("\tif (cursor.a > 0.0) {");
	line("\t\tif (radius_cursor_params.y > 0.5) { ALBEDO *= (1.0 - cursor.a); EMISSION = mix(EMISSION, w3d_to_linear(cursor.rgb), cursor.a); }");
	line("\t\telse { EMISSION += w3d_to_linear(cursor.rgb) * cursor.a; }");
	line("\t}");
	line("}");
	return c;
}
} // namespace

std::string Generate_W3D_Shader_Code(const W3DShaderKey &k, W3DSamplerPolicy samplers)
{
	const bool alphaOverridePre = (k.AlphaOverride || k.OpaqueFade) && k.Blend == W3D_GODOT_BLEND_OPAQUE;
	if (k.EnhancedPbr && !k.OcclusionPass && k.Blend == W3D_GODOT_BLEND_OPAQUE && !alphaOverridePre)
	{
		return generateEnhancedPbrW3DShader(k, samplers);
	}
	std::string c;
	auto line = [&](const std::string &s) { c += s; c += "\n"; };
	// Godot 4.7.2 Forward+: shared anisotropic-repeat uses Metal slot 17, even with one texture.
	// Clamp's anisotropic sampler is slot 11 and remains usable; linear-mipmap-repeat is slot 15.
	const std::string repeatMipFilter = samplers == W3DSamplerPolicy::Metal16 ? "filter_linear_mipmap" : "filter_linear_mipmap_anisotropic";

	line("shader_type spatial;");
	// ---- render modes ----
	std::string modes;
	auto mode = [&](const char *m) { modes += modes.empty() ? "" : ", "; modes += m; };
	// lane BUILD-5 r3: an opaque surface of a translucent drawable (AlphaOverride): ZH's theAlphaShader, SRC_ALPHA / ONE_MINUS_SRC_ALPHA with depth writes kept
	const bool alphaOverride = (k.AlphaOverride || k.OpaqueFade) && k.Blend == W3D_GODOT_BLEND_OPAQUE;
	switch ((W3DGodotBlend)k.Blend)
	{
	case W3D_GODOT_BLEND_OPAQUE:
		if (alphaOverride)
		{
			mode("blend_mix");
			mode(k.DepthWrite ? "depth_draw_always" : "depth_draw_never");
		}
		break;
	case W3D_GODOT_BLEND_MIX: case W3D_GODOT_BLEND_NONE: mode("blend_mix"); break;
	case W3D_GODOT_BLEND_ADD: case W3D_GODOT_BLEND_ADD_ALPHA: case W3D_GODOT_BLEND_APPROX_ADD: mode("blend_add"); break;
	case W3D_GODOT_BLEND_MUL: mode("blend_mul"); break;
	case W3D_GODOT_BLEND_PREMUL: mode("blend_premul_alpha"); break;
	}
	if (k.Blend != W3D_GODOT_BLEND_OPAQUE)
	{
		mode(k.DepthWrite ? "depth_draw_always" : "depth_draw_never");
	}
	else if (!alphaOverride && !k.DepthWrite)
	{
		mode("depth_draw_never");
	}
	if (k.DepthTestDisabled) mode("depth_test_disabled");
	mode(k.CullDisabled ? "cull_disabled" : "cull_back");
	// RENDER-1: the lighting of the retail effects (defaultw3d.fxo for classic materials,
	// normalmapped.fxo for FX materials) is computed here from the map's light environment (W3DObjectLighting, globals below), in
	// the gamma space D3D9 works in. Opaque world surfaces use light() only for shadow-map coverage (S-3304),
	// without applying Godot's lighting a second time. Other surfaces keep the unshaded path.
	// Port of PR #136 onto OCCLUDE-1: the occlusion passes stay unshaded (they draw only a mark or a flat colour and return early).
	const bool shadowReceiver = !k.OcclusionPass && k.Blend == W3D_GODOT_BLEND_OPAQUE && !alphaOverride;
	// lane SELWALL-1: only an opaque surface of its own (an occlusion pass or a translucent drawable's surface draws no decal)
	const bool selectionDecals = k.SelectionDecals && shadowReceiver;
	const bool additiveEnhanced = !k.OcclusionPass &&
		(k.Blend == W3D_GODOT_BLEND_ADD || k.Blend == W3D_GODOT_BLEND_ADD_ALPHA || k.Blend == W3D_GODOT_BLEND_APPROX_ADD);
	if (k.OcclusionPass)
	{
		// lane OCCLUDE-1: drawn in the transparent pass after the opaque scene; writes no depth
		modes = k.OcclusionPass == W3D_OCCLUSION_PASS_COLOR ? "blend_mix, depth_draw_never, depth_test_inverted" : "blend_mix, depth_draw_never";
		mode(k.CullDisabled ? "cull_disabled" : "cull_back");
		mode("unshaded");
		mode("shadows_disabled");
	}
	else if (shadowReceiver)
	{
		mode("ambient_light_disabled");
	}
	else
	{
		mode("unshaded");
		mode("shadows_disabled");
	}
	line("render_mode " + modes + ";");
	if (k.OcclusionPass == W3D_OCCLUSION_PASS_MARK)
	{
		// retail: the occluders write bit 0x80 where they pass the depth test (RW 0x47061D .. 0x4706F0)
		line("stencil_mode write, compare_always, " + std::to_string(W3D_OCCLUSION_STENCIL_MARK) + ";");
	}
	else if (k.OcclusionPass == W3D_OCCLUSION_PASS_COLOR)
	{
		// passes where DONE < stencil (the mark) and replaces it with DONE: one colour per pixel, as retail's one quad per colour (RW 0x46E411: stencil EQUAL)
		line("stencil_mode read, write, compare_less, " + std::to_string(W3D_OCCLUSION_STENCIL_DONE) + ";");
	}
	if (shadowReceiver) line("#include \"res://shaders/object_shadow.gdshaderinc\"");
	if (shadowReceiver || additiveEnhanced) line("#include \"res://shaders/enhanced_pbr.gdshaderinc\"");
	if (shadowReceiver) line("instance uniform bool w3d_receive_shadows : instance_index(1) = false;");
	if (shadowReceiver) line("#include \"res://shaders/selection_decals.gdshaderinc\""); // lane SELWALL-1
	if (shadowReceiver) line("#include \"res://shaders/radius_cursor.gdshaderinc\"");
	if (shadowReceiver) line("varying vec3 v_shadow_over;"); // lane HERORING-1: the alpha decals over the shadowed surface (light())

	// ---- uniforms ----
	line("uniform sampler2D w3d_palette : filter_nearest, repeat_disable;");
	// material colours: classic = the vertex material (defaultw3d.fxo ColorDiffuse + Opacity, ColorAmbient, ColorEmissive,
	// ColorSpecular, Shininess); FX = normalmapped.fxo DiffuseColor, AmbientColor, SpecularColor, SpecularExponent, BumpScale
	line("uniform vec4 w3d_diffuse = vec4(1.0);");
	line("uniform vec3 w3d_ambient_mat = vec3(1.0);");
	line("uniform vec3 w3d_emissive = vec3(0.0);");
	line("uniform vec3 w3d_spec_color = vec3(0.0);");
	line("uniform float w3d_shininess = 1.0;");
	line("uniform float w3d_alpha_ref = 0.376;");
	line("uniform float w3d_bump = 1.0;");
	// the light environment (W3DObjectLighting: Sas.AmbientLight[0].Color, Sas.DirectionalLight[0..2] Color / Direction, already
	// doubled when the map asks for it); columns of the matrices = lights 0..2, directions toward the light in Godot world space
	// lane BUILD-5 r2: Drawable::colorTint (RW 0x6757BB; DONOR ZH W3DScene.cpp:662-698, RTS3DScene::Customized_Render): the drawable's tint colour is added to every
	// global light's diffuse and to the equivalent ambient while it is lit. Per node (a W3DInstancer per tinted drawable: the placement ghost), 0 elsewhere
	line("instance uniform vec3 w3d_tint : instance_index(0) = vec3(0.0);");
	line("global uniform vec3 w3d_amb_obj;");
	line("global uniform mat3 w3d_lcol_obj;");
	line("global uniform mat3 w3d_ldir_obj;");
	line("global uniform vec3 w3d_amb_inf;");
	line("global uniform mat3 w3d_lcol_inf;");
	line("global uniform mat3 w3d_ldir_inf;");
	line("global uniform float w3d_fogged_frac;"); // lane VISUAL-2: RW 0x46DFD0 FogAlpha / ClearAlpha
	// lane FEAT-BLDFX-1: the dynamic light pool's contribution to the object lighting (TARGET RW 0x5DFAA3; DONOR BFME2 0x4423C / 0x6DE3D; the retail dynamic lights light
	// objects, not terrain). xyz = the light's position in VIEW space (the device passes it there), w = its current far attenuation end (0 = off);
	// the second vec4 is its current colour (the On_Frame_Update scale already applied). Four lights: the retail pool grows, but no retail FXList
	// keeps more than a few pulses alive at once (the rest are reported, stop S-687).
	line("global uniform vec4 w3d_pulse0;");
	line("global uniform vec4 w3d_pulse0_col;");
	line("global uniform vec4 w3d_pulse1;");
	line("global uniform vec4 w3d_pulse1_col;");
	line("global uniform vec4 w3d_pulse2;");
	line("global uniform vec4 w3d_pulse2_col;");
	line("global uniform vec4 w3d_pulse3;");
	line("global uniform vec4 w3d_pulse3_col;");
	if (k.OcclusionPass == W3D_OCCLUSION_PASS_COLOR)
	{
		// lane OCCLUDE-1: the players' occluded colours by slot (0xAARRGGBB as RGBA8 texels, RTS3DSceneOcclusion::occludedColor) and the switch
		// (GameData UseBehindBuildingMarker and TheGameLogic + 0x99)
		line("global uniform sampler2D w3d_occl_colors;");
		line("global uniform float w3d_occl_on;");
	}
	// a multiplying surface darkens what is behind it, which carries the shroud already; a depth-only surface has no colour
	const bool objectShroud = k.ObjectShroud && k.Blend != W3D_GODOT_BLEND_MUL && k.Blend != W3D_GODOT_BLEND_NONE;
	if (objectShroud)
	{
		// W3DShroud's texels (r: the level's nibble, a: the texel's alpha; ShroudTexel.h) over the SAGE rectangle xy .. xy + zw; z 0 = no shroud drawn
		// uniforms of the material, not globals: each world has its own shroud
		line("uniform sampler2D w3d_shroud_tex : filter_linear, repeat_disable, hint_default_white;");
		line("uniform vec4 w3d_shroud_rect = vec4(0.0);");
	}
	if (!k.Skin && k.Camera == 0)
	{
		// lane VISUAL-2: the vegetation SwayOffsets (RW 0x4E61EE; W3DVegetationSway.h), entries 1 .. 10 (0 is no sway)
		for (int i = 1; i <= 10; ++i)
		{
			line("global uniform vec4 w3d_sway" + std::to_string(i) + ";");
		}
	}
	for (int s = 0; s < 2; ++s)
	{
		if (k.Tex[s])
		{
			// no source_color: the retail arithmetic runs on the stored (gamma space) texel values
			const bool clamp = k.ClampU[s] && k.ClampV[s];
			std::string hint = k.NoLod[s] ? "filter_linear" : (clamp ? "filter_linear_mipmap_anisotropic" : repeatMipFilter);
			hint += clamp ? ", repeat_disable" : ", repeat_enable";
			line("uniform sampler2D w3d_tex" + std::to_string(s) + " : " + hint + ";");
		}
		line("uniform vec4 w3d_m" + std::to_string(s) + "r0 = vec4(1.0, 0.0, 0.0, 0.0);");
		line("uniform vec4 w3d_m" + std::to_string(s) + "r1 = vec4(0.0, 1.0, 0.0, 0.0);");
	}
	if (k.NormalMap)
	{
		line("uniform sampler2D w3d_normal : " + repeatMipFilter + ", repeat_enable;");
	}
	if (k.HouseColor)
	{
		line("uniform sampler2D w3d_hc_tex : " + repeatMipFilter + ", repeat_enable; // housecolor.ini texture: the team colour mask is its alpha");
	}
	// Varyings each take a location; Intel Arc (Mesa ANV) offers Forward+ 29 for normal-mapped buildings, Metal 31. The two UV sets
	// share one vec4 (the same interpolation), and the world position stays a vertex() local: only the vertex lighting reads it.
	// The smooth varyings are packed into vec4s (every varying takes one location whatever its width, as on the terrain): v_fade
	// rides in w of the view position, and the six tangent-space Fx light vectors share five vec4s. The macros keep every read and
	// write of the maths identical; the interpolation is smooth throughout, so the interpolated values are the same.
	line("varying vec4 v_uv;"); // xy UV, zw UV2
	line("varying vec4 v_pack_pos; // xyz: the view-space position (v_vpos), w: the instance fade (v_fade)");
	line("#define v_vpos v_pack_pos.xyz");
	line("#define v_fade v_pack_pos.w");
	line("varying vec3 v_vnrm;");
	line("varying vec3 v_wnrm;");
	line("varying vec3 v_wview;");
	// One flat varying carries per-instance lighting and team colour (separate scalars exceed the location budget).
	line("varying flat vec4 v_instance;"); // x infantry light, y fog fraction, z packed house colour, w packed tint (normal-mapped materials)
	if (k.Fx)
	{
		// normalmapped.fxo vs_2_0 (blob 22) oT1..oT3 / oT4..oT6: per light the tangent-space light vector and the normalized
		// tangent-space half vector, interpolated and used by the pixel shader WITHOUT renormalization. The six vec3s would take
		// six locations; packed into five: xyz v_lt0, w v_lt1.x | xy v_lt1.yz, zw v_ht0.xy | x v_ht0.z, yzw v_lt2 |
		// xyz v_ht1 | xyz v_ht2. The two names a swizzle cannot spell write their components directly in vertex().
		line("varying vec4 v_light0; // xyz: v_lt0, w: v_lt1.x");
		line("varying vec4 v_light1; // xy: v_lt1.yz, zw: v_ht0.xy");
		line("varying vec4 v_light2; // x: v_ht0.z, yzw: v_lt2");
		line("varying vec4 v_light3; // xyz: v_ht1");
		line("varying vec4 v_light4; // xyz: v_ht2");
		line("#define v_lt0 v_light0.xyz");
		line("#define v_lt1 vec3(v_light0.w, v_light1.xy)");
		line("#define v_lt2 v_light2.yzw");
		line("#define v_ht0 vec3(v_light1.zw, v_light2.x)");
		line("#define v_ht1 v_light3.xyz");
		line("#define v_ht2 v_light4.xyz");
	}
	else
	{
		line("varying vec4 v_lit0;"); // defaultw3d.fxo oD0 (saturated by the colour interpolator)
		line("varying vec3 v_lit1;"); // defaultw3d.fxo oD1
	}

	// ---- helpers ----
	line("vec4 w3d_row(int base, int bone, int r) {");
	line("\tint idx = base + bone * 3 + r;");
	line("\treturn texelFetch(w3d_palette, ivec2(idx & " + std::to_string(W3D_PALETTE_WIDTH - 1) + ", idx >> " + std::to_string(W3D_PALETTE_WIDTH_LOG2) + "), 0);");
	line("}");
	line("vec3 w3d_point(int base, int bone, vec3 p) {");
	line("\tvec4 a = w3d_row(base, bone, 0); vec4 b = w3d_row(base, bone, 1); vec4 c = w3d_row(base, bone, 2);");
	line("\treturn vec3(dot(a.xyz, p) + a.w, dot(b.xyz, p) + b.w, dot(c.xyz, p) + c.w);");
	line("}");
	line("vec3 w3d_dir(int base, int bone, vec3 d) {");
	line("\tvec4 a = w3d_row(base, bone, 0); vec4 b = w3d_row(base, bone, 1); vec4 c = w3d_row(base, bone, 2);");
	line("\treturn vec3(dot(a.xyz, d), dot(b.xyz, d), dot(c.xyz, d));");
	line("}");
	line("vec3 w3d_to_godot(vec3 v) { return vec3(v.x, v.z, -v.y); }");
	line("vec3 w3d_to_linear(vec3 c) { return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(0.04045, c)); }");
	// lane FEAT-BLDFX-1: one dynamic light, in view space: the retail W3DDynamicLight with FarAttenStart 1 and FarAttenEnd w (DONOR BFME2 0x4423C /
	// 0x6DE3D). Linear far attenuation (INFERENCE, S-687) and a Lambert term against the surface normal; the caller adds it to its light sum.
	line("vec3 w3d_dynamic_light(vec4 pulse, vec4 col, vec3 vpos, vec3 vnrm) {");
	line("\tif (pulse.w <= 0.0) return vec3(0.0);");
	line("\tvec3 d = pulse.xyz - vpos;");
	line("\tfloat dl = length(d);");
	line("\tfloat att = max(1.0 - dl / pulse.w, 0.0);");
	line("\tif (att <= 0.0) return vec3(0.0);");
	line("\treturn col.rgb * (att * max(dot(vnrm, d / max(dl, 1e-4)), 0.0));");
	line("}");
	if (k.Fog != W3DHardwareFog::FOG_DISABLE)
	{
		// lane RENDER-4 (S-1651): the map's hardware fog (globals w3d_fog / w3d_fog_color, W3DHardwareFog.h)
		c += W3DHardwareFog::GlslFor((W3DHardwareFog::FogMode)k.Fog);
	}
	// clamp one axis of a repeat-enabled sampler (CLAMP_U xor CLAMP_V)
	for (int s = 0; s < 2; ++s)
	{
		if (k.Tex[s] && (k.ClampU[s] != k.ClampV[s]))
		{
			line("vec2 w3d_fix" + std::to_string(s) + "(vec2 uv) {");
			line("\tvec2 h = 0.5 / vec2(textureSize(w3d_tex" + std::to_string(s) + ", 0));");
			line(std::string("\t") + (k.ClampU[s] ? "uv.x = clamp(uv.x, h.x, 1.0 - h.x);" : "uv.y = clamp(uv.y, h.y, 1.0 - h.y);"));
			line("\treturn uv;");
			line("}");
		}
	}

	// ---- vertex ----
	line("void vertex() {");
	line("\tfloat px = INSTANCE_CUSTOM.x;");
	line("\tint base = px < 0.0 ? int(-px + 0.5) - 1 : int(px + 0.5);");
	// lane VISUAL-2: INSTANCE_CUSTOM.w = rigid bone + 1024 * sway type + 16384 * fogged (W3DInstancer)
	line("\tint wi = int(INSTANCE_CUSTOM.w + 0.5);");
	// lane INGAMEBG-1: v_instance.x = infantry light (1) + 2 * an instance of its own scene without fog (W3D_NO_SCENE_FOG_BIT, the Apt View3D)
	line("\tv_instance.x = (px < 0.0 ? 1.0 : 0.0) + ((wi & " + std::to_string(W3D_NO_SCENE_FOG_BIT) + ") != 0 ? 2.0 : 0.0);");
	line("\tv_instance.y = (wi & 16384) != 0 ? w3d_fogged_frac : 1.0;");
	line("\tvec3 p; vec3 n;");
	if (k.Skin)
	{
		line("\tint b0 = int(CUSTOM0.x + 0.5);");
		line("\tfloat w0 = CUSTOM0.z;");
		line("\tp = w3d_point(base, b0, VERTEX) * w0;");
		line("\tn = w3d_dir(base, b0, NORMAL) * w0;");
		if (k.Tangents)
		{
			line("\tvec3 tg = w3d_dir(base, b0, TANGENT) * w0;");
			line("\tvec3 bn = w3d_dir(base, b0, BINORMAL) * w0;");
		}
		if (k.Dual)
		{
			line("\tif (CUSTOM0.w > 0.0) {");
			line("\t\tint b1 = int(CUSTOM0.y + 0.5);");
			line("\t\tp += w3d_point(base, b1, CUSTOM1.xyz) * CUSTOM0.w;");
			line("\t\tn += w3d_dir(base, b1, CUSTOM2.xyz) * CUSTOM0.w;");
			line("\t}");
		}
	}
	else
	{
		line("\tint b = wi & 1023;"); // lane VISUAL-2: the rigid bone below the sway type and the fogged bit
		if (k.Camera != 0)
		{
			// ZH dx8renderer.cpp:1818-1847: only the mesh position is kept; the orientation faces the camera.
			// ORIENTED: Obj_Look_At(pos, cameraPos); ALIGNED: Obj_Look_At(pos, pos + cameraZ). Roll 0, W3D Z up.
			line("\tvec3 pos = w3d_point(base, b, vec3(0.0));");
			line("\tvec3 camg = (inverse(MODEL_MATRIX) * (MAIN_CAM_INV_VIEW_MATRIX * vec4(0.0, 0.0, 0.0, 1.0))).xyz;");
			line("\tvec3 camw = vec3(camg.x, -camg.z, camg.y);");
			if (k.Camera == MESH_CAMERA_ORIENTED)
			{
				line("\tvec3 fx = normalize(camw - pos);");
			}
			else
			{
				line("\tvec3 zg = (inverse(MODEL_MATRIX) * (MAIN_CAM_INV_VIEW_MATRIX * vec4(0.0, 0.0, 1.0, 0.0))).xyz;");
				line("\tvec3 fx = normalize(vec3(zg.x, -zg.z, zg.y));");
			}
			line("\tvec3 zz = normalize(vec3(0.0, 0.0, 1.0) - fx * fx.z);");
			line("\tvec3 yy = cross(zz, fx);");
			line("\tp = pos + fx * VERTEX.x + yy * VERTEX.y + zz * VERTEX.z;");
			line("\tn = fx * NORMAL.x + yy * NORMAL.y + zz * NORMAL.z;");
		}
		else
		{
			// a buff's fill adds the translation of the mesh's transform only (RW 0x4D1D40 .. 0x4D1D68, 0x4D1F4C): the pivot's rotation is not applied
			line(k.BuffPass ? "\tp = w3d_point(base, b, vec3(0.0)) + VERTEX;" : "\tp = w3d_point(base, b, VERTEX);");
			line("\tn = w3d_dir(base, b, NORMAL);");
			if (k.Tangents)
			{
				line("\tvec3 tg = w3d_dir(base, b, TANGENT);");
				line("\tvec3 bn = w3d_dir(base, b, BINORMAL);");
			}
		}
	}
	line("\tVERTEX = w3d_to_godot(p);");
	if (!k.Skin && k.Camera == 0)
	{
		// lane VISUAL-2: vegetation.fxo's vertex shader (blob 5): position += (position.z - the tree's base z) * SwayOffsets[type], in world space (W3D Z up
		// = Godot Y); the base is the instance's origin (W3DTreeBuffer's tree location, RW 0x4EC93A). The normal is not changed (retail's is not)
		line("\tint sway = (wi >> 10) & 15;");
		line("\tif (sway > 0) {");
		line("\t\tvec4 sw = sway == 1 ? w3d_sway1 : sway == 2 ? w3d_sway2 : sway == 3 ? w3d_sway3 : sway == 4 ? w3d_sway4 : sway == 5 ? w3d_sway5 : sway == 6 ? w3d_sway6 : sway == 7 ? w3d_sway7 : sway == 8 ? w3d_sway8 : sway == 9 ? w3d_sway9 : w3d_sway10;");
		line("\t\tfloat h = (MODEL_MATRIX * vec4(VERTEX, 1.0)).y - MODEL_MATRIX[3].y;");
		line("\t\tVERTEX += inverse(mat3(MODEL_MATRIX)) * (w3d_to_godot(sw.xyz) * h);");
		line("\t}");
	}
	line("\tNORMAL = normalize(w3d_to_godot(n));");
	if (k.Tangents)
	{
		line("\tTANGENT = normalize(w3d_to_godot(tg));");
		line("\tBINORMAL = normalize(w3d_to_godot(bn));");
	}
	line(k.Uv2 ? "\tv_uv = vec4(UV, UV2);" : "\tv_uv = vec4(UV, UV);");
	// lane TINT-1: y = the fade + 2 * the tint's texel in the palette's first row (exact: at most 2047)
	line("\tint tint_slot = int(INSTANCE_CUSTOM.y * 0.5);");
	line("\tv_fade = INSTANCE_CUSTOM.y - 2.0 * float(tint_slot);");
	line("\tvec3 tint = w3d_tint;");
	line("\tif (tint_slot > 0) { tint += texelFetch(w3d_palette, ivec2(tint_slot, 0), 0).rgb; }");
	line("\tv_instance.w = 0.0;");
	if (k.Fx)
	{
		// lit per pixel: the tint rides in the free component as three 8 bit channels over -1 .. 1 (127 = 0), an exact integer in a float
		line("\tvec3 tq = floor(clamp(tint, -1.0, 1.0) * 127.0 + 127.5);");
		line("\tv_instance.w = tq.r * 65536.0 + tq.g * 256.0 + tq.b;");
	}
	if (k.HouseColor)
	{
		line("\tv_instance.z = INSTANCE_CUSTOM.z;");
	}
	line("\tv_vpos = (MODELVIEW_MATRIX * vec4(VERTEX, 1.0)).xyz;");
	line("\tv_vnrm = normalize((MODELVIEW_NORMAL_MATRIX * NORMAL));");
	line("\tv_wnrm = normalize(MODEL_NORMAL_MATRIX * NORMAL);");
	line("\tv_wview = mat3(INV_VIEW_MATRIX) * normalize(v_vpos);");
	line("\tvec3 wpos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;");
	if (k.Fx)
	{
		// blob 22: world normal / binormal / tangent (World * vector, normalized), frame x = -binormal, y = -tangent, z = normal;
		// L_t = (L.-B, L.-T, L.N); H_t = normalize(((V + L).-B, (V + L).-T, (V + L).N)) with V = normalize(eye - position)
		line("\t{");
		line("\t\tvec3 wn = normalize(mat3(MODEL_MATRIX) * NORMAL);");
		if (k.Tangents)
		{
			line("\t\tvec3 fx = -normalize(mat3(MODEL_MATRIX) * w3d_to_godot(bn));");
			line("\t\tvec3 fy = -normalize(mat3(MODEL_MATRIX) * w3d_to_godot(tg));");
		}
		else
		{
			// a mesh without tangents (no normal map is applied, the texel normal is (0, 0, 1)): any orthonormal frame around the normal
			line("\t\tvec3 ax = abs(wn.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);");
			line("\t\tvec3 fx = normalize(cross(ax, wn));");
			line("\t\tvec3 fy = cross(wn, fx);");
		}
		line("\t\tvec3 vv = normalize(CAMERA_POSITION_WORLD - wpos);");
		line("\t\tmat3 ld = mod(v_instance.x, 2.0) > 0.5 ? w3d_ldir_inf : w3d_ldir_obj;");
		for (int i = 0; i < 3; ++i)
		{
			const std::string si = std::to_string(i);
			if (i == 1)
			{
				// v_lt1 is not contiguous in its two packs: write the components (same values as the vec3 assignment)
				line("\t\tv_light0.w = dot(ld[1], fx); v_light1.xy = vec2(dot(ld[1], fy), dot(ld[1], wn));");
			}
			else
			{
				line("\t\tv_lt" + si + " = vec3(dot(ld[" + si + "], fx), dot(ld[" + si + "], fy), dot(ld[" + si + "], wn));");
			}
			if (i == 0)
			{
				// v_ht0 is not contiguous either (v_light1.zw + v_light2.x)
				line("\t\tvec3 ht = normalize(vec3(dot(vv + ld[0], fx), dot(vv + ld[0], fy), dot(vv + ld[0], wn)));");
				line("\t\tv_light1.zw = ht.xy; v_light2.x = ht.z;");
			}
			else
			{
				line("\t\tv_ht" + si + " = normalize(vec3(dot(vv + ld[" + si + "], fx), dot(vv + ld[" + si + "], fy), dot(vv + ld[" + si + "], wn)));");
			}
		}
		line("\t}");
	}
	else
	{
		// defaultw3d.fxo vertex lighting (vs_2_0 permutations, e.g. blob 151 of tools/render/d3d9_disasm.py): for the three directional
		// lights `lit(N.L, N.H, -, Shininess)` with H = normalize(V + L), V = normalize(eye - position);
		// oD0.rgb = (sum(colour * max(N.L, 0)) * ColorDiffuse + AmbientLight * ColorAmbient + ColorEmissive) * vertex colour * 0.5,
		// oD0.a = vertex alpha * Opacity, oD1.rgb = sum(colour * lit.z) * ColorSpecular * 0.5; the interpolators saturate both
		line("\t{");
		line("\t\tvec3 wn = normalize(MODEL_NORMAL_MATRIX * NORMAL);");
		line("\t\tvec3 vv = normalize(CAMERA_POSITION_WORLD - wpos);");
		line("\t\tbool inf = mod(v_instance.x, 2.0) > 0.5;");
		line("\t\tmat3 lc = inf ? w3d_lcol_inf : w3d_lcol_obj;");
		line("\t\tmat3 ld = inf ? w3d_ldir_inf : w3d_ldir_obj;");
		line("\t\tvec3 amb = inf ? w3d_amb_inf : w3d_amb_obj;");
		line("\t\tlc[0] += tint; lc[1] += tint; lc[2] += tint; amb += tint;"); // RW 0x46F75A .. 0x46F9E7: the drawable's tint on every light and the ambient
		line("\t\tlc *= v_instance.y; amb *= v_instance.y;"); // lane VISUAL-2: the fogged light environment (RW 0x46DFBA: the lights' diffuse and ambient times the fraction)
		line("\t\tvec3 dsum = vec3(0.0);");
		line("\t\tvec3 ssum = vec3(0.0);");
		line("\t\tfor (int i = 0; i < 3; i++) {");
		line("\t\t\tfloat ndl = dot(wn, ld[i]);");
		if (k.Vegetation)
		{
			// vegetation.fxo vs_1_1 blobs 6 / 7 (RW 0x4E6753 W3DVegetationBufferBase::allocateBuffers): abs(N.L) for directional lights 0..2, no specular
			line("\t\t\tdsum += lc[i] * abs(ndl);");
		}
		else
		{
			line("\t\t\tfloat ndh = dot(wn, normalize(vv + ld[i]));");
			line("\t\t\tdsum += lc[i] * max(ndl, 0.0);");
			// D3D9 lit clamps the power to [-127.9961, 127.9961]
			line("\t\t\tssum += lc[i] * ((ndl > 0.0 && ndh > 0.0) ? pow(ndh, clamp(w3d_shininess, " + fmt(-W3D_LIT_POWER_LIMIT) + ", " + fmt(W3D_LIT_POWER_LIMIT) + ")) : 0.0);");
		}
		line("\t\t}");
		// lane FEAT-BLDFX-1: the dynamic light pool's contribution (DONOR BFME2 0x4423C), added to the directional sum like a retail scene light
		line("\t\tdsum += w3d_dynamic_light(w3d_pulse0, w3d_pulse0_col, v_vpos, v_vnrm);");
		line("\t\tdsum += w3d_dynamic_light(w3d_pulse1, w3d_pulse1_col, v_vpos, v_vnrm);");
		line("\t\tdsum += w3d_dynamic_light(w3d_pulse2, w3d_pulse2_col, v_vpos, v_vnrm);");
		line("\t\tdsum += w3d_dynamic_light(w3d_pulse3, w3d_pulse3_col, v_vpos, v_vnrm);");
		line(k.HasDCG ? "\t\tvec4 vc = COLOR;" : "\t\tvec4 vc = vec4(1.0);");
		if (k.Vegetation)
		{
			// vegetation.fxo has no ColorDiffuse / ColorAmbient / ColorEmissive / ColorSpecular parameters:
			// oD0.rgb = clamp((dsum + amb) * vc.rgb * 0.5, 0, 1), oD0.a = vc.a, no specular
			line("\t\tv_lit0 = clamp(vec4((dsum + amb) * vc.rgb * 0.5, vc.a), 0.0, 1.0);");
			line("\t\tv_lit1 = vec3(0.0);");
		}
		else
		{
			std::string diffuse = "w3d_diffuse", emissive = "w3d_emissive";
			if (k.ParticleMaterial)
			{
				diffuse = "pd";
				emissive = "pe";
				line("\t\tvec4 pd = w3d_diffuse; vec3 pe = w3d_emissive;");
				line("\t\tfloat pz = INSTANCE_CUSTOM.z;");
				line("\t\tif (abs(pz) > 0.875) {");
				line("\t\t\tfloat pv = abs(pz) - 1.0;");
				line("\t\t\tvec3 pc = vec3(floor(pv / 65536.0), floor(mod(pv, 65536.0) / 256.0), mod(pv, 256.0)) / 255.0;");
				line("\t\t\tif (pz > 0.0) { pd.rgb = pc; } else { pe = pc; }");
				line("\t\t} else if (pz > 0.0) { pd.a = (pz - 0.25) * 2.0; }");
			}
			line("\t\tv_lit0 = clamp(vec4((dsum * " + diffuse + ".rgb + amb * w3d_ambient_mat + " + emissive + ") * vc.rgb * 0.5, vc.a * " + diffuse + ".a), 0.0, 1.0);");
			line("\t\tv_lit1 = clamp(ssum * w3d_spec_color * 0.5, 0.0, 1.0);");
		}
		line("\t}");
	}
	if (k.OcclusionPass)
	{
		// lane OCCLUDE-1: an instance that does not take part collapses to a point (no fragments); the colour pass carries the slot in v_instance.z
		line("\tint occl = wi >> " + std::to_string(W3D_OCCLUSION_SLOT_SHIFT) + ";");
		if (k.OcclusionPass == W3D_OCCLUSION_PASS_MARK)
		{
			line("\tif ((occl & " + std::to_string(W3D_OCCLUSION_OCCLUDER_BIT >> W3D_OCCLUSION_SLOT_SHIFT) + ") == 0) { VERTEX = vec3(0.0); }");
		}
		else
		{
			line("\tint slot = occl & " + std::to_string(W3D_OCCLUSION_SLOTS - 1) + ";");
			line("\tif (slot == 0 || w3d_occl_on < 0.5) { VERTEX = vec3(0.0); }");
			line("\tv_instance.z = float(slot);");
		}
	}
	line("}");

	// ---- fragment ----
	line("void fragment() {");
	if (k.Blend == W3D_GODOT_BLEND_NONE)
	{
		line("\tALBEDO = vec3(0.0);");
		line("\tALPHA = 0.0;");
		line("}");
		return c;
	}
	// per stage coordinates: matrix rows applied to (u, v, 1, 0) or to the generated vector (x, y, z, 1) in D3D camera space
	for (int s = 0; s < 2; ++s)
	{
		if (!k.Tex[s]) continue;
		const std::string ss = std::to_string(s);
		std::string in;
		switch ((W3DTexGen)k.TexGen[s])
		{
		case W3D_TEXGEN_UV:
			in = std::string("vec4(") + (s == 0 ? "v_uv.xy" : "v_uv.zw") + ", 1.0, 0.0)";
			break;
		case W3D_TEXGEN_CAMERA_NORMAL:
			in = k.ViewDependent[s] ? "vec4(vec3(v_wnrm.x, -v_wnrm.z, v_wnrm.y), 1.0)" : "vec4(v_vnrm.x, v_vnrm.y, -v_vnrm.z, 1.0)";
			break;
		case W3D_TEXGEN_CAMERA_REFLECTION:
			if (k.ViewDependent[s])
			{
				line("\tvec3 rw" + ss + " = reflect(v_wview, normalize(v_wnrm));");
				in = "vec4(rw" + ss + ".x, -rw" + ss + ".z, rw" + ss + ".y, 1.0)";
			}
			else
			{
				line("\tvec3 rv" + ss + " = reflect(normalize(v_vpos), normalize(v_vnrm));");
				in = "vec4(rv" + ss + ".x, rv" + ss + ".y, -rv" + ss + ".z, 1.0)";
			}
			break;
		case W3D_TEXGEN_CAMERA_POSITION_PROJECTED:
			line("\tvec4 clip" + ss + " = PROJECTION_MATRIX * vec4(v_vpos, 1.0);");
			in = "vec4(clip" + ss + ".xy / clip" + ss + ".w, 1.0, 0.0)";
			break;
		}
		line("\tvec4 in" + ss + " = " + in + ";");
		line("\tvec2 uvs" + ss + " = vec2(dot(w3d_m" + ss + "r0, in" + ss + "), dot(w3d_m" + ss + "r1, in" + ss + "));");
		if (k.ClampU[s] != k.ClampV[s]) line("\tuvs" + ss + " = w3d_fix" + ss + "(uvs" + ss + ");");
	}
	line("\tvec4 t0 = vec4(1.0);");
	line("\tvec4 t1 = vec4(1.0);");
	if (k.Tex[0]) line("\tt0 = texture(w3d_tex0, uvs0);");
	// House colour (stops S-022 / S-119): `hc` is the recoloured house colour texel of the stage 0 texture (housecolor.ini), its alpha the team region. Retail
	// combines it AFTER the diffuse light, not into the base texel (the override below the secondary texture code), so only its value is derived here.
	// Classic surfaces only: normalmapped.fxo and simple.fxo have no house colour parameter.
	const bool houseColor = k.HouseColor && k.Tex[0] && k.Texturing && !k.Fx && !k.SimpleFx;
	if (houseColor && k.HouseColorBaked)
	{
		// lane CAH-2 (S-1408): the texture was recoloured per texel before filtering (RW 0x531C77 on the CPU, mipmaps made from the recoloured level)
		line("\tvec4 hc = texture(w3d_hc_tex, uvs0);");
	}
	else if (houseColor)
	{
		// the map builder's per-instance colour (INFERENCE: retail has no per-instance colour, it recolours a texture per palette): the recolour of kind 1
		// (RW 0x531C77: out = (R * colour) >> 8 per channel of the 8 bit colour, alpha kept) applied to the filtered texel; the team colour is 8 bit
		// sRGB packed by W3D_Pack_House_Color, none (<= 0.5) leaves the surface as it is
		line("\tvec4 hc = vec4(0.0);");
		line("\tbool hc_on = v_instance.z > 0.5;");
		line("\tif (hc_on) {");
		line("\t\tfloat hv = v_instance.z - 1.0;");
		line("\t\tvec3 team = vec3(floor(hv / 65536.0), floor(mod(hv, 65536.0) / 256.0), mod(hv, 256.0));");
		line("\t\tvec4 hr = texture(w3d_hc_tex, uvs0);");
		line("\t\thc = vec4(floor(hr.r * 255.0 * team / 256.0) / 255.0, hr.a);");
		line("\t}");
	}
	if (k.Tex[1]) line("\tt1 = texture(w3d_tex1, uvs1);");
	line("\tvec4 cur;");
	if (k.BuffPass)
	{
		// W3DBuffBuffer (RW 0x4D1ACD, 0x4D28C2, 0x4D2BBF). v_lit0 is half the emissive * vertex colour here (the material factory zeroes the other colours);
		// a stage without a texture is disabled, and the ones after it with it. INFERENCE: a stage's result saturates before the next one reads it (D3D9)
		line("\tcur = vec4(v_lit0.rgb * 2.0 * v_fade, 1.0);");
		if (k.Tex[0])
		{
			line(std::string("\tcur.rgb = clamp(t0.rgb * cur.rgb") + (k.PriGradient == W3D_GRADIENT_MODULATE2X ? " * 2.0" : "") + ", 0.0, 1.0);");
			if (k.Tex[1]) line(std::string("\tcur.rgb = clamp(t1.rgb * cur.rgb") + (k.DetailColor == W3D_DETAILCOLOR_SCALE2X ? " * 2.0" : "") + ", 0.0, 1.0);");
		}
	}
	else if (k.Fx)
	{
		// normalmapped.fxo ps_2_0 (blob 6 of tools/render/d3d9_disasm.py): n = normalize(2 * normal texel - 1 with xy * BumpScale) in the
		// frame x = -binormal, y = -tangent, z = normal; per light L (toward the light) and H = normalize(V + L) in that frame:
		// colour = tex * oD0 * 2 + sum(Light.Color * (tex * DiffuseColor * [N.L > 0] N.L + SpecularColor * pow(N.H, SpecularExponent) * [N.H > 0][N.L > 0]))
		// with oD0.rgb = saturate(AmbientLight * AmbientColor * 0.5) (the preshader's c5 and the vertex shader's 0.5), alpha = tex.a
		// (oD0.a = OpacityOverride * 0.5, doubled). The cloud texture factor is not applied (S-390).
		if (k.NormalMap)
		{
			line("\tvec3 nt = texture(w3d_normal, uvs0).rgb * 2.0 - 1.0;");
			line("\tnt.xy *= w3d_bump;");
			line("\tnt = normalize(nt);");
		}
		else
		{
			line("\tvec3 nt = vec3(0.0, 0.0, 1.0);");
		}
		line("\tvec3 lts[3] = vec3[3](v_lt0, v_lt1, v_lt2);");
		line("\tvec3 hts[3] = vec3[3](v_ht0, v_ht1, v_ht2);");
		line("\tbool inf = mod(v_instance.x, 2.0) > 0.5;");
		line("\tmat3 lc = inf ? w3d_lcol_inf : w3d_lcol_obj;");
		line("\tvec3 amb = inf ? w3d_amb_inf : w3d_amb_obj;");
		line("\tvec3 tint = (vec3(floor(v_instance.w / 65536.0), floor(mod(v_instance.w, 65536.0) / 256.0), mod(v_instance.w, 256.0)) - 127.0) / 127.0;");
		line("\tlc[0] += tint; lc[1] += tint; lc[2] += tint; amb += tint;"); // RW 0x46F75A .. 0x46F9E7
		line("\tlc *= v_instance.y; amb *= v_instance.y;"); // lane VISUAL-2: the fogged light environment
		line("\tvec3 base = t0.rgb * w3d_diffuse.rgb;");
		line("\tvec3 col = t0.rgb * clamp(amb * w3d_ambient_mat * 0.5, 0.0, 1.0) * 2.0;");
		line("\tfor (int i = 0; i < 3; i++) {");
		line("\t\tfloat ndl = dot(nt, lts[i]);");
		line("\t\tfloat ndh = dot(nt, hts[i]);");
		line("\t\tfloat on = ndl > 0.0 ? 1.0 : 0.0;");
		line("\t\tfloat sp = (ndh > 0.0 && ndl > 0.0) ? pow(ndh, w3d_shininess) : 0.0;");
		line("\t\tcol += lc[i] * (base * ndl * on + w3d_spec_color * sp);");
		line("\t}");
		// lane FEAT-BLDFX-1: the dynamic light pool's contribution on the normal-mapped path (DONOR BFME2 0x4423C), diffuse like the
		// directional lights above: times the surface colour, so a black texel stays black
		line("\tcol += base * (w3d_dynamic_light(w3d_pulse0, w3d_pulse0_col, v_vpos, v_vnrm) + w3d_dynamic_light(w3d_pulse1, w3d_pulse1_col, v_vpos, v_vnrm)");
		line("\t\t+ w3d_dynamic_light(w3d_pulse2, w3d_pulse2_col, v_vpos, v_vnrm) + w3d_dynamic_light(w3d_pulse3, w3d_pulse3_col, v_vpos, v_vnrm));");
		line("\tcur = vec4(col, t0.a);");
	}
	else if (k.SimpleFx)
	{
		// RENDER-2: simple.fxo ps_1_1 (blob 0): r0.rgb = t0 * v0 with v0 = oD0 = ColorEmissive (saturated by the colour interpolator), r0.a = t0.a;
		// the fog lerp is not applied (S-390)
		line("\tcur = vec4(t0.rgb * clamp(w3d_emissive, 0.0, 1.0), t0.a);");
	}
	else if (k.Texturing && k.PriGradient == W3D_GRADIENT_DISABLE)
	{
		line("\tcur = t0;");
	}
	else
	{
		// defaultw3d.fxo ps_2_0: colour = tex0 * (oD0 + oD1) * 2, alpha = tex0.a * oD0.a (no primary gradient parameter: every lit
		// classic surface takes this; the secondary texture modes follow below)
		line("\tvec4 diff = vec4(v_lit0.rgb + v_lit1, v_lit0.a);");
		line(k.Texturing ? "\tcur = vec4(t0.rgb * diff.rgb * 2.0, t0.a * diff.a);" : "\tcur = vec4(diff.rgb * 2.0, diff.a);");
	}
	if (k.BuffPass)
	{
		// both stages are above
	}
	else if (k.Tex[1] && k.Texturing && k.ConvertedFx && (k.DetailColor == W3D_DETAILCOLOR_DETAILBLEND || k.DetailColor == W3D_DETAILCOLOR_MODALPHAADDCOLOR))
	{
		// defaultw3d.fxo ps_2_0, NumTextures 2 (PS_Array[8] and [11] of tools/render/d3d9_disasm.py: blobs 195 and 198, MeshMatDescFXShaderConversion.cpp:416-433). The
		// modes combine the texels with the LIGHT terms, before the final x2, not with the already doubled colour:
		//   DetailBlend (mode 2):       r3 = t1 - t0 * (v0 + v1); r0 = t0 * v0, alpha t0.a * v0.a; r0.rgb = r0.rgb' + alpha * r3; * cloud; * 2
		//                               = 2 * lerp(t0 * (diffuse + specular), t1, alpha)   (t1 is doubled with the rest)
		//   ModAlphaAddColor (mode 3):  r0 = t0 * v0; r0.rgb += v1 * r0.a; * cloud; * 2, Texture_1 is not sampled
		//                               = 2 * (t0 * diffuse + specular * alpha)
		// The cloud factor is not applied (S-390). An unlit surface (primary gradient Disable) takes the same expressions: its v0 / v1 are the vertex stage's, and
		// the material factory gives such a converted surface the conversion's parameters (ColorDiffuse / ColorAmbient / ColorSpecular 0, ColorEmissive 1,
		// Opacity 1: MeshMatDescFXShaderConversion.cpp:286-327, RW 0x599865-0x599a62), which the vertex shaders (VS_Array, every permutation: oD0.rgb =
		// (lights * ColorDiffuse + ambient * ColorAmbient + ColorEmissive) * vertex colour * 0.5, oD0.a = vertex alpha * Opacity * OpacityOverride,
		// oD1 = specular * ColorSpecular * 0.5; tools/render/test_secondary_texture_binary_facts.py) turn into v0 = 0.5 * vertex colour, v1 = 0
		line("\t{ float al = t0.a * v_lit0.a;");
		if (k.DetailColor == W3D_DETAILCOLOR_DETAILBLEND)
		{
			line("\t\tcur = vec4(2.0 * mix(t0.rgb * (v_lit0.rgb + v_lit1), t1.rgb, al), al); }");
		}
		else
		{
			line("\t\tcur = vec4(2.0 * (t0.rgb * v_lit0.rgb + v_lit1 * al), al); }");
		}
	}
	else if (k.Tex[1] && k.Texturing && (k.DetailColor != W3D_DETAILCOLOR_DISABLE || k.DetailAlpha != W3D_DETAILALPHA_DISABLE))
	{
		// fixed function (ShaderClassApply.cpp:1325-1445) and the converted Scale / Scale2X (the same product: blobs 189, 192): stage 1 combines with the stage 0 result
		// (the doubled lit texel); DetailBlend is D3DTOP_BLENDCURRENTALPHA(TEXTURE, CURRENT) = lerp(CURRENT, TEXTURE, CURRENT.a), the texture NOT doubled
		line("\t{ vec4 l = cur; vec4 o = t1;");
		line("\t\tcur = vec4(" + detailColorExpr(k.DetailColor) + ", " + detailAlphaExpr(k.DetailAlpha) + "); }");
	}
	if (houseColor)
	{
		// The house colour combine; the mesh's own second texture is dropped (retail replaces it: MeshClass::RecolorHouseColor, RW 0x54BDE0).
		line(k.HouseColorBaked ? "\t{" : "\tif (hc_on) {");
		if (k.PriGradient == W3D_GRADIENT_DISABLE)
		{
			// unlit: FX: v0 = ColorEmissive 1 * 0.5 so lerp(t0 * 0.5, hc * 0.5, hc.a) * 2; fixed function: BLENDTEXTUREALPHA over the texel: the same
			line("\t\tcur = vec4(mix(t0.rgb, hc.rgb, hc.a), t0.a);");
		}
		else if (k.ConvertedFx)
		{
			// defaultw3d.fxo ps_2_0 with HouseColorEnable (PS_Array[144 + ...]; blob 342 of tools/render/d3d9_disasm.py): NumTextures 2 and SecondaryTextureBlendMode 3,
			//   r0 = Texture_0 * oD0; r2.rgb = hc * 0.5 - r0.rgb; r0.rgb += hc.a * r2.rgb; r0.rgb += oD1 * r0.a; * cloud; * 2
			// = 2 * (lerp(t0 * diffuse light, hc * 0.5, hc.a) + specular * alpha): the house colour region is not lit (hc * 0.5 * 2), the specular is added after
			// the lerp and scaled by the alpha. The cloud factor is not applied (S-390)
			line("\t\tfloat al = t0.a * v_lit0.a;");
			line("\t\tcur = vec4(2.0 * (mix(t0.rgb * v_lit0.rgb, hc.rgb * 0.5, hc.a) + v_lit1 * al), al);");
		}
		else
		{
			// fixed function (ShaderClassApply.cpp:1425-1436, RotWK RW 0x53764F-0x5376A4): stage 0 modulates the diffuse (x2), stage 1
			// BLENDTEXTUREALPHA(TEXTURE, CURRENT) with the recoloured texture, the alpha stays the current one. The specular is NOT part of the lit term here
			// (it was blended away under an opaque house region): it is added after the blend (below)
			line("\t\tcur = vec4(mix(t0.rgb * v_lit0.rgb * 2.0, hc.rgb, hc.a), t0.a * v_lit0.a);");
		}
		if (!k.ConvertedFx && k.DetailAlpha != W3D_DETAILALPHA_DISABLE)
		{
			line("\t\t{ vec4 l = cur; vec4 o = hc; cur.a = " + detailAlphaExpr(k.DetailAlpha) + "; }");
		}
		if (!k.ConvertedFx && k.PriGradient != W3D_GRADIENT_DISABLE && k.SecGradient != 0)
		{
			// The vertex specular exists only with D3DRS_SPECULARENABLE = the shader's secondary gradient bit (RW 0x537AE5: (word >> 13) & 1). With the
			// stage 2 setup of DETAILCOLOR_MAX (stage 2 applied when Max_Textures_Per_Pass > 2, RW 0x537973; MODULATEALPHA_ADDCOLOR(CURRENT, SPECULAR) when
			// the caps allow it, RW 0x537688) the specular is added TWICE: cur.rgb + cur.a * spec (stage 2, the alpha after the blend and any DetailAlpha), then
			// + spec (the pipeline's specular add after the last stage). INFERENCE (stop S-6023): the caps are taken as set; the D3D9 fixed-function rules
			// (vertex specular zero without SPECULARENABLE, added after the cascade with it) are the runtime's, not game.dat's. The lit specular is the vertex
			// shader's v_lit1 (x2: the 0.5 of the effect convention), saturated like a vertex colour
			line("\t\tvec3 spec = min(v_lit1 * 2.0, vec3(1.0));");
			line("\t\tcur.rgb += cur.a * spec;");
			line("\t\tcur.rgb += spec;");
		}
		line("\t}");
	}
	if (objectShroud)
	{
		// at the pixel's own ground point (Godot (x, y, z) = SAGE (x, z, -y)): the effects' per-vertex coordinate is linear in the world position
		line("\tvec4 w3d_shroud = vec4(1.0);");
		line("\tif (w3d_shroud_rect.z > 0.0 && !IN_SHADOW_PASS) {"); // vegetation.fxo's _CreateShadowMap technique has no ShroudSampler
		line("\t\tvec3 shroud_world = (INV_VIEW_MATRIX * vec4(v_vpos, 1.0)).xyz;");
		line("\t\tw3d_shroud = textureLod(w3d_shroud_tex, (vec2(shroud_world.x, -shroud_world.z) - w3d_shroud_rect.xy) / w3d_shroud_rect.zw, 0.0);");
		line("\t\tif (w3d_shroud.a <= 0.0) { discard; }"); // retail: alpha 0 fails the foliage's alpha test; a SHROUDED prop is not drawn (RW 0x4EE041)
		if (k.Vegetation)
		{
			// the effect's output alpha, and its own alpha test (both Default techniques: GREATEREQUAL, reference 96) whatever the mesh's shader says
			line("\t\tcur.a *= w3d_shroud.a;");
			line("\t\tif (w3d_shroud.a < 1.0 && cur.a < 95.5 / 255.0) { discard; }");
		}
		line("\t}");
	}
	line("\tfloat a = cur.a;");
	if (k.AlphaTest)
	{
		line(std::string("\tif (") + (k.AlphaTestLessEqual ? "a > w3d_alpha_ref" : "a < w3d_alpha_ref") + ") { discard; }");
	}
	if (k.OcclusionPass)
	{
		// lane OCCLUDE-1: after the surface's own alpha test, the pass's output
		if (k.OcclusionPass == W3D_OCCLUSION_PASS_MARK)
		{
			line("\tALBEDO = vec3(0.0);");
			line("\tALPHA = 0.0;");
		}
		else
		{
			line("\tvec4 oc = texelFetch(w3d_occl_colors, ivec2(int(v_instance.z + 0.5), 0), 0);");
			line("\tALBEDO = oc.rgb;"); // gamma space, as the other blended surfaces (RENDER-3, S-831)
			line("\tALPHA = oc.a;");
		}
		line("}");
		return c;
	}
	if (k.Fog != W3DHardwareFog::FOG_DISABLE)
	{
		// lane RENDER-4 (S-1651): the fog stage after the pixel shader (saturated output, D3D9), at the eye range of the fragment (the effects' vertex
		// fog, RW normalmapped.fxo / simple.fxo: |eye - world position|, here per pixel)
		// lane INGAMEBG-1: an instance of a scene without fog (the Apt View3D's own scene: SceneClass's FogEnabled false, RW 0x5424E0) skips it
		// vegetation.fxo has its fog in the pixel shader: nothing saturates before the shroud's multiplication
		const std::string fogged = objectShroud && k.Vegetation ? "cur.rgb" : "clamp(cur.rgb, 0.0, 1.0)";
		line("	cur.rgb = v_instance.x > 1.5 ? clamp(cur.rgb, 0.0, 1.0) : w3d_apply_fog(" + fogged + ", length(v_vpos));");
	}
	if (objectShroud)
	{
		// after the fog: the effect multiplies its own output, the material pass what the frame buffer holds
		line(k.Vegetation ? "\tcur.rgb = cur.rgb * w3d_shroud.r;" : "\tcur.rgb = clamp(cur.rgb, 0.0, 1.0) * w3d_shroud.r;");
	}
	if (shadowReceiver)
	{
		// Enhanced-only presentation pass (gfx_enhanced > 0.5): snow dusting, cotangent micro-bump / normal-map
		// G-buffer normals, PBR roughness/metallic classification, foliage translucency, and selective HDR glow.
		line("\tvec3 gfx_em = vec3(0.0);");
		line("\tif (gfx_enhanced > 0.5) {");
		line("\t\tvec3 gfx_wpos = (INV_VIEW_MATRIX * vec4(v_vpos, 1.0)).xyz;");
		line("\t\tvec3 gfx_wnrm = normalize(v_wnrm);");
		line("\t\tcur.rgb = gfx_apply_snow_dust(cur.rgb, gfx_wpos, gfx_wnrm, gfx_snow_dust);");
		if (k.Vegetation)
		{
			line("\t\tcur.rgb += gfx_foliage_sss(t0.rgb, gfx_wnrm, v_wview) * gfx_enhanced_detail;");
		}
		line(std::string("\t\tfloat gfx_r; float gfx_m; gfx_classify_w3d_surface(t0.rgb, cur.rgb, w3d_spec_color, w3d_shininess, w3d_emissive, ") +
			(k.NormalMap ? "true" : "false") + ", " + (k.Vegetation ? "true" : "false") + ", " + (k.Skin ? "true" : "false") + ", gfx_r, gfx_m, gfx_em);");
		if (k.Fx && k.NormalMap && k.Tangents)
		{
			line("\t\tvec3 gfx_base_vn = normalize(-BINORMAL * nt.x - TANGENT * nt.y + NORMAL * nt.z);");
			line("\t\tvec3 gfx_vn = gfx_cotangent_bump(v_vpos, gfx_base_vn, gfx_luma(t0.rgb), 0.16 * gfx_enhanced_detail);");
		}
		else
		{
			line(std::string("\t\tvec3 gfx_vn = gfx_cotangent_bump(v_vpos, v_vnrm, gfx_luma(t0.rgb), ") +
				(k.Vegetation ? "0.18" : (k.Skin ? "0.48" : "0.38")) + " * gfx_enhanced_detail);");
		}
		line("\t\tGFX_ROUGH = gfx_r; GFX_METAL = gfx_m; GFX_SPEC = 0.38; GFX_NRM = gfx_vn;");
		line(objectShroud ? "\t\tgfx_em *= v_instance.y * w3d_shroud.r;" : "\t\tgfx_em *= v_instance.y;");
		line("\t}");
	}
	// the D3D9 frame buffer saturates; the gamma space result is handed to Godot as linear (sRGB-encoded again on output)
	// RENDER-3 (S-831): a blended surface draws in the transparent pass, which composites in retail's gamma space (GodotGammaComposite.h): it
	// hands over the gamma value itself; an opaque one is converted once here
	if (k.Blend == W3D_GODOT_BLEND_OPAQUE && !alphaOverride)
	{
		line("\tALBEDO = w3d_to_linear(clamp(cur.rgb, 0.0, 1.0));");
	}
	else
	{
		line("\tALBEDO = clamp(cur.rgb, 0.0, 1.0);");
	}
	if (shadowReceiver)
	{
		// lane SELWALL-1 (an opaque surface only): the merge decals at the pixel's SAGE point (Godot (x, y, z) = SAGE (x, z, -y)), over the surface's
		// colour as on the terrain (terrain.gdshader): the decal's colour decoded the same way, the surface's own colour kept for the shadow split below
		line("\tvec3 sel_world = (INV_VIEW_MATRIX * vec4(v_vpos, 1.0)).xyz;");
		// only where the surface faces up (SEL_WALL_MIN_UP: the walkable top, a ramp, a stair's tread; not the wall's side faces)
		line("\tbool sel_up = normalize(v_wnrm).y >= SEL_WALL_MIN_UP;");
		line("\tvec3 sel_at = vec3(sel_world.x, -sel_world.z, sel_world.y);");
		// Upward-facing leaves are not raised ground. Keep claims on the terrain below trees and shrubs.
		if (k.Vegetation) line("\tvec4 sela = vec4(0.0);");
		else line(std::string("\tvec4 sela = sel_up ? sel_alpha_projected_at(sel_at, ") + (selectionDecals ? "true" : "false") + ", true, clamp(cur.rgb, 0.0, 1.0)) : vec4(0.0);");
		if (selectionDecals) line("\tvec4 sel = sel_up ? sel_merge_at(sel_at, true) : vec4(0.0);");
		else line("\tvec4 sel = vec4(0.0);");
		line("\tvec3 sel_ground = ALBEDO;");
		// lane HERORING-1: the alpha decals (a hero's ring) first, blended over the surface's gamma colour, then the merge decals (as terrain.gdshader);
		// the surface's shadowed share (sel_shadow, gamma) and the decals' colour over it (sel_over) go to light(), so the ring stays above the shadows.
		// Lane ECOCIRCLE-2: an additive decal has a == 0 and only rgb, so either share draws the pair
		line("\tvec3 sel_shadow = clamp(cur.rgb, 0.0, 1.0);");
		line("\tvec3 sel_over = vec3(0.0);");
		line("\tif (sela.a > 0.0 || any(greaterThan(sela.rgb, vec3(0.0)))) { sel_shadow *= 1.0 - sela.a; sel_over = sela.rgb; ALBEDO = w3d_to_linear(sel_shadow + sel_over); sel_ground = ALBEDO; }");
		line("\tALBEDO = mix(ALBEDO, w3d_to_linear(clamp(sel.rgb, 0.0, 1.0)), sel.a);");
		line("\tfloat sel_keep = 1.0 - sel.a;");
		// Presentation extension (S-4640): project targeting previews onto upward opaque object faces too.
		// Same linear-space composition as terrain.gdshader; retail stencil/receiver parity is unverified.
		line("\tvec4 cursor = sel_up ? radius_cursor_sample(sel_at.xy) : vec4(0.0);");
		line("\tif (cursor.a > 0.0) {");
		line("\t\tif (radius_cursor_params.y > 0.5) { ALBEDO = mix(ALBEDO, w3d_to_linear(cursor.rgb), cursor.a); sel_keep *= 1.0 - cursor.a; }");
		line("\t\telse { ALBEDO += w3d_to_linear(cursor.rgb) * cursor.a; }");
		line("\t}");
	}
	switch ((W3DGodotBlend)k.Blend)
	{
	case W3D_GODOT_BLEND_OPAQUE:
		if (k.OpaqueFade)
		{
			// The cutout has already been tested. Fade the original opaque
			// colour directly so it still matches the solid pass at 100%.
			line("\tALPHA = v_fade;");
		}
		else if (alphaOverride)
		{
			line("\tALPHA = a * v_fade;"); // the material opacity times the texture alpha (DX8: Set_Opacity(override) on the vertex material)
		}
		break;
	case W3D_GODOT_BLEND_MIX: line("\tALPHA = a * v_fade;"); break;
	case W3D_GODOT_BLEND_ADD: case W3D_GODOT_BLEND_APPROX_ADD: line(k.BuffPass ? "\tALPHA = 1.0;" : "\tALPHA = v_fade;"); break; // a buff's fade is in its diffuse
	case W3D_GODOT_BLEND_ADD_ALPHA: line("\tALPHA = a * v_fade;"); break;
	case W3D_GODOT_BLEND_MUL: line("\tALBEDO = mix(vec3(1.0), clamp(cur.rgb, 0.0, 1.0), v_fade);"); break;
	case W3D_GODOT_BLEND_PREMUL:
		// ONE, INV_SRC_ALPHA needs both the premultiplied colour and alpha scaled.
		line("\tALBEDO *= v_fade;");
		line("\tALPHA = a * v_fade;");
		break;
	case W3D_GODOT_BLEND_NONE: break;
	}
	if (additiveEnhanced)
	{
		// Enhanced-only: gently push additive flames, hero auras, and ice magic over 1.0 for selective HDR bloom.
		line("\tif (gfx_enhanced > 0.5) { ALBEDO *= 1.0 + 0.65 * gfx_enhanced_detail; }");
	}
	if (shadowReceiver)
	{
		line("\tv_shadow_color = sel_shadow;");
		line("\tv_shadow_over = sel_over;");
		line("\tfloat shadow_enabled = w3d_receive_shadows ? w3d_shadow.w : 0.0;");
		// The overlays remain above object shadows, as on terrain.gdshader.
		line("\tEMISSION = ALBEDO - sel_ground * sel_keep * shadow_enabled;");
		line("\tif (gfx_enhanced > 0.5) { EMISSION += gfx_em * gfx_enhanced_detail; }");
		line("\tALBEDO = vec3(sel_keep * shadow_enabled);");
	}
	line("}");
	if (shadowReceiver)
	{
		line("void light() {");
		line("\tif (LIGHT_IS_DIRECTIONAL) {");
		line("\t\tDIFFUSE_LIGHT += shadow_to_linear(v_shadow_color * mix(w3d_shadow.rgb, vec3(1.0), ATTENUATION) + v_shadow_over);");
		line("\t\tif (gfx_enhanced > 0.5) SPECULAR_LIGHT += gfx_pbr_sun_spec(NORMAL, VIEW, LIGHT, shadow_to_linear(v_shadow_color), GFX_ROUGH, GFX_METAL, LIGHT_COLOR, ATTENUATION) * gfx_enhanced_detail;");
		line("\t} else if (gfx_enhanced > 0.5) {");
		line("\t\tSPECULAR_LIGHT += gfx_pbr_local_light(NORMAL, VIEW, LIGHT, shadow_to_linear(v_shadow_color), GFX_ROUGH, GFX_METAL, LIGHT_COLOR, ATTENUATION);");
		line("\t}");
		line("}");
	}
	return c;
}
