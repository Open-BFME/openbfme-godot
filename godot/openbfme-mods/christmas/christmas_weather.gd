## Snow particles and ground cover for both looks. WeatherFX owns the
## globals while active. Otherwise this node supplies and clears them.
extends Node3D

const WeatherFX := preload("res://scripts/weather_fx.gd")
const WeatherBox := preload("res://scripts/weather_box.gd")
const SNOW_FLAKES := 3600
const SNOW_WIND := Vector2(14.0, 7.0)
const SNOW_GUST := 0.75
const SNOW_OPACITY := 0.56
const TARGET_SNOW_COVER := 0.78 # Crisp winter snow blanket while keeping paths & armies readable

var detail := 1.0 # 0 = off, 0.5 = medium, 1.0 = full
var globals := {} # Mirror of shader globals last written by ChristmasWeather (for tests)

var _world: Node3D
var _camera: Camera3D
var _weather_fx: WeatherFX
var _snow_node: MultiMeshInstance3D
var _noise_tex: ImageTexture
var _terrain: ShaderMaterial
var _original_atlas: Texture2D
var _time := 0.0
var _box := WeatherBox.new(560.0, 2200.0, 0.425, 560.0, 20.0)
var _cover := 0.0
var _snow_alpha := 0.0
var _active := false
var _owns_globals := false
var _look := Vector3.ZERO
var _ground := 0.0


func setup(world: Node3D, camera: Camera3D, weather_fx: WeatherFX = null) -> void:
	_world = world
	_camera = camera
	_weather_fx = weather_fx
	if DisplayServer.get_name() != "headless" and is_instance_valid(world) and world.has_method("get_weather_fx_state"):
		_apply_snow_atlas(world)
	if _snow_node != null:
		return
	name = "ChristmasWeather"
	_snow_node = _build_snow_particles(int(SNOW_FLAKES * WeatherBox.CROWD))
	var noise := FastNoiseLite.new()
	noise.noise_type = FastNoiseLite.TYPE_VALUE_CUBIC
	noise.seed = 1225
	noise.frequency = 1.0 / 32.0
	noise.fractal_octaves = 4
	var img := noise.get_seamless_image(256, 256, false, false, 0.1, true)
	img.generate_mipmaps()
	_noise_tex = ImageTexture.create_from_image(img)


# WeatherFX brightens the original grass and dirt. Give its snow a pale
# base while keeping the map's grain, normals, shadows, shroud and decals.
# GodotMapTerrain shares one drawing material across every terrain chunk.
func _apply_snow_atlas(world: Node3D) -> void:
	var chunk := world.find_child("Chunk_*", true, false) as MeshInstance3D
	if chunk == null or chunk.mesh == null:
		push_warning("Middle-earth Christmas: terrain chunk unavailable for snow cover")
		return
	var mat := chunk.mesh.surface_get_material(0) as ShaderMaterial
	var atlas: Texture2D = mat.get_shader_parameter("base_atlas") if mat != null else null
	var snow := atlas.get_image() if atlas != null else null
	if snow == null or snow.is_empty():
		push_warning("Middle-earth Christmas: unreadable terrain base_atlas")
		return
	snow.adjust_bcs(1.32, 1.1, 0.04)
	var frost := Image.create_empty(snow.get_width(), snow.get_height(), false, Image.FORMAT_RGBA8)
	frost.fill(Color(0.62, 0.80, 1.0, 0.33))
	snow.blend_rect(frost, Rect2i(Vector2i.ZERO, snow.get_size()), Vector2i.ZERO)
	snow.generate_mipmaps()
	_original_atlas = atlas
	_terrain = mat
	mat.set_shader_parameter("base_atlas", ImageTexture.create_from_image(snow))


func _build_snow_particles(count: int) -> MultiMeshInstance3D:
	var quad := ArrayMesh.new()
	var a := []
	a.resize(Mesh.ARRAY_MAX)
	a[Mesh.ARRAY_VERTEX] = PackedVector3Array([Vector3(0, 0, 0), Vector3(1, 0, 0), Vector3(1, 1, 0), Vector3(0, 1, 0)])
	a[Mesh.ARRAY_TEX_UV] = PackedVector2Array([Vector2(0, 0), Vector2(1, 0), Vector2(1, 1), Vector2(0, 1)])
	a[Mesh.ARRAY_INDEX] = PackedInt32Array([0, 1, 2, 0, 2, 3])
	quad.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, a)
	var mm := MultiMesh.new()
	mm.transform_format = MultiMesh.TRANSFORM_3D
	mm.mesh = quad
	mm.instance_count = count
	for i in count:
		mm.set_instance_transform(i, Transform3D.IDENTITY)
	var node := MultiMeshInstance3D.new()
	node.name = "ChristmasSnowfall"
	node.multimesh = mm
	var mat := ShaderMaterial.new()
	mat.shader = load("res://shaders/weather_rain.gdshader")
	mat.set_shader_parameter("snow", true)
	mat.set_shader_parameter("fall_speed", 34.0)
	mat.set_shader_parameter("opacity", SNOW_OPACITY)
	node.material_override = mat
	node.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	node.extra_cull_margin = 16384.0
	node.visible = false
	add_child(node)
	return node


func step(dt: float) -> void:
	if not is_instance_valid(_world) or not is_instance_valid(_camera):
		return
	if not _camera.current or not _world.is_visible_in_tree():
		if _active:
			_clear_snow()
		return
	_active = true
	_time = fmod(_time + dt, 3600.0)
	_snow_alpha = move_toward(_snow_alpha, 1.0, dt / 1.8)
	_cover = move_toward(_cover, TARGET_SNOW_COVER, dt / 2.2)
	_update_view()
	_update_snow(dt)
	_update_terrain_cover()


func deactivate() -> void:
	if _terrain != null:
		_terrain.set_shader_parameter("base_atlas", _original_atlas)
		_terrain = null
		_original_atlas = null
	_clear_snow()


func _clear_snow() -> void:
	_active = false
	_snow_alpha = 0.0
	_cover = 0.0
	if _snow_node != null and is_instance_valid(_snow_node):
		_snow_node.visible = false
	WeatherFX.external_snow_cover = 0.0
	if _owns_globals:
		_set_global("wfx_enabled", 0.0)
		_set_global("wfx_snow", 0.0)
		_owns_globals = false


func _exit_tree() -> void:
	deactivate()


func report() -> Dictionary:
	return {
		"active": _active,
		"snow_atlas": _terrain != null,
		"snow_visible": _snow_node != null and _snow_node.visible,
		"cover": _cover,
		"look": _look,
		"ground": _ground,
		"globals": globals.duplicate(),
	}


func get_look_point() -> Vector3:
	return _look


func get_ground_height_at(godot_x: float, godot_z: float) -> float:
	if is_instance_valid(_world) and _world.has_method("get_weather_fx_ground"):
		return float(_world.get_weather_fx_ground(godot_x, -godot_z))
	return 0.0


func _set_global(gname: String, val: Variant) -> void:
	globals[gname] = val
	RenderingServer.global_shader_parameter_set(gname, val)


func _update_terrain_cover() -> void:
	WeatherFX.external_snow_cover = _cover
	if is_instance_valid(_weather_fx) and _weather_fx.is_active():
		# WeatherFX is actively pushing globals each frame and respects external_snow_cover.
		_owns_globals = false
		return
	_owns_globals = true
	_set_global("wfx_noise_tex", _noise_tex)
	_set_global("wfx_enabled", 1.0)
	_set_global("wfx_time", _time)
	_set_global("wfx_snow", _cover)


func _update_view() -> void:
	var o := _camera.global_position
	var f := -_camera.global_transform.basis.z
	var g := get_ground_height_at(o.x, o.z)
	var p := o
	for _i in 3:
		if f.y > -0.05:
			p = o + Vector3(f.x, 0.0, f.z).normalized() * 500.0
			break
		var t := (o.y - g) / -f.y
		p = o + f * t
		g = get_ground_height_at(p.x, p.z)
	_look = Vector3(p.x, g, p.z)
	_ground = g


func _update_snow(dt: float) -> void:
	var wfx_drawing_snow := is_instance_valid(_weather_fx) and _weather_fx.drawing_snow()
	# Avoid double snowstorms when Enhanced WeatherFX is already drawing snowfall on a snowy map.
	var show := detail > 0.0 and _snow_alpha > 0.01 and not wfx_drawing_snow
	_snow_node.visible = show
	if not show:
		return
	var mat := _snow_node.material_override as ShaderMaterial
	var h := clampf(_camera.global_position.y - _ground, 140.0, 2000.0)
	var top := minf(h * 0.85, 560.0)
	_box.step(clampf(h * 2.0, 560.0, 2200.0), top, SNOW_WIND * (1.0 + 3.0 * SNOW_GUST * 0.375), dt)
	var span := _box.span
	mat.set_shader_parameter("ceiling", _ground + top)
	mat.set_shader_parameter("box_min", Vector3(_look.x - span * 0.5, _ground - 20.0, _look.z - span * 0.5))
	mat.set_shader_parameter("box_size", Vector3(span, _box.height + 20.0, span))
	mat.set_shader_parameter("wind", SNOW_WIND)
	mat.set_shader_parameter("drift", _box.drift)
	mat.set_shader_parameter("opacity", SNOW_OPACITY * _box.fade)
	mat.set_shader_parameter("gust", SNOW_GUST)
	mat.set_shader_parameter("px_world", _px_world())
	mat.set_shader_parameter("visible_fraction", _snow_alpha * detail * _box.crowd)
	mat.set_shader_parameter("light", Vector3(0.95, 0.97, 1.02))
	mat.set_shader_parameter("flash", 0.0)
	mat.set_shader_parameter("time", _time)


func _px_world() -> float:
	var h := float(get_viewport().get_visible_rect().size.y)
	return 2.0 * tan(deg_to_rad(_camera.fov) * 0.5) / maxf(h, 1.0)
