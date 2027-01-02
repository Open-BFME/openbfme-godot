// OpenBFME. GPL-3.0.
// Enhanced-mode native Godot 4.7 Forward+ PBR GPU-instanced 3D wind-swaying grass,
// shoreline reeds, and winter snow tufts with real-time army trampling (gfx_trail_tex),
// native ProceduralSkyMaterial IBL, SSAO/SSIL/VolumetricFog, backlit subsurface scattering,
// directional shadows, clustered OmniLight3D lighting, and local-player shroud masking.
// Strictly presentation-only; hidden in Original mode (zero drift).

shader_type spatial;
render_mode cull_disabled;

#include "res://shaders/enhanced_pbr.gdshaderinc"
#include "res://shaders/enhanced_trails.gdshaderinc"
#include "res://shaders/weather_fx.gdshaderinc"

uniform sampler2D shroud_tex : filter_linear, repeat_disable, hint_default_white;
uniform vec2 shroud_origin = vec2(0.0);
uniform vec2 shroud_extent = vec2(1.0);
uniform vec3 shroud_color = vec3(1.0);
uniform bool shroud_enabled = false;
uniform vec3 ambient_tint = vec3(0.32, 0.34, 0.38);

// Only 2 user varyings (well inside Intel Arc DG2's 29-slot budget).
varying vec4 v_tint_height;  // rgb: terrain-matched base color (gamma), a: 0 at root .. 1 at blade tip
varying vec4 v_world_shroud; // xy: shroud UV, z: tuft kind (0 grass, 0.55 snow tuft, 1.0 reed), w: trample amount

void vertex() {
	vec3 inst_origin = (MODEL_MATRIX * vec4(0.0, 0.0, 0.0, 1.0)).xyz;
	vec2 sage_xy = vec2(inst_origin.x, -inst_origin.z);
	float h = clamp(UV.y, 0.0, 1.0);
	float bend_w = h * h;

	// Real-time wind waves driven by TIME + weather gust intensity.
	float gust = 1.0 + 0.9 * wfx_wet + 0.65 * wfx_snow;
	float phase = TIME * (1.85 + 0.9 * wfx_wet) + inst_origin.x * 0.045 + inst_origin.z * 0.038;
	float wave = sin(phase) * 0.65 + sin(phase * 2.13 + inst_origin.z * 0.09) * 0.35;
	vec3 disp_world = vec3(wave * 1.55 * gust, -abs(wave) * 0.25 * gust, cos(phase * 0.87) * 1.05 * gust) * bend_w;

	// Real-time army trampling from gfx_trail_tex.
	vec3 tr_nrm;
	float tr_depth;
	float tr_wear;
	gfx_sample_trail(sage_xy, tr_nrm, tr_depth, tr_wear);
	if (tr_depth > 0.02) {
		float trample = clamp(tr_depth * 2.3, 0.0, 0.92);
		vec2 push = normalize(tr_nrm.xy + vec2(0.001, 0.001)) * (trample * 4.5 * h);
		disp_world.x += push.x;
		disp_world.z -= push.y;
		VERTEX.y *= (1.0 - trample * 0.78);
	}

	VERTEX += inverse(mat3(MODEL_MATRIX)) * disp_world;

	// Blend blade normal softly toward world-up so grass carpets merge naturally into terrain lighting.
	NORMAL = normalize(mix(vec3(0.0, 1.0, 0.0), NORMAL, 0.32));

	vec3 wpos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	v_tint_height = vec4(INSTANCE_CUSTOM.rgb, h);
	v_world_shroud = vec4(
		(vec2(wpos.x, -wpos.z) - shroud_origin) / max(shroud_extent, vec2(1.0)),
		INSTANCE_CUSTOM.a,
		clamp(tr_depth * 1.6, 0.0, 1.0)
	);
}

void fragment() {
	// Geometry blades already taper smoothly from root to tip (no razor-edge alpha-test discard shimmer!).
	float h = v_tint_height.a;

	vec3 base = v_tint_height.rgb;
	float kind = v_world_shroud.z;
	vec3 winter_sedge = vec3(0.76, 0.69, 0.56);
	vec3 reed_col = vec3(0.54, 0.58, 0.36);
	vec3 biome_base = mix(base, mix(winter_sedge, base * 0.45 + winter_sedge * 0.55, 0.45), smoothstep(0.32, 0.68, kind));
	biome_base = mix(biome_base, reed_col, smoothstep(0.75, 0.98, kind));

	// Harmonized root color merges seamlessly with underlying terrain (eliminates dark stubble noise).
	vec3 root_col = biome_base * mix(0.86, 0.90, kind);
	vec3 tip_col = mix(
		biome_base * vec3(1.16, 1.22, 0.92),
		mix(vec3(0.88, 0.84, 0.74), vec3(0.78, 0.74, 0.50), smoothstep(0.70, 0.96, kind)),
		smoothstep(0.35, 0.80, kind)
	);
	vec3 col = mix(root_col, tip_col, pow(h, 0.68));
	float frost = clamp(max(wfx_snow, gfx_snow_dust) * smoothstep(0.28, 0.92, h), 0.0, 0.82);
	col = mix(col, vec3(0.92, 0.94, 0.98), frost * 0.65);
	col *= (1.0 - 0.16 * v_world_shroud.w);

	float sh_vis = 1.0;
	vec3 sh_tint = vec3(1.0);
	if (shroud_enabled) {
		sh_vis = texture(shroud_tex, v_world_shroud.xy).r;
		if (sh_vis <= 0.02) {
			discard;
		}
		sh_tint = shroud_color;
	}

	vec3 lin = gfx_srgb_to_linear(clamp(col, 0.0, 1.0)) * sh_tint * sh_vis;
	ALBEDO = lin;
	ROUGHNESS = mix(0.86, 0.66, h);
	METALLIC = 0.0;
	SPECULAR = 0.22;
	AO = mix(0.84, 1.0, smoothstep(0.0, 0.55, h));
	AO_LIGHT_AFFECT = 0.25;
	BACKLIGHT = lin * vec3(0.62, 0.68, 0.34) * (h * 0.72 * (1.0 - 0.75 * gfx_night_factor));
}
