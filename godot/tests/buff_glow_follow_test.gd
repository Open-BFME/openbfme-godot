## A buff's glow stands on its unit in every drawn frame, also with the logic on its worker thread (GameWorld::placeBuffs): Faramir and the hordes his
## leadership lights up walk, and after each frame every glow must be where its drawable is. Needs a GPU/window and the retail files:
##
##   ROTWK_INSTALL=... BFME2_INSTALL=... godot --path godot --script res://tests/buff_glow_follow_test.gd
##
## A headless run prints SKIP (exit 77).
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
	if DisplayServer.get_name() == "headless":
		print("SKIP: the glows need a display")
		quit(77)
		return
	if OS.get_environment("ROTWK_INSTALL").is_empty() or OS.get_environment("BFME2_INSTALL").is_empty():
		print("SKIP: set ROTWK_INSTALL and BFME2_INSTALL")
		quit(77)
		return
	var fs: RefCounted = ClassDB.instantiate("RetailFileSystem")
	_check(fs.mount_retail().ok, "retail mount")
	for threaded: bool in [false, true]:
		await _walk(fs, threaded)
	print("BUFF GLOW FOLLOW %s: %d checks, %d failures" % ["PASS" if _failures == 0 else "FAIL", _checks, _failures])
	quit(0 if _failures == 0 else 1)


func _walk(fs: RefCounted, threaded: bool) -> void:
	var how := "worker thread" if threaded else "one thread"
	var world: Node3D = ClassDB.instantiate("GameWorld")
	root.add_child(world)
	_check(world.setup(fs).ok, "%s: world setup" % how)
	var slots: Array = []
	for i in 8:
		slots.append({"state": 6 if i < 2 else 1, "name": "P%d" % i, "accepted": true, "color": i if i < 2 else -1,
			"start_pos": 1 - i if i < 2 else -1, "player_template": 3 if i < 2 else -1, "team": i})
	_check(world.prepare_new_game({"mode": "skirmish", "difficulty": 1, "map": "maps/map mp harlindon/map mp harlindon.map", "map_crc": 0,
		"map_size": 0, "map_mask": 0, "seed": 2723, "starting_cash": 4000, "slots": slots}).ok, "%s: skirmish prepared" % how)
	# Exercise both preload paths. The local skirmish path used to defer every glow to its first cast.
	var started: Dictionary = world.start_new_game({"logic_thread": threaded, "warm_match_view": threaded, "test_hooks": true})
	_check(started.ok, "%s: skirmish started" % how)
	var ready: PackedStringArray = started.timings_ms.get("ready_glows", PackedStringArray())
	for model in ["EXPosBuff", "EXLeaderbuff", "EXDebuff"]:
		_check(ready.count(model) == 1, "%s: %s ready once before gameplay" % [how, model])
	var home: Dictionary = {}
	for id in world.get_object_ids():
		var object: Dictionary = world.get_object(id)
		if object.get("template", "") == "MenFortressCitadel" and object.get("owner", "") == started.start.local_player:
			home = object
	_check(not home.is_empty(), "%s: the local player's fortress stands" % how)
	if home.is_empty():
		world.free()
		return
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.make_current()
	camera.far = 6000.0
	var at := Vector3(float(home.x), world.get_ground_height(home.x, home.y), -float(home.y))
	camera.position = at + Vector3(0, 700, 700)
	camera.look_at(at)
	var walkers := PackedInt64Array()
	for i in 2:
		walkers.append(world.create_object("GondorFighterHorde", 3, home.x - 100.0 + 200.0 * i, home.y - 250.0, 0.0))
	var leader: int = world.create_object("GondorFaramir", 3, home.x, home.y - 200.0, 0.0)
	walkers.append(leader)
	world.debug_set_object_rank(leader, 10)
	for i in 90:
		world.advance(1.0 / 60.0)
		await process_frame
	world.order_move(walkers, home.x + 500.0, home.y - 450.0)
	var first := {}
	var walked := 0.0
	var lag := 0.0
	var seen := 0
	for i in 240:
		world.advance(1.0 / 60.0) # two drawn frames for each logic frame: the drawables stand between two of them
		for b: Dictionary in world.get_buff_state().buffs:
			if not b.has("lag"):
				continue
			seen += 1
			lag = maxf(lag, b.lag)
			if not first.has(b.instance):
				first[b.instance] = b.position
			walked = maxf(walked, first[b.instance].distance_to(b.position))
		await process_frame
	print("BUFFGLOW %s: %d glows seen, walked %.1f, furthest from its unit %.3f" % [how, seen, walked, lag])
	_check(int(world.get_buff_state().drawn) > 0, "%s: glows are drawn" % how)
	_check(walked > 50.0, "%s: the glows walk with their units (%.1f)" % [how, walked])
	_check(lag < 0.001, "%s: every glow stands on its unit in every frame (%.3f)" % [how, lag])
	camera.free()
	world.free()
