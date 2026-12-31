extends SceneTree
## Save Replay's file copy (scripts/game_replay.gd copy_replay, S-1125): the last replay under a new name, over an older file, onto itself, and the failures,
## which leave the folder as it was. Asset-free; run by tools/release/test_replay_open.py.

const Replay := preload("res://scripts/game_replay.gd")
var checks := 0
var failures := 0
var dir := ""


func check(ok: bool, what: String) -> void:
	checks += 1
	if not ok:
		failures += 1
		printerr("SAVE REPLAY FAIL: ", what)


func put(name: String, text: String) -> void:
	var f := FileAccess.open(dir.path_join(name), FileAccess.WRITE)
	f.store_string(text)
	f.close()


func text_of(name: String) -> String:
	return FileAccess.get_file_as_string(dir.path_join(name))


func files() -> Array:
	return Array(DirAccess.get_files_at(dir))


func _initialize() -> void:
	dir = OS.get_cmdline_user_args()[0]
	var last := dir.path_join("Last Replay.replay")
	check(Replay.copy_replay(last, dir.path_join("a.replay")) == "there is no recording of the last game: Last Replay.replay", "no recording")
	check(files().is_empty(), "nothing is written without a recording")
	put("Last Replay.replay", "game 1")
	check(Replay.copy_replay(last, dir.path_join("good λ game.replay")).is_empty(), "a new name")
	check(text_of("good λ game.replay") == "game 1" and text_of("Last Replay.replay") == "game 1", "the copy, and the last replay stays")
	put("Last Replay.replay", "game 2")
	check(text_of("good λ game.replay") == "game 1", "the next game does not touch it")
	check(Replay.copy_replay(last, dir.path_join("good λ game.replay")).is_empty() and text_of("good λ game.replay") == "game 2", "over an older file")
	check(Replay.copy_replay(last, last).is_empty() and text_of("Last Replay.replay") == "game 2", "onto itself: kept")
	var missing := Replay.copy_replay(last, dir.path_join("no such folder/b.replay"))
	check(missing.begins_with("b.replay could not be written: "), "a failure is named: " + missing)
	var left := files()
	left.sort()
	check(left == ["Last Replay.replay", "good λ game.replay"], "no other file is left: " + str(left))
	print("SAVE REPLAY: %d checks, %d failures" % [checks, failures])
	quit(0 if failures == 0 else 1)
