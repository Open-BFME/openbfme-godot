extends SceneTree
## Asset-free visibility transitions through the real preview tick. No GPU readback or retail files.
## Manual: godot --headless --path godot --script res://tests/wotr_preview_visibility_test.gd

const Preview = preload("res://scripts/wotr_preview.gd")
var _failures: Array[String] = []

class FakeShell extends RefCounted:
	var state := {"found": false}
	func shell_stack() -> Array:
		return []
	func strategic_setup(_request: Dictionary) -> Dictionary:
		return state
	func stage_to_window(point: Vector2) -> Vector2:
		return point

class FakeGame extends Node:
	enum State { MENU, PLAYING }
	var _state := State.MENU
	var _shell := FakeShell.new()

class FailedPreview extends Preview:
	var attempts := 0
	func _prepare_map() -> bool:
		attempts += 1
		return false

class FakeLivingWorld extends RefCounted:
	var lighting_calls := 0
	func apply_map_lighting() -> void:
		lighting_calls += 1

class FakeRegionFx extends Node3D:
	var regions := {}
	func update_gamma() -> void:
		pass
	func clear_regions() -> void:
		regions.clear()
	func set_region(region: int, fill: Color, ring: Color, _edge: Color) -> void:
		regions[region] = [fill, ring]

func _check(ok: bool, message: String) -> void:
	if not ok:
		_failures.append(message)
		printerr("FAIL: ", message)

func _initialize() -> void:
	var game := FakeGame.new()
	var failed := FailedPreview.new()
	failed.init(game)
	game._shell.state = {"found": true, "visible": true, "region_campaign": "fixture"}
	failed.tick()
	failed.tick()
	_check(failed.attempts == 1, "a failed map does not retry each tick")
	_check(not failed.is_processing() and not failed.view.visible, "a failed map stops preparation")
	failed.prepare_setup()
	failed.tick()
	_check(failed.attempts == 2, "a new visit can retry a failed map once")
	failed.free()
	game._shell.state = {"found": false}
	var preview := Preview.new()
	preview.init(game)
	preview.prepare_setup()
	preview.tick()
	_check(not preview.requested and preview.vp == null, "leaving the promo cancels preparation")
	# Use an already-built synthetic preview: test the actual tick without loading a retail map.
	preview.vp = SubViewport.new()
	preview.vp.size = Vector2i(512, 384)
	preview.vp.render_target_update_mode = SubViewport.UPDATE_DISABLED
	preview.add_child(preview.vp)
	preview.built_campaign = "fixture"
	var living_world := FakeLivingWorld.new()
	preview.lw = living_world
	preview.region_fx = FakeRegionFx.new()
	preview.vp.add_child(preview.region_fx)
	var process_mode: int = preview.vp.process_mode
	# Reproduce the original runtime state explicitly: its builder enabled ALWAYS.
	# A hidden transition must stop that existing render, independently of the new
	# builder's initially-disabled mode or the reveal implementation below.
	preview.view.visible = true
	preview.vp.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	preview.pressed_button = MOUSE_BUTTON_LEFT
	game._shell.state = {"found": true, "visible": false}
	preview.tick()
	_check(not preview.view.visible, "already-visible setup hides its image")
	_check(preview.pressed_button == -1, "covering or leaving the setup cancels an unfinished map click")
	_check(preview.vp.render_target_update_mode == SubViewport.UPDATE_DISABLED, "already-rendering preview stops when setup becomes hidden")
	_check(preview.vp.process_mode == process_mode, "already-rendering preview preserves its animation processing mode")
	# Reset the synthetic viewport to test the full unopened/open/close/reopen path.
	preview.view.visible = false
	preview.vp.render_target_update_mode = SubViewport.UPDATE_DISABLED
	game._shell.state = {"found": false}
	preview.tick()
	_check(not preview.view.visible, "unopened setup stays hidden")
	_check(preview.vp.render_target_update_mode == SubViewport.UPDATE_DISABLED, "unopened setup does not render")
	game._shell.state = {"found": true, "visible": true, "region_campaign": "fixture",
		"rect": {"x": 0, "y": 0, "w": 512, "h": 384}, "holders": [], "next_slot": -1, "next_color": 0}
	# A skipped intro can expose the gadget before all mesh and collision
	# slices finish. Leaving pauses that work without publishing a partial view.
	preview.preparing = true
	preview.tick()
	_check(preview.is_processing() and not preview.view.visible, "visible gadget resumes work but waits for pick bodies")
	game._shell.state.visible = false
	preview.tick()
	_check(not preview.is_processing() and not preview.view.visible, "leaving mid-build pauses the preview")
	game._shell.state.visible = true
	preview.tick()
	_check(preview.is_processing() and not preview.view.visible, "reopening resumes the existing build")
	# game.gd stops ticking a hidden preview when a battle starts. Exercise
	# _process directly without an intervening tick from the menu.
	var slices := [0]
	preview.prepare_frame.connect(func(): slices[0] += 1)
	game._state = FakeGame.State.PLAYING
	preview._process(0.016)
	_check(slices[0] == 0, "a hidden preview cannot advance outside the menu")
	game._state = FakeGame.State.MENU
	preview.tick()
	preview._process(0.016)
	_check(slices[0] == 1, "the menu can resume preparation after a battle")
	preview.preparing = false
	preview.set_process(false)
	preview.map_ready = false
	preview.tick()
	_check(not preview.view.visible, "a skipped promo waits for the first map draw")
	_check(preview.vp.render_target_update_mode == SubViewport.UPDATE_ONCE, "a skipped promo schedules one hidden draw")
	preview._map_drawn()
	preview.tick()
	_check(preview.view.visible, "opening the setup shows the preview")
	_check(preview.vp.render_target_update_mode == SubViewport.UPDATE_ALWAYS, "visible preview renders")
	_check(living_world.lighting_calls == 2, "first reveal restores map lighting")
	game._shell.state.visible = false
	preview.tick()
	_check(not preview.view.visible, "closing the setup hides its image")
	_check(preview.vp.render_target_update_mode == SubViewport.UPDATE_DISABLED, "hidden preview stops drawing its map")
	_check(preview.vp.process_mode == process_mode, "hiding preserves the animation processing mode")
	preview.tick()
	_check(preview.vp.render_target_update_mode == SubViewport.UPDATE_DISABLED, "hidden repeated ticks keep rendering stopped")
	game._shell.state.visible = true
	preview.tick()
	_check(preview.view.visible, "reopening shows the retained preview")
	_check(preview.vp.render_target_update_mode == SubViewport.UPDATE_ALWAYS, "reopening resumes rendering")
	_check(living_world.lighting_calls == 3, "reopening restores map lighting again")
	_check_region_colors(game, preview)
	game._shell.state = {"found": false}
	preview.tick()
	_check(preview.vp.render_target_update_mode == SubViewport.UPDATE_DISABLED, "leaving the setup entirely stops rendering")
	preview.free()
	game.free()
	if _failures.is_empty():
		print("WOTR PREVIEW VISIBILITY PASS")
		quit()
	else:
		quit(1)


## issue #761: a held region in its slot's LivingWorldColor (white for a random colour), the free start regions ringed in ShellStartPositionColor
func _check_region_colors(game: Node, preview: Node) -> void:
	var none := Color(0, 0, 0, 0)
	var start := Color8(242, 242, 242)
	var red := Color8(200, 10, 20)
	var blue := Color8(10, 20, 200)
	preview.shell_start_color = start
	preview.data = {"colors": [{"living_world": 0xC80A14, "rgb": 1}, {"living_world": 0, "rgb": 0x0A14C8}]}
	var st: Dictionary = game._shell.state
	st.holders = [{"region": 1, "slot": 0, "color": 0, "home": true}, {"region": 2, "slot": 1, "color": -1, "home": true}]
	st.free_starts = [3, 4]
	preview.tick()
	var regions: Dictionary = preview.region_fx.regions
	_check(regions.get(1) == [red, red], "a held region takes its slot's LivingWorldColor")
	_check(regions.get(2) == [Color.WHITE, Color.WHITE], "a random colour is white")
	_check(regions.get(3) == [none, start] and regions.get(4) == [none, start], "the free start regions are ringed")
	_check(regions.size() == 4, "no other region is marked")
	st.holders = [{"region": 1, "slot": 0, "color": 1, "home": true}, {"region": 2, "slot": 1, "color": -1, "home": true}]
	preview.tick()
	_check(regions.get(1) == [blue, blue], "a changed colour reaches the map")
	st.holders = [{"region": 1, "slot": 0, "color": 1, "home": true}, {"region": 2, "slot": 1, "color": -1, "home": true}, {"region": 3, "slot": 2, "color": 0, "home": true}]
	st.free_starts = [4]
	preview.tick()
	_check(regions.get(3) == [red, red], "a picked start region changes from the ring to its holder's colour")
	st.free_starts = []
	preview.tick()
	_check(not regions.has(4), "a scenario without free start regions rings none")
	# the rest of a slot's realm is filled without the ring; the mouse over a free realm fills it in the next slot's colour and keeps its ring
	st.holders = [{"region": 1, "slot": 0, "color": 1, "home": true}, {"region": 2, "slot": 0, "color": 1, "home": false}]
	st.free_starts = [4]
	st.hover = 4
	st.hover_regions = [4, 5]
	st.next_slot = 1
	preview.tick()
	_check(regions.get(1) == [blue, blue] and regions.get(2) == [blue, none], "only the home region of a realm is ringed")
	_check(regions.get(4) == [red, start] and regions.get(5) == [red, none], "the realm under the mouse is filled")
	# the mouse rests while the scenario changes: the region is no start any more
	st.free_starts = []
	st.hover_regions = []
	preview.tick()
	_check(regions.size() == 2, "a region that stops being a start loses its fill under a resting mouse")
