## Presentation mod settings shared with the game's Options screen.
extends RefCounted

const GameOptions := preload("res://scripts/core/game_options.gd")
const AssetPacks := preload("res://scripts/core/asset_packs.gd")
const Mods := preload("res://scripts/presentation_mods.gd")
const Log := preload("res://scripts/core/launcher_log.gd")
const L10n := preload("res://scripts/l10n/l10n.gd")


static func root() -> String:
	return GameOptions.game_user_dir().path_join("openbfme-mods")


static func ensure_root(dir := "") -> String:
	var r := dir if dir != "" else root()
	return r if not Mods.linked(r) and DirAccess.make_dir_recursive_absolute(r) == OK else ""


static func _items(r: String, include_builtins: bool, game: String) -> Dictionary:
	var builtins := []
	if include_builtins:
		# The installed launcher cannot read inside the game's separate PCK.
		var project := ProjectSettings.globalize_path("res://").trim_suffix("/").get_base_dir()
		var folder := project.path_join("godot/openbfme-mods/christmas")
		if OS.has_feature("editor") and DirAccess.dir_exists_absolute(folder):
			builtins.append(Mods.inspect(folder, true, game))
		else:
			var issues := PackedStringArray()
			if game not in ["bfme2", "rotwk"]:
				issues.append(L10n.t("game.mods.edition", {"id": "christmas", "edition": game}))
			builtins.append({"id": "christmas", "folder": "christmas", "builtin": true, "model_pack": true,
				"name": L10n.t("launcher.openbfme_mods.builtin_christmas_name"), "version": "1.0.0", "author": "OpenBFME",
				"scope": "presentation", "description": L10n.t("launcher.openbfme_mods.builtin_christmas_desc"), "problems": issues, "other_game": not issues.is_empty()})
	return Mods.discover(r, builtins, game)


static func list(dir := "", include_builtins := true) -> Array:
	var r := dir if dir != "" else root()
	var game := Mods.edition()
	var requested := Mods.read_ids(r)
	var items := _items(r, include_builtins, game)
	var out := items.values()
	for item in out:
		if item.get("model_pack", false):
			var data_dir := r.get_base_dir()
			var folder := data_dir.path_join("openbfme-mod-packs").path_join(item.id)
			var why := Mods.installed_pack_problem(r, item.id, game)
			if not why.is_empty():
				item.pack_problems = PackedStringArray([why])
				item.models = 0
			else:
				var pack := AssetPacks.inspect_models(folder)
				item.models = pack.models
				item.pack_problems = pack.problems
		item.requested = requested.has(item.id)
		if item.requested and item.problems.is_empty() and not item.builtin and Mods.entry_script(item) == null:
			item.problems.append(L10n.t("game.mods.bad_script", {"id": item.id}))
		item.enabled = item.requested and item.problems.is_empty() and item.get("pack_problems", []).is_empty()
	out.sort_custom(func(a, b):
		if a.builtin != b.builtin:
			return a.builtin
		return a.name.naturalnocasecmp_to(b.name) < 0)
	return out


static func enabled_ids(dir := "") -> Dictionary:
	var result := {}
	for item in list(dir):
		if item.enabled:
			result[item.id] = true
	return result


## Why `id` cannot run with RotWK or the experimental BFME2 edition, its models aside; "" when it can
static func problem(id: String, dir := "", include_builtins := true) -> String:
	return Mods.problem(_items(dir if dir != "" else root(), include_builtins, Mods.edition()), id, true)


static func set_enabled(id: String, on: bool, dir := "", include_builtins := true) -> String:
	var r := dir if dir != "" else root()
	var key := id.strip_edges().to_lower()
	if not Mods.valid_id(key):
		return L10n.t("game.mods.bad_id", {"id": key})
	if on:
		var game := Mods.edition()
		var why := Mods.problem(_items(r, include_builtins, game), key, true)
		if not why.is_empty():
			return why
		why = Mods.installed_pack_problem(r, key, game)
		if not why.is_empty():
			return why
	return Mods.save(r, key, on)


static func active_args(dir := "", include_builtins := true, game := Mods.edition()) -> Dictionary:
	var r := dir if dir != "" else root()
	var args := PackedStringArray()
	var names := PackedStringArray()
	var errors := PackedStringArray()
	var requested := Mods.read_ids(r, errors)
	var items := _items(r, include_builtins, game)
	for id in requested:
		var why := Mods.problem(items, id, true)
		if game == "bfme1" and items.has(id) and items[id].get("other_game", false) and items[id].problems.size() == 1:
			# The Mods screen is about the other two games, so a mod that is on for them must not keep BFME1 from starting.
			Log.line("LAUNCHER OPENBFME MODS left out: " + why)
			continue
		if why.is_empty():
			why = Mods.installed_pack_problem(r, id, game)
		if not why.is_empty():
			errors.append(why)
			break
		args.append("--openbfme-mod=" + id)
		names.append(items[id].name)
	if not errors.is_empty():
		return {"ok": false, "error": errors[0], "args": PackedStringArray(), "names": PackedStringArray()}
	return {"ok": true, "error": "", "args": args, "names": names}
