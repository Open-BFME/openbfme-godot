extends RefCounted
## lane MP-2: replay directory/menu/playback bootstrap and CRC desync notice box.
## Extracted from game.gd (Phase 2c-5); stateless (takes the game controller node as a parameter, never stored on self).


## lane MP-2: replays. The folder (retail: Replays\ of the user data, RW 0xC2EEF0) and the file every game is recorded to (retail: GUI:LastReplay)
func replay_dir() -> String:
	var dir := OS.get_user_data_dir().path_join("Replays")
	DirAccess.make_dir_recursive_absolute(dir)
	return dir


func last_replay_name(game: Node) -> String:
	var t: Dictionary = game._shell.fetch_text("GUI:LastReplay")
	var name: String = t.get("text", "")
	return name if t.get("found", false) and not name.is_empty() else "Last Replay"


func last_replay_path(game: Node) -> String:
	return replay_dir().path_join(last_replay_name(game) + ".replay")


static var page_mode := 2 ## the open replay page: 2 lists the replays to load, 3 the names to save under


## SaveLoad.apt's replay page: the folder's files
func replay_page(game: Node) -> Dictionary:
	var rows: Array = []
	for f in game._world.list_replays(replay_dir()):
		var dt: Dictionary = Time.get_datetime_dict_from_unix_time(int(f.get("modified", 0)) + int(Time.get_time_zone_from_system().get("bias", 0)) * 60) # local time
		var map_key: String = str(f.get("map", ""))
		rows.append({"path": f.path, "name": str(f.file).get_basename(), "map": map_key.get_file().get_basename(),
			"date": "%02d/%02d/%04d" % [dt.month, dt.day, dt.year], "time": "%02d:%02d" % [dt.hour, dt.minute], "compatible": f.get("profile_ok", false)})
	return {"mode": page_mode, "flags": 4, "last_replay": last_replay_name(game), "replays": rows}


## The main menu's Load Replay (RW 0x91C36C -> RW 0x816655(mode 2, Replay)). The score screen's Save Replay (RW 0x924C83) opens the same page with mode 3
func open_replay_menu(game: Node, mode := 2) -> void:
	page_mode = mode
	var page := replay_page(game)
	game._shell.set_save_load(page)
	print("GAME replay menu: %d replays in %s" % [page.replays.size(), replay_dir()])
	if not game._shell.shell_push("SaveLoad.apt"):
		printerr("GAME the shell refused SaveLoad.apt: ", game._shell.get_shell_report().errors)


## The page's Delete, confirmed (RW 0x81707F): the file goes and the page lists again. Only a file the page lists: nothing else is ever deleted here
func delete_replay(game: Node, path: String) -> void:
	if not replay_page(game).replays.any(func(r: Dictionary) -> bool: return r.path == path):
		printerr("GAME replay not deleted, the page does not list it: ", path)
		game._shell.save_load_refused(path.get_file().get_basename(), "the replay is not in the list")
		return
	var err := remove_file(path)
	print("GAME replay deleted '%s': %s" % [path.get_file(), error_string(err)])
	if err != OK: # the page keeps its list: a new one would enable it behind the refusal's box
		game._shell.save_load_refused(path.get_file().get_basename(), "the file could not be deleted: " + error_string(err))
		return
	game._shell.set_save_load(replay_page(game))


func remove_file(path: String) -> Error:
	return DirAccess.remove_absolute(path)


## SaveLoad.apt's Save on the replay page (RW 0x817D0E): the last replay is copied under the typed name (RW 0x77FDF0); the page shows how it went
func save_replay(game: Node, name: String) -> void:
	var error := copy_replay(last_replay_path(game), replay_dir().path_join(name + ".replay"))
	print("GAME replay saved as '%s': %s" % [name, "ok" if error.is_empty() else error])
	game._shell.save_load_saved(error.is_empty(), error)


## "" when `to` holds the recording `from`, else why not. The copy is written next to `to` first: a failed one leaves an older file of that name as it was.
static func copy_replay(from: String, to: String) -> String:
	if not FileAccess.file_exists(from):
		return "there is no recording of the last game: " + from.get_file()
	if from == to:
		return "" # the last replay's own name typed: the file is there already (retail opens it for writing over itself)
	var part := to + ".part"
	var err := DirAccess.copy_absolute(from, part)
	if err == OK:
		err = DirAccess.rename_absolute(part, to)
	if err != OK:
		if FileAccess.file_exists(part):
			DirAccess.remove_absolute(part)
		return "%s could not be written: %s" % [to.get_file(), error_string(err)]
	return ""


## A replay played back: prepared like a new game (the recorded lobby message), the load screen, then the game with the recording as its frame driver
func begin_replay(game: Node, path: String) -> void:
	print("GAME replay: ", path)
	if game._state == game.State.SCORE:
		game._score_continue()
		await game._step(game.LEVEL_MAIN_MENU_FRAMES)
	game._sync_simulation_profile() # lane UBER-1 (review): the identity a replay is checked against is the player's current option's
	var prep: Dictionary = game._world.prepare_replay(path)
	if not prep.ok:
		var reason := "\n".join(prep.errors)
		printerr("GAME replay refused: ", reason)
		# lane DEVPORT-7: a refused replay (also one given on the command line) is named on the replay list and the game stays up
		var name := path.get_file().get_basename()
		if not game._shell.save_load_refused(name, reason):
			game._open_replay_menu() # a command-line replay or the score screen did not start on the list
			if not game._shell.save_load_refused(name, reason):
				game._fail("could not display the replay refusal: " + reason)
		return
	game._last_local_slot = int(prep.get("local_slot", -1))
	game._state = game.State.LOADING
	game._game_kind = "replay"
	game._shell_leave_for_game() # lane CAMP-2
	var cards: Dictionary = game._shell.set_load_screen_from_game(prep.resolved)
	if cards.has("error"):
		game._fail("load screen: " + cards.error)
		return
	# lane MENU-1: a replay is game mode 3: GameLogic::getLoadScreen (RW 0x626A87) shows the picture screen with a random film still
	# (StillImage_Film01 .. 21, RW 0x626362), not the players' LoadScreen.apt
	var choice: Dictionary = game._shell.choose_load_screen({"game_mode": 3})
	if not String(choice.get("error", "")).is_empty():
		game._fail("load screen: " + String(choice.error))
		return
	var shown: Dictionary = game._shell.show_still_load_screen(String(choice.picture))
	if not shown.ok:
		game._fail("load screen: " + str(shown.error))
		return
	for i in 4:
		await game.get_tree().process_frame
	game._shell.auto_process = false
	var rep: Dictionary = game._world.start_replay({"progress": Callable(game, "_on_load_progress")})
	game._report = rep
	if not rep.ok:
		for e in rep.errors.slice(0, 20):
			print("  replay load error: ", e)
		game._fail("start_replay failed")
		return
	print("GAME replay loaded: %d frames, %d commands" % [rep.final_frame, rep.commands])
	game._replay_active = true
	game._enter_game(rep)
	if game._replay_speed != 1.0:
		game._world.set_time_scale(game._replay_speed)
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--caster-check="):
			var walk = load("res://tests/caster_transport_walk.gd").new()
			var failed: int = await walk.run(game, arg.trim_prefix("--caster-check="))
			game.get_tree().quit(0 if failed == 0 else 1)
		elif arg.begins_with("--caster-director-check="):
			var walk = load("res://tests/caster_director_walk.gd").new()
			var failed: int = await walk.run(game, arg.trim_prefix("--caster-director-check="))
			game.get_tree().quit(0 if failed == 0 else 1)
		elif arg.begins_with("--caster-overlay-check="):
			var walk = load("res://tests/caster_overlay_walk.gd").new()
			var failed: int = await walk.run(game, arg.trim_prefix("--caster-overlay-check="))
			game.get_tree().quit(0 if failed == 0 else 1)
		elif arg.begins_with("--caster-pip-check="):
			var walk = load("res://tests/caster_pip_walk.gd").new()
			var failed: int = await walk.run(game, arg.trim_prefix("--caster-pip-check="))
			game.get_tree().quit(0 if failed == 0 else 1)


## lane MP-2: RW 0x6290C7's message box after the first CRC mismatch of a game (type 4, GUI:DesyncTitle / GUI:DesyncText); the dump's path follows the text.
## The box is drawn by the presentation layer (the retail message box movie is not ported: S-1124); the game goes on.
func show_desync_box(game: Node, dumps: Array) -> void:
	var title: String = game._shell.fetch_text("GUI:DesyncTitle").text
	var text: String = game._shell.fetch_text("GUI:DesyncText").text
	if not dumps.is_empty():
		text += "\n\n" + str(dumps[0])
	print("GAME NET desync message: %s / %s" % [title, text])
	var layer := CanvasLayer.new()
	layer.layer = 95
	game.add_child(layer)
	var panel := PanelContainer.new()
	panel.anchor_left = 0.25
	panel.anchor_right = 0.75
	panel.anchor_top = 0.3
	panel.offset_bottom = 0
	layer.add_child(panel)
	var box := VBoxContainer.new()
	panel.add_child(box)
	var t := Label.new()
	t.set_meta("game_text", true) # lane CAMP-2
	t.text = title
	t.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	t.add_theme_font_size_override("font_size", 24)
	box.add_child(t)
	var body := Label.new()
	body.set_meta("game_text", true)
	body.text = text
	body.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	box.add_child(body)
	var ok := Button.new()
	ok.text = game._shell.fetch_text("GUI:Ok").text
	ok.pressed.connect(func(): layer.queue_free())
	box.add_child(ok)
	game._game_nodes.append(layer)
	if not game._net_shot_desync.is_empty():
		await game.get_tree().create_timer(1.0).timeout
		game.get_viewport().get_texture().get_image().save_png(game._net_shot_desync)
		print("GAME NET desync screenshot: ", game._net_shot_desync)
