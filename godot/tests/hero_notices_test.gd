extends SceneTree
## scripts/hero_notices.gd (S-7773): the local player's hero notices go to the game's notification box, one box per game; a scripted game's box is
## campaign_cine.gd's, so only the notices are handed over. Asset-free; run by tools/test_gdscript.py.

var checks := 0
var failures := 0


class Shell:
	extends Node
	var kinds: Array = []
	var shown: Array = []
	func notification_box(r: Dictionary) -> Dictionary:
		kinds.append(r.kind)
		if r.kind == "show_text":
			shown.append(r.message)
		return {"ok": true, "audio": "Gui_DaveBox" if r.kind == "update" and kinds.count("update") == 1 else ""}


class Hud:
	extends Node
	var waiting: Array = []
	func take_hero_notices() -> Array:
		var out := waiting
		waiting = []
		return out


class Audio:
	extends Node
	var played: Array = []
	func play_sound(name: String) -> int:
		played.append(name)
		return 1


func check(ok: bool, what: String) -> void:
	checks += 1
	if not ok:
		failures += 1
		printerr("FAILED: ", what)


func _initialize() -> void:
	await process_frame # the root is in the tree from the first frame on
	for scripted in [false, true]:
		var shell := Shell.new()
		var hud := Hud.new()
		var audio := Audio.new()
		var node: Node = load("res://scripts/hero_notices.gd").new()
		root.add_child(node)
		node.setup(shell, hud, audio, scripted)
		hud.waiting = [{"kind": "show_text", "type": "HeroDeath", "message": "Gandalf has fallen", "image": "BGandalf", "timeout_ms": 2000}]
		node._process(0.0)
		check(shell.shown == ["Gandalf has fallen"], "the notice goes to the box (scripted %s)" % scripted)
		check(shell.kinds.has("begin") != scripted, "only a game without the scripts' box opens one (scripted %s)" % scripted)
		check(shell.kinds.has("update") != scripted, "and runs it (scripted %s)" % scripted)
		check(audio.played == ([] if scripted else ["Gui_DaveBox"]), "with its opening sound (scripted %s)" % scripted)
		node.set_enabled(false)
		node.close()
		check(shell.kinds.has("enable") != scripted and shell.kinds.has("close") != scripted, "it follows the control bar and the objectives (scripted %s)" % scripted)
		root.remove_child(node)
		check(shell.kinds.has("end") != scripted, "and goes with the game (scripted %s)" % scripted)
		for n in [node, shell, hud, audio]:
			n.free()
	print("hero_notices_test: %d checks, %d failures" % [checks, failures])
	quit(0 if failures == 0 else 1)
