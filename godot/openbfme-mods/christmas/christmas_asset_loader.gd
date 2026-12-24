## Read the same original GLB in the source tree and in exported builds.
## Merge each model into one multi-surface mesh and keep the light materials.
## GPL-3.0.
extends RefCounted

const TWINKLE_CHANNELS := {
	"FairyLight_Warm": {"phase": 0.0, "speed": 2.1, "min": 1.8, "max": 4.2},
	"FairyLight_Red": {"phase": 1.57, "speed": 2.4, "min": 1.6, "max": 4.0},
	"FairyLight_Gold": {"phase": 3.14, "speed": 1.9, "min": 1.9, "max": 4.4},
	"FairyLight_Blue": {"phase": 4.71, "speed": 2.6, "min": 1.5, "max": 3.8},
	"StarTopper": {"phase": 0.6, "speed": 1.35, "min": 2.8, "max": 5.2},
	"LanternGlow": {"phase": 2.2, "speed": 3.2, "min": 2.9, "max": 4.5},
	"RudolphGlow": {"phase": 0.9, "speed": 2.3, "min": 3.2, "max": 5.4},
	"IceSparkle": {"phase": 3.7, "speed": 3.6, "min": 1.3, "max": 3.1},
}

var meshes := {}         # model_key -> ArrayMesh
var bounds := {}         # model_key -> AABB
var material_names := {} # model_key -> PackedStringArray
var twinkle_entries := [] # [{ mat: BaseMaterial3D, channel: String, base_energy: float }]
var errors := PackedStringArray()
static var _gltf_ext_registered := false


static func _ensure_gltf_extension() -> void:
	if _gltf_ext_registered:
		return
	_gltf_ext_registered = true
	GLTFDocument.register_gltf_document_extension(GLTFDocumentExtensionConvertImporterMesh.new())


func load_manifest(manifest_path: String) -> Dictionary:
	var raw := FileAccess.get_file_as_string(manifest_path)
	if raw.is_empty():
		errors.append("christmas manifest unreadable: " + manifest_path)
		return {}
	var parsed = JSON.parse_string(raw)
	if not (parsed is Dictionary):
		errors.append("christmas manifest invalid JSON: " + manifest_path)
		return {}
	return parsed


func load_all_from_manifest(manifest_path: String) -> bool:
	meshes.clear()
	bounds.clear()
	material_names.clear()
	twinkle_entries.clear()
	errors.clear()
	var manifest := load_manifest(manifest_path)
	if manifest.is_empty():
		return false
	var base_dir := manifest_path.get_base_dir()
	var models: Dictionary = manifest.get("models", {})
	if models.is_empty():
		errors.append("christmas manifest declares no models")
		return false
	var ok := true
	for key in models:
		var rel := str(models[key])
		var full_path := base_dir.path_join(rel)
		var mesh := load_glb_as_merged_mesh(full_path, str(key))
		if mesh == null:
			ok = false
		else:
			meshes[str(key)] = mesh
			bounds[str(key)] = mesh.get_aabb()
	return ok


func load_glb_as_merged_mesh(path: String, key: String) -> ArrayMesh:
	var scene_root := load_glb_scene(path)
	if scene_root == null:
		return null
	var merged := ArrayMesh.new()
	var found_mats := PackedStringArray()
	var st_by_mat := {} # mat_key -> { mat: Material, tools: Array[SurfaceTool] }
	_collect_mesh_surfaces(scene_root, Transform3D.IDENTITY, st_by_mat, found_mats)
	scene_root.free()
	if st_by_mat.is_empty():
		errors.append("%s (%s): glTF contained no mesh geometry" % [key, path])
		return null
	for mat_id in st_by_mat:
		var bucket: Dictionary = st_by_mat[mat_id]
		var st: SurfaceTool = bucket.st
		var mat: Material = bucket.mat
		var surface_idx := merged.get_surface_count()
		st.commit(merged)
		if mat != null:
			merged.surface_set_material(surface_idx, mat)
	if merged.get_surface_count() == 0:
		errors.append("%s (%s): merged mesh has 0 surfaces" % [key, path])
		return null
	material_names[key] = found_mats
	return merged


func load_glb_scene(path: String) -> Node3D:
	if not FileAccess.file_exists(path):
		errors.append("Missing Christmas model: " + path)
		return null
	var bytes := FileAccess.get_file_as_bytes(path)
	if bytes.size() < 12:
		errors.append("truncated glTF asset: " + path)
		return null
	_ensure_gltf_extension()
	var gltf := GLTFDocument.new()
	var state := GLTFState.new()
	if "handle_binary_image_mode" in state:
		state.set("handle_binary_image_mode", GLTFState.HANDLE_BINARY_IMAGE_MODE_EMBED_AS_UNCOMPRESSED)
	elif "handle_binary_image" in state:
		state.set("handle_binary_image", GLTFState.HANDLE_BINARY_EMBED_AS_UNCOMPRESSED)
	var err := gltf.append_from_buffer(bytes, path.get_base_dir(), state)
	if err != OK:
		errors.append("GLTFDocument parse failed (%d) for %s" % [err, path])
		return null
	var node := gltf.generate_scene(state)
	if node == null or not (node is Node3D):
		if node != null:
			node.free()
		errors.append("GLTFDocument produced no Node3D root for " + path)
		return null
	return node as Node3D


func update_twinkle(time_sec: float) -> void:
	for entry in twinkle_entries:
		var mat: BaseMaterial3D = entry.mat
		if mat == null:
			continue
		var cfg: Dictionary = TWINKLE_CHANNELS[entry.channel]
		var wave := 0.5 + 0.5 * sin(time_sec * float(cfg.speed) + float(cfg.phase))
		# Soft twinkling shimmer with a subtle secondary harmonic so bulbs feel alive.
		var shimmer := 0.5 + 0.5 * sin(time_sec * float(cfg.speed) * 1.73 + float(cfg.phase) * 2.1)
		var blend := clampf(wave * 0.72 + shimmer * 0.28, 0.0, 1.0)
		mat.emission_energy_multiplier = lerpf(float(cfg.min), float(cfg.max), blend)


func _collect_mesh_surfaces(node: Node, parent_xf: Transform3D, st_by_mat: Dictionary, found_mats: PackedStringArray) -> void:
	var xf := parent_xf
	if node is Node3D:
		xf = parent_xf * (node as Node3D).transform
	if node is MeshInstance3D:
		var mi := node as MeshInstance3D
		var src: Mesh = mi.mesh
		if src != null:
			for s in src.get_surface_count():
				var mat: Material = mi.get_active_material(s)
				if mat == null:
					mat = src.surface_get_material(s)
				var mat_name := ""
				if mat != null:
					mat_name = mat.resource_name
					if not mat_name.is_empty() and not found_mats.has(mat_name):
						found_mats.append(mat_name)
					var arrs := src.surface_get_arrays(s)
					if arrs.size() > Mesh.ARRAY_COLOR and arrs[Mesh.ARRAY_COLOR] != null and (arrs[Mesh.ARRAY_COLOR] as PackedColorArray).size() > 0 and mat is BaseMaterial3D:
						(mat as BaseMaterial3D).vertex_color_use_as_albedo = true
					_register_twinkle_material(mat)
				var mat_key := str(mat.get_instance_id()) if mat != null else "__default__"
				if not st_by_mat.has(mat_key):
					var st := SurfaceTool.new()
					st.begin(Mesh.PRIMITIVE_TRIANGLES)
					st_by_mat[mat_key] = {"st": st, "mat": mat}
				var st_bucket: SurfaceTool = st_by_mat[mat_key].st
				st_bucket.append_from(src, s, xf)
	for child in node.get_children():
		_collect_mesh_surfaces(child, xf, st_by_mat, found_mats)


func _register_twinkle_material(mat: Material) -> void:
	if not (mat is BaseMaterial3D):
		return
	var bm := mat as BaseMaterial3D
	var ch := _match_twinkle_channel(bm.resource_name)
	if ch.is_empty():
		return
	for existing in twinkle_entries:
		if existing.mat == bm:
			return
	bm.emission_enabled = true
	twinkle_entries.append({
		"mat": bm,
		"channel": ch,
		"base_energy": bm.emission_energy_multiplier,
	})


static func _match_twinkle_channel(mat_name: String) -> String:
	for key in TWINKLE_CHANNELS:
		if mat_name == key or mat_name.begins_with(key + ".") or mat_name.begins_with(key + "_"):
			return key
	return ""
