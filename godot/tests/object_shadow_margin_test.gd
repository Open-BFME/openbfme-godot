## Asset-free headless checks for W3DInstancer shadow pose-culling margin and object_shadows.gd wiring.
##   godot --headless --path godot --script res://tests/object_shadow_margin_test.gd
extends SceneTree

const ObjectShadows := preload("res://scripts/object_shadows.gd")

var _failures := 0


func _initialize() -> void:
	call_deferred("_run")


func _check(ok: bool, what: String) -> void:
	print(("  ok   " if ok else "  FAIL ") + what)
	if not ok:
		_failures += 1


func _run() -> void:
	# Standalone script without map/model setup: register w3d_shadow once (global_shader_parameter_get_list is editor-only).
	RenderingServer.global_shader_parameter_add(&"w3d_shadow", RenderingServer.GLOBAL_VAR_TYPE_VEC4, Vector4(1.0, 1.0, 1.0, 0.0))

	_check(float(ClassDB.class_call_static("W3DInstancer", "get_shadow_pose_margin")) == -1.0, "default shadow_pose_margin is unlimited (-1.0)")

	ClassDB.class_call_static("W3DInstancer", "set_shadow_pose_margin", 800.0)
	_check(float(ClassDB.class_call_static("W3DInstancer", "get_shadow_pose_margin")) == 800.0, "set_shadow_pose_margin accepts positive finite values")

	ClassDB.class_call_static("W3DInstancer", "set_shadow_pose_margin", 0.0)
	_check(float(ClassDB.class_call_static("W3DInstancer", "get_shadow_pose_margin")) == 0.0, "set_shadow_pose_margin accepts zero")

	ClassDB.class_call_static("W3DInstancer", "set_shadow_pose_margin", -0.0)
	_check(float(ClassDB.class_call_static("W3DInstancer", "get_shadow_pose_margin")) == 0.0, "set_shadow_pose_margin normalizes -0.0 to 0.0")

	ClassDB.class_call_static("W3DInstancer", "set_shadow_pose_margin", -50.0)
	_check(float(ClassDB.class_call_static("W3DInstancer", "get_shadow_pose_margin")) == -1.0, "negative margin normalizes to -1.0")

	ClassDB.class_call_static("W3DInstancer", "set_shadow_pose_margin", NAN)
	_check(float(ClassDB.class_call_static("W3DInstancer", "get_shadow_pose_margin")) == -1.0, "NaN margin normalizes to -1.0")

	ClassDB.class_call_static("W3DInstancer", "set_shadow_pose_margin", INF)
	_check(float(ClassDB.class_call_static("W3DInstancer", "get_shadow_pose_margin")) == -1.0, "INF margin normalizes to -1.0")

	ClassDB.class_call_static("W3DInstancer", "set_shadow_pose_margin", -INF)
	_check(float(ClassDB.class_call_static("W3DInstancer", "get_shadow_pose_margin")) == -1.0, "-INF margin normalizes to -1.0")

	ClassDB.class_call_static("W3DInstancer", "set_shadow_pose_margin", 1.0e40)
	_check(float(ClassDB.class_call_static("W3DInstancer", "get_shadow_pose_margin")) == -1.0, "float32-overflow margin normalizes to -1.0")

	var inst = ClassDB.instantiate("W3DInstancer")
	var stats: Dictionary = inst.get_stats()
	_check(stats.has("shadow_buffer_writes") and int(stats.shadow_buffer_writes) == 0, "fresh W3DInstancer reports 0 shadow_buffer_writes")
	inst.free()

	var sun := DirectionalLight3D.new()
	root.add_child(sun)
	var lighting := {"shadow_color": 0x405060, "direction": Vector3(0.0, -1.0, 0.0)}

	ObjectShadows.configure(sun, lighting, 0)
	_check(not sun.shadow_enabled, "LOD 0 disables directional shadows")
	_check(float(ClassDB.class_call_static("W3DInstancer", "get_shadow_pose_margin")) == -1.0, "LOD 0 resets shadow_pose_margin to -1.0")
	_check(not bool(ClassDB.class_call_static("W3DInstancer", "get_retail_shadow_mapping")), "LOD 0 disables retail shadow mapping")

	ObjectShadows.configure(sun, lighting, 1)
	_check(not sun.shadow_enabled, "LOD 1 disables directional shadows")
	_check(float(ClassDB.class_call_static("W3DInstancer", "get_shadow_pose_margin")) == -1.0, "LOD 1 keeps shadow_pose_margin at -1.0")

	ObjectShadows.configure(sun, lighting, 2)
	_check(sun.shadow_enabled, "LOD 2 enables directional shadows")
	_check(float(ClassDB.class_call_static("W3DInstancer", "get_shadow_pose_margin")) == 800.0, "LOD 2 sets shadow_pose_margin to 800.0")
	_check(not bool(ClassDB.class_call_static("W3DInstancer", "get_retail_shadow_mapping")), "LOD 2 leaves retail shadow mapping off")

	ObjectShadows.configure(sun, lighting, 3)
	_check(sun.shadow_enabled, "LOD 3 enables directional shadows")
	_check(float(ClassDB.class_call_static("W3DInstancer", "get_shadow_pose_margin")) == 800.0, "LOD 3 sets shadow_pose_margin to 800.0")
	_check(bool(ClassDB.class_call_static("W3DInstancer", "get_retail_shadow_mapping")), "LOD 3 enables retail shadow mapping")

	ObjectShadows.configure(sun, lighting, 4)
	_check(sun.shadow_enabled, "LOD 4 enables directional shadows")
	_check(sun.directional_shadow_max_distance == 1750.0, "LOD 4 pins directional_shadow_max_distance below retail farPlane (1800) to prevent cascade wobble")
	_check(sun.directional_shadow_fade_start == 0.875, "LOD 4 sets directional_shadow_fade_start to 0.875")
	_check(float(ClassDB.class_call_static("W3DInstancer", "get_shadow_pose_margin")) == 800.0, "LOD 4 sets shadow_pose_margin to 800.0")

	ObjectShadows.configure(sun, {"shadow_color": 0x405060, "direction": Vector3.ZERO}, 3)
	_check(not sun.shadow_enabled, "zero light direction disables directional shadows")
	_check(float(ClassDB.class_call_static("W3DInstancer", "get_shadow_pose_margin")) == -1.0, "zero light direction resets shadow_pose_margin to -1.0")

	ObjectShadows.configure(sun, lighting, 3)
	ObjectShadows.disable()
	_check(float(ClassDB.class_call_static("W3DInstancer", "get_shadow_pose_margin")) == -1.0, "disable() restores shadow_pose_margin to -1.0")
	_check(not bool(ClassDB.class_call_static("W3DInstancer", "get_retail_shadow_mapping")), "disable() turns retail shadow mapping off")

	sun.free()
	print("OBJECT SHADOW MARGIN ", "PASS" if _failures == 0 else "FAIL")
	quit(0 if _failures == 0 else 1)
