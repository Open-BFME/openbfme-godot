## The moving textures of models out of view (W3DInstancer.update_mappers). A material is given its texture's new place only while something drawn uses it,
## so an army's hundred moving textures behind the camera cost nothing; the frame that shows the model again must have the place it would have had anyway.
## Two instancers hold the same retail well (its water runs): one culls its draws, one does not and is the reference.
##
##   DISPLAY=:1 ROTWK_INSTALL=... BFME2_INSTALL=... godot --path godot --script res://tests/moving_texture_cull_test.gd (the culling runs at
## frame_pre_draw: it needs a display; a headless run prints SKIP)
extends SceneTree

const EXIT_PASS := 0
const EXIT_FAIL := 1
const EXIT_SKIP := 77
const WELL := "GBWell"

var _failures := 0


func _initialize() -> void:
	_run.call_deferred()


func _check(ok: bool, what: String) -> void:
	print(("  ok   " if ok else "  FAIL ") + what)
	if not ok:
		_failures += 1


## the moving textures' places as the materials have them
func _places(inst: Node3D) -> Array:
	return inst.get_mapper_state().map(func(row): return [row.source, row.stage, row.r0, row.r1])


## both clocks at `seconds`, then one drawn frame
func _frame_at(instancers: Array, seconds: float) -> void:
	for inst in instancers:
		inst.set_global_time(seconds)
	await process_frame
	await process_frame
	await RenderingServer.frame_post_draw


func _run() -> void:
	if DisplayServer.get_name() == "headless":
		print("SKIP: the culling runs at frame_pre_draw (needs a display)")
		quit(EXIT_SKIP)
		return
	if OS.get_environment("ROTWK_INSTALL").is_empty() or OS.get_environment("BFME2_INSTALL").is_empty():
		print("SKIP: set ROTWK_INSTALL and BFME2_INSTALL")
		quit(EXIT_SKIP)
		return
	var fs: RefCounted = ClassDB.instantiate("RetailFileSystem")
	var mount: Dictionary = fs.mount_retail()
	_check(mount.ok, "mount_retail %s" % [mount.get("errors", [])])
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.make_current()
	var pair: Array = []
	var ids: Array = []
	for culling in [true, false]:
		var inst: Node3D = ClassDB.instantiate("W3DInstancer")
		root.add_child(inst)
		inst.set_playing(false)
		_check(inst.setup(fs).ok, "setup")
		inst.set_draw_culling(culling)
		ids.append(inst.add_instance(inst.add_model(WELL), Transform3D(Basis.IDENTITY, Vector3(0, 0, -200))))
		pair.append(inst)
	var culled: Node3D = pair[0]
	var reference: Node3D = pair[1]
	await _frame_at(pair, 0.5)
	var seen := _places(culled)
	_check(seen.size() > 0, "%s has moving textures (%d)" % [WELL, seen.size()])
	_check(seen == _places(reference), "in view: the culled well's textures are where the reference's are")
	# out of view: the reference moves on, the culled one's materials are left alone
	camera.look_at(Vector3(0, 0, 1000))
	await _frame_at(pair, 0.8) # the update that comes before this frame's culling still writes what the last frame drew
	var left := _places(culled)
	for step in 4:
		await _frame_at(pair, 1.17 + 0.37 * step)
	_check(_places(reference) != left, "the water runs")
	_check(_places(culled) == left, "out of view: nothing is written to the materials")
	# the very frame that shows it again, with the clock standing still and with it moving
	camera.look_at(Vector3(0, 0, -1000))
	await process_frame
	await RenderingServer.frame_post_draw
	_check(_places(culled) == _places(reference), "in view again: the same places at once")
	camera.look_at(Vector3(0, 0, 1000))
	await _frame_at(pair, 4.1)
	camera.look_at(Vector3(0, 0, -1000))
	await _frame_at(pair, 4.6)
	_check(_places(culled) == _places(reference), "in view again after another turn, the clock moving")
	# a fading copy has a material of its own, made here for the first time
	camera.look_at(Vector3(0, 0, 1000))
	await _frame_at(pair, 5.3)
	for k in 2:
		pair[k].set_instance_opacity(ids[k], 0.5)
	camera.look_at(Vector3(0, 0, -1000))
	await _frame_at(pair, 5.9)
	_check(_places(culled) == _places(reference), "in view again as a fading copy")
	print("MOVING TEXTURE CULL %s" % ["PASS" if _failures == 0 else "FAIL"])
	quit(EXIT_PASS if _failures == 0 else EXIT_FAIL)
