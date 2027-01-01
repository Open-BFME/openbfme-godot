## The shadow-caster culling of the W3D instancer (W3DInstancer.set_shadow_light_direction): with the light's direction known, a caster whose shadow cannot
## fall on anything in the picture leaves the shadow batches. The picture has to stay the same, byte for byte: a field of retail soldiers around a camera on
## lit ground is rendered with every caster and with the culled ones, for six light directions and four cameras, and the two images are compared.
##
##   ROTWK_INSTALL=... BFME2_INSTALL=... godot --path godot --script res://tests/shadow_caster_cull_test.gd (needs a display and a GPU; a headless run prints SKIP)
extends SceneTree

const EXIT_PASS := 0
const EXIT_FAIL := 1
const EXIT_SKIP := 77
const FIELD := 32       # soldiers per side
const SPACING := 130.0  # model units between them: the field is far wider than the view
const GROUND := 0.0

var _failures := 0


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


func _casters(inst: Node) -> int:
	var n := 0
	for c in inst.get_children():
		if c is MultiMeshInstance3D and c.cast_shadow == GeometryInstance3D.SHADOW_CASTING_SETTING_SHADOWS_ONLY:
			n = maxi(n, c.multimesh.visible_instance_count)
	return n


func _light(direction: Vector3) -> void:
	ClassDB.class_call_static("W3DInstancer", "set_shadow_light_direction", direction)


func _picture() -> PackedByteArray:
	await _frames(4)
	var image: Image = root.get_texture().get_image()
	image.convert(Image.FORMAT_RGB8)
	return image.get_data()


func _run() -> void:
	if DisplayServer.get_name() == "headless":
		print("SKIP: compares rendered pictures (needs a display)")
		quit(EXIT_SKIP)
		return
	if OS.get_environment("ROTWK_INSTALL").is_empty() or OS.get_environment("BFME2_INSTALL").is_empty():
		print("SKIP: set ROTWK_INSTALL and BFME2_INSTALL")
		quit(EXIT_SKIP)
		return
	root.size = Vector2i(640, 360)
	var fs: RefCounted = ClassDB.instantiate("RetailFileSystem")
	var mount: Dictionary = fs.mount_retail()
	_check(mount.ok, "mount_retail %s" % [mount.get("errors", [])])
	var camera := Camera3D.new()
	camera.far = 3000.0
	root.add_child(camera)
	camera.make_current()
	var inst: Node3D = ClassDB.instantiate("W3DInstancer")
	root.add_child(inst)
	inst.set_playing(false)
	_check(inst.setup(fs).ok, "setup")
	var model: int = inst.add_model("GUMAArms_SKN")
	_check(model >= 0, "the soldier model builds")
	var middle := (FIELD - 1) * SPACING * 0.5
	for z in FIELD:
		for x in FIELD:
			# every third one stands high above the ground: its shadow lands far from it
			var height := 160.0 if (x + z) % 3 == 0 else 0.0
			var i: int = inst.add_instance(model, Transform3D(Basis(Vector3.UP, 0.7 * (x + 3 * z)), Vector3(x * SPACING - middle, height, z * SPACING - middle)))
			inst.set_instance_cast_shadow(i, true)
	ClassDB.class_call_static("W3DInstancer", "set_shadow_maps_enabled", true)
	inst.set_draw_culling(true)
	inst.set_lowest_shadow_receiver(GROUND)

	var env := Environment.new()
	env.background_mode = Environment.BG_COLOR
	env.background_color = Color(0.1, 0.1, 0.1)
	env.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	env.ambient_light_color = Color(1, 1, 1)
	env.ambient_light_energy = 0.4
	env.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	var we := WorldEnvironment.new()
	we.environment = env
	root.add_child(we)
	var ground := MeshInstance3D.new()
	var plane := PlaneMesh.new()
	plane.size = Vector2(8000, 8000)
	ground.mesh = plane
	ground.position.y = GROUND
	ground.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	var mat := StandardMaterial3D.new()
	mat.albedo_color = Color(0.8, 0.8, 0.8)
	mat.roughness = 1.0
	ground.material_override = mat
	root.add_child(ground)
	var sun := DirectionalLight3D.new()
	sun.shadow_enabled = true
	sun.light_energy = 1.2
	sun.directional_shadow_mode = DirectionalLight3D.SHADOW_PARALLEL_4_SPLITS
	sun.directional_shadow_max_distance = 1200.0
	root.add_child(sun)
	RenderingServer.directional_shadow_atlas_set_size(4096, false)

	var lights := [Vector3(0.1, -1.0, 0.05), Vector3(0.6, -0.7, 0.3), Vector3(-0.8, -0.5, 0.2), Vector3(0.1, -0.4, -0.9), Vector3(-0.3, -0.35, 0.9), Vector3(0.9, -0.3, 0.3)]
	var cameras := [[Vector3(0, 260, 320), Vector3(0, 0, 0)], [Vector3(-500, 120, 200), Vector3(-300, 0, -100)], [Vector3(700, 90, 700), Vector3(400, 20, 300)],
		[Vector3(200, 700, 100), Vector3(210, 0, 60)]]
	var different := 0
	var kept := 0
	var all := 0
	var shadows := 0
	for direction: Vector3 in lights:
		sun.look_at_from_position(Vector3.ZERO, direction)
		for view: Array in cameras:
			camera.look_at_from_position(view[0], view[1])
			_light(Vector3.ZERO)
			var full: PackedByteArray = await _picture()
			var fullCasters := _casters(inst)
			_light(direction)
			var culled: PackedByteArray = await _picture()
			var culledCasters := _casters(inst)
			all += fullCasters
			kept += culledCasters
			if full != culled:
				different += 1
				var bytes := 0
				for b in full.size():
					bytes += int(full[b] != culled[b])
				print("  light %s camera %s: %d bytes differ" % [direction, view[0], bytes])
			# the shadows are in the picture at all: without the light's shadow map it is another one
			sun.shadow_enabled = false
			if await _picture() != full:
				shadows += 1
			sun.shadow_enabled = true
	_check(different == 0, "the picture is the same without the casters left out (%d of %d differ)" % [different, lights.size() * cameras.size()])
	_check(shadows == lights.size() * cameras.size(), "every view has shadows in it (%d)" % shadows)
	_check(all == lights.size() * cameras.size() * FIELD * FIELD, "without a light direction every caster is drawn (%d)" % all)
	# tolerance: how many casters matter depends on the bound of the model, that most of this field do not is the point
	_check(kept > 0 and kept * 2 < all, "with it fewer than half of them are (%d of %d)" % [kept, all])
	# switching the direction off brings them all back
	_light(Vector3.ZERO)
	await _frames(2)
	_check(_casters(inst) == FIELD * FIELD, "without the direction every caster is back (%d)" % _casters(inst))
	ClassDB.class_call_static("W3DInstancer", "set_shadow_maps_enabled", false)
	print("SHADOW CASTER CULL %s" % ["PASS" if _failures == 0 else "FAIL"])
	quit(EXIT_PASS if _failures == 0 else EXIT_FAIL)
