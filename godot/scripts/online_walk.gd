extends RefCounted
## lane ONLINE-4 / ONLINEHUB-1: --online-walk=host|join|rejoin|warrejoin|hub|qm|social|friends|warhost|warjoin.
## Scripted online-screens walk and shared online UI automation helpers, extracted from game.gd (Phase 2c-2).
## Stateless: takes the game controller node as a parameter (never stored on self, avoiding RefCounted cycles).


func shot(game: Node, screen: String) -> void:
	if game._online_shots.is_empty():
		return
	DirAccess.make_dir_recursive_absolute(game._online_shots)
	var size: Vector2 = game.get_viewport().get_visible_rect().size
	var path: String = game._online_shots.path_join("online-%s-%dx%d.png" % [screen, int(size.x), int(size.y)])
	print("GAME ONLINE shot %s -> %s" % [screen, error_string(game.get_viewport().get_texture().get_image().save_png(path))])


## waits until `cond` (a Callable on online_status) holds, at most `sec` seconds; false on a timeout (reported)
func wait(game: Node, what: String, cond: Callable, sec: float) -> bool:
	var until := Time.get_ticks_msec() + int(sec * 1000.0)
	while Time.get_ticks_msec() < until:
		var st: Dictionary = game._shell.online_status()
		if st.get("open", false) and cond.call(st):
			return true
		await game.get_tree().process_frame
	printerr("GAME ONLINE WALK timeout waiting for %s: %s" % [what, AptMenuPlayer.online_redact(str(game._shell.online_status()))])
	return false


## a click on a button of the shell movie: the pointer to its centre, then the button down and up on later frames (as a player's)
func click(game: Node, path: String) -> void:
	apply(game, {"point": path})
	await game.get_tree().process_frame
	await game.get_tree().process_frame
	apply(game, {"mouse": true})
	await game.get_tree().process_frame
	await game.get_tree().process_frame
	apply(game, {"mouse": false})
	await game.get_tree().process_frame


## lane ONLINE-5: a click on start spot `n` of the MAP tab's map window (the pointer to its centre, then the button down and up, as a player's)
func spot(game: Node, n: int) -> void:
	apply(game, {"start_spot": n})
	await game.get_tree().process_frame
	await game.get_tree().process_frame
	apply(game, {"mouse": true})
	await game.get_tree().process_frame
	await game.get_tree().process_frame
	apply(game, {"mouse": false})
	await game.get_tree().process_frame


## lane RULESOV1: the RULES tab of the staging room as drawn: every rule row (the movie's RuleComboBox / RuleCheckBox placeholders) lies above the
## player list's first row (the owner's 2026-10-29 screenshot: the server browser's rule rows drawn over the player list with their old values).
## Prints the rows and returns false when one is over the list
func rules_check(game: Node, tag: String) -> bool:
	var list_top := INF
	var rows := []
	for e in game._shell.gadget_draw_list():
		var root := str(e.get("root_name", ""))
		var rect: Rect2 = e.get("root_rect", Rect2())
		if root == "0/Player":
			list_top = minf(list_top, rect.position.y)
		elif root.begins_with("RuleComboBox") or root.begins_with("RuleCheckBox"):
			if not rows.has(rect):
				rows.append(rect)
	var over := rows.filter(func(r: Rect2) -> bool: return r.end.y > list_top)
	print("GAME RULES CHECK %s: %d rule rows drawn, the player list from y %s, %d over it %s" % [tag, rows.size(), str(list_top), over.size(), str(over)])
	return not rows.is_empty() and list_top != INF and over.is_empty()


func apply(game: Node, spec: Dictionary) -> void:
	var r: Dictionary = game._shell.online_apply(spec)
	print("GAME ONLINE WALK %s -> %s" % [JSON.stringify(spec), "ok" if r.ok else str(r.errors)])


## --online-walk=host|join: the online screens driven through the movies' own commands (the proof screenshots and the headless end-to-end test)
func run(game: Node) -> void:
	while not game._menu_revealed:
		await game.get_tree().process_frame
	await game._wait_seconds(1.0)
	await game._wait_seconds(2.0) # lane ONLINECOUNT-1: the count's answer
	shot(game, "main-menu")
	print("GAME ONLINE WALK: the main menu's Online")
	game._shell.shell_fscommand("AptMainMenu::OnlineButtonPressed", "")
	# A second session with the kept lobby credential opens straight on Home; only a fresh session needs the Login movie.
	if not await wait(game, "the sign-in page or the kept session", func(st):
			return st.get("page", "") == "OnlineLogin" or (st.get("page", "") == "OnlineHome" and st.get("signed_in", false)), 240):
		return end(game, false)
	if game._shell.online_status().get("page", "") == "OnlineLogin":
		if not await wait(game, "the nickname field", func(_st):
			for gadget in game._shell.list_gadgets():
				if gadget.get("name", "") == "OnlineLogin::Nickname" and not gadget.get("hidden", true):
					return true
			return false, 30.0):
			return end(game, false)
		shot(game, "login")
		# lane ONLINEMENU-1: the nickname field is made by the page's own InitGadgets some frames after the page shows: retried until it exists (10 s)
		var nick: String = game._online_name if not game._online_name.is_empty() else ("Host" if game._online_walk == "host" else "Joiner")
		var nick_until := Time.get_ticks_msec() + 10000
		while true:
			var r: Dictionary = game._shell.online_apply({"nickname": nick})
			if r.ok or Time.get_ticks_msec() > nick_until:
				print("GAME ONLINE WALK {\"nickname\":\"%s\"} -> %s" % [nick, "ok" if r.ok else str(r.errors)])
				break
			await game._wait_seconds(0.25)
		apply(game, {"command": "AptOnline::Login::Login"})
	if not await wait(game, "the home page", func(st): return st.get("signed_in", false) and st.get("page", "") == "OnlineHome", 240):
		return end(game, false)
	await wait(game, "the message of the day", func(st): return not st.get("motd", []).is_empty() and st.motd[0] != "...", 80)
	await game._wait_seconds(2.0)
	shot(game, "home")
	print("GAME ONLINE WALK motd: ", game._shell.online_status().get("motd", []))
	if game._online_walk == "social":
		var walk: RefCounted = load("res://tests/social_walk.gd").new()
		return end(game, await walk.run(game))
	if game._online_walk == "friends": # lane ONLINEMENU-1: the FRIENDS page walk (the owner's video): --friends-code=<a friend's code>
		var fwalk: RefCounted = load("res://tests/friends_walk.gd").new()
		return end(game, await fwalk.run(game, game._friends_code))
	if game._online_walk == "rejoin":
		await _rejoin(game)
		return
	if game._online_walk == "warrejoin":
		await _war_rejoin(game)
		return
	if game._online_walk == "hub":
		await _hub(game)
		return
	if game._online_walk in ["warhost", "warjoin"]:
		print("GAME ONLINE WAR entering strategic page")
		var walked: bool = await load("res://tests/online_war_walk.gd").new().run(game, game._online_walk == "warhost")
		if not walked:
			end(game, false)
		return
	if game._online_walk == "qm":
		await _qm(game)
		return
	await click(game, "Toggles.ButtonNav.OpenPlay") # the shell's nav button
	if not await wait(game, "Open Play", func(st): return st.get("page", "") == "OnlineOpenPlay" and int(st.get("state", -1)) == 2, 240):
		return end(game, false)
	await game._wait_seconds(2.0)
	if game._online_walk == "host":
		shot(game, "openplay-empty")
		# lane RULESOV1: the server browser's own RULES tab first (its rule rows are the staging room's until the room files its own)
		await click(game, "*TabButtons.RulesTab")
		await game._wait_seconds(2.0)
		shot(game, "openplay-rules")
		await click(game, "*Controls.CreateGame") # the page's Create Game (the movie opens its pop-up: AptOnline::OnOpenCreateDialog)
		await game._wait_seconds(10.0)
		apply(game, {"game_name": "%s's test game" % str(game._shell.online_status().get("name", "Host")), "game_password": game._online_password})
		await game._wait_seconds(0.5)
		shot(game, "create")
		for _try in 10:
			await click(game, "*CreateGamePopup.Accept")
			await game._wait_seconds(4.0)
			if game._shell.online_status().get("in_game", false):
				break
		if not await wait(game, "the staging room", func(st): return st.get("in_game", false) and int(st.get("state", -1)) == 6, 240):
			return end(game, false)
		await game._wait_seconds(2.0)
		shot(game, "staging-host")
		var players: int = game._online_players
		# lane ONLINE-5: once the other players are in, Play Game before anyone is ready: refused by name, and every player reads why in the chat
		if await wait(game, "%d players in the room" % players, func(st):
				var joined := 0
				for line in st.get("chat", []):
					joined += 1 if str(line).ends_with(" joined") else 0
				return joined >= players - 1, 180.0):
			apply(game, {"chat_tab": true})
			await game._wait_seconds(1.0)
			await click(game, "*LowerButtons_Host.PlayGame")
			if await wait(game, "the start refused while a player is not ready", func(st): return not (st.get("start_refusals", []) as Array).is_empty(), 120):
				print("GAME ONLINE WALK start refused: ", game._shell.online_status().get("start_refusals", []))
				await game._wait_seconds(1.5)
				shot(game, "staging-start-refused")
			# the host's start position: the MAP tab's map, a click on its first spot
			await click(game, "*TabButtons.MapTab")
			if await wait(game, "the map's start spots", func(st): return int(st.get("start_spots", 0)) > 0, 120):
				await spot(game, 0)
				await wait(game, "the host's start position", func(st): return int((st.get("start_pos", []) as Array)[0]) == 0, 120)
				await wait(game, "every player's start position", func(st):
						var n := 0
						for p in st.get("start_pos", []):
							n += 1 if int(p) >= 0 else 0
						return n >= mini(players, int(st.get("start_spots", 0))), 30.0)
				await game._wait_seconds(1.0)
				shot(game, "staging-map-host")
				print("GAME ONLINE WALK start positions: ", game._shell.online_status().get("start_pos", []))
			# the RULES tab (the host's rule rows), for the comparison with retail's
			await click(game, "*TabButtons.RulesTab")
			await game._wait_seconds(1.5)
			shot(game, "staging-rules-host")
			if not rules_check(game, "host"):
				return end(game, false)
			# lane ONLINEMENU-1: the CONNECTIONS screen (each player's link to the relay in RotWK's grid), then its own Done back to the room
			await click(game, "*LowerButtons_Host.Connections")
			await game._wait_seconds(4.0)
			shot(game, "connections")
			await click(game, "*MainButtons.Done")
			await game._wait_seconds(2.0)
			# SOCIAL-1 (landed by lane ONLINEMENU-1): the frame's MESSENGER button opens RotWK's Messenger over the room
			apply(game, {"command": "AptMessenger::OnMessengerBttn"})
			await game._wait_seconds(3.0)
			shot(game, "messenger-friends")
			apply(game, {"command": "AptMessenger::OnMessengerBttn"})
			await game._wait_seconds(2.0)
		if not await wait(game, "%d players ready" % players, func(st):
				var ready: Array = st.get("ready", [])
				var n := 0
				for i in range(ready.size()):
					n += 1 if ready[i] or i == int(st.get("slot", -1)) else 0
				return n >= players, 180.0):
			return end(game, false)
		apply(game, {"chat_tab": true})
		await game._wait_seconds(2.0)
		shot(game, "staging-ready")
		apply(game, {"command": "AptOnline::CustomMatch::PlayGame"})
		await game._wait_seconds(0.3)
		shot(game, "connecting")
		# no relay: the lobby refuses the START and the player is told (docs/ONLINE.md section 5 step 5); with one the game starts
		if not await wait(game, "the START or its refusal", func(st): return not st.get("boxes", []).is_empty() or game._net_state != "", 240):
			return end(game, false)
		if game._net_state == "":
			await game._wait_seconds(2.0)
			shot(game, "no-relay")
			print("GAME ONLINE WALK boxes: ", game._shell.online_status().get("boxes", []))
			return end(game, str(game._shell.online_status().get("boxes", [])).contains("no_relay"))
		print("GAME ONLINE WALK: the START arrived: the game loads")
		return
	# join. Lane ONLINEMENU-1: the list is the lobby's at the page's entry and at each REFRESH (retail's GameSpy list came live): the walk presses
	# the page's own Refresh every 4 s while the host's room is not listed yet (it may be made after this page opened)
	var open_game := func(st):
		for r in st.get("games", []):
			if not str(r).ends_with("|watch") and not str(r).ends_with("|rejoin"):
				return true
		return false
	var game_listed := false
	for attempt in 15:
		if await wait(game, "an open game in the list", open_game, 32):
			game_listed = true
			break
		apply(game, {"command": "AptOnline::CustomMatch::Refresh"})
	if not game_listed:
		return end(game, false)
	apply(game, {"command": "GameSorter::OnSortName"})
	await game._wait_seconds(1.5)
	shot(game, "browser")
	print("GAME ONLINE WALK games: ", game._shell.online_status().get("games", []))
	# the first open game (a live lobby also lists running games: their WATCH / REJOIN rows are not joined here)
	var join_row := 0
	var listed: Array = game._shell.online_status().get("games", [])
	for i in range(listed.size()):
		if not str(listed[i]).ends_with("|watch") and not str(listed[i]).ends_with("|rejoin"):
			join_row = i
			break
	apply(game, {"select_row": join_row})
	apply(game, {"command": "AptOnline::CustomMatch::JoinGame"})
	# lane UBERJOIN-1: a game in the other performance mode asks first (the game's Yes / No box); the walk answers Yes
	if str(listed[join_row]).ends_with("|uber") != (game._world.simulation_profile() == "uber"):
		if not await wait(game, "the performance mode box", func(st): return str(st.get("boxes", [])).contains("mode-switch"), 120):
			return end(game, false)
		await game._wait_seconds(1.5)
		shot(game, "mode-box")
		print("GAME ONLINE WALK mode box: ", game._shell.online_status().get("boxes", []))
		apply(game, {"box": "Yes"})
	if not game._online_password.is_empty():
		if not await wait(game, "the password prompt", func(st): return int(st.get("state", -1)) == 10, 120):
			return end(game, false)
		await game._wait_seconds(1.0)
		apply(game, {"game_password": game._online_password})
		shot(game, "password")
		apply(game, {"command": "AptOnline::CustomMatch::AcceptJoinGame"})
	# lane JOINVER-1: a game of another build: the refusal box (both builds in plain words), then its DETAILS (the profile ids, copied)
	await wait(game, "the staging room or a build refusal", func(st): return st.get("in_game", false) or str(st.get("boxes", [])).contains("profile|"), 15.0)
	if str(game._shell.online_status().get("boxes", [])).contains("profile|"):
		await game._wait_seconds(1.5)
		shot(game, "join-refused")
		apply(game, {"join_details": true})
		await game.get_tree().process_frame
		await game.get_tree().process_frame
		apply(game, {"mouse": true})
		await game.get_tree().process_frame
		await game.get_tree().process_frame
		apply(game, {"mouse": false})
		await game._wait_seconds(1.5)
		shot(game, "join-details")
		print("GAME ONLINE WALK join refused for another build: ", game._shell.online_status().get("boxes", []))
		return end(game, false)
	if not await wait(game, "the staging room", func(st): return st.get("in_game", false) and int(st.get("state", -1)) == 12, 30.0):
		return end(game, false)
	await game._wait_seconds(2.0)
	apply(game, {"chat": "Hello from the joiner"}) # the chat entry's line, sent as AptMpChat::Send does (through the lobby)
	# lane ONLINE-5: ready through the row's own Ready box (the movie's button, as a player's click). Another player's join or change unreadies
	# everyone (the lobby), so the box is pressed again whenever it is unchecked, until the START comes
	var own_ready := func(st): return (st.get("ready", []) as Array)[int(st.get("slot", 0))]
	await game._wait_seconds(1.0)
	# the joiner's start position: the MAP tab's map, a click on the spot of its own slot number (when the map has that many)
	var own_slot := int(game._shell.online_status().get("slot", 0))
	await click(game, "*TabButtons.MapTab")
	if await wait(game, "the map's start spots", func(st): return int(st.get("start_spots", 0)) > 0, 120):
		if own_slot < int(game._shell.online_status().get("start_spots", 0)):
			await spot(game, own_slot)
			await wait(game, "the joiner's start position", func(st): return int((st.get("start_pos", []) as Array)[own_slot]) == own_slot, 120)
		await game._wait_seconds(1.0)
		shot(game, "staging-map-join")
	await click(game, "*TabButtons.ChatTab")
	await game._wait_seconds(1.0)
	shot(game, "staging-join-unready")
	await click(game, "*~%d.Ready" % int(game._shell.online_status().get("slot", 0)))
	if not await wait(game, "ready", own_ready, 120):
		return end(game, false)
	await game._wait_seconds(2.0)
	shot(game, "staging-join")
	# the joiner waits for the START (or the host's refusal: then nothing comes; the walk ends after a while)
	var until := Time.get_ticks_msec() + 90000
	while Time.get_ticks_msec() < until:
		if game._net_state != "":
			print("GAME ONLINE WALK: the START arrived: the game loads")
			return
		var st: Dictionary = game._shell.online_status()
		if st.get("in_game", false) and not own_ready.call(st):
			print("GAME ONLINE WALK: unreadied by a change in the room: the Ready box again")
			await click(game, "*~%d.Ready" % int(st.get("slot", 0)))
			await wait(game, "ready again", own_ready, 120)
		await game._wait_seconds(0.5)
	end(game, true)


## --online-walk=rejoin (lane ONLINE-4): the game restarted after a crash; signed in with the kept session (above), the running game is offered: the
## offer's box (No), the REJOIN row of Open Play, Join Game, then the catch-up (--net-shot-rejoin) and the game
func _rejoin(game: Node) -> void:
	if not await wait(game, "the rejoin offer", func(st): return str(st.get("boxes", [])).contains("rejoin-offer"), 240):
		return end(game, false)
	await game._wait_seconds(2.0)
	shot(game, "rejoin-offer")
	apply(game, {"box": "No"}) # the player looks at the server browser first
	await game._wait_seconds(1.0)
	await click(game, "Toggles.ButtonNav.OpenPlay")
	if not await wait(game, "the REJOIN row", func(st):
			for r in st.get("games", []):
				if str(r).ends_with("|rejoin"):
					return true
			return false, 30.0):
		return end(game, false)
	await game._wait_seconds(2.0)
	var rows: Array = game._shell.online_status().get("games", [])
	var row := 0
	for i in range(rows.size()):
		if str(rows[i]).ends_with("|rejoin"):
			row = i
	apply(game, {"select_row": row})
	await game._wait_seconds(0.5)
	shot(game, "rejoin-row")
	await click(game, "*Controls.JoinGame") # the page's own Join Game: the rejoin START
	if not await wait(game, "the rejoin START", func(_st): return game._net_state != "", 240):
		return end(game, false)
	print("GAME ONLINE WALK: the rejoin START arrived: catching up")


## --online-walk=warrejoin (WOTR2 S-4075): a War of the Ring player whose game crashed starts again with its kept session. RotWK has no reconnect, so
## the running war is listed as the player's (/v1/mine) but never offered: no Yes / No box, and no REJOIN or WATCH row on the strategic page
func _war_rejoin(game: Node) -> void:
	if not await wait(game, "the running war in /v1/mine", func(st): return not st.get("running", []).is_empty(), 60):
		return end(game, false)
	var war_id := str(game._shell.online_status().get("running", [])[0])
	await game._wait_seconds(10.0) # the offer would come with the sign-in's /v1/mine
	var offered: bool = str(game._shell.online_status().get("boxes", [])).contains("rejoin-offer")
	await click(game, "Toggles.ButtonNav.Strategic")
	if not await wait(game, "OnlineStrategic", func(st): return st.get("page", "") == "OnlineStrategic" and int(st.get("state", -1)) == 2, 60):
		return end(game, false)
	await game._wait_seconds(10.0) # a few list polls
	var rows: Array = game._shell.online_status().get("games", [])
	var listed := false
	for r in rows:
		listed = listed or str(r).ends_with("|rejoin") or str(r).ends_with("|watch")
	print("GAME ONLINE WAR REJOIN %s: running %s, offered %s, rows %s" % ["ok" if not offered and not listed else "FAILED", war_id, str(offered), str(rows)])
	end(game, not offered and not listed)


## --online-walk=hub (lane ONLINEHUB-1): the TOURNAMENT page (RotWK's OnlineQuickMatch.swf: Quick Match and the tournaments) and the STATS page
## (Stats.swf: the player's own statistics and the community's), each captured (--online-shots)
func _hub(game: Node) -> void:
	await click(game, "Toggles.ButtonNav.Profile")
	if not await wait(game, "the STATS page", func(st): return st.get("page", "") == "Stats", 240):
		return end(game, false)
	await game._wait_seconds(3.0)
	await click(game, "*TabButtons.OpenPlay")
	await game._wait_seconds(1.0)
	game._shell.shell_fscommand("Stats::OnSelectFaction", "0")
	await game._wait_seconds(1.5)
	shot(game, "stats-yours")
	print("GAME ONLINE WALK your stats: ", game._shell.platform_status().get("stats_rows", []))
	await click(game, "*TabButtons.Tournament")
	await game._wait_seconds(3.0)
	shot(game, "stats-community")
	print("GAME ONLINE WALK community stats: ", game._shell.platform_status().get("stats_rows", []))
	await click(game, "Toggles.ButtonNav.QuickMatch")
	if not await wait(game, "the TOURNAMENT page", func(st): return st.get("page", "") == "OnlineQuickMatch", 240):
		return end(game, false)
	await game._wait_seconds(3.0)
	var ps: Dictionary = game._shell.platform_status()
	if not (ps.get("tournaments", []) as Array).is_empty():
		game._shell.platform_apply({"tournament_select": (ps.tournaments as Array).size() - 1})
		await game._wait_seconds(2.0)
	shot(game, "tournament")
	print("GAME ONLINE WALK tournaments: ", game._shell.platform_status().get("tournaments", []), " details: ", game._shell.platform_status().get("details", []))
	if not (ps.get("tournaments", []) as Array).is_empty():
		game._shell.platform_apply({"tournament_action": 0})
		await game._wait_seconds(1.0)
		game._shell.platform_apply({"tournament_action": 0})
		await game._wait_seconds(1.5)
		shot(game, "tournament-register")
		apply(game, {"box": "No"})
		await game._wait_seconds(1.0)
	await click(game, "*JoinGame")
	await wait(game, "the search", func(_st): return str(game._shell.platform_status().get("qm_state", "")) == "searching", 120)
	await game._wait_seconds(2.5)
	shot(game, "quickmatch-searching")
	await click(game, "*navSearching.Cancel")
	await game._wait_seconds(1.5)
	end(game, true)


## --online-walk=qm (lane ONLINEHUB-1): sign in, the TOURNAMENT page, the Army (--online-qm-side=N, the combo's entry), JOIN GAME; the platform's
## match makes the private room (the match's host) or joins it (the others), everyone readies, the host starts: the game then loads and plays as any
## online game (--net-frames, --net-script). Two clients against one lobby, relay and platform: tools/net/onlinehub1_qm.sh
func _qm(game: Node) -> void:
	await click(game, "Toggles.ButtonNav.QuickMatch")
	if not await wait(game, "the TOURNAMENT page", func(st): return st.get("page", "") == "OnlineQuickMatch", 240):
		return end(game, false)
	await game._wait_seconds(2.0)
	if game._online_qm_side >= 0:
		print("GAME ONLINE WALK army: ", game._shell.platform_apply({"qm_side": game._online_qm_side}))
	print("GAME ONLINE WALK choices: ", game._shell.platform_status().get("choices", ""))
	shot(game, "qm")
	await click(game, "*JoinGame")
	if not await wait(game, "the search", func(_st): return str(game._shell.platform_status().get("qm_state", "")) == "searching", 240):
		print("GAME ONLINE WALK QM: ", game._shell.platform_status())
		return end(game, false)
	shot(game, "qm-searching")
	var until := Time.get_ticks_msec() + 180000
	var room := ""
	while Time.get_ticks_msec() < until:
		if game._net_state != "":
			print("GAME ONLINE WALK QM: the START arrived: the game loads (match %s, %s)" % [str(game._hub_online.get("match", "")), room])
			return
		var ps: Dictionary = game._shell.platform_status()
		if str(ps.get("room", "")) != room:
			room = str(ps.get("room", ""))
			print("GAME ONLINE WALK QM room: %s (%s): %s" % [room, "host" if ps.get("room_host", false) else "joiner", ps.get("status", "")])
			if room == "in_room":
				shot(game, "qm-room")
			elif room == "failed":
				return end(game, false)
		await game._wait_seconds(0.25)
	print("GAME ONLINE WALK QM timeout: ", game._shell.platform_status())
	end(game, false)


func end(game: Node, ok: bool) -> void:
	print("GAME ONLINE WALK RESULT: %s" % ("ok" if ok else "FAILED"))
	game.get_tree().quit(0 if ok else 1)
