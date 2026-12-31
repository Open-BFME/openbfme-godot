## The live ring is a BFME2/RotWK backdrop. BFME1 must dismiss the loading
## cards without borrowing that texture, even if the shell can supply one.
extends SceneTree

class Mount extends RefCounted:
	var bfme1 := false

	func is_bfme1() -> bool:
		return bfme1

class War extends Node:
	var fighting := false

	func in_battle() -> bool:
		return fighting

class Shell extends Node2D:
	var requests := []
	var commands := []
	var ring := GradientTexture1D.new()

	func match_ring(active: bool) -> Texture2D:
		requests.append(active)
		return ring if active else null

	func shell_fscommand(command: String, value: String) -> void:
		commands.append([command, value])

var failures := 0

func check(ok: bool, message: String) -> void:
	if not ok:
		printerr("HANDOFF FAIL ", message)
		failures += 1

func _initialize() -> void:
	var game = load("res://scripts/game.gd").new()
	var mount := Mount.new()
	var shell := Shell.new()
	game._fs = mount
	game._shell = shell
	var war := War.new()
	game._wotr = war
	game._start_stack = PackedStringArray(["Skirmish.apt"])
	game._game_kind = "skirmish"
	check(not game._can_reuse_match_cards(), "an empty roster cannot be pre-opened")
	game._last_cards = {"map": "previous skirmish"}
	for kind in ["skirmish", "restart"]:
		game._game_kind = kind
		war.fighting = false
		check(game._is_local_skirmish(), kind + " permits the Skirmish opening")
		check(game._can_reuse_match_cards(), kind + " can reuse the resolved roster")
		war.fighting = true
		check(not game._is_local_skirmish(), kind + " excludes War of the Ring battles")
		check(not game._can_reuse_match_cards(), kind + " excludes a strategic battle roster")
	war.fighting = false
	for other in ["campaign Good 1", "tutorial basic", "save", "lan", "network", "replay"]:
		game._game_kind = other
		check(not game._can_reuse_match_cards(), other + " ignores stale Skirmish cards")
	game._wotr = null
	war.free()
	mount.bfme1 = true
	var cover: CanvasLayer = game._dismiss_match_cards()
	check(cover == null, "BFME1 has no ring cover")
	game._release_match_ring(cover)
	check(shell.requests == [], "BFME1 never borrows or releases the ring")
	check(shell.commands == [["SetBackground", "off"]], "BFME1 dismisses the backdrop")

	mount.bfme1 = false
	cover = game._dismiss_match_cards()
	check(cover != null and cover.get_child(0).texture == shell.ring, "BFME2/RotWK uses the live texture")
	game._release_match_ring(cover)
	check(shell.requests == [true, false], "the live ring is borrowed and released once")
	check(shell.commands == [["SetBackground", "off"], ["SetBackground", "off"]], "both paths dismiss the backdrop")
	shell.free()
	game.free()
	print("HANDOFF PASS" if failures == 0 else "HANDOFF FAIL")
	quit(0 if failures == 0 else 1)
