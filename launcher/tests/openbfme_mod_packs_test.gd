## Headless Mods card regression. Uses an isolated game user folder.
extends SceneTree

const Mods := preload("res://scripts/core/openbfme_mods.gd")
const Packs := preload("res://scripts/core/asset_packs.gd")
const Screen := preload("res://scripts/ui/mods_screen.gd")
const L10n := preload("res://scripts/l10n/l10n.gd")

var failures := 0


func _initialize() -> void:
	run.call_deferred()


func check(ok: bool, reason: String) -> void:
	if not ok:
		failures += 1
		printerr("MOD CARD TEST FAIL: ", reason)


func write(path: String, content: String) -> void:
	DirAccess.make_dir_recursive_absolute(path.get_base_dir())
	var file := FileAccess.open(path, FileAccess.WRITE)
	check(file != null, "write " + path)
	if file != null:
		file.store_string(content)


func clean(path: String) -> void:
	for name in DirAccess.get_files_at(path):
		DirAccess.remove_absolute(path.path_join(name))
	for name in DirAccess.get_directories_at(path):
		clean(path.path_join(name))
	DirAccess.remove_absolute(path)


func card(mods: String, expected: String, enabled: bool) -> void:
	var screen := Screen.new()
	root.add_child(screen)
	screen.set_openbfme_mods(Mods.list(mods))
	var labels := PackedStringArray()
	for label in screen._openbfme_box.find_children("*", "Label", true, false):
		labels.append(label.text)
	check(labels.has(expected), "%s in %s" % [expected, labels])
	var boxes := screen._openbfme_box.find_children("*", "CheckBox", true, false)
	check(boxes.size() == 1 and boxes[0].button_pressed == enabled and not boxes[0].disabled, "one usable checkbox")
	screen.free()


func run() -> void:
	var data := OS.get_user_data_dir().path_join("pack-test-%d-%d" % [OS.get_process_id(), Time.get_ticks_usec()])
	var mods := data.path_join("openbfme-mods")
	var legacy := data.path_join("asset-packs/MiddleEarthChristmas")
	var pack := data.path_join("openbfme-mod-packs/christmas")
	card(mods, L10n.t("launcher.mods_screen.models_missing"), false)
	write(data.path_join("Options.ini"), "OpenBFMEChristmasMod = yes\n")
	write(legacy.path_join("models/legacy.W3D"), "fixture")
	card(mods, L10n.t("launcher.mods_screen.models_missing"), true)
	check(Packs.list(data.path_join("asset-packs")).is_empty(), "no standalone Christmas card")
	check(Mods.set_enabled("christmas", false, mods) == "", "launcher disable")
	write(pack.path_join("models/tree.w3d"), "fixture")
	write(pack.path_join("models/rider.w3d"), "fixture")
	write(pack.path_join("textures/snow.png"), "fixture")
	check(not Mods.set_enabled("christmas", true, mods).is_empty(), "unmarked pack cannot be enabled")
	write(pack.path_join("openbfme-christmas.txt"), JSON.stringify({"format":"openbfme.christmas-pack 1",
		"edition":"rotwk", "complete":true, "files":{"models/tree.w3d":7, "models/rider.w3d":7, "textures/snow.png":7}}))
	card(mods, L10n.t("launcher.mods_screen.models_built", {"count": 2}), false)
	write(data.path_join("Options.ini"), "OpenBFMEChristmasMod = no\n")
	check(Mods.set_enabled("christmas", true, mods) == "", "launcher enable")
	card(mods, L10n.t("launcher.mods_screen.models_built", {"count": 2}), true)
	var screen := Screen.new()
	root.add_child(screen)
	screen.set_openbfme_mods(Mods.list(mods))
	screen.set_state(true, false, false)
	check(screen._openbfme_box.find_children("*", "CheckBox", true, false)[0].disabled, "no switching during a download")
	screen.set_state(false, false, false)
	check(not screen._openbfme_box.find_children("*", "CheckBox", true, false)[0].disabled, "the switch is back after it")
	var again := L10n.t("launcher.christmas.download_again", {"megabytes": Screen.ChristmasPatch.megabytes()})
	check(screen._openbfme_box.find_children("*", "Button", true, false).any(func(b): return b.text == again), "an installed pack can be repaired")
	screen.free()
	write(pack.path_join("models/.DS_Store"), "x")
	check(not Mods.list(mods)[0].enabled, "a file the game refuses turns the card off")
	check(not Mods.active_args(mods).ok, "the card and Play agree")
	DirAccess.remove_absolute(pack.path_join("models/.DS_Store"))
	clean(data)
	if failures == 0:
		print("OPENBFME MODS TEST OK")
	quit(0 if failures == 0 else 1)
