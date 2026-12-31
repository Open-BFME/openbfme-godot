## Asset-free headless checks: Options' Terrain Detail and Shader Detail reach the renderer (stop S-3402). scripts/game_options.gd hands the static
## detail level's tiers to GameWorld.set_detail_tiers for the next game, and a loaded game keeps the terrain technique its ground was built with.
##   godot --headless --path godot --script res://tests/detail_tiers_test.gd
extends SceneTree

const GameOptions := preload("res://scripts/game_options.gd")

var _failures := 0


class FakeShell:
	extends Node
	var detail := {}
	var options := {"StaticGameLOD": "Custom"}
	func get_detail_state() -> Dictionary:
		return detail
	func get_options() -> Dictionary:
		return options


class FakeDisplay:
	extends RefCounted
	var name := "high"
	func tier() -> String:
		return name


class FakeWorld:
	extends Node3D
	var heat := false
	func get_fx_player() -> Node3D:
		return self
	func set_particle_lod(_cap: int, _priority: int, _skip: int) -> void:
		pass
	func set_heat_effects(enabled: bool) -> void:
		heat = enabled


class FakeGame:
	extends Node
	var _display := FakeDisplay.new()


func _initialize() -> void:
	call_deferred("_run")


func _check(ok: bool, what: String) -> void:
	print(("  ok   " if ok else "  FAIL ") + what)
	if not ok:
		_failures += 1


func _tiers() -> Dictionary:
	return ClassDB.class_call_static("GameWorld", "get_detail_tiers")


func _level(normal_map: bool, terrain: int, shader: int, replacement: bool, props: bool) -> Dictionary:
	return {"ok": true, "texture_reduction": 0, "max_particle_count": 3000, "min_particle_priority": 1, "min_particle_skip_priority": 1, "shadow_lod": 4,
		"effects_lod": 4, "use_heat_effects": true, "use_terrain_normal_map": normal_map, "terrain_lod": terrain, "shader_lod": shader, "shader_material_replacement": replacement,
		"show_props": props}


## GameWorld's own nodes: "Terrain" (the map root) / "Terrain" (the chunks), one material on every chunk
func _world(shader_path: String) -> FakeWorld:
	var world := FakeWorld.new()
	var map := Node3D.new()
	map.name = "Terrain"
	world.add_child(map)
	var chunks := Node3D.new()
	chunks.name = "Terrain"
	map.add_child(chunks)
	var material := ShaderMaterial.new()
	material.shader = load(shader_path)
	var mesh := ArrayMesh.new()
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = PackedVector3Array([Vector3.ZERO, Vector3.RIGHT, Vector3.BACK])
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	mesh.surface_set_material(0, material)
	var chunk := MeshInstance3D.new()
	chunk.mesh = mesh
	chunks.add_child(chunk)
	return world


func _ground(world: Node3D) -> String:
	return (world.get_node("Terrain/Terrain").get_child(0) as MeshInstance3D).mesh.surface_get_material(0).shader.resource_path


func _run() -> void:
	# the terrain shaders' globals exist once a map or an instancer is built; a bare script registers the ones it names
	for g in [[&"w3d_shadow", RenderingServer.GLOBAL_VAR_TYPE_VEC4, Vector4(1, 1, 1, 0)], [&"w3d_fog_shift", RenderingServer.GLOBAL_VAR_TYPE_FLOAT, 0.0]]:
		RenderingServer.global_shader_parameter_add(g[0], g[1], g[2])

	_check(_tiers() == {"use_terrain_normal_map": true, "terrain_lod": 2, "shader_lod": 2, "shader_material_replacement": true, "show_props": true},
		"until a detail level is applied GameWorld draws the High tier")

	var shell := FakeShell.new()
	var game := FakeGame.new()
	var options := GameOptions.new()
	options.shell = shell
	options.game = game

	shell.detail = _level(false, 0, 0, false, false)
	options.apply_detail()
	_check(_tiers() == {"use_terrain_normal_map": false, "terrain_lod": 0, "shader_lod": 0, "shader_material_replacement": false, "show_props": false},
		"Terrain Detail Low and Shader Detail Low reach GameWorld")
	shell.detail = _level(false, 1, 1, false, true)
	options.apply_detail()
	_check(_tiers() == {"use_terrain_normal_map": false, "terrain_lod": 1, "shader_lod": 1, "shader_material_replacement": false, "show_props": true},
		"Terrain Detail Medium and Shader Detail Medium reach GameWorld")

	# a game loaded at Medium: applying the options again (every edit does) leaves the ground without its normal map, and so does a higher level: the
	# ground has no clouds or scaled lights to go with the full shader until the next game is loaded
	var low := _world(GameOptions.TERRAIN_LOW_SHADER)
	options._take_world(low)
	options.apply_detail()
	_check(_ground(low) == GameOptions.TERRAIN_LOW_SHADER, "a game loaded without the terrain normal map keeps the low terrain shader")
	shell.detail = _level(true, 2, 3, true, true)
	options.apply_detail()
	_check(_tiers() == {"use_terrain_normal_map": true, "terrain_lod": 2, "shader_lod": 3, "shader_material_replacement": true, "show_props": true},
		"Terrain Detail High and Shader Detail Ultra High reach GameWorld")
	_check(_ground(low) == GameOptions.TERRAIN_LOW_SHADER, "a higher level chosen in that game leaves its ground until the next one")

	# a game loaded at High: a lower level waits for the next game too; the Low graphics preset takes the normal map off at once and gives it back
	var full := _world(GameOptions.TERRAIN_SHADER)
	options._take_world(full)
	shell.detail = _level(false, 0, 0, false, false)
	options.apply_detail()
	_check(_ground(full) == GameOptions.TERRAIN_SHADER, "a lower level chosen in a game loaded at High leaves its ground until the next one")
	game._display.name = "low"
	options.apply_detail()
	_check(full.heat, "an explicit Custom level takes precedence over the Low display preset")
	shell.options = {}
	options.apply_detail()
	_check(not full.heat, "the Low preset disables heat without an explicit detail level")
	_check(_ground(full) == GameOptions.TERRAIN_LOW_SHADER, "the Low graphics preset takes the normal map off a full ground")
	game._display.name = "high"
	options.apply_detail()
	_check(_ground(full) == GameOptions.TERRAIN_SHADER, "leaving the Low graphics preset gives it back")
	_check(full.heat, "leaving the Low preset restores the detail level's heat setting")
	shell.detail.use_heat_effects = false
	options.apply_detail()
	_check(not full.heat, "the detail level can disable heat independently of the preset")
	options._take_world(low)
	game._display.name = "low"
	options.apply_detail()
	game._display.name = "high"
	options.apply_detail()
	_check(_ground(low) == GameOptions.TERRAIN_LOW_SHADER, "leaving the Low graphics preset brings no normal map to a ground built without one")

	options._world = null
	low.free()
	full.free()
	options.free()
	game.free()
	shell.free()
	print("DETAIL TIERS %s" % ("PASS" if _failures == 0 else "FAIL"))
	quit(0 if _failures == 0 else 1)
