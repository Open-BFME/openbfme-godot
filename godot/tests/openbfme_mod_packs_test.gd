## File-backed launch and Options tests. All user files live under a fresh test directory.
extends SceneTree

const Host := preload("res://scripts/openbfme_mod_host.gd")
const Options := preload("res://scripts/game_options.gd")


class Game extends Node:
	var _godot_mods: Node


class Shell extends Node:
	var values := {"OpenBFMEChristmasMod": "no"}
	var saved := true

	func get_options() -> Dictionary:
		return values

	func set_option(key: String, value: String) -> bool:
		values[key] = value
		return true

	func save_options() -> Dictionary:
		return {"ok": saved, "error": "simulated save failure" if not saved else ""}


var failures := 0
var checks := 0


func check(ok: bool, reason: String) -> void:
	checks += 1
	if not ok:
		printerr("MOD PACK TEST FAIL: ", reason)
		failures += 1


func write(path: String, content: String) -> void:
	DirAccess.make_dir_recursive_absolute(path.get_base_dir())
	var file := FileAccess.open(path, FileAccess.WRITE)
	check(file != null, "write fixture " + path)
	if file != null:
		file.store_string(content)


func clean(path: String) -> void:
	for name in DirAccess.get_files_at(path):
		DirAccess.remove_absolute(path.path_join(name))
	for name in DirAccess.get_directories_at(path):
		clean(path.path_join(name))
	DirAccess.remove_absolute(path)


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	var boot := load("res://scripts/release/release.gd") as GDScript
	var data := OS.get_user_data_dir().path_join("pack-test-%d-%d" % [OS.get_process_id(), Time.get_ticks_usec()])
	var mods := data.path_join("openbfme-mods")
	var enabled := mods.path_join("enabled.txt")
	var ordinary := data.path_join("asset-packs/A")
	var old := data.path_join("asset-packs/MiddleEarthChristmas")
	var pack := data.path_join("openbfme-mod-packs/christmas")
	var none := PackedStringArray([ordinary])
	var both := PackedStringArray([ordinary, pack])
	write(ordinary.path_join("keep.txt"), "keep")
	write(data.path_join("asset-packs/B/readme.txt"), "disabled")
	write(data.path_join("asset-packs/disabled.txt"), "b\nMiddleEarthChristmas\n")
	write(old.path_join("models/unit.w3d"), "fixture")
	check(boot.asset_pack_folders([], null, data) == none and DirAccess.dir_exists_absolute(old), "unowned namesake left intact")
	write(old.path_join("README.txt"), "Middle-earth Christmas W3D Asset Pack (cosmetic only)\nPatched W3D models: 1\nCustom textures: 1\n")
	write(old.path_join("textures/test.png"), "fake")
	check(boot.asset_pack_folders([], null, data) == none, "old pack never auto-mounts")
	check(not DirAccess.dir_exists_absolute(old) and FileAccess.get_file_as_string(pack.path_join("models/unit.w3d")) == "fixture", "old pack moved intact")
	var marker := pack.path_join("openbfme-christmas.txt")
	var inventory := {"format":"openbfme.christmas-pack 1", "edition":"rotwk", "complete":true,
		"files":{"models/unit.w3d":7, "textures/test.png":4}}
	var issues := PackedStringArray()
	check(boot.asset_pack_folders(["--christmas"], null, data, issues) == none and issues.size() == 1, "legacy pack needs a rebuild")
	inventory.edition = "bfme2"
	write(marker, JSON.stringify(inventory))
	issues.clear()
	check(boot.asset_pack_folders(["--christmas"], null, data, issues) == none and issues.size() == 1 and issues[0].contains("for another game"), "wrong edition refused")
	inventory.edition = "rotwk"
	inventory.complete = false
	write(marker, JSON.stringify(inventory))
	check(boot.asset_pack_folders(["--christmas"], null, data) == none, "partial builds stay unmounted")
	inventory.complete = true
	write(marker, JSON.stringify(inventory))
	write(pack.path_join("textures/test.png"), "cut")
	check(boot.asset_pack_folders(["--christmas"], null, data) == none, "truncated texture refused")
	DirAccess.remove_absolute(pack.path_join("textures/test.png"))
	check(boot.asset_pack_folders(["--christmas"], null, data) == none, "missing texture refused")
	write(pack.path_join("textures/test.png"), "fake")
	write(pack.path_join("models/unexpected.w3d"), "extra")
	check(boot.asset_pack_folders(["--christmas"], null, data) == none, "unlisted model refused")
	DirAccess.remove_absolute(pack.path_join("models/unexpected.w3d"))
	write(old.path_join("models/stale.w3d"), "keep this too")
	for bypass in [pack, pack + "/models", pack + "/textures/../models", pack.get_base_dir(), old + "/models"]:
		check(boot.asset_pack_folders(["--no-openbfme-mods", "--asset-pack=" + bypass], null, data) == none, "no subtree bypass " + bypass)
	check(boot.asset_pack_folders(["--christmas", "--asset-pack=" + old, "--asset-pack=" + pack], null, data) == both, "one mount despite stale and duplicate paths")
	check(FileAccess.file_exists(old.path_join("models/stale.w3d")), "preexisting second folder unaffected")
	check(boot.asset_pack_folders(["--openbfme-mod=christmas"], null, data) == both, "ID CLI")
	check(boot.asset_pack_folders(["--godot-mod=christmas"], null, data) == both, "legacy CLI")
	check(not FileAccess.file_exists(enabled), "CLI does not persist")

	write(data.path_join("Options.ini"), "OpenBFMEChristmasMod = yes\n")
	check(boot.asset_pack_folders([], null, data) == both, "pre-launcher opt-in")
	write(enabled, "# explicit off\n")
	check(boot.asset_pack_folders([], null, data) == none, "launcher off wins over legacy yes")
	write(enabled, "Christmas\nchristmas\n")
	write(data.path_join("Options.ini"), "OpenBFMEChristmasMod = no\n")
	var game := Game.new()
	var host := Host.new()
	game._godot_mods = host
	root.add_child(game)
	game.add_child(host)
	var options := Options.new()
	var shell := Shell.new()
	options.game = game
	options.shell = shell
	game.add_child(shell)
	game.add_child(options)
	check(host.init_cli([], mods) == PackedStringArray(["christmas"]), "launcher on wins over legacy no")
	check(boot.asset_pack_folders([], host.manifests, data) == both, "game passes active manifests to Release")
	check(options.current().OpenBFMEChristmasMod == "yes", "Options reflects actual state")
	check(options.commit({}).ok and options.current().OpenBFMEChristmasMod == "yes", "unrelated ACCEPT preserves state")
	shell.saved = false
	check(not options.commit({"OpenBFMEChristmasMod": "no"}).ok and host.active_mods.has("christmas"), "failed save preserves mod")
	shell.saved = true
	write(enabled, "christmas\nbanners\n")
	check(options.commit({"OpenBFMEChristmasMod": "no"}).ok and host.active_mods.has("christmas"), "disable waits for restart")
	check(options.current().OpenBFMEChristmasMod == "no" and boot.asset_pack_folders([], host.manifests, data) == both, "Options remembers off while models stay mounted")
	check(Host.read_enabled_file(mods) == PackedStringArray(["banners"]), "preserves other launcher choices")
	check(host.init_cli([], mods).is_empty(), "restart applies off")
	check(options.commit({"OpenBFMEChristmasMod": "yes"}).ok and options.current().OpenBFMEChristmasMod == "yes", "save next boot")
	check(host.active_mods.is_empty() and boot.asset_pack_folders([], host.manifests, data) == none, "enable waits for restart")
	check(shell.values.OpenBFMEChristmasMod == "no", "no second setting in Options.ini")
	check(Host.read_enabled_file(mods) == PackedStringArray(["banners", "christmas"]), "launcher reads accepted options")
	check(boot.asset_pack_folders(["--no-openbfme-mods", "--christmas"], null, data) == none, "global suppression")
	var notices := PackedStringArray()
	write(mods.path_join("winter/openbfme-mod.json"), JSON.stringify({"format":"openbfme.mod 1", "id":"banners",
		"entry":"banners.gd", "model_pack":true, "scope":"presentation", "editions":["rotwk"]}))
	write(mods.path_join("winter/banners.gd"), "extends Node\n")
	check(boot.asset_pack_folders([], null, data, notices) == both, "missing pack does not disturb other mods")
	check(notices.size() == 1 and notices[0].contains("banners: no models in "), "missing pack named")
	var banners := data.path_join("openbfme-mod-packs/banners")
	write(banners.path_join("nested/flag.W3D"), "fixture")
	var all_packs := PackedStringArray([ordinary, banners, pack])
	check(boot.asset_pack_folders([], null, data) == all_packs, "arbitrary manifest pack by ID")
	check(host.init_cli([], mods) == PackedStringArray(["banners", "christmas"]), "host instantiates a user mod with a different folder name")
	check(boot.asset_pack_folders([], host.manifests, data).count(banners) == 1, "active user mod gets exactly one pack")
	write(enabled, "christmas\n")
	notices.clear()
	check(boot.asset_pack_folders(["--game=bfme1"], null, data, notices) == none, "unsupported edition leaves out pack")
	check(notices.size() == 1 and notices[0].contains("does not support bfme1"), "unsupported edition named")
	check(host.init_cli(["--no-openbfme-mods"], mods).is_empty(), "suppression turns the host off")
	check(not host.set_option_mod("christmas", false).is_empty(), "suppression locks the option")
	check(Host.read_enabled_file(mods) == PackedStringArray(["christmas"]), "suppression never changes the list")
	host.init_cli([], mods)
	check(not host.set_option_mod("unknown", true).is_empty(), "invalid mod edit refuses to persist")
	check(Host.read_enabled_file(mods) == PackedStringArray(["christmas"]), "failed edit preserves saved choices")
	write(enabled, "")
	check(host.init_cli(["--christmas"], mods) == PackedStringArray(["christmas"]), "one-run opt-in")
	check(host.set_option_mod("christmas", false).is_empty() and host.active_mods.has("christmas") and not host.option_enabled("christmas"), "CLI stays active until restart")
	check(Host.read_enabled_file(mods).is_empty(), "explicit off persists after CLI")
	var entry := mods.path_join("winter/banners.gd")
	var manifest := mods.path_join("winter/openbfme-mod.json")
	var good := FileAccess.get_file_as_string(manifest)
	write(entry, "extends RefCounted\n")
	check(not host.set_option_mod("banners", true).is_empty() and Host.read_enabled_file(mods).is_empty(), "failed activation never saved")
	write(entry, "extends Node\n")
	write(enabled, "banners\n")
	write(mods.path_join("other/openbfme-mod.json"), good)
	write(mods.path_join("other/banners.gd"), "extends Node\n")
	check(host.init_cli([], mods).is_empty() and host.errors.size() == 1 and host.errors[0].contains("duplicate"), "neither duplicate runs")
	clean(mods.path_join("other"))
	for invalid in [{"editions": []}, {"editions": [true]}, {"editions": ["rotwk", "unknown"]}, {"entry": []}, {"models": []}, {"format": {}}]:
		var parsed: Dictionary = JSON.parse_string(good)
		parsed.merge(invalid, true)
		write(manifest, JSON.stringify(parsed))
		check(host.init_cli([], mods).is_empty() and host.errors.size() == 1, "invalid manifest refused " + str(invalid))
	write(manifest, good.replace("banners", "christmas"))
	write(mods.path_join("winter/christmas.gd"), "extends Node\n")
	write(enabled, "christmas\n")
	check(host.init_cli([], mods).is_empty() and host.errors.size() == 1, "reserved ID collision")
	write(manifest, good)
	write(enabled, "../winter\n")
	check(host.init_cli([], mods).is_empty() and host.errors.size() == 1, "enabled file contains IDs only")
	if OS.get_name() == "Linux":
		write(enabled, "banners\n")
		DirAccess.remove_absolute(entry)
		var d := DirAccess.open(mods)
		var alias := data.path_join("asset-packs/alias")
		check(d.create_link(pack.path_join("models"), alias) == OK, "make ordinary pack link")
		check(boot.asset_pack_folders(["--no-openbfme-mods", "--asset-pack=" + alias], null, data) == none, "ordinary alias cannot mount a disabled pack")
		DirAccess.remove_absolute(alias)
		var elsewhere := data.path_join("elsewhere/flags")
		write(elsewhere.path_join("flag.w3d"), "fixture")
		check(d.create_link(elsewhere, alias) == OK, "link an ordinary pack kept elsewhere")
		check(boot.asset_pack_folders([], {}, data).has(alias), "an ordinary linked pack still mounts")
		var explicit: PackedStringArray = boot.asset_pack_folders(["--asset-pack=" + data.path_join("asset-packs/alias")], {}, data)
		check(explicit.count(alias) == 1, "an explicit linked pack still mounts once")
		DirAccess.remove_absolute(alias)
		check(d.create_link(mods.path_join("winter/christmas.gd"), entry) == OK, "make entry link")
		check(host.init_cli([], mods).is_empty() and host.errors.size() == 1, "linked entry blocked")
		DirAccess.remove_absolute(entry)
		write(entry, "extends Node\n")
		var outside := data.path_join("external")
		check(DirAccess.rename_absolute(mods.path_join("winter"), outside) == OK, "move fixture")
		check(d.create_link(outside, mods.path_join("banners")) == OK, "make linked folder")
		check(host.init_cli([], mods).is_empty() and host.errors.size() == 1, "linked mod blocked")
		DirAccess.remove_absolute(mods.path_join("banners"))
	game.free()
	clean(data)
	print("MOD PACK TEST: %d checks, %d failed" % [checks, failures])
	quit(0 if failures == 0 else 1)
