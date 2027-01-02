## Render the Darkness shader on three patches six seconds apart. No game data.
## godot --path godot --render-thread safe --script res://tests/darkness_front_test.gd
extends SceneTree

var failures := 0
var patch := SubViewport.new()


func _initialize() -> void:
	call_deferred("_run")


func _check(ok: bool, label: String) -> void:
	if not ok:
		failures += 1
		print("DARKNESS FRONT FAIL: ", label)


func _sample(age: float, released: float, kind := 3.0) -> Array[Color]:
	RenderingServer.global_shader_parameter_set("light_clock", Vector3(age, released, kind))
	RenderingServer.global_shader_parameter_set("sunbeam_axis", Vector3(0.01, 0.0, 0.0))
	RenderingServer.global_shader_parameter_set("sunbeam_clock", Vector3(age, released, 1.0 if kind == 4.0 else 0.0))
	# The separate rendering thread can have a frame in flight.
	await RenderingServer.frame_post_draw
	await RenderingServer.frame_post_draw
	var strip := patch.get_texture().get_image()
	return [strip.get_pixel(1, 1), strip.get_pixel(5, 1), strip.get_pixel(9, 1)]


func _run() -> void:
	if DisplayServer.get_name() == "headless":
		print("SKIP: Darkness front requires a rendering device")
		quit(77)
		return
	patch.size = Vector2i(12, 4)
	patch.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(patch)
	var ground := ColorRect.new()
	ground.size = patch.size
	patch.add_child(ground)
	var mat := ShaderMaterial.new()
	var shader := Shader.new()
	shader.code = """
shader_type canvas_item;
#include "res://shaders/weather_fx.gdshaderinc"
void fragment() {
	vec3 p = vec3(floor(UV.x * 3.0) * 600.0, 0.0, 0.0);
	vec3 up = vec3(0.0, 0.0, 1.0);
	COLOR = vec4(wfx_terrain(vec3(0.6, 0.4, 0.2), p, up, up, up, vec3(0.0), vec3(1.0), vec3(0.0), up), 1.0);
}
"""
	mat.shader = shader
	ground.material = mat
	# Constant cloud density isolates travel time from the moving noise field.
	var image := Image.create(1, 1, false, Image.FORMAT_RGBA8)
	image.fill(Color(0.55, 0.55, 0.55))
	var noise := ImageTexture.create_from_image(image)
	RenderingServer.global_shader_parameter_set("wfx_noise_tex", noise)
	RenderingServer.global_shader_parameter_set("wfx_enabled", 1.0)
	RenderingServer.global_shader_parameter_set("wfx_gloom", 0.5)
	RenderingServer.global_shader_parameter_set("light_axis", Vector3(0.01, 0.0, 0.0))
	var clear := await _sample(0.0, -1.0)
	var advancing := await _sample(6.84, -1.0)
	var dark := await _sample(16.0, -1.0)
	var lifting := await _sample(20.0, 4.0)
	var restored := await _sample(31.0, 15.0)
	_check(clear[0] == clear[1] and clear[1] == clear[2], "uniform at cast")
	_check(advancing[0] == dark[0] and advancing[2] == clear[2], "shadow starts at the caster")
	# tolerance: readback precision and output transfer vary by renderer.
	_check(advancing[1].r > clear[1].r and advancing[1].g < clear[1].g, "warm leading edge")
	# tolerance: test luminance and chroma direction independently of output encoding.
	_check(dark[0].get_luminance() < clear[0].get_luminance() and dark[0].r - dark[0].b < clear[0].r - clear[0].b, "dark and desaturated")
	_check(dark[0] == dark[1] and dark[1] == dark[2], "full coverage")
	_check(lifting[0] == clear[0] and lifting[2] == dark[2], "retreat follows the same axis")
	_check(restored == clear, "all original colours restored")
	RenderingServer.global_shader_parameter_set("wfx_gloom", 0.0)
	var sunny := await _sample(6.0, -1.0, 4.0)
	# tolerance: compare direction across different viewport colour spaces.
	_check(sunny[0].r > clear[0].r and sunny[2] == clear[2], "sunlight starts at near edge")
	_check(await _sample(45.0, 15.0, 4.0) == clear, "sunlight fades away")
	RenderingServer.global_shader_parameter_set("sunbeam_origin_dark", Vector3(0.4, 0.4, 0.12))
	var night := await _sample(0.0, -1.0, 4.0)
	var crossing := await _sample(7.5, -1.0, 4.0)
	_check(crossing[2] == night[2], "far terrain holds its prior darkness")
	# tolerance: contrast ordering holds across framebuffer transfer functions.
	_check(crossing[0].r > crossing[1].r and crossing[1].r > crossing[2].r, "lit, half lit and dark in one view")
	RenderingServer.global_shader_parameter_set("sunbeam_origin_dark", Vector3.ZERO)
	var shafts := load("res://shaders/cloud_shafts.gdshader") as Shader
	var air := SubViewport.new()
	air.size = Vector2i(48, 48)
	air.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	air.own_world_3d = true
	root.add_child(air)
	var cam := Camera3D.new()
	cam.position = Vector3(0, 650, 400)
	air.add_child(cam)
	cam.look_at(Vector3.ZERO)
	var terrain := MeshInstance3D.new()
	var plane := PlaneMesh.new()
	plane.size = Vector2(30000, 30000)
	terrain.mesh = plane
	var base := StandardMaterial3D.new()
	base.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	base.albedo_color = Color.BLACK
	terrain.material_override = base
	air.add_child(terrain)
	var beam := MultiMeshInstance3D.new()
	var group := MultiMesh.new()
	group.transform_format = MultiMesh.TRANSFORM_3D
	group.mesh = QuadMesh.new()
	group.instance_count = 225
	for i in group.instance_count:
		group.set_instance_transform(i, Transform3D.IDENTITY)
	beam.multimesh = group
	beam.extra_cull_margin = 6000.0
	beam.material_override = ShaderMaterial.new()
	beam.material_override.shader = shafts
	air.add_child(beam)
	var clouds := FastNoiseLite.new()
	clouds.noise_type = FastNoiseLite.TYPE_VALUE_CUBIC
	clouds.seed = 1871
	clouds.frequency = 1.0 / 32.0
	clouds.fractal_octaves = 4
	var field := clouds.get_seamless_image(256, 256, false, false, 0.1, true)
	field.generate_mipmaps()
	var real_noise := ImageTexture.create_from_image(field)
	RenderingServer.global_shader_parameter_set("wfx_noise_tex", real_noise)
	await _sample(0.0, -1.0, 4.0)
	var before := air.get_texture().get_image().get_pixel(24, 24)
	await _sample(6.0, -1.0, 4.0)
	var frame := air.get_texture().get_image()
	var lit := frame.get_pixel(0, 0)
	for y in 48:
		for x in 48:
			var sample := frame.get_pixel(x, y)
			if sample.r > lit.r:
				lit = sample
	print("shaft peak ", lit, " background ", before)
	# tolerance: viewport tonemapping varies by rendering backend.
	_check(lit.r > before.r and lit.r > lit.b, "warm shaft reaches the ground")
	for h in [350.0, 1750.0]:
		cam.position = Vector3(0, h, h * 1.3)
		cam.look_at(Vector3.ZERO)
		await _sample(11.0, -1.0, 4.0)
		var view := air.get_texture().get_image()
		var peak := 0.0
		var low := 1.0
		for y in range(8, 40):
			for x in range(8, 40):
				var pixel := view.get_pixel(x, y)
				peak = maxf(peak, pixel.r)
				low = minf(low, pixel.r)
		print("height ", h, " shaft range ", low, " to ", peak)
		# tolerance: judge contrast rather than exact colour on each GPU.
		_check(peak - low > 0.12, "distinct shafts over terrain")
	await _sample(45.0, 15.0, 4.0)
	_check(air.get_texture().get_image().get_pixel(24, 24) == before, "air clears")
	print("DARKNESS FRONT TEST: ", failures, " failed")
	quit(0 if failures == 0 else 1)
