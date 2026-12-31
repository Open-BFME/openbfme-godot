extends SceneTree
## The replay page's Delete on the host's side (scripts/game_replay.gd delete_replay, S-1126): the chosen file goes and the page lists again; a file the page
## does not list stays. Asset-free; run by tools/release/test_replay_open.py.

var checks := 0
var failures := 0


class InFolder:
	extends "res://scripts/game_replay.gd"
	var dir := ""
	func replay_dir() -> String:
		return dir


class Locked:
	extends InFolder
	func remove_file(_path: String) -> Error:
		return ERR_FILE_NO_PERMISSION


class World:
	extends Node
	func list_replays(dir: String) -> Array:
		var out: Array = []
		for f in DirAccess.get_files_at(dir):
			if f.ends_with(".replay"):
				out.append({"path": dir.path_join(f), "file": f, "map": "maps/map mp evendim/map mp evendim.map", "modified": 0, "profile_ok": true})
		return out


class Shell:
	extends Node
	var pages: Array = []
	var refusals: Array = []
	func fetch_text(_label: String) -> Dictionary:
		return {"found": true, "text": "Last Replay"}
	func set_save_load(info: Dictionary) -> void:
		pages.append(info)
	func save_load_refused(name: String, reason: String) -> bool:
		refusals.append([name, reason])
		return true


class Game:
	extends Node
	var _world := World.new()
	var _shell := Shell.new()


func check(ok: bool, what: String) -> void:
	checks += 1
	if not ok:
		failures += 1
		printerr("DELETE REPLAY FAIL: ", what)


func _initialize() -> void:
	var replays := InFolder.new()
	replays.dir = OS.get_cmdline_user_args()[0]
	for name in ["duel.replay", "old.replay", "notes.txt"]:
		var f := FileAccess.open(replays.dir.path_join(name), FileAccess.WRITE)
		f.store_string(name)
		f.close()
	var game := Game.new()
	replays.delete_replay(game, replays.dir.path_join("duel.replay"))
	var left := Array(DirAccess.get_files_at(replays.dir))
	left.sort()
	check(left == ["notes.txt", "old.replay"], "only the chosen file goes: " + str(left))
	check(game._shell.refusals.is_empty(), "no refusal")
	check(game._shell.pages.size() == 1 and game._shell.pages[0].replays.map(func(r): return r.name) == ["old"], "the page lists the others again")
	check(game._shell.pages[0].mode == 2 and game._shell.pages[0].flags == 4, "it stays the replay page")
	for path in [replays.dir.path_join("notes.txt"), replays.dir.path_join("duel.replay"), replays.dir.path_join("../outside.replay")]:
		replays.delete_replay(game, path)
	left = Array(DirAccess.get_files_at(replays.dir))
	left.sort()
	check(left == ["notes.txt", "old.replay"], "a file the page does not list stays: " + str(left))
	check(game._shell.refusals.size() == 3 and game._shell.pages.size() == 1, "each is refused, the page is not changed")
	var locked := Locked.new()
	locked.dir = replays.dir
	locked.delete_replay(game, replays.dir.path_join("old.replay"))
	check(game._shell.refusals.size() == 4 and game._shell.refusals[3][0] == "old", "a file that cannot be deleted is refused by name")
	check(game._shell.pages.size() == 1, "the page is not listed again behind that refusal")
	replays.page_mode = 3 # opened by the score screen's Save Replay
	replays.delete_replay(game, replays.dir.path_join("old.replay"))
	check(game._shell.pages.size() == 2 and game._shell.pages[1].mode == 3 and game._shell.pages[1].replays.is_empty(), "the save page stays the save page")
	for n in [game._world, game._shell, game]:
		n.free()
	print("DELETE REPLAY: %d checks, %d failures" % [checks, failures])
	quit(0 if failures == 0 else 1)
