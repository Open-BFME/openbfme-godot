## LAUNCHRESTART-1: when an open window may close itself for a newer launcher (scripts/core/self_restart.gd), and what keeps it open
## (main.gd _restart_waits_for). The swap itself runs in tools/release/test_launcher_restart.py with exported launchers.
extends SceneTree

const MainScene := preload("res://scenes/main.tscn")
const SelfRestart := preload("res://scripts/core/self_restart.gd")
const SelfUpdate := preload("res://scripts/core/self_update.gd")
const UpdateHelper := preload("res://scripts/core/update_helper.gd")
const MacOSUpdate := preload("res://scripts/core/macos_update.gd")


class Counted extends SelfRestart:
	var restarts := 0

	func _restart() -> void:
		restarts += 1
		set_process(false)


var _failures := 0


func _initialize() -> void:
	_run.call_deferred()


func _check(ok: bool, what: String) -> void:
	if not ok:
		_failures += 1
		print("SELF RESTART fail: " + what)


func _wait(ms: int) -> void:
	var t0 := Time.get_ticks_msec()
	while Time.get_ticks_msec() - t0 < ms:
		await process_frame


func _run() -> void:
	OS.set_environment("OPENBFME_TEST_LAUNCHER_OPTIONS", "")
	var main := MainScene.instantiate()
	root.add_child(main)
	await main._settle()
	await _reasons(main)
	await _timing(main)
	_check(not main._restart.is_processing() and not main._restart.running and not "closes and opens again" in main._status_text,
		"an up-to-date window never restarts itself: " + main._status_text)
	main.queue_free()
	await process_frame
	if _failures == 0:
		print("SELF RESTART OK")
	quit(0 if _failures == 0 else 1)


func _reasons(main: Control) -> void:
	if main._message.visible:
		main._message._dismiss()
	_check(main._restart != null, "an ordinary window restarts itself")
	_check(main._restart_waits_for() == "", "an idle window may close: " + main._restart_waits_for())
	main._paused = "game"
	_check(main._restart_waits_for() == "paused", "a paused download keeps the window")
	main._paused = ""
	main._quit_when_done = true
	_check(main._restart_waits_for() == "game", "a started game keeps the window")
	main._quit_when_done = false
	main._message.show_error("Title", "Text", "")
	_check(main._restart_waits_for() == "dialog", "an open message keeps the window")
	main._message._dismiss()
	main._verify_panel.visible = true
	_check(main._restart_waits_for() == "dialog", "the file check keeps the window")
	main._verify_panel.visible = false
	var picker := PopupMenu.new()
	picker.add_item("an open list")
	main.add_child(picker)
	picker.popup()
	_check(main._restart_waits_for() == "dialog", "an open list or file dialog keeps the window")
	picker.free()
	var tip := PopupPanel.new()
	tip.theme_type_variation = &"TooltipPanel"
	main.add_child(tip)
	tip.popup()
	_check(tip.visible and main._restart_waits_for() == "", "a tooltip does not: " + main._restart_waits_for())
	tip.free()
	main._multiplayer._name.text = "Eowyn"
	_check(main._restart_waits_for() == "typing", "typed text keeps the window")
	main._multiplayer._name.text = ""
	# a session lives in this process only: closing the window would sign the player out
	main._social.token = "session"
	main._social.me = {"pid": "p"}
	_check(main._social.is_signed_in() and main._restart_waits_for() == "signed-in", "a signed-in player keeps the window")
	main._social.token = ""
	main._social.me = {}
	main._social.busy = true
	_check(main._restart_waits_for() == "signed-in", "a sign-in under way keeps the window")
	main._social.busy = false
	main._multiplayer._oauth.busy = true
	_check(main._restart_waits_for() == "signed-in", "a sign-in in the browser keeps the window")
	main._multiplayer._oauth.busy = false
	_check(main._restart_waits_for() == "", "and nothing of it stays behind")
	# once the swap has begun, neither a game nor a job starts under it
	main._restart.running = true
	_check(main._play_blocked(), "no game starts while the launcher replaces itself")
	main._start_job(func() -> void: pass, "check")
	_check(main._thread == null and main._job_kind == "", "no job starts while the launcher replaces itself")
	main._restart.running = false
	_check(not main._play_blocked(), "Play works again after a swap that did not begin")


## the helper runs (a stand-in that only waits) while something comes up in the window, or while the player closes it
class WithHelper extends SelfRestart:
	var pid := 0
	var says_so := true
	var refused := []

	func _refused(_start: Dictionary, why: String) -> void:
		refused.append(why)

	func _begin() -> Dictionary:
		pid = OS.create_process("ping", ["-n", "60", "127.0.0.1"]) if OS.get_name() == "Windows" else OS.create_process("sleep", ["60"])
		var mark := FileAccess.open(UpdateHelper.mark_path(), FileAccess.WRITE)
		mark.store_string(str(pid if says_so else 0))
		mark.close()
		SelfUpdate._write_journal({"state": "begin", "tag": "v9.9.9", "attempts": 1})
		return {"exit": true, "message": "", "helper": pid, "tag": "v9.9.9"}


func _called_back(updater: RefCounted) -> void:
	var why := ["dialog"]
	var r := WithHelper.new(updater, func() -> String: return why[0], func() -> Dictionary: return {"screen": "play"})
	root.add_child(r)
	r._tag = "v9.9.9"
	await r._restart()
	_check(r.pid > 0 and not OS.is_process_running(r.pid) and SelfUpdate._read_journal().is_empty(), "a message that came up meanwhile stops the helper")
	_check(not r.running and r.is_processing() and SelfRestart.take_view(updater).is_empty(), "and the window waits again")
	r.set_process(false)
	r.says_so = false
	r._restart()   # not awaited: the window is closed while the helper starts
	while r._helper == 0:
		await process_frame
	_check(r.running and OS.is_process_running(r.pid), "the helper waits for the window to end")
	r.notification(Node.NOTIFICATION_WM_CLOSE_REQUEST)
	_check(not OS.is_process_running(r.pid) and SelfUpdate._read_journal().is_empty(), "a window the player closes stays closed")
	while r.running:   # its last frames still find the stopped helper
		await process_frame
	_check(r.refused.is_empty(), "a helper stopped with the window is no launcher that cannot start")
	r.free()
	updater.set_state("launcher", "self_restart", "")


## a Mac's staged package waits for its window to end, and the hourly check comes first: no error, whether it finds the same release or a
## newer one (the staged one goes first). The rules are checked here on every platform; the exchange is tools/release/test_macos_restart.py's.
func _staged_twice(updater: RefCounted) -> void:
	var folder := OS.get_user_data_dir().path_join("restart-test-mac")
	var files := {"VERSION": {"size": 1, "sha256": "0".repeat(64)}}
	var journal := {"schema": MacOSUpdate.JOURNAL_SCHEMA, "state": "staged", "root": folder, "candidate": folder.get_base_dir().path_join(".openbfme-update-t"),
		"version": "v9.9.9", "old_version": "v9.9.8", "old_files": files, "new_files": files, "manifest": "", "signature": "0".repeat(128),
		"asset_sha256": "0".repeat(64), "helper": MacOSUpdate._helper_swap("t"), "helper_launcher": MacOSUpdate._helper_launcher("t"), "txid": "t",
		"apply_pid": 0, "attempts": 0, "user_pick": false}
	var old_dir: String = updater.launcher_dir
	updater.launcher_dir = folder
	var mac := MacOSUpdate.new(updater)
	for state in ["staged", "deferred", "failed", "retiring-confirmed"]:
		journal.state = state
		var f := FileAccess.open(MacOSUpdate.journal_path(), FileAccess.WRITE)
		f.store_string(JSON.stringify(journal))
		f.close()
		_check(MacOSUpdate._read_transaction().ok, "the test's journal is a valid one: " + MacOSUpdate._read_transaction().error)
		var waits: bool = state in ["staged", "deferred"]
		for tag in ["v9.9.9", "v9.9.10"]:
			var again: Dictionary = mac._install({"tag": tag}, false, "u")
			_check(again.ok == waits and again.version == ("v9.9.9" if waits else ""), "a check finds %s while v9.9.9 is %s: %s" % [tag, state, again])
			var own: Dictionary = mac.stage_self_update({"tag": tag})
			_check(own.ok == (state != "failed" or tag == "v9.9.9") and (own.staged == "v9.9.9") == (waits or state == "failed" and own.ok),
				"and asks for the launcher of %s while v9.9.9 is %s: %s" % [tag, state, own])
		_check(not mac._install({"tag": "v9.9.7"}, true, "u").ok, "another version the player picks is not said to be staged")
	DirAccess.remove_absolute(MacOSUpdate.journal_path())
	updater.launcher_dir = old_dir


func _timing(main: Control) -> void:
	var updater: RefCounted = main.updater
	var dir := OS.get_user_data_dir().path_join("restart-test")
	DirAccess.make_dir_recursive_absolute(dir.path_join("update"))
	var old_dir: String = updater.launcher_dir
	updater.launcher_dir = dir
	var version: String = updater.info.version   # a development run has none that can be compared
	updater.info.version = "v9.9.8"
	var why := [""]
	var r := Counted.new(updater, func() -> String: return why[0], func() -> Dictionary: return {})
	root.add_child(r)
	_check(not r.is_processing(), "a window without an update has nothing to wait for")
	r.look()
	_check(not r.is_processing(), "nothing staged: nothing to wait for")
	var f := FileAccess.open(dir.path_join("update/VERSION.launcher"), FileAccess.WRITE)
	f.store_string("v9.9.9\n")
	f.close()
	_check(SelfRestart.pending(updater) == "v9.9.9", "the staged launcher is seen")
	# a start that has just been updated leaves update/ of its own version for the next start to clear away
	for own in ["v9.9.9", "v10.0.0"]:
		updater.info.version = own
		_check(SelfRestart.pending(updater) == "", "a launcher that is not newer than %s is no update" % own)
	updater.info.version = "v9.9.8"
	SelfUpdate._write_journal({"state": "confirmed", "tag": "v9.9.9"})
	_check(SelfRestart.pending(updater) == "", "nor one that another start has put in place already")
	SelfUpdate._end_journal()
	_staged_twice(updater)
	await _called_back(updater)
	# the launcher of an older release the player picked may not know what to say: it goes on by itself, unless it ends at once
	var silent := OS.create_process("ping", ["-n", "60", "127.0.0.1"]) if OS.get_name() == "Windows" else OS.create_process("sleep", ["60"])
	var t0 := Time.get_ticks_msec()
	_check(await SelfRestart.helper_started(updater, {"helper": silent, "tag": "v9.9.7"}, false) == "" and
		Time.get_ticks_msec() - t0 < SelfRestart.OLDER_MS + 2000, "an older release's launcher that runs is given time, not a word")
	OS.kill(silent)
	_check(await SelfRestart.helper_started(updater, {"helper": silent, "tag": "v9.9.7"}, false) == SelfRestart.ENDED, "one that ended did not start")
	why[0] = "job"
	r.look()
	await _wait(SelfRestart.IDLE_MS + 500)
	_check(r.restarts == 0, "a busy window stays however long it takes")
	why[0] = ""
	await _wait(SelfRestart.IDLE_MS - 1000)
	_check(r.restarts == 0, "the quiet time starts when the window is free")
	Input.parse_input_event(InputEventMouseMotion.new())
	await _wait(SelfRestart.IDLE_MS - 1000)
	_check(r.restarts == 0, "input starts the quiet time again")
	await _wait(2000)
	_check(r.restarts == 1, "a free window restarts after the quiet time")
	# once per version
	updater.set_state("launcher", "self_restart", "v9.9.9")
	r.look()
	_check(SelfRestart.pending(updater) == "" and not r.is_processing(), "the same version never restarts the window again")
	updater.set_state("launcher", "self_restart", "")
	SelfRestart.note_start(updater, PackedStringArray([SelfUpdate.UPDATE_WAITS + "v9.9.9"]))
	_check(SelfRestart.pending(updater) == "", "nor after a start that says the update waits")
	r.queue_free()
	# what the closed window showed is handed over once
	updater.set_state("launcher", "reopen", {"screen": "mods", "position": Vector2i(10, 20), "size": Vector2i(1280, 720), "mode": 0})
	var kept := SelfRestart.take_view(updater)
	_check(kept.get("screen") == "mods" and kept.get("size") == Vector2i(1280, 720), "the view comes back as it was kept")
	_check(SelfRestart.take_view(updater).is_empty(), "an ordinary start later has none")
	_check(Array(SelfUpdate.forwarded(PackedStringArray(["--after-update=v1.0.0", SelfUpdate.UPDATE_WAITS + "v1.0.1", "--offline",
		"--macos-update-confirm=/x/macos-update.json"]))) == ["--offline"],
		"the new launcher does not inherit the marks of an earlier swap")
	updater.launcher_dir = old_dir
	updater.info.version = version
