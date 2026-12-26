## A save keeps the particle systems the effects made (GameClient/ClientSaveState.h): a trebuchet burns after its damage (TransitionDamageFX), the game is
## saved, and the loaded game's trebuchet burns on, its fire growing again from nothing as in retail. Needs the retail files, no window:
##
##   ROTWK_INSTALL=... BFME2_INSTALL=... godot --headless --path godot --script res://tests/particle_save_test.gd
extends SceneTree

var _failures := 0
var _checks := 0


func _initialize() -> void:
	_run.call_deferred()


func _check(ok: bool, what: String) -> void:
	_checks += 1
	print("  ok   " if ok else "  FAIL ", what)
	if not ok:
		_failures += 1


func _run() -> void:
	if OS.get_environment("ROTWK_INSTALL").is_empty() or OS.get_environment("BFME2_INSTALL").is_empty():
		print("SKIP: set ROTWK_INSTALL and BFME2_INSTALL")
		quit(77)
		return
	var fs: RefCounted = ClassDB.instantiate("RetailFileSystem")
	_check(fs.mount_retail().ok, "retail mount")
	var world: Node3D = ClassDB.instantiate("GameWorld")
	root.add_child(world)
	_check(world.setup(fs).ok, "world setup")
	var slots: Array = []
	for i in 8:
		slots.append({"state": 6 if i < 2 else 1, "name": "P%d" % i, "accepted": true, "color": i if i < 2 else -1,
			"start_pos": 1 - i if i < 2 else -1, "player_template": 3 if i < 2 else -1, "team": i})
	_check(world.prepare_new_game({"mode": "skirmish", "difficulty": 1, "map": "maps/map mp harlindon/map mp harlindon.map", "map_crc": 0,
		"map_size": 0, "map_mask": 0, "seed": 2723, "starting_cash": 4000, "slots": slots}).ok, "skirmish prepared")
	var record := OS.get_user_data_dir().path_join("particle_save.replay") # only a recorded game can be saved
	var started: Dictionary = world.start_new_game({"logic_thread": false, "test_hooks": true, "record": record})
	_check(started.ok, "skirmish started")
	var home: Dictionary = {}
	for id in world.get_object_ids():
		var object: Dictionary = world.get_object(id)
		if object.get("template", "") == "MenFortressCitadel" and object.get("owner", "") == started.start.local_player:
			home = object
	_check(not home.is_empty(), "the local player's fortress stands")
	if home.is_empty():
		_finish(world)
		return
	var path := OS.get_user_data_dir().path_join("particle_save.obfmesave")
	var x: float = home.x
	var y: float = home.y - 300.0
	var trebuchet: int = world.create_object("GondorTrebuchet", 3, x, y, 0.0)
	for i in 30:
		world.advance(1.0 / 30.0)
	var whole: Dictionary = world.get_particles_near(x, y, 60.0)
	var health: float = world.get_object(trebuchet).max_health
	while int(world.get_object(trebuchet).damage_state) < 2 and world.debug_damage_object(trebuchet, health * 0.05, 0).get("ok", false):
		world.advance(1.0 / 30.0)
	_check(int(world.get_object(trebuchet).damage_state) == 2, "the trebuchet is REALLYDAMAGED")
	for i in 150:
		world.advance(1.0 / 30.0)
	var burning: Dictionary = world.get_particles_near(x, y, 60.0)
	print("PARTICLESAVE whole %s, burning %s" % [whole, burning])
	_check(burning.systems > whole.systems and burning.particles > 0, "it burns (%s, whole %s)" % [burning, whole])
	var saved: Dictionary = world.save_game(path, {"description": "fire"})
	_check(saved.ok, "saved: %s" % str(saved.get("error", "")))
	_check(_container(path) == 3, "with the client's part (container 3)")
	for i in 150:
		world.advance(1.0 / 30.0)
	var later: Dictionary = world.get_particles_near(x, y, 60.0)

	_check(_load(world, path), "the save loads")
	var loaded: Dictionary = world.get_particles_near(x, y, 60.0)
	print("PARTICLESAVE unsaved later %s, loaded %s" % [later, loaded])
	_check(loaded.systems > 0 and loaded.particles == 0, "its fire is back before the first frame, without particles (%s)" % loaded)
	for i in 150:
		world.advance(1.0 / 30.0)
	var again: Dictionary = world.get_particles_near(x, y, 60.0)
	print("PARTICLESAVE loaded later %s" % again)
	_check(again.systems == later.systems and again.particles > 0, "and burns as in the game that was not saved (%s, %s)" % [again, later])
	DirAccess.remove_absolute(path)
	DirAccess.remove_absolute(record)
	_finish(world)


func _container(path: String) -> int:
	return FileAccess.get_file_as_bytes(path).decode_u32(8)


func _load(world: Node3D, path: String) -> bool:
	var prepared: Dictionary = world.prepare_save_load(path)
	if not prepared.ok:
		print("prepare: ", prepared.errors)
		return false
	var report: Dictionary = world.start_save_load({"logic_thread": false, "test_hooks": true})
	if not report.ok:
		print("start: ", report.errors)
		return false
	var step: Dictionary = world.save_load_step(1000)
	if step.state != "ready" or not (step.get("client_left_out", ["?"]) as Array).is_empty():
		print("step: ", step)
		return false
	return true


func _finish(world: Node3D) -> void:
	world.free()
	print("PARTICLE SAVE %s: %d checks, %d failures" % ["PASS" if _failures == 0 else "FAIL", _checks, _failures])
	quit(0 if _failures == 0 else 1)
