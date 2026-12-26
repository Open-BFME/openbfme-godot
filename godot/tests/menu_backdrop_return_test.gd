# OpenBFME. GPL-3.0. Run with RotWK and BFME2 data. Check the live View3D
# across both the between-ticks gap and Background.apt's replacement clip.
extends SceneTree

var failures := 0

func _initialize() -> void:
	call_deferred("_run")

func _check(ok: bool, message: String) -> void:
	if not ok:
		failures += 1
		printerr("FAIL ", message)

func _pose(shell: Node) -> float:
	var state: Dictionary = shell.get_backdrop_state()
	for path in state.model_animation_frames:
		if str(path).ends_with("|SFE_MenuBkgrnd"):
			return state.model_animation_frames[path]
	return -1.0

func _run() -> void:
	if OS.get_environment("ROTWK_INSTALL").is_empty() or OS.get_environment("BFME2_INSTALL").is_empty():
		print("SKIP requires retail RotWK and BFME2")
		quit(77)
		return
	var fs = ClassDB.instantiate("RetailFileSystem")
	var world = ClassDB.instantiate("GameWorld")
	root.add_child(world)
	if not fs.mount_retail().ok or not world.setup(fs).ok:
		quit(1)
		return
	for edition in ["RotWK", "BFME2"]:
		await _exercise(fs, world, edition)
	world.free()
	print("MENU RETURN failures ", failures)
	quit(0 if failures == 0 else 1)

func _exercise(fs: RefCounted, world: Node, edition: String) -> void:
	print("MENU RETURN ", edition)
	var shell = ClassDB.instantiate("AptMenuPlayer")
	root.add_child(shell)
	var options := {"skirmish_ini":"user://menu-return-" + edition + ".ini"}
	if edition == "BFME2":
		options.presentation_fs = fs.create_bfme2_shell()
	if not shell.boot_shell(fs, world, options).ok:
		_check(false, edition + " boot shell")
		shell.free()
		return
	_check(shell.shell_push("MainMenu.apt"), "open the main menu")
	Engine.max_fps = 60
	await create_timer(2.0).timeout
	for screen in ["Skirmish", "Options", "Skirmish"]:
		_check(shell.shell_fscommand("AptMainMenu::" + screen, "false"), screen + " opens")
		await create_timer(2.3).timeout
		shell.auto_process = false
		_check(_pose(shell) == 50.0, screen + " background reached its hold")
		if screen == "Options":
			# Leave several movie steps between the last render and the pop.
			# tolerance: the number of steps depends on the movie clock's remainder.
			_check(shell.tick(0.034) + shell.tick(0.034) + shell.tick(0.034) > 1, "advance multiple APT steps without rendering")
		shell.shell_pop()
		shell.render(true)
		_check(_pose(shell) == 50.0, screen + " keeps the viewer between movie steps, got " + str(_pose(shell)))
		shell.tick(0.034)
		shell.render(true)
		var start := _pose(shell)
		# tolerance: a live clock can advance between setAnimation and sampling the first pose.
		_check(start > 1.0 and start <= 15.0, screen + " starts inside the authored fade, got " + str(start))
		shell.auto_process = true
		await create_timer(0.8).timeout
		_check(_pose(shell) == 1.0, screen + " finishes on the hidden pose, got " + str(_pose(shell)))
	# A long gap after the pop must not hold the last opaque draw forever.
	_check(shell.shell_fscommand("AptMainMenu::Skirmish", "false"), "reopen before skipping the hide")
	await create_timer(2.3).timeout
	shell.auto_process = false
	_check(_pose(shell) == 50.0, "skipped hide starts with the opaque background")
	shell.shell_pop()
	for step in 90:
		shell.tick(0.034)
	shell.render(true)
	shell.auto_process = true
	await create_timer(0.8).timeout
	_check(_pose(shell) in [-1.0, 1.0], "skipping the hide cannot leave the menu covered")
	shell.free()
