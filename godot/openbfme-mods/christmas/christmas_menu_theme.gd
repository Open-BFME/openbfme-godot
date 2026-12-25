## Seasonal menu overlay. Input goes to the underlying shell. GPL-3.0.
extends CanvasLayer

const FLAKE_COUNT := 130
const LIGHT_COLORS := [
	Color(1.0, 0.87, 0.55), # warm candle gold
	Color(1.0, 0.32, 0.26), # ruby red
	Color(1.0, 0.74, 0.24), # amber gold
	Color(0.45, 0.82, 1.0), # frost blue
]

var snow := true
var _canvas: Control
var _time := 0.0
var _flakes: Array[Dictionary] = []
var _rng := RandomNumberGenerator.new()


func _ready() -> void:
	name = "ChristmasMenuTheme"
	layer = 90
	_rng.seed = 0x20261225
	for _i in FLAKE_COUNT:
		var depth := _rng.randf_range(0.35, 1.0)
		_flakes.append({
			"x": _rng.randf(),
			"y": _rng.randf(),
			"r": lerpf(1.4, 4.2, depth),
			"speed": lerpf(0.032, 0.095, depth),
			"drift": _rng.randf_range(0.008, 0.025),
			"phase": _rng.randf_range(0.0, TAU),
			"alpha": lerpf(0.28, 0.82, depth),
		})
	_canvas = Control.new()
	_canvas.name = "MenuWinterCanvas"
	_canvas.set_anchors_preset(Control.PRESET_FULL_RECT)
	_canvas.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_canvas.draw.connect(_on_draw)
	add_child(_canvas)


func _process(delta: float) -> void:
	var dt := clampf(delta, 0.0, 0.1)
	_time = fmod(_time + dt, 3600.0)
	for f in _flakes:
		if not snow:
			break
		var y: float = float(f.y) + float(f.speed) * dt
		if y > 1.04:
			y = -0.04
			f.x = _rng.randf()
		f.y = y
	if is_instance_valid(_canvas):
		_canvas.queue_redraw()


func _on_draw() -> void:
	var sz := _canvas.size
	if sz.x < 32.0 or sz.y < 32.0:
		return

	# 1. Soft frosty top vignette framing the garlands
	var top_h := clampf(sz.y * 0.12, 48.0, 120.0)
	var bands := 8
	for i in bands:
		var frac := float(i) / float(bands)
		var y0 := frac * top_h
		var h0 := top_h / float(bands) + 1.0
		var a := pow(1.0 - frac, 2.0) * 0.34
		_canvas.draw_rect(Rect2(0.0, y0, sz.x, h0), Color(0.06, 0.11, 0.19, a), true)

	# 2. Falling winter snowflakes (3 depth layers with soft frost halo)
	for f in _flakes:
		if not snow:
			break
		var px := fposmod(float(f.x) + sin(_time * 1.15 + float(f.phase)) * float(f.drift), 1.0) * sz.x
		var py := float(f.y) * sz.y
		var r := float(f.r)
		var a := float(f.alpha)
		_canvas.draw_circle(Vector2(px, py), r * 1.85, Color(0.85, 0.94, 1.0, a * 0.18))
		_canvas.draw_circle(Vector2(px, py), r, Color(0.97, 0.99, 1.0, a))

	# Keep the title art and the build label on the right readable.
	var span := minf(sz.x * 0.54, maxf(sz.x * 0.22, sz.x - 650.0))
	var swags := clampi(roundi(span / 210.0), 1, 8)
	var swag_w := span / float(swags)
	var sag := clampf(sz.y * 0.048, 22.0, 44.0)
	var fir_dark := Color(0.07, 0.24, 0.13, 0.92)
	var fir_mid := Color(0.11, 0.34, 0.18, 0.94)
	var snow_tip := Color(0.92, 0.96, 1.0, 0.65)
	var ribbon_red := Color(0.76, 0.11, 0.14, 0.96)
	var gold_trim := Color(0.94, 0.77, 0.34, 0.95)

	for s in swags:
		var x0 := float(s) * swag_w
		var x1 := x0 + swag_w
		var steps := 14
		var prev := Vector2.ZERO
		for k in range(steps + 1):
			var u := float(k) / float(steps)
			var pt := Vector2(lerpf(x0, x1, u), 4.0 + sin(u * PI) * sag)
			# Pine needle tufts along the garland curve
			var thick := lerpf(13.0, 8.5, absf(u - 0.5) * 2.0)
			_canvas.draw_circle(pt + Vector2(0.0, 2.0), thick, fir_dark)
			_canvas.draw_circle(pt + Vector2(-2.0, -1.0), thick * 0.78, fir_mid)
			if k % 2 == 0:
				_canvas.draw_circle(pt + Vector2(2.0, -thick * 0.42), thick * 0.36, snow_tip)
			if k > 0:
				_canvas.draw_line(prev, pt, gold_trim, 1.5, true)
			prev = pt

		# Twinkling fairy lights draped under each swag
		for b in 5:
			var u := (float(b) + 0.5) / 5.0
			var lpos := Vector2(lerpf(x0, x1, u), 10.0 + sin(u * PI) * (sag + 6.0))
			var col: Color = LIGHT_COLORS[(s * 5 + b) % LIGHT_COLORS.size()]
			var tw := 0.55 + 0.45 * sin(_time * (2.2 + float(b % 3) * 0.45) + float(s) * 1.7 + float(b) * 1.1)
			_canvas.draw_circle(lpos, 11.5 * tw, Color(col.r, col.g, col.b, 0.22 * tw))
			_canvas.draw_circle(lpos, 5.5, Color(col.r, col.g, col.b, 0.65 + 0.35 * tw))
			_canvas.draw_circle(lpos, 2.6, Color(1.0, 0.98, 0.92, 0.95))

		# Crimson velvet bow & holly berries at each swag knot
		if s > 0:
			var knot := Vector2(x0, 9.0)
			_draw_ribbon_bow(knot, ribbon_red, gold_trim)

	# Corner holly clusters
	_draw_ribbon_bow(Vector2(20.0, 14.0), ribbon_red, gold_trim)
	_draw_ribbon_bow(Vector2(span, 9.0), ribbon_red, gold_trim)

	# 4. Seasonal title below the first swag
	var font := ThemeDB.fallback_font
	if font != null:
		var badge_text := "MIDDLE-EARTH CHRISTMAS"
		var fsize := clampi(int(sz.y * 0.017), 12, 16)
		var text_sz := font.get_string_size(badge_text, HORIZONTAL_ALIGNMENT_LEFT, -1, fsize)
		var pad := Vector2(16.0, 7.0)
		var rect_sz := text_sz + pad * 2.0
		var rx := 24.0
		var ry := sag + 34.0
		var box := Rect2(Vector2(rx, ry), rect_sz)
		_canvas.draw_rect(box, Color(0.11, 0.07, 0.06, 0.72), true)
		_canvas.draw_rect(box, Color(0.86, 0.68, 0.28, 0.85), false, 1.5)
		_canvas.draw_string(font, Vector2(rx + pad.x, ry + pad.y + text_sz.y * 0.78), badge_text,
			HORIZONTAL_ALIGNMENT_LEFT, -1, fsize, Color(0.99, 0.91, 0.68, 0.96))


func _draw_ribbon_bow(center: Vector2, red: Color, gold: Color) -> void:
	# Left & right loops
	_canvas.draw_circle(center + Vector2(-9.0, 1.0), 6.2, red)
	_canvas.draw_circle(center + Vector2(9.0, 1.0), 6.2, red)
	# Tails
	_canvas.draw_line(center + Vector2(-3.0, 3.0), center + Vector2(-10.0, 18.0), red, 3.5, true)
	_canvas.draw_line(center + Vector2(3.0, 3.0), center + Vector2(10.0, 18.0), red, 3.5, true)
	# Center knot & holly berries
	_canvas.draw_circle(center, 4.8, gold)
	_canvas.draw_circle(center + Vector2(0.0, 6.0), 2.5, Color(0.92, 0.10, 0.14, 1.0))
	_canvas.draw_circle(center + Vector2(-3.5, 8.0), 2.3, Color(0.92, 0.10, 0.14, 1.0))
	_canvas.draw_circle(center + Vector2(3.5, 8.0), 2.3, Color(0.92, 0.10, 0.14, 1.0))
