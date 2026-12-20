extends RefCounted
## lane FB7-1 / CAH-2: --menu-walk=DIR: the main-menu paths a player takes, with real mouse events: every screen and the main menu after each return
## saved as DIR/walk-<step>.png; prints MENUWALK lines (the stack, every button of the top screen and whether the mouse hits it); exit 0 when every
## return reached a main menu whose nav buttons are hittable.
## Extracted from game.gd (Phase 2c-2); takes the game controller node as a parameter (never stored on self, avoiding RefCounted cycles).

const WALK_WATCHDOG_SECONDS := 1500
const WALK_NOT_PRESSED := ["Quit", "Exit", "Campaign", "Witch", "Bonus", "Continue", "Evil", "Good", "Angmar", "Tutorial"]

var _failures := 0
var _finished := false
var _logger: Object = null


## lane CAH-2 r2: the walk's verdict. Every failure goes through _fail (one counter, whatever function found it); a GDScript runtime error during
## the walk (counted by scripts/walk_error_logger.gd) fails it too, and a walk that never reaches its end (a coroutine stopped by an error) fails by
## the watchdog. Exit 0 only for 0 failures and 0 script errors.
func _fail(message: String) -> void:
	_failures += 1
	print("MENUWALK FAIL ", message)


func _start(game: Node) -> void:
	_failures = 0
	_logger = load("res://scripts/walk_error_logger.gd").new()
	OS.add_logger(_logger)
	var watchdog := game.get_tree().create_timer(WALK_WATCHDOG_SECONDS)
	watchdog.timeout.connect(func() -> void:
		_fail("watchdog: the walk did not finish in %d s (a step stopped by an error?)" % WALK_WATCHDOG_SECONDS)
		_finish(game))


func _finish(game: Node) -> void:
	if _finished:
		return
	_finished = true
	var errors: int = _logger.script_errors() if _logger != null else 0
	if errors > 0:
		_failures += errors
		print("MENUWALK FAIL %d script error(s) during the walk, the first: %s" % [errors, _logger.first_error()])
	print("MENUWALK %s (%d failures)" % ["PASS" if _failures == 0 else "FAIL", _failures])
	game.get_tree().quit(0 if _failures == 0 else 1)


func run(game: Node) -> void:
	DirAccess.make_dir_recursive_absolute(game._menu_walk)
	_start(game)
	await game._step(game.LEVEL_MAIN_MENU_FRAMES + 90)
	var failures := 0
	await _shot(game, "main-first")
	failures += await _main_ok(game, "first")
	if not game._menu_walk_only.is_empty():
		# lane CAH-2 r2: one button only (the probe): "SoloPlayNav.LoadGame" opens SoloPlayNav first; a name without a '.' is a button of its own
		var dot: int = game._menu_walk_only.find(".")
		await _press(game, game._menu_walk_only.substr(0, dot) if dot > 0 else "", game._menu_walk_only)
		_finish(game)
		return
	failures += await _options_accept(game) # lane WINCRASH-1 (before Create-a-Hero, whose shell request leaves the navs disabled)
	var paths := [
		["options", ["OptionsNav", "OptionsNav.Settings"], "Options.apt"],
		["skirmish", ["SoloPlayNav", "SoloPlayNav.Skirmish"], "Skirmish.apt"],
		["lan", ["MultiPlayNav", "MultiPlayNav.LocalNetwork"], "LanLobby.apt"],
		["replay", ["MultiPlayNav", "MultiPlayNav.Replay"], "SaveLoad.apt"],
	]
	for p in paths:
		var name: String = p[0]
		var level: int = game._shell.shell_top_level()
		for b in p[1]:
			if not await game._click_button(level, b):
				_fail("%s: cannot press %s" % [name, b])
			await game._step(60)
		await game._step(90)
		var stack: PackedStringArray = game._shell.shell_stack()
		print("MENUWALK %s: stack %s" % [name, str(stack)])
		if stack.size() == 0 or stack[-1] != p[2]:
			_fail("%s: %s is not on top" % [name, p[2]])
			failures += 1
			continue
		await _shot(game, name)
		if name == "skirmish":
			failures += await _lobby_input(game)
		for b in game._shell.list_buttons(game._shell.shell_top_level()):
			print("MENUWALK   %s button %s (%.0f, %.0f) hittable=%s" % [name, b.path, b.x, b.y, b.hittable])
		if not await walk_back(game, name):
			game._shell.shell_pop()
			await game._step(120)
			continue
		await game._step(120)
		await _shot(game, "main-after-" + name)
		failures += await _main_ok(game, name)
	failures += await _every_nav_button(game)
	_finish(game)


## lane CAH-2 (S-1914): every button of every main-menu nav, pressed with the mouse: the press must end in a screen on top (left again by its back
## button), or the "not available in this build yet" box (closed by its Ok), and either way in a main menu whose nav buttons are hittable; a press
## that leaves the menu disabled (a soft-lock) fails the walk. Buttons that start a game or quit are listed and not pressed (WALK_NOT_PRESSED).
func _every_nav_button(game: Node) -> int:
	var failures := 0
	for nav in ["SoloPlayNav", "MultiPlayNav", "OptionsNav"]:
		var subs := await _nav_subs(game, nav)
		print("MENUWALK nav %s: %s" % [nav, str(subs)])
		if subs.is_empty():
			_fail("nav %s: no buttons under it" % nav)
			failures += 1
		for sub in subs:
			var skip := false
			for word in WALK_NOT_PRESSED:
				skip = skip or String(sub).containsn(word)
			if skip:
				print("MENUWALK not pressed (starts a game or quits) %s" % sub)
				continue
			failures += await _press(game, nav, sub)
	failures += await _press(game, "", "MyHeroes") # My Heroes is a button of its own, no nav
	return failures


# the buttons a nav shows once open: their clip paths below the nav (its own OpenButton left out)
func _nav_subs(game: Node, nav: String) -> PackedStringArray:
	var level: int = game._shell.shell_top_level()
	await _open_nav(game, level, nav)
	var out := PackedStringArray()
	for b in game._shell.list_buttons(level):
		var path := String(b.path)
		var at := path.find(nav + ".")
		if at < 0 or not b.hittable:
			continue
		var sub := path.substr(at)
		if sub.ends_with(".bttn"):
			sub = sub.substr(0, sub.length() - 5)
		if sub.containsn("OpenButton") or out.has(sub):
			continue
		out.push_back(sub)
	game._mouse_event(Vector2(5, 5), false, false)
	await game._step(10)
	return out


func _open_nav(game: Node, level: int, nav: String) -> void:
	await game._click_button(level, nav)
	await game._step(60)


func _press(game: Node, nav: String, sub: String) -> int:
	var name := sub.replace(".", "-")
	var level: int = game._shell.shell_top_level()
	var target: Dictionary = game._shell.find_button(level, sub)
	var hittable := false
	for x in game._shell.list_buttons(level):
		hittable = hittable or (target.found and x.path == target.path and x.hittable)
	if not hittable and not nav.is_empty():
		await _open_nav(game, level, nav)
	if not await game._click_button(level, sub):
		_fail("%s: cannot press it" % name)
		return 1
	await game._step(150)
	var stack: PackedStringArray = game._shell.shell_stack()
	print("MENUWALK %s: stack %s" % [name, str(stack)])
	if stack.size() > 0 and stack[-1] != "MainMenu.apt":
		await _shot(game, name)
		if not await walk_back(game, name):
			game._shell.shell_pop()
			await game._step(120)
			return 1 + await _main_ok(game, name) # walk_back counted its failure
		await game._step(120)
		return await _main_ok(game, name)
	var ok := find_box_ok(game)
	if not ok.is_empty():
		print("MENUWALK %s: the unavailable-screen box (%s)" % [name, ok.path])
		await _shot(game, name + "-box")
		game._mouse_event(Vector2(ok.x, ok.y), false, false)
		await game._step(2)
		game._mouse_event(Vector2(ok.x, ok.y), true, true)
		await game._step(2)
		game._mouse_event(Vector2(ok.x, ok.y), false, true)
		await game._step(120)
		if not find_box_ok(game).is_empty():
			_fail("%s: the box's Ok did not close it" % name)
			return 1
	else:
		# a page of the main menu itself (Credits: the _CreditsMovie clip and its Exit button, ExitCreditsButton -> ShowMainMenu)
		for b in game._shell.list_buttons(game._shell.shell_top_level()):
			var path := String(b.path)
			if b.hittable and path.containsn("Exit") and not path.containsn("Quit"):
				print("MENUWALK %s: a page of the main menu, left by %s" % [name, path])
				await _shot(game, name)
				game._mouse_event(Vector2(b.x, b.y), false, false)
				await game._step(2)
				game._mouse_event(Vector2(b.x, b.y), true, true)
				await game._step(2)
				game._mouse_event(Vector2(b.x, b.y), false, true)
				await game._step(150)
				break
	var bad := await _main_ok(game, name)
	if bad > 0:
		_fail("%s: soft-lock: the main menu is not usable after the press" % name)
	return bad


# the hittable Ok button of a message box on any level ({} when none is up)
func find_box_ok(game: Node) -> Dictionary:
	for level in 16:
		for b in game._shell.list_buttons(level):
			var path := String(b.path)
			if b.hittable and path.contains("MessageBox") and path.containsn("Ok"):
				return b
	return {}


## lane WINCRASH-1: Options left the ways that save, as the owner did on 2026-10-09 (e204772c crashed in AptOptions::Save): visit 0 clicks Accept
## (the close animation plays, then GameCode('Save') reads every control); visit 1 clicks Advanced first (Main's advanced page removes the basic
## page's clips) and leaves with Done (CloseOptions, then Save reads the basic page's sliders: the owner's crash path)
func _options_accept(game: Node) -> int:
	var failures := 0
	for visit in 2:
		await game._wait_main_ready()
		var level: int = game._shell.shell_top_level()
		for b in ["OptionsNav", "OptionsNav.Settings"]:
			if not await game._click_button(level, b):
				_fail("options-save: cannot press %s" % b) # lane CAH-2 r3: counted by the walk's verdict
				failures += 1
			await game._step(60)
		await game._step(150)
		var stack: PackedStringArray = game._shell.shell_stack()
		if stack.size() == 0 or stack[-1] != "Options.apt":
			_fail("options-save: Options.apt is not on top: " + str(stack))
			return failures + 1
		await _shot(game, "options-save-%d" % visit)
		var leave := "Accept"
		if visit == 1 and game._display_screen != null and game._display_screen.is_open():
			leave = "Cancel" # lane OPTS-5: Options is the OpenBFME menu (no retail Advanced page): the second visit leaves with CANCEL
		elif visit == 1:
			if not await game._click_named_button("Advanced"):
				_fail("options-save: no Advanced button")
				return failures + 1
			await game._step(120)
			await _shot(game, "options-advanced")
			leave = "Done"
		if not await game._click_named_button(leave):
			_fail("options-save: no %s button" % leave)
			return failures + 1
		await game._step(240)
		if leave == "Done":
			# lane UI-4: since PLAY-2 the advanced page's Done saves and goes back to the basic page when Options was opened on it (RW 0x9205A3 closes
			# the screen only with AdvancedOnly): the basic page's Accept then closes it (the owner's crash path: Save after the advanced page)
			var st: PackedStringArray = game._shell.shell_stack()
			if st.size() > 0 and st[-1] == "Options.apt":
				if not await game._click_named_button("Accept"):
					_fail("options-save: the basic page after Done has no Accept button")
					return failures + 1
				leave = "Done, Accept"
				await game._step(240)
		await game._wait_main_ready()
		print("MENUWALK options-save %d (%s): stack %s" % [visit, leave, str(game._shell.shell_stack())])
		failures += await _main_ok(game, "options-save-%d" % visit)
	return failures


## lane FB7-1 r3: the lobby with real mouse events: the profile, a click on start spot 0 (RW 0x845830: the player takes it, the spot shows "1"), then
## slot 0's Army list opened and the pointer on its third row (the highlight follows the pointer, RW 0x727081); one screenshot each
func _lobby_input(game: Node) -> int:
	var failures := 0
	for attempt in 30:
		if game._shell.lobby_apply({"profile": "Gimli"}).ok:
			break
		await game._step(10)
	await game._step(60)
	var spot: Dictionary = game._shell.lobby_gadget_rect("spot/0")
	if not spot.found:
		_fail("lobby: no start spot 0")
		return 1
	var c := Vector2(spot.x + spot.w * 0.5, spot.y + spot.h * 0.5)
	game._mouse_event(c, false, false)
	await game._step(2)
	game._mouse_event(c, true, true)
	await game._step(2)
	game._mouse_event(c, false, true)
	await game._step(30)
	await _shot(game, "skirmish-spot")
	var army: Dictionary = game._shell.lobby_gadget_rect("0/PlayerTemplate")
	if not army.found:
		_fail("lobby: no Army combo for slot 0")
		return failures + 1
	var a := Vector2(army.x + army.w * 0.5, army.y + army.h * 0.5)
	game._mouse_event(a, false, false)
	await game._step(2)
	game._mouse_event(a, true, true)
	await game._step(2)
	game._mouse_event(a, false, true)
	await game._step(20)
	var list: Dictionary = game._shell.lobby_gadget_rect("list/0/PlayerTemplate")
	if not list.found or list.h <= 0:
		_fail("lobby: the Army list did not open")
		return failures + 1
	# the third row: rows are the list's height over its visible rows; the pointer a little below the row's top
	var row_h := float(list.h) / 8.0
	game._mouse_event(Vector2(list.x + list.w * 0.4, list.y + row_h * 2.5), false, false)
	await game._step(20)
	await _shot(game, "dropdown-hover")
	# close the list again (a click on the combo)
	game._mouse_event(a, true, true)
	await game._step(2)
	game._mouse_event(a, false, true)
	await game._step(20)
	return failures


func _shot(game: Node, name: String) -> void:
	if DisplayServer.get_name() == "headless":
		return # no frame to grab (the probe runs headless)
	await RenderingServer.frame_post_draw
	var path := "%s/walk-%s.png" % [game._menu_walk, name]
	var image: Image = game._capture_image(path)
	if image == null:
		return
	print("MENUWALK screenshot %s -> %s" % [path, error_string(image.save_png(path))])


# the back button of a screen: the first of these names the screen has
func walk_back(game: Node, name: String) -> bool:
	var level: int = game._shell.shell_top_level()
	# Skirmish's first visit asks for a profile (ProfilePopup): its Cancel first
	for b in game._shell.list_buttons(level):
		if b.hittable and String(b.path).ends_with("ProfilePopup.Main.Cancel.bttn"):
			await game._click_button(level, "ProfilePopup.Main.Cancel")
			await game._step(60)
			var st: PackedStringArray = game._shell.shell_stack()
			if st.size() > 0 and st[-1] == "MainMenu.apt":
				print("MENUWALK %s: the profile popup's Cancel went back to the main menu" % name)
				return true
			level = game._shell.shell_top_level()
	for b in ["Buttons.Cancel", "Cancel", "cancel", "Back", "back", "BackButton", "MainMenu", "mainMenu", "lobby.MainMenu", "lobby.Back", "Exit", "BackBttn", "Buttons.Back", "Buttons.MainMenu", "MainButtons.MainMenu", "MainButtons.Cancel"]:
		var found: Dictionary = game._shell.find_button(level, b)
		if found.found:
			return await game._click_button(level, b)
	# lane CAH-2: a screen whose back button has another name (Create-a-Hero's promo page and Manager): the hittable buttons named like a way back,
	# pressed until the main menu is on top (at most three pages)
	for attempt in 3:
		var pressed := false
		for b in game._shell.list_buttons(level):
			var path := String(b.path)
			if b.hittable and (path.containsn("MainMenu") or path.containsn("Back") or path.containsn("Exit") or path.containsn("Continue")):
				print("MENUWALK %s: back through %s" % [name, path])
				game._mouse_event(Vector2(b.x, b.y), false, false)
				await game._step(2)
				game._mouse_event(Vector2(b.x, b.y), true, true)
				await game._step(2)
				game._mouse_event(Vector2(b.x, b.y), false, true)
				await game._step(120)
				pressed = true
				break
		var st: PackedStringArray = game._shell.shell_stack()
		if st.size() > 0 and st[-1] == "MainMenu.apt":
			return true
		if not pressed:
			break
		level = game._shell.shell_top_level()
	for b in game._shell.list_buttons(level):
		print("MENUWALK   %s button %s (%.0f, %.0f) hittable=%s" % [name, b.path, b.x, b.y, b.hittable])
	_fail("%s: no back button" % name)
	return false


# the main menu is on top, its nav buttons are hittable, hovering one highlights it (prints the hit path)
func _main_ok(game: Node, when: String) -> int:
	var stack: PackedStringArray = game._shell.shell_stack()
	if stack.size() == 0 or stack[-1] != "MainMenu.apt":
		_fail("main menu (%s): stack %s" % [when, str(stack)])
		return 1
	var level: int = game._shell.shell_top_level()
	var bad := 0
	print("MENUWALK main (%s) MainMenuShown=%s" % [when, str(game._shell.get_member(level, "", "MainMenuShown"))])
	if OS.has_environment("FB7_OPS"):
		for line in game._shell.describe_ops():
			if line.contains("SoloPlayNav") or line.contains("MyHeroes"):
				print("MENUWALK op (%s) %s" % [when, line])
	for clip in ["SoloPlayNav", "MultiPlayNav", "OptionsNav", "MyHeroes", "QuitMainMenu", "SoloPlayNav.OpenButton", "SoloPlayNav.openbutton", "OptionsNav.OpenButton"]:
		var info: Dictionary = game._shell.instance_info(level, clip)
		print("MENUWALK main (%s) %s frame %s/%s playing %s" % [when, clip, str(info.get("frame")), str(info.get("total_frames")), str(info.get("playing"))])
	for nav in ["SoloPlayNav", "MultiPlayNav", "OptionsNav", "MyHeroes", "QuitMainMenu"]:
		var b: Dictionary = game._shell.find_button(level, nav)
		if not b.found:
			_fail("main menu (%s): no %s" % [when, nav])
			bad += 1
			continue
		var hits := false
		for x in game._shell.list_buttons(level):
			if x.path == b.path:
				hits = x.hittable
		print("MENUWALK main (%s) %s hittable=%s" % [when, b.path, hits])
		if not hits:
			_fail("main menu (%s): %s is not hittable" % [when, b.path])
			bad += 1
	var solo: Dictionary = game._shell.find_button(level, "SoloPlayNav")
	if solo.found: # lane CAH-2 r2: a missing nav is a failure counted above, not a script error here
		game._mouse_event(Vector2(solo.x, solo.y), false, false)
		await game._step(20)
		await _shot(game, "hover-" + when)
	game._mouse_event(Vector2(5, 5), false, false)
	await game._step(10)
	return bad
