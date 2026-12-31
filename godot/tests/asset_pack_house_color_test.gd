## An asset pack's own team-colour mask (HouseTexture) must be the one that is recoloured, not the game's.
## Needs the game folders; draws nothing. Before the fix the pack's mask was ignored and the game's was used.
extends SceneTree
const MASK := "hc_gumanatarms04"
const MODEL := "gumaarms_skn"
const RED := 128 # how bright the mask is
const HOLE := 0 # alpha of the texel without team colour
var _failures := 0

func _check(ok: bool, reason: String) -> void:
	if ok: return
	_failures += 1
	printerr("FAIL: ", reason)

func _initialize() -> void:
	if OS.get_environment("ROTWK_INSTALL").is_empty() or OS.get_environment("BFME2_INSTALL").is_empty():
		quit(77)
		return
	var pack := OS.get_cache_dir().path_join("openbfme-pack-house-%d" % OS.get_process_id())
	_check(DirAccess.make_dir_recursive_absolute(pack) == OK, "could not make the pack folder")
	var mask := Image.create(8, 4, false, Image.FORMAT_RGBA8)
	mask.fill(Color8(RED, RED, RED, 255))
	mask.set_pixel(5, 2, Color8(RED, RED, RED, HOLE))
	_check(mask.save_png(pack.path_join(MASK + ".png")) == OK, "could not write the mask")
	var found := _baked_masks(pack)
	_check(found.size() == 1, "one material of %s uses the mask of 8x4, found %d" % [MODEL, found.size()])
	for image: Image in found:
		for y in 4:
			for x in 8:
				var want := Color8(0, RED * 255 >> 8, 0, HOLE if x == 5 and y == 2 else 255) # red x the pure green team colour
				_check(image.get_pixel(x, y) == want, "texel %d,%d is %s, not %s" % [x, y, image.get_pixel(x, y), want])
	_check(_baked_masks("").is_empty(), "without the pack the game's own mask is used")
	DirAccess.remove_absolute(pack.path_join(MASK + ".png"))
	DirAccess.remove_absolute(pack)
	if _failures: printerr(_failures, " check(s) failed")
	else: print("ASSET PACK HOUSE COLOUR PASS")
	quit(1 if _failures else 0)

## The recoloured masks of the model that have the size of the pack's mask.
func _baked_masks(pack: String) -> Array[Image]:
	var out: Array[Image] = []
	var fs = ClassDB.instantiate("RetailFileSystem")
	if pack: _check(fs.set_asset_packs(PackedStringArray([pack])).ok, "the pack was not accepted")
	_check(fs.mount_retail().ok, "the game files were not mounted")
	var renderer = ClassDB.instantiate("W3DInstancer")
	root.add_child(renderer)
	_check(renderer.setup(fs).ok, "the renderer was not set up")
	renderer.set_house_colors_enabled(true)
	var model: int = renderer.add_model_colored(MODEL, 1, PackedInt64Array([0xff00ff00]))
	_check(renderer.add_instance(model, Transform3D.IDENTITY) == 0, "the first instance of a new renderer is 0")
	renderer.update_now()
	for child in renderer.get_children():
		if not child is MultiMeshInstance3D: continue
		var mesh: Mesh = child.multimesh.mesh
		for surface in mesh.get_surface_count():
			var material := mesh.surface_get_material(surface) as ShaderMaterial
			var texture = material.get_shader_parameter("w3d_hc_tex") if material else null
			if texture == null: continue
			var image: Image = texture.get_image()
			if image.get_size() == Vector2i(8, 4): out.append(image)
	if pack.is_empty():
		_check_archive_variants(renderer)
	renderer.queue_free()
	return out

## The second team's geometry is the same, but its mask must come from
## the original texels. Recolouring the first green result would lose red.
func _check_archive_variants(renderer) -> void:
	var before: Dictionary = renderer.get_stats()
	var model: int = renderer.add_model_colored(MODEL, 1, PackedInt64Array([0xffff0000]))
	_check(renderer.add_instance(model, Transform3D.IDENTITY) == 1, "second colour creates a separate instance")
	renderer.update_now()
	var after: Dictionary = renderer.get_stats()
	_check(after.get("house_source_hits", -1) == before.get("house_source_hits", 0) + 2, "reuse the shield and soldier masks")
	_check(after.get("house_source_bytes", -1) == before.get("house_source_bytes", 0), "a second colour needs no second source")
	# tolerance: one model can contain several submeshes.
	_check(after.get("mesh_conversion_hits", 0) > before.get("mesh_conversion_hits", 0), "reuse converted geometry")
	var colours := {}
	for child in renderer.get_children():
		if not child is MultiMeshInstance3D: continue
		var mesh: Mesh = child.multimesh.mesh
		for surface in mesh.get_surface_count():
			var material := mesh.surface_get_material(surface) as ShaderMaterial
			var texture = material.get_shader_parameter("w3d_hc_tex") if material else null
			if texture == null: continue
			var pixels: PackedByteArray = texture.get_image().get_data()
			var channels := 0
			for offset in range(0, pixels.size(), 4):
				if pixels[offset] != 0: channels |= 1
				if pixels[offset + 1] != 0: channels |= 2
				if pixels[offset + 2] != 0: channels |= 4
			colours[channels] = true
	_check(colours.size() == 2 and colours.has(1) and colours.has(2), "distinct red and green masks after both builds")
