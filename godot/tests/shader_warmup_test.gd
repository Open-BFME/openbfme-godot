## The first time something is drawn must not stop the picture (engine/src/GodotDevice/GodotShaderWarmup.h): a skirmish of two Men players is loaded on
## the real client, then a battle's things appear for the first time: infantry and cavalry hordes, a hero whose leadership puts its
## glow on them, and a building shot down to REALLYDAMAGED with its fires. Godot must build no pipeline for them while the frame waits. Needs a
## GPU/window and the retail files:
##
##   ROTWK_INSTALL=... BFME2_INSTALL=... godot --path godot --script res://tests/shader_warmup_test.gd
##
## With OPENBFME_NO_SHADER_WARMUP=1 the last check fails (the control). A headless run prints SKIP (exit 77).
extends SceneTree

const HORDES := ["GondorFighterHorde", "GondorArcherHorde", "GondorKnightHorde"]
const LEADER := "GondorFaramir" # Upgrade_FaramirLeadership with the ranks: FX_GenericLeadership
const BUILDING := "GondorBarracks"

var _failures := 0
var _checks := 0
var _world: Node3D


func _initialize() -> void:
	_run.call_deferred()


func _check(ok: bool, what: String) -> void:
	_checks += 1
	print("  ok   " if ok else "  FAIL ", what)
	if not ok:
		_failures += 1


## Godot's counts of the pipelines a drawn thing had to wait for (the ones made ahead of drawing, in the background, are not in them)
func _pipelines() -> int:
	return int(Performance.get_monitor(Performance.PIPELINE_COMPILATIONS_SURFACE)) + int(Performance.get_monitor(Performance.PIPELINE_COMPILATIONS_DRAW))


func _settle(frames: int) -> void:
	for i in frames:
		_world.advance(1.0 / 30.0)
		await process_frame


func _run() -> void:
	if DisplayServer.get_name() == "headless":
		print("SKIP: shader warm-up needs a display")
		quit(77)
		return
	if OS.get_environment("ROTWK_INSTALL").is_empty() or OS.get_environment("BFME2_INSTALL").is_empty():
		print("SKIP: set ROTWK_INSTALL and BFME2_INSTALL")
		quit(77)
		return
	var fs: RefCounted = ClassDB.instantiate("RetailFileSystem")
	_check(fs.mount_retail().ok, "retail mount")
	_world = ClassDB.instantiate("GameWorld")
	root.add_child(_world)
	_check(_world.setup(fs).ok, "world setup")
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.make_current()
	var slots: Array = []
	for i in 8:
		slots.append({"state": 6 if i < 2 else 1, "name": "P%d" % i, "accepted": true, "color": i if i < 2 else -1,
			"start_pos": 1 - i if i < 2 else -1, "player_template": 3 if i < 2 else -1, "team": i})
	_check(_world.prepare_new_game({"mode": "skirmish", "difficulty": 1, "map": "maps/map mp harlindon/map mp harlindon.map", "map_crc": 0,
		"map_size": 0, "map_mask": 0, "seed": 2723, "starting_cash": 4000, "slots": slots}).ok, "skirmish prepared")
	var started: Dictionary = _world.start_new_game({"logic_thread": false, "test_hooks": true})
	_check(started.ok, "skirmish started %s" % [started.get("errors", [])])
	if not started.ok:
		quit(1)
		return
	var warmed: Dictionary = started.get("shader_warmup", {})
	print("SHADERWARMUP load: ", warmed.get("count"), " shaders, ", warmed.get("left"), " left, ", warmed.get("ms"), " ms")
	_check(camera.is_current(), "the camera of before the load is current again")
	_check(int(warmed.get("left", -1)) == 0, "the load drew every shader it collected")
	var local: Dictionary = {}
	for id in _world.get_object_ids():
		var object: Dictionary = _world.get_object(id)
		if object.get("template", "") == "MenFortressCitadel" and object.get("owner", "") == started.start.local_player:
			local = object
	_check(not local.is_empty(), "the local player's fortress stands")
	if local.is_empty():
		quit(1)
		return
	var sun := DirectionalLight3D.new() # as game.gd's _apply_lighting: after the load, with shadow maps
	root.add_child(sun)
	sun.rotation_degrees = Vector3(-50, 30, 0)
	load("res://scripts/object_shadows.gd").configure(sun, {"shadow_color": 0})
	camera.fov = 50.0
	camera.near = 10.0
	camera.far = 6000.0
	var ground: float = _world.get_ground_height(local.x, local.y)
	var at := Vector3(float(local.x), ground, -float(local.y))
	camera.position = at + Vector3(0, 700, 700)
	camera.look_at(at)
	await _settle(90) # the map itself
	var before := _pipelines()
	var worst := 0.0
	var glows := 0
	var drawn_before := int(_world.get_buff_state().drawn)
	for i in HORDES.size():
		_check(_world.create_object(HORDES[i], 3, local.x - 200.0 + 200.0 * i, local.y - 250.0, 0.0) > 0, "%s is on the map" % HORDES[i])
	var leader: int = _world.create_object(LEADER, 3, local.x, local.y - 200.0, 0.0)
	_check(leader > 0, "%s is on the map" % LEADER)
	_world.debug_set_object_rank(leader, 10)
	var building: int = _world.create_object(BUILDING, 3, local.x + 350.0, local.y, 0.0)
	await _settle(30)
	var health := float(_world.get_object(building).get("max_health", 0.0))
	_check(health > 0.0, "%s is on the map" % BUILDING)
	for step in 17:
		_world.debug_damage_object(building, health * 0.05, 0)
		var t := Time.get_ticks_usec()
		await _settle(8)
		glows = maxi(glows, int(_world.get_buff_state().get("count", 0)))
		worst = maxf(worst, (Time.get_ticks_usec() - t) / 8000.0)
	_check(int(_world.get_object(building).get("damage_state", 0)) == 2, "the building is REALLYDAMAGED")
	_check(glows > 0, "the leadership glow is on the units (%d)" % glows)
	var drawn := int(_world.get_buff_state().drawn) - drawn_before
	_check(drawn > 0, "and it is drawn, not only counted (%d)" % drawn)
	var built := _pipelines() - before
	print("SHADERWARMUP battle: %d pipelines built while drawing, slowest 8 frames %.1f ms each" % [built, worst])
	_check(built == 0, "nothing in the battle waited for a pipeline (%d did)" % built)
	_world.free()
	print("SHADER WARMUP %s: %d checks, %d failures" % ["PASS" if _failures == 0 else "FAIL", _checks, _failures])
	quit(0 if _failures == 0 else 1)
