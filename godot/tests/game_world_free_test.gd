## Leaving the program with a game running frees the GameWorld node: its children go first (NOTIFICATION_PREDELETE), the C++ destructor runs after them.
## What the game plays on a child (LiveFX and the weather on the effect player) has to leave it before that. FXPlayer reports an owner that did not.
##
##   godot --headless --path godot --script res://tests/game_world_free_test.gd
## Needs ROTWK_INSTALL and BFME2_INSTALL (prints SKIP and exits 77 without). Exit codes: 0 pass, 1 fail, 77 skip.
extends SceneTree

class Reports extends Logger:
	var _mutex := Mutex.new()
	var _found: Array[String] = []

	func _log_error(_function: String, _file: String, _line: int, code: String, rationale: String, _notify: bool, _type: int, _traces: Array[ScriptBacktrace]) -> void:
		var text := rationale if not rationale.is_empty() else code
		if "FXPlayer" in text:
			_mutex.lock()
			_found.append(text)
			_mutex.unlock()

	func take() -> Array[String]:
		_mutex.lock()
		var out := _found.duplicate()
		_found.clear()
		_mutex.unlock()
		return out


var _failures := 0


func _initialize() -> void:
	var code: int = await _run()
	print("GAME WORLD FREE %s" % ["PASS" if code == 0 else ("SKIP" if code == 77 else "FAIL")])
	quit(code)


func _check(ok: bool, what: String) -> void:
	print("  %s %s" % ["ok  " if ok else "FAIL", what])
	if not ok:
		_failures += 1


func _run() -> int:
	if OS.get_environment("ROTWK_INSTALL").is_empty() or OS.get_environment("BFME2_INSTALL").is_empty():
		print("SKIP: ROTWK_INSTALL / BFME2_INSTALL not set")
		return 77
	var fs: RefCounted = ClassDB.instantiate("RetailFileSystem")
	if not fs.mount_retail().ok:
		return 1
	var reports := Reports.new()
	OS.add_logger(reports)
	var slots := [
		{"player": "Player_1", "faction": "FactionMen", "human": true, "team": 0, "start_index": 0},
		{"player": "Player_2", "faction": "FactionMordor", "human": false, "team": 1, "start_index": 1},
	]
	for threaded in [false, true]:
		var world: Node3D = ClassDB.instantiate("GameWorld")
		root.add_child(world)
		if not world.setup(fs).ok:
			return 1
		var rep: Dictionary = world.load_map("map mp brown lands", {"slots": slots, "seed": 4711, "logic_thread": threaded})
		if not rep.ok:
			print("  load_map failed ", rep.errors.slice(0, 3))
			return 1
		_check(world.get_fx_report().has("played"), "logic thread %s: the game plays on its effect player" % threaded)
		var first: int = world.get_frame()
		for i in 60:
			world.advance(1.0 / 30.0)
			await process_frame
		_check(world.get_frame() > first, "logic thread %s: the game runs (frame %d to %d)" % [threaded, first, world.get_frame()]) # tolerance: how many of the 60 ran is the clock's business
		# several logic frames owed at once, and the node freed with no call in between that would wait for them (get_frame does): the thread is still at them
		world.advance(1.0)
		var timings: Dictionary = world.get_frame_timings()
		world.free()
		_check(timings.logic_thread == threaded and timings.logic_frames > 0, "logic thread %s: the last advance owed logic frames (%s)" % [threaded, timings.logic_frames]) # tolerance: how many is the clock's business
		var found := reports.take()
		_check(found.is_empty(), "logic thread %s: nothing plays on the effect player when it is freed with the world %s" % [threaded, found])
	OS.remove_logger(reports)
	return 1 if _failures > 0 else 0
