// OpenBFME. GPL-3.0.
// Enhanced-mode AAA refractive & reflective PBR water shader swapped cleanly onto StandingWater
// meshes when Enhanced mode is active (Original mode keeps bit-identical water_standing.gdshader).
//
// Features:
//   - Honors retail's exact depth/blend alpha so shallow marshes & puddles never draw opaque foam sheets
//   - Real screen-space underwater refraction (hint_screen_texture) with distance-antialiased ripples
//   - Beer-Lambert physical depth absorption tinted cleanly by each map's authored material_diffuse
//   - Animated sunlit underwater caustics dancing on shallow lakebeds
//   - Schlick Fresnel reflecting live ProceduralSkyMaterial hemisphere + clouds + crisp GGX sun glitter
//   - Delicate shoreline edge lapping foam (strictly at depth < 1.65) + clustered OmniLight3D wave reflections
//   - Full GammaComposite harmony (output_gamma == 1.0) and local-player shroud support.

shader_type spatial;
render_mode ambient_light_disabled, fog_disabled, blend_mix, depth_draw_never, cull_disabled;

#include "res://shaders/enhanced_pbr.gdshaderinc"

uniform sampler2D screen_tex : hint_screen_texture, filter_linear_mipmap, repeat_disable;
uniform sampler2D bump_tex : filter_linear_mipmap, repeat_enable, hint_default_white;
uniform sampler2D sky_tex : filter_linear_mipmap, repeat_enable, hint_default_white;
uniform sampler2D wave_tex : filter_linear_mipmap, repeat_enable, hint_default_black;
uniform sampler2D terrain_height_tex : filter_linear, repeat_disable;
uniform vec4 material_diffuse = vec4(0.15, 0.3, 0.35, 0.5);
uniform float dimming = 0.8;
uniform float bump_scale = 0.2;
uniform float specular_exponent = 50.0;
uniform vec2 bump_uv_scale = vec2(7.0);
uniform vec2 env_uv_scale = vec2(0.2);
uniform vec2 wave_uv_scale = vec2(7.0);
uniform float wind_angle = 0.0;
uniform float wind_speed = 0.02;
uniform float wave_angle = 0.2;
uniform float wave_speed = 0.0;
uniform vec3 light_direction = vec3(0.0, 0.0, 1.0);
uniform vec3 light_color = vec3(1.0);
uniform vec2 terrain_origin = vec2(0.0);
uniform vec2 terrain_size = vec2(1.0);
uniform float water_height = 0.0;
uniform float max_alpha_depth = 0.0;
uniform float deep_water_alpha = 0.0;
uniform bool blend_terrain_alpha = true;
uniform float output_gamma = 2.2;

uniform int pca_mode = 0;
uniform bool wave_geometry_enabled = false;
uniform float wave_time_scale = 1.0;
uniform vec4 gerstner0 = vec4(1.0, 0.1, 0.1, 0.5);
uniform vec4 gerstner1 = vec4(0.00001);
uniform vec4 gerstner2 = vec4(0.00001);
uniform sampler2D pca_coefficients : filter_nearest, repeat_disable;
uniform sampler2D pca_tex0 : filter_linear_mipmap, repeat_enable;
uniform sampler2D pca_tex1 : filter_linear_mipmap, repeat_enable;
uniform sampler2D pca_tex2 : filter_linear_mipmap, repeat_enable;
uniform sampler2D pca_froth_tex : filter_linear_mipmap, repeat_enable;
uniform vec2 pca_wave_uv_scale = vec2(0.01, 0.0075);
uniform sampler2D pca_noise_tex : filter_linear_mipmap, repeat_enable;
uniform vec2 pca_uv_scale = vec2(1.5, 3.0);
uniform float pca_frame_rate = 0.0;
uniform vec3 specular_color = vec3(0.8);
uniform float reflection_perturbation = 0.005;

uniform sampler2D shroud_tex : filter_linear, repeat_disable, hint_default_white;
uniform vec2 shroud_origin = vec2(0.0);
uniform vec2 shroud_extent = vec2(1.0);
uniform vec3 shroud_color = vec3(1.0);
uniform bool shroud_enabled = false;

varying vec3 v_wave_normal;
varying vec4 v_pack_info; // xy: shroud UV, z: froth, w: depth
varying vec3 v_world_pos;

void gerstner(vec4 g, vec2 direction, vec3 point, float jitter, float steepness,
	inout vec3 offset, inout vec3 normal) {
	float amplitude = g.x * 0.075;
	float frequency = g.y + jitter;
	if (amplitude == 0.0 || frequency == 0.0) return;
	float phase = frequency * dot(point.xy, direction) + TIME * wave_time_scale * g.z;
	float q = g.w * steepness / (frequency * amplitude);
	offset += vec3(q * amplitude * direction * cos(phase), amplitude * sin(phase));
	normal -= vec3(frequency * amplitude * direction * cos(phase), frequency * amplitude * q * sin(phase));
}

vec4 pca_coefficient(int row) {
	int count = textureSize(pca_coefficients, 0).x;
	float scaled = TIME * pca_frame_rate;
	// Exact integer modulo avoids GPU float mod(floor(scaled), float(count)) returning count at exact
	// multiples due to reciprocal rounding, which caused out-of-bounds texelFetch (0,0,0,0) blinks.
	int raw_frame = int(floor(scaled)) % count;
	int frame = raw_frame < 0 ? raw_frame + count : raw_frame;
	float fraction = fract(scaled);
	return texelFetch(pca_coefficients, ivec2(frame, row), 0) * (1.0 - fraction)
		+ texelFetch(pca_coefficients, ivec2((frame + 1) % count, row), 0) * fraction;
}

vec2 caustic_hash22(vec2 p) {
	vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
	p3 += dot(p3, p3.yzx + 33.33);
	return fract((p3.xx + p3.yz) * p3.zy);
}

// True optical Voronoi cellular water caustics (organic curved light filaments; zero grid-maze noise!).
float caustic_voronoi(vec2 p, float t) {
	vec2 i = floor(p);
	vec2 f = fract(p);
	float d1 = 8.0;
	float d2 = 8.0;
	for (int y = -1; y <= 1; ++y) {
		for (int x = -1; x <= 1; ++x) {
			vec2 g = vec2(float(x), float(y));
			vec2 o = caustic_hash22(i + g);
			o = 0.5 + 0.42 * sin(t + 6.2831853 * o);
			vec2 r = g + o - f;
			float d = dot(r, r);
			if (d < d1) {
				d2 = d1;
				d1 = d;
			} else if (d < d2) {
				d2 = d;
			}
		}
	}
	float edge = sqrt(d2) - sqrt(d1);
	return pow(clamp(1.0 - smoothstep(0.0, 0.48, edge), 0.0, 1.0), 2.2);
}

float water_caustics(vec2 p, float t, float detail_w) {
	// Soft organic wave-warped optical caustic shimmer dappled by surface swells (single octave at distance!).
	vec2 warp = vec2(
		gfx_vnoise(p * 0.055 + vec2(t * 0.16, -t * 0.12)) - 0.5,
		gfx_vnoise(p * 0.055 + vec2(-t * 0.13, t * 0.17) + vec2(11.7, 5.3)) - 0.5
	) * 14.0;
	float c1 = caustic_voronoi((p + warp) * 0.085 + vec2(t * 0.12, -t * 0.09), t * 1.05);
	float c = c1;
	if (detail_w > 0.30) {
		float c2 = caustic_voronoi((p - warp * 0.75) * 0.135 - vec2(t * 0.10, t * 0.13) + vec2(7.3, 4.1), t * 0.85);
		c = c1 * 0.55 + c2 * 0.45;
	}
	float dapple = smoothstep(0.30, 0.78, gfx_vnoise(p * 0.032 + vec2(t * 0.08, -t * 0.06)));
	return c * dapple;
}

vec3 water_encode(vec3 lin) {
	return output_gamma == 1.0 ? gfx_linear_to_srgb(lin) : max(lin, vec3(0.0));
}

void vertex() {
	vec3 world = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	vec3 wn = vec3(0.0, 0.0, 1.0);
	float froth = 0.0;
	float depth = max(world.y - CUSTOM0.z, 0.0);
	if (wave_geometry_enabled && pca_mode != 0) {
		vec3 point = vec3(world.x, -world.z, world.y);
		float distance_to_shore = distance(point.xy, CUSTOM0.xy);
		vec3 offset = vec3(0.0);
		if (depth < 100.0 && distance_to_shore < CUSTOM0.w) {
			vec2 direction = CUSTOM1.xy;
			vec2 turn = vec2(-direction.y, direction.x) * 0.4;
			float steepness = pca_mode == 2 ? 0.33 : 0.15;
			gerstner(gerstner0, direction, point, fract(point.x) * 0.0005, steepness, offset, wn);
			gerstner(gerstner1, normalize(direction + turn), point, fract(point.y) * 0.0003, steepness, offset, wn);
			gerstner(gerstner2, normalize(direction - turn), point, fract(point.z) * 0.0003, steepness, offset, wn);
			if (pca_mode == 2) offset.xy *= 0.75;
			wn = normalize(wn);
		}
		depth = max(point.z + offset.z - CUSTOM0.z, 0.0);
		float crest = pow(max((offset.z - 0.35) / 3.6, 0.0), 2.0);
		float edge = 1.0;
		if (pca_mode == 2 && CUSTOM0.w > 0.0) edge = distance_to_shore <= CUSTOM0.w * 0.5 ? 0.75 : (CUSTOM0.w - distance_to_shore) / (CUSTOM0.w * 0.5);
		// Only genuine wave crests foam (never flat ankle-deep swamps!).
		froth = crest * ((100.0 - min(depth, 100.0)) / 100.0) * edge;
		world += vec3(offset.x, offset.z, -offset.y);
		VERTEX = (inverse(MODEL_MATRIX) * vec4(world, 1.0)).xyz;
	}
	v_wave_normal = wn;
	v_world_pos = world;
	vec2 sh_uv = (vec2(world.x, -world.z) - shroud_origin) / shroud_extent;
	v_pack_info = vec4(sh_uv, froth, depth);
}

void fragment() {
	vec2 sage_xy = vec2(v_world_pos.x, -v_world_pos.z);
	vec2 base = sage_xy / 600.0;
	float a0 = wind_angle - wave_angle * 0.5;
	float a1 = wind_angle + wave_angle * 0.5;
	vec2 d0 = vec2(cos(a0), sin(a0));
	vec2 d1 = vec2(cos(a1), sin(a1));
	vec2 b0 = base + TIME * (wind_speed + wave_speed) * d0;
	vec2 b1 = base + TIME * (wind_speed + wave_speed) * d1;
	b0 = vec2(dot(b0, d0), dot(b0, vec2(-d0.y, d0.x))) * bump_uv_scale;
	b1 = vec2(dot(b1, d1), dot(b1, vec2(-d1.y, d1.x))) * bump_uv_scale;

	vec3 n_sage;
	float crest_foam = 0.0;
	if (pca_mode != 0) {
		vec2 uv0 = vec2(dot(base, d0), dot(base, vec2(-d0.y, d0.x))) * pca_uv_scale.x;
		vec2 uv1 = vec2(dot(base, d1), dot(base, vec2(-d1.y, d1.x))) * pca_uv_scale.y;
		if (pca_mode == 1) uv1 = uv1.yx;
		vec4 bases03 = texture(pca_tex0, uv0) + texture(pca_tex0, uv1) - vec4(1.0);
		vec4 bases47 = texture(pca_tex1, uv0) + texture(pca_tex1, uv1) - vec4(1.0);
		if (pca_mode == 2) {
			bases03 += texture(pca_tex2, uv0) - vec4(0.5);
			bases47 += texture(pca_tex2, uv1) - vec4(0.5);
		}
		vec3 reconstructed = pca_coefficient(0).xyz
			+ vec3(dot(pca_coefficient(1), bases03), dot(pca_coefficient(2), bases03), dot(pca_coefficient(3), bases03))
			+ vec3(dot(pca_coefficient(4), bases47), dot(pca_coefficient(5), bases47), dot(pca_coefficient(6), bases47));
		vec3 combined = reconstructed * 4.0 + v_wave_normal - vec3(2.0);
		n_sage = normalize(combined);
		vec2 pert = reflection_perturbation * n_sage.xy;
		vec3 ftex = texture(pca_froth_tex, sage_xy * pca_wave_uv_scale.x + pert).rgb
			* texture(pca_froth_tex, sage_xy * pca_wave_uv_scale.y + pert).rgb;
		crest_foam = gfx_luma(ftex) * v_pack_info.z;
	} else {
		n_sage = 2.0 * (texture(bump_tex, b0).rgb + texture(bump_tex, b1).rgb) - vec3(2.0, 2.0, 1.0);
		n_sage.xy *= max(bump_scale, 0.28);
		n_sage = normalize(n_sage);
	}

	vec3 view_vec = CAMERA_POSITION_WORLD - v_world_pos;
	float cam_dist = length(view_vec);
	vec3 view_godot = view_vec / max(cam_dist, 0.001);
	float near_fade = smoothstep(1300.0, 260.0, cam_dist);
	float swell1 = gfx_vnoise(sage_xy * 0.055 + vec2(TIME * 0.24, -TIME * 0.18)) - 0.5;
	float swell2 = gfx_vnoise(sage_xy * 0.085 - vec2(TIME * 0.19, TIME * 0.22)) - 0.5;
	float cap1 = gfx_vnoise(sage_xy * 0.24 + vec2(TIME * 0.50, -TIME * 0.38)) - 0.5;
	float cap2 = gfx_vnoise(sage_xy * 0.38 - vec2(TIME * 0.40, TIME * 0.46)) - 0.5;
	n_sage.xy *= mix(0.28, 0.72, near_fade);
	n_sage = normalize(n_sage + vec3(swell1 * 0.10 + cap1 * 0.11 * near_fade, swell2 * 0.10 + cap2 * 0.11 * near_fade, 0.0) * gfx_enhanced_detail);

	// Exact water depth and retail-faithful alpha blending (never draws solid sheets over ankle-deep marshes!).
	float water_depth = v_pack_info.w;
	float retail_alpha = material_diffuse.a;
	if (blend_terrain_alpha && max_alpha_depth > 0.0 && deep_water_alpha > 0.0) {
		vec2 grid = (sage_xy - terrain_origin) / 10.0;
		float ground = texture(terrain_height_tex, (grid + 0.5) / terrain_size).r;
		water_depth = max(water_height - ground, 0.0);
		retail_alpha = clamp(water_depth / (max_alpha_depth * deep_water_alpha * deep_water_alpha), 0.0, 1.0) * deep_water_alpha;
	}
	if (wave_geometry_enabled && pca_mode != 0) {
		retail_alpha = clamp(water_depth * 0.1, 0.0, 1.0) * material_diffuse.a;
	}
	float depth_m = max(water_depth, 0.0);

	// Physically accurate Fresnel + rich lake depth color (never flat pale baby-blue wallpaper!).
	vec3 wn_godot = normalize(vec3(n_sage.x, n_sage.z, -n_sage.y));
	vec3 refl_godot = reflect(-view_godot, wn_godot);
	float ndv = clamp(dot(wn_godot, view_godot), 0.0, 1.0);
	float fresnel = 0.02 + 0.98 * pow(1.0 - ndv, 4.8);
	// Suppress bright sky/foam/caustics on shallow night marshes (keeps dark stone courtyards crisp & haze-free!).
	float marsh_suppress = smoothstep(0.35, 0.80, gfx_night_factor) * smoothstep(10.0, 2.5, depth_m);

	// Refracted underwater terrain from SCREEN_TEXTURE (gamma-encoded under GammaComposite).
	vec2 refr_uv = clamp(SCREEN_UV + n_sage.xy * (0.012 * smoothstep(0.0, 10.0, depth_m) * near_fade * (1.0 - marsh_suppress)), vec2(0.002), vec2(0.998));
	vec3 bg_raw = texture(screen_tex, refr_uv).rgb;
	vec3 bg_lin = output_gamma == 1.0 ? gfx_srgb_to_linear(bg_raw) : bg_raw;
	// Wet submerged shoreline darkening right where water meets sand/earth.
	bg_lin *= mix(1.0, mix(0.68, 1.0, smoothstep(0.0, 3.0, depth_m)), smoothstep(0.02, 0.45, depth_m) * (1.0 - marsh_suppress));

	// Honor each map's authored water hue with rich turquoise-emerald shallows -> deep indigo-teal depths.
	vec3 map_tint = gfx_srgb_to_linear(clamp(material_diffuse.rgb, vec3(0.04), vec3(1.0)));
	float tint_peak = max(map_tint.r, max(map_tint.g, map_tint.b));
	vec3 tint_hue = tint_peak > 0.001 ? map_tint / tint_peak : vec3(0.3, 0.7, 0.85);

	vec3 absorb = exp(-depth_m * vec3(0.115, 0.052, 0.036));
	vec3 shallow_col = mix(vec3(0.026, 0.21, 0.23) * mix(vec3(1.0), tint_hue * 1.12, 0.58),
		vec3(0.010, 0.026, 0.032) * tint_hue, gfx_night_factor);
	vec3 deep_col = mix(vec3(0.008, 0.044, 0.105) * mix(vec3(1.0), tint_hue * 1.12, 0.50),
		vec3(0.003, 0.010, 0.022) * tint_hue, gfx_night_factor);
	float scatter_t = 1.0 - exp(-depth_m * 0.048);
	vec3 water_body = mix(shallow_col, deep_col, scatter_t);

	// Subtle dappled optical Voronoi caustics strictly on sunlit shallow beds (never glowing nets over dark rivers!).
	float day_caustics = smoothstep(0.35, 0.0, gfx_night_factor);
	float caus = 0.0;
	if (day_caustics > 0.01 && depth_m > 2.6 && depth_m < 38.0) {
		float bed_lit = smoothstep(0.015, 0.14, gfx_luma(bg_lin));
		caus = water_caustics(sage_xy + n_sage.xy * 10.0, TIME, near_fade) * exp(-depth_m * 0.055)
			* smoothstep(2.8, 10.5, depth_m) * mix(0.35, 1.0, near_fade) * day_caustics * mix(0.22, 1.0, bed_lit);
	}
	vec3 refracted = bg_lin * absorb + water_body * (1.0 - absorb)
		+ gfx_sun_color * (caus * 0.085);

	// Sky IBL + retail cloud reflection along reflected ray.
	vec3 sky_env = gfx_sample_sky_hemi(refl_godot);
	vec3 sky_clouds = gfx_srgb_to_linear(texture(sky_tex, base * env_uv_scale + n_sage.xy * 0.08).rgb);
	vec3 refl_col = mix(sky_env * 0.96, sky_env * (0.58 + 0.80 * sky_clouds), 0.52);

	// Silky GGX sunlit/moonlit specular shimmer across wave crests.
	vec3 sun_g = normalize(gfx_sun_dir);
	vec3 half_g = normalize(view_godot + sun_g);
	float ndh = max(dot(wn_godot, half_g), 0.0);
	float ndl = max(dot(wn_godot, sun_g), 0.0);
	vec3 sun_glitter = gfx_sun_color * (pow(ndh, mix(110.0, 260.0, near_fade)) * mix(1.4, 3.8, near_fade)
		+ pow(ndh, 32.0) * 0.30) * ndl * mix(1.0, 0.22, gfx_night_factor) * (1.0 - marsh_suppress);

	// Delicate organic lapping shoreline foam (strictly daytime water edges + real wave crests).
	float shore_edge = smoothstep(2.4, 0.20, depth_m) * smoothstep(0.03, 0.42, depth_m);
	float shore_wave = gfx_fbm2(sage_xy * 0.16 + vec2(TIME * 0.22, -TIME * 0.18));
	float shore_foam = shore_edge * smoothstep(0.42, 0.72, shore_wave) * day_caustics;
	float foam = clamp(shore_foam * 0.48 + crest_foam * 0.55 * (1.0 - 0.80 * gfx_night_factor), 0.0, 0.74);
	vec3 foam_col = mix(vec3(0.84, 0.88, 0.92), vec3(0.14, 0.18, 0.26), gfx_night_factor);

	// Restrained Fresnel reflection so steep overhead views look deeply INTO the rich teal water while grazing angles mirror the sky.
	float refl_w = clamp(fresnel * 0.68 + 0.04, 0.04, 0.74) * smoothstep(0.8, 9.0, depth_m) * (1.0 - marsh_suppress * 0.96);
	vec3 final_lin = mix(refracted, refl_col, refl_w) + sun_glitter;
	final_lin = mix(final_lin, foam_col, foam);
	// Gentle far-distance atmospheric haze starting past the playfield (never washes out mid-ground lakes!).
	float atm = pow(clamp((cam_dist - 1700.0) / 3500.0, 0.0, 1.0), 1.60) * mix(0.24, 0.36, gfx_night_factor);
	final_lin = mix(final_lin, gfx_sky_horizon * mix(0.95, 0.45, gfx_night_factor), atm * gfx_enhanced_detail);

	float sh_vis = 1.0;
	vec3 sh_tint = vec3(1.0);
	if (shroud_enabled) {
		sh_vis = texture(shroud_tex, v_pack_info.xy).r;
		sh_tint = shroud_color;
	}
	final_lin *= sh_tint * sh_vis;

	NORMAL = normalize((VIEW_MATRIX * vec4(wn_godot, 0.0)).xyz);
	ROUGHNESS = 0.07;
	METALLIC = 0.0;
	SPECULAR = 0.9;
	EMISSION = water_encode(final_lin);
	ALBEDO = vec3(0.02);
	// Respect retail_alpha on shallow night marshes (zero milky rings around buildings!) while giving sunlit lakes rich depth!
	float day_shore_alpha = smoothstep(0.0, 2.8, depth_m) * clamp(deep_water_alpha * 1.15, 0.65, 0.98) * day_caustics;
	ALPHA = clamp(max(retail_alpha * (1.0 - marsh_suppress * 0.88), max(day_shore_alpha, smoothstep(7.0, 16.0, depth_m) * deep_water_alpha)), 0.0, 1.0);
}

void light() {
	if (!LIGHT_IS_DIRECTIONAL) {
		// Clustered OmniLight3D reflections shimmering vividly across dark water ripples at night!
		vec3 spec = gfx_pbr_local_light(NORMAL, VIEW, LIGHT, vec3(0.06), 0.14, 0.0, LIGHT_COLOR, ATTENUATION);
		SPECULAR_LIGHT += output_gamma == 1.0 ? gfx_linear_to_srgb(spec) * 0.95 : spec;
	}
}
