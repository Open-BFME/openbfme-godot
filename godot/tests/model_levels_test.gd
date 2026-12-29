## The lighter versions of horde members' models (W3DInstancer.set_level_models, engine/src/Libraries/WWVegas/WW3D2/modellevels.h, stop S-7777). A
## Corsair of Umbar (1604 / 1036 / 534 triangles) stands at the distances where its version changes: each instance is drawn once, with the most detailed
## version whose average triangle covers 4 pixels. Then the render scale, a second camera, a part an upgrade hides, the outline behind buildings,
## lighter files with other materials, the shadow's version, and an asset pack that replaces the full model only.
##
##   ROTWK_INSTALL=... BFME2_INSTALL=... godot --path godot --script res://tests/model_levels_test.gd (the choice runs at frame_pre_draw: it needs a
## display; a headless run prints SKIP)
extends SceneTree

const EXIT_PASS := 0
const EXIT_FAIL := 1
const EXIT_SKIP := 77
const CORSAIR := "mucorsar_skn"
const RANGER := "guranger_skn"
const ORC := "muorcwar_skn"
const SOLDIER := "gumaarms_skn"
const SIZE := 1000 # the view: with 90 degrees a unit at depth d is SIZE / 2 / d pixels

var _failures := 0
var _view: SubViewport
var _camera: Camera3D


func _initialize() -> void:
	_run.call_deferred()


func _check(ok: bool, what: String) -> void:
	print(("  ok   " if ok else "  FAIL ") + what)
	if not ok:
		_failures += 1


func _frames(n: int) -> void:
	for i in n:
		await process_frame
	await RenderingServer.frame_post_draw


func _instancer(fs: RefCounted, models: Array) -> Node3D:
	var inst: Node3D = ClassDB.instantiate("W3DInstancer")
	_view.add_child(inst)
	inst.set_playing(false)
	_check(inst.setup(fs).ok, "setup")
	inst.set_draw_culling(true)
	inst.set_level_models(PackedStringArray(models))
	return inst


func _at(depth: float) -> Transform3D:
	return Transform3D(Basis.IDENTITY, Vector3(0, 0, -depth))


func _levels(inst: Node) -> Array:
	return Array(inst.get_stats().drawn_by_level)


## the mesh triangles of every shadow batch, the largest first
func _shadow_triangles(inst: Node) -> Array:
	var out := []
	for c in inst.get_children():
		if c is MultiMeshInstance3D and c.cast_shadow == GeometryInstance3D.SHADOW_CASTING_SETTING_SHADOWS_ONLY:
			var n := 0
			for s in c.multimesh.mesh.get_surface_count():
				n += c.multimesh.mesh.surface_get_array_index_len(s) / 3
			out.append(n)
	out.sort()
	out.reverse()
	return out


func _run() -> void:
	if DisplayServer.get_name() == "headless":
		print("SKIP: the version is chosen at frame_pre_draw (needs a display)")
		quit(EXIT_SKIP)
		return
	if OS.get_environment("ROTWK_INSTALL").is_empty() or OS.get_environment("BFME2_INSTALL").is_empty():
		print("SKIP: set ROTWK_INSTALL and BFME2_INSTALL")
		quit(EXIT_SKIP)
		return
	_view = SubViewport.new()
	_view.size = Vector2i(SIZE, SIZE)
	_view.own_world_3d = true
	_view.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(_view)
	_camera = Camera3D.new()
	_camera.fov = 90
	_camera.far = 100000
	_view.add_child(_camera)
	_camera.make_current()
	var fs: RefCounted = ClassDB.instantiate("RetailFileSystem")
	_check(fs.mount_retail().ok, "mount_retail")
	await _case_distance(fs)
	await _case_parts(fs)
	await _case_other_materials(fs)
	await _case_shadow(fs)
	await _case_pack()
	print("MODEL LEVELS %s" % ["PASS" if _failures == 0 else "FAIL"])
	quit(EXIT_PASS if _failures == 0 else EXIT_FAIL)


func _case_distance(fs: RefCounted) -> void:
	# without the list nothing changes: one version, and the report has no levels
	var plain := _instancer(fs, [])
	var model: int = plain.add_model(CORSAIR)
	plain.add_instance(model, _at(5000))
	await _frames(2)
	_check(not plain.get_model_report(model).has("levels") and _levels(plain) == [plain.get_model_report(model).draw_items, 0, 0], "not listed: the full model at any distance %s" % [_levels(plain)])
	plain.queue_free()

	var inst := _instancer(fs, [CORSAIR.to_upper()])
	model = inst.add_model(CORSAIR)
	var report: Dictionary = inst.get_model_report(model)
	var triangles: Array = report.levels.map(func(l): return l.triangles)
	_check(triangles == [1604, 1036, 534] and report.levels.all(func(l): return l.used), "three versions %s" % [report.levels])
	var from: Array = report.levels.map(func(l): return l.pixels_per_unit) # the scale each version starts at
	_check(from.map(func(f): return roundi(f * 100.0)) == [353, 294, 214], "the average triangle covers 4 pixels at %s pixels per unit" % [from])
	var near: float = SIZE / 2.0 / from[0]
	var mid: float = SIZE / 2.0 / from[1]
	var glows: int = report.draw_items - 1 # his body is solid; the blended parts are drawn with the full model at any distance
	var expect := func(full: int, middle: int, light: int, what: String) -> void:
		_check(_levels(inst) == [full + (full + middle + light) * glows, middle, light], "%s %s" % [what, _levels(inst)])
	var ids := []
	for depth in [near * 0.99, near * 1.01, mid * 0.99, mid * 1.01, mid * 20]:
		ids.append(inst.add_instance(model, _at(depth)))
	await _frames(3)
	expect.call(1, 2, 2, "one up close, two in the middle, two far away")
	_check(int(inst.get_stats().visible_draw_instances) == 5 * (glows + 1), "each is drawn once")
	inst.set_instance_transform(ids[4], _at(near * 0.45)) # it walks towards the camera
	await _frames(2)
	expect.call(2, 2, 1, "it comes close: the full model")
	_view.scaling_3d_scale = 0.5 # half the rows: every version starts twice as close
	await _frames(2)
	expect.call(1, 0, 4, "half the render scale, the camera at rest")
	_view.scaling_3d_scale = 1.0
	await _frames(2)
	expect.call(2, 2, 1, "and back")
	inst.set_instance_transform(ids[3], _at(mid * 10))
	var pip := Camera3D.new() # the caster's picture of the farthest one
	pip.fov = 5
	_view.add_child(pip)
	pip.global_transform = _at(mid * 10 - 100)
	_check(inst.set_extra_pose_frustum(pip.get_frustum()), "a second camera")
	await _frames(2)
	expect.call(3, 2, 0, "what a second camera shows is the full model")
	inst.set_extra_pose_frustum([])
	inst.set_draw_culling(false)
	await _frames(2)
	expect.call(5, 0, 0, "culling off: the full model everywhere")
	inst.set_draw_culling(true)
	for id in ids:
		inst.remove_instance(id)
	await _frames(2)
	expect.call(0, 0, 0, "removed: nothing is left in any version")
	inst.queue_free()


func _case_parts(fs: RefCounted) -> void:
	# the Ithilien ranger: his body and his arrow are solid, in three versions; the fire on the arrow is blended and stays one batch
	var inst := _instancer(fs, [RANGER])
	var model: int = inst.add_model(RANGER)
	var levels: Array = inst.get_model_report(model).levels
	_check(levels.map(func(l): return [l.name, l.triangles, l.used]) == [["guranger_skn", 586, true], ["guranger_sknm", 354, true], ["guranger_sknl", 246, true]],
		"the ranger's versions %s" % [levels])
	var far: int = inst.add_instance(model, _at(5000))
	await _frames(2)
	_check(_levels(inst) == [1, 0, 2], "far away: body and arrow are the light ones %s" % [_levels(inst)])
	_check(inst.set_instance_hidden_subobjects(far, PackedStringArray(["guranger_skn.arrownock"])), "the arrow is hidden")
	await _frames(2)
	_check(_levels(inst) == [1, 0, 1], "a hidden part is hidden in every version %s" % [_levels(inst)])
	inst.set_instance_hidden_subobjects(far, PackedStringArray())
	var before: Dictionary = inst.get_occlusion_pass_counts()
	inst.set_instance_occlusion(far, false, 1) # his outline behind a building
	_check(int(inst.get_occlusion_pass_counts().colors) - int(before.colors) == 6, "all three versions of body and arrow get the outline pass %s" % [inst.get_occlusion_pass_counts()])
	inst.queue_free()


## The games' own lighter files that would show another soldier at the switch
func _case_other_materials(fs: RefCounted) -> void:
	var inst := _instancer(fs, [ORC, SOLDIER])
	# RotWK repainted the orc warrior and left his M and L files with the old colours
	var levels: Array = inst.get_model_report(inst.add_model(ORC)).levels
	_check(levels.map(func(l): return l.get("reason", "")) == ["", "its ORCM has another texture", "its ORCL has another texture"], "the orc warrior %s" % [levels])
	# the Gondor soldier's M file is as heavy as the full model; the shield of his L file has another shader and no team colour
	levels = inst.get_model_report(inst.add_model(SOLDIER)).levels
	_check(levels.map(func(l): return l.get("reason", "")) == ["", "it is no lighter", "its BAT_SHIELD has another shader"], "the Gondor soldier %s" % [levels])
	inst.queue_free()


func _case_shadow(fs: RefCounted) -> void:
	ClassDB.class_call_static("W3DInstancer", "set_shadow_maps_enabled", true)
	for unit in [[CORSAIR, 2, 534], [RANGER, 0, 586]]: # 1604 triangles on a man are finer than the shadow map, 586 are not
		var inst := _instancer(fs, [unit[0]])
		var model: int = inst.add_model(unit[0])
		inst.set_instance_cast_shadow(inst.add_instance(model, _at(100)), true)
		await _frames(2)
		var report: Dictionary = inst.get_model_report(model)
		_check(int(report.shadow_level) == unit[1], "%s: version %d in the shadow map" % [unit[0], report.shadow_level])
		var drawn: int = _shadow_triangles(inst).reduce(func(a, b): return a + b, 0)
		var blended: int = _shadow_triangles(inst).filter(func(n): return n <= 8).reduce(func(a, b): return a + b, 0)
		_check(drawn - blended == unit[2], "%s: its shadow batches %s" % [unit[0], _shadow_triangles(inst)])
		_check(_levels(inst) == [report.draw_items, 0, 0], "%s: up close the picture is still the full model %s" % [unit[0], _levels(inst)])
		inst.queue_free()
	ClassDB.class_call_static("W3DInstancer", "set_shadow_maps_enabled", false)


## A pack that replaces the full model only (here with a copy of itself): the game's M and L files show another soldier, so they are not used
func _case_pack() -> void:
	var pack := OS.get_cache_dir().path_join("openbfme-levels-%d" % OS.get_process_id())
	_check(DirAccess.make_dir_recursive_absolute(pack) == OK, "the pack folder")
	var fs: RefCounted = ClassDB.instantiate("RetailFileSystem")
	_check(fs.mount_retail().ok, "mount_retail")
	var copy := FileAccess.open(pack.path_join(CORSAIR + ".w3d"), FileAccess.WRITE)
	copy.store_buffer(fs.read_file("art/w3d/mu/%s.w3d" % CORSAIR))
	copy.close()
	fs = ClassDB.instantiate("RetailFileSystem")
	_check(fs.set_asset_packs(PackedStringArray([pack])).ok and fs.mount_retail().ok, "mounted with the pack")
	var inst := _instancer(fs, [CORSAIR])
	var model: int = inst.add_model(CORSAIR)
	var levels: Array = inst.get_model_report(model).levels
	_check(levels.map(func(l): return l.used) == [true, false, false], "a pack with the full model only: no other version %s" % [levels])
	_check(levels[1].get("reason", "") == "it does not come with the full model (a mod or an asset pack replaced only one of them)", "why: %s" % levels[1].get("reason", ""))
	inst.add_instance(model, _at(5000))
	await _frames(2)
	_check(_levels(inst) == [inst.get_model_report(model).draw_items, 0, 0], "the pack's model at any distance %s" % [_levels(inst)])
	inst.queue_free()
	DirAccess.remove_absolute(pack.path_join(CORSAIR + ".w3d"))
	DirAccess.remove_absolute(pack)
