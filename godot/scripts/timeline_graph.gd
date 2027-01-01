# OpenBFME. GPL-3.0. Score-screen graph and authored timeline markers.
extends Control
var shell: Node2D
var graph := {}
var rect := Rect2()

const SWEEP_SECONDS := 2.0
var reveal := 1.0
var _auto_playing := false

func update_graph(data: Dictionary, auto_playing: bool, delta: float) -> void:
	# The movie switches modes itself. Skip ends playback and enables manual
	# review. A natural transition to the last graph also hides Skip.
	if data.get("mode") != graph.get("mode"):
		var finale: bool = _auto_playing and reveal >= 1.0 and graph.get("mode") in ["Resources", "Territories"] and data.get("mode") == "FinalScore"
		reveal = 0.0 if auto_playing or finale else 1.0
	elif _auto_playing and not auto_playing:
		reveal = 1.0
	else:
		reveal = minf(1.0, reveal + delta / SWEEP_SECONDS)
	_auto_playing = auto_playing
	graph = data

# Clip by match time, even when one player's samples stop before the others.
# Interpolate the leading segment so sparse samples don't make the tip jump.
func visible_points(points: PackedVector2Array) -> PackedVector2Array:
	var out := PackedVector2Array()
	var stride := maxi(1, points.size() / 600)
	var previous := Vector2.ZERO
	# Always include the final sample, even if it falls between strides.
	for index in range(0, points.size() + stride - 1, stride):
		var point := points[mini(index, points.size() - 1)]
		var past_tip := reveal < 1.0 and point.x > reveal
		if past_tip:
			if out.is_empty() or previous.x >= reveal:
				break
			point = previous.lerp(point, inverse_lerp(previous.x, point.x, reveal))
		out.append(rect.position + Vector2(point.x * rect.size.x, (1.0 - clampf(point.y, 0.0, 1.0)) * rect.size.y))
		if past_tip:
			break
		previous = point
	return out

func _draw() -> void:
	_draw_graph(false)

# Score frames during synchronous world cleanup cannot wait for a deferred
# Control redraw. Submit the same geometry to this control's canvas item.
func present_now() -> void:
	RenderingServer.canvas_item_clear(get_canvas_item())
	if visible:
		_draw_graph(true)

func _draw_graph(immediate: bool) -> void:
	if graph.is_empty() or rect.size.x <= 0.0:
		return
	var lines: Array = graph.get("lines", [])
	for l in lines:
		var out := visible_points(l.points)
		var c := Color.hex(((int(l.color) & 0xFFFFFF) << 8) | 0xFF)
		for pass_i in 2:
			if out.size() < 2:
				break
			# RW 0x924DD1 twice: width 3 with alpha, then width 1 opaque
			var color := Color(c, 0.35) if pass_i == 0 else c
			var width := 3.0 if pass_i == 0 else 1.0
			if immediate:
				RenderingServer.canvas_item_add_polyline(get_canvas_item(), out, PackedColorArray([color]), width, true)
			else:
				draw_polyline(out, color, width, true)
		# RW 0x9257F2: finish this player before drawing the next player.
		for marker in marker_commands([l]):
			if immediate:
				RenderingServer.canvas_item_add_texture_rect_region(get_canvas_item(), marker.rect, marker.texture.get_rid(), marker.region)
			else:
				draw_texture_rect_region(marker.texture, marker.rect, marker.region)

# RotWK RenderGraph RW 0x9257F2: result at the final sample, fortress marks
# at their recorded sample. Results 3/4 have no outcome image.
var _images := {}
func marker_commands(lines: Array = []) -> Array:
	var commands: Array = []
	if lines.is_empty(): lines = graph.get("lines", [])
	for line in lines:
		var points: PackedVector2Array = line.get("points", PackedVector2Array())
		if points.is_empty(): continue
		var result := int(line.get("result", 3))
		var outcomes := ["AptTimelineVictorious", "AptTimelineDefeated", "AptTimelineDisconnected"]
		if result >= 0 and result < outcomes.size():
			_append_marker(commands, outcomes[result], points[-1])
		for point in line.get("marks", PackedVector2Array()):
			_append_marker(commands, "AptTimelineFortress", point)
	return commands

func _append_marker(commands: Array, name: String, point: Vector2) -> void:
	if shell == null or (reveal < 1.0 and point.x > reveal): return
	if not _images.has(name):
		_images[name] = shell.shell_mapped_image(name)
		if not _images[name].get("ok", false):
			push_error("Timeline icon %s: %s" % [name, _images[name].get("error", "missing image")])
	var image: Dictionary = _images[name]
	if not image.get("ok", false): return
	var size: Vector2 = shell.stage_to_window(image.size) - shell.stage_to_window(Vector2.ZERO)
	var centre := rect.position + Vector2(point.x * rect.size.x, (1.0-clampf(point.y,0.0,1.0))*rect.size.y)
	commands.append({"name":name,"texture":image.texture,"region":image.region,"rect":Rect2(centre-size*0.5,size)})
