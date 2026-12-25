# Offline inspection through OpenBFME's W3D renderer. Driven by unit_sheets.py.
extends SceneTree

const ANGLES = [-15.0, 90.0, 144.0]
const MOTIONS = ["idle", "walk", "attack", "death"]
const GRID = Vector2i(10, 3)

var studio: SubViewport
var camera: Camera3D
var job: Dictionary
var results := {}
var failed := false


func _initialize() -> void:
	call_deferred("_run")


func _mount(pack: String):
	var fs = ClassDB.instantiate("RetailFileSystem")
	if pack:
		var info = fs.set_asset_packs(PackedStringArray([pack]))
		results.pack = info
		if not info.ok or info.errors.size() or not info.models:
			printerr("Pack load failed ", info)
			return null
	var mounted = fs.mount_retail_paths(OS.get_environment("ROTWK_INSTALL"), OS.get_environment("BFME2_INSTALL"))
	if not mounted.ok:
		printerr("Retail mount failed ", mounted.errors)
		results.mount_errors = mounted.errors
		return null
	if pack:
		results.check = fs.get_asset_pack_report()
		for report in results.check.packs:
			if report.misfits.size():
				printerr("Incompatible models ", report.misfits)
				failed = true
	return fs


func _run() -> void:
	job = JSON.parse_string(FileAccess.get_file_as_string(OS.get_cmdline_user_args()[0]))
	var pack = _mount(job.pack)
	if not pack or job.get("check", false):
		_finish(failed or not pack)
		return
	var retail = _mount("") if job.retail else null
	if job.retail and not retail:
		_finish(true)
		return
	studio = SubViewport.new()
	camera = Camera3D.new()
	var zoom := not str(job.get("frame", "")).is_empty()
	studio.size = (Vector2i.ONE if zoom else GRID) * int(job.size)
	studio.own_world_3d = true
	studio.render_target_update_mode = SubViewport.UPDATE_DISABLED
	studio.msaa_3d = Viewport.MSAA_2X
	root.add_child(studio)
	studio.add_child(camera)
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 1 if zoom else GRID.y
	camera.position.z = 100 if zoom else 10
	camera.environment = Environment.new()
	camera.environment.background_mode = Environment.BG_COLOR
	camera.environment.background_color = Color("546474")
	camera.current = true
	results.renders = {}
	for row in job.rows:
		results.renders[row.id] = await _sheet(pack, row, false)
		if job.retail:
			results.renders[row.id + "-retail"] = await _sheet(retail, row, true)
	_finish(failed)


func _finish(bad: bool) -> void:
	var file := FileAccess.open(job.out.path_join("render.json"), FileAccess.WRITE)
	file.store_string(JSON.stringify(results, "  "))
	file.close()
	quit(1 if bad else 0)


func _sheet(fs, row: Dictionary, retail: bool) -> Dictionary:
	var w = ClassDB.instantiate("W3DInstancer")
	studio.add_child(w)
	var setup = w.setup(fs)
	w.set_auto_update(false)
	w.set_house_colors_enabled(true)
	w.set_pose_culling(false)
	w.set_draw_culling(false)
	var model = w.add_model(row.model) if setup.ok else -1
	var render := {"model": row.model, "frames": [], "missing": [], "errors": []}
	if model < 0:
		render.errors = [str(setup.errors), str(w.get_errors())]
		w.free()
		return render
	var report = w.get_model_report(model)
	# Neutral two-sided studio light with a warm key.
	RenderingServer.global_shader_parameter_set("w3d_amb_obj", Vector3(0.53, 0.54, 0.56))
	RenderingServer.global_shader_parameter_set("w3d_lcol_obj", Basis(Vector3(0.93, 0.88, 0.8), Vector3(0.36, 0.41, 0.47), Vector3(0.35, 0.35, 0.37)))
	RenderingServer.global_shader_parameter_set("w3d_ldir_obj", Basis(Vector3(-0.45, 0.55, 0.7).normalized(), Vector3(0.7, 0.1, 0.5).normalized(), Vector3(0.5, 0.7, -0.4).normalized()))
	var meshes := {}
	for sub in report.sub_objects:
		meshes[sub.name.get_slice(".", 1).to_upper()] = sub.name
	var columns := []
	var x := 0
	for motion in MOTIONS:
		var match_clip := {}
		var hidden := PackedStringArray()
		for part in row.get("hide", []):
			if meshes.has(part):
				hidden.append(meshes[part])
		var skipped := []
		for attempt in row.poses[motion]:
			var info = w.get_clip_info(model, attempt.clip)
			if not info.ok:
				skipped.append([attempt.clip, info.get("error", "unresolved")])
				continue
			match_clip = {"clip": info.name, "length": info.frames, "condition": attempt.conditions}
			for part in attempt.hide:
				if meshes.has(part):
					hidden.append(meshes[part])
			break
		if not skipped.is_empty():
			render.get_or_add("unresolved", []).append(skipped)
		var samples := [0.31] if motion == "idle" else [0.13, 0.47, 0.81]
		if match_clip.is_empty():
			render.missing.append(motion)
			if motion != "idle":
				x += samples.size()
				continue
			match_clip = {"clip": "", "length": 1, "condition": "bind only"}
			for part in row.get("bind_hide", []):
				if meshes.has(part):
					hidden.append(meshes[part])
		for t in samples:
			var frame := roundi(t * (match_clip.length - 1))
			var ids := []
			for angle in ANGLES:
				var instance = w.add_instance(model, Transform3D.IDENTITY)
				w.set_instance_house_color(instance, Color("408099"))
				if not w.set_instance_pose(instance, match_clip.clip, frame):
					render.errors.append("Failed pose " + match_clip.clip)
				if not hidden.is_empty() and not w.set_instance_hidden_subobjects(instance, hidden):
					render.errors.append("Failed hide " + str(hidden))
				ids.append(instance)
			render.frames.append({"x": x, "motion": motion, "clip": match_clip.clip, "frame": frame,
				"condition": match_clip.condition, "hidden": hidden})
			columns.append([x, ids, hidden])
			x += 1
	var zoom := not str(job.get("frame", "")).is_empty()
	var crops := []
	w.update_now()
	for col in columns:
		var pal: PackedFloat32Array = w.get_instance_palette(col[1][0])
		var cloud := PackedVector3Array()
		for item in row.bounds:
			# Added cap vertices also give us a matching frame for the
			# unmodified head in the side-by-side reference shot.
			var cap_reference := retail and str(item[0]).begins_with("XM_HAT")
			if not cap_reference and (not meshes.has(item[0]) or meshes[item[0]] in col[2]):
				continue
			var start := int(item[1]) * 12
			if start + 11 >= pal.size():
				continue
			for n in 8:
				var p := Vector3(item[2][3 if n & 1 else 0], item[2][4 if n & 2 else 1], item[2][5 if n & 4 else 2])
				var v := Vector3.ZERO
				for k in 3:
					var i := start + k * 4
					v[k] = p.dot(Vector3(pal[i], pal[i+1], pal[i+2])) + pal[i+3]
				cloud.push_back(Vector3(v.x, v.z, -v.y))
		if cloud.is_empty():
			render.errors.append("No projected bounds")
			w.free()
			return render
		for y in ANGLES.size():
			var rot := Basis(Vector3.RIGHT, deg_to_rad(float(job.get("tilt", 9)))) * Basis(Vector3.UP, deg_to_rad(ANGLES[y] - 90))
			var low := Vector3.INF
			var high := -Vector3.INF
			for p in cloud:
				var q := rot * p
				low = low.min(q)
				high = high.max(q)
			var scale_factor := 0.97 / maxf(0.01, maxf(high.x - low.x, high.y - low.y)) / float(job.get("margin", 1))
			var tile := Vector3(col[0]-4.5, 1.0-y, 0)
			if zoom:
				# A large body or wing can cover the neighbouring head in
				# the normal grid. Give each close-up its own camera crop.
				tile *= 256.0
				crops.append([tile, Vector2i(col[0], y) * int(job.size)])
			var center := tile - (low + high) * 0.5 * scale_factor
			w.set_instance_transform(col[1][y], Transform3D(rot.scaled(Vector3.ONE * scale_factor), center))
	w.update_now()
	var path: String = job.out.path_join(row.id + ("-retail" if retail else "") + ".png")
	var img: Image
	if zoom:
		for crop in crops:
			camera.position = crop[0] + Vector3(0, 0, 100)
			studio.render_target_update_mode = SubViewport.UPDATE_ONCE
			await RenderingServer.frame_post_draw
			var part := studio.get_texture().get_image()
			if img == null:
				var size := GRID * int(job.size)
				img = Image.create_empty(size.x, size.y, false, part.get_format())
				img.fill(camera.environment.background_color)
			img.blit_rect(part, Rect2i(Vector2i.ZERO, studio.size), crop[1])
	else:
		studio.render_target_update_mode = SubViewport.UPDATE_ONCE
		await RenderingServer.frame_post_draw
		img = studio.get_texture().get_image()
	if img.save_png(path) != OK:
		render.errors.append("Failed to write " + path)
		failed = true
	render.errors.append_array(w.get_errors())
	w.free()
	print("Rendered ", path)
	return render
