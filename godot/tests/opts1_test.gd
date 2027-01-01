## Headless test of lane OPTS-1, the OpenBFME display options (not retail):
##  * scripts/display_settings.gd: the file's values read, written and rejected (a bad value is an error and keeps the default), the Resolution list, the
##    scalers each renderer has, apply() on the window (frame cap, render scale, scaler; a maximised window is left alone when only the cap changes);
##  * the game with --display-check (scripts/opts1_check.gd): Options opening on the OpenBFME menu (lane OPTS-5), every control of the screen, ACCEPT / CANCEL /
##    RESET TO DEFAULTS / Esc, F11 and Alt+Enter, and the owner's "maximising greys out the main menu": the main menu's and Options.apt's buttons
##    unchanged across a maximise, resizes and every window mode;
##  * the game with --auto --display-game: the screen over a live game (the HUD takes no input while it is up, the menus' stage follows a resolution
##    change, Esc closes the screen, then Options, then the quit menu).
##
##   godot --headless --path godot --script res://tests/opts1_test.gd
##
## The unit part runs without the games; menu and live-game runs for both presentations need ROTWK_INSTALL and BFME2_INSTALL (SKIP lines without).
## Exit codes: 0 pass, 1 fail.
extends SceneTree

const DisplaySettings := preload("res://scripts/display_settings.gd")

var _failures := 0


func _initialize() -> void:
	var code: int = await _run()
	print("OPTS1 %s" % ["PASS" if code == 0 else "FAIL"])
	quit(code)


func _check(ok: bool, what: String) -> void:
	print("  ", "ok   " if ok else "FAIL ", what)
	if not ok:
		_failures += 1


func _run() -> int:
	_settings_checks()
	await _apply_checks()
	_probe_checks()
	if OS.get_environment("ROTWK_INSTALL").is_empty() or OS.get_environment("BFME2_INSTALL").is_empty():
		print("SKIP: the game runs (set ROTWK_INSTALL and BFME2_INSTALL)")
		return 0 if _failures == 0 else 1
	if not ClassDB.class_exists("AptMenuPlayer"):
		_check(false, "the openbfme extension is loaded")
		return 1
	for style in ["rotwk", "bfme2"]:
		var path := OS.get_user_data_dir().path_join("opts1-" + style + "-Options.ini")
		var file := FileAccess.open(path, FileAccess.WRITE)
		_check(file != null, "create isolated %s options" % style)
		if file == null:
			continue
		file.store_string("OpenBFMEMainMenuStyle = %s\n" % style)
		file.close()
		var options := "--options-file=" + path
		_game_run(["--display-check", "--max-fps=77", "--res=1100x700", options], 50, "%s menu check (a command-line cap the file does not hold)" % style)
		_game_run(["--auto", "--advance=2", "--display-game", options], 8, "%s in-game check" % style)
		DirAccess.remove_absolute(path)
	return 0 if _failures == 0 else 1


func _settings_checks() -> void:
	var dir := OS.get_user_data_dir().path_join("opts1-test")
	DirAccess.make_dir_recursive_absolute(dir)
	var path := dir.path_join(DisplaySettings.FILE_NAME)
	DirAccess.remove_absolute(path)
	var d = DisplaySettings.new()
	_check(d.load_file(path) and d.errors.is_empty(), "a missing file is the first run: the defaults, no error")
	_check(d.to_dict() == {"window_mode": "windowed", "resolution": "", "vsync": "on", "max_fps": 0, "show_fps": false, "render_scale": 1.0, "scaler": "bilinear", "preset": "auto", "probe": "pending"},
		"a first start keeps the full picture and marks the GPU probe pending: %s" % JSON.stringify(d.to_dict()))
	_check(DisplaySettings.probe_verdict([10.0, 30.0, 40.0]) == "low" and DisplaySettings.probe_verdict([10.0, 16.0, 20.0]) == "high",
		"the probe's median above 25 ms is low")
	# PR #268 review: the probe never overrides a player's saved settings (first start only)
	var fresh = DisplaySettings.new()
	fresh.load_file(path)
	_check(fresh.needs_probe() and fresh.record_probe("low") == ["probe", "render_scale", "scaler"] and fresh.render_scale == 0.7 and fresh.tier() == "low",
		"a first start measured slow steps the defaults down to Low's 70%% bilinear: %s" % JSON.stringify(fresh.to_dict()))
	var chose = DisplaySettings.new()
	chose.load_file(path)
	chose.from_dict({"render_scale": 0.85, "scaler": "fsr"}) # set on the options screen before the first match (ACCEPT keeps probe = pending)
	_check(chose.needs_probe() and chose.record_probe("low") == ["probe"] and chose.render_scale == 0.85 and chose.scaler == "fsr",
		"a render scale and scaler the player chose before the first match stay when it measures slow: %s" % JSON.stringify(chose.to_dict()))
	var old := FileAccess.open(path, FileAccess.WRITE)
	old.store_string("[display]\nwindow_mode=\"borderless\"\nrender_scale=1.0\nscaler=\"bilinear\"\n")
	old.close()
	var old_text := FileAccess.get_file_as_string(path)
	var older = DisplaySettings.new()
	_check(older.load_file(path) and not older.needs_probe() and older.probe == "" and older.tier() == "high",
		"a settings file from before the probe is never measured: %s" % JSON.stringify(older.to_dict()))
	_check(FileAccess.get_file_as_string(path) == old_text, "reading it leaves the file's bytes alone")
	var picked := FileAccess.open(path, FileAccess.WRITE)
	picked.store_string("[display]\npreset=\"high\"\nprobe=\"pending\"\n")
	picked.close()
	var high = DisplaySettings.new()
	_check(high.load_file(path) and not high.needs_probe() and high.tier() == "high", "a preset the player picked is never measured")
	DirAccess.remove_absolute(path)
	d.from_dict({"window_mode": "borderless", "resolution": "1600x900", "vsync": "adaptive", "max_fps": 144, "show_fps": true, "render_scale": 0.65, "scaler": "fsr2"})
	_check(d.errors.is_empty() and d.save_file(path), "a full set of values is accepted and written")
	var e = DisplaySettings.new()
	_check(e.load_file(path) and e.equals(d), "the file reads back the same: %s" % JSON.stringify(e.to_dict()))
	var text := FileAccess.get_file_as_string(path)
	_check(text.contains("[display]") and text.contains("window_mode=\"borderless\"") and text.contains("resolution=\"1600x900\""),
		"the file is a ConfigFile with a [display] section (the launcher reads it)")
	var f := FileAccess.open(path, FileAccess.WRITE)
	f.store_string("[display]\nwindow_mode=\"maximised\"\nresolution=\"big\"\nvsync=\"fast\"\nmax_fps=-5\nshow_fps=1\nrender_scale=0.2\nscaler=\"dlss\"\ncolour=3\n[other]\nx=1\n")
	f.close()
	var g = DisplaySettings.new()
	_check(not g.load_file(path), "a file with bad values reports them")
	_check(g.errors.size() == 9, "every bad value, the unknown key and the unknown section is an error (%d): %s" % [g.errors.size(), str(g.errors)])
	_check(g.to_dict() == DisplaySettings.new().to_dict(), "the bad values leave the defaults")
	_check(g.errors[0].begins_with(path), "an error names the file")
	f = FileAccess.open(path, FileAccess.WRITE)
	f.store_string("[display\nwindow_mode = \"windowed")
	f.close()
	var h = DisplaySettings.new()
	_check(not h.load_file(path) and h.errors.size() == 1, "a file that cannot be parsed is an error: %s" % str(h.errors))
	DirAccess.remove_absolute(path)
	DirAccess.remove_absolute(dir)
	_check(DisplaySettings.parse_resolution("1920x1080") == Vector2i(1920, 1080) and DisplaySettings.parse_resolution(" 800X600 ") == Vector2i(800, 600)
		and DisplaySettings.parse_resolution("100x100").x < 0 and DisplaySettings.parse_resolution("1920").x < 0, "resolution text")
	var list: Array = DisplaySettings.resolutions(Vector2i(1920, 1080), Vector2i(1500, 1000))
	_check(list.has(Vector2i(1920, 1080)) and list.has(Vector2i(1500, 1000)) and list.has(Vector2i(1280, 720)) and not list.has(Vector2i(2560, 1440))
		and list.front() == Vector2i(800, 600) and list.back() == Vector2i(1920, 1080), "the Resolution list of a 1920 x 1080 monitor: %s" % str(list))
	_check(DisplaySettings.resolutions(Vector2i.ZERO, Vector2i(64, 64)).size() == DisplaySettings.COMMON_RESOLUTIONS.size() + 1, "no monitor known: every common size")
	_check(DisplaySettings.scalers_for("forward_plus") == ["bilinear", "fsr", "fsr2"] and DisplaySettings.scalers_for("mobile") == ["bilinear", "fsr"]
		and DisplaySettings.scalers_for("gl_compatibility") == ["bilinear"], "the scalers of Forward+, Mobile and Compatibility")
	_check(DisplaySettings.window_mode_of("borderless") == Window.MODE_FULLSCREEN and DisplaySettings.window_mode_of("fullscreen") == Window.MODE_EXCLUSIVE_FULLSCREEN
		and DisplaySettings.window_mode_of("windowed") == Window.MODE_WINDOWED, "borderless is Godot's fullscreen, fullscreen its exclusive fullscreen")


class Playing extends Node:
	func is_playing() -> bool:
		return true


func _probe_checks() -> void:
	var game := Playing.new()
	root.add_child(game)
	current_scene = game
	for pair in [[0.0, "pending"], [-1.0, "pending"], [NAN, "pending"], [INF, "pending"], [16.0, "high"], [25.0, "high"], [30.0, "low"]]:
		var overlay := preload("res://scripts/fps_overlay.gd").new()
		var settings := DisplaySettings.new()
		settings.probe = "pending"
		overlay.settings = settings
		root.add_child(overlay)
		overlay._probe_tick()
		overlay._probe_since_us = Time.get_ticks_usec() - DisplaySettings.PROBE_WARMUP_US
		overlay._probe_tick() # request the first reading
		# Interleave missing readings so the last allowed read can still complete the sample.
		for i in 2 * DisplaySettings.PROBE_FRAMES:
			overlay._probe_gpu_ms = [0.0 if i % 2 == 0 else pair[0]]
			overlay._probe_tick()
		overlay._probe_tick() # an unavailable probe must not restart
		_check(settings.probe == pair[1] and overlay._probe_since_us == 0,
			"GPU time %s leaves probe %s and measurement stopped" % pair)
		overlay.free()
	current_scene = null
	game.free()


func _apply_checks() -> void:
	var window: Window = root
	window.size = Vector2i(1280, 720)
	DisplaySettings.new().apply(window)
	_check(window.size == Vector2i(1280, 720), "Automatic windowed startup keeps the project window size")
	var a = DisplaySettings.new()
	a.max_fps = 120
	a.render_scale = 0.5
	a.scaler = "fsr"
	var r: Dictionary = a.apply(window, null)
	_check(Engine.max_fps == 120 and is_equal_approx(window.scaling_3d_scale, 0.5) and window.scaling_3d_mode == Viewport.SCALING_3D_MODE_FSR,
		"apply: the frame cap, the render scale and the scaler (%s)" % ", ".join(r.applied))
	var method := RenderingServer.get_current_rendering_method()
	var b = a.copy()
	b.scaler = "fsr2"
	r = b.apply(window, a)
	if method == "forward_plus":
		_check(window.scaling_3d_mode == Viewport.SCALING_3D_MODE_FSR2 and r.problems.is_empty(), "FSR 2 on Forward+")
	else:
		_check(window.scaling_3d_mode == Viewport.SCALING_3D_MODE_BILINEAR and r.problems.size() == 1, "FSR 2 on %s is reported and bilinear used: %s" % [method, str(r.problems)])
	# a window the player maximised stays maximised when the settings change something else (the mode and the size are only set when they change)
	window.mode = Window.MODE_MAXIMIZED
	var size_before := window.size
	var c = b.copy()
	c.max_fps = 60
	c.resolution = Vector2i(1024, 768)
	b.resolution = Vector2i(1024, 768)
	c.apply(window, b)
	_check(window.size == size_before and Engine.max_fps == 60, "only the changed settings touch the window (size %s)" % str(window.size))
	window.mode = Window.MODE_WINDOWED
	var dflt = DisplaySettings.new()
	dflt.apply(window, c)
	_check(Engine.max_fps == 0 and is_equal_approx(window.scaling_3d_scale, 1.0) and window.scaling_3d_mode == Viewport.SCALING_3D_MODE_BILINEAR, "the defaults put Godot's back")
	await process_frame


func _game_run(args: Array, min_ok: int, what: String) -> void:
	var output: Array = []
	var project := ProjectSettings.globalize_path("res://")
	var t0 := Time.get_ticks_msec()
	var code := OS.execute(OS.get_executable_path(), PackedStringArray(["--headless", "--path", project, "--"] + args), output, true)
	var text: String = preload("res://tests/child_output.gd").text(output)
	var result := ""
	var oks := 0
	for line in text.split("\n"):
		if line.begins_with("DISPLAY "):
			print("    ", line)
			if line.ends_with(": ok"):
				oks += 1
			if line.begins_with("DISPLAY RESULT"):
				result = line
	if code != 0 or not result.ends_with(" 0 failed"):
		printerr(text)
	_check(code == 0 and result.ends_with(" 0 failed") and oks >= min_ok,
		"%s (%s): exit %d, %s, %d ok (at least %d), %.0f s" % [what, " ".join(args), code, result if not result.is_empty() else "NO RESULT", oks, min_ok, (Time.get_ticks_msec() - t0) / 1000.0])
