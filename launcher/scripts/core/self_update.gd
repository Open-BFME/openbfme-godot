## Lane LAUNCH-1: replacing the launcher with a staged update (Updater.stage_self_update), crash-safe (Sol r1: a kill between the old
## two-file renames left a launcher that could not load its project data).
##
## The launcher is ONE file (its pack is embedded, launcher/export_presets.cfg), so "the launcher" is always exactly the executable at
## its name, and every step below either leaves that file untouched or replaces it in one atomic rename. A persistent journal,
## user://launcher-update.json {state, tag, from, old_sha256, new_sha256, attempts}, records the transaction; every start runs on_start
## first (before anything else; the code is in whichever complete executable is at the name) and completes or undoes it:
##
##   1. the running launcher (old) sees <dir>/update/ staged: it checks every staged file against the cached signed manifest of that
##      version (a mismatch removes update/), writes the journal (state "begin", the old executable's SHA-256 and the new one's FROM THE
##      SIGNED MANIFEST),
##      starts the staged executable as the HELPER (<dir>/update/<exe> -- --apply-update=<dir>) and exits once that says it runs;
##   2. the helper waits for the old process to end (_old_runs; on Windows _replace_when_free, just before the rename), then:
##      <exe> -> <exe>.old (a verified copy), update/<exe> -> <exe>.new (a verified copy), and <exe>.new renamed over <exe> in one
##      atomic rename (Linux rename(2); Windows MoveFileEx with MOVEFILE_REPLACE_EXISTING,
##      through `cmd /c move /y`, because Godot's DirAccess.rename removes the target first); journal "placed";
##   3. the helper starts the new <exe> with --after-update; the new launcher sets the journal to "confirmed" as the first thing it does;
##      the helper polls for that from its main loop (a windowed launcher must keep handling messages: under Wine a new Godot process
##      did not get past its start otherwise, so on Windows the swap happens only at a start with a window) and exits;
##   4. not confirmed within START_TIMEOUT_MS (or the new process ended first): the helper stops it (its own child, by pid), puts
##      <exe>.old back over <exe> with the same atomic rename, journal "rolled-back", records the version as rejected (never staged
##      again automatically) and starts the previous launcher. When the launcher cannot be replaced at all (a full disk, a read-only
##      folder), the helper starts the untouched previous launcher with --update-waits: the player is never left without a window, and
##      that start does not try the swap again (LAUNCHRESTART-1);
##   5. the next start after "confirmed" removes <exe>.old, update/ and the journal (the previous launcher is kept until the new one
##      has started once).
## Recovery at a start, by journal state and the SHA-256 of the executable at the name: "begin" with the new executable in place (the
## helper died after its rename) counts as placed; "begin" with the old one retries the helper (at most MAX_ATTEMPTS, then the update is
## rejected); "placed" with the new one confirms (it started); "placed" or "rolled-back" with the old one ends the transaction as
## rejected. Each step is killed in turn by tools/release/test_launcher.py (--test-kill-at, test builds only).
extends RefCounted

const Log := preload("res://scripts/core/launcher_log.gd")
const Updater := preload("res://scripts/core/updater.gd")
const Semver := preload("res://scripts/core/semver.gd")
const L10n := preload("res://scripts/l10n/l10n.gd")

const START_TIMEOUT_MS := 60000
const MAX_ATTEMPTS := 3
const OLD_ENDS_MS := 30000  # how long the helper waits for the launcher that started it to end
const DOCS := ["README.txt", "LICENSE", "NOTICE", "VERSION"]
const UPDATE_WAITS := "--update-waits="  # LAUNCHRESTART-1: the helper could not replace this launcher; <version> waits for the next start


static func journal_path() -> String:
	return OS.get_user_data_dir().path_join("launcher-update.json")


## LAUNCHRESTART-1: the helper's sign of life, a file with its process id, written before anything else. The launcher that started it
## ends only then (SelfRestart.helper_started). A file of its own: the journal is replaced while it is written, and only the helper writes it by then.
static func _helper_mark() -> String:
	return OS.get_user_data_dir().path_join("launcher-update.helper")


static func helper_runs(pid: int) -> bool:
	return FileAccess.file_exists(_helper_mark()) and FileAccess.get_file_as_string(_helper_mark()).to_int() == pid


## this window goes on after all: its helper, which waits for this process to end, is stopped before it has replaced anything
static func call_back(pid: int) -> void:
	OS.kill(pid)
	_end_journal()


## whether this start follows a swap: the window it replaces may still be closing (main.gd waits for the launcher lock then)
static func follows_swap(user_args: PackedStringArray) -> bool:
	return _arg(user_args, "--after-update=") != "" or _arg(user_args, UPDATE_WAITS) != ""


## whether another start has put the launcher `tag` in place already, while this window was open: the next start runs it
static func replaced_by(tag: String) -> bool:
	var j := _read_journal()
	return j.get("tag", "") == tag and j.get("state", "") in ["placed", "confirmed"]


## the version of the launcher staged beside this one, "" when there is none
static func staged_version(updater: RefCounted) -> String:
	if updater.launcher_dir == "":
		return ""
	return FileAccess.get_file_as_string(updater.launcher_dir.path_join("update").path_join("VERSION.launcher")).strip_edges()


static func _read_journal() -> Dictionary:
	if not FileAccess.file_exists(journal_path()):
		return {}
	var j = JSON.parse_string(FileAccess.get_file_as_string(journal_path()))
	if typeof(j) != TYPE_DICTIONARY or not j.has("state") or not j.has("tag"):
		# a journal cut short by a crash while it was written: write_journal writes a temporary file and renames it, so this is not
		# expected; treat it as no transaction (the executable at the name is complete either way)
		Log.line("LAUNCHER the update journal is unreadable: ignored")
		DirAccess.remove_absolute(journal_path())
		return {}
	return j


## the journal is written to a temporary file and renamed over the old one (Linux: atomic; Windows: Godot removes the old journal
## first, so a crash in between leaves no journal: the executable at the name is complete either way, and a staged update is retried)
static func _write_journal(j: Dictionary) -> void:
	var tmp := journal_path() + ".tmp"
	var f := FileAccess.open(tmp, FileAccess.WRITE)
	f.store_string(JSON.stringify(j))
	f.flush()
	f.close()
	DirAccess.rename_absolute(tmp, journal_path())


static func _end_journal() -> void:
	DirAccess.remove_absolute(journal_path())


static func sha256_of(path: String) -> String:
	var f := FileAccess.open(path, FileAccess.READ)
	if f == null:
		return ""
	var hc := HashingContext.new()
	hc.start(HashingContext.HASH_SHA256)
	while f.get_position() < f.get_length():
		hc.update(f.get_buffer(1 << 20))
	return hc.finish().hex_encode()


## copy `from` to `to` through `to`.tmp and a rename; true when `to` then has the SHA-256 `sha`
static func _copy_verified(from: String, to: String, sha: String) -> bool:
	var tmp := to + ".tmp"
	DirAccess.remove_absolute(tmp)
	if DirAccess.copy_absolute(from, tmp) != OK or sha256_of(tmp) != sha:
		DirAccess.remove_absolute(tmp)
		return false
	if FileAccess.file_exists(to):
		DirAccess.remove_absolute(to)
	if DirAccess.rename_absolute(tmp, to) != OK:
		return false
	if OS.get_name() != "Windows":
		FileAccess.set_unix_permissions(to, FileAccess.get_unix_permissions(from))
	return true


## rename `from` over `to` in one atomic step (the executable at `to` is never missing)
static func _replace_atomically(from: String, to: String) -> bool:
	if OS.get_name() == "Windows":
		# MoveFileEx(MOVEFILE_REPLACE_EXISTING): cmd's `move /y` (Godot's DirAccess.rename deletes the target first)
		var out := []
		var code := OS.execute("cmd.exe", ["/c", "move", "/y", from.replace("/", "\\"), to.replace("/", "\\")], out, true)
		return code == 0 and not FileAccess.file_exists(from)
	return DirAccess.rename_absolute(from, to) == OK


## Windows does not replace an executable that runs, and the window that started this helper may still be closing: the rename waits until
## `to` can be opened for writing (its folder can be written: `from` was just made there)
static func _replace_when_free(from: String, to: String) -> bool:
	var t0 := Time.get_ticks_msec()
	while OS.get_name() == "Windows" and Time.get_ticks_msec() - t0 < OLD_ENDS_MS:
		var w := FileAccess.open(to, FileAccess.READ_WRITE)
		if w != null:
			w.close()
			break
		OS.delay_msec(50)
	return _replace_atomically(from, to)


## Linux: whether process `pid`, which is not a child of this one, still runs (OS.is_process_running only knows this process's own
## children). One that has ended and was not collected yet (state Z) has closed everything. Windows has no such list: _replace_when_free
static func _old_runs(pid: int) -> bool:
	var f := FileAccess.open("/proc/%d/stat" % pid, FileAccess.READ)
	if f == null:
		return false
	var after_name := f.get_buffer(4096).get_string_from_utf8()  # "<pid> (<name>) <state> ..."; a /proc file reports no length
	after_name = after_name.substr(after_name.rfind(")") + 1).strip_edges()
	return after_name != "" and not after_name.left(1) in ["Z", "X"]


static func _reject(updater: RefCounted, tag: String) -> void:
	var rejected: Array = updater.get_state("launcher", "rejected_launcher", [], true)
	if not tag in rejected:
		rejected.append(tag)
	updater.set_state("launcher", "rejected_launcher", rejected)


static func _arg(user_args: PackedStringArray, prefix: String) -> String:
	for a in user_args:
		if a.begins_with(prefix):
			return a.substr(prefix.length())
	return ""


static func forwarded(user_args: PackedStringArray) -> PackedStringArray:
	var out := PackedStringArray()
	for a in user_args:
		if not a.begins_with("--apply-update=") and not a.begins_with("--after-update=") and not a.begins_with("--old-pid=") \
				and not a.begins_with(UPDATE_WAITS):
			out.append(a)
	return out


static func _start(exe: String, extra: Array, user_args: PackedStringArray) -> int:
	var args := PackedStringArray(["--headless"] if DisplayServer.get_name() == "headless" else [])
	args.append("--")
	args.append_array(extra)
	args.append_array(forwarded(user_args))
	return OS.create_process(exe, args)


## Called first at every start of a packaged launcher (and of the helper). Returns {exit, message}: exit true when this process must
## quit now (`helper`: the process id of the helper it started); with `swap` the caller polls poll(swap) from its main loop, quits on
## "confirmed" and calls roll_back on a failure.
## `begin_swap` false (lane ONEZIP-1: a game started directly waits for this launcher's answer, scripts/core/game_start.gd): an
## interrupted update is completed or undone as always, but a staged update is not begun now; that run begins it once the game has
## its answer.
static func on_start(updater: RefCounted, user_args: PackedStringArray, begin_swap := true) -> Dictionary:
	var info: RefCounted = updater.info
	if updater.macos_updates_enabled():
		return updater.macos_update_on_start(user_args, begin_swap)
	if info.platform() == "macos-universal":
		if _arg(user_args, "--apply-update=") != "" or "--self-update" in user_args:
			Log.line("LAUNCHER macOS launcher self-update is unsupported; replace both app bundles manually")
		return {"exit": false, "message": ""}
	var apply_dir := _arg(user_args, "--apply-update=")
	if apply_dir != "":
		return _helper(updater, apply_dir, user_args)
	var dir: String = updater.launcher_dir
	if dir == "":
		return {"exit": false, "message": ""}
	var exe := dir.path_join(updater.launcher_files()[0])
	var j := _read_journal()
	var message := ""
	var waits := _arg(user_args, UPDATE_WAITS)
	if waits != "":
		begin_swap = false
		message = L10n.t("launcher.self_update.waits", {"version": waits})
	if not j.is_empty():
		var mine := sha256_of(exe)
		var state: String = j.state
		if state == "begin" and mine == j.new_sha256:
			state = "placed"  # the helper died after its rename
		if state == "placed" and mine == j.new_sha256:
			if Updater.kill_at == "no-confirm" and _arg(user_args, "--after-update=") != "":
				Log.line("LAUNCHER test: the new launcher quits without confirming its start")
				return {"exit": true, "message": ""}
			j.state = "confirmed"
			_write_journal(j)
			# lane ONEZIP-1 r2: beside a combined package's game, the signed manifest of this launcher's release proves it (Updater.check_launcher)
			updater.write_launcher_proof(dir, j.tag)
			Updater.test_point("after-update-confirmed")
			Log.line("LAUNCHER %s started after the update from %s" % [info.version, j.from])
			message = L10n.t("launcher.self_update.updated", {"version": info.version})
			if _arg(user_args, "--after-update=") != "":
				return {"exit": false, "message": message}  # the helper is still waiting: the rest is done at the next start
		if j.state == "confirmed" and mine == j.new_sha256:
			updater.write_launcher_proof(dir, j.tag)   # again, in case the confirmed launcher ended before it was written
			for f in [exe + ".old", exe + ".new", exe + ".old.tmp", exe + ".new.tmp"]:
				DirAccess.remove_absolute(f)
			# LAUNCHRESTART-1: a still newer launcher staged since then (a window open for a day) stays: it is applied below
			var newer: bool = staged_version(updater) not in ["", j.tag]
			if not newer:
				updater.remove_tree(dir.path_join("update"))
			if newer or not DirAccess.dir_exists_absolute(dir.path_join("update")):
				_end_journal()
				Log.line("LAUNCHER removed the previous launcher (%s)" % j.from)
		elif state == "begin" and mine == j.old_sha256:
			if int(j.get("attempts", 1)) >= MAX_ATTEMPTS:
				Log.line("LAUNCHER the update to %s did not complete after %d attempts: given up" % [j.tag, MAX_ATTEMPTS])
				_reject(updater, j.tag)
				updater.remove_tree(dir.path_join("update"))
				_end_journal()
			else:
				Log.line("LAUNCHER the update to %s was interrupted before the launcher was replaced: it is retried" % j.tag)
		elif mine == j.old_sha256:
			Log.line("LAUNCHER the update to %s was rolled back; staying on %s" % [j.tag, info.version])
			_reject(updater, j.tag)
			updater.remove_tree(dir.path_join("update"))
			DirAccess.remove_absolute(exe + ".new")
			DirAccess.remove_absolute(exe + ".old")
			_end_journal()
		elif mine != j.new_sha256:
			Log.line("LAUNCHER the update journal names other launchers than this one: ended")
			_end_journal()
	var staged := dir.path_join("update")
	var tag := staged_version(updater)
	if tag == "" or not begin_swap:
		return {"exit": false, "message": message}
	if tag in updater.state.get_value("launcher", "rejected_launcher", []):
		updater.remove_tree(staged)
		return {"exit": false, "message": message}
	# lane ONEZIP-1 (closes S-4480): the swap also runs without a window, on Windows too (a game started directly runs this launcher that
	# way); tools/release/onezip_windows_test.py kills it at every step natively and under Wine
	var helper := staged.path_join(updater.launcher_files()[0])
	# round 3: the staged files are checked against the signed manifest NOW, and the journal takes the executable's SHA-256 from it (a
	# file swapped into update/ after staging used to be run unchecked: the helper only compared the file with itself)
	var signed: Dictionary = updater.check_staged(dir, tag)
	if signed.ok and (not Semver.is_valid(tag) or not Semver.is_valid(info.version) or Semver.compare(tag, info.version) <= 0):
		signed = {"ok": false, "error": L10n.t("launcher.self_update.not_newer", {"tag": tag, "version": info.version})}
	if not signed.ok:
		Log.line("LAUNCHER removed the staged launcher update: %s" % signed.error)
		updater.remove_tree(staged)
		return {"exit": false, "message": message}
	var attempts := 1
	j = _read_journal()
	if not j.is_empty() and j.tag == tag:
		attempts = int(j.get("attempts", 1)) + 1
	_write_journal({"state": "begin", "tag": tag, "from": info.version, "old_sha256": sha256_of(exe), "new_sha256": signed.new_sha256,
		"attempts": attempts, "knows_waits": true})
	Updater.test_point("swap-journal")
	DirAccess.remove_absolute(_helper_mark())
	var pid := _start(helper, ["--apply-update=" + dir, "--old-pid=%d" % OS.get_process_id()], user_args)
	if pid <= 0:
		Log.line("LAUNCHER the launcher update %s could not be started; staying on %s" % [tag, info.version])
		return {"exit": false, "message": message}
	Log.line("LAUNCHER started the update to %s (pid %d); this launcher (%s) exits" % [tag, pid, info.version])
	Updater.test_point("swap-helper-started")
	return {"exit": true, "message": "", "helper": pid}


## the helper: the staged new launcher, run from <dir>/update/, replaces <dir>/<exe>
static func _helper(updater: RefCounted, dir: String, user_args: PackedStringArray) -> Dictionary:
	var info: RefCounted = updater.info
	var own := OS.get_executable_path()
	var exe := dir.path_join(updater.launcher_files()[0])
	var j := _read_journal()
	if own.get_base_dir().simplify_path() != dir.path_join("update").simplify_path() or j.is_empty() or j.state != "begin":
		Log.line("LAUNCHER --apply-update ignored: not the staged launcher of an update in progress")
		return {"exit": true, "message": ""}
	var mark := FileAccess.open(_helper_mark(), FileAccess.WRITE)
	if mark != null:
		mark.store_string(str(OS.get_process_id()))
		mark.close()
	var old_pid := _arg(user_args, "--old-pid=").to_int()
	var t0 := Time.get_ticks_msec()
	while old_pid > 0 and _old_runs(old_pid) and Time.get_ticks_msec() - t0 < OLD_ENDS_MS:
		OS.delay_msec(50)
	Updater.test_point("helper-start")
	if sha256_of(own) != j.new_sha256:
		Log.line("LAUNCHER the staged launcher changed after it was verified: the update is abandoned")
		_reject(updater, j.tag)
		_end_journal()
		return _give_back(exe, j, user_args)
	var current := sha256_of(exe)
	if current == j.old_sha256:
		if not _copy_verified(exe, exe + ".old", j.old_sha256):
			Log.line("LAUNCHER the previous launcher could not be backed up (is the folder full or read-only?): the update waits")
			return _give_back(exe, j, user_args)
		Updater.test_point("helper-backup")
		if not _copy_verified(own, exe + ".new", j.new_sha256):
			Log.line("LAUNCHER the new launcher could not be copied next to the old one: the update waits")
			return _give_back(exe, j, user_args)
		Updater.test_point("helper-copied")
		if not _replace_when_free(exe + ".new", exe) or sha256_of(exe) != j.new_sha256:
			Log.line("LAUNCHER the launcher could not be replaced (is it running?): the update waits")
			return _give_back(exe, j, user_args)
		Updater.test_point("helper-replaced")
	elif current != j.new_sha256:
		Log.line("LAUNCHER the launcher at %s is neither the previous nor the new one: the update is abandoned" % exe)
		_end_journal()
		return {"exit": true, "message": ""}
	for d in DOCS:
		# lane ONEZIP-1: a launcher staged from a combined package brings no documents (update/ holds its executable only), and the
		# folder of a combined package keeps the game's own VERSION file (Updater.bundled reads it)
		if FileAccess.file_exists(own.get_base_dir().path_join(d)) and not FileAccess.file_exists(dir.path_join(Updater.GAME_EXE[info.platform()])):
			DirAccess.copy_absolute(own.get_base_dir().path_join(d), dir.path_join(d))
	j.state = "placed"
	_write_journal(j)
	Updater.test_point("helper-placed")
	var pid := _start(exe, ["--after-update=" + j.from], user_args)
	Log.line("LAUNCHER replaced %s by %s; started it (pid %d)" % [j.from, j.tag, pid])
	var swap := {"tag": j.tag, "pid": pid, "start": Time.get_ticks_msec(), "exe": exe, "user_args": user_args}
	if pid <= 0:
		return roll_back(updater, swap, L10n.t("launcher.self_update.cannot_start", {"tag": j.tag}))
	return {"exit": false, "message": "", "swap": swap}


## LAUNCHRESTART-1: nothing was replaced: the previous launcher is started again (only when it is that launcher, byte for byte), and says
## that the update waits. The helper used to end without a word here, and the player had no launcher window until the next try.
## A launcher from before this lane does not know UPDATE_WAITS and would begin the same swap again at once: for it the update is no
## longer staged (it fetches it again later). Where even that cannot be written, MAX_ATTEMPTS ends the repeats.
static func _give_back(exe: String, j: Dictionary, user_args: PackedStringArray) -> Dictionary:
	if sha256_of(exe) == j.old_sha256:
		if not j.get("knows_waits", false) and DirAccess.remove_absolute(OS.get_executable_path().get_base_dir().path_join("VERSION.launcher")) == OK:
			_end_journal()
		var pid := _start(exe, [UPDATE_WAITS + str(j.tag)], user_args)
		Log.line("LAUNCHER started the previous launcher (%s) again (pid %d)" % [j.from, pid])
	return {"exit": true, "message": ""}


## One look at a started new launcher (polled from the helper's main loop). "confirmed", "waiting", or "failed: <why>".
static func poll(swap: Dictionary) -> String:
	var j := _read_journal()
	if j.is_empty() or j.get("state") == "confirmed":
		return "confirmed"
	if not OS.is_process_running(swap.pid):
		return "failed: " + L10n.t("launcher.self_update.ended_unconfirmed", {"tag": swap.tag})
	if Time.get_ticks_msec() - swap.start > START_TIMEOUT_MS:
		return "failed: " + L10n.t("launcher.self_update.start_timeout", {"tag": swap.tag, "seconds": START_TIMEOUT_MS / 1000})
	return "waiting"


## the helper puts the previous launcher back, then starts it. {exit: true}
static func roll_back(updater: RefCounted, swap: Dictionary, problem: String) -> Dictionary:
	var j := _read_journal()
	var exe: String = swap.exe
	if swap.pid > 0 and OS.is_process_running(swap.pid):
		OS.kill(swap.pid)
		OS.delay_msec(500)
	j.state = "rolling-back"
	_write_journal(j)
	if FileAccess.file_exists(exe + ".old") and sha256_of(exe + ".old") == j.old_sha256 \
			and _copy_verified(exe + ".old", exe + ".new", j.old_sha256) and _replace_when_free(exe + ".new", exe):
		j.state = "rolled-back"
		_write_journal(j)
		_reject(updater, swap.tag)
		Log.line("LAUNCHER update to %s rolled back: %s; the previous launcher (%s) is back" % [swap.tag, problem, j.from])
		_start(exe, [], swap.user_args)
	else:
		Log.line("LAUNCHER update to %s failed (%s) and the previous launcher could not be put back: restore %s.old by hand" % [swap.tag, problem, exe.get_file()])
	return {"exit": true, "message": ""}
