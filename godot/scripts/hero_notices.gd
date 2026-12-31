extends Node
## "<hero> has arrived", "has returned" and "has fallen": the local player's hero notices (GameClient/HeroNotices.h, RW 0x6A03A9) in the game's notification
## box (InGameNotificationBox.apt, AptMenuPlayer.notification_box). A game with the scripts' presentation (campaign_cine.gd: missions, War of the Ring battles)
## has that box already and it shows them; any other game's box is this node's.

var shell: Object = null
var hud: Object = null
var audio: Node = null
var shown := 0 ## notices handed to the box (tests)
var _own := false


func setup(p_shell: Object, p_hud: Object, p_audio: Node, scripted: bool) -> void:
	shell = p_shell
	hud = p_hud
	audio = p_audio
	if scripted:
		return
	var r: Dictionary = shell.notification_box({"kind": "begin"})
	_own = bool(r.get("ok", false))
	if not _own:
		printerr("HERO NOTICES notification box: ", r.get("error", "?"))


func _process(_delta: float) -> void:
	if not is_instance_valid(hud) or not is_instance_valid(shell):
		return
	for r in hud.take_hero_notices():
		var out: Dictionary = shell.notification_box(r)
		if out.get("ok", false):
			shown += 1
		print("HERO NOTICES %s \"%s\": %s" % [r.type, r.message, "queued" if out.get("ok", false) else str(out.get("error", "?"))])
	if not _own:
		return
	var u: Dictionary = shell.notification_box({"kind": "update", "now_ms": Time.get_ticks_msec(), "letterboxed": false})
	var sound := String(u.get("audio", ""))
	if not sound.is_empty() and audio != null:
		audio.play_sound(sound) # RW 0x8EB8CA: the type's OpenAudio (Gui_DaveBox by default)


## HideControlBar RW 0x804576 disables the box, ShowControlBar RW 0x8046A1 enables it (RW 0x8EB2BA)
func set_enabled(on: bool) -> void:
	if _own:
		shell.notification_box({"kind": "enable", "on": on})


## DoClose RW 0x8EB2D8
func close() -> void:
	if _own:
		shell.notification_box({"kind": "close"})


func _exit_tree() -> void:
	if _own and is_instance_valid(shell):
		shell.notification_box({"kind": "end"})
		_own = false
