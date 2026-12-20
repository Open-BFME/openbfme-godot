## Lane UI-4: --menu-colours=DIR (extracted from game.gd).
## Walks every front-end screen the main menu's nav entries open and checks every
## drawn text colour and heuristic ink sample for green-dominant text.
extends RefCounted

var game: Node
var _problems: PackedStringArray = []


func _init(g: Node) -> void:
	game = g


## a colour is green-dominant when green is its strongest channel by more than 0.05 (C0EEFF, RotWK's light blue, has blue on top; 8AC14D is green)
func _green_dominant(c: Color) -> bool:
	return c.g > c.r + 0.05 and c.g > c.b + 0.05 and c.g > 0.2


## HEURISTIC: the label's ink inside its window rectangle: the fifth of its pixels farthest from the rectangle's median colour, averaged (glyph edges and
## anything else that differs from the background mix in)
func _ink_colour(image: Image, r: Rect2i) -> Color:
	r = r.intersection(Rect2i(Vector2i.ZERO, image.get_size()))
	if r.size.x < 2 or r.size.y < 2:
		return Color(0, 0, 0, 0)
	var px: Array[Color] = []
	for y in range(r.position.y, r.end.y):
		for x in range(r.position.x, r.end.x):
			px.append(image.get_pixel(x, y))
	var lum: Array = px.map(func(c: Color) -> float: return c.get_luminance())
	var sorted_lum: Array = lum.duplicate()
	sorted_lum.sort()
	var median: float = sorted_lum[sorted_lum.size() / 2]
	var order: Array = range(px.size())
	order.sort_custom(func(a: int, b: int) -> bool: return absf(lum[a] - median) > absf(lum[b] - median))
	var n := maxi(1, px.size() / 5)
	var sum := Color(0, 0, 0, 0)
	for i in n:
		sum += px[order[i]]
	return Color(sum.r / n, sum.g / n, sum.b / n, 1.0)


## the texts of the screen: the canvas's text ops (describe_ops) and the texts the gadgets and render callbacks drew (drawn_texts), each with its colour
## and a HEURISTIC ink sample of its window rectangle in a screenshot (the fifth of the rectangle's pixels farthest from its median: glyph pixels mixed
## with whatever else differs from the background, not isolated glyphs). Problems (no capture, no text matched) go to _problems.
func _screen(name: String) -> int:
	game._shell.drawn_texts(true)
	await game._step(30)
	await RenderingServer.frame_post_draw
	var image: Image = game._capture_image(name)
	if image == null:
		_problems.append("%s: no capture" % name)
	else:
		image.save_png("%s/colours-%s.png" % [game._menu_colours, name])
	var entries: Array = [] # [source, text, colour, window rect]
	var rx := RegEx.create_from_string("^text (\\S+) '(.*)' .* rgba=\\(([0-9.]+) ([0-9.]+) ([0-9.]+) ([0-9.]+)\\).* win=\\((-?[0-9]+) (-?[0-9]+) (-?[0-9]+) (-?[0-9]+)\\)")
	for line in game._shell.describe_ops():
		var m := rx.search(line)
		if m != null:
			entries.append(["apt " + m.get_string(1), m.get_string(2), Color(float(m.get_string(3)), float(m.get_string(4)), float(m.get_string(5)), float(m.get_string(6))),
				Rect2i(int(m.get_string(7)), int(m.get_string(8)), int(m.get_string(9)) - int(m.get_string(7)), int(m.get_string(10)) - int(m.get_string(8)))])
	var others := 0
	for e in game._shell.drawn_texts(true):
		entries.append([String(e.source), String(e.text), e.color, Rect2i(e.window)])
		others += 1
	var green := 0
	var texts := 0
	var seen := {}
	var inks := {}
	for e in entries:
		var c: Color = e[2]
		if String(e[1]).strip_edges().is_empty() or c.a < 0.05:
			continue
		texts += 1
		var ink := _ink_colour(image, e[3]) if image != null else Color(0, 0, 0, 0)
		if _green_dominant(c) or (image != null and _green_dominant(ink)):
			green += 1
			print("UI4 COLOURS GREEN %s: '%s' (%s) drawn %s, heuristic ink %s" % [name, e[1], e[0], c.to_html(false), ink.to_html(false)])
		elif not seen.has(c.to_html(false)):
			seen[c.to_html(false)] = e[1]
		if image != null:
			inks[ink.to_html(false)] = true
	if texts == 0:
		_problems.append("%s: no text matched" % name)
	print("UI4 COLOURS %s: %d texts (%d from gadgets / callbacks), %d green-dominant; drawn colours %s; heuristic ink samples %s" % [name, texts, others, green, seen,
		inks.keys()])
	return green


## presses the hittable button of any level whose path holds `fragment` (any case); a miss is a problem of the walk
func _press(what: String, fragment: String) -> bool:
	for level in 16:
		for b in game._shell.list_buttons(level):
			var path := String(b.path)
			if b.hittable and path.to_lower().contains(fragment.to_lower()):
				print("UI4 COLOURS %s: pressing %s" % [what, path])
				game._mouse_event(Vector2(b.x, b.y), false, false)
				await game._step(2)
				game._mouse_event(Vector2(b.x, b.y), true, true)
				await game._step(2)
				game._mouse_event(Vector2(b.x, b.y), false, true)
				await game._step(150)
				return true
	_problems.append("%s: no button '%s'" % [what, fragment])
	return false


## back to the main menu: a pushed screen popped, a box closed by its own Cancel / Back / OK / Close
func _dismiss(depth: int) -> void:
	if game._shell.shell_stack().size() <= depth:
		# the "not available" box (AptMessageBox, its own level): its Ok, as the menu walk presses it
		var ok: Dictionary = game._walk_find_box_ok()
		if not ok.is_empty():
			print("UI4 COLOURS closing the box with ", ok.path)
			game._mouse_event(Vector2(ok.x, ok.y), false, false)
			await game._step(2)
			game._mouse_event(Vector2(ok.x, ok.y), true, true)
			await game._step(2)
			game._mouse_event(Vector2(ok.x, ok.y), false, true)
			await game._step(120)
		# a box on the top screen's level (the campaign's difficulty): its Cancel / Back / Ok
		var names: Array = []
		for level in 16:
			if ok.is_empty():
				for b in game._shell.list_buttons(level):
					if b.hittable:
						names.append([level, String(b.path)])
		var done := false
		for name in ["cancel", "back", "ok", "close", "exit", "done"]:
			for e in names:
				# Cancel, cancelButton, OK, okButton ...: a path element that starts with the name, any case
				var path: String = e[1]
				if not done and path.to_lower().contains("." + name) and not path.contains("Nav."):
					print("UI4 COLOURS closing the box with ", path)
					await game._click_button(e[0], path.substr(path.find(".") + 1).trim_suffix(".bttn"))
					await game._step(120)
					done = true
	await game._resize_menu_back()


func run() -> void:
	DirAccess.make_dir_recursive_absolute(game._menu_colours)
	await game._step(game.LEVEL_MAIN_MENU_FRAMES + 90)
	await game._wait_main_ready()
	await game._step(120)
	var green := await _screen("main")
	var screens := 1
	for nav in ["SoloPlayNav", "MultiPlayNav", "OptionsNav", "MyHeroes"]:
		if not await game._click_button(game._shell.shell_top_level(), nav):
			_problems.append("cannot press %s" % nav)
			continue
		await game._step(90)
		green += await _screen("main-" + nav)
		screens += 1
		if nav == "MyHeroes":
			# Create-a-Hero opens on its introduction ("NEW FEATURES"); Continue goes on to the builder
			if await _press("Create-a-Hero introduction", "continue"):
				await game._step(240)
				green += await _screen("MyHeroes-builder")
				screens += 1
			await game._resize_menu_back()
			continue
		var subs: Array = []
		for b in game._shell.list_buttons(game._shell.shell_top_level()):
			var p := String(b.path)
			var at := p.find("." + nav + ".")
			if b.hittable and at >= 0:
				var sub := p.substr(at + 1).trim_suffix(".bttn")
				if sub.get_slice_count(".") == 2 and not subs.has(sub):
					subs.append(sub)
		print("UI4 COLOURS %s entries %s" % [nav, subs])
		if subs.is_empty():
			_problems.append("%s: no entries" % nav)
		for sub in subs:
			await game._click_button(game._shell.shell_top_level(), nav)
			await game._step(60)
			var depth: int = game._shell.shell_stack().size()
			if not await game._click_button(game._shell.shell_top_level(), sub):
				_problems.append("cannot press %s" % sub)
				continue
			await game._step(240)
			var stack: PackedStringArray = game._shell.shell_stack()
			print("UI4 COLOURS %s -> %s" % [sub, stack])
			# a pushed screen, or a box over the main menu (the campaign's difficulty, the "not available" notes): both are front-end screens
			green += await _screen(sub.replace(".", "-"))
			screens += 1
			if sub.ends_with("Skirmish"):
				# the first visit asks for a profile name over the lobby (its Cancel leaves Skirmish): a profile is given as --auto gives it
				var applied: Dictionary = {}
				for attempt in 30:
					applied = game._shell.lobby_apply({"profile": "Gimli"})
					if applied.ok:
						break
					await game._step(10)
				await game._step(120)
				if not applied.ok or not game._shell.shell_stack().has("Skirmish.apt"):
					_problems.append("Skirmish: the profile box was not closed into the lobby (%s, %s)" % [applied.get("errors", []), game._shell.shell_stack()])
				else:
					green += await _screen(sub.replace(".", "-") + "-lobby")
					screens += 1
			await _dismiss(depth)
	for p in _problems:
		print("UI4 COLOURS PROBLEM ", p)
	var ok := green == 0 and _problems.is_empty()
	print("UI4 COLOURS %s: %d screens, %d green-dominant texts, %d problems" % ["PASS" if ok else "FAIL", screens, green, _problems.size()])
	game.get_tree().quit(0 if ok else 1)
