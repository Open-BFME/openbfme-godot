// Enhanced Cloud Break. Sparse world-space ribbons face the viewer.
// Only the shafts shade pixels. Their roots stay fixed as the camera pans.
shader_type spatial;
render_mode unshaded, blend_add, depth_draw_never, cull_disabled, shadows_disabled, fog_disabled, world_vertex_coords;
uniform sampler2D depth_tex : hint_depth_texture, filter_nearest;
global uniform sampler2D wfx_noise_tex : filter_linear_mipmap, repeat_enable;
#include "res://shaders/weather_noise.gdshaderinc"
#include "res://shaders/cloud_break.gdshaderinc"

varying float brightness;
varying float seed;

void vertex() {
	vec3 focus = MODEL_MATRIX[3].xyz;
	vec2 grid = vec2(float(INSTANCE_ID % 15), float(INSTANCE_ID / 15)) - 7.0;
	vec2 cell = floor(focus.xz / 490.0) + grid;
	vec3 hash = fract(vec3(cell.xyx) * vec3(0.1031, 0.1030, 0.0973));
	hash += dot(hash, hash.yzx + 33.33);
	vec3 rnd = fract((hash.xxy + hash.yzz) * hash.zyx);
	seed = rnd.z;
	float age = sunbeam_clock.x;
	vec2 root = (cell + 0.1 + 0.8 * rnd.xy) * 490.0 + vec2(40.0, 16.0) * sin(age * 0.19 + seed * 6.28);
	float delay = sunbeam_delay(vec2(root.x, -root.y));
	float opening = wfx_opening(vec3(root.x, -root.y, focus.y), age);
	float strength = smoothstep(0.0, 3.0, age - delay) * (1.0 - smoothstep(0.0, 3.0, sunbeam_clock.y - delay));
	float edge = 1.0 - smoothstep(2500.0, 3200.0, length(root - focus.xz));
	brightness = sunbeam_clock.z * strength * edge * (0.34 + 0.66 * opening) * (0.5 + 0.5 * seed);
	vec3 base = vec3(root.x, focus.y, root.y);
	vec3 axis = vec3(-0.38, 1.0, -0.23);
	vec3 across = normalize(cross(axis, INV_VIEW_MATRIX[2].xyz));
	float height = mix(-160.0, 1750.0, 1.0 - UV.y);
	float width = mix(130.0, 315.0, rnd.x) * (1.0 - height * 0.00026);
	VERTEX = base + axis * height + across * ((UV.x - 0.5) * width);
	if (brightness < 0.001) { VERTEX = base; }
}

void fragment() {
	float x = UV.x;
	float core = 1.0 - smoothstep(0.0, 0.49, abs(x - 0.5));
	float thin = 1.0 - smoothstep(0.0, 0.055, abs(x - 0.18 - seed * 0.58));
	float bands = core * (0.73 + 0.17 * sin(43.0 * x + seed * 17.0)) + 0.32 * thin;
	float depth = texture(depth_tex, SCREEN_UV).r;
	vec4 view = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, depth, 1.0);
	float soft = smoothstep(0.0, 65.0, VERTEX.z - view.z / max(view.w, 0.00001));
	float ends = smoothstep(0.0, 0.25, UV.y) * smoothstep(0.0, 0.08, 1.0 - UV.y);
	ALBEDO = vec3(1.0, 0.86, 0.57);
	ALPHA = brightness * bands * ends * soft * smoothstep(40.0, 280.0, -VERTEX.z) * 0.28;
}
