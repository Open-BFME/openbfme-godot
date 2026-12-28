## Falling snow over the menu. Input goes to the underlying shell. GPL-3.0.
extends CanvasLayer

const FLAKE_COUNT := 130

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
	_canvas.visible = snow
	if not snow:
		return
	var dt := clampf(delta, 0.0, 0.1)
	_time = fmod(_time + dt, 3600.0)
	for f in _flakes:
		var y: float = float(f.y) + float(f.speed) * dt
		if y > 1.04:
			y = -0.04
			f.x = _rng.randf()
		f.y = y
	_canvas.queue_redraw()


func _on_draw() -> void:
	var sz := _canvas.size
	if sz.x < 32.0 or sz.y < 32.0:
		return

	for f in _flakes:
		var px := fposmod(float(f.x) + sin(_time * 1.15 + float(f.phase)) * float(f.drift), 1.0) * sz.x
		var py := float(f.y) * sz.y
		var r := float(f.r)
		var a := float(f.alpha)
		_canvas.draw_circle(Vector2(px, py), r * 1.85, Color(0.85, 0.94, 1.0, a * 0.18))
		_canvas.draw_circle(Vector2(px, py), r, Color(0.97, 0.99, 1.0, a))
