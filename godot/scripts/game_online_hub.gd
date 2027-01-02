extends RefCounted
## lanes ONLINE-2 / ONLINE-4 / ONLINEHUB-1 / ONLINECOUNT-1: online lobby & screens bootstrap, platform API client,
## game record persistence/reporting, online player count / ping corner status, and START dispatch.
## Extracted from game.gd (Phase 2c-5); takes the game controller node as a parameter (never stored on self, avoiding RefCounted cycles).

const OnlineStats := preload("res://scripts/online_stats.gd") # lane ONLINECOUNT-1

var _platform_sharing := true


# ---- lane ONLINE-2: an online game (the lobby service's START, the relay) ------------------------------------------------------------------------------

func online_open(game: Node) -> void:
	game._online = load("res://scripts/online_lobby.gd").new()
	game._online.lobby_url = game._online_lobby if not game._online_lobby.is_empty() else OS.get_environment("OPENBFME_LOBBY")
	game._online.player_name = game._online_name if not game._online_name.is_empty() else (game._net_name if game._net_name != "Joiner" else "Player")
	game._online.token = OS.get_environment("OPENBFME_LOBBY_TOKEN")
	game._online.profile = game._world.net_profile_digest()
	game._online.mode = "uber" if game._world.simulation_profile() == "uber" else "normal" # lane UBERJOIN-1
	game._online.join_id = game._online_join
	game._online.invite_id = game._online_invite
	game._online.rejoin = game._online_rejoin # lane ONLINE-3
	game._online.spectate = game._online_spectate
	if game._online_host:
		var slots: Array = []
		for spec in game._online_slots.split(";"):
			var f: PackedStringArray = spec.split(":")
			var slot := {"state": f[0]}
			if f.size() >= 4:
				slot.merge({"faction": int(f[1]), "color": slots.size(), "startPos": int(f[2]), "team": int(f[3])})
			slots.append(slot)
		game._online.host_setup = {"name": "%s's game" % game._online.player_name, "players": game._online_players,
			"setup": {"map": game._map_key, "startingCash": 1500, "slots": slots}}
	game._online.started.connect(game._on_online_started)
	game._online.failed.connect(func(m: String): game._fail("online: " + m))
	game._online.build_refused.connect(game._on_online_build_refused) # lane JOINVER-1
	game._online.notice.connect(func(m: String): Release._message(m, "Online notice", "", false))
	online_report_panel(game, game._online.lobby_url)
	game._online.report_context.connect(func(context: Dictionary): game._online_reports.set_context(context))
	game.add_child(game._online)
	print("GAME ONLINE lobby %s, profile %s, %s" % [game._online.lobby_url, game._online.profile, "rejoin" if game._online_rejoin else ("spectate " + game._online_join) if game._online_spectate else ("join " + game._online_join) if not game._online_join.is_empty() else "host"])
	game._online.begin()


# ---- lane ONLINEHUB-1: the platform API, the game records and the results ----------------------------------------------------------------------

func _platform_base_url(game: Node) -> String:
	if not game._platform_url.is_empty():
		return game._platform_url
	var env := OS.get_environment("OPENBFME_PLATFORM")
	if not env.is_empty():
		return env
	var configured: String = str(game._shell.get_options().get("OpenBFMEPlatformUrl", ""))
	return configured if not configured.is_empty() else game.PLATFORM_DEFAULT_URL


## the install id (platform-api.md: 128 random bits, made once, kept in the user data folder); never printed whole
func _platform_install_id(game: Node) -> String:
	if FileAccess.file_exists(game.INSTALL_ID_FILE):
		var kept := FileAccess.get_file_as_string(game.INSTALL_ID_FILE).strip_edges()
		var ok := kept.length() == 32
		for c in kept:
			ok = ok and "0123456789abcdef".contains(c)
		if ok:
			return kept
		printerr("GAME PLATFORM the kept install id is not 32 hex digits: a new one is made")
	var id := Crypto.new().generate_random_bytes(16).hex_encode()
	var f := FileAccess.open(game.INSTALL_ID_FILE, FileAccess.WRITE)
	if f == null:
		printerr("GAME PLATFORM the install id could not be kept: ", error_string(FileAccess.get_open_error()))
	else:
		f.store_string(id)
	return id


## the client metadata every platform write carries (docs/PLATFORM_API.md): windows / linux / macos and the game's version tag, sent exactly (1 .. 64
## characters; "" when the platform is none of the three: the platform client then refuses every write by name)
func _platform_client_name() -> String:
	match OS.get_name():
		"Windows":
			return "windows"
		"Linux":
			return "linux"
		"macOS":
			return "macos"
	return ""


func _platform_client_version() -> String:
	var v: String = str(Release.info.version()) if Release.info != null else ""
	return v.substr(0, 64) if not v.is_empty() else "unknown"


func _share_results(game: Node) -> bool:
	return str(game._shell.get_options().get("OpenBFMEShareResults", "yes")).to_lower() != "no"


## the records of the games this installation played (the STATS pages) and the platform client with its transport. Nothing is sent from here: a
## request goes out only when the player opens an online page or a LAN / online game ends (and shares results)
func platform_setup(game: Node) -> void:
	if game._platform_ready:
		return
	game._platform_ready = true
	var text := FileAccess.get_file_as_string(game.RECORDS_FILE) if FileAccess.file_exists(game.RECORDS_FILE) else ""
	var rr: Dictionary = game._shell.set_game_records(text)
	print("GAME RECORDS: %d games recorded, %d lines refused" % [int(rr.get("count", 0)), (rr.get("rejected", []) as Array).size()])
	for why in rr.get("rejected", []):
		printerr("GAME RECORDS refused: ", why)
	platform_configure(game)
	var url := _platform_base_url(game)
	game._platform_http = load("res://scripts/online_http.gd").new()
	game._platform_http.name = "PlatformHttp"
	game._platform_http.kind = "platform"
	game._platform_http.shell = game._shell
	game._platform_http.lobby_url = url
	game.add_child(game._platform_http)
	print("GAME PLATFORM: %s" % url)


func platform_configure(game: Node) -> void:
	var name: String = game._online_saved_name if not game._online_saved_name.is_empty() else str(game._shell.get_options().get("OpenBFMEOnlineName", ""))
	var opts := {"base_url": _platform_base_url(game), "install": _platform_install_id(game), "nick": name, "share_results": _share_results(game),
		"client_platform": _platform_client_name(), "client_version": _platform_client_version()}
	if not OS.get_environment("OPENBFME_PLATFORM_RETRY_S").is_empty():
		opts["result_retry_s"] = int(OS.get_environment("OPENBFME_PLATFORM_RETRY_S")) # the tests' short retry (tools/platform_fake/test_onlinehub1_game.py)
	var r: Dictionary = game._shell.set_platform(opts)
	if not r.get("ok", false):
		printerr("GAME PLATFORM error: ", r.get("error", ""))


func platform_tick(game: Node) -> void:
	# the Options row "Share my game results for statistics": turned off, the results queued or waiting for their retry are dropped at once
	var share := _share_results(game)
	if share != _platform_sharing:
		_platform_sharing = share
		game._shell.set_share_results(share)
		print("GAME PLATFORM sharing results: ", share)
	for e in game._shell.platform_events():
		if e.kind == "result_sent":
			print("GAME PLATFORM result sent: game %s" % e.id)
		elif e.kind == "result_dropped":
			printerr("GAME PLATFORM result not sent: game %s: %s" % [e.id, e.text])


## what the score screen will record: the kind of game and its id (a LAN game's id is the same on every peer: made from the shared start message)
func hub_begin(game: Node, message: Dictionary) -> void:
	game._game_start_unix = int(Time.get_unix_time_from_system())
	game._last_game_online = not game._hub_online.is_empty() # DEVINPR-1 (review of WP-C)
	if not game._hub_online.is_empty():
		game._hub_kind = "online"
		game._hub_game_id = str(game._hub_online.get("id", ""))
		game._hub_online = {}
	elif game._game_kind == "lan":
		game._hub_kind = "lan"
		var names := PackedStringArray()
		for sl in message.get("slots", []):
			names.append(str(sl.get("name", "")))
		game._hub_game_id = "lan-" + ("%s|%s|%s" % [str(message.get("seed", 0)), str(message.get("map", "")), "|".join(names)]).sha256_text().substr(0, 32)
	elif game._game_kind == "skirmish" or game._game_kind == "restart":
		game._hub_kind = "skirmish"
		game._hub_game_id = "sk-" + Crypto.new().generate_random_bytes(8).hex_encode()
	else:
		game._hub_kind = ""
		game._hub_game_id = ""


## the score screen opened: the game is recorded (user://game_records.jsonl) and, for a LAN or online game the player shares, reported in the background
func record_finished_game(game: Node, r: Dictionary) -> void:
	var base: Dictionary = r.get("record", {})
	if base.is_empty() or game._hub_kind.is_empty() or not game._platform_ready:
		print("GAME RECORD: not recorded (%s)" % ("an observer, a replay or no game record" if base.is_empty() else "not a skirmish, LAN or online game"))
		return
	base["id"] = game._hub_game_id
	base["kind"] = game._hub_kind
	base["mode"] = game._world.simulation_profile() if game._world.has_method("simulation_profile") else "faithful"
	base["end"] = int(Time.get_unix_time_from_system())
	base["start"] = mini(game._game_start_unix, base.end - int(base.get("duration_s", 0))) # the service: duration_s is at most end - start + 300
	platform_configure(game) # the share option as it is now
	var res: Dictionary = game._shell.record_game(JSON.stringify(base))
	game._hub_kind = ""
	if not res.get("ok", false):
		printerr("GAME RECORD error: ", res.get("error", ""))
		return
	if FileAccess.file_exists(game.RECORDS_FILE) and FileAccess.get_file_as_bytes(game.RECORDS_FILE).size() > game.RECORDS_FILE_MAX:
		var lines := FileAccess.get_file_as_string(game.RECORDS_FILE).split("\n", false)
		var keep := lines.slice(lines.size() / 2)
		var w := FileAccess.open(game.RECORDS_FILE, FileAccess.WRITE)
		if w != null:
			w.store_string("\n".join(keep) + "\n")
	var f := FileAccess.open(game.RECORDS_FILE, FileAccess.READ_WRITE if FileAccess.file_exists(game.RECORDS_FILE) else FileAccess.WRITE)
	if f == null:
		printerr("GAME RECORD error: %s cannot be written: %s" % [game.RECORDS_FILE, error_string(FileAccess.get_open_error())])
		return
	f.seek_end()
	f.store_string(str(res.line) + "\n")
	print("GAME RECORD %s (%s): %s" % [base.id, base.kind, "reported" if res.get("reported", false) else "not reported: " + str(res.get("not_reported", ""))])


# ---- lane ONLINE-4: the online screens (OnlineShell.apt on the lobby service) -----------------------------------------------------------------------------

## The lobby the online screens use: --online-lobby, OPENBFME_LOBBY, Options.ini's OpenBFMEOnlineLobby, then the release default
func online_lobby_url(game: Node) -> String:
	if not game._online_lobby.is_empty():
		return game._online_lobby
	var env := OS.get_environment("OPENBFME_LOBBY")
	if not env.is_empty():
		return env
	var opts: Dictionary = game._shell.get_options()
	var configured: String = str(opts.get("OpenBFMEOnlineLobby", ""))
	return configured if not configured.is_empty() else game.ONLINE_DEFAULT_LOBBY


## The main menu's Online (RW 0x91D7A3 pushes OnlineShell.apt): the shell's lobby client, its HTTP transport, then the screens
func open_online_shell(game: Node) -> void:
	game._sync_simulation_profile() # the lobby compares the profile identity at the join
	var url := online_lobby_url(game)
	var name: String = game._online_name if not game._online_name.is_empty() else str(game._shell.get_options().get("OpenBFMEOnlineName", ""))
	game._online_saved_name = name
	# lane ONLINE-4: ONLINE-3's kept lobby session (a restarted game signs in as the same player: the screens offer its running game's Rejoin)
	var session := ""
	if FileAccess.file_exists(game.ONLINE_SESSION_FILE):
		session = FileAccess.get_file_as_string(game.ONLINE_SESSION_FILE).strip_edges()
	game._online_saved_session = session
	var options: Dictionary = load("res://scripts/online_identity.gd").identity()
	if options.has("error"):
		game._fail("online screens: " + str(options.error))
		return
	options.merge({"lobby_url": url, "remembered_name": name, "session_token": session, "build": load("res://scripts/online_identity.gd").build_info()})
	var r: Dictionary = game._shell.set_online(game._world, options)
	if not r.ok:
		game._fail("online screens: " + str(r.get("error", "")))
		return
	if game._online_http != null:
		game._online_http.queue_free()
	game._online_http = load("res://scripts/online_http.gd").new()
	game._online_http.name = "OnlineHttp"
	game._online_http.shell = game._shell
	game._online_http.lobby_url = url
	game.add_child(game._online_http)
	online_report_panel(game, url)
	if game._online_social != null:
		game._online_social.queue_free()
	game._online_social = load("res://scripts/online_social.gd").new()
	game._online_social.shell = game._shell
	game._online_social.reports = game._online_reports
	game.add_child(game._online_social)
	print("GAME ONLINE screens: lobby %s (online play is a test feature)" % url)
	_online_test_note(game)
	if not game._shell.shell_push("OnlineShell.apt"):
		game._fail("the shell refused OnlineShell.apt: " + str(game._shell.get_shell_report().errors))


func online_report_panel(game: Node, url: String) -> void:
	if game._online_reports != null and game._online_reports.lobby_url == url:
		return
	if game._online_reports != null:
		game._online_reports.queue_free()
	game._online_reports = load("res://scripts/online_reports.gd").new()
	game._online_reports.lobby_url = url
	game.add_child(game._online_reports)


## The whole Online menu is a test feature (docs/PLAYING.md): a note in the top left corner says so while its screens are up (the retail screens keep
## that corner free; the version corner is top right)
func _online_test_note(game: Node) -> void:
	if game._online_note != null:
		return
	game._online_note = CanvasLayer.new()
	game._online_note.layer = 100
	game._online_note.name = "OnlineTestNote"
	var label := Label.new()
	label.name = "Note"
	label.text = "Online play is a test feature"
	label.mouse_filter = Control.MOUSE_FILTER_IGNORE
	label.set_meta("game_text", true) # the game's own text (not a developer overlay)
	game._online_note.add_child(label)
	game.add_child(game._online_note)
	game._style_menu_texts() # lane MENUFIX-1: the menus' look, in the top left corner under the fps counter's line


## lane ONLINECOUNT-1: "N players online" (scripts/online_stats.gd). The main menu shows it in its own line, the online menu's pages under the test-feature note;
## the count is asked for only while one of those is on top, never in a game, and not at all when the player turned it off
func online_count_tick(game: Node) -> void:
	var stack: PackedStringArray = game._shell.shell_stack()
	if game._shell.online_status().get("signed_in", false):
		if game._stats != null:
			game._stats.set_mode("")
		var social: Dictionary = game._shell.online_social_status()
		var stats: Dictionary = social.get("stats", {})
		if stats.has("players") and not str(social.get("seq", "")).is_empty():
			game._shell.online_set_counts(stats) # the home page's fields: a signed-in player's counts come with the social answers
		var text := OnlineStats.line(stats, stats.has("games_open")) if not str(social.get("seq", "")).is_empty() and stats.has("players") and stack.has("OnlineShell.apt") and game._stats_off.is_empty() else ""
		var ping := _online_ping_line(game) if stack.has("OnlineShell.apt") else ""
		if not ping.is_empty():
			text = ping if text.is_empty() else text + "\n" + ping
		# lane ONLINEMENU-1: what waits in the Messenger (friend requests, invites, unread chat) or the last friends result (scripts/online_social.gd)
		var social_line: String = game._online_social.corner_line() if game._online_social != null and stack.has("OnlineShell.apt") else ""
		if not social_line.is_empty():
			text = social_line if text.is_empty() else text + "\n" + social_line
		if (game._stats_label != null and game._stats_label.text != text) or (game._stats_label == null and not text.is_empty()):
			online_count_show(game, text)
		return
	var mode := ""
	if game._menu_revealed and stack.size() > 0:
		# the staging room (the player is in a game of the lobby) shows no count and asks nothing: its own polls keep the player counted
		mode = ("" if game._shell.online_status().get("in_game", false) else "online") if stack.has("OnlineShell.apt") else ("menu" if stack[-1] == "MainMenu.apt" else "")
	if game._stats == null:
		if mode.is_empty() or not game._stats_off.is_empty():
			return
		var named: bool = not game._online_lobby.is_empty() or not OS.get_environment("OPENBFME_LOBBY").is_empty()
		var dev: bool = not OS.has_feature("template") or DisplayServer.get_name() == "headless" or game._scripted_run()
		var made: Dictionary = OnlineStats.start(game, online_lobby_url(game), func() -> String: return str(game._shell.online_status().get("session_token", "")),
			OS.get_cmdline_user_args(), OS.get_environment(OnlineStats.OFF_ENV), game._shell.get_options(), OnlineStats.read_launcher_state(), dev and not named)
		if made.why != "":
			game._stats_off = made.why
			print("GAME ONLINE count: not asked for: %s" % game._stats_off)
			return
		print("GAME ONLINE count: asked for from the lobby while the menus show; ", OnlineStats.STOP_LINE)
		game._stats = made.node
		game._stats.visible_check = func() -> bool: return DisplayServer.get_name() == "headless" or (DisplayServer.window_get_mode() != DisplayServer.WINDOW_MODE_MINIMIZED and game.get_window().has_focus())
		game._stats.changed.connect(game._online_count_show)
		game._stats.counts_changed.connect(func(c: Dictionary) -> void: game._shell.online_set_counts(c)) # lane ONLINEUX-1 r2: the home page's ticker
	game._stats.set_mode(mode)
	if game._stats_label != null:
		# lane MENUFIX-1: the online pages show it under the test-feature note
		game._stats_label.position = Vector2(game._stats_label.position.x, game._menu_text_top + (game._menu_text_line if mode == "online" else 0.0))


## lane ONLINEMENU-1 (owner, 2026-10-20: "the player can just see their ping on the side"): "Ping: 42 ms" under the count while signed in: the
## round trip to the game server (the relay every game goes through; the room's, else the one the lobby names), measured every minute; Options >
## Online's "Show my ping" turns it off
func _online_ping_line(game: Node) -> String:
	if str(game._shell.get_options().get("OpenBFMEShowPing", "yes")).to_lower() == "no":
		return ""
	var ping := str(game._shell.online_status().get("relay_ping", ""))
	if ping.is_empty():
		return ""
	return "Ping: no answer from the game server" if ping == "none" else "Ping: %s ms" % ping


func online_count_show(game: Node, text: String) -> void:
	if game._stats_label == null:
		var layer := CanvasLayer.new()
		layer.layer = 100
		layer.name = "OnlineCountLayer"
		game._stats_label = Label.new()
		game._stats_label.name = "OnlineCount"
		game._stats_label.position = Vector2(8, game._menu_text_top)
		game._stats_label.mouse_filter = Control.MOUSE_FILTER_IGNORE
		game._stats_label.tooltip_text = "Players in OpenBFME's online lobbies and games"
		game._stats_label.set_meta("game_text", true)
		layer.add_child(game._stats_label)
		game.add_child(layer)
		game._style_menu_texts() # lane MENUFIX-1
	game._stats_label.text = text
	game._stats_label.visible = not text.is_empty()
	if game._stats != null and not game._stats.mode.is_empty(): # signed in, its counts are old: online_count_tick gives the social answers'
		game._shell.online_set_counts(game._stats.counts()) # lane ONLINEUX-1: the online home page's ticker (players online, games in progress)
	print("GAME ONLINE count shown: %s" % (text if not text.is_empty() else "(nothing)"))


## The guest name of the last sign-in goes to Options.ini (OpenBFMEOnlineName); a scripted run never writes the player's file
func online_keep_name(game: Node) -> void:
	var st: Dictionary = game._shell.online_status()
	var session: String = str(st.get("session_token", ""))
	if not session.is_empty() and session != game._online_saved_session:
		# lane ONLINE-4: the lobby session goes where ONLINE-3's rejoin reads it (also in a scripted run: the rejoin test restarts the game)
		game._online_saved_session = session
		var f := FileAccess.open(game.ONLINE_SESSION_FILE, FileAccess.WRITE)
		if f != null:
			f.store_string(session + "\n")
			print("GAME ONLINE lobby session kept for a rejoin")
	var name: String = str(st.get("remembered_name", ""))
	if name.is_empty() or name == game._online_saved_name:
		return
	game._online_saved_name = name
	if game._scripted_run():
		print("GAME ONLINE remembered name %s (a scripted run: Options.ini not written)" % name)
		return
	if game._shell.set_option("OpenBFMEOnlineName", name):
		var saved: Dictionary = game._shell.save_options()
		print("GAME ONLINE remembered name %s: %s" % [name, "saved" if saved.ok else str(saved.error)])


func on_online_started(game: Node, start_json: String) -> void:
	# lane ONLINEHUB-1: the game's id for its record and result: the platform's match (Quick Match, tournament) or the lobby's game
	var ps: Dictionary = game._shell.platform_status()
	var match_id := str(ps.get("match_id", ""))
	var game_id := str(game._shell.online_status().get("game_id", ""))
	if game_id.is_empty(): # lane SOLO-3: a game started without the online screens (--online-host / --online-join): the START names the lobby's game
		var start: Variant = JSON.parse_string(start_json)
		game_id = str(start.get("game", "")) if start is Dictionary else ""
	game._hub_online = {"id": match_id if not match_id.is_empty() else game_id, "match": match_id,
		"tournament": str(ps.get("tournament_id", ""))}
	var r: Dictionary = game._world.net_online(start_json)
	print("GAME ONLINE start: ", AptMenuPlayer.online_redact(str(r)))
	if not r.ok:
		var why := AptMenuPlayer.online_redact(str(r.get("error", "")))
		# Sol r1: from the online screens a START that cannot be played is a lobby error the player is told about (back at the game list); the
		# command-line path (ONLINE-2's --online-*) has no screen to go back to
		if game._online == null and game._shell.online_start_failed(why):
			printerr("GAME ONLINE error: the START was not played: ", why)
			return
		game._fail("online: " + why)
		return
	game._net_state = "lobby" # net_poll reports the START as started: the LAN path loads and plays it
