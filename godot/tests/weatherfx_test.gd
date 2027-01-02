## Lane WEATHERFX-1: the Enhanced look's weather (scripts/weather_fx.gd) against a stub GameWorld, no retail data and no renderer readback:
##   * the Original look draws none of it: no node shown, every shader global 0, the vegetation sway left at 1;
##   * under Enhanced each of the nine effects shows in the weather that drives it, and alone shows only itself;
##   * a map without weather gets nothing, Low detail nothing, Medium half the drops and no mist;
##   * a strike brightens the game's sun for a moment (the models' flash) and always gives it back its energy;
##   * it only reads the world (get_weather_fx_state, get_weather_fx_ground: neither waits for the logic worker) and sets the drawn sway: no other GameWorld call (the simulation is untouched);
##   * the snow grade (more tone-mapping contrast while it snows) only under Enhanced snow, undone when the look goes back to Original;
##   * the readability measures (scripts/weather_readability.gd) pass an unchanged frame and fail a washed-out one;
##   * lane WEATHERFX-2: no weather with no game running: the game's camera given up (the score screen, the menus) or the world hidden (the loading
##     screen) turns everything off, the node freed (the game left) too, and the camera back brings it back; screens_match (the menus' check) passes
##     the same screen and an animated one and fails specks, a grey veil and lit black bars.
##   godot --headless --path godot --script res://tests/weatherfx_test.gd
extends SceneTree

const WeatherFX := preload("res://scripts/weather_fx.gd")
const WeatherBox := preload("res://scripts/weather_box.gd")
const Readability := preload("res://scripts/weather_readability.gd")
const ALLOWED := ["get_weather_fx_state", "get_weather_fx_ground", "set_weather_fx_sway", "set_weather_fx_cover"]


class StubWorld extends Node3D:
	var state := {}
	var calls := {}
	var sway := 1.0
	var building_cover := 0.0

	func set_weather_fx_cover(amount: float) -> void:
		_note("set_weather_fx_cover")
		building_cover = amount

	func _note(m: String) -> void:
		calls[m] = int(calls.get(m, 0)) + 1

	func get_weather_fx_state() -> Dictionary:
		_note("get_weather_fx_state")
		return state

	func get_weather_fx_ground(_x: float, _y: float) -> float:
		_note("get_weather_fx_ground")
		return 10.0

	func set_weather_fx_sway(scale: float) -> void:
		_note("set_weather_fx_sway")
		sway = scale


var failures := 0
var env: Environment # the last run's environment (the snow grade)
var sun: DirectionalLight3D # the last run's sun (the strikes brighten it)
var max_sun := 0.0 # its highest energy in the run
var checks := 0


func check(ok: bool, what: String) -> void:
	checks += 1
	if not ok:
		failures += 1
		print("WEATHERFX TEST FAIL: ", what)


func weather_state(kind: String) -> Dictionary:
	var st := {"loaded": true, "weather": 0, "map_snowing": false, "snow_draw": false, "snow_particles": 0, "snow_spacing": 30.0, "snow_speed": 50.0,
		"snow_phase": 0, "wind": Vector2.ZERO, "cloud_active": false, "darkening": Color(0, 0, 0), "lightning": 0.0, "lightning_on": false,
		"has_lightning": false, "flashes": 0, "flash_position": Vector3.ZERO}
	match kind:
		"snow":
			st.map_snowing = true
			st.snow_draw = true
			st.snow_particles = 24000
		"rain":
			st.weather = 2
			st.snow_draw = true
			st.snow_particles = 34000
			st.has_lightning = true
		"darkness":
			st.weather = 1
			st.cloud_active = true
			st.darkening = Color(0.39, 0.39, 0.12)
		"unloaded":
			st = {}
	return st


## a WeatherFX over a stub world in `kind`'s weather, run `seconds` of 0.1 s frames; returns [fx, world]
func run(kind: String, enhanced: bool, only: PackedStringArray = PackedStringArray(), detail := 1.0, seconds := 9.0) -> Array:
	var world := StubWorld.new()
	world.state = weather_state(kind)
	root.add_child(world)
	var cam := Camera3D.new()
	root.add_child(cam)
	cam.current = true # the game's camera draws the window (game.gd _enter_game): a live game (weather_fx.gd live())
	cam.global_position = Vector3(500, 420, 500)
	cam.look_at(Vector3(500, 10, 0))
	WeatherFX.look_enhanced = enhanced
	var fx = WeatherFX.new()
	env = Environment.new()
	sun = DirectionalLight3D.new()
	sun.light_energy = 1.0
	root.add_child(sun)
	max_sun = 1.0
	fx.setup(world, cam, null, only, env, sun)
	fx.detail = detail
	root.add_child(fx)
	fx.set_process(false)
	var t := 0.0
	while t < seconds:
		fx._process(0.1)
		max_sun = maxf(max_sun, sun.light_energy)
		t += 0.1
	return [fx, world, cam, sun]


func done(r: Array) -> void:
	for n in r:
		n.queue_free()


func g(fx, name: String) -> float:
	return float(fx.globals.get(name, 0.0))


func all_off(fx, world, label: String) -> void:
	var rep: Dictionary = fx.report()
	check(not rep.active, label + ": not active")
	for k in rep.drawn:
		check(not rep.drawn[k], "%s: %s not drawn" % [label, k])
	for name in WeatherFX.GLOBALS:
		if name != "wfx_cloud_offset":
			check(g(fx, name) == 0.0, "%s: %s is 0 (%s)" % [label, name, fx.globals.get(name)])
	check(fx.globals.get("wfx_tree_gust", Vector4.ZERO) == Vector4.ZERO, label + ": no tree eddies")
	check(world.building_cover == 0.0, label + ": no building cover")
	check(world.sway == 1.0, label + ": the vegetation sway stays 1")
	check(not env.adjustment_enabled and env.adjustment_color_correction == null and env.adjustment_saturation == 1.0, label + ": rain grade released")
	check(sun.light_energy == 1.0, label + ": the sun at its own energy")
	check(is_equal_approx(env.tonemap_agx_contrast, WeatherFX.AGX_CONTRAST) and is_equal_approx(env.tonemap_agx_white, WeatherFX.AGX_WHITE),
		label + ": no snow grade")


## the shown parts of each effect in its weather: a Callable(fx, world) -> bool
func shows(effect: String) -> Array:
	match effect:
		"rain": return ["rain", func(fx, _w): return fx.report().drawn.rain]
		"wet": return ["rain", func(fx, _w): return g(fx, "wfx_wet") > 0.0]
		"ripples": return ["rain", func(fx, _w): return g(fx, "wfx_ripples") > 0.0]
		"storm": return ["rain", func(fx, _w): return int(fx.report().strikes) > 0 and max_sun > 1.0]
		"snow": return ["snow", func(fx, _w): return fx.report().drawn.snow]
		"snowcover": return ["snow", func(fx, _w): return g(fx, "wfx_snow") > 0.0]
		"clouds": return ["darkness", func(fx, _w): return g(fx, "wfx_clouds") > 0.0]
		"mist": return ["darkness", func(fx, _w): return fx.report().drawn.mist and g(fx, "wfx_gloom") > 0.0]
		"wind": return ["rain", func(_fx, w): return w.sway > 1.0]
	return []


func _initialize() -> void:
	_run_all.call_deferred() # the nodes must be inside the tree (the root enters it after _initialize)


## the box falling snow and rain wrap in: a drop's place may never depend on the running time times a changing wind, or on a box size that
## follows the camera frame by frame
func _weather_box() -> void:
	var box := WeatherBox.new(560.0, 2200.0, 0.425, 560.0, 20.0)
	var late := 0.0
	for i in 60000: # 1,000 s at 60 frames a second, the wind turning all the time
		var before: Vector2 = box.drift
		box.step(700.0, 297.0, Vector2(20.0, 10.0) * sin(i * 0.01), 1.0 / 60.0)
		late = maxf(late, (box.drift - before).length() * 60.0)
	check(late < 23.0, "box: after 1,000 s the wind still carries the drops at its own speed (%.1f units/s)" % late)
	var size: float = box.span
	check(size >= 700.0, "box: it covers the view (%.0f)" % size)
	for i in 600:
		box.step(700.0 + 60.0 * sin(i * 0.1), 297.0, Vector2.ZERO, 1.0 / 60.0)
	check(box.span == size and box.fade == 1.0, "box: panning over hills keeps its size and shows the drops")
	var visible_jump := false
	var thin := 0.0
	for i in 600:
		var was: float = box.span
		var fade: float = box.fade
		var wide := 700.0 + 2.5 * i
		var top := minf(wide * 0.425, 560.0)
		box.step(wide, top, Vector2.ZERO, 1.0 / 60.0)
		var made: float = box.crowd * WeatherBox.CROWD / (box.span * box.span * (box.height + 20.0))
		thin = maxf(thin, absf(made * wide * wide * (top + 20.0) - 1.0) if box.fade == 1.0 else 0.0)
		visible_jump = visible_jump or (box.span != was and fade > 0.2)
	check(not visible_jump and box.span == 2200.0, "box: zooming out changes the size only while the drops are faded out")
	check(thin < 0.01, "box: the snow is as dense at every zoom (off by %.3f)" % thin)
	for i in 60:
		box.step(2200.0, 560.0, Vector2.ZERO, 1.0 / 60.0)
	check(box.fade == 1.0, "box: the drops come back")
	# zooming all the way in and out again, with the sizes the three callers use: [box, lowest camera, width and height per camera height, highest]
	for c in [[WeatherBox.new(560.0, 2200.0, 0.425, 560.0, 20.0), 140.0, 2.0, 0.85, 560.0, 20.0, 560.0, 2200.0],
			[WeatherBox.new(600.0, 2400.0, 0.45, 600.0, 20.0), 150.0, 2.0, 0.9, 600.0, 20.0, 600.0, 2400.0],
			[WeatherBox.new(700.0, 2600.0, 0.6 / 2.2, 450.0, 40.0), 150.0, 2.2, 0.6, 450.0, 40.0, 700.0, 2600.0]]:
		var b: WeatherBox = c[0]
		var worst := 0.0
		for i in 6000:
			var h: float = lerpf(c[1], 1300.0, 0.5 + 0.5 * cos(i * TAU / 3000.0))
			var wide: float = clampf(h * c[2], c[6], c[7])
			var top: float = minf(h * c[3], c[4])
			b.step(wide, top, Vector2.ZERO, 1.0 / 60.0)
			if b.fade == 1.0:
				worst = maxf(worst, absf(b.crowd * WeatherBox.CROWD * wide * wide * (top + c[5]) / (b.span * b.span * (b.height + c[5])) - 1.0))
		check(worst < 0.01, "box %d: as dense zoomed fully in as out (off by %.3f)" % [int(c[6]), worst])
	var code: String = (load("res://shaders/weather_rain.gdshader") as Shader).code
	check(not code.contains("t * w") and code.contains("drift"), "shader: no drop is placed by time * wind")


func _weather_front_handoff() -> void:
	var r := run("rain", true, PackedStringArray(), 1.0, 0.0)
	var fx = r[0]
	var world = r[1]
	var axis := Vector3(-0.003, 0.0, 12.0)
	world.state.front = axis
	fx._process(0.1)
	check(fx.globals.storm_axis == axis, "rain uses caster edge")
	fx._process(0.5)
	check(fx.globals.storm_clock.x == 0.5, "rain tracks slow frames")
	world.state = weather_state("clear")
	world.state.weather = 4
	world.state.cloud_break = true
	world.state.front = Vector3(0.003, 0, 0)
	fx._process(0.5)
	check(fx.globals.light_axis == axis and fx.globals.light_clock.z == 4.0, "sun follows outgoing rain")
	check(fx._shafts.visible, "Cloud Break lights the air")
	check(fx.globals.storm_clock.y == 0.5, "rain drains during sunshine")
	world.state = weather_state("darkness")
	world.state.front = axis
	fx._process(0.5)
	check(fx._shafts.visible and fx.globals.sunbeam_clock.z < 1.0, "Darkness fades out the shafts")
	check(fx.globals.light_clock == Vector3(0, -1, 3), "Darkness takes over daylight")
	world.state = weather_state("clear")
	fx._process(4.0)
	check(fx.globals.light_clock.y == 4.0 and fx.globals.wfx_gloom == 0.025, "far shadow survives local release")
	fx._process(11.0)
	check(fx.globals.wfx_gloom == 0.0, "no residual tint after release")
	check(fx.globals.light_clock == Vector3.ZERO, "light clears after crossing the far edge")
	done(r)


func _precipitation_handoff() -> void:
	for start_snow in [false, true]:
		var r := run("rain", true, PackedStringArray(), 1.0, 0.0)
		var fx = r[0]
		var world = r[1]
		world.state.front = Vector3(0.01, 0, 0)
		world.state.blizzard = start_snow
		fx._process(0.0)
		fx._process(20.0)
		world.state.blizzard = not start_snow
		fx._process(0.0)
		fx._process(8.0)
		check(fx._rain == 1.0 and fx._blizzard == 1.0, "keep outgoing population ahead of the replacement")
		check(fx._rain_node.visible and fx._snow_node.visible, "draw both sides of the front")
		check(fx.globals.storm_previous.w == 28.0, "preserve original emission clock")
		fx._process(2.0)
		world.state.blizzard = start_snow
		fx._process(0.0)
		check(fx.globals.storm_older.w == 30.0 and fx.globals.storm_previous.w == 10.0, "second reversal before crossing finishes")
		fx._process(12.0)
		check(fx._rain_node.visible and fx._snow_node.visible, "both emitters run when the front reaches the far edge")
		fx._process(4.9)
		check(fx.globals.storm_previous != Vector4.ZERO, "far edge gets the full overlap")
		fx._process(0.1)
		check(fx.globals.storm_previous == Vector4.ZERO and fx.globals.storm_older == Vector4.ZERO, "retire earlier boundaries")
		check(fx._rain_node.visible != start_snow and fx._snow_node.visible == start_snow, "retire only outgoing particles")
		done(r)


func _weather_audio_front() -> void:
	var fx := WeatherFX.new()
	var axis := Vector3(0.01, 0, 0)
	for kind in [1, 2, 1, 4]:
		fx._look = Vector3(1200, 0, 0)
		fx._blend_sound(kind, axis, 0.0)
		fx._blend_sound(kind, axis, 8.0)
		check(fx._sound_progress == 0.0, "old loop before local arrival")
		fx._look.x = 550.0
		for i in 5:
			fx._blend_sound(kind, axis, 0.1)
		check(is_equal_approx(fx._sound_progress, smoothstep(0.0, 5.0, 3.0)), "local five-second crossfade")
		fx._look.x = 0.0
		for i in 5:
			fx._blend_sound(kind, axis, 0.1)
		check(fx._sound_progress == 1.0, "new loop behind the front")
		fx._look.x = 1200.0
		fx._blend_sound(kind, axis, 0.1)
		check(fx._sound_progress == 0.8, "no abrupt cut on camera jump")
		for i in 5:
			fx._blend_sound(kind, axis, 0.1)
		check(fx._sound_progress == 0.0, "return to outgoing loop")
	fx.free()


func _lighting_handoffs() -> void:
	var fx := WeatherFX.new()
	var axis := Vector3(0.01, 0, 0)
	fx._look = Vector3(600, 0, 0)
	for kind in [1, 2, 1, 3, 4, 3, 2]:
		var before: Vector3 = fx._lighting
		var target: Vector3 = WeatherFX.LIGHTING[kind]
		fx._blend_lighting(kind, axis, 0.0)
		fx._blend_lighting(kind, axis, 6.0)
		check(fx._lighting == before, "no brightness reset ahead of front")
		var previous := before.x
		var monotone := true
		var duration := fx._lighting_duration
		for i in 120:
			fx._blend_lighting(kind, axis, duration / 120.0)
			var value: float = fx._lighting.x
			monotone = monotone and (value - previous) * (target.x - before.x) >= 0.0
			previous = value
			if i == 59:
				check(fx._lighting == before.lerp(target, 0.5), "direct midpoint for %d" % kind)
		check(monotone and fx._lighting == target, "monotone to target %d" % kind)
	fx._blend_lighting(3, Vector3.ZERO, 0.0)
	fx._blend_lighting(3, Vector3.ZERO, 1.5)
	var interrupted: Vector3 = fx._lighting
	fx._blend_lighting(1, Vector3.ZERO, 0.0)
	check(fx._lighting == interrupted, "interrupted lighting is continuous")
	fx.free()


func _run_all() -> void:
	_weather_audio_front()
	_lighting_handoffs()
	_precipitation_handoff()
	_weather_front_handoff()
	_weather_box()
	await process_frame
	# the Original look: nothing in any weather
	for kind in ["snow", "rain", "darkness"]:
		var r := run(kind, false)
		all_off(r[0], r[1], "original " + kind)
		done(r)
	# no weather, Low detail: nothing
	var none := run("unloaded", true)
	all_off(none[0], none[1], "enhanced without weather")
	done(none)
	var low := run("rain", true, PackedStringArray(), 0.0)
	all_off(low[0], low[1], "enhanced at Low detail")
	done(low)
	# each effect on under Enhanced in its weather, alone and with the others; alone, the other effects stay off
	for effect in WeatherFX.EFFECTS:
		var sh := shows(effect)
		var r := run(sh[0], true)
		check(sh[1].call(r[0], r[1]), "enhanced %s: %s shows with every effect on" % [sh[0], effect])
		done(r)
		var only := PackedStringArray([effect])
		if effect == "ripples":
			only.append("wet") # the rings are drawn in the wet ground's puddles
		r = run(sh[0], true, only)
		check(sh[1].call(r[0], r[1]), "enhanced %s: %s shows alone" % [sh[0], effect])
		for other in WeatherFX.EFFECTS:
			if not only.has(other):
				var osh := shows(other)
				if osh[0] == sh[0]:
					check(not osh[1].call(r[0], r[1]), "enhanced %s: %s alone leaves %s off" % [sh[0], effect, other])
		for m in r[1].calls:
			check(ALLOWED.has(m), "enhanced %s: only reads the world (called %s)" % [sh[0], m])
		done(r)
	# The real client reuses Weather/Snow for rain. The stub normally lacks this node.
	var transition := run("snow", true)
	var fx = transition[0]
	var weather := Node3D.new()
	weather.name = "Weather"
	transition[1].add_child(weather)
	var native := MultiMeshInstance3D.new()
	native.name = "Snow"
	native.layers = 5
	weather.add_child(native)
	fx._process(0.1)
	check(native.layers == 5 and not fx._snow_node.visible and fx.drawing_snow(), "only authored flakes on a snow map")
	check(g(fx, "wfx_snow") > 0.0 and fx.report().grade == 1.0, "map snow retains cover and grading")
	transition[1].state = weather_state("rain")
	transition[1].state.snow_draw = false
	fx._process(0.1)
	var drops: MultiMesh = fx._rain_node.multimesh
	var mat: ShaderMaterial = fx._rain_node.material_override
	check(fx.report().rain == 0.0 and not fx._rain_node.visible, "no drops on the cast frame")
	for i in 5:
		fx._process(0.1)
	check(is_equal_approx(fx.report().rain, 0.005), "half a percent at half a second")
	for i in 5:
		fx._process(0.1)
	var initial := drops.visible_instance_count
	var opacity: float = mat.get_shader_parameter("opacity")
	check(is_equal_approx(fx.report().rain, 0.01) and fx._rain_node.visible, "one percent at one second")
	var cam: Camera3D = transition[2]
	var plane: Vector3 = fx._entry_plane()
	for depth in [200.0, 450.0, 650.0]:
		var pos := cam.global_position + Vector3(0, 0, -depth)
		pos.y = plane.dot(Vector3(pos.x, pos.z, 1.0))
		check(absf(cam.unproject_position(pos).y + 2.0) < 0.01, "birth plane projects just above the top at depth %s" % depth) # tolerance: float projection round trip in pixels
	check(drops.use_custom_data, "rain stores the entry point for each newly emitted instance")
	var spawn_top: float = mat.get_shader_parameter("ceiling")
	var population: float = mat.get_shader_parameter("population")
	transition[2].global_position.y += 2.0
	fx._process(0.0)
	check(mat.get_shader_parameter("ceiling") == spawn_top and mat.get_shader_parameter("population") == population, "small zoom preserves particle age and flight height")
	transition[2].global_position.y -= 2.0
	transition[1].state.snow_draw = true
	for i in 30:
		fx._process(0.1)
	var midpoint := drops.visible_instance_count
	check(native.layers == 0 and not fx._snow_node.visible, "no second precipitation layer")
	check(is_equal_approx(fx.report().rain, 0.505), "rain reaches 50.5 percent after four seconds")
	for i in 30:
		fx._process(0.1)
	var peak := drops.visible_instance_count
	check(initial == roundi(peak * 0.01) and midpoint == roundi(peak * 0.505), "submitted instance counts follow the ramp")
	check(is_equal_approx(fx.report().rain, 1.0) and mat.get_shader_parameter("opacity") == opacity, "full count at seven seconds with constant opacity")
	transition[1].state = weather_state("snow")
	fx._process(0.1)
	check(native.layers == 5 and is_equal_approx(fx.report().rain, 0.9835), "reverse smoothly and restore authored snow")
	transition[1].state = weather_state("rain")
	transition[1].state.blizzard = true
	transition[1].state.flashes = 1
	var strikes: int = fx.report().strikes
	fx._process(0.1)
	check(fx._blizzard == 0.0, "blizzard also starts empty")
	for i in 10:
		fx._process(0.1)
	check(is_equal_approx(fx._blizzard, 0.01), "blizzard reaches one percent at one second")
	check(fx._snow_node.multimesh.use_custom_data, "blizzard stores the same viewport-relative entry points")
	for i in 50:
		fx._process(0.1)
	check(is_zero_approx(g(fx, "wfx_tree_snow")), "bare branches at six seconds")
	check(is_zero_approx(g(fx, "wfx_blizzard")), "bare ground at six seconds")
	for i in 20:
		fx._process(0.1)
	var gust: Vector4 = fx.globals.wfx_tree_gust
	var center: Vector2 = fx._snow_center
	var offset: Vector2 = fx._snow_pan - center / fx._snow_scale
	check(gust == Vector4(offset.x, offset.y, 1.0 / fx._snow_scale, 1.0), "full tree gust follows snow zoom")
	fx.effects["wind"] = false
	fx._process(0.0)
	check(fx.globals.wfx_tree_gust == Vector4.ZERO, "wind toggle stops gusts during blizzard")
	fx.effects["wind"] = true
	fx._process(0.0)
	check(fx.globals.wfx_tree_gust == gust, "wind toggle rejoins current swirl")
	check(fx._snow_node.visible and not fx._rain_node.visible and native.layers == 0, "blizzard replaces rain on a clear map")
	check(is_equal_approx(g(fx, "wfx_blizzard"), 4.5 / 38.0), "terrain starts at half the building rate")
	check(is_equal_approx(transition[1].building_cover, 4.5 / 19.0), "building timing at eight seconds")
	var emitted: int = fx._snow_emitted
	var capacity: int = fx._snow_node.multimesh.visible_instance_count
	for i in 100:
		fx._process(0.1)
		var elapsed := 2.0 + (i + 1) * 0.1
		check(is_equal_approx(transition[1].building_cover, minf(1.0, elapsed * 2.25 / 19.0)), "building cover follows its original curve")
		check(is_equal_approx(g(fx, "wfx_blizzard"), elapsed * 2.25 / 38.0), "ground builds at half speed")
		check(is_equal_approx(g(fx, "wfx_tree_snow"), (2.0 + (i + 1) * 0.1) / 18.0), "tree snow accumulates steadily past the terrain peak")
		if i == 59:
			check(is_equal_approx(g(fx, "wfx_blizzard"), 18.0 / 38.0), "still accumulating at 14 seconds")
		if i == 64:
			check(transition[1].building_cover == 1.0, "buildings reach full strength by 14.5 seconds")
		check(fx._snow_emitted > emitted, "full blizzard emits fresh flakes every tenth of a second") # tolerance: fractional frames can emit different integer counts
		emitted = fx._snow_emitted
	check(fx._snow_node.multimesh.visible_instance_count == capacity, "continuous snowfall reuses the same slots")
	check(fx.report().strikes == strikes and fx.report().flash == 0.0, "blizzard suppresses lightning")
	fx.detail = 0.0
	fx._process(0.1)
	check(native.layers == 0 and fx._snow_node.visible and not fx._rain_node.visible, "Low detail keeps snow in place of native rain")
	fx.detail = 1.0
	fx._process(0.0)
	check(is_equal_approx(g(fx, "wfx_blizzard"), 12.1 * 2.25 / 38.0), "terrain keeps accumulating after changing detail")
	fx._process(23.0 - fx._blizzard_age)
	check(g(fx, "wfx_blizzard") == 1.0, "terrain reaches full cover by 23 seconds")
	fx._process(24.0 - fx._blizzard_age)
	check(g(fx, "wfx_tree_snow") == 1.0, "tree mask reaches its capped maximum at 24 seconds")
	transition[1].state = weather_state("clear")
	fx._process(7.5)
	check(fx.globals.wfx_tree_gust == Vector4.ZERO, "tree gusts stop while accumulated snow melts")
	check(g(fx, "wfx_tree_snow") == 0.5, "tree snow melts over 15 seconds")
	check(transition[1].building_cover == 0.5, "buildings thaw with the terrain")
	check(g(fx, "wfx_blizzard") == 0.5, "half the accumulated snow remains after 7.5 seconds")
	fx._process(7.5)
	check(g(fx, "wfx_blizzard") == 0.0, "temporary snow clears after 15 seconds")
	transition[1].state = weather_state("rain")
	transition[1].state.blizzard = true
	transition[1].state.winter_terrain = true
	fx._process(0.1)
	fx._process(56.0)
	check(g(fx, "wfx_tree_snow") == 0.0, "winter foliage unchanged")
	check(g(fx, "wfx_blizzard") == 0.0, "a winter map never doubles its cover")
	transition[1].state.map_snowing = true
	fx._process(0.1)
	check(fx._snow_node.visible and native.layers == 5, "wind-driven blizzard over a snowy map keeps its native flakes")
	transition[1].state = weather_state("rain")
	fx._process(0.1)
	WeatherFX.look_enhanced = false
	fx._process(0.1)
	check(native.layers == 5 and not fx._rain_node.visible, "Original restores the authored precipitation mask")
	done(transition)
	# a weather drives only its own effects: no rain things in snow, no snow things in rain
	var snow := run("snow", true)
	check(env.tonemap_agx_contrast > WeatherFX.AGX_CONTRAST and env.tonemap_agx_white < WeatherFX.AGX_WHITE, "snow: the snow grade raises the contrast")
	check(not snow[0].report().drawn.rain and g(snow[0], "wfx_wet") == 0.0 and int(snow[0].report().strikes) == 0, "snow: no rain, wet ground or lightning")
	done(snow)
	var rain := run("rain", true)
	check(is_equal_approx(env.tonemap_agx_contrast, WeatherFX.AGX_CONTRAST), "rain: no snow grade")
	check(not rain[0].report().drawn.snow and g(rain[0], "wfx_snow") == 0.0, "rain: no flakes or snow cover")
	for node in [rain[0]._rain_node, rain[0]._snow_node, rain[0]._mist_node, rain[0]._bolt]:
		check(node.material_override.render_priority == WeatherFX.RENDER_PRIORITY, "%s lies over the particles drawn at once" % node.name)
	check(env.adjustment_enabled and env.adjustment_color_correction is GradientTexture1D, "rain grades only the 3D environment")
	check(is_equal_approx(env.adjustment_saturation, 0.76), "full rain cools and desaturates the scene")
	var full: int = rain[0]._rain_node.multimesh.visible_instance_count
	done(rain)
	# Medium: half the drops, no mist
	var med := run("rain", true, PackedStringArray(), 0.5)
	var half: int = med[0]._rain_node.multimesh.visible_instance_count
	check(half == roundi(full * 0.5), "Medium detail: half the drops (%s of %s)" % [half, full])
	check(not med[0].report().drawn.mist, "Medium detail: no mist")
	done(med)
	# switching back to Original in a game turns everything off at the next frame (the snow grade too)
	for kind in ["rain", "snow"]:
		var back := run(kind, true)
		WeatherFX.look_enhanced = false
		back[0]._process(0.1)
		all_off(back[0], back[1], kind + " after switching back to Original")
		done(back)
	# lane WEATHERFX-2: nothing outside a live game's 3D view, whatever the weather of the game that was played
	for kind in ["snow", "rain", "darkness"]:
		var left := run(kind, true)
		check(left[0].report().active, kind + ": active in the game")
		left[2].current = false # game.gd gives the camera up when the game is left (the score screen, then the menus)
		left[0]._process(0.1)
		all_off(left[0], left[1], kind + " with the game's camera given up (a menu)")
		left[2].current = true
		left[1].hide() # game.gd hides the world behind the loading screen
		left[0]._process(0.1)
		all_off(left[0], left[1], kind + " behind the loading screen (the world hidden)")
		left[1].show()
		for i in 30:
			left[0]._process(0.1)
		check(left[0].report().active, kind + ": back in the game it draws again")
		done(left)
	var gone := run("snow", true)
	check(env.tonemap_agx_contrast > WeatherFX.AGX_CONTRAST, "snow: the grade is on in the game")
	root.remove_child(gone[0])
	gone[0].free() # game.gd _remove_weather_fx: the game is left
	check(is_equal_approx(env.tonemap_agx_contrast, WeatherFX.AGX_CONTRAST) and is_equal_approx(env.tonemap_agx_white, WeatherFX.AGX_WHITE),
		"snow: the grade is off once the node is freed")
	for name in WeatherFX.GLOBALS:
		var v = RenderingServer.global_shader_parameter_get(name)
		check(v == null or (v is float and v == 0.0) or (v is Vector2 and v == Vector2.ZERO), "snow: %s is 0 once the node is freed (%s)" % [name, v])
	done([gone[1], gone[2], gone[3]])
	# the menus' check: the same screen passes, an animated one (b equals the later Original frame) passes, specks / a veil / lit bars fail
	var menu := Image.create(320, 180, false, Image.FORMAT_RGB8)
	for y in 180:
		for x in 320:
			var v := 0.0 if x < 40 or x >= 280 else 0.2 + 0.4 * float((x / 9 + y / 7) % 2)
			menu.set_pixel(x, y, Color(v, v * 0.95, v * 0.9))
	check(Readability.screens_match(menu, menu.duplicate(), menu).ok, "menus: the same screen passes")
	var later := menu.duplicate()
	for x in range(100, 140):
		later.set_pixel(x, 50, Color(1, 1, 1))
	check(Readability.screens_match(menu, later.duplicate(), later).ok, "menus: an animated pixel the later Original frame shows too passes")
	var specks := menu.duplicate()
	for i in 400:
		specks.set_pixel((i * 37) % 320, (i * 53) % 180, Color(1, 1, 1))
	var sm: Dictionary = Readability.screens_match(menu, specks, menu)
	check(not sm.ok and sm.why.contains("specks"), "menus: white specks over the screen fail (%s)" % sm.why)
	var bars := menu.duplicate()
	for y in 180:
		for x in 40:
			bars.set_pixel(x, y, Color(0.08, 0.08, 0.08))
	var bm: Dictionary = Readability.screens_match(menu, bars, menu)
	check(not bm.ok and bm.why.contains("black pixels"), "menus: lit black bars fail (%s)" % bm.why)
	var grey := menu.duplicate()
	for y in 180:
		for x in 320:
			grey.set_pixel(x, y, grey.get_pixel(x, y).lerp(Color(0.6, 0.6, 0.6), 0.2))
	check(not Readability.screens_match(menu, grey, menu).ok, "menus: a grey veil over the menu fails")
	# lane INGAMEBG-1: an in-game panel's backdrop: the dark in-game background (the battlefield dimmed) passes, a cream veil and a pale globe fail
	var field := Image.create(320, 180, false, Image.FORMAT_RGB8)
	for y in 180:
		for x in 320:
			var v := 0.2 + 0.3 * float((x / 6 + y / 5) % 2)
			field.set_pixel(x, y, Color(v, v * 0.85, v * 0.6))
	var dimmed := field.duplicate()
	var veiled := field.duplicate()
	for y in 180:
		for x in 320:
			var c := field.get_pixel(x, y)
			dimmed.set_pixel(x, y, c * 0.25 + Color(0.02, 0.03, 0.03))
			veiled.set_pixel(x, y, c.lerp(Color(0.96, 0.86, 0.75), 0.8))
	check(Readability.panel_backdrop(field, dimmed, "pause").ok, "panels: the battlefield dimmed behind the pause menu passes (%s)" % Readability.panel_backdrop(field, dimmed, "pause").why)
	var pv: Dictionary = Readability.panel_backdrop(field, veiled, "pause")
	check(not pv.ok and pv.why.contains("veil"), "panels: a cream veil behind the pause menu fails (%s)" % pv.why)
	check(not Readability.panel_backdrop(field, field.duplicate(), "pause").ok, "panels: no backdrop at all (the battlefield as it is) fails")
	check(Readability.panel_backdrop(field, dimmed, "powers").ok, "panels: a dark globe on the dimmed battlefield passes")
	var pale := dimmed.duplicate()
	for y in range(108, 128):
		for x in range(138, 182):
			pale.set_pixel(x, y, Color(0.9, 0.88, 0.8))
	var pg: Dictionary = Readability.panel_backdrop(field, pale, "powers")
	check(not pg.ok and pg.why.contains("globe"), "panels: a pale globe fails (%s)" % pg.why)
	# the readability measures: the same frame passes, a washed-out one (a grey veil over the playfield) fails
	var img := Image.create(320, 180, false, Image.FORMAT_RGB8)
	for y in 180:
		for x in 320:
			var v := 0.3 + 0.3 * float((x / 6 + y / 6) % 2) + 0.05 * sin(x * 0.7)
			img.set_pixel(x, y, Color(v, v * 0.9, v * 0.7))
	var units := [Vector2(200, 90), Vector2(250, 60)]
	var a: Dictionary = Readability.measure(img, units)
	check(Readability.compare(a, a).fails.is_empty(), "readability: an unchanged frame passes")
	var veil := img.duplicate()
	for y in 180:
		for x in 320:
			veil.set_pixel(x, y, veil.get_pixel(x, y).lerp(Color(0.8, 0.82, 0.86), 0.5))
	var w: Dictionary = Readability.compare(a, Readability.measure(veil, units))
	check(not w.fails.is_empty(), "readability: a grey veil fails (%s)" % [w.ratios])
	var dark := img.duplicate()
	dark.adjust_bcs(0.5, 1.0, 1.0)
	check(not Readability.compare(a, Readability.measure(dark, units)).fails.is_empty(), "readability: a frame at half brightness fails")
	# a sampler global that is set again makes the renderer build every material and model that reads it again: once a game, not once a frame
	var sets: int = WeatherFX.noise_sets
	var clear := run("clear", true)
	check(clear[0].report().frames > 50 and WeatherFX.noise_sets == sets + 1, "%d frames hand the noise texture over once (%d)" % [clear[0].report().frames,
		WeatherFX.noise_sets - sets])
	done(clear)
	WeatherFX.look_enhanced = false
	print("WEATHERFX TEST: %d checks, %d failed" % [checks, failures])
	quit(1 if failures > 0 else 0)
