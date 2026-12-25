## The launcher's half of the Christmas patch (scripts/core/christmas_patch.gd). tools/release/test_christmas_patch.py makes the inputs.
## Run: godot --headless --path launcher --script res://tests/christmas_patch_test.gd -- <patch> <user folder> <game folder>...
##   [--cancel | --cancel-late | --playing | --no-switch]
extends SceneTree

const ChristmasPatch := preload("res://scripts/core/christmas_patch.gd")


class Http:
	var cancelled := false


class Updater:
	var http := Http.new()
	var flags := []
	var steps := 0
	var last := [0, 0]

	func running() -> Array:
		return ["v0.0.1"] if flags.has("--playing") else []

	func _report(_text: String, done := -1, total := -1) -> void:
		steps += 1
		if total > 0:
			last = [done, total]
			if flags.has("--cancel") or flags.has("--cancel-late") and done == total:
				http.cancelled = true


func _init() -> void:
	var args := Array(OS.get_cmdline_user_args())
	var updater := Updater.new()
	updater.flags = args.filter(func(a): return a.begins_with("--"))
	args = args.filter(func(a): return not a.begins_with("--"))
	var job := ChristmasPatch.new(updater)
	job.user_dir = args[1]
	var switch_on := func() -> String: return "no switch" if updater.flags.has("--no-switch") else ""
	var r := job.build(args[0], args.slice(2), switch_on)
	print("CHRISTMAS PATCH ", JSON.stringify({"ok": r.ok, "kind": r.kind, "error": r.error, "steps": updater.steps, "progress": updater.last}))
	quit(0)
