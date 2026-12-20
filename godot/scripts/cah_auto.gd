extends RefCounted
## lanes CAH-1 / CAH-2 / CAHPIC-1: --cah, --cah-builder-only, and --cah-picture scripted Create-a-Hero runners.
## Extracted from game.gd (Phase 2c-3); stateless (takes the game controller node as a parameter, never stored on self).


## lane CAHPIC-1: --cah-picture. Frames, not seconds, between the clicks (the run also works under Movie Maker's fixed frame rate)
func picture_run(game: Node) -> void:
	var why := ""
	if not await game._click_button(game._shell.shell_top_level(), "MyHeroes"):
		why = "no My Heroes button"
	else:
		await game._step(150)
		if not await game._click_button(game._shell.shell_top_level(), "Main.mcNewFeaturesScreen.mcClassButtons.Continue"):
			why = "no Continue button on the promo page"
	if why.is_empty():
		await game._step(150)
		if not game._screens.is_empty():
			game._save_named("cahpic-1-manager")
		if not await game._click_button(game._shell.shell_top_level(), "Main.mcManagerScreen.Screen.TabNav.Appearance.TakePicture"):
			why = "no TAKE PICTURE button"
	if why.is_empty():
		await game._step(12)
		if not game._screens.is_empty():
			game._save_named("cahpic-2-panels-closing")
		var waited := 0
		while waited < 600 and not _picture_box(game):
			await game._step(10)
			waited += 10
		if not _picture_box(game):
			why = "no picture box after %d frames" % waited
		else:
			await game._step(45) # the panels' opening animation under the box
			if not game._screens.is_empty():
				game._save_named("cahpic-3-box")
			print("CAHPIC box: ", game._shell.get_create_a_hero_view().get("last_message", ""))
			await game._step(90)
	print("CAHPIC RESULT %s" % ("ok" if why.is_empty() else "FAIL " + why))
	game.get_tree().quit(0 if why.is_empty() else 1)


## lane CAHPIC-1: the screen showed TAKE PICTURE's box (its last message names the picture texts or the could-not-save box)
func _picture_box(game: Node) -> bool:
	var m := str(game._shell.get_create_a_hero_view().get("last_message", ""))
	return m.begins_with("GUI:OnPictureTakenTitle") or m.contains("could not be saved")


## --cah (lane CAH-1): the builder, then the lobby and the game with the new hero
func _shot(game: Node, name: String) -> void:
	if game._screens.is_empty():
		return
	DirAccess.make_dir_recursive_absolute(game._screens)
	game.get_viewport().get_texture().get_image().save_png(game._screens.path_join("cah1-%s.png" % name))


func _invoke(game: Node, function: String, args: Array = []) -> void:
	var r: Dictionary = game._shell.shell_invoke(game._shell.shell_top_level(), function, PackedStringArray(args))
	if not r.get("ok", false):
		printerr("CAH invoke %s: %s" % [function, r.get("error", "")])


func _command(game: Node, command: String, argument: String = "") -> void:
	if not game._shell.shell_fscommand(command, argument):
		printerr("CAH command not registered: ", command)


func run(game: Node) -> void:
	print("CAH the main menu's Create-a-Hero")
	_command(game, "AptMainMenu::CreateAHero")
	await game._step(150)
	_shot(game, "1-promo")
	# the promo page's Continue (CahNewFeatures: SetExtern SuppressCAHPromo, ShowScreen Manager)
	_invoke(game, "ShowScreen", ["Manager"])
	await game._step(150)
	_shot(game, "2-manager")
	print("CAH view ", JSON.stringify(game._shell.get_create_a_hero_view()))
	# Create new hero: the class page, the Wizard / the Men's class pairs
	_invoke(game, "SetCreateNewHero", ["true"])
	_invoke(game, "ShowScreen", ["Class"])
	await game._step(120)
	for pair in [["1", "0"], ["2", "1"], ["0", "1"]]:
		_invoke(game, "SetClassAndType", pair)
		await game._step(75)
	_shot(game, "3-class")
	_invoke(game, "ShowScreen", ["Appearance"])
	await game._step(120)
	for slot in [0, 1, 2, 3, 4]:
		_command(game, "AptCreateAHero::Appearance::NextAppearance", str(slot))
		await game._step(35)
	_command(game, "AptCreateAHero::Appearance::AutoChangeBttn", "AttribRecommend")
	await game._step(20)
	_command(game, "AptCreateAHero::Appearance::DecreaseAttribute", "4")
	_command(game, "AptCreateAHero::Appearance::IncreaseAttribute", "0")
	await game._step(30)
	if not game._shell.create_a_hero_type_name("Hurin Ironhand"):
		game._fail("the builder's name entry is not up")
		return
	await game._step(30)
	_shot(game, "4-appearance")
	var attributes := "Main.mcAppearanceScreen.Screen.TypeWindow"
	_invoke(game, attributes + ":gotoAndPlay", ["_attributes"])
	await game._step(60)
	_shot(game, "4a-attributes")
	_invoke(game, attributes + ":gotoAndPlay", ["_appearance"])
	await game._step(60)
	# lane CAH-2 r2: a colour picked with the mouse on the shown colour tab's palette (GadgetColorPicker.swf's Click button: the drag writes <tab>Cursor,
	# the ColorPicker component reads the palette texel, SetColor -> Appearance::On<tab>): the hero's record must change
	var before: PackedByteArray = game._shell.get_create_a_hero_view().get("record", PackedByteArray())
	var picked := false
	for b in game._shell.list_buttons(game._shell.shell_top_level()):
		if b.hittable and String(b.path).contains("ColorPicker") and String(b.path).ends_with(".Click"):
			var at := Vector2(b.x + 60.0, b.y + 4.0)
			game._mouse_event(at, false, false)
			await game._step(2)
			game._mouse_event(at, true, true)
			await game._step(6)
			game._mouse_event(at, false, true)
			await game._step(20)
			picked = true
			print("CAH colour picked on ", b.path)
			break
	var after: PackedByteArray = game._shell.get_create_a_hero_view().get("record", PackedByteArray())
	print("CAH colour pick changed the hero: ", str(picked and before != after))
	if not picked or before == after:
		game._fail("the colour picker did not change the hero (picked %s)" % str(picked))
		return
	_shot(game, "4b-colour")
	_command(game, "AptCreateAHero::Appearance::OnComplete")
	_invoke(game, "ShowScreen", ["Powers"])
	await game._step(120)
	for k in 10:
		var v: Dictionary = game._shell.get_create_a_hero_view()
		var cell: String = v.get("available_power", "")
		if cell.is_empty():
			_command(game, "AptCreateAHero::OnNoPowerSelect")
		else:
			_command(game, "AptCreateAHero::OnPowerSelect", cell)
		await game._step(25)
	_shot(game, "5-powers")
	var view: Dictionary = game._shell.get_create_a_hero_view()
	print("CAH powers chosen: ", view.get("powers_chosen", 0))
	_command(game, "AptCreateAHero::OnPowerSelectionComplete")
	_invoke(game, "ShowScreen", ["Manager"])
	await game._step(150)
	_shot(game, "6-saved")
	for h in game._shell.get_create_a_hero_heroes():
		if h.name == "Hurin Ironhand" and not h.system:
			game._cah_hero_id = h.unique_id
	if game._cah_hero_id.is_empty():
		game._fail("the built hero was not saved: " + JSON.stringify(game._shell.get_create_a_hero_view()))
		return
	print("CAH saved hero ", game._cah_hero_id, " in ", game._cah_profile_dir())
	if not _check_saved_file(game):
		return
	if game._cah_builder_only:
		var rep: Dictionary = game._shell.get_shell_report()
		for e in rep.get("errors", []):
			print("CAH shell error: ", e)
		print("CAH shell notes: ", JSON.stringify(rep.get("notes", {})))
		print("CAH OK (builder only)")
		cleanup(game)
		game.get_tree().quit(0)
		return
	# back to the main menu (Class::Exit), then the Skirmish lobby with the hero
	_command(game, "AptCreateAHero::Class::Exit")
	await game._step(120)
	game._menu_revealed = false
	await game._step(game.LEVEL_MAIN_MENU_FRAMES + 70)
	if not await game._auto_lobby_and_start():
		return
	await game._step(60)
	game._save_screenshot("game")
	await _recruit(game)


## lane CAH-2 r2: the --cah run removes what it wrote: the hero file it saved (also in the real profile with --cah-real-profile) and its temporary folder
func cleanup(game: Node) -> void:
	if not game._cah_demo:
		return
	if not game._cah_hero_id.is_empty():
		var path: String = game._cah_profile_dir().path_join("MyHero_%s.cah" % game._cah_hero_id)
		if FileAccess.file_exists(path):
			print("CAH cleanup: removed %s: %s" % [path, error_string(DirAccess.remove_absolute(path))])
		game._cah_hero_id = ""
	if not game._cah_temp_root.is_empty():
		for sub in [game._cah_temp_root.path_join("Save"), game._cah_temp_root]:
			if DirAccess.dir_exists_absolute(sub):
				for f in DirAccess.get_files_at(sub):
					DirAccess.remove_absolute(sub.path_join(f))
				DirAccess.remove_absolute(sub)
		print("CAH cleanup: removed the temporary folder ", game._cah_temp_root, " (exists: %s)" % str(DirAccess.dir_exists_absolute(game._cah_temp_root)))
		game._cah_temp_root = ""


## lane CAH-2: the saved file is MyHero_<id>.cah in the save folder (RW 0x61A3AD) and holds exactly the record the save path writes (CreateAHeroHero::save,
## RW 0x80B4F5); the folder read again from disk (RW 0x61EEB6) lists the hero with the same record
func _check_saved_file(game: Node) -> bool:
	var path: String = game._cah_profile_dir().path_join("MyHero_%s.cah" % game._cah_hero_id)
	var bytes := FileAccess.get_file_as_bytes(path)
	if bytes.is_empty():
		game._fail("the saved hero's file %s cannot be read: %s" % [path, error_string(FileAccess.get_open_error())])
		return false
	var record := PackedByteArray()
	for h in game._shell.get_create_a_hero_heroes():
		if h.unique_id == game._cah_hero_id:
			record = h.record
	var again: Dictionary = game._shell.set_create_a_hero(game._world, game._cah_profile_dir())
	var reloaded := PackedByteArray()
	for h in game._shell.get_create_a_hero_heroes():
		if h.unique_id == game._cah_hero_id and not h.system:
			reloaded = h.record
	print("CAH file %s: %d bytes, the save path's record %d bytes, equal %s; reloaded (%d heroes) equal %s" % [path, bytes.size(), record.size(), str(bytes == record), again.get("heroes", 0), str(reloaded == bytes)])
	if bytes != record or reloaded != bytes:
		game._fail("the saved hero's file differs from the record the save path writes, or from the reloaded hero")
		return false
	return true


func _recruit(game: Node) -> void:
	var local_index := -1
	var fortress := -1
	var players: Array = game._world.get_player_objects(game._local_name)
	for o in players:
		if o.get("commandcenter", false):
			fortress = int(o.id)
	var st: Dictionary = game._world.get_create_a_hero(0)
	for i in 8:
		var c: Dictionary = game._world.get_create_a_hero(i)
		if not c.is_empty():
			local_index = i
			st = c
	print("CAH installed ", JSON.stringify(st))
	if st.is_empty() or st.get("unique_id", "") != game._cah_hero_id or not st.get("can_build", false):
		game._fail("the lobby's hero was not installed by the game start: " + JSON.stringify(st))
		return
	var heroes: Array = game._world.get_heroes(local_index, fortress)
	var index := -1
	for h in heroes:
		if h.template == "CreateAHero":
			index = int(h.index)
	if index < 0 or fortress < 0:
		game._fail("no CreateAHero in the fortress's hero list: " + JSON.stringify(heroes))
		return
	game._world.give_money(local_index, 10000)
	game._world.queue_hero(local_index, fortress, index)
	var fo: Dictionary = game._world.get_object(fortress)
	if game._hud != null:
		game._hud.camera_look_at(Vector2(fo.x, fo.y))
		game._hud.camera_set_height(260.0)
	game._world.set_time_scale(4.0) # the recruitment's build time, fast forward (the video)
	var made := -1
	for i in 120:
		await game._step(30)
		for o in game._world.get_player_objects(game._local_name):
			if o.template == "CreateAHero":
				made = int(o.id)
		if made > 0:
			break
	game._world.set_time_scale(1.0)
	if made < 0:
		game._fail("the Create-a-Hero was not made")
		return
	var ho: Dictionary = game._world.get_object(made)
	print("CAH hero made: ", JSON.stringify(ho))
	for i in 16: # follow it out of the gate
		ho = game._world.get_object(made)
		if game._hud != null:
			game._hud.camera_look_at(Vector2(ho.x, ho.y))
			game._hud.camera_set_height(110.0)
		await game._step(30)
	if game._hud != null:
		# select it with a click: the Palantir shows the Create-a-Hero's portrait and its rank-1 command set
		ho = game._world.get_object(made)
		var px: Vector2 = game._hud.world_to_pixel(Vector2(ho.x, ho.y))
		game._hud.inject_mouse_move(px)
		await game._step(4)
		game._hud.inject_mouse_button(MOUSE_BUTTON_LEFT, true, px)
		await game._step(2)
		game._hud.inject_mouse_button(MOUSE_BUTTON_LEFT, false, px)
		print("CAH selection: ", JSON.stringify(game._hud.get_selection()))
	_shot(game, "7-in-game")
	print("CAH OK")
	cleanup(game)
	game.get_tree().quit(0)
