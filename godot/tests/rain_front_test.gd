## Offline GPU check. Run with --path godot --script res://tests/rain_front_test.gd.
## A drop already halfway down the screen must stay hidden until it recycles.
extends SceneTree

const WeatherFX := preload("res://scripts/weather_fx.gd")


func _initialize() -> void:
	_run.call_deferred()


func _run() -> void:
	if RenderingServer.get_rendering_device() == null:
		print("SKIP rain front readback requires a rendering device")
		quit()
		return
	var viewport := SubViewport.new()
	viewport.size = Vector2i(256, 256)
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	viewport.own_world_3d = true
	root.add_child(viewport)
	var cam := Camera3D.new()
	cam.projection = Camera3D.PROJECTION_ORTHOGONAL
	cam.size = 1024.0
	cam.position = Vector3(0, 500, 1000)
	cam.environment = Environment.new()
	cam.environment.background_mode = Environment.BG_COLOR
	cam.environment.background_color = Color.BLACK
	viewport.add_child(cam)
	var fx := WeatherFX.new()
	var rain := fx._particles(1, false)
	fx.remove_child(rain)
	viewport.add_child(rain)
	rain.visible = true
	rain.multimesh.set_instance_custom_data(0, Color(0, 900, 0, 0))
	var mat := rain.material_override as ShaderMaterial
	mat.set_shader_parameter("box_min", Vector3(-500, 0, -500))
	mat.set_shader_parameter("box_size", Vector3(1000, 1000, 1000))
	mat.set_shader_parameter("ceiling", 1000.0)
	mat.set_shader_parameter("fall_speed", 100.0)
	mat.set_shader_parameter("drop_width", 32.0)
	mat.set_shader_parameter("drop_length", 64.0)
	await process_frame
	await process_frame
	# Rank 1/2 starts at 3.97s. At 10s the first descent is in progress
	# for every speed in [80, 120]. At 18s a new descent has started.
	var failures := 0
	for sample in [[10.0, 0.0, true], [10.0, 3.0, false], [10.0, 12.0, false], [18.0, 3.0, true]]:
		RenderingServer.global_shader_parameter_set("storm_axis", Vector3(0, 0, sample[1]))
		RenderingServer.global_shader_parameter_set("storm_clock", Vector3(sample[0], -1, 1))
		mat.set_shader_parameter("storm_age", sample[0])
		RenderingServer.force_draw(true)
		var image := viewport.get_texture().get_image()
		var visible := false
		for y in image.get_height():
			if image.get_pixel(128, y).r != 0.0:
				visible = true
				break
		if visible != sample[2]:
			print("Unexpected rain visibility at ", sample)
			failures += 1
	# With the incoming Blizzard six seconds away, the old drop is
	# still visible. It survives arrival and is gone five seconds later.
	RenderingServer.global_shader_parameter_set("storm_axis", Vector3(0, 0, 6))
	RenderingServer.global_shader_parameter_set("storm_previous", Vector4(0, 0, 1, 24))
	mat.set_shader_parameter("storm_age", 10.0)
	for sample in [[5.9, true], [6.0, true], [11.0, false]]:
		RenderingServer.global_shader_parameter_set("storm_clock", Vector3(sample[0], -1, 2))
		RenderingServer.force_draw(true)
		var image := viewport.get_texture().get_image()
		var visible := false
		for y in image.get_height():
			if image.get_pixel(128, y).r != 0.0:
				visible = true
				break
		if visible != sample[1]:
			print("Unexpected outgoing drop at ", sample)
			failures += 1
	# Reverse the incoming kind and inspect the whole area for the
	# drifting flake. Its height stays fixed during this boundary check.
	cam.size = 160
	mat.set_shader_parameter("snow", true)
	mat.set_shader_parameter("fall_speed", 0.0)
	rain.multimesh.set_instance_custom_data(0, Color(0, 500, 0, 0))
	for sample in [[5.9, true], [6.0, true], [11.0, false]]:
		RenderingServer.global_shader_parameter_set("storm_clock", Vector3(sample[0], -1, 1))
		RenderingServer.force_draw(true)
		var image := viewport.get_texture().get_image()
		var visible := false
		for y in image.get_height():
			for x in image.get_width():
				if image.get_pixel(x, y).r != 0.0:
					visible = true
					break
			if visible:
				break
		if visible != sample[1]:
			print("Unexpected outgoing snow at ", sample)
			failures += 1
	# Read the actual shader's population thresholds at one-second intervals.
	var strip := ColorRect.new()
	strip.size = Vector2(6, 100)
	var thresholds := ShaderMaterial.new()
	var shader := Shader.new()
	shader.code = """
shader_type canvas_item;
#include "res://shaders/storm_front.gdshaderinc"
void fragment() {
	float age = floor(UV.x * 6.0);
	COLOR = vec4(UV.y < storm_remaining(age) ? 1.0 : 0.0, UV.y < storm_ramp(age) ? 1.0 : 0.0, 0.0, 1.0);
}
"""
	thresholds.shader = shader
	strip.material = thresholds
	viewport.add_child(strip)
	await process_frame
	RenderingServer.force_draw(true)
	var counts := viewport.get_texture().get_image()
	for second in 6:
		var outgoing := 0
		for y in 100:
			if counts.get_pixel(second, y).r == 1.0:
				outgoing += 1
		if outgoing != [100, 90, 65, 35, 10, 0][second]:
			print("Outgoing population at ", second, " seconds: ", outgoing)
			failures += 1
	viewport.queue_free()
	fx.free()
	print("Rain front GPU checks: 16, failures: ", failures)
	quit(int(failures != 0))
