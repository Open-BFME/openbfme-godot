## Every picture effect made and freed while frames that have it are still being drawn on the render thread (docs/performance/2026-12-24-render-thread.md).
## Without the wait in the effects' destructors Godot crashes within a few rounds. Needs a real display with a RenderingDevice:
##
##   godot --path godot --render-thread separate --script res://tests/render_thread_effects_test.gd
##
## Prints RENDER THREAD EFFECTS PASS; a headless or Compatibility run prints SKIP (exit 77).
extends SceneTree

const ROUNDS := 1500


func _initialize() -> void:
	_run.call_deferred()


func _run() -> void:
	if RenderingServer.get_rendering_device() == null:
		print("RENDER THREAD EFFECTS SKIP: no RenderingDevice")
		quit(77)
		return
	DisplayServer.window_set_vsync_mode(DisplayServer.VSYNC_DISABLED)
	var cam := Camera3D.new()
	root.add_child(cam)
	cam.current = true
	var box := MeshInstance3D.new()
	box.mesh = BoxMesh.new()
	box.position.z = -5
	root.add_child(box)
	for i in ROUNDS:
		var compositor := Compositor.new()
		var effects := []
		for name in ["GammaCompositeEffect", "GammaCompositeEffect", "LookupTablePostEffect", "GlowPostEffect"]:
			var effect = ClassDB.instantiate(name)
			if effect == null:
				printerr("RENDER THREAD EFFECTS FAIL: no class ", name)
				quit(1)
				return
			effects.append(effect)
		if i % 2 == 1:
			var lens = load("res://scripts/pro_lens_effect.gd").new()
			lens.aperture = 1.4
			lens.ask_distance(Vector2i(50, 50))
			effects.append(lens)
		compositor.compositor_effects = effects
		cam.compositor = compositor
		effects = []
		for k in 1 + i % 3:
			await process_frame
		cam.compositor = null
	print("RENDER THREAD EFFECTS PASS: %d rounds" % ROUNDS)
	quit()
