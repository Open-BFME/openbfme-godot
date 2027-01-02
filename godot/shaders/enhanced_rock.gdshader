// OpenBFME. GPL-3.0.
// Enhanced-mode native Godot 4.7 Forward+ PBR shader for GPU-instanced shadow-casting 3D
// ground clutter rocks & snow-capped boulders scattered across terrain slopes and transitions.
// Strictly presentation-only; hidden in Original mode (zero drift).

shader_type spatial;
render_mode cull_back;

#include "res://shaders/enhanced_pbr.gdshaderinc"
#include "res://shaders/enhanced_detail.gdshaderinc"
#include "res://shaders/weather_fx.gdshaderinc"

uniform sampler2D shroud_tex : filter_linear, repeat_disable, hint_default_white;
uniform vec2 shroud_origin = vec2(0.0);
uniform vec2 shroud_extent = vec2(1.0);
uniform vec3 shroud_color = vec3(1.0);
uniform bool shroud_enabled = false;

// 3 user varyings total (well inside Intel Arc DG2's 29-slot budget).
varying vec4 v_rock_tint;   // rgb: terrain-blended stone base (gamma), a: snow-cap weight (0..1)
varying vec3 v_world_pos;
varying vec3 v_world_nrm;

void vertex() {
	vec3 wpos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	v_world_pos = wpos;
	v_world_nrm = normalize(MODEL_NORMAL_MATRIX * NORMAL);
	v_rock_tint = INSTANCE_CUSTOM;
}

void fragment() {
	vec2 sage_xy = vec2(v_world_pos.x, -v_world_pos.z);
	vec2 sh_uv = (sage_xy - shroud_origin) / max(shroud_extent, vec2(1.0));
	float sh_vis = 1.0;
	vec3 sh_tint = vec3(1.0);
	if (shroud_enabled) {
		sh_vis = texture(shroud_tex, sh_uv).r;
		if (sh_vis <= 0.02) {
			discard;
		}
		sh_tint = shroud_color;
	}

	// Procedural chiseled stone grain & crevices (zero extra samplers!).
	float n_macro = gfx_fbm2(v_world_pos.xz * 0.28 + vec2(v_world_pos.y * 0.22));
	float n_fine = gfx_vnoise(v_world_pos.xz * 1.45 + vec2(v_world_pos.y * 1.15));
	float grain = n_macro * 0.65 + n_fine * 0.35;

	vec3 wn = normalize(v_world_nrm);
	vec3 stone_col = v_rock_tint.rgb * mix(0.78, 1.15, grain);

	// Subtle earthy dust on lower underside where rock meets ground (suppressed on snow).
	float moss = smoothstep(0.18, -0.20, wn.y) * (1.0 - v_rock_tint.a * 0.9);
	stone_col = mix(stone_col, stone_col * vec3(0.80, 0.84, 0.72), moss * 0.32);

	// Natural snow cap resting on top facets on snowy biomes or during snowfall!
	float snow_amt = max(v_rock_tint.a, max(wfx_snow, gfx_snow_dust));
	float snow_mask = smoothstep(0.42, 0.76, wn.y + (n_macro - 0.5) * 0.38) * smoothstep(0.08, 0.55, snow_amt);
	vec3 col = mix(stone_col, vec3(0.90, 0.93, 0.98), snow_mask * 0.92);

	// Hardware-mipmapped fine granite micro-detail grain + RNM normal blending!
	vec2 r_uv = (v_world_pos.xz + vec2(v_world_pos.y * 0.7)) * 0.18;
	vec3 det_nt; float det_h; float det_rd;
	gfx_sample_detail_grain(r_uv, dFdx(r_uv), dFdy(r_uv), 0.0, det_nt, det_h, det_rd);
	vec3 vn_base = normalize((VIEW_MATRIX * vec4(wn, 0.0)).xyz);
	mat3 r_tbn = gfx_cotangent_frame(vn_base, VERTEX, r_uv);
	vec3 det_vn = normalize(r_tbn * normalize(vec3(det_nt.xy * mix(0.36, 0.14, snow_mask), max(det_nt.z, 0.40))));
	NORMAL = gfx_cotangent_bump(VERTEX, det_vn, grain, mix(0.24, 0.10, snow_mask));
	ALBEDO = gfx_srgb_to_linear(clamp(col * mix(0.95, 1.05, det_h), 0.0, 1.0)) * sh_tint * sh_vis;
	ROUGHNESS = clamp(mix(mix(0.86, 0.72, n_fine), 0.66, snow_mask) + det_rd * 0.10, 0.50, 0.96);
	METALLIC = 0.0;
	SPECULAR = mix(0.32, 0.42, snow_mask);
	AO = mix(0.74, 1.0, smoothstep(0.18, 0.72, grain));
	AO_LIGHT_AFFECT = 0.40;
}
