extends RefCounted
## lane UI-4: --resize-check[=DIR]: the owner's report (2026-10-10: maximising the window greyed the main menu's buttons). The main menu settled, then:
## 1. the window resized (windowed: maximised and restored; headless: the root viewport's size, 1280x720 -> 1920x1080 -> back), with the Options nav
##    closed and open: every main-menu clip's frame, every button's hittability and the screen stack must be what they were;
## 2. the stray input a window manager sends around a maximise (a button release with no press, a press outside the window released over a button,
##    a pointer move): over every nav entry of the Options and Solo Play navs, none may press anything (no request, no screen, every button still
##    hittable after the pointer left).
## DIR (windowed) receives resize-*.png. Prints UI4 RESIZE lines; exit 0 when nothing changed.
## Extracted from game.gd (Phase 2c-3); takes the game controller node as a parameter (never stored on self).

const RESIZE_CLIPS := ["SoloPlayNav", "MultiPlayNav", "OptionsNav", "MyHeroes", "QuitMainMenu", "SoloPlayNav.OpenButton", "MultiPlayNav.OpenButton",
	"OptionsNav.OpenButton", "OptionsNav.Settings", "OptionsNav.AdvancedSettings", "OptionsNav.Credits"]

var _requests := 0


func _state(game: Node, with_frames: bool) -> Dictionary:
	var level: int = game._shell.shell_top_level()
	var out := {"stack": str(game._shell.shell_stack())}
	if with_frames:
		for clip in RESIZE_CLIPS:
			var info: Dictionary = game._shell.instance_info(level, clip)
			out[clip] = "frame %s playing %s visible %s" % [str(info.get("frame")), str(info.get("playing")), str(info.get("visible"))] if info.found else "absent"
	for b in game._shell.list_buttons(level):
		out[String(b.path)] = "hittable=%s" % str(b.hittable)
	return out


func _to(game: Node, size: Vector2i, maximise: bool) -> void:
	if DisplayServer.get_name() == "headless":
		game.get_tree().root.size = size
	elif maximise:
		DisplayServer.window_set_mode(DisplayServer.WINDOW_MODE_MAXIMIZED)
	else:
		DisplayServer.window_set_mode(DisplayServer.WINDOW_MODE_WINDOWED)
		DisplayServer.window_set_size(size)
	await game._step(90)
	print("UI4 RESIZE window %s, viewport %s" % [str(DisplayServer.window_get_size()), str(game.get_viewport().get_visible_rect().size)])


func _shot(game: Node, name: String) -> void:
	if DisplayServer.get_name() == "headless" or game._resize_check.is_empty():
		return
	await RenderingServer.frame_post_draw
	DirAccess.make_dir_recursive_absolute(game._resize_check)
	var path := "%s/resize-%s.png" % [game._resize_check, name]
	var image: Image = game._capture_image(path)
	if image != null:
		print("UI4 RESIZE screenshot %s -> %s" % [path, error_string(image.save_png(path))])


func _compare(what: String, before: Dictionary, after: Dictionary) -> int:
	var bad := 0
	for key in before:
		if after.get(key, "absent") != before[key]:
			print("UI4 RESIZE FAIL %s: %s was %s, now %s" % [what, key, before[key], after.get(key, "absent")])
			bad += 1
	for key in after:
		if not before.has(key):
			print("UI4 RESIZE FAIL %s: %s appeared (%s)" % [what, key, after[key]])
			bad += 1
	print("UI4 RESIZE %s: %d checked, %d changed" % [what, before.size(), bad])
	return bad


# the main menu as the host shows it again after a probe: no sub-screen, its buttons revealed (ShowMainMenu), the pointer away
func menu_back(game: Node) -> void:
	while game._shell.shell_stack().size() > 1:
		game._shell.shell_pop()
		await game._step(60)
	game._mouse_event(Vector2(5, 5), false, false)
	game._shell.shell_invoke(game._shell.shell_top_level(), "ShowMainMenu", PackedStringArray())
	await game._step(150)


func run(game: Node) -> void:
	var on_request := func(_a: String, _b: String) -> void: _requests += 1
	game._shell.shell_request.connect(on_request)
	await game._step(game.LEVEL_MAIN_MENU_FRAMES + 90)
	await game._wait_main_ready()
	await game._step(120)
	var start: Vector2i = DisplayServer.window_get_size()
	if DisplayServer.get_name() == "headless":
		start = Vector2i(1280, 720) # the headless server has no window: the root viewport stands for it
		await _to(game, start, false)
	var bad := 0
	for phase in ["closed", "options-open"]:
		if phase == "options-open":
			if not await game._click_button(game._shell.shell_top_level(), "OptionsNav"):
				print("UI4 RESIZE FAIL cannot open the Options nav")
				if game._shell.shell_request.is_connected(on_request):
					game._shell.shell_request.disconnect(on_request)
				game.get_tree().quit(1)
				return
			await game._step(120)
		var before := _state(game, true)
		await _shot(game, phase + "-before")
		await _to(game, Vector2i(start.x * 3 / 2, start.y * 3 / 2), true)
		await _shot(game, phase + "-maximised")
		bad += _compare(phase + " maximised", before, _state(game, true))
		await _to(game, start, false)
		await _shot(game, phase + "-restored")
		bad += _compare(phase + " restored", before, _state(game, true))
	await menu_back(game)
	var requests_before := _requests
	for sub in ["OptionsNav.Settings", "OptionsNav.AdvancedSettings", "OptionsNav.Credits", "SoloPlayNav.Skirmish", "SoloPlayNav.LoadGame"]:
		for mode in ["release only", "press outside, release over it", "pointer move"]:
			var nav: String = String(sub).get_slice(".", 0)
			await game._click_button(game._shell.shell_top_level(), nav)
			await game._step(90)
			var b: Dictionary = game._shell.find_button(game._shell.shell_top_level(), sub)
			if not b.found:
				print("UI4 RESIZE FAIL no %s" % sub)
				bad += 1
				continue
			var t: Vector2 = Vector2(b.x, b.y)
			var before := _state(game, false)
			if mode == "press outside, release over it":
				game._mouse_event(Vector2(-40, -40), false, false)
				game._mouse_event(Vector2(-40, -40), true, true)
				await game._step(3)
			game._mouse_event(t, false, false)
			await game._step(3)
			if mode != "pointer move":
				game._mouse_event(t, false, true)
			await game._step(30)
			game._mouse_event(Vector2(5, 5), false, false) # the pointer leaves: hover states go back
			await game._step(90)
			bad += _compare("stray input (%s) over %s" % [mode, sub], before, _state(game, false))
			await menu_back(game)
	if _requests != requests_before:
		print("UI4 RESIZE FAIL stray input pressed something: %d shell requests" % (_requests - requests_before))
		bad += 1
	if game._shell.shell_request.is_connected(on_request):
		game._shell.shell_request.disconnect(on_request)
	print("UI4 RESIZE %s (%d changes)" % ["PASS" if bad == 0 else "FAIL", bad])
	game.get_tree().quit(0 if bad == 0 else 1)
