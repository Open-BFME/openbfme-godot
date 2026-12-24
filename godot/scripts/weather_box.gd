## The box that falling snow and rain wrap in (shaders/weather_rain.gdshader), and how far the wind has carried them. NOT RETAIL.
## Two things keep the drops from jumping:
##   drift  the wind is added up frame by frame. Multiplying the current wind by the running time moves every drop by the whole
##          match's worth of wind whenever the wind changes, so the snow raced more the longer the match ran;
##   span   the box size only changes in steps, with the drops faded out. A drop's place depends on the box size, so a size that
##          follows the camera every frame shuffles all of them while the player zooms or pans over hills.
extends RefCounted

const STEP := 1.35      # the next size up or down
const CROWD := 4.6      # drops made per drop wanted, so a box larger than the view wants is as dense. The most is 4.52: zoomed fully in, the snow box
                        # rests one size up (1.35 times too wide both ways) and 2.48 times too high, as the wanted height falls further than the width
const FADE_TIME := 0.18 # seconds out, and the same back in

var span := 0.0         # the box's width
var height := 0.0       # the box's height above the ground
var crowd := 1.0 / CROWD # the share of the drops made that keeps the wanted number of drops in the wanted size
var fade := 1.0
var drift := Vector2.ZERO

var _lo: float
var _hi: float
var _low_edge: float # how far the box reaches under the ground
var _slope: float
var _cap: float


## widths lo .. hi; the box is `slope` times its width high, at most `cap`, and starts `low_edge` under the ground
func _init(lo: float, hi: float, slope: float, cap: float, low_edge: float) -> void:
	_lo = lo
	_hi = hi
	_slope = slope
	_cap = cap
	_low_edge = low_edge


## the smallest size of the ladder that covers `target`
func size_for(target: float) -> float:
	var s := _lo
	while s < target and s < _hi:
		s *= STEP
	return minf(s, _hi)


## one frame: the view wants drops `target` wide and `top` high (the shader draws none above it)
func step(target: float, top: float, wind: Vector2, dt: float) -> void:
	drift += wind * dt
	_fit(target, dt)
	height = minf(span * _slope, _cap)
	var size := span * span * (height + _low_edge)
	crowd = minf(size / (target * target * (top + _low_edge)) / CROWD, 1.0)


func _fit(target: float, dt: float) -> void:
	if span <= 0.0:
		span = size_for(target)
		return
	# a margin on both sides, so a camera resting on a boundary does not switch to and fro
	var fits := target <= span * 1.05 and (span <= _lo or target >= span / STEP * 0.9)
	if fits:
		fade = move_toward(fade, 1.0, dt / FADE_TIME)
		return
	fade = move_toward(fade, 0.0, dt / FADE_TIME)
	if fade <= 0.0:
		span = size_for(target)
