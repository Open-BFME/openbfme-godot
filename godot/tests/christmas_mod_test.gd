## Drive the built-in mod through the same menu and match contract as game.gd.
## No retail data. Run with godot --headless --path godot --script res://tests/christmas_mod_test.gd
extends SceneTree

const Host := preload("res://scripts/openbfme_mod_host.gd")
const WeatherFX := preload("res://scripts/weather_fx.gd")
const AssetLoader := preload("res://openbfme-mods/christmas/christmas_asset_loader.gd")


class StubWorld extends Node3D:
	func get_weather_fx_ground(_x: float, _y: float) -> float:
		return 12.0


class StubShell extends Node2D:
	func shell_hide_background() -> void:
		pass

	func shell_show_shell_map(_show: bool) -> void:
		pass


class StubAudio extends Node:
	var stock := false
	var sound := 0.25

	func play_shell_music(_fade: bool) -> void:
		stock = true

	func play_music(_name: String) -> void:
		stock = true

	func stop_music(_fade: bool) -> void:
		stock = false

	func get_volume(_channel: String) -> float:
		return sound

	func is_music_playing() -> bool:
		return stock


var checks := 0
var failures := 0


func check(ok: bool, what: String) -> void:
	checks += 1
	if not ok:
		failures += 1
		printerr("CHRISTMAS MOD TEST FAIL: ", what)


func _initialize() -> void:
	_run.call_deferred()


func _run() -> void:
	var dir := "user://christmas-mod-test-%d/openbfme-mods" % OS.get_process_id()
	var manifest: Dictionary = Host.discover_all(dir).christmas
	check(manifest.scope == "presentation" and manifest.format == "openbfme.mod 1", "presentation manifest")
	check(manifest.model_pack == true, "declares its W3D pack")
	check(manifest.models.keys() == ["santa_sleigh"], "only the flyby loads as a runtime GLB")
	var loader := AssetLoader.new()
	check(loader.load_all_from_manifest(manifest.manifest_path), "sleigh loads: %s" % str(loader.errors))
	check(loader.meshes.keys() == ["santa_sleigh"] and loader.errors.is_empty(), "only the sleigh was loaded")
	var host := Host.new()
	var world := StubWorld.new()
	var camera := Camera3D.new()
	var audio := StubAudio.new()
	var shell := StubShell.new()
	for node in [host, world, camera, audio, shell]:
		root.add_child(node)
	camera.position = Vector3(0, 120, 120)
	camera.look_at(Vector3.ZERO)
	camera.current = true
	var menu := {"host": root, "audio": audio, "shell": shell}
	var match_ctx := {"world": world, "camera": camera, "env": Environment.new(), "weather_fx": null,
		"detail": 0.5, "game_kind": "skirmish", "host": root, "audio": audio}
	var only := PackedStringArray(["christmas"])
	check(host.init_cli([], dir).is_empty(), "default off")
	check(host.init_cli(["--christmas", "--no-openbfme-mods"], dir).is_empty(), "disable wins over CLI")
	check(host.init_cli(["--openbfme-mod=christmas", "--christmas"], dir) == only, "one instance for both flags")
	check(host.get_child_count() == 1 and host.errors.is_empty(), "one mod, no load errors")

	# Game, campaign, replay and strategic paths share these shell hooks.
	var probe := GDScript.new()
	probe.source_code = 'extends "res://scripts/game.gd"\nfunc _report_shell_pictures(_where: String) -> void:\n	pass\n'
	check(probe.reload() == OK, "shell probe compiles")
	var game = probe.new()
	game._godot_mods = host
	game._shell = shell
	game._audio = audio
	host.enter_menu(menu)
	game._shell_leave_for_game()
	check(not host.report().mods.christmas.in_menu and not host.plays_menu_music(), "no overlay or carols during loading")
	game._shell_back_from_game()
	check(host.report().mods.christmas.in_menu and not (audio.stock and host.plays_menu_music()), "shell return chooses one track")
	game._on_shell_service("load_music", "load", "")
	check(not host.report().mods.christmas.in_menu and audio.stock and not host.plays_menu_music(), "load cue leaves the menu first")
	game._shell_back_from_game()
	game.free()
	var entry: Node = host.active_mods.christmas
	var overlay := entry.get_node_or_null("ChristmasMenuTheme")
	var player := entry.get_node_or_null("ChristmasAudio")
	check(host.report().mods.christmas.menu_visible and overlay != null, "visible menu layer")
	check(player != null and player.game_audio == audio, "menu audio context")
	check(host.plays_menu_music() == (DisplayServer.get_name() != "headless"), "menu music ownership follows the audio player")
	check(player._chime_stream != null and player._flyby_stream != null, "bell streams prepared before match")
	var bells = player._flyby_stream
	var chime = player._chime_stream
	var match_audio := StubAudio.new()
	root.add_child(match_audio)
	match_ctx.audio = match_audio
	host.start_match(match_ctx)
	check(player != null and player.game_audio == match_audio, "match uses the new audio context")
	check(not host.report().mods.christmas.menu_visible and not host.plays_menu_music(), "no menu or carols in match")
	check(host.report().mods.christmas.assets_loaded, "sleigh mesh loaded through the host")
	check(host.is_processing(), "host ticks in match")
	# Count the automatic ticks between process_frame signals, then advance
	# the render clock explicitly to check the full interval without sleeping.
	await process_frame
	var first: int = host.report().mods.christmas.frames
	await process_frame
	await process_frame
	check(host.report().mods.christmas.frames == first + 2, "one tick per render frame")
	for i in 145:
		host._process(0.1)
	var report: Dictionary = host.report().mods.christmas
	check(report.active and report.sleigh_active, "automatic sleigh flyby")
	match_audio.sound = 0.7
	player.play_sleigh_flyby_bells()
	player.play_welcome_chime()
	check(bells == player._flyby_stream and chime == player._chime_stream, "sound slider reuses both streams")
	host.set_detail(0.0)
	host._process(0.1)
	check(not host.report().mods.christmas.weather.snow_visible, "lowest weather detail has no snowfall")
	host.set_detail(0.5)
	host._process(0.1)
	check(host.report().mods.christmas.weather.snow_visible, "medium detail restores snowfall")
	check(report.weather.snow_visible and report.weather.ground == 12.0, "snow tracks the world")
	check(WeatherFX.external_snow_cover == 0.78 and report.weather.globals.wfx_snow == 0.78, "ground cover")
	world.hide()
	host._process(0.1)
	check(WeatherFX.external_snow_cover == 0.0 and not host.report().mods.christmas.weather.snow_visible, "loading screen clears snow")
	world.show()
	host.end_match()
	check(not host.is_processing() and not host.report().mods.christmas.sleigh_active, "end stops flyby and ticks")
	host.start_match(match_ctx)
	host._process(0.1)
	check(entry.get_node("ChristmasWeather").get_child_count() == 1, "second match reuses particles")
	check(host.report().mods.christmas.frames == 1, "second match resets render timer")
	check(host.init_cli([], dir).is_empty(), "disable during match")
	check(not is_instance_valid(overlay) and not is_instance_valid(player), "no menu or audio orphan")
	check(WeatherFX.external_snow_cover == 0.0 and not host.is_processing(), "disable clears snow and ticks")
	host.end_match()
	host.enter_menu(menu)
	check(host.init_cli(["--christmas"], dir) == only and host.report().mods.christmas.menu_visible, "live menu enable")
	host.init_cli([], dir)
	check(host.get_child_count() == 0, "live menu disable")
	for node in [host, world, camera, audio, match_audio, shell]:
		node.free()
	if DisplayServer.get_name() != "headless":
		# The mixer releases stopped playbacks asynchronously after the last
		# player leaves the tree. Give it time before shutting down Godot.
		await create_timer(0.4).timeout
	print("CHRISTMAS MOD TEST: %d checks, %d failed" % [checks, failures])
	quit(0 if failures == 0 else 1)
