extends RefCounted
## lanes END-1 / END-2 / REPLAY-1: --end, --quit, and --replay-menu-test scripted post-game runners.
## Extracted from game.gd (Phase 2c-3); stateless (takes the game controller node as a parameter, never stored on self).


## --replay-menu-test: after recording, use actual mouse input through Main Menu → Replays → row → Load; verify the exact recording reaches its end.
func run_replay_menu_test(game: Node) -> void:
	var recorded: Dictionary = game._world.recording_status()
	print("GAME REPLAY recording: ", JSON.stringify(recorded))
	game._replay_menu_recorded_path = str(recorded.get("path", ""))
	if not recorded.get("active", false) or game._replay_menu_recorded_path.is_empty():
		game._fail("the replay menu test has no active recording")
		return
	game._exit_to_score_screen()
	await game._step(30)
	game._score_continue()
	await game._step(game.LEVEL_MAIN_MENU_FRAMES + 70)
	if not game._shell.shell_stack().is_empty() and game._shell.shell_stack()[-1] != "MainMenu.apt":
		if not await game._walk_back("replay-test"):
			game._fail("the replay menu test could not return to MainMenu.apt")
			return
		await game._step(120)
	if game._shell.shell_stack().is_empty() or game._shell.shell_stack()[-1] != "MainMenu.apt":
		game._fail("the replay menu test is not at MainMenu.apt")
		return
	var level: int = game._shell.shell_top_level()
	for button in ["MultiPlayNav", "MultiPlayNav.Replay"]:
		if not await game._click_button(level, button):
			game._fail("the replay menu test could not click " + button)
			return
		await game._step(90)
	if game._shell.shell_stack().is_empty() or game._shell.shell_stack()[-1] != "SaveLoad.apt":
		game._fail("the Replays menu did not open SaveLoad.apt")
		return
	var found := false
	var name: String = game._replay_menu_recorded_path.get_file().get_basename()
	for command in game._shell.gadget_draw_list():
		var root_name := str(command.get("root_name", ""))
		if command.kind == "text" and command.text == name and (root_name.ends_with("GameList") or root_name.ends_with("AutoSaveList")):
			var rect: Rect2 = command.rect
			# inside the row in stage units: a headless window is 64 x 64 pixels, three of them are more than a row
			var point: Vector2 = game._shell.window_to_stage(rect.position) + Vector2(3, 3)
			game._mouse_event(point, false, false)
			await game._step(2)
			game._mouse_event(point, true, true)
			await game._step(2)
			game._mouse_event(point, false, true)
			found = true
			break
	if not found:
		game._fail("the recorded replay row is not drawn: " + name)
		return
	await game._step(90)
	if not game._screens.is_empty():
		DirAccess.make_dir_recursive_absolute(game._screens)
		var shot: Image = game._capture_image("mp2-replay-menu.png")
		if shot != null:
			shot.save_png(game._screens.path_join("mp2-replay-menu.png"))
	if not await game._click_named_button("Load"):
		game._fail("the selected replay did not enable the Load button")
		return
	for attempt in 60:
		if game._replay_active or game._state == game.State.FAILED:
			return
		await game._step(60)
	game._fail("the replay menu Load click did not start playback")


## lane UI-2: --end-capture: the end screen's first five seconds, every rendered frame
func _capture_end_frames(game: Node) -> void:
	DirAccess.make_dir_recursive_absolute(game._end_capture)
	var start := Time.get_ticks_msec()
	var times := PackedStringArray()
	var frames: Array[Image] = []
	while Time.get_ticks_msec() - start < 5000:
		await RenderingServer.frame_post_draw
		var image: Image = game._capture_image("end capture frame")
		if image == null:
			break
		image.resize(image.get_width() / 2, image.get_height() / 2, Image.INTERPOLATE_BILINEAR) # half size in memory, written afterwards
		frames.append(image)
		times.append(str(Time.get_ticks_msec() - start))
	var n := frames.size()
	for i in n:
		frames[i].save_png("%s/f%04d.png" % [game._end_capture, i])
	var f := FileAccess.open(game._end_capture + "/times.txt", FileAccess.WRITE)
	f.store_string("\n".join(times))
	print("GAME END capture: %d frames in %s" % [n, game._end_capture])


## --end: the scripted end of a game (see the header)
func run_end(game: Node) -> void:
	var faction: String = game._faction.trim_prefix("Faction").to_lower()
	var eco: Dictionary = game._world.get_economy()
	var enemy := ""
	for p in eco.players:
		if p.playable and p.name != game._local_name:
			enemy = p.name
	if enemy.is_empty():
		game._fail("no enemy player")
		return
	var loser: String = game._local_name if game._end_lose else enemy
	var winner: String = enemy if game._end_lose else game._local_name
	print("GAME END: %s destroys %s" % [winner, loser])
	# everything of the loser but its fortress goes (a test hook), then the winner's fortress lands the last hit on it: the last structure falls
	var objs: Array = game._world.get_player_objects(loser)
	var fortress := -1
	for o in objs:
		if o.commandcenter:
			fortress = o.id
	var source := -1
	for o in game._world.get_player_objects(winner):
		if o.structure:
			source = o.id
			break
	var keep := ""
	for o in objs:
		if o.id == fortress:
			keep = o.template
	if fortress >= 0 and game._hud != null and game._hud.has_method("camera_look_at"):
		for o in objs:
			if o.id == fortress:
				game._hud.camera_look_at(Vector2(o.x, o.y))
	var k: Dictionary = game._world.debug_kill_player_objects(loser, keep)
	print("GAME END killed: ", k)
	await game._wait_seconds(3.0)
	# whatever the loser started in the meantime (a structure being built) goes too, so the fortress is the last structure that counts
	k = game._world.debug_kill_player_objects(loser, keep)
	print("GAME END killed: ", k)
	await game._wait_seconds(0.5)
	if fortress >= 0:
		var hit: Dictionary = game._world.debug_damage_object(fortress, 1.0e7, source)
		print("GAME END last hit: ", hit)
	# the end screen: shown by the script (victory) or at once (the local defeat)
	var waited := 0.0
	while waited < 20.0 and not game._world.get_end_game_state().get("shown", false):
		await game._wait_seconds(0.25)
		waited += 0.25
	var st: Dictionary = game._world.get_end_game_state()
	print("GAME END state: ", JSON.stringify(st))
	if not st.get("shown", false):
		print("GAME END victory report: ", JSON.stringify(game._world.get_victory_report()))
		print("GAME END loser objects: ", JSON.stringify(game._world.get_player_objects(loser)))
		game._fail("the end screen was not shown")
		return
	game._end_shown = true
	if not game._end_capture.is_empty():
		await _capture_end_frames(game)
	await game._wait_seconds(2.5)
	game._save_named("end1-%s-%s" % [faction, "defeat" if game._end_lose else "victory"])
	if game._end_esc:
		# Esc during the seven-second display: the end screen movie must go with the game (HideEndGame before the game is cleared)
		print("GAME END Esc while the end screen shows: ", JSON.stringify(game._world.get_end_game_state().get("showing", false)))
		# lane END-2: Esc opens the quit menu; its Exit and the confirmation leave the game (the end screen goes with it)
		await game._press_escape()
		await game._wait_seconds(3.0)
		if not await game._click_quit("ExitMission"):
			game._fail("no ExitMission button in the quit menu")
			return
		await game._wait_seconds(1.5)
		if not await game._click_quit("Yes"):
			game._fail("no confirmation of the Exit")
			return
		var w := 0.0
		while game._state != game.State.SCORE and w < 10.0:
			await game._wait_seconds(0.25)
			w += 0.25
		await game._wait_seconds(1.0)
		game._save_named("end1-%s-esc-score" % faction)
		print("GAME END after Esc: end screen still showing: %s" % str(game._world.get_end_game_state().get("showing", false)))
		await _finish_end_flow(game, faction)
		return
	# lane PLAY-1: the end-game timer (RW 0x602FFE, 25 logic frames after VICTORY / DEFEAT) leaves the game to the score screen by itself (RW 0x603533),
	# while the end screen still shows (updateEndGame hides it after 7 s of real time; leaving hides it first)
	waited = 0.0
	while waited < 20.0 and game._state != game.State.SCORE:
		await game._wait_seconds(0.25)
		waited += 0.25
	print("GAME END left by the end-game timer: %s after %.2f s" % [str(game._state == game.State.SCORE), waited])
	if game._state != game.State.SCORE:
		print("GAME END state: ", JSON.stringify(game._world.get_end_game_state()))
		game._fail("the end-game timer did not leave the game")
		return
	await _finish_end_flow(game, faction)


## the score screen onwards: the movie's buttons, Continue, the main menu and a second game
func _finish_end_flow(game: Node, faction: String, prefix := "end1") -> void:
	if game._state != game.State.SCORE:
		return
	await game._wait_seconds(4.0)
	game._save_named("%s-%s-score" % [prefix, faction])
	var sr: Dictionary = game._shell.get_shell_report()
	print("GAME END score screen notes: ", JSON.stringify(sr.get("notes", {})))
	# lane OWNERFIX-3: the score screen recorded the profile's battle honors (RW 0x9CE8F3): the stats file beside the run's Skirmish.ini
	if not game._scripted_skirmish_ini.is_empty():
		var sdir: String = game._scripted_skirmish_ini.get_base_dir()
		for f in DirAccess.get_files_at(sdir):
			if f.ends_with("RealTimeStats.ini"):
				print("GAME END honors file %s: %s" % [f, FileAccess.get_file_as_string(sdir.path_join(f)).strip_edges().replace("\n", " | ")])
	print("GAME END score screen errors: ", JSON.stringify(sr.get("errors", [])))
	var lvl: int = game._shell.shell_top_level()
	print("GAME END graph: ", JSON.stringify(game._shell.get_timeline_graph("", game._graph_path).get("axis", {})), " at ", game._graph_path)
	# Skip ends the reveal (then Continue takes its place); the other tabs of the timeline are the movie's own buttons
	if game._shell.find_button(lvl, "Main.MainButtons.Skip").found:
		await game._click_button(lvl, "Main.MainButtons.Skip")
		await game._wait_seconds(2.0)
	for tab in ["Units", "Structures", "Resources", "FinalScore"]:
		if game._shell.find_button(lvl, "Main.TabButtons." + tab).found:
			# the tab bar shows the other tabs once the reveal is over (the movie hides the current one); a slow machine needs a moment more
			for attempt in 4:
				var w := 0.0
				while w < 6.0 and not game._shell.find_button(lvl, "Main.TabButtons." + tab).get("hit", "").ends_with("TabButtons.%s.Button" % tab) and game._shell.get_member(lvl, game._graph_path, "_graphMode").get("value", "") != tab:
					await game._wait_seconds(0.25)
					w += 0.25
				await game._click_button(lvl, "Main.TabButtons." + tab)
				await game._wait_seconds(2.0)
				if game._shell.get_member(lvl, game._graph_path, "_graphMode").get("value", "") == tab:
					break
			print("GAME END tab %s: graph mode %s (member %s)" % [tab, game._shell.get_timeline_graph("", game._graph_path).get("mode", ""), JSON.stringify(game._shell.get_member(lvl, game._graph_path, "_graphMode"))])
			game._save_named("%s-%s-score-%s" % [prefix, faction, tab.to_lower()])
	# More opens the statistics page; its Continue leaves (AptTimeLine::OnButtonContinue)
	if game._shell.find_button(lvl, "Main.MainButtons.More").found:
		await game._click_button(lvl, "Main.MainButtons.More")
		await game._wait_seconds(2.5)
		# lane END-2: the statistics page lists the rows of RW 0x9CDEC1 in the StatsList gadget
		var stats: Dictionary = game._shell.get_timeline_stats()
		var listed: Array = stats.get("listed", [])
		print("GAME END stats: shown %s, fills %d, columns %d, %d listed rows" % [str(stats.get("shown", [])), stats.get("fills", 0), stats.get("columns", 0), listed.size()])
		print("GAME END stats list: size %s, column widths %s, row heights %s, length %s, display height %s" % [str(stats.get("size")), str(stats.get("column_widths")),
			str(stats.get("row_heights", []).slice(0, 8)), str(stats.get("list_length")), str(stats.get("display_height"))])
		for row in listed.slice(0, 12):
			var cells := []
			for c in row:
				cells.append("%s#%08x" % [c.text, c.color])
			print("GAME END stats row: ", " | ".join(cells))
		game._save_named("%s-%s-score-stats" % [prefix, faction])
	var clicked := false
	for attempt in 6:
		if await game._click_button(lvl, "Main.MainButtons.Continue"):
			clicked = true
		await game._wait_seconds(1.5)
		if game._state != game.State.SCORE:
			break
	if not clicked:
		game._fail("no Continue button on the score screen")
		return
	var w := 0.0
	while game._state != game.State.MENU and w < 10.0:
		await game._wait_seconds(0.25)
		w += 0.25
	if game._state != game.State.MENU:
		game._fail("Continue did not return to the menu")
		return
	await game._step(game.LEVEL_MAIN_MENU_FRAMES + 70)
	print("GAME END Continue showed: ", str(game._shell.shell_stack()))
	game._save_named("%s-menu" % prefix)
	# the second game: the same scripted path through the lobby
	if not await game._auto_lobby_and_start():
		return
	await game._wait_seconds(3.0)
	var gs: Dictionary = game._world.get_stats()
	game._second_game_ok = gs.frame > 5
	print("GAME END second game: logic frame %d, %d objects, games started %d" % [gs.frame, gs.objects, game._games_started])
	print("GAME END RESULT: end screen %s, score screen %s, continue %s, second game %s" % [str(game._end_shown), str(not game._score_report.is_empty()),
		str(game._continue_pressed), str(game._second_game_ok)])
	game.get_tree().quit(0 if (game._second_game_ok and game._continue_pressed and game._games_started == 2) else 1)


## --quit: Esc opens the quit menu over the skirmish (paused), Resume closes it, Esc again, Exit and its confirmation leave the game to the score screen, whose
## statistics page and tabs are used, then Continue returns to the Skirmish lobby and a second game starts. --quit-restart: Restart and its confirmation
## start the same game again.
func run_quit(game: Node) -> void:
	var faction: String = game._faction.trim_prefix("Faction").to_lower()
	var frame0: int = game._world.get_stats().frame
	await game._press_escape()
	await game._wait_seconds(25.0)
	var st: Dictionary = game._shell.quit_menu({"kind": "state"})
	var paused: bool = game._world.is_paused()
	await game._wait_seconds(0.5)
	var frame_paused: int = game._world.get_stats().frame
	print("GAME QUIT opened: %s, paused %s, frame %d -> %d" % [JSON.stringify(st), str(paused), frame0, frame_paused])
	game._save_named("end2-quitmenu")
	var ok: bool = st.get("open", false) and paused and st.get("initialized", 0) >= 1
	if game._quit_flow == "restart":
		var seed: int = game._last_new_game.get("seed", -1)
		ok = ok and await game._click_quit("Restart")
		await game._wait_seconds(2.0)
		game._save_named("end2-quitmenu-restart-confirm")
		ok = ok and await game._click_quit("Yes")
		var w := 0.0
		while (game._games_started < 2 or game._state != game.State.PLAYING) and w < 60.0:
			await game._wait_seconds(0.5)
			w += 0.5
		await game._wait_seconds(2.0)
		var gs: Dictionary = game._world.get_stats()
		print("GAME QUIT RESULT restart: requests %s, games started %d, same seed %s, frame %d" % [str(game._quit_log), game._games_started, str(game._last_new_game.get("seed", -2) == seed), gs.frame])
		ok = ok and game._games_started == 2 and game._last_new_game.get("seed", -2) == seed and gs.frame > 3 and game._quit_log.has("QuitMenuRestart")
		print("GAME QUIT RESULT: ", "ok" if ok else "FAILED")
		game.get_tree().quit(0 if ok else 1)
		return
	# Resume
	ok = ok and await game._click_quit("Resume")
	await game._wait_seconds(1.5)
	var after_resume: Dictionary = game._shell.quit_menu({"kind": "state"})
	var f1: int = game._world.get_stats().frame
	await game._wait_seconds(1.0)
	var resumed: bool = not after_resume.get("open", true) and not game._world.is_paused() and game._world.get_stats().frame > f1
	print("GAME QUIT resumed: %s (frame %d -> %d)" % [str(resumed), f1, game._world.get_stats().frame])
	ok = ok and resumed
	# Esc, Exit, the confirmation
	await game._press_escape()
	await game._wait_seconds(4.0)
	ok = ok and await game._click_quit("ExitMission")
	await game._wait_seconds(2.0)
	game._save_named("end2-quitmenu-exit-confirm")
	ok = ok and await game._click_quit("Yes")
	var waited := 0.0
	while game._state != game.State.SCORE and waited < 20.0:
		await game._wait_seconds(0.25)
		waited += 0.25
	print("GAME QUIT exit: state %d, requests %s" % [game._state, str(game._quit_log)])
	ok = ok and game._state == game.State.SCORE and game._quit_log.has("QuitMenuExit") and game._quit_log.has("QuitMenuReturn")
	print("GAME QUIT RESULT exit: ", "ok" if ok else "FAILED")
	if not ok:
		game.get_tree().quit(1)
		return
	await _finish_end_flow(game, faction, "end2")


## --net-end (lanes END-1 / END-2): at --net-frames the joiner surrenders through the quit menu (Esc, Forfeit, its confirmation: MSG_SELF_DESTRUCT(false) on
## the lockstep), both peers see the end (the joiner's defeat, the host's victory), leave by the end-game timer (lane PLAY-1) to the score screen (type 3), and its
## Continue opens the LAN lobby again: the host hosts, the joiner joins, and a second LAN game starts and runs 20 frames
func run_net_end_flow(game: Node, desyncs: int) -> void:
	var ok := desyncs == 0
	var surrender: bool = not game._net_join.is_empty()
	if surrender:
		await game._press_escape()
		await game._wait_seconds(4.0)
		var st: Dictionary = game._shell.quit_menu({"kind": "state"})
		print("GAME NET END quit menu: ", JSON.stringify(st))
		game._save_named("end2-lan-quitmenu")
		ok = ok and st.get("popup_type", "") == "Forfeit" and str(st.get("disabled", [])) == str(["Save", "Load"])
		ok = ok and await game._click_quit("Restart")
		await game._wait_seconds(2.0)
		game._save_named("end2-lan-surrender-confirm")
		ok = ok and await game._click_quit("Yes")
	var waited := 0.0
	while waited < 40.0 and not game._world.get_end_game_state().get("shown", false):
		await game._wait_seconds(0.25)
		waited += 0.25
	var es: Dictionary = game._world.get_end_game_state()
	print("GAME NET END end screen: shown %s, victory %s, surrendered %s" % [str(es.get("shown", false)), str(es.get("victory_screen", false)), str(surrender)])
	ok = ok and es.get("shown", false) and es.get("victory_screen", false) == (not surrender)
	await game._wait_seconds(2.0)
	game._save_named("end2-lan-%s" % ("defeat" if surrender else "victory"))
	# lane PLAY-1: the end-game timer (RW 0x602FFE, 25 logic frames after the local side's VICTORY / DEFEAT) leaves the game to the score screen
	# (MSG_CLEAR_GAME_DATA, RW 0x603533): no quit menu is needed
	waited = 0.0
	while game._state != game.State.SCORE and waited < 30.0:
		await game._wait_seconds(0.25)
		waited += 0.25
	print("GAME END left by the end-game timer: %s after %.2f s" % [str(game._state == game.State.SCORE), waited])
	var sd: Dictionary = game._score_report.get("score_screen", {})
	var entries: Array = sd.get("entries", [])
	var local_result: int = entries[0].get("result", -1) if entries.size() > 0 else -1
	print("GAME NET END score screen type %d, entries %d, local result %d, net state '%s'" % [sd.get("type", -1), entries.size(), local_result, game._net_state])
	ok = ok and sd.get("type", -1) == 3 and game._state == game.State.SCORE and local_result == (1 if surrender else 0)
	await game._wait_seconds(2.0)
	game._score_continue() # the LAN lobby again
	waited = 0.0
	while waited < 90.0 and not (game._state == game.State.PLAYING and game._world.net_status().get("frame", 0) >= 20):
		await game._wait_seconds(0.25)
		waited += 0.25
	var ns: Dictionary = game._world.net_status()
	print("GAME NET END next game: local slot %d, net active %s, logic frame %d, games started %d, desyncs %d" % [game._last_local_slot, str(ns.get("active", false)),
		ns.get("frame", 0), game._games_started, ns.get("desyncs", []).size()])
	ok = ok and game._games_started == 2 and ns.get("active", false) and ns.get("frame", 0) >= 20 and ns.get("desyncs", []).size() == 0
	print("GAME NET END RESULT: %s" % ("ok" if ok else "FAILED"))
	game._world.net_finish()
	game.get_tree().quit(0 if ok else 1)
