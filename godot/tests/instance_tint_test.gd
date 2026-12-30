## Lane TINT-1: a tint set on one instance shifts the light of that instance alone, on vertex-lit and normal-mapped materials, and leaves no trace when it ends.
## Run without --headless, with ROTWK_INSTALL and BFME2_INSTALL set.
extends SceneTree

var _failures := 0

func _initialize() -> void:
	call_deferred("_run")

func _check(ok: bool, message: String) -> void:
	print("  ", "ok   " if ok else "FAIL ", message)
	if not ok:
		_failures += 1

func _run() -> void:
	if DisplayServer.get_name() == "headless" or OS.get_environment("ROTWK_INSTALL").is_empty() or OS.get_environment("BFME2_INSTALL").is_empty():
		print("SKIP: instance tint rendering needs a GPU/window and retail install paths")
		quit(77)
		return
	var fs: RefCounted = ClassDB.instantiate("RetailFileSystem")
	if not fs.mount_retail().ok:
		_check(false, "retail mount succeeds")
		quit(1)
		return
	for entry in [["GUMAArms_SKN", 30.0, false], ["GBBarracks_SKN", 200.0, true]]:
		var done: Variant = await _render(fs, entry[0], entry[1], entry[2])
		_check(done == true, "%s render completes" % entry[0])
	print("INSTANCE TINT %s" % ("PASS" if _failures == 0 else "FAIL"))
	quit(0 if _failures == 0 else 1)

func _shot(viewport: SubViewport, inst: Node3D) -> Image:
	inst.update_now()
	await process_frame
	await process_frame
	await RenderingServer.frame_post_draw
	return viewport.get_texture().get_image()

## the mean colour of the drawn pixels of the left (0) or right (1) half
func _mean(image: Image, half: int) -> Vector3:
	var sum := Vector3.ZERO
	var count := 0
	for y in range(0, 256):
		for x in range(half * 128, half * 128 + 128):
			var c := image.get_pixel(x, y)
			if c.g > 0.99 and c.r < 0.01 and c.b < 0.01:
				continue # the background
			sum += Vector3(c.r, c.g, c.b)
			count += 1
	return sum / maxf(count, 1.0) if count > 200 else Vector3(-1, -1, -1)

func _render(fs: RefCounted, model_name: String, size: float, normal_mapped: bool) -> Variant:
	var viewport := SubViewport.new()
	viewport.size = Vector2i(256, 256)
	viewport.own_world_3d = true
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	var environment := WorldEnvironment.new()
	environment.environment = Environment.new()
	environment.environment.background_mode = Environment.BG_COLOR
	environment.environment.background_color = Color(0, 1, 0)
	viewport.add_child(environment)
	var inst: Node3D = ClassDB.instantiate("W3DInstancer")
	viewport.add_child(inst)
	_check(inst.setup(fs).ok, "renderer setup succeeds")
	inst.set_auto_update(false)
	inst.set_playing(false)
	var model: int = inst.add_model(model_name)
	_check(model >= 0, "build %s" % model_name)
	if model < 0:
		viewport.free()
		return false
	_check((int(inst.get_model_report(model).fx_surfaces) > 0) == normal_mapped, "%s: normal-mapped surfaces: %s" % [model_name, normal_mapped])
	var left: int = inst.add_instance(model, Transform3D(Basis.IDENTITY, Vector3(-size * 0.5, 0, 0)), "", 0.0, 1.0)
	var right: int = inst.add_instance(model, Transform3D(Basis.IDENTITY, Vector3(size * 0.5, 0, 0)), "", 0.0, 1.0)
	var camera := Camera3D.new()
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = size * 2.0
	camera.far = size * 10.0
	viewport.add_child(camera)
	camera.position = Vector3(0, size * 1.5, size * 3.0)
	camera.look_at(Vector3(0, size * 0.3, 0))
	camera.current = true
	var plain: Image = await _shot(viewport, inst)
	inst.set_instance_tint(left, Vector3(0.7, 0.0, 0.0))
	var red: Image = await _shot(viewport, inst)
	inst.set_instance_tint(left, Vector3(0.5, 0.5, -0.5))
	inst.set_instance_tint(right, Vector3(0.0, 0.0, 0.6))
	var both: Image = await _shot(viewport, inst)
	inst.set_instance_tint(left, Vector3.ZERO)
	inst.set_instance_tint(right, Vector3.ZERO)
	var after: Image = await _shot(viewport, inst)
	var p := [_mean(plain, 0), _mean(plain, 1)]
	var r := [_mean(red, 0), _mean(red, 1)]
	var b := [_mean(both, 0), _mean(both, 1)]
	print("  %s plain %s %s, red left %s %s, gold left blue right %s %s" % [model_name, p[0], p[1], r[0], r[1], b[0], b[1]])
	_check(p[0].x >= 0.0 and p[1].x >= 0.0, "%s: both instances are drawn" % model_name)
	_check(r[0].x > p[0].x + 0.05 and absf(r[0].z - p[0].z) < 0.01, "%s: the tinted instance turns red, its blue stays" % model_name)
	_check(r[1].is_equal_approx(p[1]), "%s: the other instance does not change" % model_name)
	_check(b[0].x > p[0].x + 0.03 and b[0].z < p[0].z - 0.01, "%s: a negative channel darkens" % model_name)
	_check(b[1].z > p[1].z + 0.03, "%s: the second instance takes its own tint" % model_name)
	_check(after.get_data() == plain.get_data(), "%s: without tints the picture is the first one again" % model_name)
	viewport.free()
	return true
