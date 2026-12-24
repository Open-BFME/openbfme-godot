## OpenBFME. GPL-3.0.
## Synchronous loads swap frames without processing deferred Control redraws.
## Submit only text so the live background remains visible during restart.
extends CanvasLayer

const MenuText := preload("res://scripts/menu_text.gd")
const GOLD := Color(1.0, 0.84, 0.35)
var _item: RID
var _font: Font
var _px: int
var _started_ms := Time.get_ticks_msec()


func setup(shell: Node, errors: Array) -> void:
	layer = 110
	_item = RenderingServer.canvas_item_create()
	RenderingServer.canvas_item_set_parent(_item, get_canvas())
	var style := Label.new()
	MenuText.apply(style, shell, get_viewport().get_visible_rect().size, 17.0, errors, GOLD)
	_font = style.get_theme_font("font")
	_px = style.get_theme_font_size("font_size")
	style.free()


func present(stage: String, restarting: bool) -> void:
	var size := get_viewport().get_visible_rect().size
	RenderingServer.canvas_item_clear(_item)
	var pulse := floori((Time.get_ticks_msec() - _started_ms) / 350.0) % 3
	var text := stage + ".".repeat(1 + pulse)
	var at := Vector2(0, roundf(size.y * (0.88 if restarting else 0.96)))
	_font.draw_string_outline(_item, at, text, HORIZONTAL_ALIGNMENT_CENTER, size.x, _px, 3, Color.BLACK)
	_font.draw_string(_item, at, text, HORIZONTAL_ALIGNMENT_CENTER, size.x, _px, GOLD)


func _exit_tree() -> void:
	if _item.is_valid():
		RenderingServer.free_rid(_item)
		_item = RID()
