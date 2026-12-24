## Manual RotWK test. See openbfme-mods/christmas/README.md for the two
## invocations and trace comparison. Runs game.tscn through Release.
extends SceneTree

const FRAMES := 3000
const SQUADS := [
	["GondorArcherHorde", 0, 1200, 1120],
	["RohanRohirrimHorde", 0, 1200, 1250],
	["MordorFighterHorde", 1, 1400, 1250],
	["MordorArcherHorde", 1, 1400, 1120],
]

var game: Node
var units: Array[int] = []
var damaged := {}


# Sample only at a held frame. A crush count alone does not identify cavalry.
func _observe_combat(world: Node, frame: int) -> void:
	for id in world.get_object_ids():
		var obj: Dictionary = world.get_object(id)
		var unit: String = obj.get("template", "")
		if unit not in ["GondorArcher", "GondorCavalry", "ElvenRivendellLancer"] or damaged.has(unit):
			continue
		if obj.get("health", 0.0) < obj.get("max_health", 0.0):
			damaged[unit] = frame
			print("CHRISTMAS LOCKSTEP damaged ", unit, " at ", frame, " health ", obj.health, "/", obj.max_health)


func _initialize() -> void:
	_run.call_deferred()


func _fail(why: String) -> void:
	printerr("CHRISTMAS LOCKSTEP FAIL: ", why)
	quit(1)


func _run() -> void:
	var output := OS.get_environment("OPENBFME_CHRISTMAS_TRACE")
	if output.is_empty():
		_fail("set OPENBFME_CHRISTMAS_TRACE to a distinct file for each process")
		return
	game = load("res://scenes/game.tscn").instantiate()
	root.add_child(game)
	while game._state != game.State.MENU:
		if game._state == game.State.FAILED:
			_fail("boot failed")
			return
		await process_frame
	var net: bool = game._net_host > 0 or not game._net_join.is_empty() or not game._lan_mode.is_empty()
	var world: Node = game._world
	if not net:
		# Solo test actors and orders must land on exact logic frames.
		world.set_logic_thread(false)
		await game._wait_main_ready()
		await game._step(60)
		if not await game._auto_lobby_and_start():
			_fail("skirmish lobby failed")
			return
	while game._state != game.State.PLAYING:
		if game._state == game.State.FAILED:
			_fail("match start failed")
			return
		await process_frame
	world.set_auto_advance(false)
	if not net:
		# The lobby has finished. Only the scheduled orders below should reach
		# either solo run, even if the game window gains focus during capture.
		root.set_disable_input(true)
		world.set_logic_thread(false)
	print("CHRISTMAS LOCKSTEP profile=", world.simulation_profile(), " identity=", world.net_profile_digest(),
		" net=", net, " mods=", game._godot_mods.active_mod_ids(), " packs=", game._fs.get_asset_pack_report())
	# Allow for the CRC messages still in flight at frame 3000. Never
	# create objects or issue local orders in a network session.
	var stop := FRAMES + 10 if net else FRAMES
	var deadline := Time.get_ticks_msec() + 600000
	var reported := false
	var direct: bool = net and game._lan_mode.is_empty()
	var sampled := 0
	while world.get_frame() < stop:
		var frame: int = world.get_frame()
		if game._state != game.State.PLAYING or Time.get_ticks_msec() >= deadline:
			_fail("match ended or stalled at frame %d" % frame)
			return
		if not net and frame == 5 and units.is_empty():
			var players: Array[int] = []
			for player in world.get_economy().players:
				if player.playable:
					players.append(player.index)
			if players.size() != 2:
				_fail("use two players on Evendim")
				return
			for row in SQUADS:
				units.append(world.create_object(row[0], players[row[1]], row[2], row[3], 0.0 if row[1] == 0 else PI))
			print("CHRISTMAS LOCKSTEP spawned ", units)
		if not net and frame == 10:
			for i in units.size():
				if not world.order_attack([units[i]], units[units.size() - 1 - i]).ok:
					_fail("attack order rejected for " + SQUADS[i][0])
					return
		if frame == FRAMES and not reported:
			reported = true
			print("CHRISTMAS LOCKSTEP frame ", frame, " combat=", world.get_combat_report())
		if direct and frame >= sampled + 20 and world.is_logic_held():
			sampled = frame
			_observe_combat(world, frame)
		world.advance(0.2)
		await process_frame
	var hashes: Array = world.get_frame_hashes()
	var combat: Dictionary = world.get_combat_report()
	print("CHRISTMAS LOCKSTEP frame ", world.get_frame(), " combat=", combat)
	if net:
		var status: Dictionary = world.net_status()
		print("CHRISTMAS LOCKSTEP CRC checks=", status.crc_checks_passed, " desyncs=", status.desyncs)
		world.net_finish()
		# tolerance: the count can include checks from the ten drain frames.
		if status.crc_checks_passed < FRAMES or not status.desyncs.is_empty():
			_fail("incomplete or mismatched peer CRCs")
			return
		if direct and (not damaged.has("GondorArcher") or not (damaged.has("GondorCavalry") or damaged.has("ElvenRivendellLancer"))):
			_fail("no damaged archers or cavalry, use the documented Fall Back slots")
			return
	elif units.size() != SQUADS.size():
		_fail("missing test squads")
		return
	if (direct or not net) and (combat.projectiles_launched == 0 or combat.crushes == 0):
		_fail("missing ranged or cavalry combat")
		return
	var enabled := OS.get_cmdline_user_args().has("--christmas")
	var expected := PackedStringArray(["christmas"]) if enabled else PackedStringArray()
	var packs: Array = game._fs.get_asset_pack_report().packs
	var report: Dictionary = game._godot_mods.report()
	if report.active != expected or not report.errors.is_empty() or packs.size() != expected.size():
		_fail("unexpected mods or packs, use separate clean user directories")
		return
	if enabled:
		var mod: Dictionary = report.mods.christmas
		var rendered := DisplayServer.get_name() != "headless"
		print("CHRISTMAS LOCKSTEP mod ticks=", mod.frames, " snow atlas=", mod.weather.snow_atlas)
		if packs[0].name != "christmas" or not packs[0].misfits.is_empty() or not mod.active or not mod.assets_loaded \
				or mod.frames == 0 or not mod.weather.active or (rendered and not mod.weather.snow_atlas):
			_fail("incomplete model pack or inactive Christmas presentation")
			return
	var trace := FileAccess.open(output, FileAccess.WRITE)
	if trace == null:
		_fail("cannot create " + output)
		return
	for index in FRAMES:
		if index >= hashes.size() or hashes[index][0] != index + 1:
			_fail("missing frame %d, run with --pingwheel=hash and without --auto" % (index + 1))
			return
		trace.store_line("%d %08X" % [hashes[index][0], hashes[index][1]])
	trace.flush()
	if trace.get_error() != OK:
		_fail("cannot write " + output)
		return
	trace.close()
	print("CHRISTMAS LOCKSTEP wrote ", FRAMES, " frames")
	quit(0)
