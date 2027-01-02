extends SceneTree
## BFME1's Textures.big holds 15 TGAs under .dds names, the Palantir's globe among them. They load by their bytes, as in BFME1's own loader; a real DDS
## in a format that cannot be read stays an error. Needs BFME1_INSTALL, no GPU.

## the name a model, a shadow or a mapped image uses, and the size in the TGA's header
const TGA_UNDER_DDS := {
	"PalantirA.tga": Vector2i(256, 256),
	"ShadowI.tga": Vector2i(64, 64),
	"ShadowSpider2.tga": Vector2i(64, 64),
	"EXCracks.tga": Vector2i(358, 358),
	"AptComponents_001.tga": Vector2i(256, 256),
	"AptComponents_002.tga": Vector2i(256, 256),
	"AptComponents_003.tga": Vector2i(128, 128),
	"AptComponents_004.tga": Vector2i(256, 256),
	"S3_BD01LightingMap.tga": Vector2i(1024, 1024),
	"S3_BD02bLightingMap.tga": Vector2i(1024, 1024),
	"S3_BD03aLightingMap.tga": Vector2i(1024, 1024),
	"S3_BD03bLightingMap.tga": Vector2i(1024, 1024),
	"S3_BD03cLightingMap.tga": Vector2i(1024, 1024),
	"S3_LavaDuctLightingMap.tga": Vector2i(512, 512),
	"S3_TerrainaLightingMap.tga": Vector2i(1024, 1024),
}
var _failures: Array[String] = []


func _initialize() -> void:
	call_deferred("_run")


func _check(ok: bool, reason: String) -> bool:
	if not ok:
		_failures.append(reason)
		printerr("FAIL: ", reason)
	return ok


func _archive_path(name: String) -> String:
	return "art/textures/" + name.get_basename().to_lower() + ".dds"


## The pixel of an uncompressed 24-bit TGA (blue, green, red; the bottom row first), read without Godot's TGA reader.
func _pixel24(bytes: PackedByteArray, size: Vector2i, at: Vector2i) -> Color:
	var start := 18 + bytes[0] + ((size.y - 1 - at.y) * size.x + at.x) * 3
	return Color8(bytes[start + 2], bytes[start + 1], bytes[start])


func _check_loader(fs: RefCounted) -> void:
	var builder = ClassDB.instantiate("W3DModelBuilder")
	for name: String in TGA_UNDER_DDS:
		var bytes: PackedByteArray = fs.read_file(_archive_path(name))
		_check(bytes.slice(0, 4).get_string_from_ascii() != "DDS ", name + ": not a DDS in this installation")
		var expected := Image.new()
		if not _check(expected.load_tga_from_buffer(bytes) == OK, name + ": a TGA"):
			continue
		var texture: Texture2D = builder.load_texture(fs, name)
		if not _check(texture != null, name + ": " + str(builder.get_report().errors)):
			continue
		_check(builder.get_report().errors.is_empty(), name + ": " + str(builder.get_report().errors))
		var image := texture.get_image()
		_check(image.get_size() == TGA_UNDER_DDS[name], name + ": size " + str(image.get_size()))
		_check(image.get_data() == expected.get_data(), name + ": the file's pixels")
		if bytes[2] == 2 and bytes[16] == 24:
			for at: Vector2i in [Vector2i.ZERO, Vector2i(image.get_width() - 1, 0), Vector2i(3, image.get_height() - 1), image.get_size() / 2]:
				_check(image.get_pixelv(at) == _pixel24(bytes, image.get_size(), at), name + ": pixel " + str(at))
	# a DDS (16-bit bump map) without a reader: an error, never taken for a TGA
	_check(fs.read_file(_archive_path("LM_Ocean02.tga")).slice(0, 4).get_string_from_ascii() == "DDS ", "LM_Ocean02 is a DDS")
	_check(builder.load_texture(fs, "LM_Ocean02.tga") == null, "LM_Ocean02 does not load")
	_check(builder.get_report().errors.has("could not decode texture art\\textures\\lm_ocean02.dds"), str(builder.get_report().errors))


## The models that name them, through the game's own renderer.
func _check_models(fs: RefCounted) -> void:
	var renderer = ClassDB.instantiate("W3DInstancer")
	root.add_child(renderer)
	if not _check(renderer.setup(fs).ok, "renderer setup"):
		return
	for model: String in ["Palantir", "Shell03BrdDur"]:
		var report: Dictionary = renderer.get_model_report(renderer.add_model(model))
		var undecoded: Array = Array(report.errors).filter(func(line: String) -> bool: return line.contains("could not decode"))
		_check(undecoded.is_empty(), model + ": " + str(undecoded))
	renderer.free()


func _run() -> void:
	var install := OS.get_environment("BFME1_INSTALL")
	if install.is_empty():
		print("BFME1 TEXTURE BYTES SKIP: set BFME1_INSTALL")
		quit(77)
		return
	var fs = ClassDB.instantiate("RetailFileSystem")
	if _check(fs.mount_bfme1_path(install).ok, "BFME1 mount"):
		_check_loader(fs)
		_check_models(fs)
	if _failures.is_empty():
		print("BFME1 TEXTURE BYTES PASS")
		quit()
		return
	printerr(_failures.size(), " check(s) failed")
	quit(1)
