extends RefCounted
## Scripted --auto, --campaign --play1, lobby-and-start, and post-run report drivers.
## Extracted from game.gd (Phase 2c-4); stateless (takes the game controller node as a parameter, never stored on self).


## lane SELPERF-1: --campaign=NAME --play1=<a,b,...>: the scenarios of scripts/play1_player.gd in the campaign mission once it plays (after
## --campaign-play1-wait=<s> seconds of its opening, default 20), then quit with their result (the owner's "in the campaign mission, when I select ...")
func run_campaign_play1(game: Node) -> void:
	var waited := 0
	while (game._state != game.State.PLAYING or game._hud == null) and game._state != game.State.FAILED and waited < 900:
		await game._step(30)
		waited += 1
	if game._state != game.State.PLAYING or game._hud == null:
		game._fail("campaign: the mission did not start playing")
		return
	var wait := 20.0
	for a in OS.get_cmdline_user_args():
		if a.begins_with("--campaign-play1-wait="):
			wait = float(a.substr(22))
	var t0 := Time.get_ticks_msec()
	while Time.get_ticks_msec() - t0 < int(wait * 1000.0):
		await game.get_tree().process_frame
	print("GAME campaign play1: %s, logic frame %d, %d objects" % [game._cli_campaign, game._world.get_frame(), game._world.get_object_count()])
	var script: GDScript = load(game._play_script)
	if script == null or not script.can_instantiate():
		game._fail("%s does not load" % game._play_script)
		return
	var player = script.new()
	await player.run(game, game._play1)
	game.get_tree().quit(0 if player.fail_count == 0 else 1)


func run_auto(game: Node) -> void:
	# main menu: wait for ShowMainMenu, open the solo nav and click Skirmish (real mouse events)
	await game._step(game.LEVEL_MAIN_MENU_FRAMES + 70)
	if game._cah_demo:
		await game._run_cah()
		return
	if game._wotr_flow:
		await game._run_wotr() # lane WOTR-1
		return
	if not await lobby_and_start(game):
		return
	await game._step(30)
	game._save_screenshot("game")
	if game._save_ui_test:
		await game._save_flow.run_ui_test() # lane SAVE-UI1
		return
	if not game._save_test.is_empty():
		var saved_ok: bool = await game._save_flow.run_test() # lane SAVE-2
		print("GAME SAVE RESULT: ", "ok" if saved_ok else "FAILED")
		game.get_tree().quit(0 if saved_ok else 1)
		return
	if game._qa:
		await game._run_qa()
		return
	if not game._gamemodes.is_empty():
		var g1: GDScript = load("res://scripts/gamemodes1_player.gd")
		if g1 == null or not g1.can_instantiate():
			game._fail("scripts/gamemodes1_player.gd does not load")
			return
		var pg = g1.new()
		await pg.run(game, game._gamemodes)
		game.get_tree().quit(0 if pg.fail_count == 0 else 1)
		return
	if game._rules_shot > 0:
		var r1: GDScript = load("res://scripts/rules1_player.gd")
		if r1 == null or not r1.can_instantiate():
			game._fail("scripts/rules1_player.gd does not load")
			return
		var pr = r1.new()
		await pr.run(game, "GondorBoromir")
		game.get_tree().quit(0 if pr.fail_count == 0 else 1)
		return
	if not game._hud5.is_empty():
		var h5: GDScript = load("res://scripts/hud5_player.gd")
		if h5 == null or not h5.can_instantiate():
			game._fail("scripts/hud5_player.gd does not load")
			return
		var p5 = h5.new()
		await p5.run(game, game._hud5)
		game.get_tree().quit(0 if p5.fail_count == 0 else 1)
		return
	if not game._hud6.is_empty():
		var h6: GDScript = load("res://scripts/hud6_player.gd")
		if h6 == null or not h6.can_instantiate():
			game._fail("scripts/hud6_player.gd does not load")
			return
		var p6 = h6.new()
		await p6.run(game, game._hud6)
		game.get_tree().quit(0 if p6.fail_count == 0 else 1)
		return
	if not game._pingwheel.is_empty():
		var pw: GDScript = load("res://scripts/ping_wheel_player.gd")
		if pw == null or not pw.can_instantiate():
			game._fail("scripts/ping_wheel_player.gd does not load")
			return
		var ppw = pw.new()
		await ppw.run(game, game._pingwheel)
		game.get_tree().quit(0 if ppw.fail_count == 0 else 1)
		return
	if game._uber1 > 0:
		var uscript: GDScript = load("res://scripts/uber1_player.gd")
		if uscript == null or not uscript.can_instantiate():
			game._fail("scripts/uber1_player.gd does not load")
			return
		var uplayer = uscript.new()
		await uplayer.run(game, game._uber1)
		game.get_tree().quit(0 if uplayer.fail_count == 0 else 1)
		return
	if not game._play1.is_empty():
		var script: GDScript = load(game._play_script)
		if script == null or not script.can_instantiate():
			game._fail("%s does not load" % game._play_script)
			return
		var player = script.new()
		await player.run(game, game._play1)
		if game._end:
			await game._run_end()
			return
		if game._quit_flow == "exit":
			# lane PLAY-1: the player leaves as one does: Esc, the quit menu's Exit and its confirmation, the score screen, Continue back to the menu
			await game._run_quit()
			return
		game.get_tree().quit(0 if player.fail_count == 0 else 1)
		return
	if game._warp > 0.0:
		# lane PERF-1: fast forward (the logic frames due run as fast as the worker allows), then measure the late game at normal speed
		var w0 := Time.get_ticks_msec()
		game._world.set_time_scale(game._warp_scale)
		while game._world.get_frame() < int(game._warp * 5.0):
			await game._step(30)
		game._world.set_time_scale(1.0)
		print("GAME warp: logic frame %d after %.1f s (x%.1f)" % [game._world.get_frame(), (Time.get_ticks_msec() - w0) / 1000.0, game._warp_scale])
		game._perf_times.clear()
		game._perf_deltas.clear()
		game._perf_parts.clear()
		game._perf_prev_us = 0
		game._perf_cpu0 = -1.0
	var t0 := Time.get_ticks_msec()
	while Time.get_ticks_msec() - t0 < int(game._advance * 1000.0):
		await game.get_tree().process_frame
	if not game._quit_flow.is_empty():
		await game._run_quit()
		return
	if game._opts2_game:
		var check2: Object = load("res://scripts/opts2_check.gd").new()
		var failed2: int = await check2.run_game(game, game._opts2_shots) # lane OPTS-2
		game.get_tree().quit(0 if failed2 == 0 else 1)
		return
	if game._onlineux1_game:
		var checkux: Object = load("res://scripts/onlineux1_check.gd").new()
		var failedux: int = await checkux.run(game) # lane ONLINEUX-1 r2
		game.get_tree().quit(0 if failedux == 0 else 1)
		return
	if game._opts6_game:
		var check6: Object = load("res://scripts/opts6_check.gd").new()
		var failed6: int = await check6.run_game(game, game._opts6_shots) # lane OPTS-6
		game.get_tree().quit(0 if failed6 == 0 else 1)
		return
	if game._shellfix1_game:
		var checksf: Object = load("res://scripts/shellfix1_check.gd").new()
		var failedsf: int = await checksf.run_game(game) # lane SHELLFIX-1
		game.get_tree().quit(0 if failedsf == 0 else 1)
		return
	if game._opts5_game:
		var check5: Object = load("res://scripts/opts5_check.gd").new()
		var failed5: int = await check5.run_game(game, game._opts5_shots) # lane OPTS-5
		game.get_tree().quit(0 if failed5 == 0 else 1)
		return
	if game._display_game:
		var check: Object = load("res://scripts/opts1_check.gd").new()
		var failed: int = await check.run_game(game, game._display_shots) # lane OPTS-1
		DirAccess.remove_absolute(game._display_path)
		game.get_tree().quit(0 if failed == 0 else 1)
		return
	if game._end:
		await game._run_end()
		return
	if game._replay_menu_test:
		await game._run_replay_menu_test()
		return
	_report(game)


## The scripted way from the main menu through the Skirmish lobby to a running game (real mouse events on the retail movies); false (and _fail) on a failure.
func lobby_and_start(game: Node) -> bool:
	var stack: PackedStringArray = game._shell.shell_stack()
	if stack.size() == 0 or stack[-1] != "Skirmish.apt":
		var menu_level: int = game._shell.shell_top_level()
		# BFME1's MainMenu.apt: the menu bar's Solo Play opens SoloPlayMenu, whose Skirmish starts the lobby (docs/BFME1.md). Its instance names
		# do not follow the buttons: the clip named "Skirmish" is the Campaign button (its init sets buttonName "$Campaign"), "Tutorial" is
		# Skirmish ... so the buttons are found by the label the movie gives them, as a player finds them
		var nav: String = game._bfme1_button(menu_level, "MainMenu", "$SoloPlay") if game._fs.is_bfme1() else "SoloPlayNav"
		var item := "SoloPlayNav.Skirmish"
		if not await game._click_button(menu_level, nav):
			game._fail("no %s button" % nav)
			return false
		await game._step(90)
		if game._fs.is_bfme1():
			item = game._bfme1_button(menu_level, "SoloPlayMenu", "$Skirmish")
		await game._wait_button_settled(menu_level, item) # BFME1's sub-menu slides in: a click before it stops lands on a neighbour
		if not await game._click_button(menu_level, item):
			game._fail("no Skirmish item")
			return false
		# the menu's close animation runs before its GameCode('Skirmish') (BFME1's is longer than RotWK's): up to 10 s
		for wait in 300:
			if game._shell.shell_stack().size() >= 2 and game._shell.shell_stack()[-1] == "Skirmish.apt":
				break
			await game._step(1)
		if game._shell.shell_stack()[-1] != "Skirmish.apt":
			print("GAME shell report: ", JSON.stringify(game._shell.get_shell_report()))
		await game._step(90)
	else:
		print("GAME the score screen's Continue left the Skirmish lobby up: ", str(stack))
		await game._step(30)
	if game._shell.shell_stack().size() < 2 or game._shell.shell_stack()[-1] != "Skirmish.apt":
		game._fail("Skirmish.apt is not on the shell stack: " + str(game._shell.shell_stack()))
		return false
	# the lobby: the profile popup, the map, the slots
	var slots: Array = [{"slot": 0, "faction": game._faction, "color": game._color}]
	if not game._cah_hero_id.is_empty():
		slots[0]["hero"] = game._cah_hero_id # lane CAH-1: the Hero combo
	for i in range(1, game._opponents + 1):
		slots.append({"slot": i, "state": game._ai})
	for i in range(mini(game._teams.size(), slots.size())): # lane QA-1: --teams
		slots[i]["team"] = int(game._teams[i])
	if game._play_script == "res://scripts/edainfactions1_player.gd":
		if slots.size() != 3:
			game._fail("Edain selector test needs exactly two AI opponents")
			return false
		slots[1]["faction"] = "FactionDwarves"
		slots[2]["faction"] = "FactionMen"
		var available: Dictionary = game._shell.lobby_state()
		var keys: PackedStringArray = available.get("map_keys", PackedStringArray())
		var counts: PackedInt32Array = available.get("map_players", PackedInt32Array())
		var choice_map := "maps/map mp fall back 4p/map mp fall back 4p.map"
		if game._map_key != game.DEFAULT_MAP and game._map_key != choice_map:
			game._fail("Edain selector test requires Fall Back 4P, not " + game._map_key)
			return false
		var row: int = keys.find(choice_map)
		if counts.size() != keys.size() or row < 0 or counts[row] < 3:
			game._fail("Edain selector test: the lobby does not offer Fall Back 4P for three players")
			return false
		game._map_key = choice_map
		print("EDAINFACTIONS1 selected lobby map: ", game._map_key)
	var spec := {
		"map": game._map_key,
		"slots": slots,
	}
	if not game._profile_made:
		game._profile_made = true
		spec["profile"] = "Gimli" # the first visit asks for a profile (the popup); the shell session keeps it for the second game (lane END-1)
	var applied: Dictionary = {}
	for attempt in 60:
		applied = game._shell.lobby_apply(spec)
		if applied.ok:
			break
		await game._step(10) # the lobby movie is still settling (the add-profile popup opens on its first updates)
	if not applied.ok:
		game._fail("lobby: " + str(applied.errors))
		return false
	await game._step(90)
	if game._start_spot >= 0:
		# lane HUD-5: slot 0 takes the start spot by a click (RW 0x845830), as the owner does in the lobby
		var spot: Dictionary = game._shell.lobby_gadget_rect("spot/%d" % game._start_spot)
		if not spot.found:
			game._fail("lobby: no start spot %d" % game._start_spot)
			return false
		var c := Vector2(spot.x + spot.w * 0.5, spot.y + spot.h * 0.5)
		game._mouse_event(c, false, false)
		await game._step(2)
		game._mouse_event(c, true, true)
		await game._step(2)
		game._mouse_event(c, false, true)
		await game._step(30)
		print("GAME lobby: slot 0 took start spot %d" % game._start_spot)
	if game._cah_demo:
		await game._step(150) # lane CAH-1: the Hero combo with the new hero, on screen for the video
	if game._rules_shot > 0:
		# lane RULES-1: the Rules tab as the player opens it, then the Legendary Heroes factor chosen through its combo
		if not await game._click_button(game._shell.shell_top_level(), "OpenPlay.MpMapAndSettings.TabButtons.RulesTab"):
			game._fail("no Rules tab button")
			return false
		await game._step(60)
		game._save_named("rules1-rules-tab")
		var chosen: Dictionary = game._shell.lobby_apply({"legendary_heroes": game._rules_shot})
		if not chosen.ok:
			game._fail("lobby: " + str(chosen.errors))
			return false
		await game._step(30)
		game._save_named("rules1-rules-tab-legendary")
	if game._cheat_lobby:
		# lane CHEAT-1: the Rules tab as the player opens it, then the Cheat Mode check box clicked like a player does
		if not await game._click_button(game._shell.shell_top_level(), "OpenPlay.MpMapAndSettings.TabButtons.RulesTab"):
			game._fail("no Rules tab button")
			return false
		await game._step(60)
		var box: Dictionary = game._shell.lobby_gadget_rect("cheat-mode")
		if not box.found:
			game._fail("lobby: no Cheat Mode check box on the Rules tab")
			return false
		var at := Vector2(box.x + minf(box.w, box.h) * 0.5, box.y + box.h * 0.5)
		game._mouse_event(at, false, false)
		await game._step(2)
		game._mouse_event(at, true, true)
		await game._step(2)
		game._mouse_event(at, false, true)
		await game._step(45)
		print("GAME lobby: Cheat Mode %s" % str(game._shell.lobby_state().get("cheat_mode")))
		game._save_named("cheat1-rules-tab")
	game._save_screenshot("lobby")
	var skirmish_level: int = game._shell.shell_top_level()
	# the Start button: RotWK's lobby (lobby.StartGame), the BFME2-style lobby (lobby.bottomNav.StartGame), BFME1's Skirmish.apt (bottomNav.StartGame)
	var start := ""
	for candidate in ["lobby.StartGame", "lobby.bottomNav.StartGame", "bottomNav.StartGame"]:
		if game._shell.find_button(skirmish_level, candidate).found:
			start = candidate
			break
	if start.is_empty() or not await game._click_button(skirmish_level, start):
		game._fail("no StartGame button")
		return false
	if game._gamemodes == "sandbox":
		# lane GAMEMODES-1: the one-team lobby as Start is pressed (RotWK's start check RW 0x8431B8 takes it as a sandbox; the skirmish owner shows no line for it)
		await game._step(4)
		game._save_named("gamemodes1-sandbox-lobby")
	# the game starts from _process (take_new_game); wait for it, play, report
	var waited := 0
	while game._state != game.State.PLAYING and game._state != game.State.FAILED and waited < 900:
		await game.get_tree().process_frame
		waited += 1
	if game._state != game.State.PLAYING:
		var rep: Dictionary = game._shell.get_shell_report()
		print("GAME shell report: ", JSON.stringify(rep))
		game._fail("the game did not start (state %d)" % game._state)
		return false
	return true


func _report(game: Node) -> void:
	var gs: Dictionary = game._world.get_stats()
	print("GAME ran %.1f s: logic frame %d, %d objects, hash %d" % [game._advance, gs.frame, gs.objects, game._world.get_state_hash()])
	var shell_report: Dictionary = game._shell.get_shell_report()
	print("GAME shell notes: ", JSON.stringify(shell_report.get("notes", {})))
	for e in shell_report.get("errors", []):
		print("  shell error: ", e)
	var errors: Array = game._report.get("errors", [])
	print("GAME load errors: %d, progress %s" % [errors.size(), str(game._load_log)])
	for e in errors.slice(0, 30):
		print("  load error: ", e)
	# the movies' own script errors (the lobby's and the HUD's callbacks that are other lanes') are reported above and are not the start's failures
	print("GAME shell script errors reported: %d" % shell_report.get("errors", []).size())
	print("GAME shell calls without a function (S-380, retail skips them): %d" % shell_report.get("calls_without_function", []).size())
	for c in shell_report.get("calls_without_function", []):
		print("  call without a function: ", c)
	# lane BUILD-5 r2: the placement ghost's and the cursors' problems are reported, never hidden
	if game._hud != null and game._hud.has_method("get_placement_ghost_state"):
		var gs2: Dictionary = game._hud.get_placement_ghost_state()
		print("GAME placement ghost errors: %d" % gs2.get("errors", []).size())
		for e in gs2.get("errors", []):
			print("  placement ghost error: ", e)
		print("GAME placement ghost notes (hide misses): ", JSON.stringify(gs2.get("notes", [])))
		var hr: Dictionary = game._hud.get_report()
		print("GAME cursor errors: %d" % hr.get("cursor_errors", []).size())
		for e in hr.get("cursor_errors", []):
			print("  cursor error: ", e)
	if game._check or game._auto:
		game.get_tree().quit(1 if errors.size() > 0 else 0)
