## Lane OPTS-1: the OpenBFME options (owner, 2026-10-10: "the game also needs like modern options"). NOT RETAIL: RotWK's Options.apt stays as
## retail's; these are this rebuild's own settings, reached from it.
##
## Lane OPTS-3 (owner, preview.4 at 2560 x 1440: the former screen "looks low resolution vs the rest of the menus"): the settings are a page of
## Options.apt drawn by the shell itself (AptMenuPlayer openbfme_page_*, engine GameClient/GUI/AptScreens/OpenBFMEOptionsPage.h): RotWK's own APT
## gadgets (window\apt\combobox.wnd, checkbox.wnd, horzslider.wnd, listbox.wnd) and Options.apt's frame, fonts, title and bottom bar, rasterised at
## the window's pixels like every menu. The former screen was Godot Controls laid out on the 1024 x 768 stage and scaled up as a whole (a Control
## scale draws the 16 px fonts at 16 px and stretches the result: the blur the owner saw); nothing of it remains. The OPENBFME button is a copy of
## Options.apt's CUSTOM SETTINGS button in the free corner above CANCEL (it never covers retail content); this script only describes the rows of the
## chosen tab (_spec) and acts on the page's events (_process).
##
## Lane OPTS-2: the tabs Display (OPTS-1's settings, scripts/display_settings.gd, openbfme-display.cfg), Graphics+, Camera, Interface, Audio
## (scripts/game_options.gd: Options.ini's OpenBFME* keys, plus the retail keys ScrollFactor, AllHealthBars and AlternateMouseSetup, which RotWK's own
## Options screen shows too) and Controls (the CommandMap's hot keys, read only). Every change applies at once; ACCEPT keeps them and writes both
## files, CANCEL and Esc put back what was in effect when the page opened, RESET TO DEFAULTS sets the defaults (retail behaviour; applied, kept on
## ACCEPT). ACCEPT and CANCEL go back to Options' basic page (the page is part of the Options screen, like its CUSTOM SETTINGS page).
## Lane OPTS-5 (owner, 2026-10-14: "scrap the original settings options and rework the menu to be our menu for now, but put the settings for graphics
## and options from the original game in places that make sense for it in the new menu"): with AptOptionsScreen::kOpenBFMEMenu on (the switch, in
## engine GameClient/GUI/AptScreens/AptSimpleScreens.h) this page IS the Options screen: every opening of Options.apt shows it at once (event "entry",
## value 1 = the detail settings first), the retail page and the OPENBFME button never show. The original game's settings are rows of the tabs
## (keys "Retail.<gadget>", described by the shell: options_retail_rows; the shell runs their retail handlers itself, live as retail does), and
## ACCEPT / CANCEL / RESET TO DEFAULTS are retail's Save / Cancel / Reset too (openbfme_menu_finish / openbfme_menu_reset) besides this script's
## own rows. Every row's help line: the original game's from its string file (the shell's table, AptOptionsScreen::retailRowTable), ours from HELP.
## The page never calls into the shell's other screens: a window change made through it cannot change a widget's state (the owner's "maximising
## greys out the main menu"; tests/opts1_test.gd checks the main menu's and Options.apt's buttons across every mode change).
extends CanvasLayer

const L10n := preload("res://scripts/l10n/l10n.gd")

const DisplaySettings := preload("res://scripts/display_settings.gd")
const TABS := ["Display", "Graphics", "Audio", "Camera", "Interface", "Online", "Mode", "Controls"]
## lane OPTS-5: the tab the menu shows first when the main menu's CUSTOM SETTINGS opened it
const DETAIL_TAB := "Graphics"
const SOCIAL_CHOICES := {
	"invites": ["friends_or_room", "friends"],
	"challenges": ["friends_or_room", "friends"],
	"requests": ["anyone", "nobody"],
	"presence": ["friends", "nobody"],
}
var _social_original: Dictionary = {}
var _social_pending: Dictionary = {}
var _social_save_error := ""
var _save_error := ""
var _social_unsupported := false ## ONLINEMENU-1: the lobby the player is signed in to has no social service
var key_bindings_path := "" ## lane KEYBIND-5: optional override path for OpenBFMEKeys.ini (empty = default user data dir)
var _keys_original: Dictionary = {}
var _keys_pending: Dictionary = {}
var _keys_rows: Array = []
var _keys_list_offset := -1
var _capturing_action := ""
var _keys_error := ""
const UNSUPPORTED_HELP := "Online privacy is not available on this server yet."
## lane OPTS-5: the help lines of OpenBFME's own rows and the tabs' notes (NOT RETAIL; one table: the original game's rows take theirs from the game's
## string file, AptOptionsScreen::retailRowTable in the engine). Key: the row's key, or "note:<tab>".
const HELP := {
	"window_mode": "Windowed, a borderless window over the whole screen, or exclusive full screen (Alt+Enter).",
	"resolution_windowed": "The window's size (in a window). The menus and the game scale with it.",
	"resolution_screen": "The game's rendering resolution, scaled to fit the screen. Different aspect ratios have black bars. Render scale further adjusts 3D quality.",
	"vsync": "Waits for the monitor's refresh: no tearing, a little more input delay.",
	"max_fps": "The most frames drawn a second. The game itself always runs at its own pace.",
	"show_fps": "The frame counter in the top left corner.",
	"render_scale": "The 3D view is drawn at this share of the window's pixels, then scaled up; the menus and the interface stay sharp.",
	"preset": "Automatic starts on the full picture and measures the first match. A GPU slower than 40 fps on the 3D view alone switches to Low: 70% 3D scale and, unless a detail level is chosen in Options, no terrain normal map, fewer particles and no object shadow map. High is the full picture.",
	"scaler_full": "How a render scale below 100% is scaled up. At 100% the scaler does nothing (FSR 2 still smooths edges).",
	"scaler_scaled": "How a render scale below 100% is scaled up. FSR keeps more detail than bilinear.",
	"OpenBFMEWidescreen": "Original: the original game's view, which shows less from top to bottom on screens wider than 4:3. Wider: the 4:3 view from top to bottom, more to the sides.",
	"OpenBFMEAntiAliasing": "Smooths the edges of the 3D view. MSAA: models; FXAA and TAA: the whole picture (TAA is FSR 2's temporal anti-aliasing, sharp in motion).",
	"OpenBFMEAnisotropic": "Anisotropic filtering: keeps the models' textures sharp at a slant.",
	"OpenBFMESoftParticles": "Smoke, fire and dust fade where they meet the ground instead of a hard cut. Off: the original look.",
	"OpenBFMEUIScale": "Enlarges the health bars, the frame counter and the game clock for large screens; the menus already scale with the window.",
	"OpenBFMEMainMenuStyle": "Uses the selected game's original menus, music and background. After Accept, changes when you return to the main menu. Gameplay is unchanged.",
	"OpenBFMEMode": "Original: plays like the original game. Enhanced: bigger battles, every CPU core and a modern picture; games and replays only work with other Enhanced players. From the next game.",
	"OpenBFMEEdgeScroll": "Scrolling with the mouse at the screen's edge. The original game does it in full screen only.",
	"OpenBFMERotateSpeed": "How fast the camera turns.",
	"OpenBFMEMaxZoomOut": "How many times higher than the original game the camera can rise (a game starts at the original height).",
	"OpenBFMEFreeCamera": "Lets the camera rise up to the size of the map; Ctrl+Z turns it on and off in a game.",
	"OpenBFMEBattleLines": "Experimental, Enhanced mode only: with units selected, dragging with the right button draws the line they form instead of moving the view. The mouse wheel changes the formation, the left button cancels. Dragging up or down with the middle button tilts the view, left or right still rotates it.",
	"OpenBFMEInvertDragScroll": "Dragging with the right button moves the view the other way.",
	"OpenBFMEConfineMouse": "In a game, in a window or a borderless window (exclusive full screen keeps it there anyway).",
	"OpenBFMEHealthBars": "Original: on the units you select or point at. Always: every unit's and building's bar, yours and the other players'.",
	"AlternateMouseSetup": "The original game's option (Options.ini AlternateMouseSetup; its own screen has no box for it): the left button gives orders.",
	"OpenBFMEGameClock": "The game's own time, in the top right corner.",
	"OpenBFMEPingWheel": "Hold the ping key over the map, point at a sector and let go: a ping on the ground and the minimap. Skirmish only for now.",
	"OpenBFMEPingKey": "The key that opens the ping wheel while held. G: hold it for the wheel; a quick tap is still the game's G (Hold Ground, a button).",
	"OpenBFMEMasterVolume": "Scales every sound of the game.",
	"OpenBFMEMuteUnfocused": "No sound while another window has the focus.",
	"OpenBFMEAudioDevice": "The speakers or headphones the game plays through.",
	"note:Display": "Renderer: %s (%s). Point at a setting for what it does.",
	"note:Graphics": "Left: the original game's detail settings (a level, or Custom). Right: OpenBFME's own.",
	"note:Audio": "Moving a volume plays a sample of it. The master volume scales them all.",
	"note:Camera": "None of these changes the game itself: the camera and the mouse only.",
	"note:Interface": "\"Selected and damaged\" and \"Always\" health bars are this rebuild's.",
	"OpenBFMEShowPing": "The top left corner of the online menus shows your ping to the game server. In a game room, the Players list and the CONNECTIONS button show everyone's ping.",
	"OpenBFMECrashReports": "When OpenBFME crashes, a report goes to the OpenBFME team by itself at the next start: the version, the system, the crash and the end of the log, without names, folders or addresses. Off: the crash message offers Send report instead.",
	"OpenBFMEShareResults": "After each LAN or online game: your install id, nickname and the game's summary (map, armies, teams, winner) go to the OpenBFME statistics service. Off: nothing is sent.",
	"note:Online": "The original game's network settings, and what OpenBFME's online services receive.",
	"note:Mode": "Original and Enhanced players can't share a game or a replay.",
	"note:Controls": "CommandMap.ini hot keys (read only), then OpenBFME keys (OpenBFMEKeys.ini): double-click an OpenBFME key to rebind it.",
}
## the retail keys this script writes itself (the original game's screen has no control for them); the shell's retail Save writes the others
const OWN_RETAIL_KEYS := ["AlternateMouseSetup"]
const SUBTITLE := "OPENBFME SETTINGS"
const WINDOW_MODE_LABELS := {"windowed": "Windowed", "borderless": "Borderless window", "fullscreen": "Fullscreen"}
const VSYNC_ITEMS := [["on", "On"], ["off", "Off"], ["adaptive", "Adaptive"]]
const SCALER_LABELS := {"bilinear": "Bilinear", "fsr": "AMD FSR 1", "fsr2": "AMD FSR 2"}
const RENDERER_LABELS := {"forward_plus": "Forward+", "mobile": "Mobile", "gl_compatibility": "Compatibility"}
const SCALE_STEP := 5

const AA_ITEMS := [["off", "Off"], ["fxaa", "FXAA"], ["msaa2", "MSAA 2x"], ["msaa4", "MSAA 4x"], ["taa", "TAA (temporal)"]]
const ANISO_ITEMS := [["off", "Off"], ["2x", "2x"], ["4x", "4x"], ["8x", "8x"], ["16x", "16x"]]
const MODE_ITEMS := [["original", "Original"], ["enhanced", "Enhanced"]]
const UI_SCALE_ITEMS := [["100", "100%"], ["125", "125%"], ["150", "150%"], ["200", "200%"]]
const EDGE_ITEMS := [["retail", "Full screen only (original)"], ["always", "Always"], ["off", "Off"]]
const ROTATE_ITEMS := [["50", "50%"], ["75", "75%"], ["100", "100% (original)"], ["150", "150%"], ["200", "200%"]]
const ZOOM_ITEMS := [["no", "Off"], ["yes", "On: up to the map's size"]]
## lane ZOOM-1: the Max zoom-out (OpenBFMEMaxZoomOut): times the original game's highest camera
const MAX_ZOOM_ITEMS := [["1", "Original (1x)"], ["1.5", "1.5x"], ["2", "2x"], ["2.5", "2.5x"], ["3", "3x"]]
## lane UI-6: the Widescreen view (OpenBFMEWidescreen)
const WIDESCREEN_ITEMS := [["original", "Original"], ["wider", "Wider"]]
const PING_KEY_ITEMS := [["g", "G (hold)"], ["altg", "Alt+G"], ["j", "J"], ["mouse4", "Mouse back button"], ["mouse5", "Mouse forward button"]]
const BARS_ITEMS := [["retail", "Selected (original)"], ["damaged", "Selected and damaged"], ["always", "Always (all players)"]]

var shell: Node2D                  # the AptMenuPlayer
var hud_getter: Callable           # () -> the InGameHud node or null (unused since OPTS-3: the page is the shell's own, its input is the shell's)
var settings: RefCounted           # the settings in effect (display_settings.gd), shared with game.gd and the counter
var settings_path := ""
var overlay: CanvasLayer           # scripts/fps_overlay.gd
var skin_errors := PackedStringArray()
var game_options: Node             # lane OPTS-2: scripts/game_options.gd (Options.ini's settings in effect)
var audio_getter: Callable         # lane OPTS-4: () -> the GameAudio node or null (the Master volume's sample)
var room_getter: Callable          # lane UBERJOIN-1: () -> "" or why the player is in a lobby room ("an online room" / "a LAN room"): the mode row is locked there

var _open := false
var _original: RefCounted          # the settings when the page opened (CANCEL)
var _runtime := {}                 # what the game ran with when the page opened (DisplaySettings.snapshot: CLI caps, the window's mode and place)
var _pending: RefCounted           # what the page shows and has applied
var _applied: RefCounted
var _opening_values := {}          # the effective values on entry; only subsequent edits belong to ACCEPT
var _tab := "Display"
var _extras_original := {}         # lane OPTS-2: Options.ini's values when the page opened (CANCEL)
var _extras := {}                  # what the extra tabs show and have applied
var _rows := {}                    # key -> the row (Dictionary) the page shows now
var _hotkeys := []                 # [[action, keys]] of the CommandMap (read once)
var _options_top := false
var _retail := {}                  # lane OPTS-5: the shell's rows of the original game's settings (options_retail_rows), read for each spec
var _menu := false                 # lane OPTS-5: the page is the Options screen (the shell's kOpenBFMEMenu)


func _ready() -> void:
	layer = 80
	process_mode = Node.PROCESS_MODE_ALWAYS
	if overlay != null:
		overlay.screen = self
	if shell != null and shell.has_method("set_openbfme_available"):
		shell.set_openbfme_available(true)
	else:
		skin_errors.append("the shell has no OpenBFME page (AptMenuPlayer.set_openbfme_available)")
	for e in skin_errors:
		printerr("GAME DISPLAY page: ", e)


func is_open() -> bool:
	return _open


## the OPENBFME button is on screen (Options.apt's basic page)
func entry_visible() -> bool:
	return shell != null and shell.openbfme_page_state().has("entry")


## the OPENBFME button's stage rectangle (Rect2() when it is not shown)
func entry_rect() -> Rect2:
	var s: Dictionary = shell.openbfme_page_state()
	return s.get("entry", Rect2())


## the window rectangle of a stage rectangle (tests click through it)
func stage_rect_to_window(r: Rect2) -> Rect2:
	var a: Vector2 = shell.stage_to_window(r.position)
	var b: Vector2 = shell.stage_to_window(r.end)
	return Rect2(a, b - a)


func _process(_delta: float) -> void:
	if shell == null:
		return
	var stack: PackedStringArray = shell.shell_stack()
	_options_top = not stack.is_empty() and stack[-1] == "Options.apt"
	if _open and not _options_top:
		close(false) # the shell left Options.apt (a game ended, the quit menu closed): the page goes with it
		return
	for e in shell.openbfme_page_events():
		match String(e.kind):
			"entry":
				open(int(e.value))
			"value":
				_on_value(String(e.key), int(e.value))
			"tab":
				if int(e.value) >= 0 and int(e.value) < TABS.size():
					_save_error = ""
					if not _capturing_action.is_empty():
						_capturing_action = ""
						_hotkeys.clear()
					_keys_error = ""
					_show_tab(TABS[int(e.value)])
			"list_activate":
				if _tab == "Controls":
					_on_controls_activate(int(e.value))
			"cancel":
				close(false)
			"reset":
				reset_defaults()
			"accept":
				close(true)


func open(first_tab := 0) -> void:
	if _open:
		return
	var r: Dictionary = shell.openbfme_page_open()
	if not r.get("ok", false):
		printerr("GAME DISPLAY the OpenBFME page cannot open: ", r.get("error", "?"))
		return
	_open = true
	var social: Dictionary = shell.online_social_status() if shell.has_method("online_social_status") else {}
	_social_original = social.get("me", {}).duplicate(true) if social.get("available", false) and not str(social.get("me", {}).get("pid", "")).is_empty() else {}
	_social_unsupported = bool(social.get("unsupported", false)) # ONLINEMENU-1: the lobby has no social service
	_social_pending = _social_original.duplicate(true)
	_social_save_error = ""
	_save_error = ""
	_capturing_action = ""
	_keys_error = ""
	_keys_original.clear()
	_keys_pending.clear()
	_keys_rows.clear()
	_keys_list_offset = -1
	_hotkeys.clear()
	var root := get_tree().root
	_original = settings.copy()
	_runtime = DisplaySettings.snapshot(root)
	# the page shows what is in effect (a --max-fps cap, a window the player maximised or Alt+Enter made full screen), not only the file
	_pending = DisplaySettings.effective(settings, root, overlay.shown() if overlay != null else settings.show_fps)
	_applied = _pending.copy()
	_opening_values = _pending.to_dict()
	if game_options != null:
		_extras_original = game_options.current()
		_extras = _extras_original.duplicate()
	_menu = bool(shell.openbfme_page_state().get("menu", false))
	if game_options != null:
		game_options.hold_gamma = _menu
	_show_tab(DETAIL_TAB if first_tab == 1 else "Display")
	print("GAME DISPLAY options screen open%s: %s" % [" (the Options menu)" if _menu else "", JSON.stringify(_pending.to_dict())])


## ACCEPT (keep = true): keep the settings shown and merge only the edited keys into the latest file; otherwise restore the opening state.
func close(keep: bool) -> void:
	if not _open:
		return
	_capturing_action = ""
	_keys_error = ""
	if game_options != null:
		game_options.hold_gamma = false # the saved brightness is back in effect from here (ACCEPT: the shell's Save; CANCEL: its Cancel)
	if keep:
		_save_error = ""
		_social_save_error = ""
		if not _social_pending.is_empty():
			if _social_pending.get("privacy") != _social_original.get("privacy"):
				if not _save_social({"action": "set_privacy", "privacy": _social_pending.privacy}): return
				_social_original["privacy"] = _social_pending.privacy.duplicate(true)
			if _social_pending.get("hidden") != _social_original.get("hidden"):
				if not _save_social({"action": "set_presence", "state": "online", "hidden": _social_pending.hidden}): return
				_social_original["hidden"] = _social_pending.hidden
		var values: Dictionary = _pending.to_dict()
		var changed: Array = []
		for key in values:
			if values[key] != _opening_values[key]:
				changed.append(key)
		if not changed.is_empty() and not settings_path.is_empty() and not _pending.save_keys(settings_path, changed):
			var err: String = str(_pending.errors[-1]) if not _pending.errors.is_empty() else "save failed"
			printerr("GAME DISPLAY ", err)
			_save_error = "Display settings were not saved: " + err
			if game_options != null: game_options.hold_gamma = _menu
			_show_tab("Display")
			return
		settings.from_dict(values)
		_original = settings.copy()
		_opening_values = values.duplicate()
		print("GAME DISPLAY accepted and saved: ", JSON.stringify(settings.to_dict()))
		if game_options != null:
			var owned := _owned_extras()
			var w: Dictionary = game_options.commit(owned)
			if not w.get("ok", false):
				var err: String = str(w.get("error", "?"))
				printerr("GAME OPTIONS Options.ini: ", err)
				_save_error = "Options were not saved: " + err
				game_options.hold_gamma = _menu
				_show_tab(_tab)
				return
			print("GAME OPTIONS accepted and saved: ", JSON.stringify(owned))
			game_options.apply_global(game_options.current())
		if not _keys_pending.is_empty() and _keys_pending != _keys_original and shell != null and shell.has_method("save_key_bindings"):
			var kr: Dictionary = shell.save_key_bindings(_keys_pending, key_bindings_path)
			if not kr.get("ok", false):
				var kerr: String = str(kr.get("error", "?"))
				printerr("GAME OPTIONS OpenBFMEKeys.ini: ", kerr)
				_save_error = "Key bindings were not saved: " + kerr
				if game_options != null: game_options.hold_gamma = _menu
				_show_tab("Controls")
				return
			_keys_original = _keys_pending.duplicate()
			_hotkeys.clear()
			print("GAME OPTIONS OpenBFMEKeys.ini accepted and saved: ", JSON.stringify(_keys_pending))
	else:
		# everything the game ran with at the opening comes back (not the file's values: a --max-fps cap or a maximised window stays as it was);
		# the file is untouched (the hotkeys pressed while the page was up changed only the page's settings)
		DisplaySettings.restore(get_tree().root, _runtime)
		settings.from_dict(_original.to_dict())
		print("GAME DISPLAY cancelled: %s" % JSON.stringify(DisplaySettings.snapshot(get_tree().root)))
		if game_options != null:
			game_options.apply_global(_extras_original)
	if overlay != null:
		overlay.preview = null
		overlay.refresh()
	_open = false
	_rows.clear()
	if _options_top and _menu:
		# lane OPTS-5: the original game's settings: RotWK's Save (written, applied) or Cancel (the volumes and the brightness back); the screen closes
		var r: Dictionary = shell.openbfme_menu_finish(keep)
		if not r.get("ok", false):
			printerr("GAME OPTIONS the Options menu: ", r.get("error", "?"))
	elif _options_top:
		shell.openbfme_page_close() # back to Options' basic page (the retail Options.ini values it mirrors are read again)


## lane OPTS-5: what this script writes into Options.ini: the keys the player changed (an unchanged key that the file does not hold stays absent, so an
## ACCEPT with no edit leaves the file's bytes alone); the retail keys the shell's Save writes are the shell's
func _owned_extras() -> Dictionary:
	var out := {}
	for key in _extras:
		if _menu and game_options.RETAIL_KEYS.has(key) and not OWN_RETAIL_KEYS.has(key):
			continue
		if _extras[key] != _extras_original.get(key):
			out[key] = _extras[key]
	return out


## A display setting changed on the page: applied at once
func set_value(key: String, value) -> void:
	if not _open:
		return
	_pending.from_dict({key: value})
	_apply_pending()
	_sync()


func reset_defaults() -> void:
	if not _open:
		return
	if not _social_pending.is_empty():
		_social_pending.privacy = {"invites": "friends_or_room", "challenges": "friends_or_room", "requests": "anyone", "presence": "friends"}
		_social_pending.hidden = false
	_pending = DisplaySettings.new()
	_apply_pending()
	if game_options != null:
		var christmas_before = _extras.get("OpenBFMEChristmasMod")
		var mode_before = _extras.get(MODE_KEY)
		_extras = game_options.defaults()
		if not _christmas_locked().is_empty() and christmas_before != null:
			_extras.OpenBFMEChristmasMod = christmas_before
		if not _mode_locked().is_empty() and mode_before != null:
			_extras[MODE_KEY] = mode_before # lane UBERJOIN-1: Reset does not change the mode inside a room either
		if _menu:
			# the retail keys the shell's Reset sets are not this script's (their values in effect stay until ACCEPT / CANCEL)
			for key in game_options.RETAIL_KEYS:
				if not OWN_RETAIL_KEYS.has(key):
					_extras[key] = _extras_original[key]
		_apply_extras()
	if _menu:
		var r: Dictionary = shell.openbfme_menu_reset() # lane OPTS-5: RotWK's Reset of the original game's settings
		if not r.get("ok", false):
			printerr("GAME OPTIONS the Options menu: ", r.get("error", "?"))
	_ensure_keys_loaded()
	if not _keys_rows.is_empty():
		_capturing_action = ""
		_keys_error = ""
		for i in _keys_rows.size():
			var act := String(_keys_rows[i].action)
			var def_key := String(_keys_rows[i].default)
			_keys_pending[act] = def_key
			if shell != null and shell.has_method("validate_key_binding"):
				var vr: Dictionary = shell.validate_key_binding(act, def_key, {})
				if vr.get("ok", false):
					_keys_rows[i].key = String(vr.key)
					_keys_rows[i].display = String(vr.display)
					_keys_rows[i].changed = false
		_hotkeys.clear()
	if _tab == "Controls":
		_show_tab("Controls")
	else:
		_sync()


## lane OPTS-2: an extra (or mirrored retail) setting changed on the page: applied at once, written by ACCEPT
func set_extra(key: String, value: String) -> void:
	if not _open or game_options == null:
		return
	if not game_options.valid(key, value):
		printerr("GAME OPTIONS %s = '%s' is not a value it takes" % [key, value])
		return
	if key == MODE_KEY and not _mode_locked().is_empty():
		printerr("GAME OPTIONS %s is locked: %s" % [key, _mode_locked()]) # lane UBERJOIN-1: refused by name, never applied
		return
	if key == "OpenBFMEChristmasMod" and not _christmas_locked().is_empty():
		printerr("GAME OPTIONS ", _christmas_locked())
		return
	_extras[key] = value
	_apply_extras()
	_sync()


func extra_value(key: String):
	return _extras.get(key) if _open else null


func current_tab() -> String:
	return _tab


## F11 / Alt+Enter while the page is up (fps_overlay.gd hands them here): a change of the page's settings like a click on its controls, applied at
## once, written only by ACCEPT
func hotkey(key: String, value) -> void:
	set_value(key, value)


func pending_value(key: String):
	return _pending.to_dict()[key] if _open else null


## the row the page shows for `key` (null when the tab does not have it)
func row(key: String):
	return _rows.get(key)


func _apply_extras() -> void:
	var done: PackedStringArray = game_options.apply_global(_extras)
	print("GAME OPTIONS applied: %s%s" % [", ".join(done), "" if game_options.problems.is_empty() else " PROBLEMS " + str(game_options.problems)])


func _apply_pending() -> void:
	var r: Dictionary = _pending.apply(get_tree().root, _applied)
	_applied = _pending.copy()
	if overlay != null:
		overlay.preview = _pending.show_fps # the counter follows the box at once; the file only on ACCEPT
		overlay.refresh()
	print("GAME DISPLAY applied: %s%s" % [", ".join(r.applied), "" if r.problems.is_empty() else " PROBLEMS " + str(r.problems)])


# ---------------------------------------------------------------------------------------------------------------------------------
# the page's rows
# ---------------------------------------------------------------------------------------------------------------------------------
func _show_tab(name: String) -> void:
	_tab = name
	if not _open:
		return
	var spec := _spec()
	_rows.clear()
	for r in spec.rows:
		if not String(r.get("key", "")).is_empty():
			_rows[r.key] = r
	var res: Dictionary = shell.openbfme_page_show(spec)
	if not res.get("ok", false):
		printerr("GAME DISPLAY the OpenBFME page: ", res.get("error", "?"))


## The rows of the shown tab again (after a change: a row may change its value, its items or whether it is enabled)
func _sync() -> void:
	if not _open:
		return
	var spec := _spec()
	for r in spec.rows:
		if String(r.get("key", "")).is_empty():
			continue
		var old = _rows.get(r.key)
		if old != null and old.hash() == r.hash():
			continue
		_rows[r.key] = r
		shell.openbfme_page_set_row(r)


func _save_social(action: Dictionary) -> bool:
	var result: Dictionary = shell.online_social_apply(action)
	if result.get("ok", false): return true
	_social_save_error = "Online privacy was not saved: " + str(result.get("error", "social_unavailable"))
	if game_options != null: game_options.hold_gamma = _menu
	_show_tab("Online")
	return false


func _spec() -> Dictionary:
	var rows: Array
	var note: String = HELP.get("note:" + _tab, "")
	if _menu:
		_retail = shell.options_retail_rows()
	match _tab:
		"Display":
			rows = _display_rows()
			var method := DisplaySettings.renderer()
			note = note % [RENDERER_LABELS.get(method, method), ", ".join(DisplaySettings.scalers_for(method).map(func(x): return SCALER_LABELS[x]))]
		"Graphics":
			rows = _graphics_rows()
		"Camera":
			rows = _camera_rows()
		"Interface":
			rows = _interface_rows()
		"Audio":
			rows = _audio_rows()
		"Online":
			rows = _online_rows()
			if not _social_save_error.is_empty(): note = _social_save_error
		"Mode":
			rows = _mode_rows()
		"Controls":
			rows = []
			if not _capturing_action.is_empty():
				note = "Press a key for %s (Esc cancels, Backspace clears)." % _action_label(_capturing_action)
			elif not _keys_error.is_empty():
				note = _keys_error
	if not _save_error.is_empty():
		note = _save_error
	var spec := {
		"subtitle": SUBTITLE,
		"tabs_header": "OpenBFME",
		"tabs": TABS,
		"tab": TABS.find(_tab),
		"panel_header": _tab,
		"rows": rows,
		"note": note,
	}
	if _tab == "Controls":
		spec["list"] = _hotkey_list()
		spec["list_activates"] = true
	return spec


## lane OPTS-5: a row of the original game's settings as the shell describes it (null: the movie made no such control, the shell said so)
func _retail_row(key: String, column := 0):
	var r = _retail.get(key)
	if r == null:
		return null
	var out: Dictionary = r.duplicate()
	out["column"] = column
	return out


## the rows of `list` that exist (a retail row the movie lacks is left out)
static func _present(list: Array) -> Array:
	return list.filter(func(r): return r != null)


static func _choice(key: String, label: String, items: Array, value: int, help: String, enabled := true) -> Dictionary:
	return {"kind": "choice", "key": key, "label": label, "items": items, "value": value, "help": help, "enabled": enabled}


static func _check(key: String, label: String, on: bool, help: String) -> Dictionary:
	return {"kind": "check", "key": key, "label": label, "value": 1 if on else 0, "help": help}


static func _slider(key: String, label: String, lo: int, hi: int, value: int, text: String, help: String) -> Dictionary:
	return {"kind": "slider", "key": key, "label": label, "min": lo, "max": hi, "value": value, "value_text": text, "help": help}


func _resolution_list() -> Array:
	var screen := DisplayServer.window_get_current_screen()
	return DisplaySettings.resolutions(DisplayServer.screen_get_size(screen), get_tree().root.size)


func _resolution_choices() -> Array:
	var list := _resolution_list()
	var current: Vector2i = _pending.resolution if _pending.resolution != Vector2i.ZERO else get_tree().root.size
	if not list.has(current):
		list.append(current)
	return list


func _frame_limits() -> Array:
	# the presets, and the cap in effect when it is none of them (a --max-fps or a file value: "custom")
	var limits: Array = DisplaySettings.FRAME_LIMITS.duplicate()
	if not limits.has(_pending.max_fps):
		limits.append(_pending.max_fps)
	return limits


const PRESET_LABELS := {"auto": "Automatic", "high": "High", "low": "Low"}


func _display_rows() -> Array:
	var p = _pending
	var rows := []
	var detected: String = DisplaySettings.detected_preset(str(p.probe))
	var preset_items: Array = DisplaySettings.PRESETS.map(func(q): return "%s (%s)" % [PRESET_LABELS[q], PRESET_LABELS[detected]] if q == "auto" else PRESET_LABELS[q])
	rows.append(_choice("preset", "Graphics preset", preset_items, DisplaySettings.PRESETS.find(p.preset), HELP.preset))
	rows.append(_choice("window_mode", "Window mode", DisplaySettings.WINDOW_MODES.map(func(m): return WINDOW_MODE_LABELS[m]),
		DisplaySettings.WINDOW_MODES.find(p.window_mode), HELP.window_mode))
	var res := _resolution_choices()
	var current: Vector2i = p.resolution if p.resolution != Vector2i.ZERO else get_tree().root.size
	rows.append(_choice("resolution", "Resolution", res.map(func(r): return "%d x %d" % [r.x, r.y]), res.find(current),
		HELP.resolution_screen if p.window_mode != "windowed" else HELP.resolution_windowed))
	var vsync := VSYNC_ITEMS.map(func(v): return v[1])
	if p.vsync == "mailbox":
		vsync.append("Mailbox")
	rows.append(_choice("vsync", "Vertical sync", vsync, ["on", "off", "adaptive", "mailbox"].find(p.vsync), HELP.vsync))
	var limits := _frame_limits()
	rows.append(_choice("max_fps", "Frame rate limit", limits.map(func(f): return "Off" if f == 0 else ("%d fps" % f if DisplaySettings.FRAME_LIMITS.has(f) else "%d fps (custom)" % f)),
		limits.find(p.max_fps), HELP.max_fps))
	rows.append(_check("show_fps", "Show the frame rate (F11)", p.show_fps, HELP.show_fps))
	var pct := roundi(p.render_scale * 100.0)
	# the slider's positions are the 5% steps (10 .. 20): the gadget's thumb lands on what is applied
	rows.append(_slider("render_scale", "Render scale", roundi(DisplaySettings.SCALE_MIN * 100.0) / SCALE_STEP, roundi(DisplaySettings.SCALE_MAX * 100.0) / SCALE_STEP,
		roundi(float(pct) / SCALE_STEP), "%d%%" % pct, HELP.render_scale))
	var available: Array = DisplaySettings.scalers_for(DisplaySettings.renderer())
	var scalers := []
	for s in DisplaySettings.SCALERS:
		scalers.append({"text": SCALER_LABELS[s], "enabled": available.has(s)})
	rows.append(_choice("scaler", "Upscaling", scalers, DisplaySettings.SCALERS.find(p.scaler), HELP.scaler_full if p.render_scale >= 0.999 else HELP.scaler_scaled))
	# lane UI-6: the Widescreen view (Options.ini, applied to the game's camera at once)
	rows.append(_extra_choice("OpenBFMEWidescreen", "Widescreen view", WIDESCREEN_ITEMS, HELP.OpenBFMEWidescreen))
	# lane OPTS-5: the original game's Brightness (live while it moves, RW 0x91F90D)
	rows.append(_retail_row("Retail.Brightness"))
	return _present(rows)


static func _index_of(items: Array, value: String) -> int:
	for i in items.size():
		if items[i][0] == value:
			return i
	return 0


func _extra_choice(key: String, label: String, items: Array, help: String, disabled := []) -> Dictionary:
	var shown := []
	for it in items:
		shown.append({"text": it[1], "enabled": not disabled.has(it[0])})
	var r := _choice(key, label, shown, _index_of(items, str(_extras.get(key, ""))), help)
	r["values"] = items.map(func(it): return it[0])
	return r


func _extra_check(key: String, label: String, help: String) -> Dictionary:
	return _check(key, label, str(_extras.get(key, "no")) == "yes", help)


func _christmas_locked() -> String:
	var host: Node = game_options.mod_host() if game_options != null and game_options.has_method("mod_host") else null
	return host.option_locked("christmas") if host != null else ""


## lane OPTS-5: two columns: the original game's detail level and its custom settings (the Options screen's Graphics list and CUSTOM SETTINGS page) on
## the left, OpenBFME's renderer settings on the right ("beside them": the owner's layout)
func _graphics_rows() -> Array:
	var method := DisplaySettings.renderer()
	var no_aa := []
	if method == "gl_compatibility":
		no_aa.append("fxaa")
	if method != "forward_plus":
		no_aa.append("taa")
	var rows := [_retail_row("Retail.Detail")]
	for i in 9:
		rows.append(_retail_row("Retail.AdvancedOption%d" % i))
	for r in [
		_extra_choice("OpenBFMEAntiAliasing", "Anti-aliasing", AA_ITEMS, HELP.OpenBFMEAntiAliasing, no_aa),
		_extra_choice("OpenBFMEAnisotropic", "Anisotropic", ANISO_ITEMS, HELP.OpenBFMEAnisotropic),
		_extra_check("OpenBFMESoftParticles", "Soft particles", HELP.OpenBFMESoftParticles),
		_extra_check("OpenBFMEChristmasMod", L10n.t("game.options.christmas"), L10n.t("game.options.christmas_help")),
	]:
		if r.key == "OpenBFMEChristmasMod" and not _christmas_locked().is_empty():
			r["enabled"] = false
			r["help"] = _christmas_locked()
		r["column"] = 1
		rows.append(r)
	return _present(rows)


func _camera_rows() -> Array:
	return _present([
		_retail_row("Retail.ScrollSpeed"),
		_extra_choice("OpenBFMEEdgeScroll", "Edge scrolling", EDGE_ITEMS, HELP.OpenBFMEEdgeScroll),
		_extra_choice("OpenBFMERotateSpeed", "Rotation speed", ROTATE_ITEMS, HELP.OpenBFMERotateSpeed),
		_extra_choice("OpenBFMEMaxZoomOut", "Max zoom-out", MAX_ZOOM_ITEMS, HELP.OpenBFMEMaxZoomOut),
		_extra_choice("OpenBFMEFreeCamera", "Free camera", ZOOM_ITEMS, HELP.OpenBFMEFreeCamera),
		_extra_check("OpenBFMEInvertDragScroll", "Invert drag scrolling", HELP.OpenBFMEInvertDragScroll),
		_extra_check("OpenBFMEBattleLines", "Battle lines (Enhanced, experimental)", HELP.OpenBFMEBattleLines),
		_extra_check("OpenBFMEConfineMouse", "Keep the mouse in the window", HELP.OpenBFMEConfineMouse),
	])


func _interface_rows() -> Array:
	return _present([
		_extra_choice("OpenBFMEMainMenuStyle", "Main menu style", game_options.MENU_STYLES, HELP.OpenBFMEMainMenuStyle),
		_retail_row("Retail.HealthBars"),
		_extra_choice("OpenBFMEHealthBars", "Health bars", BARS_ITEMS, HELP.OpenBFMEHealthBars),
		_extra_check("AlternateMouseSetup", "Alternate mouse setup", HELP.AlternateMouseSetup),
		_extra_check("OpenBFMEGameClock", "Show the game clock", HELP.OpenBFMEGameClock),
		_extra_choice("OpenBFMEUIScale", "Interface scale", UI_SCALE_ITEMS, HELP.OpenBFMEUIScale),
		_extra_check("OpenBFMEPingWheel", "Ping wheel", HELP.OpenBFMEPingWheel),
		_extra_choice("OpenBFMEPingKey", "Ping key", PING_KEY_ITEMS, HELP.OpenBFMEPingKey),
		# lane CRASHACT-1: here, not on Online (that tab's rows already fill the page above its footer)
		_extra_check("OpenBFMECrashReports", "Send crash reports automatically", HELP.OpenBFMECrashReports),
	])


func _audio_rows() -> Array:
	var master := str(_extras.get("OpenBFMEMasterVolume", "100")).to_int()
	var devices := Array(AudioServer.get_output_device_list())
	var dev := str(_extras.get("OpenBFMEAudioDevice", "Default"))
	if not devices.has(dev):
		devices.append(dev)
	var r := _choice("OpenBFMEAudioDevice", "Output device", devices, devices.find(dev), HELP.OpenBFMEAudioDevice)
	r["values"] = devices
	return _present([
		_slider("OpenBFMEMasterVolume", "Master volume", 0, 100, master, "%d%%" % master, HELP.OpenBFMEMasterVolume),
		_retail_row("Retail.MusicVolume"),
		_retail_row("Retail.SoundFxVolume"),
		_retail_row("Retail.VoiceVolume"),
		_retail_row("Retail.AmbientVolume"),
		_retail_row("Retail.MovieVolume"),
		_retail_row("Retail.EAX3"),
		_retail_row("Retail.HighAudioQuality"),
		_extra_check("OpenBFMEMuteUnfocused", "Mute in the background", HELP.OpenBFMEMuteUnfocused),
		r,
	])


func _online_rows() -> Array:
	var rows := _present([
		_retail_row("Retail.OnlineIp"),
		_retail_row("Retail.OnlinePortNum"),
		_retail_row("Retail.SendDelay"),
		_retail_row("Retail.RefreshNat"),
		_extra_check("OpenBFMEShareResults", "Share my game results for statistics", HELP.OpenBFMEShareResults), # lane ONLINEHUB-1
		_extra_check("OpenBFMEShowPing", "Show my ping in the online menus", HELP.OpenBFMEShowPing), # lane ONLINEMENU-1
	])
	var available := not _social_pending.is_empty()
	var privacy: Dictionary = _social_pending.get("privacy", {})
	var labels := {"invites": "Game invitations", "challenges": "Challenges", "requests": "Player friend requests", "presence": "Show my status"}
	var items := {"invites": ["Friends and room players", "Friends only"], "challenges": ["Friends and room players", "Friends only"], "requests": ["Anyone", "Nobody"], "presence": ["Friends", "Nobody"]}
	for key in SOCIAL_CHOICES:
		rows.append(_choice("Social." + key, labels[key], items[key], SOCIAL_CHOICES[key].find(privacy.get(key, "")),
			"Saved to your online identity when you select ACCEPT." if available else (UNSUPPORTED_HELP if _social_unsupported else "Sign in to change online privacy."), available))
	rows.append(_choice("Social.hidden", "Online visibility", ["Visible", "Appear offline"], 1 if _social_pending.get("hidden", false) else 0,
		"Appearing offline hides your status from friends." if available else (UNSUPPORTED_HELP if _social_unsupported else "Sign in to change online visibility."), available))
	return rows


const MODE_KEY := "OpenBFMEMode"


## lane UBERJOIN-1: "" or the reason the mode row is locked: inside a lobby room (online or LAN) every player runs the room's mode, so it cannot change
func _mode_locked() -> String:
	if not room_getter.is_valid():
		return ""
	var where: String = str(room_getter.call())
	if where.is_empty():
		return ""
	return "You are in %s: its players all use the same mode, so this setting can't change now. Leave the room first." % where


func _mode_rows() -> Array:
	# the one game mode (docs/OPTIONS.md, docs/UBER.md); the help line says what Enhanced can't do
	var row := _extra_choice(MODE_KEY, "Game mode", MODE_ITEMS, HELP.OpenBFMEMode)
	var locked := _mode_locked()
	if not locked.is_empty():
		row["enabled"] = false # lane UBERJOIN-1: greyed, with the reason in the help line
		row["help"] = locked
	return [row]


func _hotkey_list() -> Array:
	if _hotkeys.is_empty() and shell != null and shell.has_method("get_command_map"):
		var r: Dictionary = shell.get_command_map(key_bindings_path)
		if not r.get("ok", false):
			return [["The hot keys could not be read: " + str(r.get("error", "?")), ""]]
		for row in r.rows:
			if not row.game or row.key == "KEY_NONE" or row.category == 7:
				continue # the shell's, the modifier-only and the DEBUG category's records (CommandMap Category, lookup RW 0xBF0B08: ... MISC 6, DEBUG 7)
			var name: String = row.display_name if not str(row.display_name).is_empty() else String(row.name).trim_prefix("META_").capitalize()
			var keys := PackedStringArray()
			if row.ctrl:
				keys.append("Ctrl")
			if row.alt:
				keys.append("Alt")
			if row.shift:
				keys.append("Shift")
			keys.append(String(row.key).trim_prefix("KEY_").capitalize())
			_hotkeys.append([name, " + ".join(keys) + (" (double)" if row.transition == 2 else "")])
		_hotkeys.append_array(_openbfme_key_rows(r))
	return _hotkeys


## lane KEYBIND-3 / KEYBIND-5 (issue #259; not retail): OpenBFME's own keys under the CommandMap's (OpenBFMEKeys.ini as the game reads it,
## GameClient/KeyBindings.h), a moved key with its default; double-clicking an OpenBFME key rebinds it in place
func _openbfme_key_rows(r: Dictionary) -> Array:
	var out := [["OpenBFME keys (OpenBFMEKeys.ini)", ""]]
	if _keys_rows.is_empty():
		for k in r.get("keys", []):
			var row: Dictionary = k.duplicate()
			_keys_rows.append(row)
			_keys_original[String(row.action)] = String(row.key)
			_keys_pending[String(row.action)] = String(row.key)
		for m in r.get("key_messages", []):
			print("GAME key bindings: ", m)
	_keys_list_offset = _hotkeys.size() + 1
	for k in _keys_rows:
		var val: String = "[Press a key...]" if String(k.action) == _capturing_action else (
			String(k.display) + (" (default %s)" % k.default if k.changed else ""))
		out.append([k.label, val])
	var refused := int(r.get("keys_refused", 0))
	if refused > 0:
		out.append(["OpenBFMEKeys.ini: %d line%s not used (see the log)" % [refused, "" if refused == 1 else "s"], ""])
	return out


func _action_label(action: String) -> String:
	for k in _keys_rows:
		if String(k.action) == action:
			return String(k.label)
	return action


func _ensure_keys_loaded() -> void:
	if not _keys_rows.is_empty() or shell == null or not shell.has_method("get_command_map"):
		return
	var r: Dictionary = shell.get_command_map(key_bindings_path)
	if not r.get("ok", false):
		return
	for k in r.get("keys", []):
		var row: Dictionary = k.duplicate()
		_keys_rows.append(row)
		_keys_original[String(row.action)] = String(row.key)
		_keys_pending[String(row.action)] = String(row.key)


func _on_controls_activate(row_index: int) -> void:
	if _keys_list_offset < 0:
		return
	var idx := row_index - _keys_list_offset
	if idx < 0 or idx >= _keys_rows.size():
		return
	_capturing_action = String(_keys_rows[idx].action)
	_keys_error = ""
	_hotkeys.clear()
	_show_tab("Controls")


func _input(event: InputEvent) -> void:
	if not _open or _capturing_action.is_empty():
		return
	if not (event is InputEventKey):
		return
	var kev := event as InputEventKey
	if not kev.pressed or kev.echo:
		return
	var code: int = kev.physical_keycode if kev.physical_keycode != KEY_NONE else kev.keycode
	if code in [KEY_CTRL, KEY_SHIFT, KEY_ALT, KEY_META]:
		return
	get_viewport().set_input_as_handled()
	if code == KEY_ESCAPE:
		_capturing_action = ""
		_keys_error = ""
		_hotkeys.clear()
		_show_tab("Controls")
		return
	if code == KEY_BACKSPACE:
		_apply_key_capture("NONE")
		return
	var key_text := _godot_key_to_binding_text(kev)
	if key_text.is_empty():
		_keys_error = "That key is not supported by OpenBFMEKeys.ini."
		_capturing_action = ""
		_hotkeys.clear()
		_show_tab("Controls")
		return
	_apply_key_capture(key_text)


func _apply_key_capture(key_text: String) -> void:
	var action := _capturing_action
	_capturing_action = ""
	if shell == null or not shell.has_method("validate_key_binding"):
		_keys_error = "Key binding validation is not available."
		_hotkeys.clear()
		_show_tab("Controls")
		return
	var vr: Dictionary = shell.validate_key_binding(action, key_text, _keys_pending)
	if not vr.get("ok", false):
		_keys_error = str(vr.get("error", "Invalid key binding"))
		_hotkeys.clear()
		_show_tab("Controls")
		return
	_keys_error = ""
	_keys_pending[action] = String(vr.key)
	for i in _keys_rows.size():
		if String(_keys_rows[i].action) == action:
			_keys_rows[i] = {
				"action": String(vr.action),
				"label": String(vr.label),
				"key": String(vr.key),
				"display": String(vr.display),
				"default": String(vr.default),
				"changed": bool(vr.changed),
			}
			break
	_hotkeys.clear()
	_show_tab("Controls")


static func _godot_key_to_binding_text(kev: InputEventKey) -> String:
	var code: int = kev.physical_keycode if kev.physical_keycode != KEY_NONE else kev.keycode
	var name := _godot_keycode_name(code)
	if name.is_empty():
		return ""
	var prefix := ""
	if kev.ctrl_pressed:
		prefix += "CTRL+"
	if kev.shift_pressed:
		prefix += "SHIFT+"
	if kev.alt_pressed:
		prefix += "ALT+"
	return prefix + name


static func _godot_keycode_name(code: int) -> String:
	if code >= KEY_A and code <= KEY_Z:
		return "KEY_" + char(code)
	if code >= KEY_0 and code <= KEY_9:
		return "KEY_" + char(code)
	if code >= KEY_F1 and code <= KEY_F12:
		return "KEY_F%d" % (code - KEY_F1 + 1)
	if code >= KEY_KP_0 and code <= KEY_KP_9:
		return "KEY_KP%d" % (code - KEY_KP_0)
	match code:
		KEY_UP: return "KEY_UP"
		KEY_DOWN: return "KEY_DOWN"
		KEY_LEFT: return "KEY_LEFT"
		KEY_RIGHT: return "KEY_RIGHT"
		KEY_TAB: return "KEY_TAB"
		KEY_PAUSE: return "KEY_PAUSE"
		KEY_SPACE: return "KEY_SPACE"
		KEY_ENTER: return "KEY_ENTER"
		KEY_HOME: return "KEY_HOME"
		KEY_END: return "KEY_END"
		KEY_PAGEUP: return "KEY_PGUP"
		KEY_PAGEDOWN: return "KEY_PGDN"
		KEY_INSERT: return "KEY_INS"
		KEY_DELETE: return "KEY_DEL"
		KEY_MINUS: return "KEY_MINUS"
		KEY_EQUAL: return "KEY_EQUAL"
		KEY_BRACKETLEFT: return "KEY_LBRACKET"
		KEY_BRACKETRIGHT: return "KEY_RBRACKET"
		KEY_SEMICOLON: return "KEY_SEMICOLON"
		KEY_APOSTROPHE: return "KEY_APOSTROPHE"
		KEY_QUOTELEFT: return "KEY_TICK"
		KEY_BACKSLASH: return "KEY_BACKSLASH"
		KEY_COMMA: return "KEY_COMMA"
		KEY_PERIOD: return "KEY_PERIOD"
		KEY_SLASH: return "KEY_SLASH"
		KEY_KP_DIVIDE: return "KEY_KPSLASH"
		_: return ""


func hotkey_count() -> int:
	return _hotkey_list().size()


# ---------------------------------------------------------------------------------------------------------------------------------
# the page's events
# ---------------------------------------------------------------------------------------------------------------------------------
## Lane OPTS-4 (NOT RETAIL: the Master volume is this rebuild's own). It behaves as RotWK's volume sliders do (RW 0x91F90D): the volume changes while
## the slider moves (the master bus, _apply_extras) and a sample plays so the player hears the level: the sound effects' sample (MiscAudio
## VolumeSampleSoundFX, a sword hit), started when none is sounding and left to end by itself, as retail leaves its voice sample.
var _master_sample := 0
func _master_preview(value: int) -> void:
	var audio: Node = audio_getter.call() if audio_getter.is_valid() else null
	if audio == null or not audio.is_booted():
		return
	audio.log_volume("MASTER", value / 100.0)
	if not audio.is_playing(_master_sample):
		_master_sample = audio.play_misc("VolumeSampleSoundFX")


func _on_value(key: String, value: int) -> void:
	if not _open:
		return
	if key.begins_with("Social."):
		if _social_pending.is_empty():
			return
		var field := key.trim_prefix("Social.")
		if field == "hidden" and value in [0, 1]:
			_social_pending.hidden = value == 1
		elif SOCIAL_CHOICES.has(field) and value >= 0 and value < SOCIAL_CHOICES[field].size():
			_social_pending.privacy[field] = SOCIAL_CHOICES[field][value]
		_sync()
		return
	match key:
		"preset":
			if value >= 0 and value < DisplaySettings.PRESETS.size():
				var bundle: Dictionary = DisplaySettings.preset_values(DisplaySettings.PRESETS[value], str(_pending.probe))
				bundle["preset"] = DisplaySettings.PRESETS[value]
				_pending.from_dict(bundle)
				_apply_pending()
				_sync()
		"window_mode":
			if value >= 0 and value < DisplaySettings.WINDOW_MODES.size():
				set_value("window_mode", DisplaySettings.WINDOW_MODES[value])
		"resolution":
			var list := _resolution_choices()
			if value >= 0 and value < list.size():
				set_value("resolution", DisplaySettings.resolution_text(list[value]))
		"vsync":
			var modes := ["on", "off", "adaptive", "mailbox"]
			if value >= 0 and value < modes.size():
				set_value("vsync", modes[value])
		"max_fps":
			var limits := _frame_limits()
			if value >= 0 and value < limits.size():
				set_value("max_fps", limits[value])
		"show_fps":
			set_value("show_fps", value != 0)
		"render_scale":
			set_value("render_scale", float(value * SCALE_STEP) / 100.0)
		"scaler":
			if value >= 0 and value < DisplaySettings.SCALERS.size():
				set_value("scaler", DisplaySettings.SCALERS[value])
		"OpenBFMEMasterVolume":
			set_extra(key, str(value))
			_master_preview(value)
		_:
			var r = _rows.get(key)
			if r == null:
				printerr("GAME OPTIONS the page sent a value for '%s', which the %s tab does not show" % [key, _tab])
				return
			if r.kind == "check":
				set_extra(key, "yes" if value != 0 else "no")
			elif r.has("values") and value >= 0 and value < r.values.size():
				set_extra(key, str(r.values[value]))
