## Lighter model versions (GameWorld.set_model_levels, stop S-7777) are drawing only. Two GameWorlds load the same map with the same seed, build the same
## battle and advance with the same deltas, one with the lighter versions and one without. After every logic step both have the same simulation hash.
## Every CHECK_EVERY frames the draws are compared too: each instance the plain world draws is drawn once in the other world, by one of the versions of the
## same draw item, with the same transform, pose, opacity and flags, bit for bit; and the shadow maps get the same casters.
##
##   ROTWK_INSTALL=... BFME2_INSTALL=... godot --path godot --script res://tests/model_levels_battle_test.gd (needs a display, as model_levels_test.gd)
extends SceneTree

const EXIT_PASS := 0
const EXIT_FAIL := 1
const EXIT_SKIP := 77
const MAP := "map mp fall back 4p"
const SEED := 4711
const HORDES_PER_SIDE := 16
const FRAMES := 450
const CHECK_EVERY := 30
const DELTA := 1.0 / 30.0
const HEIGHT := 150.0 # the camera above the battle: near enough for all three versions

var _failures := 0


func _initialize() -> void:
	_run.call_deferred()


func _check(ok: bool, what: String) -> void:
	print(("  ok   " if ok else "  FAIL ") + what)
	if not ok:
		_failures += 1


func _world(fs: RefCounted, levels: bool) -> Node:
	var w: Node = ClassDB.instantiate("GameWorld")
	root.add_child(w)
	_check(w.setup(fs).ok, "setup")
	_check(w.get_model_levels(), "the lighter versions are on by default")
	w.set_model_levels(levels) # before the map: the next load takes it
	var slots := [
		{"player": "Player_1", "faction": "FactionMen", "human": true, "team": 0, "start_index": 0},
		{"player": "Player_2", "faction": "FactionMordor", "human": false, "team": 1, "start_index": 1},
	]
	_check(w.load_map(MAP, {"slots": slots, "seed": SEED}).ok, "load_map")
	w.set_logic_thread(false)
	w.set_auto_advance(false)
	return w


func _battle(w: Node, middle: Vector2) -> Array:
	var index := {}
	for p in w.get_economy().players:
		index[p.name] = int(p.index)
	var pairs := []
	for i in HORDES_PER_SIDE:
		var y := middle.y + 70.0 * (i - HORDES_PER_SIDE / 2.0)
		var a: int = w.create_object("GondorFighterHorde", index.Player_1, middle.x - 120.0, y, 0.0)
		var b: int = w.create_object("MordorCorsairsOfUmbarHorde", index.Player_2, middle.x + 120.0, y, PI)
		w.order_attack([a], b)
		w.order_attack([b], a)
		pairs.append([a, b])
	return pairs


## per draw item: the drawn instances as bytes (transform and custom data), sorted; the versions of one item together
func _drawn(world: Node) -> Dictionary:
	var out := {}
	for c in world.get_node("LiveObjects").get_children():
		if not c is MultiMeshInstance3D or c.multimesh == null:
			continue
		var name := String(c.name).get_slice("_level", 0)
		var bytes: PackedByteArray = c.multimesh.buffer.to_byte_array()
		for i in c.multimesh.visible_instance_count:
			out.get_or_add(name, []).append(bytes.slice(i * 64, i * 64 + 64).hex_encode())
	for name in out:
		out[name].sort()
	return out


func _run() -> void:
	if DisplayServer.get_name() == "headless" or OS.get_environment("ROTWK_INSTALL").is_empty() or OS.get_environment("BFME2_INSTALL").is_empty():
		print("SKIP: needs a display, ROTWK_INSTALL and BFME2_INSTALL")
		quit(EXIT_SKIP)
		return
	var fs: RefCounted = ClassDB.instantiate("RetailFileSystem")
	_check(fs.mount_retail().ok, "mount_retail")
	ClassDB.class_call_static("W3DInstancer", "set_shadow_maps_enabled", true)
	ClassDB.class_call_static("W3DInstancer", "set_retail_shadow_mapping", true)
	var light := _world(fs, true)
	var plain := _world(fs, false)
	var census: Dictionary = plain.get_census()
	var middle := Vector2(census.extent_x, census.extent_y) * 0.5
	var pairs := _battle(light, middle)
	_check(pairs == _battle(plain, middle) and pairs.all(func(p): return p[0] > 0 and p[1] > 0), "the same battle in both worlds")
	var camera := Camera3D.new()
	camera.far = 20000
	root.add_child(camera)
	camera.make_current()
	var ground: float = plain.get_ground_height(middle.x, middle.y)
	camera.look_at_from_position(Vector3(middle.x, ground + HEIGHT, -middle.y + HEIGHT), Vector3(middle.x, ground, -middle.y))
	var troops: int = plain.get_census().troops
	var hash_differs := -1
	var draw_differs := -1
	var most := [0, 0, 0]
	var fewest_plain := 0
	for f in FRAMES:
		light.advance(DELTA)
		plain.advance(DELTA)
		await process_frame
		if hash_differs < 0 and light.get_state_hash() != plain.get_state_hash():
			hash_differs = f
		if f % CHECK_EVERY == CHECK_EVERY - 1:
			await RenderingServer.frame_post_draw # both draw lists are the ones of this frame's camera
			if draw_differs < 0 and _drawn(light) != _drawn(plain):
				draw_differs = f
			var by_level: Array = light.get_node("LiveObjects").get_stats().drawn_by_level
			for level in 3:
				most[level] = maxi(most[level], by_level[level])
			fewest_plain += int(plain.get_node("LiveObjects").get_stats().drawn_by_level[1]) + int(plain.get_node("LiveObjects").get_stats().drawn_by_level[2])
	_check(hash_differs == -1, "the simulation hash is the same after each of %d frames (first difference: %d), at last %d" % [FRAMES, hash_differs, light.get_state_hash()])
	_check(draw_differs == -1, "every instance is drawn once, where and as the full model is (first difference: %d)" % draw_differs)
	_check(most[1] > 0 and most[2] > 0, "the lighter versions were drawn (at most %s)" % [most]) # tolerance: how many depends on who stands where
	_check(fewest_plain == 0, "the other world drew full models only")
	_check(int(light.get_census().troops) < troops, "members died in the battle (%d -> %d)" % [troops, light.get_census().troops]) # tolerance: deaths remove instances
	print("MODEL LEVELS BATTLE %s" % ["PASS" if _failures == 0 else "FAIL"])
	quit(EXIT_PASS if _failures == 0 else EXIT_FAIL)
