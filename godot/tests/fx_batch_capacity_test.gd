## FXPlayer must draw only live particles as a burst grows and expires.
## Run headless with retail installs, or with a real renderer.
extends SceneTree

var failed := false

func _initialize() -> void:
	call_deferred("_run")

func _check(ok: bool, message: String) -> void:
	if not ok:
		printerr("FX CAPACITY FAIL ", message)
		failed = true

func _run() -> void:
	if OS.get_environment("ROTWK_INSTALL").is_empty() or OS.get_environment("BFME2_INSTALL").is_empty():
		print("SKIP: set ROTWK_INSTALL and BFME2_INSTALL")
		quit(77)
		return
	var fs: RefCounted = ClassDB.instantiate("RetailFileSystem")
	var mount: Dictionary = fs.mount_retail()
	if not mount.ok:
		printerr("FX CAPACITY FAIL ", mount.errors)
		quit(1)
		return
	var fx: Node3D = ClassDB.instantiate("FXPlayer")
	root.add_child(fx)
	var setup: Dictionary = fx.setup(fs)
	if not setup.ok:
		printerr("FX CAPACITY FAIL ", setup.errors)
		quit(1)
		return
	for gpu in [false, true]:
		await _burst(fx, gpu)
	print("FX CAPACITY ", "FAIL" if failed else "PASS")
	quit(1 if failed else 0)

func _burst(fx: Node3D, gpu: bool) -> void:
	fx.clear()
	await process_frame
	var name := "ProbeGpu" if gpu else "ProbeSprite"
	var text := "FXParticleSystem %s\n  System\n    Priority = ALWAYS_RENDER\n    ParticleName = Probe.tga\n" % name
	if gpu:
		text += "    Type = GPU_PARTICLE\n"
	text += "    Shader = ADDITIVE\n    SystemLifetime = 10\n    Lifetime = 7 7\n    Size = 1 1\n    BurstCount = 1 1\n    BurstDelay = 0 0\n  End\n"
	text += "  EmissionVolume = PointEmissionVolume\n  End\n  EmissionVelocity = OrthoEmissionVelocity\n  End\n"
	text += "  Color = DefaultColor\n    Color1 = R:255 G:0 B:0 0\n  End\n  Alpha = DefaultAlpha\n    Alpha1 = 1 1 0\n  End\n"
	text += "  Update = DefaultUpdate\n  End\n  Draw = %s\n  End\nEnd\n" % ("GpuDraw" if gpu else "DefaultDraw")
	var errors: Array = fx.define_ini(name + ".ini", text)
	_check(errors.is_empty(), "%s definition %s" % [name, errors])
	_check(fx.play_particle_system(name, Vector3.ZERO) != 0, name + " started")
	var rising := false
	var falling := false
	var previous := 0
	for step in 20:
		fx.step_once()
		fx.rebuild()
		var stats: Dictionary = fx.get_stats()
		var live := int(stats.gpu_instances if gpu else stats.sprites)
		var drawn := 0
		for child in fx.get_children():
			if child is MultiMeshInstance3D and not child.is_queued_for_deletion():
				var mm: MultiMesh = child.multimesh
				drawn += mm.instance_count if mm.visible_instance_count == -1 else mm.visible_instance_count
				if live == 5 and previous == 4:
					rising = mm.instance_count == 6
				if live == 5 and previous == 6:
					# This lifetime peaks at six sprites or eight GPU particles.
					falling = mm.instance_count == (9 if gpu else 6)
		_check(drawn == live, "%s step %d drew %d of %d" % [name, step, drawn, live])
		previous = live
	_check(rising and falling, name + " retained capacity on both sides of the burst")
	_check(previous == 0, name + " ended")
	_check_turnover(fx, name, text, gpu)

## A second burst slides into slot zero as the first expires. The draw
## stays separate during overlap, then reuses the first node with new data.
func _check_turnover(fx: Node3D, name: String, text: String, gpu: bool) -> void:
	var other := name + "Next"
	var ini := text.replace(name, other).replace("Probe.tga", "ProbeNext.tga")
	if gpu:
		ini = ini.replace("Draw = GpuDraw", "Draw = GpuDraw\n    FramesPerRow = 4\n    TotalFrames = 16")
	_check(fx.define_ini(other + ".ini", ini).is_empty(), other + " defined")
	_check(fx.play_particle_system(name, Vector3.ZERO) != 0, name + " restarted")
	var first_id := 0
	var next_texture: Texture2D
	var reused := false
	for step in 26:
		if step == 5:
			_check(fx.play_particle_system(other, Vector3.RIGHT) != 0, other + " started")
		fx.step_once()
		fx.rebuild()
		var nodes: Array[MultiMeshInstance3D] = []
		for child in fx.get_children():
			if child is MultiMeshInstance3D and not child.is_queued_for_deletion():
				nodes.append(child)
		if nodes.size() == 2 and next_texture == null:
			first_id = nodes[0].get_instance_id()
			next_texture = nodes[1].material_override.get_shader_parameter("tex")
			_check(next_texture != nodes[0].material_override.get_shader_parameter("tex"), name + " separate textures")
		if nodes.size() == 1 and next_texture != null and not reused:
			reused = true
			_check(nodes[0].get_instance_id() == first_id, name + " reused slot zero")
			var material := nodes[0].material_override as ShaderMaterial
			_check(material.get_shader_parameter("tex") == next_texture, name + " switched texture")
			if gpu:
				_check(material.get_shader_parameter("tex_layout") == Vector2(4, 16), name + " switched layout")
		if step == 25:
			_check(nodes.is_empty(), name + " released all slots")
	_check(reused, name + " observed turnover")
