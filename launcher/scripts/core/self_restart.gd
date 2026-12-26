## Lane LAUNCHRESTART-1: the last step of an update of the launcher itself. A newer launcher is staged beside this one while the window is
## open (Updater.stage_self_update) and used to wait there until the player closed the launcher and started it again. Now the window
## closes and opens again by itself, through the same journaled swap a start runs (SelfUpdate.on_start). Not on a Mac: its package swap
## (macos_update.gd) starts a helper that cannot say yet whether it runs, so a Mac's update waits for the next start as before.
##
## The rules, in this order:
##   * never in the player's way: `busy` says why the window has to stay (a download, an open dialog, typed text, a sign-in, which is kept
##     in memory only, a window that is not in front: a window opening by itself would take the keyboard from another program), and nothing
##     may have been pressed or moved for IDLE_MS. Until then the update waits; closing and starting the launcher applies it as before;
##   * once per version (state.cfg launcher/self_restart): a swap that does not work (a read-only folder) opens the previous
##     launcher again, which must not close itself for the same version over and over. Its next ordinary start tries again;
##   * a launcher closes only when the helper runs (helper_started; an ordinary start asks too): a newer launcher that cannot start would
##     otherwise leave the player with none;
##   * while the helper starts, this window takes no input; when something has come up all the same, or the player closes the window, the
##     helper is stopped: it has replaced nothing before this process ends;
##   * the new window shows the same screen, at the same place and size.
extends Node

const Log := preload("res://scripts/core/launcher_log.gd")
const SelfUpdate := preload("res://scripts/core/self_update.gd")
const Semver := preload("res://scripts/core/semver.gd")
const L10n := preload("res://scripts/l10n/l10n.gd")

const IDLE_MS := 3000
const HELPER_MS := 15000
const NOT_IN_FRONT := "not-in-front"

signal status(text: String)

var updater: RefCounted
var busy: Callable      # () -> String: why the window must stay open now ("" when it may close)
var view: Callable      # () -> Dictionary: what the new window shows again
var running := false    # the swap has begun: no game and no job starts any more
var _tag := ""          # the staged version this window closes for
var _helper := 0        # its process id, from its start until this window ends
var _waiting := ""      # the last logged reason
var _quiet_since := 0


func _init(owner_updater: RefCounted, why_busy: Callable, what_view: Callable) -> void:
	updater = owner_updater
	busy = why_busy
	view = what_view


func _ready() -> void:
	set_process(false)  # not in _init: Godot turns _process on when the node becomes ready


## the version of the newer launcher staged beside this one; "" when there is none, when a window already closed itself for it once, or
## when it only waits to be cleared away: a start leaves update/ of the version it runs (or has put in place) for the next start
static func pending(for_updater: RefCounted) -> String:
	var info: RefCounted = for_updater.info
	if info.platform() == "macos-universal":
		return ""
	var tag := SelfUpdate.staged_version(for_updater)
	if not Semver.is_valid(tag) or not Semver.is_valid(info.version) or Semver.compare(tag, info.version) <= 0:
		return ""
	if tag == str(for_updater.get_state("launcher", "self_restart", "", true)) or tag in for_updater.get_state("launcher", "rejected_launcher", [], true):
		return ""
	return "" if SelfUpdate.replaced_by(tag) else tag


## a job ended: is a newer launcher ready?
func look() -> void:
	if running:
		return
	var tag := pending(updater)
	if tag != "" and tag != _tag:
		Log.line("LAUNCHER the launcher %s is ready: this window closes and opens again as soon as it is not in use" % tag)
	_tag = tag
	_waiting = ""
	_quiet_since = Time.get_ticks_msec()
	set_process(tag != "")


func _input(_event: InputEvent) -> void:
	_quiet_since = Time.get_ticks_msec()
	if running:
		get_viewport().set_input_as_handled()


func _notification(what: int) -> void:
	if what == NOTIFICATION_WM_CLOSE_REQUEST and _helper > 0:
		Log.line("LAUNCHER the window was closed: the update to %s waits for the next start" % _tag)
		SelfUpdate.call_back(_helper)
		_helper = 0


func _process(_delta: float) -> void:
	if _tag == "":
		set_process(false)
		return
	var why: String = busy.call()
	if why != "":
		_quiet_since = Time.get_ticks_msec()
		if why != _waiting:
			Log.line("LAUNCHER the update of the launcher to %s waits: %s" % [_tag, why])
		_waiting = why
		return
	if Time.get_ticks_msec() - _quiet_since >= IDLE_MS:
		_restart()


func _restart() -> void:
	running = true
	set_process(false)
	status.emit(L10n.t("launcher.self_restart.restarting", {"version": _tag}))
	await get_tree().process_frame   # the line above is drawn before the helper is started
	await get_tree().process_frame
	updater.set_state("launcher", "self_restart", _tag)
	updater.set_state("launcher", "reopen", view.call())
	var start := _begin()
	_helper = start.get("helper", 0)
	var started: bool = _helper > 0 and await helper_started(get_tree(), _helper, _tag, true)
	var why: String = busy.call() if started else ""
	if started and why in ["", NOT_IN_FRONT]:  # a starting program may already have been put in front
		Log.line("LAUNCHER this window closes; the launcher %s opens in its place" % _tag)
		_helper = 0
		get_tree().quit(0)
		return
	updater.set_state("launcher", "reopen", {})
	running = false
	if started:
		Log.line("LAUNCHER the update of the launcher to %s waits again: %s" % [_tag, why])
		SelfUpdate.call_back(_helper)
		updater.set_state("launcher", "self_restart", "")
		look()
	else:
		status.emit(L10n.t("launcher.self_restart.stays", {"version": _tag}))
	_helper = 0


func _begin() -> Dictionary:
	return SelfUpdate.on_start(updater, SelfUpdate.forwarded(OS.get_cmdline_user_args()))


## waits, with the main loop alive, until the helper `pid` has said that it runs (SelfUpdate.helper_runs). False when it ended without a
## word: it could not start, and nothing was touched (it waits for this process to end first). `strict`: one that says nothing for
## HELPER_MS is stopped and counts as not started; an ordinary start lets it go on, as it always did.
static func helper_started(tree: SceneTree, pid: int, tag: String, strict: bool) -> bool:
	var t0 := Time.get_ticks_msec()
	while OS.is_process_running(pid) and not SelfUpdate.helper_runs(pid) and Time.get_ticks_msec() - t0 < HELPER_MS:
		await tree.create_timer(0.05).timeout
	var alive := OS.is_process_running(pid)
	if SelfUpdate.helper_runs(pid) or (alive and not strict):
		return true
	Log.line("LAUNCHER the launcher %s did not start as the update helper (%s): this one stays open" % [tag,
		"no word from it in %d s" % (HELPER_MS / 1000) if alive else "it ended"])
	if alive:
		OS.kill(pid)
	return false


# ---- the new window -----------------------------------------------------------------------------------------------------------------------

## what the window that closed itself showed: {} at an ordinary start. Read once.
static func take_view(for_updater: RefCounted) -> Dictionary:
	var kept = for_updater.get_state("launcher", "reopen", {}, true)
	if typeof(kept) != TYPE_DICTIONARY or kept.is_empty():
		return {}
	for_updater.set_state("launcher", "reopen", {})
	return kept


## a start by the helper that could not replace this launcher (SelfUpdate.UPDATE_WAITS) counts as this version's one try, whoever began it
static func note_start(for_updater: RefCounted, args: PackedStringArray) -> void:
	for a in args:
		if a.begins_with(SelfUpdate.UPDATE_WAITS):
			for_updater.set_state("launcher", "self_restart", a.substr(SelfUpdate.UPDATE_WAITS.length()))


static func window_view(win: Window) -> Dictionary:
	return {"mode": win.mode, "position": win.position, "size": win.size}


## the old window's place and size, when it is still on a screen
static func restore_window(win: Window, kept: Dictionary) -> void:
	if kept.get("mode") == Window.MODE_MAXIMIZED:
		win.mode = Window.MODE_MAXIMIZED
		return
	var position = kept.get("position")
	var size = kept.get("size")
	if typeof(position) != TYPE_VECTOR2I or typeof(size) != TYPE_VECTOR2I or size.x < win.min_size.x or size.y < win.min_size.y:
		return
	for s in DisplayServer.get_screen_count():
		if DisplayServer.screen_get_usable_rect(s).encloses(Rect2i(position, size)):
			win.size = size
			win.position = position
			return
