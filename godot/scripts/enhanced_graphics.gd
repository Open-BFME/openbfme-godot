## OpenBFME. GPL-3.0.
##
## Enhanced Graphics Overhaul controller (strictly presentation-only; zero simulation state
## mutation, zero simulation RNG consumption, zero Original-mode pixel or hash drift).
##
## Coordinates Godot 4.7 Forward+ native PBR lighting & presentation when Enhanced mode is active:
##   1. Native Forward+ PBR shaders on W3D models (W3DShaderKey::EnhancedPbr with synthesized
##      tangent normals, cavity AO, roughness/metallic maps, and hardware-mipmapped micro-detail),
##      terrain (terrain_enhanced.gdshader with snow micro-sparkle & footprint deformation),
##      roads (road_enhanced.gdshader), water (water_enhanced.gdshader with refraction & caustics),
##      3D grass/reeds, and shadow-casting 3D snow-capped boulders.
##   2. Dynamic ProceduralSkyMaterial IBL hemisphere lighting + Sun/Moon rig (crisp day, warm
##      golden-hour sunset, or deep midnight navy night).
##   3. Godot 4.7 Forward+ half-res SSAO, night-only VolumetricFog halos around torches & spires,
##      physical distant aerial perspective, AgX HDR bloom, and 2048 tightened-split soft shadows.
##   4. C++ EnhancedGraphicsHost: 64-slot clustered Forward+ OmniLight3D pool (with night-only
##      dual-paraboloid hero shadows), rolling 512x512 RG8 footprint/track/crater clipmap,
##      spatially-tiled 3D meadow grass/reeds, and 3D ground clutter boulders.
##   5. C++ EnhancedPostEffect: half-res Vulkan compute Screen-Space Contact Micro-Shadows.
extends Node3D

static var look_enhanced := false

var detail := 1.0
var force_enhanced := false
var night_override := -1.0 # >= 0 overrides automatic night factor detection (viewer preview)
var snow_dust_override := -1.0 # >= 0 overrides automatic snow dusting (viewer preview)

var _scene_root: Node3D
var _terrain_root: Node3D
var _camera: Camera3D
var _env: Environment
var _sun: DirectionalLight3D
var _lighting: Dictionary = {}
var _host: Node3D # C++ EnhancedGraphicsHost
var _active := false
var _last_detail := -1.0
var _last_night := -1.0
var _last_snow := -1.0
var _sun_dir := Vector3(0.45, 0.75, 0.45).normalized()
var _sun_col := Vector3(1.0, 0.96, 0.90)

# Saved Original-mode Environment & DirectionalLight3D state restored verbatim on _deactivate().
var _saved_sun_valid := false
var _saved_sun_color := Color.WHITE
var _saved_sun_energy := 1.0
var _saved_sun_angular := 0.0
var _saved_sun_bias := 0.05
var _saved_sun_normal_bias := 0.5
var _saved_sun_blur := 1.0
var _saved_split1 := 0.1
var _saved_split2 := 0.2
var _saved_split3 := 0.5
var _saved_max_dist := 1750.0
var _saved_fade_start := 0.875
var _sky_res: Sky
var _sky_mat: ProceduralSkyMaterial


static func apply_environment(env: Environment, enhanced: bool, quality: float = 1.0, night: float = 0.0, in_3d_world: bool = true) -> void:
	if env == null:
		return
	if enhanced:
		var hi := in_3d_world and quality >= 0.75
		var med := in_3d_world and quality >= 0.45
		env.tonemap_mode = Environment.TONE_MAPPER_AGX
		env.tonemap_exposure = lerpf(1.04, 1.08, night)
		env.tonemap_agx_white = 12.0
		env.tonemap_agx_contrast = lerpf(1.22, 1.30, night)

		# Multi-mip selective HDR bloom (blazing ice spires, forge doors, emerald runes & hero auras).
		env.glow_enabled = true
		env.glow_normalized = false
		env.glow_blend_mode = Environment.GLOW_BLEND_MODE_ADDITIVE
		env.glow_hdr_threshold = lerpf(1.22, 1.08, night)
		env.glow_hdr_scale = 1.75
		env.glow_hdr_luminance_cap = 14.0
		env.glow_intensity = lerpf(0.46, 0.62, night)
		env.glow_strength = 0.95
		env.glow_bloom = 0.05
		env.set_glow_level(0, 0.0)
		env.set_glow_level(1, 0.65)
		env.set_glow_level(2, 1.00)
		env.set_glow_level(3, 0.88)
		env.set_glow_level(4, 0.64)
		env.set_glow_level(5, 0.36)
		env.set_glow_level(6, 0.18)

		# Native Godot 4.7 Forward+ half-res SSAO on real PBR G-buffer normals (fast & crisp).
		env.ssao_enabled = med
		if env.ssao_enabled:
			RenderingServer.environment_set_ssao_quality(
				RenderingServer.ENV_SSAO_QUALITY_LOW, true, 0.5, 1, 550.0, 1100.0
			)
			env.ssao_radius = 16.0
			env.ssao_intensity = 2.0
			env.ssao_power = 1.55
			env.ssao_detail = 0.65
			env.ssao_horizon = 0.06
			env.ssao_sharpness = 0.96
			env.ssao_light_affect = 0.30

		# ProceduralSkyMaterial IBL + 64-slot clustered OmniLight3D pool already provide rich colored
		# ambient bounce and reflections without burning 2.5-4.0 ms/frame on full-screen SSIL/SSR raymarching.
		env.ssil_enabled = false
		env.ssr_enabled = false

		# Real 3D VolumetricFog -> enabled on night/dark maps for crisp fire & spire halos (zero daytime cost!).
		env.volumetric_fog_enabled = hi and night > 0.25
		if env.volumetric_fog_enabled:
			RenderingServer.environment_set_volumetric_fog_volume_size(64, 64)
			env.volumetric_fog_density = lerpf(0.00018, 0.00048, night)
			env.volumetric_fog_albedo = Color(0.80, 0.86, 0.94).lerp(Color(0.24, 0.34, 0.56), night)
			env.volumetric_fog_emission = Color(0.0, 0.0, 0.0)
			env.volumetric_fog_emission_energy = 0.0
			env.volumetric_fog_gi_inject = 0.55
			env.volumetric_fog_anisotropy = 0.68
			env.volumetric_fog_length = 950.0
			env.volumetric_fog_detail_spread = 1.8
			env.volumetric_fog_ambient_inject = lerpf(0.10, 0.06, night)
			env.volumetric_fog_sky_affect = 0.05
			env.volumetric_fog_temporal_reprojection_enabled = true
			env.volumetric_fog_temporal_reprojection_amount = 0.85

		# Gentle far-mountain atmospheric perspective (playfield & lake shores stay rich and razor-sharp!).
		env.fog_enabled = med
		if env.fog_enabled:
			env.fog_mode = Environment.FOG_MODE_DEPTH
			env.fog_light_color = Color(0.64, 0.74, 0.86).lerp(Color(0.05, 0.08, 0.16), night)
			env.fog_light_energy = lerpf(0.85, 0.40, night)
			env.fog_sun_scatter = lerpf(0.26, 0.05, night)
			env.fog_density = lerpf(0.22, 0.34, night)
			env.fog_depth_begin = 1700.0
			env.fog_depth_end = 5200.0
			env.fog_depth_curve = 1.60
			env.fog_sky_affect = 0.10

		env.adjustment_enabled = true
		env.adjustment_brightness = 1.0
		env.adjustment_contrast = 1.04
		env.adjustment_saturation = 1.08
	else:
		env.background_mode = Environment.BG_CLEAR_COLOR
		env.sky = null
		env.ambient_light_source = Environment.AMBIENT_SOURCE_BG
		env.ambient_light_energy = 1.0
		env.reflected_light_source = Environment.REFLECTION_SOURCE_BG
		env.tonemap_mode = Environment.TONE_MAPPER_LINEAR
		env.tonemap_exposure = 1.0
		env.glow_enabled = false
		env.ssao_enabled = false
		env.ssil_enabled = false
		env.ssr_enabled = false
		env.fog_enabled = false
		env.volumetric_fog_enabled = false
		env.adjustment_enabled = false
	if enhanced and not in_3d_world:
		env.background_mode = Environment.BG_CLEAR_COLOR
		env.sky = null
		env.ambient_light_source = Environment.AMBIENT_SOURCE_BG
		env.reflected_light_source = Environment.REFLECTION_SOURCE_BG


static func set_globals_off() -> void:
	RenderingServer.global_shader_parameter_set("gfx_enhanced", 0.0)
	RenderingServer.global_shader_parameter_set("gfx_enhanced_detail", 0.0)
	RenderingServer.global_shader_parameter_set("gfx_night_factor", 0.0)
	RenderingServer.global_shader_parameter_set("gfx_snow_dust", 0.0)
	RenderingServer.global_shader_parameter_set("gfx_trail_rect", Vector4.ZERO)
	if ClassDB.class_exists("EnhancedPostEffect"):
		ClassDB.class_call_static("EnhancedPostEffect", "set_enhanced_enabled", false)


func setup(scene_root: Node3D, terrain_root: Node3D, camera: Camera3D, env: Environment, sun: DirectionalLight3D = null, lighting: Dictionary = {}) -> void:
	name = "EnhancedGraphics"
	_scene_root = scene_root
	_terrain_root = terrain_root
	_camera = camera
	_env = env
	_sun = sun
	_lighting = lighting
	_extract_sun(lighting)
	_capture_original_sun()
	if _host == null and ClassDB.class_exists("EnhancedGraphicsHost"):
		_host = ClassDB.instantiate("EnhancedGraphicsHost")
		_host.name = "EnhancedGraphicsHost"
		add_child(_host)
	if _host != null:
		_host.bind_scene(_scene_root, _terrain_root, _camera)


func update_lighting(sun: DirectionalLight3D, lighting: Dictionary) -> void:
	_sun = sun
	_lighting = lighting
	_extract_sun(lighting)
	_capture_original_sun()
	if _active:
		_apply_sky_and_sun(_detect_night_factor())


func _capture_original_sun() -> void:
	if _sun == null or not is_instance_valid(_sun):
		return
	if not _active:
		_saved_sun_valid = true
		_saved_sun_color = _sun.light_color
		_saved_sun_energy = _sun.light_energy
		_saved_sun_angular = _sun.light_angular_distance
		_saved_sun_bias = _sun.shadow_bias
		_saved_sun_normal_bias = _sun.shadow_normal_bias
		_saved_sun_blur = _sun.shadow_blur
		_saved_split1 = _sun.directional_shadow_split_1
		_saved_split2 = _sun.directional_shadow_split_2
		_saved_split3 = _sun.directional_shadow_split_3
		_saved_max_dist = _sun.directional_shadow_max_distance
		_saved_fade_start = _sun.directional_shadow_fade_start


func _extract_sun(lighting: Dictionary) -> void:
	if lighting.has("direction"):
		var d: Vector3 = lighting.direction
		if d.is_finite() and d.length_squared() > 0.0001:
			_sun_dir = (-d).normalized()
	if lighting.has("diffuse"):
		var c: Color = lighting.diffuse
		_sun_col = Vector3(clampf(c.r, 0.0, 2.0), clampf(c.g, 0.0, 2.0), clampf(c.b, 0.0, 2.0))


func _detect_night_factor() -> float:
	if night_override >= 0.0:
		return clampf(night_override, 0.0, 1.0)
	var tod := int(_lighting.get("time_of_day", 2))
	if tod == 4:
		return 0.94
	var luma := _sun_col.x * 0.299 + _sun_col.y * 0.587 + _sun_col.z * 0.114
	if tod == 3:
		# Retail tod 3 is golden-hour evening/afternoon (e.g. Lake Evendim): keep sunlit & vibrant unless genuinely dark.
		return clampf((0.42 - luma) * 1.15, 0.0, 0.26)
	return clampf((0.36 - luma) * 1.5, 0.0, 0.45)


func _detect_snow_dust() -> float:
	if snow_dust_override >= 0.0:
		return clampf(snow_dust_override, 0.0, 1.0)
	var dust := 0.0
	if _scene_root != null and is_instance_valid(_scene_root) and _scene_root.has_method("get_weather_fx_state"):
		var st: Dictionary = _scene_root.get_weather_fx_state()
		if bool(st.get("map_snowing", false)):
			dust = 0.72
	return dust


func _detect_warm_golden_hour(night: float) -> float:
	if night > 0.55:
		return 0.0
	var tod := int(_lighting.get("time_of_day", 2))
	var warm_bias := clampf((_sun_col.x - _sun_col.z) * 2.2, 0.0, 1.0)
	if tod == 3:
		return clampf(maxf(0.75, warm_bias), 0.0, 1.0) * (1.0 - night)
	if tod == 1:
		return clampf(maxf(0.45, warm_bias), 0.0, 1.0) * (1.0 - night)
	return clampf((warm_bias - 0.25) * 1.4, 0.0, 0.85) * (1.0 - night)


func _apply_sky_and_sun(night: float) -> void:
	# 1. Dynamic ProceduralSkyMaterial IBL honoring each map's authored mood:
	#    crisp alpine blue day, rich warm golden-hour sunset (tod 3 / warm sun), or deep midnight navy night!
	var golden := _detect_warm_golden_hour(night)

	var day_top := Color(0.16, 0.38, 0.80).lerp(Color(0.14, 0.28, 0.58), golden)
	var day_hor := Color(0.68, 0.78, 0.92).lerp(Color(0.88, 0.62, 0.42), golden)
	var day_gnd := Color(0.20, 0.23, 0.29).lerp(Color(0.24, 0.18, 0.14), golden)
	var day_gnd_hor := Color(0.48, 0.54, 0.64).lerp(Color(0.56, 0.42, 0.30), golden)

	var night_top := Color(0.055, 0.095, 0.225)
	var night_hor := Color(0.095, 0.145, 0.295)
	var night_gnd := Color(0.032, 0.046, 0.082)
	var night_gnd_hor := Color(0.058, 0.084, 0.165)

	var sky_top := day_top.lerp(night_top, night)
	var sky_hor := day_hor.lerp(night_hor, night)
	var gnd_bot := day_gnd.lerp(night_gnd, night)
	var gnd_hor := day_gnd_hor.lerp(night_gnd_hor, night)

	if _env != null:
		if _sky_mat == null:
			_sky_mat = ProceduralSkyMaterial.new()
		_sky_mat.sky_top_color = sky_top
		_sky_mat.sky_horizon_color = sky_hor
		_sky_mat.sky_curve = 0.20
		_sky_mat.sky_energy_multiplier = lerpf(lerpf(1.16, 1.04, golden), 0.60, night)
		_sky_mat.ground_bottom_color = gnd_bot
		_sky_mat.ground_horizon_color = gnd_hor
		_sky_mat.ground_curve = 0.08
		_sky_mat.sun_angle_max = 18.0
		_sky_mat.sun_curve = 0.14
		if _sky_res == null:
			_sky_res = Sky.new()
			_sky_res.sky_material = _sky_mat
			_sky_res.radiance_size = Sky.RADIANCE_SIZE_256
			_sky_res.process_mode = Sky.PROCESS_MODE_INCREMENTAL
		_env.background_mode = Environment.BG_SKY
		_env.sky = _sky_res
		_env.ambient_light_source = Environment.AMBIENT_SOURCE_SKY
		_env.ambient_light_sky_contribution = 1.0
		_env.ambient_light_energy = lerpf(lerpf(0.70, 0.56, golden), 0.72, night)
		_env.reflected_light_source = Environment.REFLECTION_SOURCE_SKY
		if _env.fog_enabled:
			_env.fog_light_color = sky_hor

	# Share linear sky hemisphere colors with transparent PBR road & water shaders.
	var st_lin := sky_top.srgb_to_linear()
	var sh_lin := sky_hor.srgb_to_linear()
	var gb_lin := gnd_bot.srgb_to_linear()
	RenderingServer.global_shader_parameter_set("gfx_sky_top", Vector3(st_lin.r, st_lin.g, st_lin.b))
	RenderingServer.global_shader_parameter_set("gfx_sky_horizon", Vector3(sh_lin.r, sh_lin.g, sh_lin.b))
	RenderingServer.global_shader_parameter_set("gfx_ground_bounce", Vector3(gb_lin.r, gb_lin.g, gb_lin.b))

	# 2. Dramatic physical DirectionalLight3D honoring authored map warmth (golden-hour sunset, crisp snow sun, or moonlight).
	if _sun != null and is_instance_valid(_sun):
		var map_norm := _sun_col
		var peak := maxf(map_norm.x, maxf(map_norm.y, map_norm.z))
		var map_hue := Color(map_norm.x / peak, map_norm.y / peak, map_norm.z / peak) if peak > 0.05 else Color.WHITE
		var warm_sun := Color(1.0, 0.88, 0.72).lerp(Color(1.0, 0.73, 0.45), golden).lerp(map_hue, 0.35)
		var cool_moon := Color(0.56, 0.72, 1.0)
		var final_sun := warm_sun.lerp(cool_moon, night)
		_sun.light_color = final_sun
		_sun.light_energy = lerpf(lerpf(3.20, 3.40, golden), 0.76, night)
		RenderingServer.global_shader_parameter_set("gfx_sun_color", Vector3(final_sun.r, final_sun.g, final_sun.b) * lerpf(1.65, 0.62, night))

		if _sun.shadow_enabled:
			if detail >= 0.75:
				RenderingServer.directional_shadow_atlas_set_size(2048, false)
				RenderingServer.directional_soft_shadow_filter_set_quality(RenderingServer.SHADOW_QUALITY_SOFT_MEDIUM)
				RenderingServer.positional_soft_shadow_filter_set_quality(RenderingServer.SHADOW_QUALITY_SOFT_LOW)
			_sun.directional_shadow_blend_splits = true
			# Keep shadow span strictly below retail camera.far (1800) so zoom/hill far-plane shifts never
			# resize cascades or break texel snapping, and place the 4 splits across actual RTS ground depths.
			_sun.directional_shadow_max_distance = 1750.0
			_sun.directional_shadow_fade_start = 0.875
			_sun.directional_shadow_split_1 = 0.16
			_sun.directional_shadow_split_2 = 0.34
			_sun.directional_shadow_split_3 = 0.62
			_sun.shadow_bias = 0.025
			_sun.shadow_normal_bias = 0.42
			_sun.shadow_blur = 1.15
			_sun.light_angular_distance = 0.0


func _restore_sun() -> void:
	if not _saved_sun_valid or _sun == null or not is_instance_valid(_sun):
		return
	_sun.light_color = _saved_sun_color
	_sun.light_energy = _saved_sun_energy
	_sun.light_angular_distance = _saved_sun_angular
	_sun.shadow_bias = _saved_sun_bias
	_sun.shadow_normal_bias = _saved_sun_normal_bias
	_sun.shadow_blur = _saved_sun_blur
	_sun.directional_shadow_split_1 = _saved_split1
	_sun.directional_shadow_split_2 = _saved_split2
	_sun.directional_shadow_split_3 = _saved_split3
	_sun.directional_shadow_max_distance = _saved_max_dist
	_sun.directional_shadow_fade_start = _saved_fade_start


func _live() -> bool:
	if _camera == null or not is_instance_valid(_camera):
		return false
	if _scene_root != null and is_instance_valid(_scene_root) and not _scene_root.is_visible_in_tree():
		return false
	return _camera.current and _camera.is_inside_tree()


func _activate() -> void:
	_capture_original_sun()
	_active = true
	var night := _detect_night_factor()
	_last_night = night
	apply_environment(_env, true, detail, night)
	_apply_sky_and_sun(night)
	if ClassDB.class_exists("EnhancedPostEffect"):
		ClassDB.class_call_static("EnhancedPostEffect", "set_enhanced_enabled", true)
		ClassDB.class_call_static("EnhancedPostEffect", "set_detail", detail)
		ClassDB.class_call_static("EnhancedPostEffect", "set_sun_direction", _sun_dir)
	RenderingServer.global_shader_parameter_set("gfx_enhanced", 1.0)
	RenderingServer.global_shader_parameter_set("gfx_enhanced_detail", detail)
	RenderingServer.global_shader_parameter_set("gfx_sun_dir", _sun_dir)
	RenderingServer.global_shader_parameter_set("gfx_night_factor", night)
	if _host != null:
		_host.set_detail(detail)
		_host.set_night_factor(night)
		_host.set_enabled(true)


func _deactivate() -> void:
	_active = false
	_last_detail = -1.0
	_last_night = -1.0
	_last_snow = -1.0
	if _host != null and is_instance_valid(_host):
		_host.set_enabled(false)
	set_globals_off()
	_restore_sun()
	apply_environment(_env, false, 0.0, 0.0)


func _exit_tree() -> void:
	_deactivate()


func _process(delta: float) -> void:
	var want := (look_enhanced or force_enhanced) and detail > 0.01 and _live()
	if not want:
		if _active:
			_deactivate()
		return
	if not _active:
		_activate()

	var night := _detect_night_factor()
	var snow := _detect_snow_dust()
	if absf(detail - _last_detail) > 0.01:
		_last_detail = detail
		RenderingServer.global_shader_parameter_set("gfx_enhanced_detail", detail)
		apply_environment(_env, true, detail, night)
		_apply_sky_and_sun(night)
		if ClassDB.class_exists("EnhancedPostEffect"):
			ClassDB.class_call_static("EnhancedPostEffect", "set_detail", detail)
		if _host != null:
			_host.set_detail(detail)
	if absf(night - _last_night) > 0.01:
		_last_night = night
		RenderingServer.global_shader_parameter_set("gfx_night_factor", night)
		apply_environment(_env, true, detail, night)
		_apply_sky_and_sun(night)
		if _host != null:
			_host.set_night_factor(night)
	if absf(snow - _last_snow) > 0.01:
		_last_snow = snow
		RenderingServer.global_shader_parameter_set("gfx_snow_dust", snow)
		if _host != null:
			_host.set_snow_rate(snow)

	if ClassDB.class_exists("EnhancedPostEffect"):
		ClassDB.class_call_static("EnhancedPostEffect", "set_sun_direction", _sun_dir)
	if _host != null:
		_host.update_frame(delta)


func step_advance(delta: float) -> void:
	if not _active:
		_activate()
	if _host != null and is_instance_valid(_host):
		_host.update_frame(delta)


func host() -> Node3D:
	return _host


func report() -> Dictionary:
	var out := {
		"active": _active,
		"detail": detail,
		"night_factor": _last_night,
		"snow_dust": _last_snow,
	}
	if _host != null and is_instance_valid(_host):
		out["host"] = _host.get_stats()
	return out
