## OpenBFME-native mods launcher unit test (scripts/core/openbfme_mods.gd).
## Run: godot --headless --path launcher --script res://tests/openbfme_mods_test.gd
extends SceneTree

const OpenBFMEMods := preload("res://scripts/core/openbfme_mods.gd")

var _failures := 0


func _check(cond: bool, what: String) -> void:
	if not cond:
		_failures += 1
		printerr("OPENBFME MODS TEST FAIL: ", what)


func _init() -> void:
	_run.call_deferred()


func _write_text(path: String, text: String) -> void:
	DirAccess.make_dir_recursive_absolute(path.get_base_dir())
	var f := FileAccess.open(path, FileAccess.WRITE)
	assert(f != null)
	f.store_string(text)


func _rm_tree(path: String) -> void:
	if not DirAccess.dir_exists_absolute(path):
		return
	var d := DirAccess.open(path)
	if d == null:
		return
	d.include_hidden = true
	for f in d.get_files():
		DirAccess.remove_absolute(path.path_join(f))
	for s in d.get_directories():
		_rm_tree(path.path_join(s))
	DirAccess.remove_absolute(path)


func _run() -> void:
	var tmp := OS.get_user_data_dir().path_join("openbfme_mods_test_%d" % OS.get_process_id())
	_rm_tree(tmp)
	DirAccess.make_dir_recursive_absolute(tmp)

	# 1. Built-in Christmas mod is discovered and defaults to off (zero args).
	var initial := OpenBFMEMods.list(tmp, true)
	var xmas := {}
	for m in initial:
		if m.id == "christmas":
			xmas = m
	_check(not xmas.is_empty(), "built-in christmas mod discovered")
	_check(xmas.get("enabled", true) == false, "christmas defaults to off")
	_check(xmas.get("scope", "") == "presentation", "christmas declares presentation scope")
	var args0 := OpenBFMEMods.active_args(tmp, true)
	_check(args0.ok and args0.args.is_empty(), "no launch args when disabled")

	# 2. Toggling built-in christmas on/off updates enabled.txt and active_args().
	_check(OpenBFMEMods.set_enabled("christmas", true, tmp, true) == "", "enable christmas succeeds")
	var args1 := OpenBFMEMods.active_args(tmp, true)
	_check(args1.ok and args1.args == PackedStringArray(["--openbfme-mod=christmas"]), "launch args include --openbfme-mod=christmas")
	var bfme1 := OpenBFMEMods.active_args(tmp, true, "bfme1")
	_check(bfme1.ok and bfme1.args.is_empty(), "BFME1 starts without it: " + bfme1.error)
	_check(OpenBFMEMods.set_enabled("christmas", false, tmp, true) == "", "disable christmas succeeds")
	var args2 := OpenBFMEMods.active_args(tmp, true)
	_check(args2.ok and args2.args.is_empty(), "launch args empty after disabling")

	# 3. Valid external user mod package is discovered, validated, and activatable.
	var custom_dir := tmp.path_join("winter_banners")
	_write_text(custom_dir.path_join("openbfme-mod.json"), JSON.stringify({
		"format": "openbfme.mod 1",
		"id": "winter_banners",
		"name": "Winter Banners",
		"version": "1.2.0",
		"author": "Community",
		"scope": "presentation",
		"editions": ["rotwk"],
		"description": "Snowy faction banners.",
		"entry": "banners.gd",
	}))
	_write_text(custom_dir.path_join("banners.gd"), "extends Node3D\n")
	var list_ext := OpenBFMEMods.list(tmp, false)
	_check(list_ext.size() == 1 and list_ext[0].id == "winter_banners", "external mod discovered")
	_check(list_ext[0].problems.is_empty(), "valid external mod has 0 problems: " + str(list_ext[0].problems))
	_check(OpenBFMEMods.set_enabled("winter_banners", true, tmp, false) == "", "enable valid external mod succeeds")
	var args_ext := OpenBFMEMods.active_args(tmp, false)
	_check(args_ext.ok and args_ext.args == PackedStringArray(["--openbfme-mod=winter_banners"]), "external mod launch arg matches")

	# 4. Broken mod packages (path traversal, banned retail/binary extension, wrong format) are flagged and refused.
	var bad_dir := tmp.path_join("broken_pack")
	_write_text(bad_dir.path_join("openbfme-mod.json"), JSON.stringify({
		"format": "wrong 99",
		"id": "Bad ID!",
		"scope": "invalid_scope",
		"editions": ["rotwk"],
		"entry": "../escape.gd",
	}))
	_write_text(bad_dir.path_join("retail.big"), "fake")
	var list_bad := OpenBFMEMods.list(tmp, false)
	var bad := {}
	for m in list_bad:
		if m.folder == "broken_pack":
			bad = m
	_check(not bad.is_empty() and bad.problems.size() == 5, "broken pack reports all 5 validation errors, got: " + str(bad.get("problems", [])))
	_check(OpenBFMEMods.set_enabled(bad.id, true, tmp, false) != "", "enabling broken mod is refused")

	var good := FileAccess.get_file_as_string(custom_dir.path_join("openbfme-mod.json"))
	var entry := custom_dir.path_join("banners.gd")
	var duplicate := tmp.path_join("copy")
	_write_text(duplicate.path_join("openbfme-mod.json"), good)
	_write_text(duplicate.path_join("banners.gd"), "extends Node\n")
	var collision := OpenBFMEMods.active_args(tmp)
	_check(not collision.ok and collision.args.is_empty() and collision.error.contains("duplicate"), "no duplicate selected")
	_write_text(duplicate.path_join("openbfme-mod.json"), good.replace("winter_banners", "christmas"))
	_check(not OpenBFMEMods.set_enabled("christmas", true, tmp).is_empty(), "built-in ID reserved")
	_rm_tree(duplicate)
	for invalid in [{"format": {}}, {"entry": []}, {"models": []}, {"editions": null}, {"editions": []}, {"editions": ["bfme2"]}, {"editions": ["rotwk", 1]}]:
		var parsed: Dictionary = JSON.parse_string(good)
		parsed.merge(invalid, true)
		_write_text(custom_dir.path_join("openbfme-mod.json"), JSON.stringify(parsed))
		_check(not OpenBFMEMods.active_args(tmp).ok, "invalid manifest refused " + str(invalid))
	_write_text(custom_dir.path_join("openbfme-mod.json"), good)
	_check(OpenBFMEMods.set_enabled("winter_banners", false, tmp).is_empty(), "disable before broken entry")
	_write_text(entry, "extends RefCounted\n")
	_check(not OpenBFMEMods.set_enabled("winter_banners", true, tmp).is_empty() and FileAccess.get_file_as_string(tmp.path_join("enabled.txt")).strip_edges().is_empty(), "non-Node entry not saved")
	_write_text(tmp.path_join("enabled.txt"), "winter_banners\n")
	_check(OpenBFMEMods.enabled_ids(tmp).is_empty(), "invalid saved entry is not active")
	for item in OpenBFMEMods.list(tmp, false):
		if item.id == "winter_banners":
			_check(not item.enabled and not item.problems.is_empty(), "a broken entry is never shown as active")
	_check(OpenBFMEMods.set_enabled("winter_banners", false, tmp).is_empty(), "can remove a broken selection")
	if OS.get_name() == "Linux":
		DirAccess.remove_absolute(entry)
		_write_text(tmp.path_join("outside.gd"), "extends Node\n")
		_check(DirAccess.open(tmp).create_link(tmp.path_join("outside.gd"), entry) == OK, "make entry link")
		_check(not OpenBFMEMods.set_enabled("winter_banners", true, tmp).is_empty(), "linked entry refused")
		DirAccess.remove_absolute(entry)
	_rm_tree(tmp)
	if _failures == 0:
		print("OPENBFME MODS TEST OK")
		quit(0)
	else:
		quit(1)
