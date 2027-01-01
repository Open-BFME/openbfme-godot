## OpenBFME. GPL-3.0. Test the host's local preferences with a fresh panel and a reordered roster.
extends SceneTree

const CheatPanel := preload("res://scripts/cheat_panel.gd")
var failures := 0
var path := "user://test-cheat-panel-%d.cfg" % OS.get_process_id()


class Fixture extends Node:
	var players := [
		{"index": 1, "name": "Host", "side": "A"},
		{"index": 4, "name": "Guest", "side": "B"},
	]
	var reordered := false
	var page := {}
	var commands := []

	func cheat_info() -> Dictionary:
		return {"enabled": true, "local_is_seat": true, "seat_player": 1, "seat_name": "Host"}

	func cheat_players() -> Array:
		return players

	func cheat_units(player: int) -> Array:
		var units := [
			{"template": "Infantry%d" % player, "label": "", "hero": false},
			{"template": "Cavalry%d" % player, "label": "", "hero": false},
		]
		if reordered:
			units.reverse()
		return units

	func cheat_heroes(_player: int) -> Array:
		return [{"template": "Captain", "label": "", "level": 2, "id": 101 if reordered else 32}]

	func cheat_command(command: Dictionary) -> Dictionary:
		commands.append(command)
		return {"ok": true}

	func quit_menu_cheat_page_show(spec: Dictionary) -> Dictionary:
		page = spec
		return {"ok": true}

	func shell_font(_face: String, _size: int) -> Dictionary:
		return {"font": ThemeDB.fallback_font}


func _initialize() -> void:
	_run.call_deferred()


func _open(fixture: Fixture, script := "") -> CheatPanel:
	var panel := CheatPanel.new()
	root.add_child(panel)
	panel._preferences_path = path
	panel.setup(fixture, fixture, null, script)
	panel._open_page()
	return panel


func _check(condition: bool, what: String) -> void:
	if not condition:
		printerr("FAIL ", what)
		failures += 1


func _run() -> void:
	var f := Fixture.new()
	root.add_child(f)
	var panel := _open(f)
	panel._run_step("value:resources:4")
	panel._run_step("tab:1")
	panel._run_step("value:unit:1")
	panel._run_step("value:player:1")
	_check(panel._choice.unit == 0, "another faction starts with its own unit")
	panel._run_step("value:unit:1")
	panel._run_step("value:count:3")
	panel.free()

	panel = _open(f, "1:menu")
	_check(f.page.tab == 0, "automation starts on Resources")
	panel._run_step("tab:4")
	panel.free()

	f.players.reverse()
	f.reordered = true
	panel = _open(f)
	_check(f.page.tab == 1, "remember Units across launches")
	_check(f.commands.is_empty(), "opening or restoring never issues a command")
	panel._run_step("press:spawn")
	_check(f.commands == [{"command": "spawn", "target": 4, "template": "Cavalry4", "value": 5, "x": 0.0, "y": 0.0}], "spawn uses the saved recipient, template and count")
	panel._run_step("tab:0")
	_check(f.page.rows[1].value == 4, "remember the resource amount")
	panel.free()

	f.players[0].name = "Replacement"
	panel = _open(f)
	_check(panel._player() == 1, "a reused player slot falls back to the host")
	panel._run_step("tab:1")
	_check(panel._choice.unit == 0, "the host's cavalry moved to index zero")
	panel.free()
	f.free()
	DirAccess.remove_absolute(ProjectSettings.globalize_path(path))
	print("Cheat panel preference failures: ", failures)
	quit(1 if failures else 0)
