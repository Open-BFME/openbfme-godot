# With both retail installs, run Godot headless with --fixed-fps 10.
# One human and one AI exercise the LAN barrier without waiting for another process.
extends SceneTree


func _initialize() -> void:
	call_deferred("_run")


func _run() -> void:
	var fs = RetailFileSystem.new()
	if not _check(fs.mount_retail().ok, "Mount failed"): return
	for ahead in [1, 2]:
		if not await _check_start(fs, ahead): return
	print("PASS LAN startup clock")
	quit()


func _check_start(fs, ahead: int) -> bool:
	var world = GameWorld.new()
	root.add_child(world)
	if not _check(world.setup(fs).ok, "World setup failed"): return false
	var slots := []
	for i in 8:
		slots.append({"state": 6 if i == 0 else (2 if i == 1 else 1), "name": "P%d" % i,
			"accepted": true, "color": i if i < 2 else -1, "start_pos": i if i < 2 else -1,
			"player_template": 3 if i < 2 else -1, "team": i})
	var game := {"mode": "skirmish", "map": "maps/map mp evendim/map mp evendim.map",
		"map_crc": 0, "map_size": 0, "slots": slots, "seed": 1711, "starting_cash": 1500}
	if not _check(world.net_host(0, game, ahead, 10).ok, "Host failed"): return false
	var lobby: Dictionary = world.net_poll()
	if not _check(lobby.state == "started", "Lobby did not start"): return false
	if not _check(world.prepare_new_game(lobby.message).ok, "Prepare failed"): return false
	if not _check(world.start_new_game({"logic_thread": false}).ok, "Start failed"): return false
	if not _check(world.net_begin({}).ok, "LAN session failed"): return false

	# The call that detects readiness still carries a loading interval.
	world.advance(0.14)
	if not _check(world.net_status().loaded, "Load barrier not reached"): return false
	if not _check(world.get_alpha() == 0.0, "Loading advanced the LAN clock"): return false
	await process_frame
	world.advance(0.0)
	world.set_auto_advance(true)
	# process_frame precedes the world's step. Godot can adjust even fixed FPS deltas.
	var expected := 1.0 / 60.0 if ahead == 1 else 0.033
	for i in 3:
		if i > 0:
			expected = fmod(expected + world.get_process_delta_time(), 0.2)
		await process_frame
		var elapsed := world.get_alpha() * 0.2
		# tolerance: the clock phase is divided by the logic interval before the script converts it back to seconds.
		if not _check(is_equal_approx(elapsed, expected), "Expected %.3f ms, got %.3f" % [expected * 1000, elapsed * 1000]): return false
	world.set_auto_advance(false)
	if not _check(world.net_status().frame == 2, "Expected one completed logic step"): return false
	world.free()
	return true


func _check(ok: bool, message: String) -> bool:
	if not ok:
		printerr("FAIL ", message)
		quit(1)
	return ok
