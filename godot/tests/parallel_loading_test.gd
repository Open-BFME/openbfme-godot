## OpenBFME. GPL-3.0.
## Run with --headless --path godot --script res://tests/parallel_loading_test.gd
## Uses the same retail setup and failure reporting as the normal start test.
extends "res://tests/start_test.gd"


func _run() -> int:
	if OS.get_environment("ROTWK_INSTALL").is_empty() or OS.get_environment("BFME2_INSTALL").is_empty():
		return 77
	var fs: RefCounted = ClassDB.instantiate("RetailFileSystem")
	if not fs.mount_retail().ok:
		return 1
	var world: Node3D = ClassDB.instantiate("GameWorld")
	root.add_child(world)
	if not world.setup(fs).ok:
		world.free()
		return 1
	var runs: Array = []
	for parallel in [false, true]:
		var message := _message()
		if not world.prepare_new_game(message).ok:
			world.free()
			return 1
		var percentages: Array[int] = []
		var options := {"logic_thread": false, "warm_match_view": true, "parallel_loading": parallel,
			"weighted_progress": true, "progress": func(p: int, _stage: String) -> void: percentages.append(p)}
		var result: Dictionary = world.start_new_game(options)
		_check(result.ok, "load errors %s" % str(result.errors))
		if not result.ok:
			world.free()
			return 1
		var ordered := percentages.duplicate()
		ordered.sort()
		_check(percentages == ordered and percentages.front() == 0 and percentages.back() == 99, "ordered progress before handoff")
		var detail: Dictionary = result.terrain_timings_ms
		var single := int(world.get_frame_timings().client_threads) == 1
		_check(detail.has("scenery_overlap_ms") == (parallel and not single), "terrain scheduling path")
		print("TERRAIN ", JSON.stringify(detail))
		var frames := [world.get_state_hash()]
		for i in 6:
			world.advance(0.2)
			frames.append(world.get_state_hash())
		var nodes: Array = []
		for child in world.get_children():
			nodes.append(str(child.name))
		runs.append({"layout": nodes, "frames": frames, "scenery": result.client_only, "atlas": result.terrain.atlas,
			"mesh": result.terrain.mesh, "errors": result.terrain_errors, "objects": result.start.starting_objects})
	for key in runs[0]:
		_check(runs[0][key] == runs[1][key], "serial and parallel agree on " + key)
	world.free()
	return 0 if _failures == 0 else 1
