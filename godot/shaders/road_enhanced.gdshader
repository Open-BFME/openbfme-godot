// OpenBFME. GPL-3.0.
// Enhanced-mode PBR road strip shader harmonized with terrain_enhanced.gdshader and
// GodotGammaComposite's transparent pass (output_gamma == 1.0 -> encodes final PBR color to
// sRGB so GammaComposite's post-transparent decode matches opaque PBR terrain seamlessly).

shader_type spatial;
render_mode ambient_light_disabled, fog_disabled, blend_mix, depth_draw_never, cull_disabled;

#include "res://shaders/enhanced_pbr.gdshaderinc"
#include "res://shaders/weather_fx.gdshaderinc"

uniform sampler2D road_tex : filter_linear_mipmap_anisotropic, repeat_enable, hint_default_white;
uniform sampler2D road_normal_tex : filter_linear_mipmap_anisotropic, repeat_enable, hint_default_black;
uniform sampler2D cloud_tex : filter_linear_mipmap, repeat_enable, hint_default_white;
uniform sampler2D macro_tex : filter_linear_mipmap, repeat_enable, hint_default_white;
uniform vec2 cloud_scale = vec2(0.0015151515);
uniform vec2 cloud_offset_per_second = vec2(-0.012, -0.018);
uniform bool macro_stretched = false;
uniform vec2 map_size = vec2(1.0);
uniform float map_border_width = 0.0;
uniform float map_cell_size = 10.0;
uniform sampler2D shroud_tex : filter_linear, repeat_disable, hint_default_white;
uniform vec2 shroud_origin = vec2(0.0);
uniform vec2 shroud_extent = vec2(1.0);
uniform vec3 shroud_color = vec3(1.0);
uniform bool shroud_enabled = false;
uniform float output_gamma = 2.2;

varying vec4 v_pack_cm;     // xy: cloud UV, zw: macro UV
varying vec4 v_pack_shroud; // xy: shroud UV, z: shroud_vis scratch, w: unused
varying vec3 v_albedo_lin;  // linear base albedo passed cleanly to light()

vec3 road_encode(vec3 lin) {
	return output_gamma == 1.0 ? gfx_linear_to_srgb(lin) : max(lin, vec3(0.0));
}

void vertex() {
	vec3 world = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	vec3 sp = vec3(world.x, -world.z, world.y);
	vec2 cloud = sp.xy * cloud_scale + fract(TIME * cloud_offset_per_second);
	vec2 macro_tiled = vec2(sp.x, -sp.y) / (66.0 * map_cell_size);
	vec2 macro_stretch = (sp.xy + vec2(map_border_width)) * vec2(1.0 / map_size.x, -1.0 / map_size.y);
	v_pack_cm = vec4(cloud, macro_stretched ? macro_stretch : macro_tiled);
	v_pack_shroud = vec4((sp.xy - shroud_origin) / shroud_extent, 1.0, 0.0);
}

void fragment() {
	vec4 base = texture(road_tex, UV);
	vec4 nm = texture(road_normal_tex, UV);
	vec3 cloud = texture(cloud_tex, v_pack_cm.xy).rgb;
	vec3 macro = texture(macro_tex, v_pack_cm.zw).rgb;
	vec3 env_mod = mix(vec3(1.0), clamp(cloud * macro, vec3(0.45), vec3(1.25)), 0.68);
	vec3 alb_gamma = base.rgb * env_mod;

	float sh_vis = 1.0;
	vec3 sh_tint = vec3(1.0);
	if (shroud_enabled) {
		sh_vis = texture(shroud_tex, v_pack_shroud.xy).r;
		sh_tint = shroud_color;
	}
	vec3 rn_sage = normalize(2.0 * nm.rgb - 1.0);
	vec3 wn_godot = normalize(vec3(rn_sage.x, rn_sage.z, -rn_sage.y));
	vec3 vn = normalize((VIEW_MATRIX * vec4(wn_godot, 0.0)).xyz);

	float wet_amt = wfx_enabled > 0.5 ? wfx_wet : 0.0;
	float snow_amt = wfx_enabled > 0.5 ? wfx_snow : gfx_snow_dust;
	float luma = gfx_luma(alb_gamma);
	float cav_ao = mix(0.58, 1.0, smoothstep(0.08, 0.42, luma));
	float rough = gfx_terrain_roughness(alb_gamma, nm.a, wet_amt, snow_amt, 0.0);

	vec3 alb_lin = gfx_srgb_to_linear(clamp(alb_gamma, 0.0, 1.0)) * sh_tint * sh_vis;
	// Hemisphere sky ambient matching terrain_enhanced.gdshader's ProceduralSkyMaterial IBL!
	float amb_energy = mix(0.62, 0.36, gfx_night_factor);
	vec3 sky_amb = gfx_sample_sky_hemi(wn_godot) * amb_energy * cav_ao;

	v_albedo_lin = alb_lin * cav_ao;
	NORMAL = vn;
	ROUGHNESS = rough;
	METALLIC = 0.0;
	SPECULAR = 0.42;
	EMISSION = road_encode(alb_lin * sky_amb);
	ALBEDO = vec3(1.0);
	ALPHA = base.a * COLOR.a;
}

void light() {
	vec3 contrib = vec3(0.0);
	if (LIGHT_IS_DIRECTIONAL) {
		float ndl = max(dot(NORMAL, LIGHT), 0.0);
		vec3 diff = v_albedo_lin * (1.0 / 3.14159265) * LIGHT_COLOR * (ndl * ATTENUATION);
		vec3 spec = gfx_pbr_sun_spec(NORMAL, VIEW, LIGHT, v_albedo_lin, ROUGHNESS, 0.0, LIGHT_COLOR, ATTENUATION);
		contrib = diff + spec;
	} else {
		contrib = gfx_pbr_local_light(NORMAL, VIEW, LIGHT, v_albedo_lin, ROUGHNESS, 0.0, LIGHT_COLOR, ATTENUATION);
	}
	// When output_gamma == 1.0 (GammaComposite), blend linear contribution smoothly in gamma buffer.
	if (output_gamma == 1.0) {
		SPECULAR_LIGHT += gfx_linear_to_srgb(contrib) * 0.85;
	} else {
		SPECULAR_LIGHT += contrib;
	}
}
