// OpenBFME. GPL-3.0.
//
// River ribbon: port of the RotWK 2.01 riverwater.fxo technique Default_M pixel shader (D3DX9 listing in
// the spec author's maps-scratch/fxo/riverwater.fx.clean.txt, ps_2_0):
//   river  = texture(RiverSampler, uv0)       sparkle = texture(SparklesSampler, uv0)
//   noise  = texture(NoiseSampler, world.xy/16 + UVScrollPerSecond*Time)
//   edge   = texture(OpacitySampler, uv1)     (the "alpha edge" texture)
//   rgb    = vtx.rgb*river.rgb + edge.rgb + sparkle.rgb*noise.rgb
//   a      = river.a * vtx.a * edge.a * Opacity.w;  rgb *= shroud
// blended SRCALPHA / INVSRCALPHA, or SRCALPHA / ONE for a river the map marks additive: GodotMapTerrain gives those a
// copy of this shader with blend_add in place of blend_mix.
// Space: mesh in Godot's frame (x, z, -y); world.xy = (G.x, -G.z).
//
// The strip and its UVs are drawRiverWater's (WaterGeometry::buildRiverStrip): UV = (u1, v), UV2 = (u2, v), the vertex
// colour WaterGeometry::riverVertexColour. v scrolls by VOrigin = Time * the river's UV speed, so the texture moves from the
// first cross-section towards the last, and wobbles by sin(2 pi v - 3 VOrigin) / 22.
shader_type spatial;
render_mode unshaded, blend_mix, depth_draw_never, cull_disabled;

#include "res://shaders/enhanced_pbr.gdshaderinc"

uniform sampler2D river_tex : filter_linear_mipmap, repeat_enable, hint_default_white;
uniform sampler2D sparkle_tex : filter_linear_mipmap, repeat_enable, hint_default_black;
uniform sampler2D noise_tex : filter_linear_mipmap, repeat_enable, hint_default_white;
uniform sampler2D edge_tex : filter_linear_mipmap, repeat_enable, hint_default_white;
uniform vec2 uv_scroll_per_second = vec2(0.0, 0.0);
uniform float opacity = 1.0;
uniform float shroud = 1.0;
uniform float output_gamma = 2.2;

varying vec2 v_noise_uv;
varying vec2 v_river_uv;     // (u1, v) scrolled and wobbled
varying vec2 v_edge_uv;      // (u2, v)
// lane ZOOM-1: the local player's shroud (GameWorld::refresh_shroud sets these on the terrain and on this layer): ZH WaterRenderObjClass modulates its
// water with the shroud texture in a second pass / stage (W3DWater.cpp, the ST_SHROUD_TEXTURE passes); the border level outside the map is black
uniform sampler2D shroud_tex : filter_linear, repeat_disable, hint_default_white;
uniform vec2 shroud_origin = vec2(0.0);
uniform vec2 shroud_extent = vec2(1.0);
uniform vec3 shroud_color = vec3(1.0);
uniform bool shroud_enabled = false;
varying vec2 v_shroud_uv;

void vertex() {
	vec2 world_xy = vec2(VERTEX.x, -VERTEX.z);
	v_noise_uv = world_xy * 0.0625 + TIME * uv_scroll_per_second;
	float origin = TIME * uv_scroll_per_second.y;
	float v = UV.y + sin(6.28318531 * UV.y - 3.0 * origin) / 22.0 - origin;
	v_river_uv = vec2(UV.x, v);
	v_edge_uv = vec2(UV2.x, v);
	vec3 shroud_world = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	v_shroud_uv = (vec2(shroud_world.x, -shroud_world.z) - shroud_origin) / shroud_extent;
}

// lane RENDER-4: the hand-over to Godot. output_gamma 1.0: the gamma-space value itself (the transparent pass composites in gamma space,
// GodotGammaComposite.h). Any other value: the exact sRGB decode, the inverse of the output encode Godot applies, so the display shows the
// retail byte. The former pow(x, 2.2) did not invert that curve and darkened the dark end of every lit pixel (retail 0.1 displayed 0.073).
vec3 retail_output(vec3 c) {
	c = max(c, vec3(0.0));
	if (output_gamma == 1.0) {
		return c;
	}
	return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}

void fragment() {
	vec4 river = texture(river_tex, v_river_uv);
	vec3 sparkle = texture(sparkle_tex, v_river_uv).rgb;
	vec3 noise = texture(noise_tex, v_noise_uv).rgb;
	vec4 edge = texture(edge_tex, v_edge_uv);
	vec3 rgb = COLOR.rgb * river.rgb + edge.rgb + sparkle * noise;
	if (gfx_enhanced > 0.5) {
		// Enhanced-only: crisp sun sparkle & subtle Fresnel sky sheen along flowing rivers.
		float shimmer = pow(clamp(gfx_luma(sparkle * noise), 0.0, 1.0), 1.6);
		rgb += (sparkle * noise * 0.65 + gfx_sun_color * (shimmer * 0.55)) * gfx_enhanced_detail;
	}
	rgb *= shroud;
	if (shroud_enabled) {
		rgb = rgb * shroud_color * texture(shroud_tex, v_shroud_uv).r; // lane ZOOM-1
	}
	ALBEDO = retail_output(rgb);
	ALPHA = clamp(river.a * COLOR.a * edge.a * opacity, 0.0, 1.0);
}
