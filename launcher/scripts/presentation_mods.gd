## Shared by both Godot projects. Copy this file to godot/scripts/ after edits.
## Mod scripts run with the player's permissions. Only load one on explicit opt-in.
extends RefCounted

const L10n := preload("res://scripts/l10n/l10n.gd")
const MANIFEST := "openbfme-mod.json"
const BUILTINS := ["christmas"]
const EDITIONS := ["rotwk", "bfme2", "bfme1"]
const BANNED := ["big", "w3d", "dat", "exe", "dll", "so", "dylib", "zip", "pck", "tar", "gz"]
const MARKER := "openbfme-christmas.txt"


static func edition(args: PackedStringArray = []) -> String:
	if args.has("--game=bfme1"):
		return "bfme1"
	return "bfme2" if OS.get_environment("OPENBFME_EDITION") == "bfme2" else "rotwk"


static func valid_id(id: String) -> bool:
	if id.is_empty() or id.length() > 48:
		return false
	for i in id.length():
		var c := id.unicode_at(i)
		if not (c >= 97 and c <= 122 or c >= 48 and c <= 57 or i > 0 and c in [45, 95]):
			return false
	return true


static func linked(path: String) -> bool:
	var parent := DirAccess.open(path.get_base_dir())
	return parent != null and parent.is_link(path.get_file())


static func read_ids(root: String, problems := PackedStringArray()) -> PackedStringArray:
	var ids := PackedStringArray()
	var path := root.path_join("enabled.txt")
	if linked(root) or linked(path):
		problems.append(L10n.t("game.mods.link", {"path": path}))
		return ids
	if not FileAccess.file_exists(path):
		var legacy := root.get_base_dir().path_join("Options.ini")
		if FileAccess.file_exists(legacy) and not linked(legacy):
			var value := ""
			for line in FileAccess.get_file_as_string(legacy).split("\n"):
				if line.get_slice("=", 0).strip_edges() == "OpenBFMEChristmasMod":
					value = line.get_slice("=", 1).strip_edges()
			if value == "yes":
				ids.append("christmas")
		return ids
	for line in FileAccess.get_file_as_string(path).split("\n"):
		var id := line.strip_edges().to_lower()
		if id.is_empty() or id.begins_with("#"):
			continue
		if not valid_id(id):
			problems.append(L10n.t("game.mods.bad_id", {"id": id}))
		elif not ids.has(id):
			ids.append(id)
	return ids


static func save(root: String, id: String, on: bool) -> String:
	var path := root.path_join("enabled.txt")
	var temp := path + ".%d.tmp" % OS.get_process_id()
	if linked(root) or linked(path) or linked(temp) or DirAccess.make_dir_recursive_absolute(root) != OK:
		return L10n.t("game.mods.unwritable", {"path": path})
	var ids := read_ids(root)
	if on and not ids.has(id):
		ids.append(id)
	elif not on and ids.has(id):
		ids.remove_at(ids.find(id))
	ids.sort()
	var f := FileAccess.open(temp, FileAccess.WRITE)
	if f == null:
		return L10n.t("game.mods.unwritable", {"path": path})
	for key in ids:
		f.store_line(key)
	f.flush()
	var err := f.get_error()
	f.close()
	if err != OK or DirAccess.rename_absolute(temp, path) != OK:
		return L10n.t("game.mods.unwritable", {"path": path})
	return ""


static func _relative(path: Variant) -> bool:
	return path is String and not path.is_empty() and not path.is_absolute_path() and not path.contains(":") \
		and not path.contains("\\") and not path.contains("..") and path.simplify_path() == path


static func _scan(folder: String, item: Dictionary) -> void:
	var d := DirAccess.open(folder)
	if d == null:
		item.problems.append(L10n.t("game.mods.unreadable", {"path": folder}))
		return
	d.include_hidden = true
	for file in d.get_files():
		if d.is_link(file):
			item.problems.append(L10n.t("game.mods.link", {"path": file}))
		elif file.get_extension().to_lower() in BANNED:
			item.problems.append(L10n.t("game.mods.banned_file", {"path": file}))
	for child in d.get_directories():
		if d.is_link(child):
			item.problems.append(L10n.t("game.mods.link", {"path": child}))
		else:
			_scan(folder.path_join(child), item)


static func inspect(folder: String, builtin: bool, game: String) -> Dictionary:
	var path := folder.path_join(MANIFEST)
	var problems := PackedStringArray()
	var item := {"id": folder.get_file().to_lower(), "name": folder.get_file(), "folder": folder.get_file(),
		"manifest_path": path, "base_dir": folder, "builtin": builtin, "enabled": false, "problems": problems}
	if linked(folder):
		problems.append(L10n.t("game.mods.link", {"path": folder}))
		return item
	if not builtin:
		_scan(folder, item)
	if linked(path):
		if builtin:
			problems.append(L10n.t("game.mods.link", {"path": path}))
		return item
	if not FileAccess.file_exists(path):
		problems.append(L10n.t("game.mods.missing_manifest"))
		return item
	var json := JSON.new()
	if json.parse(FileAccess.get_file_as_string(path)) != OK or not json.data is Dictionary:
		problems.append(L10n.t("game.mods.bad_json"))
		return item
	var data: Dictionary = json.data
	if not data.get("format") is String or data.format != "openbfme.mod 1":
		problems.append(L10n.t("game.mods.bad_format"))
	else:
		item.format = data.format
	if not data.get("id") is String or not valid_id(data.id):
		problems.append(L10n.t("game.mods.bad_id", {"id": str(data.get("id"))}))
	else:
		item.id = data.id
		item.name = data.id
	if not data.get("scope") is String or data.scope != "presentation":
		problems.append(L10n.t("game.mods.bad_scope", {"scope": str(data.get("scope"))}))
	else:
		item.scope = data.scope
	for key in ["name", "version", "author", "description"]:
		if data.has(key):
			if data[key] is String:
				item[key] = data[key]
			else:
				problems.append(L10n.t("game.mods.bad_field", {"field": key}))
	if data.get("model_pack", false) is bool:
		item.model_pack = data.get("model_pack", false)
	else:
		problems.append(L10n.t("game.mods.bad_model_pack"))
	if not data.get("editions") is Array or data.editions.is_empty() or data.editions.any(func(e): return not e is String or e not in EDITIONS):
		problems.append(L10n.t("game.mods.bad_field", {"field": "editions"}))
	elif game not in data.editions:
		item.other_game = true
		problems.append(L10n.t("game.mods.edition", {"id": item.id, "edition": game}))
	else:
		item.editions = data.editions
	if not _relative(data.get("entry")) or data.entry.get_extension() != "gd":
		problems.append(L10n.t("game.mods.entry_bad", {"entry": str(data.get("entry"))}))
	else:
		item.entry = data.entry
		item.entry_path = folder.path_join(data.entry)
		if not FileAccess.file_exists(item.entry_path) and not (builtin and ResourceLoader.exists(item.entry_path)):
			problems.append(L10n.t("game.mods.entry_missing", {"entry": data.entry}))
	if data.has("models"):
		if not data.models is Dictionary or data.models.values().any(func(v): return not _relative(v)):
			problems.append(L10n.t("game.mods.bad_field", {"field": "models"}))
		else:
			item.models = data.models
	return item


static func discover(root: String, builtins: Array, game: String) -> Dictionary:
	var items := {}
	for b in builtins:
		items[b.id] = b
	if not DirAccess.dir_exists_absolute(root) or linked(root):
		return items
	for folder in DirAccess.get_directories_at(root):
		var item := inspect(root.path_join(folder), false, game)
		var id: String = item.id
		if id in BUILTINS or items.has(id):
			var conflict: Dictionary = items.get(id, item)
			conflict.problems.append(L10n.t("game.mods.duplicate", {"id": id}))
			items[id] = conflict
		else:
			items[id] = item
	return items


## Check the script type without creating nodes or running mod callbacks.
static func entry_script(item: Dictionary) -> Script:
	var script := ResourceLoader.load(item.entry_path, "Script", ResourceLoader.CACHE_MODE_IGNORE) as Script
	if script == null or not script.can_instantiate() or not ClassDB.is_parent_class(script.get_instance_base_type(), "Node"):
		return null
	for method in script.get_script_method_list():
		if method.name == "_init" and method.args.size() != method.default_args.size():
			return null
	return script


static func problem(items: Dictionary, id: String, check_script := false) -> String:
	if not valid_id(id) or not items.has(id):
		return L10n.t("game.mods.missing", {"id": id})
	var item: Dictionary = items[id]
	if not item.problems.is_empty():
		return L10n.t("game.mods.has_problems", {"id": id, "why": item.problems[0]})
	if check_script and not item.builtin and entry_script(item) == null:
		return L10n.t("game.mods.bad_script", {"id": id})
	return ""


static func legacy_pack(path: String) -> bool:
	var readme := path.path_join("README.txt")
	if linked(path.get_base_dir()) or linked(path) or linked(readme) or not FileAccess.file_exists(readme):
		return false
	var f := FileAccess.open(readme, FileAccess.READ)
	if f == null or f.get_line() != "Middle-earth Christmas W3D Asset Pack (cosmetic only)":
		return false
	for label in ["Patched W3D models: ", "Custom textures: "]:
		var line := f.get_line()
		if not line.begins_with(label) or not line.trim_prefix(label).is_valid_int():
			return false
	return true


## Compare names and sizes without reading the W3D or texture contents.
static func pack_problem(path: String, game: String) -> String:
	var incomplete := L10n.t("game.mods.incomplete")
	var marker := path.path_join(MARKER)
	if linked(path.get_base_dir()) or linked(path) or linked(marker) or not FileAccess.file_exists(marker):
		return incomplete
	var json := JSON.new()
	if json.parse(FileAccess.get_file_as_string(marker)) != OK or not json.data is Dictionary:
		return incomplete
	var info: Dictionary = json.data
	if not info.get("format") is String or info.format != "openbfme.christmas-pack 1" \
			or not info.get("complete") is bool or not info.complete or not info.get("files") is Dictionary:
		return incomplete
	if not info.get("edition") is String or info.edition != game:
		return L10n.t("game.mods.wrong_pack", {"edition": game})
	var root := DirAccess.open(path)
	if root == null:
		return incomplete
	root.include_hidden = true  # the game refuses hidden files too
	if root.get_directories() != PackedStringArray(["models", "textures"]):
		return incomplete
	for file in root.get_files():
		if file not in [MARKER, "README.txt"] or root.is_link(file):
			return incomplete
	var count := 0
	for sub in ["models", "textures"]:
		if root.is_link(sub):
			return incomplete
		var folder := path.path_join(sub)
		var d := DirAccess.open(folder)
		if d == null:
			return incomplete
		d.include_hidden = true
		var files := d.get_files()
		if files.is_empty() or not d.get_directories().is_empty():
			return incomplete
		for file in files:
			if file.get_extension() != ("w3d" if sub == "models" else "png"):
				return incomplete
			var expected = info.files.get(sub.path_join(file))
			if not expected is float or expected <= 0 or d.is_link(file) or FileAccess.get_size(folder.path_join(file)) != expected:
				return incomplete
		count += files.size()
	return "" if count == info.files.size() else incomplete


static func installed_pack_problem(root: String, id: String, game: String) -> String:
	if id != "christmas":
		return ""
	var dir := root.get_base_dir().path_join("openbfme-mod-packs/christmas")
	if linked(dir.get_base_dir()) or linked(dir) or FileAccess.file_exists(dir) or DirAccess.dir_exists_absolute(dir):
		return pack_problem(dir, game)
	var legacy := root.get_base_dir().path_join("asset-packs/MiddleEarthChristmas")
	return pack_problem(legacy, game) if legacy_pack(legacy) else ""
