## GPU regression: a map's trees, shrubs and props lie under the local player's shroud, as its ground does.
## Uses the real retail scene; needs ROTWK_INSTALL, BFME2_INSTALL and a window.
## -- --captures=DIR saves viewport evidence, never extracted assets.
extends SceneTree
const BACK := Color(1.0, 0.0, 1.0)
const CENTRE := Vector2(2300.0, 1450.0) # SAGE x, y
const SIZE := 2400.0
var failures := 0
var vp: SubViewport
var layer: Node3D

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

## Shroud texels over the pictured ground, set past the game: L the red nibble, A the alpha nibble. `half` cuts the picture in two: 0 = no, 1 = the
## half of the lower SAGE x is shrouded, 2 = that of the lower SAGE y.
func texels(level: int, alpha: int, half := 0) -> void:
	var image := Image.create(64, 64, false, Image.FORMAT_LA8)
	image.fill(Color(level / 255.0, level / 255.0, level / 255.0, alpha / 255.0))
	if half > 0:
		image.fill_rect(Rect2i(0, 0, 32, 64) if half == 1 else Rect2i(0, 0, 64, 32), Color(0, 0, 0, 0))
	layer.set_object_shroud_texels(ImageTexture.create_from_image(image), Vector4(CENTRE.x - SIZE, CENTRE.y - SIZE, SIZE * 2.0, SIZE * 2.0))

## The pixels of `a` that are not those of `b` in the rectangle.
func differing(a: Image, b: Image, rect: Rect2i) -> int:
	var n := 0
	for y in range(rect.position.y, rect.end.y):
		for x in range(rect.position.x, rect.end.x):
			if a.get_pixel(x, y) != b.get_pixel(x, y):
				n += 1
	return n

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
	if not world.setup(fs).ok or not world.load_map("map good celduin", {"terrain": false, "animations": false, "fog": false}).ok:
		printerr("CLIENT LAYER SHROUD: scene setup failed")
		quit(1)
		return
	world.advance(0.2)
	world.set_auto_advance(false)
	world.set_process(false)
	# (no terrain of its own: the layer takes the shroud there too) only the client-only layer stays, before a colour no surface has
	layer = world.get_node("StaticObjects")
	for child in world.get_children():
		if child is Node3D and child != layer:
			child.hide()
	var camera := Camera3D.new()
	vp.add_child(camera)
	camera.environment = Environment.new()
	camera.environment.background_mode = Environment.BG_COLOR
	camera.environment.background_color = BACK
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = SIZE
	camera.position = Vector3(CENTRE.x, 900.0, -CENTRE.y)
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
	texels(119, 255)
	var fogged := await snapshot("fogged")
	texels(255, 255)
	var clear := await snapshot("clear")
	texels(255, 255, 1)
	var half_x := await snapshot("half-x")
	texels(255, 255, 2)
	var half_y := await snapshot("half-y")
	texels(255, 85)
	var fading := await snapshot("fading")

	var drawn := 0
	var dark := 0
	var off := 0
	for y in lit.get_height():
		for x in lit.get_width():
			var l := lit.get_pixel(x, y)
			# a saturated channel may have been brighter before the shroud's multiplication (vegetation.fxo saturates last)
			if l == empty.get_pixel(x, y) or maxf(l.r, l.g) > 0.99:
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
	# the picture is SAGE x to the right, y up; its middle is the texture's, one texel of blending is 75 units = 15 pixels
	var left := Rect2i(0, 0, 300, 480)
	var right := Rect2i(340, 0, 300, 480)
	var top := Rect2i(0, 0, 640, 220)
	var bottom := Rect2i(0, 260, 640, 220)
	for part in [["left", left], ["right", right], ["top", top], ["bottom", bottom]]:
		check(differing(lit, empty, part[1]) > 200, "the layer is in the picture's " + part[0] + " half")
	check(differing(half_x, empty, left) == 0 and differing(half_x, lit, right) == 0, "the half of the lower x is shrouded, the other clear")
	check(differing(half_y, empty, bottom) == 0 and differing(half_y, lit, top) == 0, "the half of the lower y is shrouded, the other clear")
	# alpha 85 / 255 is below the effect's reference 96: no foliage, the props stay
	var all := Rect2i(0, 0, 640, 480)
	var left_over := differing(fading, empty, all)
	print("CLIENT LAYER SHROUD pixels ", differing(lit, empty, all), " lit, ", left_over, " at alpha 85")
	check(left_over > 0 and left_over < differing(lit, empty, all), "at a texel alpha below 96 the foliage is gone and the props are not")
	vp.queue_free()
	await process_frame
	print("CLIENT LAYER SHROUD ", "PASS" if failures == 0 else "FAIL")
	quit(0 if failures == 0 else 1)
