# OpenBFME. GPL-3.0. Score-screen graph and authored timeline markers.
extends Control
var shell: Node2D
var graph := {}
var rect := Rect2()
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
		for pass_i in 2:
			var c := Color.hex(((int(l.color) & 0xFFFFFF) << 8) | 0xFF)
			var pts: PackedVector2Array = l.points
			if pts.size() < 2:
				continue
			var out := PackedVector2Array()
			var stride := maxi(1, pts.size() / 600)
			for i in range(0, pts.size(), stride):
				var p: Vector2 = pts[i]
				out.append(rect.position + Vector2(p.x * rect.size.x, (1.0 - clampf(p.y, 0.0, 1.0)) * rect.size.y))
			var last: Vector2 = pts[pts.size() - 1]
			out.append(rect.position + Vector2(last.x * rect.size.x, (1.0 - clampf(last.y, 0.0, 1.0)) * rect.size.y))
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
	if shell == null: return
	if not _images.has(name):
		_images[name] = shell.shell_mapped_image(name)
		if not _images[name].get("ok", false):
			push_error("Timeline icon %s: %s" % [name, _images[name].get("error", "missing image")])
	var image: Dictionary = _images[name]
	if not image.get("ok", false): return
	var size: Vector2 = shell.stage_to_window(image.size) - shell.stage_to_window(Vector2.ZERO)
	var centre := rect.position + Vector2(point.x * rect.size.x, (1.0-clampf(point.y,0.0,1.0))*rect.size.y)
	commands.append({"name":name,"texture":image.texture,"region":image.region,"rect":Rect2(centre-size*0.5,size)})
