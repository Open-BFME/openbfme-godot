## Lane CAMFADE-1 (S-096, issue 786): a mountain with AlphaCameraFade* fades out as the camera comes near (RW 0x4B52C8). Needs a window and the retail files:
##
##   godot --path godot --script res://tests/camera_distance_fade_test.gd
##
## A headless run prints SKIP (exit 77). BlueMtnMountainOpen (outer radius 600, inner 250, opacity 0 there) stands on a map; each camera position is captured
## without and with it, and the share of changed pixels where its rock is tells whether it is drawn: running, paused (the camera still moves) and with EffectsLOD Low.
extends SceneTree

const AT := Vector2(800.0, 800.0)
const HIDDEN := 0.3 # at most this share of the pixels changes (the map's own animation)
const DRAWN := 0.6

var _failures := 0
var _world: Node3D
var _camera: Camera3D


func _initialize() -> void:
	call_deferred("_run")


func _check(ok: bool, what: String) -> void:
	print("  ok   " if ok else "  FAIL ", what)
	_failures += 0 if ok else 1


func _run() -> void:
	if DisplayServer.get_name() == "headless" or OS.get_environment("ROTWK_INSTALL").is_empty() or OS.get_environment("BFME2_INSTALL").is_empty():
		print("SKIP: the camera distance fade needs a window, ROTWK_INSTALL and BFME2_INSTALL")
		quit(77)
		return
	var fs: RefCounted = ClassDB.instantiate("RetailFileSystem")
	_world = ClassDB.instantiate("GameWorld")
	root.add_child(_world)
	if not fs.mount_retail().ok or not _world.setup(fs).ok or not _world.load_map("map good celduin", {"seed": 5, "test_hooks": true, "terrain": true}).ok:
		_check(false, "the map loads")
		quit(1)
		return
	_world.set_shroud_drawn(false)
	_camera = Camera3D.new()
	_camera.far = 5000.0
	root.add_child(_camera)
	_camera.make_current()
	await _shot(700.0, 60) # the map's own light and weather settle
	var bare := {}
	for distance in [100.0, 400.0, 700.0]:
		bare[distance] = await _shot(distance)
	var id: int = _world.create_object("BlueMtnMountainOpen", 0, AT.x, AT.y, 0.0)
	_check(_world.get_object(id).get("ok", false), "the mountain stands")
	var far := _changed(bare[700.0], await _shot(700.0))
	var between := _changed(bare[400.0], await _shot(400.0))
	var near := _changed(bare[100.0], await _shot(100.0))
	_check(far > DRAWN, "beyond the outer radius it is drawn (%.3f)" % far)
	_check(between > DRAWN, "between the radii it is drawn (%.3f)" % between)
	_check(near < HIDDEN, "inside the inner radius it is not (%.3f)" % near)
	await _shot(700.0)
	_world.set_paused(true)
	near = _changed(bare[100.0], await _shot(100.0))
	far = _changed(bare[700.0], await _shot(700.0))
	_check(near < HIDDEN, "paused: not drawn inside the inner radius (%.3f)" % near)
	_check(far > DRAWN, "paused: drawn again beyond the outer radius (%.3f)" % far)
	_world.set_paused(false)
	_world.set_effects_lod(1)
	between = _changed(bare[400.0], await _shot(400.0))
	_check(between < HIDDEN, "EffectsLOD Low: hidden between the radii (%.3f)" % between)
	_world.free()
	print("CAMERA DISTANCE FADE %s" % ("PASS" if _failures == 0 else "FAIL"))
	quit(0 if _failures == 0 else 1)


## the picture with the camera `distance` south of the mountain, looking at its foot: the part where its rock is
func _shot(distance: float, frames := 6) -> Image:
	var ground: float = _world.get_ground_height(AT.x, AT.y)
	_camera.position = Vector3(AT.x, ground + 600.0, -AT.y + distance)
	_camera.look_at(Vector3(AT.x, ground, -AT.y))
	for i in frames:
		_world.advance(0.02)
		await process_frame
	await RenderingServer.frame_post_draw
	var image := root.get_texture().get_image()
	image.convert(Image.FORMAT_RGB8)
	var rock := Vector2i(_camera.unproject_position(Vector3(AT.x, ground + 150.0, -AT.y - 60.0)))
	image = image.get_region(Rect2i(rock - Vector2i(60, 60), Vector2i(120, 120)))
	image.resize(40, 40)
	return image


func _changed(a: Image, b: Image) -> float:
	var n := 0
	for y in a.get_height():
		for x in a.get_width():
			var p := a.get_pixel(x, y)
			var q := b.get_pixel(x, y)
			n += 1 if absf(p.r - q.r) + absf(p.g - q.g) + absf(p.b - q.b) > 0.08 else 0
	return float(n) / (a.get_width() * a.get_height())
