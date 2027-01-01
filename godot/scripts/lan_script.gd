extends RefCounted
## lane MP-2 / WOTR2 milestone 8: LAN lobby script (--lan=host|join), LAN/online War of the Ring resume & load flows, and scripted LAN war driver.
## Extracted from game.gd (Phase 2c-4); takes the game controller node as a parameter (never stored on self, avoiding RefCounted cycles).
## Note: game._lan_phase remains on game.gd because godot/tests/uberjoin1_lan_test.gd reads game._lan_phase directly.

var _online_checked_room := ""
var _online_checked_save := ""
var _online_checked_ms := 0
var _lan_wait := 0
var _lan_shot_done := false
var _lan_start_ms := -1
var _lan_presses := 0 # the refusal watcher's Start presses (it fails after four: two minutes)
var _lan_press_ms := 0 # the host's last Start press (a resumed war's retry waits out the countdown and the starting box in wall time)
var _lan_wotr_page := false
var _lan_wotr_resume_set := false
var _lan_wotr_save_asked := false
var _lan_wotr_setup_tries := 0
var _lan_wotr_join_tries := 0
var _lan_wotr_region_set := false


## WOTR2 milestone 8 (step 2b): --lan=host|join --lan-wotr: the war's turns over the LAN: each turn the scripted orders and END PHASE (or the phase timer),
## battles of this player auto-resolved; --lan-wotr-crash-turn=K dies in turn K's orders phase (the others drop it). Prints "GAME WOTR NET RESULT ok"
## after --wotr-turns turns (the process test compares every survivor's "GAME WOTR NET turn" lines)
func run_lan_wotr(game: Node) -> void:
	var start_turn: int = int(game._wotr.state.turn)
	var ended_turn := -1
	var end_sent_ms := -1
	var voted := {}
	var waited := 0.0
	var battle_seen := false
	while (game._wotr.active or game._wotr.in_battle()) and not bool(game._wotr.state.get("finished", false)) and int(game._wotr.state.turn) < start_turn + game._wotr_turns:
		if game._wotr.in_battle():
			# WOTR2 milestone 8 (step 3): a real-time battle over the LAN; --lan-wotr-rts: the host forfeits it through the quit menu (retail's 0x448)
			if not battle_seen:
				battle_seen = true
				print("GAME WOTR NET in a real-time battle")
				if game._lan_wotr_rts and (game._lan_mode == "host" or game._online_walk == "warhost"):
					await game._wait_seconds(20.0)
					await game._press_escape()
					await game._wait_seconds(3.0)
					var forfeit: bool = await game._click_quit("ExitMission" if game._lan_wotr_rts_exit else "Restart")
					await game._wait_seconds(2.0)
					var yes: bool = await game._click_quit("Yes")
					print("GAME WOTR NET %s: %s %s" % ["exit" if game._lan_wotr_rts_exit else "forfeit", str(forfeit), str(yes)])
			await game._wait_seconds(1.0)
			waited += 1.0
			if waited > 900.0:
				game._fail("LAN War of the Ring: the battle did not end in 15 minutes")
				return
			continue
		if battle_seen and game._wotr.active:
			battle_seen = false
		var turn: int = int(game._wotr.state.turn)
		var me: Dictionary = game._wotr.state.players[game._wotr.local_player]
		# the notices (a defeated player, a hero killed) and the battle statistics are modal: closed with their own buttons, as the single player run does
		await game._wotr_dismiss_dialogs()
		if bool(me.defeated):
			pass # a defeated player's peer only watches (the lockstep runs on)
		elif int(game._wotr.state.phase) == 0 and ended_turn != turn and turn == game._lan_wotr_save_turn and (game._lan_mode == "host" or game._online_walk == "warhost") and not _lan_wotr_save_asked:
			# WOTR2 milestone 8 (step 4): the quit menu's Save on the map asks the others (the scripted ones say Yes, then everyone votes to leave for now)
			_lan_wotr_save_asked = true
			game._wotr.ask_lan_save("lanwar")
			await game._wait_seconds(1.0)
			continue
		elif int(game._wotr.state.phase) == 0 and ended_turn != turn:
			game._wotr.scripted_orders(game._lan_wotr_rts) # --lan-wotr-rts: march on the other human (its battle is fought in real time)
			await game._wait_seconds(1.0)
			if turn == game._lan_wotr_crash_turn:
				print("GAME WOTR NET crash: turn %d (the process is killed)" % turn)
				OS.kill(OS.get_process_id())
				return
			if turn == game._lan_wotr_stall_turn:
				print("GAME WOTR NET stall: turn %d (the process hangs %d s)" % [turn, game._lan_wotr_stall_seconds])
				OS.delay_msec(game._lan_wotr_stall_seconds * 1000) # nothing runs: no frame, no datagram (the others' disconnect path drops this client)
				game._lan_wotr_stall_turn = -2 # the stall happened: the client must now leave by itself (wotr.gd _net_tick)
				ended_turn = turn
				continue
			ended_turn = turn
			end_sent_ms = -1
		if not bool(me.defeated) and int(game._wotr.state.phase) == 0 and ended_turn == turn and not bool(me.get("ended_turn", false)) \
				and (end_sent_ms < 0 or Time.get_ticks_msec() - end_sent_ms > 3000):
			game._wotr.end_turn() # END PHASE (refused by the client while a notice is up: sent again until the lockstep ran it)
			end_sent_ms = Time.get_ticks_msec()
		var pending: int = int(game._wotr.state.get("pending_battle", -1))
		if pending >= 0 and not voted.has([turn, pending]) and game._wotr._in_battle(game._wotr.state.battles[pending]):
			voted[[turn, pending]] = true
			var rts: bool = game._lan_wotr_rts and (game._lan_wotr_rts_battles < 0 or game._lan_wotr_rts_battles > 0)
			if rts and game._lan_wotr_rts_battles > 0:
				game._lan_wotr_rts_battles -= 1
			print("GAME WOTR NET vote for battle %d in turn %d: %s" % [pending, turn, "real time" if rts else "auto-resolve"])
			game._wotr.choose_battle(rts) # --lan-wotr-rts: the real-time vote (fought only when every human of the war is in the battle)
		if int(game._wotr.state.phase) == 4:
			await game._wotr_resolve_retreats()
		if game._lan_wotr_stall_turn == -2 and int(waited * 2) % 6 == 0:
			# S-1341: what the resumed client's network knows after its stall (dropped slots, quit, protocol errors), every 3 s
			var sn: Dictionary = game._wotr.lw.net_status()
			print("GAME WOTR NET after the stall: frame %d, quit %s (%s), dropped %s, errors %s" % [int(sn.get("frame", -1)), str(sn.get("quit_requested", false)),
				str(sn.get("quit_reason", "")), str(sn.get("dropped", [])), str(sn.get("errors", []))])
		await game._wait_seconds(0.5)
		waited += 0.5
		if waited > 600.0:
			game._fail("LAN War of the Ring: turn %d phase %s did not end in 10 minutes" % [turn, str(game._wotr.state.phase_name)])
			return
	if game._lan_wotr_save_turn >= 0 or not game._lan_wotr_resume.is_empty():
		# WOTR2 milestone 8 (step 4): the LAN war's save on every peer (each its own copy, one MD5 and state hash) and the unanimous leave
		var saves: Array = game._wotr.net_saves
		var ok_save: bool = saves.size() >= 1 and not game._wotr.net_war_ended.is_empty()
		print("GAME WOTR NET SAVE RESULT %s: saves %s, war ended: %s" % ["ok" if ok_save or not game._lan_wotr_resume.is_empty() else "FAILED", JSON.stringify(saves), game._wotr.net_war_ended])
		if game._online_walk != "" and game._lan_wotr_save_turn >= 0 and game._state == game.State.SCORE:
			# The player presses Continue after agreeing to save. It marks the old relay game left before a later session hosts the saved war.
			await game._score_continue()
			if not await game._online_wait("the online staging room after saving", func(st):
					return not st.get("in_game", false) and not st.get("busy", false) and st.get("page", "") == "OnlineStrategic", 45):
				game.get_tree().quit(1)
				return
		game.get_tree().quit(0 if ok_save or not game._lan_wotr_resume.is_empty() else 1)
		return
	if not game._wotr.net_war_ended.is_empty():
		# Sol review wotr2m8s3: a player left a battle: the war ended for every peer (no result applied); Continue shows the original lobby again.
		var lobby_again: bool = game._start_stack.has("LanLobby.apt") or game._start_stack.has("OnlineShell.apt")
		var detached: bool = not bool(game._wotr.lw.net_status().get("network", true))
		var war_ok: bool = lobby_again and detached and game._net_state.is_empty()
		if game._online_walk != "" and war_ok:
			await game._score_continue()
			war_ok = await game._online_wait("the online strategic page after the battle ended", func(st):
				return not st.get("in_game", false) and not st.get("busy", false) and st.get("page", "") == "OnlineStrategic", 45)
		print("GAME WOTR NET WAR END RESULT %s: %s, detached %s, Continue shows %s" % ["ok" if war_ok else "FAILED", game._wotr.net_war_ended, str(detached), str(game._start_stack)])
		game.get_tree().quit(0 if war_ok else 1)
		return
	if game._lan_wotr_stall_turn == -2:
		# Sol review wotr2m8s2b2: the stalled client left by itself; its score screen's Continue shows the LAN lobby again (Shell::pop RW 0x75DB34)
		var left: bool = not game._wotr.active
		var lobby_again: bool = game._start_stack.has("LanLobby.apt") or game._start_stack.has("OnlineShell.apt") # WOTR2 S-4075: online, the online screens
		print("GAME WOTR NET STALL RESULT %s: left by itself %s, Continue shows %s" % ["ok" if left and lobby_again else "FAILED", str(left), str(game._start_stack)])
		game.get_tree().quit(0 if left and lobby_again else 1)
		return
	var ns: Dictionary = game._wotr.lw.net_status()
	var ok: bool = int(ns.get("desyncs", 0)) == 0
	print("GAME WOTR NET RESULT %s: turn %d, frame %d, desyncs %d %s, dropped %s, defeated %s" % ["ok" if ok else "FAILED", int(game._wotr.state.turn),
		int(ns.get("frame", -1)), int(ns.get("desyncs", 0)), str(ns.get("desync", "")), str(ns.get("dropped", [])),
		str(game._wotr.state.players.map(func(p): return bool(p.defeated)))])
	ok = ok and await _wotr_after_checks(game)
	game.get_tree().quit(0 if ok else 1)


## Sol review wotr2m8s2b's regressions, on the running LAN war and after it: a direct Save refused in the war (WOTR2 step 4: it goes through the other players' agreement), Load refused (RotWK RW 0x921F83); leaving
## detaches the session and ends the network game (the next skirmish is not a network game); a single player war on the same LivingWorldGame runs its
## orders at once and advances
func _wotr_after_checks(game: Node) -> bool:
	var campaign := str(game._wotr.lobby_message.get("living_world_campaign", ""))
	var factions := [str(game._wotr.state.players[0].faction), str(game._wotr.state.players[game._wotr.state.players.size() - 1].faction)]
	var saved: Dictionary = game._wotr.save_map("user://lan_war_refused.sav", "refused")
	var state_saved: Dictionary = game._wotr.lw.save_state()
	var loaded: String = game._wotr.begin_from_save({})
	var lw_loaded: Dictionary = game._wotr.lw.load_state(PackedByteArray(), 0, 0, false)
	var save_refused: bool = not bool(saved.get("ok", true)) and str(saved.get("error", "")).contains("the other players agree") and not bool(state_saved.get("ok", true)) \
		and loaded.contains("cannot load") and not bool(lw_loaded.get("ok", true)) and str(lw_loaded.get("error", "")).contains("cannot load")
	print("GAME WOTR NET AFTER save/load in the war: save %s / %s, load %s / %s" % [str(saved), str(state_saved.get("error", "")), loaded, str(lw_loaded.get("error", ""))])
	var lw = game._wotr.lw
	game._wotr.leave_to_shell()
	await game._wait_seconds(1.0)
	var detached: bool = not bool(lw.net_status().get("network", true))
	var poll: Dictionary = game._world.net_poll()
	var not_network: bool = game._net_state.is_empty() and str(poll.get("state", "")) != "started"
	print("GAME WOTR NET AFTER leaving: session detached %s, _net_state '%s', net_poll %s" % [str(detached), game._net_state, str(poll.get("state", ""))])
	var setup := {"campaign": campaign, "seed": 5, "slots": [{"name": "Solo", "faction": factions[0], "human": true, "ai": 0, "team": 0, "start_region": ""},
		{"name": "Computer", "faction": factions[1], "human": false, "ai": 3, "team": 1, "start_region": ""}]}
	var started: Dictionary = lw.start(setup)
	var order: Dictionary = lw.end_turn(0)
	lw.update()
	var sp_state: Dictionary = lw.get_strategic_state()
	var sp_ok: bool = bool(started.get("ok", false)) and bool(order.get("ok", false)) and not order.has("queued") \
		and (int(sp_state.turn) == 2 or int(sp_state.phase) != 0)
	print("GAME WOTR NET AFTER single player war on the same world: start %s, END PHASE %s, turn %d phase %d" % [str(started), str(order), int(sp_state.turn), int(sp_state.phase)])
	var all_ok := save_refused and detached and not_network and sp_ok
	print("GAME WOTR NET AFTER %s: save/load refused %s, detached %s, not a network game %s, single player war %s" % ["ok" if all_ok else "FAILED",
		str(save_refused), str(detached), str(not_network), str(sp_ok)])
	return all_ok


## --lan=host|join: the lobby driven through the movie's own commands and gadget messages
func _save_shot(game: Node, name: String) -> void:
	DirAccess.make_dir_recursive_absolute(game._lan_shots)
	var size: Vector2 = game.get_viewport().get_visible_rect().size
	var path: String = game._lan_shots.path_join("%s-%dx%d.png" % [name, int(size.x), int(size.y)])
	print("GAME LAN shot %s -> %s" % [name, error_string(game.get_viewport().get_texture().get_image().save_png(path))])


func script_tick(game: Node) -> void:
	_lan_wait += 1
	var st: Dictionary = game._world.lan_status()
	var stack: PackedStringArray = game._shell.shell_stack()
	var top: String = stack[stack.size() - 1] if stack.size() > 0 else ""
	if game._lan_phase == 0:
		if _lan_wait > 30:
			print("GAME LAN script: the main menu's LAN")
			game._shell.shell_fscommand("AptMainMenu::LAN", "")
			game._lan_phase = 1
			_lan_wait = 0
	elif game._lan_phase == 1:
		if top == "LanLobby.apt" and game._lan_wotr and not _lan_wotr_page and _lan_wait > 60:
			# WOTR2 milestone 8: the LAN menu's War of the Ring button (LanLobby.apt's SelectStrategic: _root.LoadScreen("LanStrategic") loads
			# LanStrategic.swf and sends AptLanLobby::OnLoadScreen, RW 0x846FB0), clicked as a player does
			_lan_wotr_page = true # before the await: this tick runs again next frame
			_lan_wait = 0
			var level: int = game._shell.shell_top_level()
			var target := ""
			for b in game._shell.list_buttons(level):
				if b.hittable and str(b.path).to_lower().contains("strategic"):
					target = str(b.path)
					break
			if target.is_empty():
				print("GAME LAN buttons: ", JSON.stringify(game._shell.list_buttons(level)))
				game._fail("LAN script: no War of the Ring button on the LAN page")
				return
			print("GAME LAN script: the War of the Ring page (%s)" % target)
			await game._click_button(level, target)
		elif top == "LanLobby.apt" and _lan_wait > 60 and (_lan_wotr_page or not game._lan_wotr):
			if game._lan_mode == "host":
				print("GAME LAN script: Create Game")
				game._shell.shell_fscommand("AptLanLobby::OnCreateGameBttn", "")
				game._lan_phase = 2
				_lan_wait = 0
			elif int(st.get("games", 0)) > 0:
				print("GAME LAN script: Join of the first game")
				game._lan_phase = 2 # before any await: this tick runs again next frame
				_lan_wait = 0
				if not game._lan_shots.is_empty():
					await _save_shot(game, "lan-list") # lane UBERJOIN-1: the list with the game's mode tag
				var j: Dictionary = game._shell.lobby_apply({"join_row": 0})
				if not j.ok:
					printerr("GAME LAN join: ", j.errors)
				if not game._lan_shots.is_empty():
					await game._step(60)
					await _save_shot(game, "lan-mode-box") # the game's Yes / No box when the game is in the other mode
					print("GAME LAN script: the mode box's Yes -> ", JSON.stringify(game._shell.lobby_apply({"box": "Yes"})))
				game._lan_phase = 2
				_lan_wait = 0
	elif game._lan_phase == 2:
		if st.get("in_game", false) and _lan_wait > 30:
			var slots: Array = []
			if not game._faction.is_empty():
				slots.append({"slot": int(st.slot), "faction": game._faction})
			var spec := {"slots": slots}
			if game._lan_mode == "host" and game._lan_wotr:
				spec["scenario"] = game._wotr_scenario # WOTR2 milestone 8: the scenario list in place of the maps
				for i in range(game._lan_ai):
					slots.append({"slot": game._lan_players + i, "state": 3})
			elif game._lan_mode == "host":
				spec["map"] = game._map_key
				for i in range(game._lan_ai):
					slots.append({"slot": game._lan_players + i, "state": 3})
			var a: Dictionary = game._shell.lobby_apply(spec)
			print("GAME LAN script: the setup ", JSON.stringify(spec), " -> ", a.ok, " ", a.errors)
			if not a.ok and game._lan_wotr:
				# WOTR2 milestone 8: the War of the Ring setup's gadgets come with LanStrategic.swf's frames: tried again (every half second) until they are
				_lan_wotr_setup_tries += 1
				if _lan_wotr_setup_tries > 60:
					game._fail("LAN script: the War of the Ring setup was never applied: " + str(a.errors))
				_lan_wait = 0
				return
			game._lan_phase = 3
			_lan_wait = 0
		elif _lan_wait > 600 and game._lan_wotr and game._lan_mode == "join" and _lan_wotr_join_tries < 3:
			# WOTR2 milestone 8: a join that got no answer (the host was still setting the game up): the list's Join again
			_lan_wotr_join_tries += 1
			print("GAME LAN script: no game after 10 s, joining again (%d)" % _lan_wotr_join_tries)
			game._lan_phase = 1
			_lan_wait = 0
		elif _lan_wait > 600:
			game._fail("LAN script: no game after 10 s: " + str(st))
	elif game._lan_phase == 3:
		if game._lan_wotr and not _lan_wotr_region_set and st.get("in_game", false) and _lan_wait > 30:
			# WOTR2 milestone 8: this player's start region (a joiner once the host's scenario arrived: it is refused before)
			# --lan-wotr-region=N: the N-th region the preview offers as a start (AllowsStartInRegion RW 0x97572C)
			var setup: Dictionary = game._shell.strategic_setup({"kind": "state"})
			var offered: Array = []
			var selectable: Array = setup.get("selectable", [])
			for i in range(selectable.size()):
				if bool(selectable[i]):
					offered.append(i)
			if game._lan_wotr_region < 0 or game._lan_wotr_region >= offered.size():
				print("GAME LAN script: start region %d of %d offered (waiting)" % [game._lan_wotr_region, offered.size()])
				_lan_wait = 0
				return
			var region: int = int(offered[game._lan_wotr_region])
			var picks: Array = [{"slot": int(st.slot), "start_region": region}]
			if game._lan_mode == "host":
				for i in range(game._lan_ai):
					# the host's AI slots (after the players) take the next offered regions after the last player's (GUI:NeedStartSpots: none without)
					var ai_region: int = int(offered[(game._lan_players + i) % offered.size()])
					picks.append({"slot": game._lan_players + i, "start_region": ai_region})
			var pick: Dictionary = game._shell.lobby_apply({"slots": picks})
			print("GAME LAN script: start region %d (region %d) -> %s %s" % [game._lan_wotr_region, region, str(pick.ok), str(pick.errors)])
			_lan_wotr_region_set = pick.ok
			_lan_wait = 0
			return
		if game._lan_wotr_lobby_refusal and game._lan_mode == "join":
			_watch_refusal(game, st) # WOTR2 milestone 8 (step 4): the joiner sees the host's refusal line too
		if game._lan_mode == "join":
			if st.get("in_game", false) and not st.get("accepted_me", false) and _lan_wait > 60:
				print("GAME LAN script: Accept")
				game._shell.shell_fscommand("MpGameSetup::OnReadyPress", str(int(st.slot)))
				_lan_wait = 0
		elif int(st.get("humans", 0)) >= game._lan_players and int(st.get("accepted", 0)) >= game._lan_players - 1:
			if not game._lan_wotr_resume.is_empty() and not _lan_wotr_resume_set:
				_lan_wotr_resume_set = true
				_set_resume(game)
				_lan_wait = 0
				return
			if _lan_wait > 90:
				if not game._lan_shot.is_empty() and not _lan_shot_done:
					_lan_shot_done = true
					var image: Image = game.get_viewport().get_texture().get_image()
					print("GAME LAN lobby shot %s -> %s" % [game._lan_shot, error_string(image.save_png(game._lan_shot))])
					# lane UI-2: what the lobby's native slots are (map picture, View3D ...) and the shell's notes, for the media runs
					var lr: Dictionary = game._shell.get_report()
					print("GAME LAN lobby placeholders ", JSON.stringify(lr.get("placeholders", [])))
					print("GAME LAN lobby shell report ", JSON.stringify(game._shell.get_shell_report()))
				print("GAME LAN script: Play Game (%d players)" % int(st.humans))
				game._shell.shell_fscommand("AptLanLobby::OnStartGameBttn", "")
				game._lan_phase = 4
				_lan_wait = 0
				_lan_start_ms = Time.get_ticks_msec()
				_lan_press_ms = Time.get_ticks_msec()
		else:
			_lan_wait = 0
	elif game._lan_phase == 4 and game._lan_wotr_lobby_refusal:
		_watch_refusal(game, st)
	# the countdown (6 s, RW 0x843840) and the starting box (5 s, RW 0x84392C) before the start: a Start pressed again within them starts the countdown
	# over, so the retry waits 30 s of wall time (a headless run's frame rate is not 60)
	elif game._lan_phase == 4 and not game._lan_wotr_resume.is_empty() and not bool(st.get("started", false)) and Time.get_ticks_msec() - _lan_press_ms > 30000:
		# the lobby's log, its counts, the LAN errors and the shell's lan- notes (the start check's refusal, the countdown's system lines)
		print("GAME LAN script: the resumed war did not start: ", JSON.stringify(Array(st.get("log", [])).slice(-4)), "; the lobby ",
			JSON.stringify({"humans": st.get("humans"), "accepted": st.get("accepted"), "started": st.get("started"), "in_game": st.get("in_game")}),
			"; errors ", JSON.stringify(st.get("errors", [])), "; notes ",
			JSON.stringify(Array(game._shell.get_shell_report().get("note_lines", [])).filter(func(l): return str(l).begins_with("lan-") and not str(l).begins_with("lan-stops")).slice(-12)))
		game._lan_phase = 3 # the host's Start was refused (a joiner's check): try again
		_lan_wait = 0
	elif game._lan_phase == 4:
		if not game._lan_shot_start.is_empty() and _lan_start_ms >= 0 and Time.get_ticks_msec() - _lan_start_ms >= 8000:
			_lan_start_ms = -1
			var image: Image = game.get_viewport().get_texture().get_image()
			print("GAME LAN start shot %s -> %s" % [game._lan_shot_start, error_string(image.save_png(game._lan_shot_start))])


## WOTR2 milestone 8 (step 4): --lan-wotr-tamper-save (the test of a copy that differs): the save's strategic state with one byte flipped, its session
## (and so its identity) unchanged
func tamper_lan_save(game: Node, name: String) -> void:
	var path: String = game._save_flow.save_dir().path_join(name + ".obfmesave")
	var save: Dictionary = game._world.read_wotr_save(path)
	if not save.get("ok", false):
		game._fail("tamper: %s does not read: %s" % [path, str(save.get("error", ""))])
		return
	var state: PackedByteArray = save.state
	var at: int = state.size() / 2
	state[at] = state[at] ^ 0x01
	var r: Dictionary = game._world.save_wotr_map(path, {"description": name, "scenario": str(save.get("scenario", "")), "state": state,
		"state_hash": int(save.state_hash), "session": save.session, "lan": true})
	print("GAME LAN script: tampered %s (byte %d of %d): %s" % [name, at, state.size(), JSON.stringify(r)])


## WOTR2 milestone 8 (step 4): --lan-wotr-resume: the host's setup becomes the save NAME resumed (its identity, its state hash, the saved humans'
## seats besides the host's): the lobby's Load Game (RW 0x849299 -> RW 0x840F3F)
func _set_resume(game: Node) -> void:
	var why: String = resume_from(game, game._save_flow.save_dir().path_join(game._lan_wotr_resume + ".obfmesave"))
	if not why.is_empty():
		game._fail("LAN script: the resume was refused: " + why)


## BFME2 0x59ECC1 -> RW 0x8182CF: online Load Game hosts the saved lobby; the same session and save checker as the LAN page are used.
func online_load_war(game: Node, path: String) -> String:
	var save: Dictionary = game._world.read_wotr_save(path)
	var session = bytes_to_var(save.get("session", PackedByteArray())) if save.get("ok", false) else null
	var damaged: String = game._wotr.lan_session_error(session) if save.get("ok", false) else "is no saved network War of the Ring"
	if not damaged.is_empty():
		var why := "%s %s" % [path.get_file().get_basename(), damaged]
		game._shell.save_load_refused(path.get_file().get_basename(), why)
		return why
	var md5 := str(session.lan.md5)
	var own_check: String = game._wotr.resume_check(md5, int(save.state_hash))
	if not own_check.is_empty():
		game._shell.save_load_refused(path.get_file().get_basename(), own_check)
		return own_check
	var created: Dictionary = game._shell.online_apply({"command": "AptOnline::CustomMatch::CreateGame"})
	if not created.get("ok", false):
		return "the strategic page could not create a room for the saved war: " + str(created.get("errors", []))
	for i in 600:
		await game.get_tree().process_frame
		var status: Dictionary = game._shell.online_status()
		if status.get("in_game", false) and status.get("host", false) and int(status.get("state", -1)) == 6:
			break
	var st: Dictionary = game._shell.online_status()
	if not st.get("host", false) or not st.get("in_game", false) or int(st.get("state", -1)) != 6:
		return "the online room for the saved war could not be created"
	var seats := []
	var players: Array = session.lan.get("players", [])
	for i in range(players.size()):
		var slot: int = int(session.slots[i])
		if bool(players[i].get("human", false)) and slot > 0:
			seats.append([slot, str(players[i].get("name", ""))])
	var staged: Dictionary = game._shell.online_stage_saved_war(session.lobby, md5, int(save.state_hash), seats)
	print("GAME ONLINE resume %s (md5 %s, hash %d, seats %s): %s" % [path.get_file(), md5, int(save.state_hash), JSON.stringify(seats), JSON.stringify(staged)])
	var why := "" if staged.get("ok", false) else str(staged.get("error", "the saved war was refused"))
	if not why.is_empty():
		game._shell.save_load_refused(path.get_file().get_basename(), why)
	return why


## RW 0x81869B: each member tells the lobby whether its own copy passes the LAN state/hash check. Retrying a refusal lets a newly copied save be found.
func online_resume_tick(game: Node) -> void:
	var st: Dictionary = game._shell.online_status()
	var md5 := str(st.get("resume_save", ""))
	if not st.get("in_game", false) or int(st.get("game_mode", 0)) != 1 or md5.is_empty():
		_online_checked_room = ""
		_online_checked_save = ""
		return
	var room := str(st.get("game_id", ""))
	var now := Time.get_ticks_msec()
	if room == _online_checked_room and md5 == _online_checked_save and (now - _online_checked_ms < 5000 or
			(st.get("resume_check_save", "") == md5 and st.get("resume_check_ok", false))):
		return
	var why: String = game._wotr.resume_check(md5, int(st.get("resume_hash", 0)))
	if why.is_empty() and not st.get("host", false):
		var found: Dictionary = game._wotr.find_lan_save(md5)
		var session: Dictionary = found.get("session", {})
		var own_slot := int(st.get("slot", -1))
		var players: Array = session.get("lan", {}).get("players", [])
		var saved_slot := -1
		for i in range(players.size()):
			if bool(players[i].get("human", false)) and str(players[i].get("name", "")) == str(st.get("name", "")):
				saved_slot = int(session.slots[i])
				break
		if saved_slot != own_slot or saved_slot < 1:
			why = "%s is not in their saved war seat" % str(st.get("name", "the joiner"))
		else:
			var original: Dictionary = session.lobby.slots[saved_slot]
			var spec := {"slot": own_slot, "team": int(original.get("team", -1)), "color": int(original.get("color", -1)),
				"handicap": int(original.get("handicap", 0)), "preorder": bool(original.get("preorder", false))}
			var pt := int(original.get("player_template", -1))
			var names: PackedStringArray = game._wotr.data.get("faction_names", PackedStringArray())
			if pt >= 0 and pt < names.size():
				spec["faction"] = names[pt]
			if int(original.get("start_pos", -1)) >= 0:
				spec["start_region"] = int(original.start_pos)
			var applied: Dictionary = game._shell.lobby_apply({"slots": [spec]})
			if not applied.get("ok", false):
				why = "the saved seat's choices could not be set: " + str(applied.get("errors", []))
	var result: Dictionary = game._shell.online_resume_check(md5, why)
	if not result.get("ok", false):
		printerr("GAME ONLINE saved-war check was refused: ", result.get("error", ""))
		return
	_online_checked_room = room
	_online_checked_save = md5
	_online_checked_ms = now
	print("GAME ONLINE saved-war check: %s" % ("copy matches" if why.is_empty() else why))


## WOTR2 milestone 8 (step 4): the LAN lobby's Load Game on the War of the Ring page (RW 0x849299 -> RW 0x8182CF -> RW 0x840F3F): the save picked is
## hosted: a new game with the saved scenario and the saved non-joiner slots (the host's own, the AI with their difficulty), the saved humans' seats
## open for the joiners, the save's identity and state hash; "" when the game is up
func lan_load_war(game: Node, path: String) -> String:
	var save: Dictionary = game._world.read_wotr_save(path)
	var session = bytes_to_var(save.get("session", PackedByteArray())) if save.get("ok", false) else null
	var damaged: String = game._wotr.lan_session_error(session) if save.get("ok", false) else "is no saved LAN War of the Ring"
	if not damaged.is_empty():
		var why := "%s %s" % [path.get_file().get_basename(), damaged]
		game._shell.save_load_refused(path.get_file().get_basename(), why)
		return why
	game._shell.shell_fscommand("AptLanLobby::OnCreateGameBttn", "")
	for i in 100:
		await game.get_tree().process_frame
		if bool(game._world.lan_status().get("host", false)):
			break
	if not bool(game._world.lan_status().get("host", false)):
		return "the LAN game for the saved war could not be created"
	if game._wotr.lw == null:
		game._wotr.lw = ClassDB.instantiate("LivingWorldGame")
		game._wotr.data = game._wotr.lw.setup(game._world)
	var names: PackedStringArray = game._wotr.data.get("faction_names", PackedStringArray())
	var lobby: Dictionary = session.lobby
	var slots := []
	for i in range(lobby.get("slots", []).size()):
		var ls: Dictionary = lobby.slots[i]
		var state := int(ls.get("state", 0))
		if state == 6 and i > 0:
			continue # a saved human's seat (a joiner takes it)
		if state < 2:
			slots.append({"slot": i, "state": 1}) # closed: no player of the saved war sat there (lan_host_set_resume closes it in the game too)
			continue
		var entry := {"slot": i, "start_region": int(ls.get("start_pos", -1)), "team": int(ls.get("team", -1)), "color": int(ls.get("color", -1)),
			"preorder": bool(ls.get("preorder", false))}
		var pt := int(ls.get("player_template", -1))
		if pt >= 0 and pt < names.size():
			entry["faction"] = names[pt]
		if i > 0:
			entry["state"] = state
		slots.append(entry)
	var applied: Dictionary = game._shell.lobby_apply({"scenario": str(lobby.get("living_world_campaign", lobby.get("scenario", ""))), "slots": slots})
	print("GAME LAN load war %s: setup %s %s" % [path.get_file(), str(applied.get("ok", false)), str(applied.get("errors", []))])
	var why := resume_from(game, path)
	if not why.is_empty():
		game._shell.save_load_refused(path.get_file().get_basename(), why)
	return why


func resume_from(game: Node, path: String) -> String:
	var save: Dictionary = game._world.read_wotr_save(path)
	var session = bytes_to_var(save.get("session", PackedByteArray())) if save.get("ok", false) else null
	if not save.get("ok", false):
		return "%s: %s" % [path.get_file().get_basename(), str(save.get("error", ""))]
	var damaged: String = game._wotr.lan_session_error(session)
	if not damaged.is_empty():
		return "%s %s" % [path.get_file().get_basename(), damaged]
	var seats := []
	var players: Array = session.lan.get("players", [])
	for i in range(players.size()):
		var lobby_slot: int = int(session.slots[i]) if i < session.slots.size() else -1
		if bool(players[i].get("human", false)) and lobby_slot > 0:
			seats.append([lobby_slot, str(players[i].get("name", ""))])
	var r: Dictionary = game._world.lan_host_set_resume(str(session.lan.md5), int(save.state_hash), seats, session.lobby)
	print("GAME LAN resume %s (md5 %s, hash %d, seats %s) -> %s" % [path.get_file(), str(session.lan.md5), int(save.state_hash), JSON.stringify(seats), JSON.stringify(r)])
	return "" if r.get("ok", false) else str(r.get("error", "the resume was refused"))


## --lan-wotr-expect-refusal: the run ends with the lobby's refusal of the resumed war, as every PC sees it (the host's system line)
func _watch_refusal(game: Node, st: Dictionary) -> void:
	for line in st.get("log", []):
		if str(line).begins_with("system: ") and (str(line).contains("cannot resume") or str(line).contains("seat is open") or str(line).contains("has not checked")):
			if str(line).contains("has not checked") and _lan_wait < 600:
				continue # a check still on its way: wait for the answer itself
			print("GAME LAN RESUME REFUSED: " + str(line).substr(8))
			game.get_tree().quit(0)
			return
	# the lobby's own start check refuses first when the saved war's other humans are all absent (RW 0x8431B8: a lone human, GUI:NeedHumanPlayers or
	# LAN:TooFewPlayers): the refusal the host's player sees
	if game._lan_mode == "host":
		for line in game._shell.get_shell_report().get("note_lines", []):
			if str(line).begins_with("lan-start-refused: GUI:") or str(line).begins_with("lan-start-refused: LAN:"): # the check's labelled lines only
				print("GAME LAN START REFUSED: " + str(line).substr(19))
				game.get_tree().quit(0)
				return
	if game._lan_mode == "host" and Time.get_ticks_msec() - _lan_press_ms > 30000:
		# Start again (the first may have come before every joiner's check), past the first's countdown and starting box (a press within them starts over)
		game._shell.shell_fscommand("AptLanLobby::OnStartGameBttn", "")
		_lan_press_ms = Time.get_ticks_msec()
		_lan_presses += 1
	if _lan_presses > 4:
		game._fail("LAN script: no refusal of the resumed war in the lobby's log")
