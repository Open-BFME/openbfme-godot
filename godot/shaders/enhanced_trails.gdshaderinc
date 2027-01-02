// OpenBFME. GPL-3.0.
// Rolling camera-centered world-space deformation & wear map (footprints, hoofprints,
// siege wheel tracks, battle craters, grass trampling). Strictly presentation-only;
// zero varyings; kept separate from enhanced_pbr.gdshaderinc so W3D shaders stay
// within Metal16's per-stage sampler ceiling.

global uniform sampler2D gfx_trail_tex : filter_linear, repeat_disable, hint_default_black;
global uniform vec4 gfx_trail_rect; // SAGE (origin.x, origin.y, size.x, size.y); z <= 0 = off

// Sample the rolling world-space footprint / track / crater / trample trail buffer (SAGE xy).
void gfx_sample_trail(vec2 sage_xy, out vec3 normal_sage, out float depth_val, out float wear_val) {
	normal_sage = vec3(0.0, 0.0, 1.0);
	depth_val = 0.0;
	wear_val = 0.0;
	if (gfx_trail_rect.z <= 1.0 || gfx_trail_rect.w <= 1.0) {
		return;
	}
	vec2 uv = (sage_xy - gfx_trail_rect.xy) / gfx_trail_rect.zw;
	vec2 edge = min(uv, 1.0 - uv);
	float fade = smoothstep(0.0, 0.16, min(edge.x, edge.y));
	if (fade <= 0.001) {
		return;
	}
	vec2 texel = 1.0 / vec2(textureSize(gfx_trail_tex, 0));
	vec4 c = texture(gfx_trail_tex, uv);
	float hL = texture(gfx_trail_tex, uv - vec2(texel.x, 0.0)).r;
	float hR = texture(gfx_trail_tex, uv + vec2(texel.x, 0.0)).r;
	float hD = texture(gfx_trail_tex, uv - vec2(0.0, texel.y)).r;
	float hU = texture(gfx_trail_tex, uv + vec2(0.0, texel.y)).r;
	depth_val = c.r * fade;
	wear_val = c.g * fade;
	float scale = 2.6 * fade;
	normal_sage = normalize(vec3((hR - hL) * scale, (hU - hD) * scale, 1.0));
}
