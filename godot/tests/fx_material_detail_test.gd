## Options' Shader Detail reaches the materials of a loaded game's models (stops S-3402, S-023): the technique of normalmapped.fxo each FX surface is drawn
## with, at the four levels, for a building authored as Default and for Orthanc's tower, which is authored as Default_L.
##   godot --headless --path godot --script res://tests/fx_material_detail_test.gd   (needs ROTWK_INSTALL and BFME2_INSTALL;
## BFME2 alone loads no game yet, stop S-1321 in docs/EDITIONS.md)
extends SceneTree

const MAP := "map good celduin"

var _failures := 0


func _initialize() -> void:
	call_deferred("_run")


func _check(ok: bool, what: String) -> void:
	print(("  ok   " if ok else "  FAIL ") + what)
	if not ok:
		_failures += 1


## The techniques of a model's FX surfaces, by the inputs their shaders declare: how many draw as Default_L, Default_M and Default
func _techniques(inst: Node3D) -> Array:
	var counts := [0, 0, 0]
	var seen := {}
	for node in inst.find_children("*", "GeometryInstance3D", true, false):
		var materials: Array = [node.material_override]
		var mesh: Mesh = node.multimesh.mesh if node is MultiMeshInstance3D and node.multimesh else node.mesh if node is MeshInstance3D else null
		if mesh:
			for i in mesh.get_surface_count():
				materials.append(mesh.surface_get_material(i))
		for material in materials:
			if not (material is ShaderMaterial) or seen.has(material.get_instance_id()):
				continue
			seen[material.get_instance_id()] = true
			var code: String = material.shader.code
			if code.contains("varying vec3 v_lt1;"):
				counts[1] += 1
			elif code.contains("varying vec3 v_fxlit;"):
				counts[0] += 1
			elif code.contains("varying vec4 v_light4;"):
				counts[2] += 1
	return counts


func _run() -> void:
	if OS.get_environment("ROTWK_INSTALL").is_empty() or OS.get_environment("BFME2_INSTALL").is_empty():
		print("SKIP: fx material detail needs ROTWK_INSTALL and BFME2_INSTALL")
		quit(77)
		return
	var fs: RefCounted = ClassDB.instantiate("RetailFileSystem")
	if not fs.mount_retail().ok:
		_check(false, "retail mount succeeds")
		quit(1)
		return
	for level in 4:
		ClassDB.class_call_static("GameWorld", "set_detail_tiers", true, 2, level, level >= 2, true, 3, 4, 3)
		var world: Node3D = ClassDB.instantiate("GameWorld")
		var setup: Dictionary = world.setup(fs)
		var loaded: Dictionary = world.load_map(MAP, {"seed": 5}) if setup.ok else setup
		_check(loaded.ok, "the map loads at Shader Detail %d %s" % [level, loaded if not loaded.ok else ""])
		var barracks: Array = []
		var tower: Array = []
		for model_name in ["GBBarracks_SKN", "IBTwrOrthanc"]:
			var inst: Node3D = ClassDB.instantiate("W3DInstancer")
			root.add_child(inst)
			_check(inst.setup(fs).ok, "renderer setup")
			var model: int = inst.add_model(model_name)
			_check(model >= 0, "%s builds" % model_name)
			inst.add_instance(model, Transform3D.IDENTITY, "", 0.0, 1.0)
			inst.update_now()
			var counts := _techniques(inst)
			print("  %s at %d: %s" % [model_name, level, counts])
			if model_name == "IBTwrOrthanc":
				tower = counts
			else:
				barracks = counts
			inst.free()
		var expected := [0, 0, 0]
		expected[mini(level, 2)] = 4
		_check(barracks == expected, "level %d: the barracks' 4 FX surfaces are drawn with the level's technique" % level)
		_check(tower == [1, 0, 0], "level %d: Orthanc's tower keeps Default_L" % level)
		world.free()
	print("FX MATERIAL DETAIL %s" % ("PASS" if _failures == 0 else "FAIL"))
	quit(0 if _failures == 0 else 1)
