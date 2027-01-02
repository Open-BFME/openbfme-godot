// OpenBFME. GPL-3.0.
// Enhanced-mode native Godot 4.7 Forward+ PBR terrain shader.
// Swapped cleanly onto terrain chunks only when Enhanced mode is active (Original mode keeps
// bit-identical retail terrain.gdshader with zero drift).
//
// Unlocks Godot 4.7's full native PBR lighting pipeline (NO ambient_light_disabled, NO custom light()):
//   - ProceduralSkyMaterial IBL hemisphere bounce & sky reflections (warm sun vs cool blue shadows)
//   - Native SSAO, SSIL, SSR, VolumetricFog, 4096 16-tap DirectionalLight3D shadows & 64 OmniLight3D lights
//   - Crisp high-frequency world-space procedural micro-detail normals & grain (breaks up 2006 low-res
//     ground blur cleanly up close without inflating blotchy textures into clay blobs!)
//   - Authentic matte PBR soil/moss/grass/stone roughness, silky wind-swept snowdrifts, and deeply
//     sculpted real-time footprints, hoofprints, wheel tracks & battle craters.
// Uses only 6 user varyings (well within Intel Arc DG2's 29-slot budget).

shader_type spatial;
render_mode cull_back;

#include "res://shaders/weather_fx.gdshaderinc"
#include "res://shaders/enhanced_pbr.gdshaderinc"
#include "res://shaders/enhanced_detail.gdshaderinc"
#include "res://shaders/enhanced_trails.gdshaderinc"
#include "res://shaders/selection_decals.gdshaderinc"
#include "res://shaders/radius_cursor.gdshaderinc"
#include "res://shaders/blob_shadows.gdshaderinc"

// Exact same uniform interface as terrain.gdshader so live shader swapping preserves every bound texture & parameter.
uniform sampler2D base_atlas : filter_linear_mipmap_anisotropic, repeat_disable, hint_default_white;
uniform sampler2D normal_atlas : filter_linear_mipmap_anisotropic, repeat_disable, hint_default_black;
uniform sampler2D cloud_tex : filter_linear_mipmap, repeat_enable, hint_default_white;
uniform sampler2D macro_tex : filter_linear_mipmap, repeat_enable, hint_default_white;
uniform sampler2D records : filter_nearest, repeat_disable, hint_default_black;

uniform vec2 atlas_size = vec2(2048.0, 2048.0);
uniform float max_atlas_lod = 2.0;
uniform float max_anisotropy = 8.0;

uniform vec3 sun_dir_sage = vec3(0.0, 0.0, 1.0);
uniform vec3 sun_color = vec3(1.0);
uniform bool overbright = true;
uniform vec3 lightning_color = vec3(0.0);
uniform bool weather_relit = false;
uniform vec3 weather_terrain_dark = vec3(0.0);
uniform vec3 weather_terrain_ambient = vec3(0.0);
uniform vec3 weather_light1_to = vec3(0.0, 0.0, 1.0);
uniform vec3 weather_light1_diffuse = vec3(0.0);
uniform vec3 weather_light2_to = vec3(0.0, 0.0, 1.0);
uniform vec3 weather_light2_diffuse = vec3(0.0);

uniform float fog_enabled = 0.0;
uniform vec3 fog_color = vec3(0.5);
uniform float fog_range_start = 0.0;
global uniform float w3d_fog_shift;
uniform float fog_range_end = 1.0;

uniform vec2 cloud_scale = vec2(0.0015151515);
uniform vec2 cloud_offset_per_second = vec2(-0.012, -0.018);
uniform bool macro_stretched = false;
uniform vec2 map_size = vec2(1.0);
uniform float map_border_width = 0.0;
uniform float map_cell_size = 10.0;
uniform float shroud = 1.0;
uniform sampler2D shroud_tex : filter_linear, repeat_disable, hint_default_white;
uniform vec2 shroud_origin = vec2(0.0);
uniform vec2 shroud_extent = vec2(1.0);
uniform vec3 shroud_color = vec3(1.0);
uniform bool shroud_enabled = false;
uniform float output_gamma = 2.2;
uniform int debug_mode = 0;

// 6 user varyings total (17/29 on Intel Arc DG2).
varying vec4 v_pack_cloud_macro;  // xy: cloud UV, zw: macro UV
varying vec4 v_pack_shroud_local; // xy: shroud UV, zw: cell-local UV2
varying vec3 v_sage_pos;          // SAGE world position (x, y, z)
varying vec3 v_sage_nrm;          // SAGE vertex normal
varying flat vec4 v_wrap;         // base layer class wrap rect (x0, y0, w, h)
varying flat float v_rec;         // blend record index, or -1

void atlas_gradients(vec2 uv, out vec2 gx, out vec2 gy) {
	vec2 dx = dFdx(uv) * atlas_size;
	vec2 dy = dFdy(uv) * atlas_size;
	float lx = length(dx);
	float ly = length(dy);
	float major = max(lx, ly);
	float minor = min(lx, ly);
	if (minor * max_anisotropy < major) {
		float grow = major / (max_anisotropy * max(minor, 0.00001));
		dx = (lx < ly) ? dx * grow : dx;
		dy = (lx < ly) ? dy : dy * grow;
		minor = major / max_anisotropy;
	}
	float probes = min(ceil(major / max(minor, 0.00001)), max_anisotropy);
	float lod = log2(max(major / probes, 0.00000001));
	float shrink = lod > max_atlas_lod ? exp2(max_atlas_lod - lod) : 1.0;
	gx = dx * shrink / atlas_size;
	gy = dy * shrink / atlas_size;
}

vec2 wrap_into_class(vec4 rect, vec2 uv) {
	if (rect.z <= 0.0) {
		return uv;
	}
	return rect.xy + mod(uv - rect.xy, rect.zw);
}

vec2 interp_vec2(vec2 c0, vec2 c1, vec2 c2, vec2 c3, bool flip, vec2 p) {
	vec2 un_lo = c0 + p.x * (c1 - c0) + p.y * (c2 - c1);
	vec2 un_hi = c0 + p.y * (c3 - c0) + p.x * (c2 - c3);
	vec2 fl_lo = c0 + p.x * (c1 - c0) + p.y * (c3 - c0);
	vec2 fl_hi = c2 + (1.0 - p.y) * (c1 - c2) + (1.0 - p.x) * (c3 - c2);
	return flip ? ((p.x + p.y <= 1.0) ? fl_lo : fl_hi) : ((p.y <= p.x) ? un_lo : un_hi);
}

float interp_float(vec4 c, bool flip, vec2 p) {
	float un_lo = c.x + p.x * (c.y - c.x) + p.y * (c.z - c.y);
	float un_hi = c.x + p.y * (c.w - c.x) + p.x * (c.z - c.w);
	float fl_lo = c.x + p.x * (c.y - c.x) + p.y * (c.w - c.x);
	float fl_hi = c.z + (1.0 - p.y) * (c.y - c.z) + (1.0 - p.x) * (c.w - c.z);
	return flip ? ((p.x + p.y <= 1.0) ? fl_lo : fl_hi) : ((p.y <= p.x) ? un_lo : un_hi);
}

vec4 record_texel(int rec, int k) {
	int row = rec / 512;
	int col = rec - row * 512;
	return texelFetch(records, ivec2(col * 9 + k, row), 0);
}

// High-frequency crisp world-space tactile detail height (zero extra samplers).
float terrain_micro_height(vec2 p) {
	float h = 0.0;
	h += 0.52 * gfx_vnoise(p * 0.72);
	h += 0.30 * gfx_vnoise(p * 1.95 + vec2(17.3, 9.1));
	h += 0.18 * gfx_vnoise(p * 4.65 + vec2(41.7, 23.8));
	return h;
}

// Sample unlit gamma albedo, authentic retail normal map + optional close-up high-pass relief on flat classes.
// Skipping the 4 neighbor fetches on normal-mapped tiles, distant terrain, and blend layers cuts terrain fetches 2.5-3x!
void sample_layer_pbr(
	vec2 uv_unwrapped, vec4 rect, vec2 gx, vec2 gy, float hp_weight,
	out vec3 out_albedo, out vec3 out_nt, out float out_spec, out float out_cavity)
{
	vec2 uv = wrap_into_class(rect, uv_unwrapped);
	out_albedo = textureGrad(base_atlas, uv, gx, gy).rgb;
	vec4 nm = textureGrad(normal_atlas, uv, gx, gy);
	vec2 nxy = 2.0 * nm.xy - 1.0;
	float nz = sqrt(max(1.0 - dot(nxy, nxy), 0.0));
	vec3 N = normalize(vec3(nxy, nz));
	out_spec = nm.b;

	float base_cavity = mix(0.84, 1.0, smoothstep(0.08, 0.42, gfx_luma(out_albedo)));
	float flat_class = 1.0 - smoothstep(0.02, 0.14, length(nxy));
	if (hp_weight > 0.005 && flat_class > 0.08) {
		vec2 du = vec2(1.0 / atlas_size.x, 0.0);
		vec2 dv = vec2(0.0, 1.0 / atlas_size.y);
		float hC = gfx_luma(out_albedo);
		float hR = gfx_luma(textureGrad(base_atlas, wrap_into_class(rect, uv_unwrapped + du), gx, gy).rgb);
		float hL = gfx_luma(textureGrad(base_atlas, wrap_into_class(rect, uv_unwrapped - du), gx, gy).rgb);
		float hU = gfx_luma(textureGrad(base_atlas, wrap_into_class(rect, uv_unwrapped + dv), gx, gy).rgb);
		float hD = gfx_luma(textureGrad(base_atlas, wrap_into_class(rect, uv_unwrapped - dv), gx, gy).rgb);
		float bump_str = mix(0.26, 0.62, flat_class) * gfx_enhanced_detail * hp_weight;
		vec3 syn = normalize(vec3((hL - hR) * 0.5 * bump_str, (hD - hU) * 0.5 * bump_str, 1.0));
		out_nt = normalize(vec3(N.xy + syn.xy, max(N.z * syn.z, 0.35)));
		float avg_h = (hL + hR + hU + hD) * 0.25;
		float rel_dip = clamp((avg_h - hC) * 2.4, 0.0, 1.0);
		out_cavity = mix(base_cavity, clamp(1.0 - rel_dip * 0.35, 0.65, 1.0), hp_weight);
	} else {
		out_nt = N;
		out_cavity = base_cavity;
	}
}

void vertex() {
	vec3 world = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	vec3 sp = vec3(world.x, -world.z, world.y);
	vec3 sn = normalize(vec3(NORMAL.x, -NORMAL.z, NORMAL.y));
	vec2 cloud = sp.xy * cloud_scale + fract(TIME * cloud_offset_per_second);
	vec2 macro_tiled = vec2(sp.x, -sp.y) / (66.0 * map_cell_size);
	vec2 macro_stretch = (sp.xy + vec2(map_border_width)) * vec2(1.0 / map_size.x, -1.0 / map_size.y);
	vec2 macro_uv = macro_stretched ? macro_stretch : macro_tiled;

	v_pack_cloud_macro = vec4(cloud, macro_uv);
	v_pack_shroud_local = vec4((sp.xy - shroud_origin) / shroud_extent, UV2);
	v_sage_pos = sp;
	v_sage_nrm = sn;
	v_wrap = CUSTOM0;
	v_rec = CUSTOM1.x;
}

void fragment() {
	vec3 vn_sage = normalize(v_sage_nrm);
	vec3 eye_sage = vec3(CAMERA_POSITION_WORLD.x, -CAMERA_POSITION_WORLD.z, CAMERA_POSITION_WORLD.y);
	float cam_dist = length(eye_sage - v_sage_pos);

	vec3 T = normalize(vec3(vn_sage.z, 0.0, -vn_sage.x));
	vec3 B = normalize(vec3(0.0, vn_sage.z, -vn_sage.y));

	vec2 p = v_pack_shroud_local.zw;
	vec2 g0x, g0y;
	atlas_gradients(UV, g0x, g0y);
	vec3 alb;
	vec3 nt_comp;
	float spec_comp;
	float cav_comp;
	sample_layer_pbr(UV, v_wrap, g0x, g0y, smoothstep(540.0, 380.0, cam_dist), alb, nt_comp, spec_comp, cav_comp);

	if (v_rec > -0.5) {
		int rec = int(v_rec + 0.5);
		vec4 flags = record_texel(rec, 8);
		if (flags.z > 0.5) {
			vec4 a1 = record_texel(rec, 0);
			vec4 a2 = record_texel(rec, 1);
			vec2 uv1 = interp_vec2(a1.xy, a1.zw, a2.xy, a2.zw, flags.x > 0.5, p);
			float alpha1 = interp_float(record_texel(rec, 2), flags.x > 0.5, p);
			vec2 g1x, g1y;
			atlas_gradients(uv1, g1x, g1y);
			vec3 alb1; vec3 nt1; float sm1; float cv1;
			sample_layer_pbr(uv1, record_texel(rec, 3), g1x, g1y, 0.0, alb1, nt1, sm1, cv1);
			alb = mix(alb, alb1, alpha1);
			nt_comp = normalize(mix(nt_comp, nt1, alpha1));
			spec_comp = mix(spec_comp, sm1, alpha1);
			cav_comp = mix(cav_comp, cv1, alpha1);
		}
		if (flags.w > 0.5) {
			vec4 b1 = record_texel(rec, 4);
			vec4 b2 = record_texel(rec, 5);
			vec2 uv2 = interp_vec2(b1.xy, b1.zw, b2.xy, b2.zw, flags.y > 0.5, p);
			float alpha2 = interp_float(record_texel(rec, 6), flags.y > 0.5, p);
			vec2 g2x, g2y;
			atlas_gradients(uv2, g2x, g2y);
			vec3 alb2; vec3 nt2; float sm2; float cv2;
			sample_layer_pbr(uv2, record_texel(rec, 7), g2x, g2y, 0.0, alb2, nt2, sm2, cv2);
			alb = mix(alb, alb2, alpha2);
			nt_comp = normalize(mix(nt_comp, nt2, alpha2));
			spec_comp = mix(spec_comp, sm2, alpha2);
			cav_comp = mix(cav_comp, cv2, alpha2);
		}
	}

	// Transform retail + high-pass tangent normal into SAGE world space.
	vec3 wn_sage = normalize(T * nt_comp.x + B * nt_comp.y + vn_sage * nt_comp.z);

	// Biome classification from unlit albedo (zero hardcoded map/texture names!).
	float luma = gfx_luma(alb);
	float cmax = max(alb.r, max(alb.g, alb.b));
	float cmin = min(alb.r, min(alb.g, alb.b));
	float sat = (cmax > 0.001) ? (cmax - cmin) / cmax : 0.0;
	// Only treat truly bright neutral terrain as snow (never grey-green night dirt!).
	float snow_lo = mix(0.58, 0.80, gfx_night_factor);
	float snow_hi = mix(0.76, 0.94, gfx_night_factor);
	float is_snow = smoothstep(snow_lo, snow_hi, luma) * smoothstep(0.22, 0.07, sat);
	float is_stone = smoothstep(0.22, 0.05, sat) * smoothstep(0.18, 0.45, luma) * (1.0 - is_snow);

	// Honor the map author's dark moody ground tint on night maps (e.g. Minas Morgul dark mossy earth)
	// while keeping dark ground readable & rich and day snowfields, beaches, and sunlit meadows vibrant!
	if (gfx_night_factor > 0.25) {
		float night_mood = smoothstep(0.25, 0.85, gfx_night_factor);
		vec3 mood_tint = clamp(COLOR.rgb * 1.65 + vec3(0.16, 0.17, 0.21), vec3(0.32), vec3(0.82));
		alb = mix(alb, clamp(alb * mood_tint * 1.35, vec3(0.0), vec3(1.0)), night_mood * (1.0 - is_snow * 0.6));
	}

	// Fine high-frequency hardware-mipmapped micro-detail grain (attenuated on steep cliff faces so
	// planar XY projection never stretches or smears authored rock striations!).
	float close_w = smoothstep(440.0, 90.0, cam_dist) * gfx_enhanced_detail;
	float flat_slope = smoothstep(0.38, 0.78, vn_sage.z);
	float det_weight = close_w * flat_slope;
	vec2 det_uv = v_sage_pos.xy * 0.14;
	vec2 det_dx = dFdx(det_uv);
	vec2 det_dy = dFdy(det_uv);
	float det_layer = is_stone > 0.35 ? 0.0 : 3.0; // Layer 0: fine stone/mineral pores, Layer 3: granular earth/snow
	float h0 = 0.5;
	float det_rough_delta = 0.0;
	if (det_weight > 0.02) {
		vec3 det_nt;
		gfx_sample_detail_grain(det_uv, det_dx, det_dy, det_layer, det_nt, h0, det_rough_delta);
		float nrm_str = mix(mix(0.24, 0.36, is_stone), 0.12, is_snow) * det_weight;
		vec3 det_world = normalize(T * (det_nt.x * nrm_str) + B * (det_nt.y * nrm_str) + vn_sage * max(det_nt.z, 0.40));
		wn_sage = normalize(wn_sage + (det_world - vn_sage));
		float grain_amp = mix(mix(0.06, 0.09, is_stone), 0.03, is_snow) * det_weight;
		alb = clamp(alb * (1.0 + (h0 - 0.5) * grain_amp), vec3(0.0), vec3(1.0));
	}
	// World-locked wind-carved snowdrift waves (true world-space finite differences; zero camera-zoom/rotation drift!).
	if (is_snow > 0.10) {
		vec2 sp_d = v_sage_pos.xy * 0.042;
		float d_c = gfx_fbm2(sp_d);
		float d_x = gfx_fbm2(sp_d + vec2(0.042, 0.0));
		float d_y = gfx_fbm2(sp_d + vec2(0.0, 0.042));
		vec2 drift_g = vec2(d_x - d_c, d_y - d_c);
		wn_sage = normalize(wn_sage + vec3(-drift_g.x * 3.6 * is_snow, -drift_g.y * 3.6 * is_snow, 0.0));
	}

	// Real-time GPU footprints / hoofprints / siege wheel tracks / battle craters!
	vec3 trail_n;
	float trail_dep;
	float trail_wear;
	gfx_sample_trail(v_sage_pos.xy, trail_n, trail_dep, trail_wear);
	float ao_val = mix(0.76, 1.0, cav_comp) * mix(1.0, mix(0.94, 1.03, h0), det_weight * (1.0 - is_snow * 0.7));
	if (trail_dep > 0.005 || trail_wear > 0.005) {
		wn_sage = normalize(vec3(wn_sage.xy + trail_n.xy * 1.45, max(wn_sage.z * trail_n.z, 0.32)));
		ao_val *= (1.0 - clamp(trail_dep * mix(0.42, 0.24, is_snow), 0.0, 0.42));
		// Snow depressions get subtle natural sky-shadow tint (sculpted by directional normal, not painted blue dots!);
		// earth & grass tracks darken slightly into pressed soil.
		vec3 pit_tint = mix(vec3(0.62, 0.56, 0.48), vec3(0.82, 0.86, 0.93), is_snow);
		alb = mix(alb, alb * pit_tint, clamp(trail_dep * mix(0.55, 0.34, is_snow), 0.0, 0.55));
		alb = mix(alb, alb * vec3(0.68, 0.62, 0.54), clamp(trail_wear * 0.36 * (1.0 - is_snow * 0.94), 0.0, 0.36));
	}

	// WeatherFX integration (rain puddles, snow cover, drifting storm clouds).
	float wet_amt = wfx_enabled > 0.5 ? wfx_wet : 0.0;
	float snow_amt = wfx_enabled > 0.5 ? wfx_snow : gfx_snow_dust;
	if (wfx_enabled > 0.5 && wfx_snow > 0.01) {
		float up_s = smoothstep(0.55, 0.92, wn_sage.z);
		float sn_noise = gfx_fbm2(v_sage_pos.xy * 0.06);
		float sn_cov = clamp(wfx_snow * up_s * smoothstep(0.25, 0.75, sn_noise + wfx_snow * 0.4), 0.0, 0.85);
		alb = mix(alb, vec3(0.88, 0.91, 0.96), sn_cov);
		is_snow = max(is_snow, sn_cov);
	}
	float puddle = 0.0;
	if (wet_amt > 0.02) {
		float flat_w = smoothstep(0.85, 0.98, vn_sage.z);
		puddle = smoothstep(0.52, 0.76, gfx_fbm2(v_sage_pos.xy * 0.035)) * flat_w * wet_amt;
		alb *= mix(1.0, 0.66, wet_amt * 0.55 + puddle * 0.45);
		wn_sage = normalize(mix(wn_sage, vn_sage, puddle * 0.85));
	}

	// Retail drifting cloud shadows + map macro variation.
	vec3 cloud = texture(cloud_tex, v_pack_cloud_macro.xy).rgb;
	vec3 macro = texture(macro_tex, v_pack_cloud_macro.zw).rgb;
	vec3 env_mod = mix(vec3(1.0), clamp(cloud * macro, vec3(0.45), vec3(1.22)), 0.72);
	vec3 dark_mod = weather_relit ? clamp(vec3(1.0) - weather_terrain_dark * 0.85, vec3(0.25), vec3(1.0)) : vec3(1.0);
	alb *= env_mod * dark_mod;

	// Retail blob shadows.
	vec3 blob = blob_shadow_at(v_sage_pos.xy);
	alb *= blob;

	// Authentic matte-dielectric ground roughness: dry soil/moss/grass stay truly matte (0.88..0.96, zero plastic sheen!);
	// stone stays natural matte-satin (0.74..0.88); snow stays silky powder (0.68..0.78); rain puddles shine.
	float rough = mix(0.92, 0.78, is_stone);
	rough = mix(rough, 0.72, is_snow);
	rough = clamp(rough + det_rough_delta * 0.12 * close_w - spec_comp * 0.12, 0.62, 0.96);
	if (wet_amt > 0.02) {
		rough = mix(rough, 0.22, wet_amt * 0.70);
	}
	if (puddle > 0.05) {
		rough = mix(rough, 0.09, puddle);
	}
	// Subtle sunlit-only snow-crystal micro-glint via roughness modulation.
	if (is_snow > 0.35 && close_w > 0.05) {
		float micro_glint = pow(gfx_vnoise(v_sage_pos.xy * 6.5 + vec2(3.7, 1.9)), 8.0);
		rough = mix(rough, 0.30, clamp(micro_glint * is_snow * close_w * 0.55, 0.0, 0.45));
	}

	// Convert SAGE world normal -> Godot view space normal for native Forward+ PBR & SSAO/SSIL/SSR!
	vec3 wn_godot = normalize(vec3(wn_sage.x, wn_sage.z, -wn_sage.y));
	NORMAL = normalize((VIEW_MATRIX * vec4(wn_godot, 0.0)).xyz);
	ROUGHNESS = rough;
	METALLIC = 0.0;
	SPECULAR = mix(mix(0.22, 0.34, max(is_stone, is_snow)), 0.65, puddle);
	AO = clamp(ao_val, 0.32, 1.0);
	AO_LIGHT_AFFECT = mix(0.35, 0.58, trail_dep);

	// Local-player shroud visibility.
	float sh_vis = shroud;
	vec3 sh_tint = vec3(1.0);
	if (shroud_enabled) {
		sh_vis *= texture(shroud_tex, v_pack_shroud_local.xy).r;
		sh_tint = shroud_color;
	}

	vec3 lin_alb = gfx_srgb_to_linear(clamp(alb, 0.0, 1.0)) * sh_tint * sh_vis;
	vec3 em = vec3(0.0);

	// Selection decals & targeting radius cursor always stay crisp and glowing above shadows.
	vec3 gamma_base = clamp(alb * sh_vis, 0.0, 1.0);
	vec4 sela = sel_alpha_at(vec3(v_sage_pos.xy, 0.0), false, gamma_base);
	if (sela.a > 0.0 || any(greaterThan(sela.rgb, vec3(0.0)))) {
		lin_alb *= (1.0 - sela.a);
		em += gfx_srgb_to_linear(clamp(sela.rgb, 0.0, 1.0));
	}
	vec4 sel = sel_merge(v_sage_pos.xy);
	if (sel.a > 0.0) {
		lin_alb *= (1.0 - sel.a);
		em = mix(em, gfx_srgb_to_linear(clamp(sel.rgb, 0.0, 1.0)), sel.a);
	}
	vec4 cursor = radius_cursor_sample(v_sage_pos.xy);
	if (cursor.a > 0.0) {
		if (radius_cursor_params.y > 0.5) {
			lin_alb *= (1.0 - cursor.a);
			em = mix(em, gfx_srgb_to_linear(clamp(cursor.rgb, 0.0, 1.0)), cursor.a);
		} else {
			em += gfx_srgb_to_linear(clamp(cursor.rgb, 0.0, 1.0)) * cursor.a;
		}
	}

	ALBEDO = lin_alb;
	EMISSION = em;
}
