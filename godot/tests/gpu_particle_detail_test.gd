## Options' Shader Detail picks the technique of the GPU particles (stop S-3402): gpuparticle.fxo's Default_L at Low and Medium, Default from High up.
## Two runs: headless, a loaded game's effect player takes the level, also when the next game of the same world has another; on a real display a falling
## particle is measured, as the two techniques move it differently.
##   godot --headless --path godot --script res://tests/gpu_particle_detail_test.gd
##   godot --path godot --script res://tests/gpu_particle_detail_test.gd
## Needs ROTWK_INSTALL and BFME2_INSTALL; BFME2 alone loads no game yet, stop S-1321 in docs/EDITIONS.md.
extends SceneTree

const MAP := "map good celduin"
const ORTHO_SIZE := 400.0
const GRAVITY := 0.15
const LIFETIME := 100.0
const STEPS := 31
const FALLING := """FXParticleSystem GpuDetailTest
  System
    Priority = ALWAYS_RENDER
    Type = GPU_PARTICLE
    Shader = ALPHA
    ParticleName = GpuDetailTest.tga
    Lifetime = 100 100
    Size = 30 30
    BurstCount = 1 1
    BurstDelay = 1000 1000
  End
  EmissionVolume = PointEmissionVolume
  End
  EmissionVelocity = OrthoEmissionVelocity
  End
  Physics = DefaultPhysics
    Gravity = 0.15
    VelocityDamping = 1 1
  End
  Color = DefaultColor
    Color1 = R:255 G:255 B:255 0
    Color2 = R:255 G:255 B:255 100
  End
  Alpha = DefaultAlpha
    Alpha1 = 1 1 0
    Alpha2 = 1 1 100
  End
  Update = DefaultUpdate
  End
  Draw = GpuDraw
    FramesPerRow = 1
    TotalFrames = 1
  End
End
"""

var _failures := 0


func _initialize() -> void:
	call_deferred("_run")


func _check(ok: bool, what: String) -> void:
	print(("  ok   " if ok else "  FAIL ") + what)
	if not ok:
		_failures += 1


## The techniques of the player's GPU batches: [Default_L, Default], by the second frame only Default blends in
func _techniques(fx: Node3D) -> Array:
	var counts := [0, 0]
	for node in fx.find_children("*", "MultiMeshInstance3D", true, false):
		var code: String = node.material_override.shader.code if node.material_override is ShaderMaterial and not node.is_queued_for_deletion() else ""
		if code.contains("uniform vec4 color_keys[4];"):
			counts[1 if code.contains("texture(tex, uv1)") else 0] += 1
	return counts


func _run() -> void:
	if OS.get_environment("ROTWK_INSTALL").is_empty() or OS.get_environment("BFME2_INSTALL").is_empty():
		print("SKIP: gpu particle detail needs ROTWK_INSTALL and BFME2_INSTALL")
		quit(77)
		return
	var fs: RefCounted = ClassDB.instantiate("RetailFileSystem")
	if not fs.mount_retail().ok:
		_check(false, "retail mount succeeds")
		quit(1)
		return
	var measured := DisplayServer.get_name() != "headless"
	await _case_player(fs, measured)
	if not measured:
		await _case_games(fs)
	print("GPU PARTICLE DETAIL (%s) %s" % ["the measured half" if measured else "the headless half", "PASS" if _failures == 0 else "FAIL"])
	quit(0 if _failures == 0 else 1)


## A game of its own takes the level it was loaded with, and so does the next one of the same world
func _case_games(fs: RefCounted) -> void:
	var world: Node3D = ClassDB.instantiate("GameWorld")
	var setup: Dictionary = world.setup(fs)
	_check(setup.ok, "the world is set up")
	for level in [1, 2, 0]:
		ClassDB.class_call_static("GameWorld", "set_detail_tiers", true, 2, level, level >= 2, true, 3, 4, 3)
		var loaded: Dictionary = world.load_map(MAP, {"seed": 5}) if setup.ok else setup
		_check(loaded.ok, "the map loads at Shader Detail %d %s" % [level, loaded if not loaded.ok else ""])
		var fx: Node3D = world.get_fx_player()
		_check(fx.get_shader_lod() == level, "the game's effect player draws at level %d" % level)
		fx.clear()
		_check(fx.play_particle_system("MordorFire", Vector3.ZERO) != 0, "MordorFire plays")
		fx.step_once()
		fx.rebuild()
		var expected := [1, 0] if level < 2 else [0, 1]
		var counts := _techniques(fx)
		_check(counts == expected, "level %d draws the fire with %s %s" % [level, "Default_L" if level < 2 else "Default", counts])
		await process_frame # frees what the last game drew
	world.free()


## One player whose level changes while it draws; Default_L moves the particle by age * age * gravity, Default by half of it times age / lifetime
func _case_player(fs: RefCounted, measured: bool) -> void:
	var env := Environment.new()
	env.background_mode = Environment.BG_COLOR
	env.background_color = Color(0, 0, 0)
	env.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	var world_environment := WorldEnvironment.new()
	world_environment.environment = env
	root.add_child(world_environment)
	var camera := Camera3D.new()
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = ORTHO_SIZE
	camera.position = Vector3(0, 0, 600)
	camera.far = 5000.0
	root.add_child(camera)
	camera.current = true
	var fx: Node3D = ClassDB.instantiate("FXPlayer")
	root.add_child(fx)
	_check(fx.setup(fs).ok, "FXPlayer.setup")
	_check(fx.get_shader_lod() == 2, "a player of its own draws at High")
	_check(fx.define_ini("GpuDetailTest.ini", FALLING).is_empty(), "the falling particle's INI is read")
	fx.set_paused(true)
	_check(fx.play_particle_system("GpuDetailTest", Vector3.ZERO) != 0, "it plays")
	for i in STEPS:
		fx.step_once()
	var age := (STEPS - 1) * 0.99 # the birth frame is the first step's; 33 ms steps in 30 Hz frames
	var low_at := age * age * GRAVITY
	var high_at := age * age * GRAVITY * 0.5 * (age / LIFETIME)
	for level in [2, 0, 3, 1]:
		fx.set_shader_lod(level)
		fx.rebuild()
		for i in 3:
			await process_frame
		var low: bool = level < 2
		var counts := _techniques(fx)
		_check(counts == ([1, 0] if low else [0, 1]), "level %d draws the particle with %s %s" % [level, "Default_L" if low else "Default", counts])
		if not measured:
			continue
		await RenderingServer.frame_post_draw
		var at_low := _pixel(low_at)
		var at_high := _pixel(high_at)
		_check(at_low == (1.0 if low else 0.0) and at_high == (0.0 if low else 1.0), "level %d: it is %.0f units up (%.0f units: %.2f, %.0f units: %.2f)" % [
			level, low_at if low else high_at, low_at, at_low, high_at, at_high])
	fx.free()
	camera.free()
	world_environment.free()


func _pixel(height: float) -> float:
	var img: Image = root.get_texture().get_image()
	return img.get_pixel(img.get_width() / 2, int(img.get_height() * 0.5 - height * img.get_height() / ORTHO_SIZE)).r
