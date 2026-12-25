## Presentation mod discovery and lifecycle (openbfme.mod 1). GPL-3.0.
## enabled.txt is shared with the launcher and Options. CLI requests last one run.
## The release mount takes this host's resolved manifests before the game boots.
## Mods are trusted scripts running in process. Scope is a contract, not a sandbox.
extends Node3D

const BUILTIN_ROOT := "res://openbfme-mods"
const USER_ROOT := "user://openbfme-mods"
const Mods := preload("res://scripts/presentation_mods.gd")
var _next_boot := PackedStringArray()
var _user_root := USER_ROOT
var _args := PackedStringArray()
var active_mods := {} # mod_id -> Node
var manifests := {}   # mod_id -> Dictionary
var errors := PackedStringArray()

var _in_menu := false
var _menu_ctx := {}
var _in_match := false
var _match_ctx := {}
var _detail := 1.0


static func parse_cli_args(args: PackedStringArray) -> Dictionary:
	var requested := PackedStringArray()
	var disabled := false
	for arg in args:
		if arg == "--no-openbfme-mods":
			disabled = true
		elif arg == "--christmas":
			if not requested.has("christmas"):
				requested.append("christmas")
		elif arg.begins_with("--openbfme-mod=") or arg.begins_with("--godot-mod="):
			var spec := arg.substr(arg.find("=") + 1)
			for part in spec.split(",", false):
				var p := part.strip_edges()
				if not p.is_empty() and not requested.has(p):
					requested.append(p)
	return {"requested": requested, "disabled": disabled}


static func read_enabled_file(user_root: String = USER_ROOT) -> PackedStringArray:
	return Mods.read_ids(user_root)


static func discover_all(user_root: String = USER_ROOT, game := Mods.edition()) -> Dictionary:
	var builtins := []
	for id in Mods.BUILTINS:
		builtins.append(Mods.inspect(BUILTIN_ROOT.path_join(id), true, game))
	return Mods.discover(user_root, builtins, game)


static func enabled_manifests(args: PackedStringArray, user_root: String = USER_ROOT, problems := PackedStringArray()) -> Dictionary:
	var cli := parse_cli_args(args)
	var desired := {}
	if cli.disabled:
		return desired
	var ids := Mods.read_ids(user_root, problems)
	for id in cli.requested:
		if not ids.has(id):
			ids.append(id)
	var game := Mods.edition(args)
	var items := discover_all(user_root, game)
	for id in ids:
		var why := Mods.problem(items, id)
		if why.is_empty():
			why = Mods.installed_pack_problem(user_root, id, game)
		if not why.is_empty():
			problems.append(why)
			continue
		desired[id] = items[id]
	return desired


func _init() -> void:
	name = "OpenBFMEModHost"
	set_process(false)


func init_cli(args: PackedStringArray, user_root: String = USER_ROOT) -> PackedStringArray:
	_args = args.duplicate()
	_user_root = user_root
	errors.clear()
	_sync_active_mods(enabled_manifests(args, user_root, errors))
	_next_boot = active_mod_ids()
	for message in errors:
		printerr("OPENBFME MODS: ", message)
	return active_mod_ids()


func option_locked(id: String) -> String:
	if _args.has("--no-openbfme-mods"):
		return "Presentation mods are disabled by --no-openbfme-mods for this run."
	return Mods.problem(discover_all(_user_root, Mods.edition(_args)), id)


func option_enabled(id: String) -> bool:
	return _next_boot.has(id)


## The filesystem and all presentation nodes belong to this boot. ACCEPT
## edits only the next boot's selection, preserving unrelated launcher edits.
func set_option_mod(id: String, enabled: bool) -> String:
	if _args.has("--no-openbfme-mods") or not Mods.valid_id(id):
		return option_locked(id)
	if enabled:
		var game := Mods.edition(_args)
		var items := discover_all(_user_root, game)
		var why := Mods.problem(items, id)
		if why.is_empty():
			why = Mods.installed_pack_problem(_user_root, id, game)
		if not why.is_empty():
			return why
		if Mods.entry_script(items[id]) == null:
			return Mods.L10n.t("game.mods.bad_script", {"id": id})
	var error := Mods.save(_user_root, id, enabled)
	if error.is_empty():
		if enabled and not _next_boot.has(id):
			_next_boot.append(id)
		elif not enabled and _next_boot.has(id):
			_next_boot.remove_at(_next_boot.find(id))
	return error


func enter_menu(context: Dictionary) -> void:
	_in_menu = true
	_menu_ctx = context
	for id in active_mods:
		var m: Node = active_mods[id]
		if is_instance_valid(m) and m.has_method("on_menu_enter"):
			m.on_menu_enter(context)


func plays_menu_music() -> bool:
	for m in active_mods.values():
		if m.has_method("plays_menu_music") and m.plays_menu_music():
			return true
	return false


func exit_menu() -> void:
	if not _in_menu:
		return
	_in_menu = false
	for id in active_mods:
		var m: Node = active_mods[id]
		if is_instance_valid(m) and m.has_method("on_menu_exit"):
			m.on_menu_exit()
	_menu_ctx = {}


func start_match(context: Dictionary) -> void:
	exit_menu()
	_in_match = true
	_match_ctx = context
	set_process(not active_mods.is_empty())
	if context.has("detail"):
		_detail = float(context.detail)
	for id in active_mods:
		var m: Node = active_mods[id]
		if is_instance_valid(m):
			if "detail" in m:
				m.detail = _detail
			if m.has_method("on_match_start"):
				m.on_match_start(context)


func _process(delta: float) -> void:
	if not _in_match:
		return
	for m in active_mods.values():
		if is_instance_valid(m) and m.has_method("on_match_tick"):
			m.on_match_tick(delta, _match_ctx)


func end_match() -> void:
	if not _in_match:
		return
	_in_match = false
	for id in active_mods:
		var m: Node = active_mods[id]
		if is_instance_valid(m) and m.has_method("on_match_end"):
			m.on_match_end()
	set_process(false)
	_match_ctx = {}


func set_detail(detail: float) -> void:
	_detail = detail
	for id in active_mods:
		var m: Node = active_mods[id]
		if is_instance_valid(m) and "detail" in m:
			m.detail = detail


func active_mod_ids() -> PackedStringArray:
	var out := PackedStringArray()
	for id in active_mods:
		out.append(String(id))
	out.sort()
	return out


func report() -> Dictionary:
	var out := {
		"active": active_mod_ids(),
		"errors": errors.duplicate(),
		"mods": {},
	}
	for id in active_mods:
		var m: Node = active_mods[id]
		if is_instance_valid(m) and m.has_method("report"):
			out.mods[id] = m.report()
	return out


func _sync_active_mods(desired_manifests: Dictionary) -> void:
	# Unmount mods that were turned off.
	var to_remove := PackedStringArray()
	for id in active_mods:
		if not desired_manifests.has(id):
			to_remove.append(String(id))
	for id in to_remove:
		var m: Node = active_mods[id]
		active_mods.erase(id)
		manifests.erase(id)
		if is_instance_valid(m):
			if _in_match and m.has_method("on_match_end"):
				m.on_match_end()
			if _in_menu and m.has_method("on_menu_exit"):
				m.on_menu_exit()
			if m.has_method("on_mod_unloaded"):
				m.on_mod_unloaded()
			if m.get_parent() != null:
				m.get_parent().remove_child(m)
			m.free()

	# Mount newly activated mods.
	for id in desired_manifests:
		if active_mods.has(id):
			continue
		var mf: Dictionary = desired_manifests[id]
		var script_res := Mods.entry_script(mf)
		if script_res == null:
			errors.append(Mods.L10n.t("game.mods.bad_script", {"id": id}))
			continue
		var mod_node = script_res.new()
		if not mod_node is Node:
			errors.append(Mods.L10n.t("game.mods.bad_script", {"id": id}))
			continue
		mod_node.name = "Mod_" + String(id)
		if "detail" in mod_node:
			mod_node.detail = _detail
		add_child(mod_node)
		if mod_node.has_method("on_mod_loaded"):
			mod_node.on_mod_loaded(mf)
		active_mods[id] = mod_node
		manifests[id] = mf
		if _in_menu and mod_node.has_method("on_menu_enter"):
			mod_node.on_menu_enter(_menu_ctx)
		if _in_match and mod_node.has_method("on_match_start"):
			mod_node.on_match_start(_match_ctx)
	set_process(_in_match and not active_mods.is_empty())
