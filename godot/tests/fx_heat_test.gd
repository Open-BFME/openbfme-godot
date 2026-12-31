## Render retail heat systems against a striped opaque surface. The same
## frozen particles must leave the surface untouched with heat disabled.
extends SceneTree


func _initialize() -> void:
	call_deferred("_run")


func _image() -> Image:
	await process_frame
	await RenderingServer.frame_post_draw
	return root.get_texture().get_image()


func _run() -> void:
	if DisplayServer.get_name() == "headless" or OS.get_environment("ROTWK_INSTALL").is_empty() or OS.get_environment("BFME2_INSTALL").is_empty():
		print("SKIP: heat rendering needs a display and both retail installs")
		quit(77)
		return
	var fs: RefCounted = ClassDB.instantiate("RetailFileSystem")
	var fx: Node3D = ClassDB.instantiate("FXPlayer")
	root.add_child(fx)
	if not fs.mount_retail().ok or not fx.setup(fs).ok:
		printerr("FAIL: retail FX setup")
		quit(1)
		return
	var camera := Camera3D.new()
	camera.position.z = 350
	root.add_child(camera)
	camera.current = true
	var surface := MeshInstance3D.new()
	var mesh := QuadMesh.new()
	mesh.size = Vector2(3000, 3000)
	surface.position.z = -100
	surface.mesh = mesh
	var material := ShaderMaterial.new()
	material.shader = Shader.new()
	material.shader.code = """shader_type spatial;
render_mode unshaded;
void fragment() {
	ALBEDO = vec3(step(0.5, fract(FRAGCOORD.x / 6.0)));
}"""
	surface.material_override = material
	root.add_child(surface)
	await _image()
	var baseline := await _image()
	var ok := true
	for name in ["BalrogSummonHeatWave", "BarrageExplosionDistortion", "GloinShatterwave"]:
		fx.clear()
		fx.seed(9295)
		if fx.play_particle_system(name, Vector3.ZERO) == 0:
			printerr("FAIL: could not start ", name)
			ok = false
			continue
		for step in 8:
			fx.step_once()
		fx.rebuild()
		ok = ok and fx.get_stats().sprites == 0 # off by default, then explicitly off after each comparison
		fx.set_heat_effects(true)
		fx.rebuild()
		var enabled := await _image()
		var on: Dictionary = fx.get_stats()
		fx.set_heat_effects(false)
		fx.rebuild()
		var disabled := await _image()
		var off: Dictionary = fx.get_stats()
		var changed := enabled.get_data() != baseline.get_data()
		var restored := disabled.get_data() == baseline.get_data()
		print(name, " distorted=", changed, " restored=", restored, " sprites=", on.sprites, " off=", off.sprites)
		ok = ok and changed and restored and off.sprites == 0 and on.missing_textures.is_empty()
	fx.clear()
	print("HEAT PASS" if ok else "HEAT FAIL")
	quit(0 if ok else 1)
