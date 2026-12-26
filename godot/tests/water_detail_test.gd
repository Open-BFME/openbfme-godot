## Options' Water Detail (WaterLOD) in the map builder: every level draws the map's two waters with their grid, material file and WaterShader.fx
## technique, Low leaves out the rivers whose minimum is Medium, and a level that does not exist is a named failure. Needs the retail files, no window.
extends SceneTree

const MAP := "map wor fangorn"
const RIVERS := 9
## per level and water area: the material file, the technique it names, the technique drawn, the shader's pca_mode, the grid's cells
const LEVELS := [
	[["wtr_Riv_pondL", "PCA_L", "PCA_L", 0, 40.0], ["WaterPlanePCAL", "PCA_L", "PCA_L", 0, 40.0]],
	[["wtr_Riv_pondM", "BumpSpecular", "BumpSpecular_M", 0, 40.0], ["WaterPlanePCA", "PCA_U", "PCA_M", 3, 40.0]],
	[["wtr_Riv_pond", "BumpSpecular", "BumpSpecular", 0, 40.0], ["WaterPlanePCA", "PCA_U", "PCA", 1, 40.0]],
	[["wtr_Riv_pond", "BumpSpecular", "BumpSpecular", 0, 20.0], ["WaterPlanePCA", "PCA_U", "PCA_U", 2, 20.0]]]


func _initialize() -> void:
	call_deferred("_run")


func _fail(message: String) -> void:
	push_error("FAIL: " + message)
	quit(1)


func _run() -> void:
	if OS.get_environment("ROTWK_INSTALL").is_empty() or OS.get_environment("BFME2_INSTALL").is_empty():
		print("SKIP: set ROTWK_INSTALL and BFME2_INSTALL")
		quit(77)
		return
	create_timer(300).timeout.connect(func(): _fail("water detail test timed out"))
	var fs = ClassDB.instantiate("RetailFileSystem")
	if not fs.mount_retail().ok:
		_fail("mount_retail")
		return
	var builder = ClassDB.instantiate("MapTerrainBuilder")
	if builder.build_map(fs, MAP, {"water_lod": 4}) != null or not str(builder.get_report().get("errors", [])).contains("water_lod 4"):
		_fail("water_lod 4 is no level: " + str(builder.get_report().get("errors", [])))
		return
	for level in LEVELS.size():
		var map: Node3D = builder.build_map(fs, MAP, {"terrain": false, "roads": false, "markers": false, "fog": false, "water_lod": level})
		var report: Dictionary = builder.get_report()
		if map == null or not report.errors.is_empty():
			_fail("level %d: %s" % [level, report.errors])
			return
		var got := []
		for i in report.water.materials.size():
			var material: Dictionary = report.water.materials[i]
			var shader: ShaderMaterial = map.get_node("StandingWater").get_child(i).mesh.surface_get_material(0)
			if shader.get_shader_parameter("low_technique") != material.technique.ends_with("_L"):
				_fail("level %d, %s: low_technique %s" % [level, material.technique, shader.get_shader_parameter("low_technique")])
				return
			var mode = shader.get_shader_parameter("pca_mode")
			got.append([material.file, material.authored_technique, material.technique, 0 if mode == null else mode, material.grid_spacing])
		print("WATER DETAIL ", level, ": ", got, ", rivers ", report.rivers.rendered, ", below their minimum ", report.rivers.below_minimum_water_lod)
		var rivers := 0 if level == 0 else RIVERS
		if got != LEVELS[level] or report.water.water_lod != level or report.rivers.rendered != rivers or report.rivers.below_minimum_water_lod != RIVERS - rivers:
			_fail("level %d: want %s and %d rivers" % [level, LEVELS[level], rivers])
			return
		map.free()
	print("WATER DETAIL PASS: ", LEVELS.size(), " levels")
	quit()
