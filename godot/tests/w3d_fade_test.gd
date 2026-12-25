# OpenBFME. GPL-3.0. Run with the retail data mounted and a rendering device.
# The background has a broad opaque plane and an authored pivot fade. Comparing
# pixels against both endpoints distinguishes alpha blending from spatial coverage.
extends SceneTree

var failures := 0

func _initialize() -> void:
	call_deferred("_run")

func _check(ok: bool, message: String) -> void:
	if not ok:
		failures += 1
		printerr("FAIL ", message)

func _sample(inst: Node, frame: int) -> Image:
	_check(inst.set_instance_pose(0, "SFE_MenuBkgrnd.SFE_MenuBkgrnd", frame, "", 0.0, 0.0), "set pose")
	inst.update_now()
	await RenderingServer.frame_post_draw
	await RenderingServer.frame_post_draw
	return root.get_texture().get_image()

func _check_frame(before: Image, after: Image, mid: Image, opacity: float) -> void:
	var tested := 0
	var within := 0
	# Ignore low-contrast areas and the edges of the viewport. An ordered
	# discard can match the average colour but cannot match individual pixels.
	for y in range(60, before.get_height()-60, 9):
		for x in range(70, before.get_width()-70, 9):
			var a := before.get_pixel(x,y).get_luminance()
			var b := after.get_pixel(x,y).get_luminance()
			if absf(b-a) < 0.25: continue
			tested += 1
			var observed := (mid.get_pixel(x,y).get_luminance()-a)/(b-a)
			if absf(observed-opacity) < 0.09: within += 1
	print("FADE ", before.get_size(), " MSAA ", root.msaa_3d, " FXAA ", root.screen_space_aa, " scaling ", root.scaling_3d_mode, " opacity ", opacity, " matched ", within, "/", tested)
	_check(tested > 100 and within > tested * 0.9, "intermediate pixel opacity")

func _run() -> void:
	if DisplayServer.get_name()=="headless" or OS.get_environment("ROTWK_INSTALL").is_empty():
		print("SKIP requires rendered RotWK")
		quit(77)
		return
	var fs = ClassDB.instantiate("RetailFileSystem")
	var world = ClassDB.instantiate("GameWorld")
	var shell = ClassDB.instantiate("AptMenuPlayer")
	root.add_child(world)
	root.add_child(shell)
	shell.auto_process = false
	if not fs.mount_retail().ok or not world.setup(fs).ok or not shell.boot_shell(fs, world, {"skirmish_ini":"user://fade-test.ini"}).ok:
		quit(1)
		return
	for i in 6: shell.tick(0.033)
	var level: int = shell.get_backdrop_state().background_level
	_check(shell.shell_invoke(level, "ShowFrontEndBackground", PackedStringArray()).ok, "show front-end background")
	for i in 40:
		shell.tick(0.033)
		shell.render(true)
		await RenderingServer.frame_post_draw
	var inst: Node
	for v in shell.get_children():
		if v is SubViewport and v.render_target_update_mode != SubViewport.UPDATE_DISABLED:
			for obj in v.get_children():
				if obj.is_class("W3DInstancer") and obj.get_model_report(0).name == "SFE_MenuBkgrnd":
					inst = obj
	if inst == null:
		printerr("No active background")
		quit(1)
		return
	inst.set_auto_update(false)
	inst.set_playing(false)
	for size in [Vector2i(1280,720),Vector2i(1024,768),Vector2i(1920,1080)]:
		root.size = size
		for i in 4: await process_frame
		shell.render(true)
		for aa in ["off","msaa2","msaa4","fxaa","taa"]:
			root.msaa_3d = {"msaa2":Viewport.MSAA_2X,"msaa4":Viewport.MSAA_4X}.get(aa,Viewport.MSAA_DISABLED)
			root.screen_space_aa = Viewport.SCREEN_SPACE_AA_FXAA if aa=="fxaa" else Viewport.SCREEN_SPACE_AA_DISABLED
			root.scaling_3d_mode = Viewport.SCALING_3D_MODE_FSR2 if aa=="taa" else Viewport.SCALING_3D_MODE_BILINEAR
			for i in 3: await process_frame
			var before := await _sample(inst, 0)
			var mid := await _sample(inst, 7) # frame 7 of the 15-frame smoothstep
			_check(inst.get_stats().blended_fade_instances == 1, "one fading plane")
			var after := await _sample(inst, 15)
			_check(inst.get_stats().blended_fade_instances == 0, "back to solid")
			_check_frame(before, after, mid, smoothstep(0.0, 15.0, 7.0))
	_check_copies(inst)
	shell.free()
	world.free()
	print("W3D FADE failures ", failures)
	quit(0 if failures == 0 else 1)

# Exercise the same instancer with two solid/fading copies. The transparent
# sort keys must follow world positions, including after slot reuse.
func _check_copies(inst: Node) -> void:
	var far: int = inst.add_instance(0, Transform3D(Basis.IDENTITY, Vector3(0, 0, -100)), "", 0.0, 1.0)
	_check(far >= 0, "add distant copy")
	if far < 0: return
	for id in [0, far]:
		_check(inst.set_instance_pose(id, "SFE_MenuBkgrnd.SFE_MenuBkgrnd", 15.0, "", 0.0, 0.0), "solid pose")
	inst.set_instance_opacity(far, 0.4)
	inst.update_now()
	_check(inst.get_stats().blended_fade_instances == 1, "only distant copy fades")
	inst.set_instance_opacity(0, 0.6)
	inst.update_now()
	_check(inst.get_stats().blended_fade_instances == 2, "both copies fade")
	var depths := []
	for node in inst.get_children():
		if node is MultiMeshInstance3D and node.visible and node.multimesh.instance_count == 1 and node.multimesh.visible_instance_count != 0:
			var mm: MultiMesh = node.multimesh
			var alpha: float = mm.buffer[13]
			if not (is_equal_approx(alpha, 0.4) or is_equal_approx(alpha, 0.6)): continue
			_check(node.is_sorting_use_aabb_center(), "individual depth sorting")
			_check(is_equal_approx(mm.custom_aabb.get_center().z, mm.buffer[11]), "bounds follow transform")
			depths.append(roundi(mm.custom_aabb.get_center().z))
	depths.sort()
	_check(depths == [-100, 0], "separate depth keys")
	inst.set_instance_opacity(far, 0.0)
	inst.update_now()
	_check(inst.get_stats().blended_fade_instances == 1, "hidden copy retired")
	inst.set_instance_opacity(0, 0.9999)
	inst.update_now()
	_check(inst.get_stats().blended_fade_instances == 0, "rounding noise below 1 is solid")
	inst.set_instance_opacity(0, 1.0)
	inst.update_now()
	_check(inst.get_stats().blended_fade_instances == 0, "solid restored")
