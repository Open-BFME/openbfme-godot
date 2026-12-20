## Lane WOTR-1 / WOTR-2: scripted War of the Ring run (--auto --wotr) and shared
## dialog/retreat helpers used by the LAN/online WotR walk (extracted from game.gd).
extends RefCounted

var game: Node
var _stats_held := 0 # WOTR2 milestone 6: battle statistics seen with the war held in the battles phase


func _init(g: Node) -> void:
	game = g


func _pick_start_regions() -> bool:
	var spots: Array = []
	for attempt in 60:
		game._wotr_preview.tick()
		if game._wotr_preview.view.visible and not game._wotr_preview.regions.is_empty():
			break
		await game._step(5)
	if not game._wotr_preview.view.visible:
		game._save_named("wotr2-preview-missing")
		game._fail("the strategic setup's map preview is not on screen: " + JSON.stringify(game._shell.strategic_setup({"kind": "state"})))
		return false
	await game._step(30)
	game._save_named("wotr2-preview-empty")
	# a short tour of the map with the mouse (the territory description follows it, RW 0x976D64), as a player looks before picking
	for tour in ["Rohan", "Gondor", "Lothlorien", "Angmar"]:
		for i in range(game._wotr_preview.regions.size()):
			if str(game._wotr_preview.regions[i].name).to_lower() == tour.to_lower():
				var p: Vector2 = game._wotr_preview.region_screen_position(i)
				if p.x >= 0:
					game._mouse_event(p, false, false)
					await game._step(40)
					print("GAME WOTR setup: hover %s: %s" % [tour, str(game._shell.strategic_setup({"kind": "state"}).get("territory", "")).replace("\n", " / ")])
	for sc in game._wotr_preview.data.scenarios:
		if sc.name == game._wotr_scenario:
			spots = sc.default_start_spots
	for spot in spots.slice(0, 2):
		var idx := -1
		for i in range(game._wotr_preview.regions.size()):
			if str(game._wotr_preview.regions[i].name).to_lower() == str(spot).to_lower():
				idx = i
		var at: Vector2 = game._wotr_preview.region_screen_position(idx)
		print("GAME WOTR setup: %s is region %d at stage %s (the preview picks %d there)" % [spot, idx, str(at), game._wotr_preview.pick_stage(at)])
		if idx < 0 or at.x < 0:
			game._fail("the preview has no region %s" % spot)
			return false
		game._mouse_event(at, false, false) # the hover fills the territory description
		await game._step(30)
		game._mouse_event(at, true, true)
		await game._step(2)
		game._mouse_event(at, false, true)
		await game._step(15)
		var st: Dictionary = game._shell.strategic_setup({"kind": "state"})
		var held := false
		for h in st.holders:
			held = held or int(h.region) == idx
		print("GAME WOTR setup: %s (region %d) picked: %s; territory: %s" % [spot, idx, str(held), str(st.get("territory", "")).replace("\n", " / ")])
		if not held:
			game._save_named("wotr2-pick-failed")
			game._fail("the click on %s took no start region" % spot)
			return false
	await game._step(20)
	game._save_named("wotr2-preview-picked")
	return true


func run() -> void:
	var menu_level: int = game._shell.shell_top_level()
	# WOTR2 milestone 4: the Solo Play list opens only once the main menu is ready (a movie-writer run reaches it in fewer real seconds): click again
	# until the War of the Ring item is there
	var clicked := false
	for attempt in 6:
		if not await game._click_button(menu_level, "SoloPlayNav"):
			print("GAME main menu buttons: ", JSON.stringify(game._shell.list_buttons(menu_level)))
			game._fail("no SoloPlayNav button")
			return
		await game._step(90)
		for path in ["SoloPlayNav.WarOfTheRing", "SoloPlayNav.WOTR", "SoloPlayNav.LivingWorld"]:
			if game._shell.find_button(menu_level, path).found:
				clicked = await game._click_button(menu_level, path)
				break
		if clicked:
			break
	if not clicked:
		print("GAME main menu buttons: ", JSON.stringify(game._shell.list_buttons(menu_level)))
		game._fail("no War of the Ring item in the solo nav")
		return
	await game._step(120)
	if game._shell.shell_stack().size() < 2 or game._shell.shell_stack()[-1] != "Skirmish.apt":
		game._fail("War of the Ring did not open Skirmish.apt: " + str(game._shell.shell_stack()))
		return
	# the first visit asks for a profile (the add-profile popup is modal over the page)
	var applied: Dictionary = {}
	if not game._profile_made:
		game._profile_made = true
		for attempt in 60:
			applied = game._shell.lobby_apply({"profile": "Gimli"})
			if applied.ok:
				break
			await game._step(10)
		await game._step(60)
	# the strategic setup opens on SkirmishStrategic.swf's new-features page (the promo); Continue plays its _closePromo, which shows the lobby
	game._save_named("wotr1-promo")
	if game._shell.find_button(game._shell.shell_top_level(), "lobby.Continue").found:
		await game._click_button(game._shell.shell_top_level(), "lobby.Continue")
		await game._step(150)
	var spec := {"scenario": game._wotr_scenario, "slots": [{"slot": 0, "faction": game._faction, "color": game._color}, {"slot": 1, "state": game._ai}]}
	if game._color >= 0:
		spec.slots[1]["color"] = (game._color + 1) % 8 # lane WOTR-2: a fixed colour for the computer too (the map preview tints its region with it)
	for attempt in 60:
		applied = game._shell.lobby_apply(spec)
		if applied.ok:
			break
		await game._step(10)
	if not applied.ok:
		game._save_named("wotr1-setup-failed")
		print("GAME strategic lobby buttons: ", JSON.stringify(game._shell.list_buttons(game._shell.shell_top_level())))
		var srep: Dictionary = game._shell.get_shell_report()
		print("GAME shell note lines: ", JSON.stringify(srep.get("note_lines", [])))
		var traces: Array = srep.get("traces", [])
		print("GAME shell traces: ", JSON.stringify(traces.slice(maxi(0, traces.size() - 40))))
		game._fail("strategic lobby: " + str(applied.errors))
		return
	await game._step(90)
	# lane WOTR-2: every player's start region is picked on the setup's map preview, by real clicks: the scenario's DefaultStartSpots, slot 0 first (each
	# click goes to the next slot without a start, RW 0x975C3A); the territory description follows the mouse
	if not await _pick_start_regions():
		return
	game._save_named("wotr1-setup")
	if not await game._click_button(game._shell.shell_top_level(), "lobby.StartGame"):
		game._fail("no StartGame button in the strategic lobby")
		return
	var waited := 0
	while game._state != game.State.STRATEGIC and game._state != game.State.FAILED and waited < 900:
		await game.get_tree().process_frame
		waited += 1
	if game._state != game.State.STRATEGIC:
		game._fail("the strategic map did not open (state %d)" % game._state)
		return
	await game._wait_seconds(3.0)
	game._save_named("wotr1-map")
	# WOTR-2: the whole map from the user's zoom-out limit (black beyond the border clouds)
	game._wotr.overview(2.5)
	await game._wait_seconds(2.5)
	game._save_named("wotr2-overview")
	await game._wait_seconds(2.5)
	var fought := false
	var autoresolved := false
	var turns_done := 0
	var wotr_saved := {}           # WOTR2 milestone 3: the save (--wotr-save-at): its name, turn and state hash
	var after_save: Array = []     # the state hash after each turn played after the save
	while turns_done < game._wotr_turns and not game._wotr.state.finished:
		if game._wotr_save_at >= 0 and turns_done == game._wotr_save_at and wotr_saved.is_empty():
			wotr_saved = await _save_through_menu()
			if wotr_saved.is_empty():
				return
			fought = true # every battle after the save is autoresolved, in both runs
			autoresolved = true
		if not wotr_saved.is_empty():
			after_save.append(await _plain_turn())
			turns_done += 1
			continue
		game._wotr.scripted_orders()
		await game._wait_seconds(1.0)
		if turns_done == 0:
			game._save_named("wotr1-orders")
			# WOTR-2: the HUD's trays opened as a player does (the stats' Expand arrow, the checklist's): real clicks on the movie's buttons
			if await _open_hud_trays():
				game._save_named("wotr2-hud-open")
			# WOTR-2: the region details panel's armies page (its tab clicked as a player does) for the capital (the local player's armies)
			game._wotr.select_region(int(game._wotr.state.players[game._wotr.local_player].capital))
			await game._wait_seconds(1.0)
			if await _click_hud_button("tabs.armies"):
				game._save_named("wotr2-region-armies")
			if await _click_hud_button("tabs.structures"):
				game._save_named("wotr2-region-structures")
				# WOTR-2: a click on the capital's free build plot on the map opens the build radial menu; its first button orders that building
				var plot_at: Vector2 = game._wotr.free_plot_screen_position(int(game._wotr.state.players[game._wotr.local_player].capital))
				if plot_at.x >= 0.0:
					var plot_stage: Vector2 = game._shell.window_to_stage(plot_at)
					game._mouse_event(plot_stage, false, false)
					await game._step(2)
					game._mouse_event(plot_stage, true, true)
					await game._step(2)
					game._mouse_event(plot_stage, false, true)
					await game._wait_seconds(1.5)
					for attempt in 150:
						if not _lowest_radial_button().is_empty():
							break
						await game._step(2)
					game._save_named("wotr2-build-radial")
					if await _click_hud_button("radialMenuStage.0.bttnFrame"):
						await game._wait_seconds(1.5)
						game._save_named("wotr2-build-ordered")
		if turns_done == 1:
			# WOTR-2: the capital's barracks (ordered on turn 1) stands: a click on it opens the recruit radial (QueueUnitButtons) and its build queue in
			# the tray; the radial's first button queues that army, twice
			var capital := int(game._wotr.state.players[game._wotr.local_player].capital)
			var bslot := -1
			for rec in game._wotr.lw.recruitable_in(game._wotr.local_player, capital):
				bslot = int(rec.slot)
				break
			if bslot >= 0:
				game._wotr.select_region(capital)
				await game._wait_seconds(1.0)
				var bstage: Vector2 = game._shell.window_to_stage(game._wotr.building_screen_position(capital, bslot))
				game._mouse_event(bstage, false, false)
				await game._step(2)
				game._mouse_event(bstage, true, true)
				await game._step(2)
				game._mouse_event(bstage, false, true)
				await game._wait_seconds(1.5)
				game._save_named("wotr2-recruit-radial")
				# the ring's lowest button (its top ones may sit under the checklist tray)
				var lowest := ""
				for attempt in 150: # the ring's frames load over frames (Movie Maker's fixed fps)
					lowest = _lowest_radial_button()
					if not lowest.is_empty():
						break
					await game._step(2)
				if not lowest.is_empty() and await _click_hud_button(lowest):
					await _click_hud_button(lowest)
					await game._wait_seconds(1.0)
					game._save_named("wotr2-build-queue")
				# WOTR-2: the queue panel's back button, the armies page, its first army: the army details panel (StrategicDetailsArmyRetinue)
				if not await _click_hud_button("backButton"):
					print("GAME WOTR no back button in the build queue panel: the building deselected directly")
					game._wotr._deselect_building()
					game._wotr._refresh_panels()
				await game._wait_seconds(1.0)
				if await _click_hud_button("tabs.armies"):
					if await _click_hud_button(".armies.slots.0."):
						await game._wait_seconds(1.5)
						game._save_named("wotr2-army-panel")
			else:
				print("GAME WOTR no recruiting building in the capital on turn 2")
		# WOTR-2: the retail HUD's END PHASE button (StrategicEndTurnButton.swf) when it is up
		await dismiss_dialogs() # WOTR2 milestone 5: a notice holds the phase end (RW 0x6B6ACC)
		if not await _click_hud("endTurnButton", "end_turn"):
			game._wotr.end_turn()
		await game._wait_seconds(2.0)
		await dismiss_dialogs()
		while int(game._wotr.state.get("pending_battle", -1)) >= 0:
			# WOTR-2: the first battle the human decides is autoresolved, the next one fought in real time (the retail prompt's buttons)
			if not autoresolved:
				autoresolved = true
				await game._wait_seconds(2.0)
				game._save_named("wotr2-battle-prompt")
				if not await _click_hud("AutoResolve", "battle_autoresolve"):
					game._wotr.choose_battle(false)
				await game._wait_seconds(1.0)
				game._save_named("wotr2-autoresolved")
				await dismiss_dialogs(true)
			elif not fought:
				fought = true
				await game._wait_seconds(2.0)
				game._save_named("wotr1-battle-prompt")
				if not await _click_hud("RealTime", "battle_realtime"):
					game._wotr.choose_battle(true)
				if not await _fight():
					return
			else:
				await game._wait_seconds(1.5)
				if not await _click_hud("AutoResolve", "battle_autoresolve"):
					game._wotr.choose_battle(false)
			await game._wait_seconds(2.0)
			await dismiss_dialogs()
		await resolve_retreats()
		turns_done += 1
		print("GAME WOTR turn done: turn %d phase %s hash %d" % [game._wotr.state.turn, game._wotr.state.phase_name, game._wotr.state.hash])
	game._save_named("wotr1-after")
	print("GAME WOTR RESULT: turns %d, battle autoresolved %s, battle fought %s, finished %s, hash %d" % [turns_done, str(autoresolved), str(fought), str(game._wotr.state.finished), game._wotr.state.hash])
	if game._wotr_save_at >= 0:
		game.get_tree().quit(0 if await _load_and_replay(wotr_saved, after_save) else 1)
		return
	game.get_tree().quit(0 if turns_done > 0 else 1)


## WOTR2 milestone 6: the retreat phase as a player plays it: each of the local player's armies that must retreat is picked (its checklist row's
## click) and sent to the first friendly region the move order takes (a right click there), then END PHASE through the HUD's button
func resolve_retreats() -> void:
	for attempt in 8:
		if int(game._wotr.state.get("phase", -1)) != game._wotr.PHASE_OWNERSHIP or game._wotr.state.get("finished", false):
			return
		for id in game._wotr.retreats_pending():
			var a: Dictionary = game._wotr._army(id)
			if int(a.get("destination", -1)) >= 0:
				continue
			game._wotr.select_army(id)
			for r in range(game._wotr.regions.size()):
				if r != int(a.region) and game._wotr.lw.can_order_move(game._wotr.local_player, id, r):
					game._wotr.order_move(id, r)
					print("GAME WOTR retreat: army %d -> region %d" % [id, r])
					break
		await game._wait_seconds(1.0)
		game._save_named("wotr6-retreat")
		if not await _click_hud("endTurnButton", "end_turn"):
			game._wotr.end_turn()
		await game._wait_seconds(2.0)
		await dismiss_dialogs()


## WOTR2 milestone 5: the strategic notices' OK (GuiFX's StrategicMessageBox) and the battle statistics' CONTINUE (StrategicConflictResults.apt) clicked as a
## player does, until nothing holds the phase; `shot` saves a screenshot of each first
func dismiss_dialogs(shot: bool = false) -> void:
	for attempt in 60:
		var st: Dictionary = game._shell.strategic_hud({"kind": "state"})
		# the notice box (level 13) is above the battle statistics: it takes the click first
		if bool(st.get("notice_shown", false)) and int(st.get("notice_level", -1)) >= 0:
			await game._wait_seconds(1.5)
			if shot:
				game._save_named("wotr2-notice")
			if not game._wotr.notice_question.is_empty():
				# WOTR2 milestone 8 (step 4): a Yes / No question (the LAN war's save request, the leave-for-now vote): the scripted player says Yes
				# the Yes button: GuiFX.apt's ButtonsYesNo group places the MessageBoxOk clip twice under one instance name (their paths match), so
				# the two are told apart by where they stand: Yes is the left one (the box's Yes / No order: the LAN save run's answers read yes), clicked at its stage position
				var pair: Array = []
				var names: Array = []
				for b in game._shell.list_buttons(int(st.notice_level)):
					names.append("%s at %.0f,%.0f%s" % [str(b.path), float(b.x), float(b.y), "" if b.hittable else " (not hittable)"])
					if b.hittable and str(b.path).contains("ButtonsYesNo"):
						pair.append(b)
				print("GAME WOTR NET question %s: the box's buttons %s" % [game._wotr.notice_question, str(names)])
				if pair.size() != 2:
					game._fail("the strategic question does not show two Yes / No buttons: " + str(names))
					return
				pair.sort_custom(func(a, c): return float(a.x) < float(c.x))
				await game._click_at_stage(Vector2(float(pair[0].x), float(pair[0].y)))
				print("GAME WOTR NET question %s: clicked Yes" % game._wotr.notice_question)
				await game._wait_seconds(1.0)
				continue
			if not await game._click_button(int(st.notice_level), "StrategicMessageBox.ButtonsOk.MessageBoxOk"):
				game._fail("the strategic notice has no OK button")
				return
			await game._wait_seconds(1.0)
			continue
		if bool(st.get("conflict_results_active", false)) and int(st.get("conflict_results_level", -1)) >= 0:
			await game._wait_seconds(1.5)
			if shot:
				game._save_named("wotr2-conflict-results")
			# WOTR2 milestone 6 (the turn-12 stacked notice): the resolver waits for the statistics (RW 0x9DF550), so the war is still in its battles phase
			# and no later notice (a hero army killed in the retreat phase) can open over them
			var phase_now: int = int(game._wotr.lw.get_strategic_state().get("phase", -1))
			if phase_now != 2 and not game._wotr.net: # a LAN war's statistics do not hold the lockstep (S-1339): the other peers' war goes on
				game._fail("the war left the battles phase (now %d) while the battle statistics are open" % phase_now)
				return
			_stats_held += 1
			print("GAME WOTR battle statistics hold the war in the battles phase (%d)" % _stats_held)
			if not await game._click_button(int(st.conflict_results_level), "Main.instance14.Continue"): # the movie's CONTINUE (an unnamed clip at depth 14)
				game._fail("the battle statistics have no CONTINUE button")
				return
			await game._wait_seconds(1.5)
			continue
		if game._wotr._notices_idle():
			return
		await game._wait_seconds(0.5)
	game._fail("the strategic notices / battle statistics did not go away")


## WOTR2 milestone 3: one turn as the scripted run plays it after the save (the scripted orders, the HUD's END PHASE, every battle autoresolved through
## the prompt) -> the strategic state hash after it
func _plain_turn() -> int:
	game._wotr.scripted_orders()
	await game._wait_seconds(1.0)
	await dismiss_dialogs()
	if not await _click_hud("endTurnButton", "end_turn"):
		game._wotr.end_turn()
	await game._wait_seconds(2.0)
	await dismiss_dialogs()
	while int(game._wotr.state.get("pending_battle", -1)) >= 0 and not game._wotr.state.finished:
		await game._wait_seconds(1.0)
		if not await _click_hud("AutoResolve", "battle_autoresolve"):
			game._wotr.choose_battle(false)
		await game._wait_seconds(2.0)
		await dismiss_dialogs()
	await resolve_retreats()
	var h: int = game._wotr.lw.get_state_hash()
	print("GAME WOTR turn done: turn %d phase %s hash %d" % [game._wotr.state.turn, game._wotr.state.phase_name, h])
	return h


## WOTR2 milestone 3: the map saved through the real menus: Esc opens the quit menu over the map, its Save the War of the Ring page (type 8), the page's
## Save the file (its default name), the result box's Ok closes the page and the menu -> { name, turn, hash } ({} after a failure, reported)
func _save_through_menu() -> Dictionary:
	print("GAME WOTR SAVE begins at frame %d" % Engine.get_frames_drawn()) # the clip's cut (Movie Maker: one frame each)
	await game._press_escape()
	await game._wait_seconds(2.0)
	if not game._quit_open:
		game._fail("Esc on the War of the Ring map opened no quit menu")
		return {}
	game._save_named("wotr3-quit-menu")
	var qm: Dictionary = game._shell.quit_menu({"kind": "state"})
	print("GAME WOTR quit menu over the map: ", JSON.stringify(qm))
	if not await game._click_quit("Save") or not await game._save_flow._wait_top("SaveLoad.apt", 10.0):
		game._fail("the quit menu's Save opened no SaveLoad.apt over the map")
		return {}
	await game._wait_seconds(2.0)
	game._save_named("wotr3-save-page")
	var turn: int = int(game._wotr.state.turn)
	var h: int = game._wotr.lw.get_state_hash()
	game._save_flow.last_save = {}
	if not await game._save_flow._click_top("Save"):
		game._fail("the War of the Ring save page has no Save button")
		return {}
	await game._wait_seconds(2.0)
	game._save_named("wotr3-saved")
	var saved: Dictionary = game._save_flow.last_save
	if not saved.get("ok", false):
		game._fail("the War of the Ring map was not saved: " + JSON.stringify(saved))
		return {}
	await game._save_flow._click_any_level("MessageBox", "Ok")
	await game._wait_seconds(2.0)
	if game._quit_open or game._state != game.State.STRATEGIC:
		game._fail("after the save the map is not back (quit menu open %s, state %d, stack %s)" % [str(game._quit_open), game._state, str(game._shell.shell_stack())])
		return {}
	print("GAME WOTR SAVE: turn %d, hash %d, %s" % [turn, h, JSON.stringify(saved)])
	return {"name": str(saved.get("path", "")).get_file().get_basename(), "turn": turn, "hash": h}


## WOTR2 milestone 3: the save loaded through the real menus (Esc, Load, the War of the Ring page's Load and the movie's confirmation over the map) -> true
## when the map is back on the saved turn (the load itself checks the saved state hash; then retail's InitRandom(0), LivingWorldLogic::reseedAfterLoad)
func _load_through_menu(saved: Dictionary, shot: String) -> bool:
	await game._press_escape()
	await game._wait_seconds(2.0)
	if not await game._click_quit("Load") or not await game._save_flow._wait_top("SaveLoad.apt", 10.0):
		game._fail("the quit menu's Load opened no SaveLoad.apt over the map")
		return false
	await game._wait_seconds(2.0)
	game._save_named(shot + "-page")
	game._save_flow.last_load = {}
	var ok: bool = await game._save_flow._click_top("Load") # the newest War of the Ring save is the page's first row
	await game._wait_seconds(1.5)
	game._save_named(shot + "-confirm")
	ok = ok and await game._save_flow._click_top("ConfirmationOk")
	var waited := 0.0
	while game._save_flow.last_load.is_empty() and waited < 60.0:
		await game._wait_seconds(0.1)
		waited += 0.1
	await game._wait_seconds(3.0)
	game._save_named(shot)
	print("GAME WOTR LOAD: %s; turn %d (saved turn %d)" % [JSON.stringify(game._save_flow.last_load), int(game._wotr.state.turn), int(saved.turn)])
	return ok and game._save_flow.last_load.get("state", "") == "wotr_map" and game._state == game.State.STRATEGIC and int(game._wotr.state.turn) == int(saved.turn)


## WOTR2 milestone 3: the save loaded twice through the menus, the turns after the save played after each load: true when both loads give the saved map
## and the same war (retail reseeds the generator at a map save's load, so the unsaved game's turns are shown for information only)
func _load_and_replay(saved: Dictionary, after_save: Array) -> bool:
	if saved.is_empty():
		game._fail("--wotr-save-at=%d: the run had no turn %d to save at" % [game._wotr_save_at, game._wotr_save_at])
		return false
	var runs: Array = []
	var ok := true
	for load_index in 2:
		ok = ok and await _load_through_menu(saved, "wotr3-loaded-%d" % load_index)
		var hashes: Array = []
		for i in after_save.size():
			hashes.append(await _plain_turn())
		game._save_named("wotr3-replayed-%d" % load_index)
		runs.append(hashes)
		print("GAME WOTR load %d replayed at frame %d" % [load_index, Engine.get_frames_drawn()])
	ok = ok and runs[0] == runs[1] and runs[0].size() == after_save.size()
	print("GAME WOTR SAVE RESULT: %s; the turns after the save without a load %s, after the first load %s, after the second %s" % ["ok" if ok else "FAILED",
		str(after_save), str(runs[0]), str(runs[1])])
	return ok


## WOTR-2: real clicks on the strategic HUD's tray arrows (the paths holding "Expand": StrategicStats' Expand, the checklist's ExpandButton), each opening its tray in
## the movie (no engine request); false when the HUD has none
func _open_hud_trays() -> bool:
	if not game._wotr.apt_hud:
		return false
	var r: Dictionary = game._shell.strategic_hud({"kind": "state"})
	var level: int = int(r.get("level", -1))
	var paths := []
	for b in game._shell.list_buttons(level):
		var path: String = str(b.get("path", ""))
		print("GAME WOTR HUD button %s at %s, %s" % [path, str(b.x), str(b.y)])
		if path.to_lower().contains("expand"):
			paths.append([path, Vector2(float(b.x), float(b.y))])
	for pa in paths:
		game._mouse_event(pa[1], false, false)
		await game._step(2)
		game._mouse_event(pa[1], true, true)
		await game._step(2)
		game._mouse_event(pa[1], false, true)
		await game._step(2)
		print("GAME WOTR clicked the HUD's %s" % pa[0])
	await game._wait_seconds(1.5)
	return not paths.is_empty()


## WOTR-2: the path part ("radialMenuStage.<n>.bttnFrame") of the radial menu button lowest on the screen, "" none
func _lowest_radial_button() -> String:
	var r: Dictionary = game._shell.strategic_hud({"kind": "state"})
	var best := ""
	var best_y := -1.0
	for b in game._shell.list_buttons(int(r.get("level", -1))):
		var path: String = str(b.get("path", ""))
		var at := path.find("radialMenuStage.")
		if at < 0 or not path.contains(".bttnFrame"):
			continue
		if float(b.y) > best_y:
			best_y = float(b.y)
			best = path.substr(at, path.find(".bttnFrame") + 10 - at)
	return best


## WOTR-2: a real click on the strategic HUD button whose path holds `part` (no engine request expected); false when there is none
func _click_hud_button(part: String) -> bool:
	if not game._wotr.apt_hud:
		return false
	var r: Dictionary = game._shell.strategic_hud({"kind": "state"})
	# the button may still be loading (a tray movie): wait for it in frames, as Movie Maker's fixed fps compresses wall-clock waits
	for attempt in 150:
		var found := false
		for b in game._shell.list_buttons(int(r.get("level", -1))):
			found = found or str(b.get("path", "")).contains(part)
		if found:
			break
		await game._step(2)
	for b in game._shell.list_buttons(int(r.get("level", -1))):
		var path: String = str(b.get("path", ""))
		if path.contains(part):
			var at := Vector2(float(b.x), float(b.y))
			game._mouse_event(at, false, false)
			await game._step(2)
			game._mouse_event(at, true, true)
			await game._step(2)
			game._mouse_event(at, false, true)
			await game._wait_seconds(1.5)
			print("GAME WOTR clicked the HUD's %s" % path)
			return true
	print("GAME WOTR no HUD button for %s" % part)
	return false


## WOTR-2: clicks a button of the strategic HUD (StrategicHUD.apt, its level) whose path contains `part` and waits for the HUD's request; false when
## there is no such button or the request did not come (the caller then makes the call itself, logged)
func _click_hud(part: String, request: String) -> bool:
	if not game._wotr.apt_hud:
		return false
	var r: Dictionary = game._shell.strategic_hud({"kind": "state"})
	var level: int = int(r.get("level", -1))
	var target := ""
	var at := Vector2.ZERO
	for b in game._shell.list_buttons(level):
		var path: String = str(b.get("path", ""))
		if path.contains(part):
			target = path
			at = Vector2(float(b.x), float(b.y))
			break
	if target.is_empty():
		print("GAME WOTR no HUD button for %s: %s" % [part, JSON.stringify(game._shell.list_buttons(level))])
		return false
	var before: int = game._wotr.hud_requests_seen
	# a real click at the button's stage position (list_buttons' paths are target paths find_button does not resolve)
	game._mouse_event(at, false, false)
	await game._step(2)
	game._mouse_event(at, true, true)
	await game._step(2)
	game._mouse_event(at, false, true)
	await game._step(2)
	for i in 60:
		await game.get_tree().process_frame
		if game._wotr.hud_requests_seen > before:
			print("GAME WOTR clicked the HUD's %s (%s)" % [target, request])
			return true
	print("GAME WOTR the HUD's %s gave no %s request" % [target, request])
	return false


## The battle in real time: wait for the game, play --wotr-battle-seconds, then the enemy's forces fall (a test hook: debug_kill_player_objects and the
## last hit on its fortress, as --end does) and the end sequence returns to the strategic map
func _fight() -> bool:
	var waited := 0.0
	while game._state != game.State.PLAYING and game._state != game.State.FAILED and waited < 120.0:
		await game.get_tree().process_frame
		waited += game.get_process_delta_time()
	if game._state != game.State.PLAYING:
		game._fail("the War of the Ring battle did not start (state %d)" % game._state)
		return false
	game._wotr.scripted_battle_orders()
	var fought_for := 0.0
	while fought_for < game._wotr_battle_seconds and game._state == game.State.PLAYING and game._wotr.battle_stage == "fighting":
		var c: Vector2 = game._wotr.battle_army_center()
		if c != Vector2.ZERO and game._hud != null and game._hud.has_method("camera_look_at"):
			game._hud.camera_look_at(c)
		await game._wait_seconds(0.5)
		fought_for += 0.5
		# WOTR2 milestone 7: the scripted player answers its ready reinforcement banners (MSG_CALL_IN_REINFORCEMENTS), then sends them after the army
		if game._wotr.call_in_ready_reinforcements() > 0:
			await game._wait_seconds(1.0)
			game._save_named("wotr7-reinforcements")
			game._wotr.scripted_battle_orders()
		if absf(fought_for - 4.0) < 0.25:
			game._save_named("wotr1-battle")
		if game._wotr_battle_save and absf(fought_for - 6.0) < 0.25:
			if not await _battle_save_and_load():
				return false
	game._save_named("wotr1-battle-late")
	if game._state == game.State.PLAYING and game._wotr.battle_stage == "fighting":
		_force_battle_end()
	var waited2 := 0.0
	while game._state != game.State.STRATEGIC and game._state != game.State.FAILED and waited2 < 60.0:
		await game.get_tree().process_frame
		waited2 += game.get_process_delta_time()
	if game._state != game.State.STRATEGIC:
		game._fail("the battle did not return to the strategic map (state %d)" % game._state)
		return false
	await game._wait_seconds(2.5)
	game._save_named("wotr1-back")
	return true


## WOTR2 milestone 6 (spec Q 5.4): the battle saved through the Save page's path (save_flow.gd: the War of the Ring battle save) and loaded back at once
## through the Load path; the battle's RTS frame and hash and the strategic hash must come back as saved, and the fight goes on
func _battle_save_and_load() -> bool:
	var dir: String = game._save_flow.save_dir()
	if dir.is_empty():
		game._fail("--wotr-battle-save: there is no Save folder")
		return false
	var path := dir.path_join("wotr6-battle.obfmesave")
	var strategic_before: int = int(game._wotr.lw.get_state_hash())
	var saved: Dictionary = game._wotr.save_battle(path, "wotr6-battle")
	print("GAME WOTR battle save: ", JSON.stringify(saved))
	if not saved.get("ok", false):
		game._fail("--wotr-battle-save: the battle was not saved: " + str(saved.get("error", "")))
		return false
	var error: String = await game._save_flow.load_save(path)
	var waited := 0.0
	while game._state != game.State.PLAYING and waited < 60.0:
		await game.get_tree().process_frame
		waited += game.get_process_delta_time()
	var loaded: Dictionary = game._save_flow.last_load
	var ok: bool = error.is_empty() and game._state == game.State.PLAYING and int(loaded.get("frame", -1)) == int(saved.frame) and int(loaded.get("hash", -1)) == int(saved.hash) \
		and int(loaded.get("strategic_hash", -1)) == strategic_before and game._wotr.battle_stage == "fighting"
	print("GAME WOTR battle load: %s (saved frame %d hash %d strategic %d; loaded %s)" % ["ok" if ok else "MISMATCH", int(saved.frame), int(saved.hash),
		strategic_before, JSON.stringify(loaded)])
	if not ok:
		game._fail("--wotr-battle-save: the battle did not load back as saved: " + error)
		return false
	game._wotr.scripted_battle_orders()
	return true


## The scripted battle's end (a test hook): every object of the enemy goes but its fortress, then the local side lands the last hit on it (as --end does)
func _force_battle_end() -> void:
	var eco: Dictionary = game._world.get_economy()
	var enemy := ""
	for p in eco.players:
		if p.playable and p.name != game._local_name:
			enemy = p.name
	if enemy.is_empty():
		print("GAME WOTR the battle has no enemy player left")
		return
	var fortress := -1
	var keep := ""
	for o in game._world.get_player_objects(enemy):
		if o.commandcenter:
			fortress = o.id
			keep = o.template
	var source := -1
	for o in game._world.get_player_objects(game._local_name):
		if o.structure:
			source = o.id
			break
	print("GAME WOTR the enemy's forces fall: ", game._world.debug_kill_player_objects(enemy, keep))
	if fortress >= 0:
		print("GAME WOTR last hit: ", game._world.debug_damage_object(fortress, 1.0e7, source))
