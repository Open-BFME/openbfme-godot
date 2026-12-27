## A map's hardware fog on the W3D models ends with its game: the War of the Ring map drew in the fog colour of the last battle.
## Requires private RotWK/BFME2 assets and the extension; headless is sufficient.
extends SceneTree

func _initialize() -> void:
	call_deferred("_run")

func _run() -> void:
	if OS.get_environment("ROTWK_INSTALL").is_empty() or OS.get_environment("BFME2_INSTALL").is_empty():
		print("MAP FOG SKIP: requires ROTWK_INSTALL and BFME2_INSTALL")
		quit(77)
		return
	var fs = ClassDB.instantiate("RetailFileSystem")
	var mounted: Dictionary = fs.mount_retail_paths(OS.get_environment("ROTWK_INSTALL"), OS.get_environment("BFME2_INSTALL"))
	var world = ClassDB.instantiate("GameWorld")
	root.add_child(world)
	var ok: bool = mounted.ok and world.setup(fs).ok
	if ok:
		ok = _check(not world.is_model_fog_enabled(), "no fog before a map")
		# its map.ini: HardwareFogEnable = Yes, 500 .. 1700
		var loaded: Dictionary = world.load_map("map mp fall back 4p", {"slots": [{"player": "Player_1", "faction": "FactionMen", "human": true, "team": 0, "start_index": 0}], "seed": 4711, "logic_thread": false, "terrain": true})
		ok = _check(loaded.ok, "the map loads: " + str(loaded.get("errors", []))) and ok
		ok = _check(world.is_model_fog_enabled(), "the map's fog is on") and ok
		ok = _check(world.clear_game_data(false).ok, "the game is cleared") and ok
		ok = _check(not world.is_model_fog_enabled(), "no fog after the game") and ok
		# the map viewer's order: the terrain first, then the game over it (no "terrain" option)
		var terrain: Node3D = ClassDB.instantiate("MapTerrainBuilder").build_map(fs, "map mp fall back 4p", {"markers": false})
		ok = _check(terrain != null and world.is_model_fog_enabled(), "the terrain builder turns the fog on") and ok
		loaded = world.load_map("map mp fall back 4p", {"slots": [{"player": "Player_1", "faction": "FactionMen", "human": true, "team": 0, "start_index": 0}], "seed": 4711, "logic_thread": false})
		ok = _check(loaded.ok and world.is_model_fog_enabled(), "a load keeps the fog of the terrain built before it") and ok
		if terrain != null:
			terrain.free()
	world.free()
	print("MAP FOG ", "PASS" if ok else "FAILED")
	quit(0 if ok else 1)

func _check(ok: bool, message: String) -> bool:
	print("MAP FOG ", "ok " if ok else "FAIL ", message)
	return ok
