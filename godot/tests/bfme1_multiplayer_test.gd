## BFME1's own multiplayer screens (docs/BFME1.md, Multiplayer), played by two processes with the mouse: from the main menu's Multiplayer button over the LAN
## lobby or the online screens into a game that runs on both sides. tools/net/bfme1_multiplayer.sh starts the two (and, for the online screens, a lobby and
## a relay of its own). The part this process plays is BFME1_MP_ROLE: lan-host, lan-join, online-host or online-join.
## Needs BFME1_INSTALL (SKIP, exit 77, without). In a windowed run BFME1_MP_SHOTS, an existing folder, gets a picture of every step. Exit codes: 0 pass, 1 fail, 2 timeout, 77 skip.
extends SceneTree

const FRAMES := 150 # the logic frames both must have played

var game: Node
var role := OS.get_environment("BFME1_MP_ROLE")
var host := role.ends_with("host")
var _step := "the start"
var _shots := 0


func _initialize() -> void:
	if OS.get_environment("BFME1_INSTALL").is_empty() or role.is_empty():
		print("BFME1MP SKIP: BFME1_INSTALL or BFME1_MP_ROLE is not set")
		quit(77)
		return
	create_timer(200.0).timeout.connect(func() -> void:
		print("BFME1MP TIMEOUT at ", _step, "; buttons ", _buttons().map(func(b: Dictionary) -> String: return b.label), "; lan ", _lan(), "; online ", _online())
		_report()
		quit(2))
	call_deferred("_run")


func _lan() -> Dictionary:
	var st: Dictionary = game._world.lan_status()
	st.erase("log")
	return st


func _online() -> Dictionary:
	return game._shell.online_status()


func _report() -> void:
	var r: Dictionary = game._shell.get_shell_report()
	for line: String in r.get("note_lines", []):
		for kind: String in ["command-unhandled", "invoke-failed", "movie-function-missing", "online-", "lan-", "unknown-gadget", "provider-unhandled"]:
			if line.begins_with(kind) and not line.begins_with("online-stops"):
				print("BFME1MP note ", line.left(240))
	for line: String in r.get("errors", []):
		print("BFME1MP error ", line.left(240))


func _fail(why: String) -> void:
	print("BFME1MP FAIL ", role, " at ", _step, ": ", why)
	_report()
	quit(1)


func _shot(what: String) -> void:
	var folder := OS.get_environment("BFME1_MP_SHOTS")
	if folder.is_empty() or DisplayServer.get_name() == "headless":
		return
	await RenderingServer.frame_post_draw
	_shots += 1
	root.get_texture().get_image().save_png(folder.path_join("%s-%02d-%s.png" % [role, _shots, what.validate_filename().replace(" ", "_")]))


## the buttons a player can see and press on the screen on top, each with its label (its text's name and its clip's path) and the middle of its hit area
func _buttons() -> Array:
	var level: int = game._shell.shell_top_level()
	var out := []
	for b: Dictionary in game._shell.list_buttons(level):
		if b.get("reachable", false) and b.seen:
			var path := str(b.path).trim_prefix("_level%d." % level)
			out.append({"label": "%s %s" % [_text_of(level, path), path], "at": (b.hit_bounds as Rect2).get_center()})
	return out


func _text_of(level: int, path: String) -> String:
	while not path.is_empty():
		var n: Dictionary = game._shell.get_member(level, path, "buttonName")
		if n.get("found", false) and str(n.value) != "":
			return str(n.value)
		if not path.contains("."):
			break
		path = path.substr(0, path.rfind("."))
	return ""


func _click(at: Vector2) -> void:
	game._shell.post_mouse_move_stage(at)
	await create_timer(0.15).timeout
	game._shell.post_mouse_button(true)
	await create_timer(0.08).timeout
	game._shell.post_mouse_button(false)
	await create_timer(0.4).timeout


## waits for a button whose label holds `what` and presses it
func _press(what: String) -> void:
	_step = "the button " + what
	while true:
		for b: Dictionary in _buttons():
			if str(b.label).contains(what):
				print("BFME1MP press ", b.label)
				await _shot("press " + what)
				await _click(b.at)
				return
		await create_timer(0.25).timeout


func _pick_first_row(list: String) -> void:
	_step = "the list " + list
	while true:
		for g: Dictionary in game._shell.list_gadgets():
			if str(g.name) == list and g.kind == "list" and not g.hidden:
				await _click(Vector2(g.x + 60, g.y + 10))
				return
		await create_timer(0.25).timeout


func _until(what: String, done: Callable) -> void:
	_step = what
	while not done.call():
		if game._state == game.State.FAILED:
			_fail("the game failed: " + str(game._failed))
			await create_timer(60.0).timeout
		await create_timer(0.1).timeout
	print("BFME1MP reached ", what)
	if not OS.get_environment("BFME1_MP_SHOTS").is_empty():
		await create_timer(2.0).timeout # the page has come in by then
	await _shot(what)


func _run() -> void:
	game = load("res://scenes/game.tscn").instantiate()
	root.add_child(game)
	await _until("the main menu", func() -> bool: return game._state == game.State.MENU)
	await create_timer(3.0).timeout
	await _press("$Multiplayer")
	if role.begins_with("lan"):
		await _lan_way()
	else:
		await _online_way()
	await _until("the running game", func() -> bool: return game._state == game.State.PLAYING)
	var hashes := {}
	await _until("%d frames" % FRAMES, func() -> bool:
		var st: Dictionary = game._world.net_status()
		if st.has("hash_frame"):
			hashes[int(st.hash_frame)] = int(st.hash) & 0xFFFFFFFF
		if not st.get("desyncs", []).is_empty():
			_fail("a desync: " + str(st.desyncs[0]))
		return int(st.get("frame", 0)) >= FRAMES)
	for frame: int in hashes:
		print("BFME1MP hash %d %08X" % [frame, hashes[frame]])
	_report()
	print("BFME1MP PASS ", role, " frame ", game._world.get_frame())
	quit(0)


func _lan_way() -> void:
	await _press("$Network")
	await _until("the LAN lobby", func() -> bool: return game._shell.shell_stack().has("LanLobby.apt") and _lan().get("open", false))
	await create_timer(3.0).timeout
	if host:
		await _press("$CreateGame")
		await _until("a game of its own", func() -> bool: return _lan().get("in_game", false) and _lan().get("host", false))
		await _until("the other player", func() -> bool: return int(_lan().get("humans", 0)) == 2)
		await create_timer(2.0).timeout
		await _press("$PlayGame")
	else:
		await _until("the other's game", func() -> bool: return int(_lan().get("games", 0)) > 0)
		await create_timer(1.0).timeout
		await _pick_first_row("LanLobby::CustomGamesList")
		await _press("$JoinGame")
		await _until("a place in the game", func() -> bool: return _lan().get("in_game", false))


func _online_way() -> void:
	await _press("$Online")
	await _until("the online screens", func() -> bool: return game._shell.shell_stack().has("OnlineShell.apt"))
	await create_timer(3.0).timeout
	if host: # the other player's name is remembered (--online-name): the page shows it
		await _until("the name's entry", func() -> bool: return game._shell.online_apply({"nickname": "Elrond"}).get("ok", false))
		await create_timer(1.0).timeout
	await _press("$Login")
	await _until("the online home page", func() -> bool: return _online().get("page", "") == "OnlineHome")
	await create_timer(3.0).timeout
	await _until("the message of the day", func() -> bool: return not _online().get("motd", []).is_empty() and _online().motd[0] != "...")
	if host:
		await _press("MoreDetail")
		await create_timer(3.0).timeout
		await _shot("more detail")
		await _press(".Profile")
		await _until("the profile page", func() -> bool: return _online().get("page", "") == "OnlineProfile")
		await create_timer(3.0).timeout
	await _press(".CustomMatch")
	await _until("the games list", func() -> bool: return _online().get("page", "") == "OnlineCustomMatch" and int(_online().get("state", 0)) == 2)
	await create_timer(2.0).timeout
	if host:
		await _press("Controls.buttonHost")
		await _press("CreateGamePopup.Accept")
		await _until("a game of its own", func() -> bool: return _online().get("in_game", false) and _online().get("host", false))
		await _until("the other player", func() -> bool: return _online().get("report_players", []).size() == 2)
		await create_timer(2.0).timeout
		await _press("LowerButtons_Host.PlayGame")
	else:
		while _online().get("games", []).is_empty(): # the list is asked for when the page opens and by its button
			await _press("Controls.buttonRefresh")
			await create_timer(1.0).timeout
		await create_timer(1.0).timeout
		await _pick_first_row("GameList")
		await _press("Controls.buttonJoin")
		await _until("a place in the game", func() -> bool: return _online().get("in_game", false))
