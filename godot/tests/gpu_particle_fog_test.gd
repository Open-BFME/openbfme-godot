## The map's hardware fog on the GPU particles (stop S-198): an additive particle fades to black, an alpha one to the fog colour, by the eye range.
## One particle of each kind is drawn 600 units from the camera over black, with the fog set around that distance, and its pixel is measured.
## Needs a real display and the retail installs (ROTWK_INSTALL and BFME2_INSTALL); a headless run prints SKIP (exit 77).
##   godot --path godot --script res://tests/gpu_particle_fog_test.gd
extends SceneTree

const RANGE := 600.0
const FOG_COLOR := Vector3(0.0, 1.0, 0.0)
const PARTICLE := """FXParticleSystem GpuFogTest%s
  System
    Priority = ALWAYS_RENDER
    Type = GPU_PARTICLE
    Shader = %s
    ParticleName = GpuFogTest.tga
    Lifetime = 100 100
    Size = 60 60
    BurstCount = 1 1
    BurstDelay = 1000 1000
  End
  EmissionVolume = PointEmissionVolume
  End
  EmissionVelocity = OrthoEmissionVelocity
  End
  Physics = DefaultPhysics
  End
  Color = DefaultColor
    Color1 = R:255 G:0 B:255 0
    Color2 = R:255 G:0 B:255 100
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


func _run() -> void:
	if DisplayServer.get_name() == "headless":
		print("SKIP: gpu particle fog needs a display")
		quit(77)
		return
	if OS.get_environment("ROTWK_INSTALL").is_empty() or OS.get_environment("BFME2_INSTALL").is_empty():
		print("SKIP: gpu particle fog needs ROTWK_INSTALL and BFME2_INSTALL")
		quit(77)
		return
	var fs: RefCounted = ClassDB.instantiate("RetailFileSystem")
	if not fs.mount_retail().ok:
		_check(false, "retail mount succeeds")
		quit(1)
		return
	var env := Environment.new()
	env.background_mode = Environment.BG_COLOR
	env.background_color = Color(0, 0, 0)
	env.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	var world_environment := WorldEnvironment.new()
	world_environment.environment = env
	root.add_child(world_environment)
	var camera := Camera3D.new()
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 400.0
	camera.position = Vector3(0, 0, RANGE)
	camera.far = 5000.0
	root.add_child(camera)
	camera.current = true
	for kind in ["ADDITIVE", "ALPHA"]:
		await _case_kind(fs, kind)
	RenderingServer.global_shader_parameter_set("w3d_fog", Vector3(0, 0, 1))
	camera.free()
	world_environment.free()
	print("GPU PARTICLE FOG %s" % ("PASS" if _failures == 0 else "FAIL"))
	quit(0 if _failures == 0 else 1)


## The magenta particle keeps `share` of its colour; an alpha one takes the rest from the green fog, an additive one adds nothing for it
func _case_kind(fs: RefCounted, kind: String) -> void:
	var fx: Node3D = ClassDB.instantiate("FXPlayer")
	root.add_child(fx)
	_check(fx.setup(fs).ok, "%s: FXPlayer.setup" % kind)
	_check(fx.define_ini("GpuFogTest%s.ini" % kind, PARTICLE % [kind, kind]).is_empty(), "%s: the particle's INI is read" % kind)
	fx.set_paused(true)
	_check(fx.play_particle_system("GpuFogTest" + kind, Vector3.ZERO) != 0, "%s: it plays" % kind)
	for i in 3:
		fx.step_once()
	fx.rebuild()
	RenderingServer.global_shader_parameter_set("w3d_fog_color", FOG_COLOR)
	for c in [["the fog is off", 0.0, 100.0, 500.0, 1.0], ["it starts behind the particle", 1.0, 700.0, 900.0, 1.0],
			["the particle is a quarter into it", 1.0, 500.0, 900.0, 0.75], ["three quarters into it", 1.0, 300.0, 700.0, 0.25],
			["it ends before the particle", 1.0, 100.0, 500.0, 0.0]]:
		RenderingServer.global_shader_parameter_set("w3d_fog", Vector3(c[1], c[2], c[3]))
		for i in 3:
			await process_frame
		await RenderingServer.frame_post_draw
		var img: Image = root.get_texture().get_image()
		var pixel := img.get_pixel(img.get_width() / 2, img.get_height() / 2)
		var share: float = c[4]
		# the player's gamma pass (S-831) shows the shader's values as they are, as Direct3D 9 did
		var expected := Color(share, (1.0 - share) if kind == "ALPHA" else 0.0, share)
		# tolerance: 8-bit pixels, and the range is interpolated from the corners of the particle, which are 1.5 units further away than its centre
		var off := maxf(absf(pixel.r - expected.r), maxf(absf(pixel.g - expected.g), absf(pixel.b - expected.b)))
		_check(off <= 0.01, "%s, %s: %s, expected %s" % [kind, c[0], pixel, expected])
	fx.free()
