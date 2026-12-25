## Middle-earth Christmas presentation script. GPL-3.0.
## The launcher's model switch and this script share one manifest. W3Ds
## are mounted by Release. Only the flying sleigh is loaded here.
extends Node3D

const AssetLoader := preload("res://openbfme-mods/christmas/christmas_asset_loader.gd")
const HolidayWeather := preload("res://openbfme-mods/christmas/christmas_weather.gd")
const HolidayAudio := preload("res://openbfme-mods/christmas/christmas_audio.gd")
const MenuTheme := preload("res://openbfme-mods/christmas/christmas_menu_theme.gd")

const MANIFEST_PATH := "res://openbfme-mods/christmas/openbfme-mod.json"
const SLEIGH_TRAIL_COUNT := 64

var detail := 1.0:
	set(value):
		detail = value
		if _menu_overlay != null:
			_menu_overlay.snow = value > 0.0
var manifest_path := MANIFEST_PATH
var _camera: Camera3D
var _loader: AssetLoader
var _weather: HolidayWeather
var _audio: HolidayAudio
var _menu_overlay: CanvasLayer
var _sleigh_node: Node3D
var _trail_node: MultiMeshInstance3D
var _trail_points: Array[Dictionary] = []
var _rng := RandomNumberGenerator.new()

var _active := false
var _in_menu := false
var _assets_loaded := false
var _time := 0.0
var _frames := 0

# Ambient Santa sleigh flyby state
var _sleigh_active := false
var _sleigh_t := 0.0
var _sleigh_duration := 14.0
var _sleigh_next := 18.0
var _sleigh_start := Vector3.ZERO
var _sleigh_end := Vector3.ZERO
var _sleigh_arc_height := 250.0


func on_mod_loaded(manifest: Dictionary) -> void:
	manifest_path = manifest.get("manifest_path", MANIFEST_PATH)
	_rng.seed = 0x12252026
	_ensure_audio(null)


func on_menu_enter(ctx: Dictionary) -> void:
	_in_menu = true
	if _menu_overlay == null:
		_menu_overlay = MenuTheme.new()
		add_child(_menu_overlay)
	_menu_overlay.snow = detail > 0.0
	_menu_overlay.visible = true
	_menu_overlay.set_process(true)
	_ensure_audio(ctx.get("audio"))
	_audio.start_menu_carols()


func plays_menu_music() -> bool:
	return _audio != null and _audio.menu_music_playing


func on_menu_exit() -> void:
	_in_menu = false
	if _menu_overlay != null:
		_menu_overlay.visible = false
		_menu_overlay.set_process(false)
	if _audio != null:
		_audio.stop_menu_carols()


func on_match_start(ctx: Dictionary) -> void:
	_camera = ctx.camera
	_active = true
	_time = 0.0
	_frames = 0
	_sleigh_next = 14.0
	_ensure_assets()
	if _weather == null:
		_weather = HolidayWeather.new()
		add_child(_weather)
	_weather.setup(ctx.world, _camera, ctx.get("weather_fx"))
	_ensure_audio(ctx.get("audio"))
	_audio.play_welcome_chime()


func on_match_tick(dt: float, _ctx: Dictionary) -> void:
	if not _active:
		return
	var clamped_dt := clampf(dt, 0.0, 0.1)
	_time += clamped_dt
	_frames += 1
	_loader.update_twinkle(_time)
	_weather.detail = detail
	_weather.step(clamped_dt)
	_update_sleigh(clamped_dt)


func on_match_end() -> void:
	_active = false
	_sleigh_active = false
	_trail_points.clear()
	if _sleigh_node != null:
		_sleigh_node.visible = false
	if _trail_node != null:
		_trail_node.multimesh.visible_instance_count = 0
	if _weather != null:
		_weather.deactivate()
	if _audio != null:
		_audio.stop_all()
	_camera = null


func on_mod_unloaded() -> void:
	# Nodes are owned by the mod. The host frees this entire subtree.
	if _audio != null:
		_audio.stop_all()


func report() -> Dictionary:
	return {
		"active": _active,
		"in_menu": _in_menu,
		"menu_visible": _menu_overlay != null and _menu_overlay.visible,
		"carols": plays_menu_music(),
		"frames": _frames,
		"sleigh_active": _sleigh_active,
		"assets_loaded": _assets_loaded,
		"weather": _weather.report() if _weather != null else {},
	}


func trigger_sleigh_flyby() -> void:
	if _camera == null or not is_instance_valid(_camera):
		return
	var center := _weather.get_look_point()
	var yaw := _rng.randf_range(0.0, TAU)
	var dir := Vector3(cos(yaw), 0.0, sin(yaw))
	var perp := Vector3(-dir.z, 0.0, dir.x)
	var lateral := perp * _rng.randf_range(-65.0, 65.0)
	_sleigh_start = Vector3(center.x, 0.0, center.z) - dir * 360.0 + lateral
	_sleigh_end = Vector3(center.x, 0.0, center.z) + dir * 360.0 + lateral
	_sleigh_arc_height = lerpf(center.y, _camera.global_position.y, 0.5)
	_sleigh_duration = _rng.randf_range(12.5, 16.5)
	_sleigh_t = 0.0
	_sleigh_active = true
	_trail_points.clear()
	if _sleigh_node != null:
		_sleigh_node.visible = true
	if _audio != null:
		_audio.play_sleigh_flyby_bells()


# ---- Internal setup ------------------------------------------------------------------------------------

func _ensure_assets() -> void:
	if _assets_loaded:
		return
	_loader = AssetLoader.new()
	var ok: bool = _loader.load_all_from_manifest(manifest_path)
	if not ok:
		push_warning("ChristmasMod: asset load reported errors: %s" % str(_loader.errors))
	var sleigh_mesh: ArrayMesh = _loader.meshes.get("santa_sleigh", null)
	if sleigh_mesh != null:
		var mi := MeshInstance3D.new()
		mi.name = "SantaSleigh"
		mi.mesh = sleigh_mesh
		mi.scale = Vector3.ONE * 7.5
		mi.visible = false
		var light := OmniLight3D.new()
		light.light_color = Color(1.0, 0.82, 0.45)
		light.light_energy = 2.6
		light.omni_range = 85.0
		light.position = Vector3(0.0, 1.5, 0.0)
		mi.add_child(light)
		add_child(mi)
		_sleigh_node = mi
	_ensure_sleigh_trail()
	_assets_loaded = ok and sleigh_mesh != null


func _ensure_sleigh_trail() -> void:
	if _trail_node != null:
		return
	var mm := MultiMesh.new()
	mm.transform_format = MultiMesh.TRANSFORM_3D
	mm.use_colors = true
	mm.instance_count = SLEIGH_TRAIL_COUNT
	mm.visible_instance_count = 0
	var sphere := SphereMesh.new()
	sphere.radius = 1.4
	sphere.height = 2.8
	sphere.radial_segments = 6
	sphere.rings = 4
	var mat := StandardMaterial3D.new()
	mat.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	mat.vertex_color_use_as_albedo = true
	mat.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
	mat.blend_mode = BaseMaterial3D.BLEND_MODE_ADD
	mat.albedo_color = Color(1.0, 0.9, 0.55, 0.85)
	sphere.material = mat
	mm.mesh = sphere
	var mmi := MultiMeshInstance3D.new()
	mmi.name = "SleighStardustTrail"
	mmi.multimesh = mm
	mmi.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	add_child(mmi)
	_trail_node = mmi


func _ensure_audio(game_audio: Node) -> void:
	if _audio == null:
		_audio = HolidayAudio.new()
		add_child(_audio)
	_audio.game_audio = game_audio


func _update_sleigh(dt: float) -> void:
	if _sleigh_node == null:
		return
	if not _sleigh_active:
		_sleigh_next -= dt
		if _sleigh_next <= 0.0:
			trigger_sleigh_flyby()
			_sleigh_next = _rng.randf_range(38.0, 62.0)
		return
	_sleigh_t += dt / maxf(_sleigh_duration, 1.0)
	if _sleigh_t >= 1.0:
		_sleigh_active = false
		_sleigh_node.visible = false
		if _trail_node != null and _trail_node.multimesh != null:
			_trail_node.multimesh.visible_instance_count = 0
		return
	var p := _sleigh_start.lerp(_sleigh_end, _sleigh_t)
	var arc := sin(_sleigh_t * PI) * 42.0
	p.y = _sleigh_arc_height + arc
	var next_t := minf(1.0, _sleigh_t + 0.02)
	var p_next := _sleigh_start.lerp(_sleigh_end, next_t)
	p_next.y = _sleigh_arc_height + sin(next_t * PI) * 42.0
	_sleigh_node.global_position = p
	if p.distance_squared_to(p_next) > 0.01:
		_sleigh_node.look_at(p_next, Vector3.UP)

	# Emit warm stardust trail points behind the sleigh
	_trail_points.push_front({"pos": p + Vector3(0.0, -2.0, 0.0), "age": 0.0})
	if _trail_points.size() > SLEIGH_TRAIL_COUNT:
		_trail_points.pop_back()
	if _trail_node != null and _trail_node.multimesh != null:
		var mm := _trail_node.multimesh
		var count := 0
		for i in range(_trail_points.size() - 1, -1, -1):
			_trail_points[i]["age"] = float(_trail_points[i]["age"]) + dt
			if float(_trail_points[i]["age"]) > 2.2:
				_trail_points.remove_at(i)
		for pt in _trail_points:
			var a := 1.0 - clampf(float(pt["age"]) / 2.2, 0.0, 1.0)
			var s := maxf(0.2, a * 1.4)
			mm.set_instance_transform(count, Transform3D(Basis.from_scale(Vector3.ONE * s), pt["pos"]))
			mm.set_instance_color(count, Color(1.0, 0.88, 0.52, a * 0.85))
			count += 1
		mm.visible_instance_count = count
