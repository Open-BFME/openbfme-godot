## A save keeps the glow of the units (GameClient/ClientSaveState.h): Faramir's leadership lights up his hordes, the game is saved in the middle of a
## fade, and the loaded game shows the same buffs before its first frame and goes on with them. Needs the retail files, no window:
##
##   ROTWK_INSTALL=... BFME2_INSTALL=... godot --headless --path godot --script res://tests/buff_save_test.gd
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


## object, type, template, fade state and opacity of every buff
func _buffs(world: Node3D) -> PackedStringArray:
	var out := PackedStringArray()
	for b: Dictionary in world.get_buff_state().buffs:
		out.append("%d %d %s %d %.9f" % [b.object, b.type, b.thing, b.state, b.opacity])
	return out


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
	var record := OS.get_user_data_dir().path_join("buff_save.replay") # only a recorded game can be saved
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
	var plain := OS.get_user_data_dir().path_join("buff_save_none.obfmesave")
	var path := OS.get_user_data_dir().path_join("buff_save.obfmesave")
	for i in 30:
		world.advance(1.0 / 30.0)
	_check(_buffs(world).is_empty(), "no buffs yet")
	_check(world.save_game(plain, {"description": "none"}).ok and _container(plain) == 2, "a game without buffs is saved as container 2")

	for i in 2:
		world.create_object("GondorFighterHorde", 3, home.x - 100.0 + 200.0 * i, home.y - 250.0, 0.0)
	world.debug_set_object_rank(world.create_object("GondorFaramir", 3, home.x, home.y - 200.0, 0.0), 10)
	var waited := 0
	while _buffs(world).is_empty() and waited < 600:
		world.advance(1.0 / 30.0)
		waited += 1
	for i in 4:
		world.advance(1.0 / 30.0) # into the fade in
	var before := _buffs(world)
	print("BUFFSAVE %d buffs after %d drawn frames, first %s" % [before.size(), waited, before[0] if before.size() > 0 else "-"])
	_check(before.size() > 10, "the hordes glow (%d buffs)" % before.size()) # tolerance: the members in reach; the list itself is compared exactly below
	var fading := 0
	for b: Dictionary in world.get_buff_state().buffs:
		fading += 1 if b.state == 0 and b.opacity > 0.0 and b.opacity < 1.0 else 0
	_check(fading > 0, "some are in the middle of their fade (%d)" % fading)
	var saved: Dictionary = world.save_game(path, {"description": "glow"})
	_check(saved.ok, "saved: %s" % str(saved.get("error", "")))
	_check(_container(path) == 3, "with the client's part (container 3)")
	_check(_buffs(world) == before, "saving changes no buff")
	var later: Array = []
	for i in 60:
		world.advance(1.0 / 30.0)
		later.append(_buffs(world))

	_check(_load(world, path), "the save loads")
	var loaded := _buffs(world)
	_check(loaded == before, "every buff is back before the first frame (%d of %d)" % [loaded.size(), before.size()])
	_check(world.get_buff_state().errors.is_empty(), "no buff was refused")
	# the logic frame the save was made in was partly drawn, the loaded game starts at its beginning: the fades are compared until the next logic frame,
	# the set of buffs until the end
	var differing := 0
	for i in 60:
		world.advance(1.0 / 30.0)
		if i == 0:
			_check(_fades_go_on(before, _buffs(world)), "the first frame takes every fade on from where it was saved")
		differing += 0 if _names(_buffs(world)) == _names(later[i]) else 1
	_check(differing == 0, "the loaded game shows the unsaved game's buffs for 60 drawn frames (%d differ)" % differing)

	_check(_load(world, plain), "the save without buffs loads")
	_check(_buffs(world).is_empty(), "and shows none of the game before it")
	DirAccess.remove_absolute(path)
	DirAccess.remove_absolute(plain)
	DirAccess.remove_absolute(record)
	_finish(world)


## each saved fade in is past its opacity by at most the three steps a buff model's meshes make: none starts again, is gone or is full too early
func _fades_go_on(was: PackedStringArray, now: PackedStringArray) -> bool:
	var loaded := {}
	for b in now:
		var p := b.split(" ")
		loaded["%s %s %s" % [p[0], p[1], p[2]]] = p
	var seen := 0
	for b in was:
		var p := b.split(" ")
		if p[3] != "0":
			continue
		seen += 1
		var key := "%s %s %s" % [p[0], p[1], p[2]]
		if not loaded.has(key):
			print("fade of %s is gone" % key)
			return false
		var state: String = loaded[key][3]
		var step := float(loaded[key][4]) - float(p[4])
		if (state != "0" and state != "1") or step <= 0.0 or step > 3.0 / 12.0 + 0.0001:
			print("fade of %s: %s in state %s after %s" % [key, loaded[key][4], state, p[4]])
			return false
	return seen > 0


func _names(buffs: PackedStringArray) -> PackedStringArray:
	var out := PackedStringArray()
	for b in buffs:
		out.append(" ".join(b.split(" ").slice(0, 3)))
	return out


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
	print("BUFF SAVE %s: %d checks, %d failures" % ["PASS" if _failures == 0 else "FAIL", _checks, _failures])
	quit(0 if _failures == 0 else 1)
