## GPU regression: a map's trees, shrubs and props lie under the local player's shroud, as its ground does.
## Uses the real retail scene; needs ROTWK_INSTALL, BFME2_INSTALL and a window.
## -- --captures=DIR saves viewport evidence, never extracted assets.
extends SceneTree
const BACK := Color(1.0, 0.0, 1.0)
var failures := 0
var vp: SubViewport

func _initialize() -> void:
	call_deferred("run")

func check(ok: bool, reason: String) -> void:
	print("CLIENT LAYER SHROUD ", "ok " if ok else "FAIL ", reason)
	if not ok:
		failures += 1

func snapshot(name: String) -> Image:
	for i in 5:
		await process_frame
		RenderingServer.force_draw(true, 0.0)
	var image := vp.get_texture().get_image()
	image.convert(Image.FORMAT_RGB8)
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--captures="):
			var folder := arg.trim_prefix("--captures=")
			DirAccess.make_dir_recursive_absolute(folder)
			check(image.save_png(folder.path_join(name + ".png")) == OK, "save " + name)
	return image

## A shroud texel over the whole map, set past the game: L the red nibble, A the alpha nibble.
func texel(level: int, alpha: int) -> void:
	var image := Image.create_from_data(1, 1, false, Image.FORMAT_LA8, PackedByteArray([level, alpha]))
	RenderingServer.global_shader_parameter_set("w3d_shroud_tex", ImageTexture.create_from_image(image))
	RenderingServer.global_shader_parameter_set("w3d_shroud_rect", Vector4(-10000, -10000, 30000, 30000))

func run() -> void:
	if DisplayServer.get_name() == "headless":
		print("SKIP: requires GPU")
		quit(77)
		return
	if OS.get_environment("ROTWK_INSTALL").is_empty() or OS.get_environment("BFME2_INSTALL").is_empty():
		print("SKIP: requires ROTWK_INSTALL and BFME2_INSTALL")
		quit(77)
		return
	var fs = ClassDB.instantiate("RetailFileSystem")
	if not fs.mount_retail().ok:
		printerr("CLIENT LAYER SHROUD: mount failed")
		quit(1)
		return
	vp = SubViewport.new()
	vp.size = Vector2i(640, 480)
	vp.own_world_3d = true
	vp.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(vp)
	var world = ClassDB.instantiate("GameWorld")
	vp.add_child(world)
	if not world.setup(fs).ok or not world.load_map("map good celduin", {"terrain": true, "animations": false, "fog": false}).ok:
		printerr("CLIENT LAYER SHROUD: scene setup failed")
		quit(1)
		return
	world.advance(0.2)
	world.set_auto_advance(false)
	world.set_process(false)
	# only the client-only layer stays, before a colour no surface has
	var layer: Node3D = world.get_node("StaticObjects")
	for child in world.get_children():
		if child is Node3D and child != layer:
			child.hide()
	var camera := Camera3D.new()
	vp.add_child(camera)
	camera.environment = Environment.new()
	camera.environment.background_mode = Environment.BG_COLOR
	camera.environment.background_color = BACK
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 2400.0
	camera.position = Vector3(2300.0, 900.0, -1450.0)
	camera.rotation_degrees.x = -90.0
	camera.current = true

	layer.hide()
	var empty := await snapshot("empty")
	layer.show()
	world.set_shroud_drawn(false)
	var lit := await snapshot("lit")
	# a map opened without a game setup has no explored cell: everything is shrouded
	world.set_shroud_drawn(true)
	var shrouded := await snapshot("shrouded")
	texel(119, 255)
	var fogged := await snapshot("fogged")
	texel(255, 255)
	var clear := await snapshot("clear")

	var drawn := 0
	var dark := 0
	var off := 0
	for y in lit.get_height():
		for x in lit.get_width():
			var l := lit.get_pixel(x, y)
			if l == empty.get_pixel(x, y):
				continue
			drawn += 1
			var f := fogged.get_pixel(x, y)
			# tolerance: the 8 bit read-back of both pictures, one step each, and the sRGB round trip
			if absf(f.r - l.r * 119.0 / 255.0) <= 3.0 / 255.0 and absf(f.g - l.g * 119.0 / 255.0) <= 3.0 / 255.0:
				dark += 1
			else:
				off += 1
	print("CLIENT LAYER SHROUD pixels drawn ", drawn, ", at 7/15 when fogged ", dark, ", not ", off)
	check(drawn > 2000, "the client-only layer is in the picture")
	check(shrouded.get_data() == empty.get_data(), "nothing of it is drawn in the shroud")
	check(dark >= drawn * 9 / 10, "in the fog it is drawn at 7/15 of its colour")
	check(clear.get_data() == lit.get_data(), "a clear texel leaves it as it is")
	vp.queue_free()
	await process_frame
	print("CLIENT LAYER SHROUD ", "PASS" if failures == 0 else "FAIL")
	quit(0 if failures == 0 else 1)
