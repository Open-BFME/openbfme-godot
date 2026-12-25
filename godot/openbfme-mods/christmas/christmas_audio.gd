## OpenBFME Middle-earth Christmas Mod — Procedural Holiday Music & SFX. GPL-3.0.
## Pure client-side audio synthesized in memory (zero committed .wav/.mp3 files in git):
##   * Main menu: medieval harp/lute + celesta + gentle sleigh-bell arrangements
##     of public-domain winter carols (What Child Is This / Greensleeves, Deck the Halls,
##     God Rest Ye Merry Gentlemen) as a looping stream.
##   * In-match welcome chime and sleigh bells.
extends Node

const SAMPLE_RATE := 22050
const BELL_FREQS := [2093.0, 2637.0, 3135.96, 3520.0, 4186.01, 5274.04]

# Public-domain carol note phrases: [midi_note (0 = rest), bass_midi (0 = none), beats]
# 1. What Child Is This (Greensleeves, A minor — quintessential Middle-earth winter mood!)
const CAROL_GREENSLEEVES := [
	[69, 45, 1.0], [72, 48, 2.0], [74, 50, 1.0], [76, 52, 1.5], [77, 0, 0.5], [76, 52, 1.0],
	[74, 43, 2.0], [71, 47, 1.0], [67, 43, 1.5], [69, 0, 0.5], [71, 47, 1.0],
	[72, 45, 2.0], [69, 45, 1.0], [69, 45, 1.5], [68, 0, 0.5], [69, 45, 1.0],
	[71, 52, 2.0], [68, 52, 1.0], [64, 52, 2.0], [69, 45, 1.0],
	[72, 48, 2.0], [74, 50, 1.0], [76, 52, 1.5], [77, 0, 0.5], [76, 52, 1.0],
	[74, 43, 2.0], [71, 47, 1.0], [67, 43, 1.5], [69, 0, 0.5], [71, 47, 1.0],
	[72, 45, 1.5], [71, 0, 0.5], [69, 45, 1.0], [68, 52, 1.5], [66, 0, 0.5], [68, 52, 1.0],
	[69, 45, 3.0], [0, 45, 1.0],
]

# 2. Deck the Halls (F major — bright celebratory medieval tavern lilt)
const CAROL_DECK := [
	[72, 53, 1.5], [70, 0, 0.5], [69, 53, 1.0], [67, 48, 1.0],
	[65, 53, 1.0], [67, 48, 1.0], [69, 53, 1.0], [65, 53, 1.0],
	[67, 48, 0.5], [69, 0, 0.5], [70, 50, 0.5], [67, 0, 0.5], [69, 53, 1.5], [67, 0, 0.5],
	[65, 53, 1.0], [64, 48, 1.0], [65, 53, 2.0],
	[67, 48, 1.5], [69, 0, 0.5], [70, 46, 1.0], [67, 48, 1.0],
	[69, 53, 1.5], [70, 0, 0.5], [72, 48, 1.0], [67, 48, 1.0],
	[69, 53, 0.5], [71, 0, 0.5], [72, 48, 1.0], [74, 50, 0.5], [76, 0, 0.5], [77, 53, 1.0],
	[76, 48, 1.0], [74, 50, 1.0], [72, 48, 2.0],
]

# 3. God Rest Ye Merry Gentlemen (E minor — heroic winter march)
const CAROL_GENTLEMEN := [
	[64, 40, 1.0], [64, 40, 1.0], [71, 47, 1.0], [71, 47, 1.0],
	[69, 45, 1.0], [67, 43, 1.0], [66, 42, 1.0], [64, 40, 1.0],
	[62, 47, 1.0], [64, 40, 1.0], [66, 42, 1.0], [67, 43, 1.0],
	[69, 45, 1.0], [71, 47, 3.0],
	[71, 47, 1.0], [72, 48, 1.0], [69, 45, 1.0], [71, 47, 1.0],
	[72, 48, 1.0], [74, 50, 1.0], [76, 52, 1.0], [71, 47, 1.0],
	[69, 45, 1.0], [67, 43, 1.0], [64, 40, 1.0], [66, 42, 1.0],
	[67, 43, 1.0], [69, 45, 2.0], [67, 43, 1.0], [64, 40, 3.0],
]

var game_audio: Node
var menu_music_playing := false
var _music_player: AudioStreamPlayer
var _sfx_player: AudioStreamPlayer
var _carol_voice := -1
var _chime_stream: AudioStreamWAV
var _flyby_stream: AudioStreamWAV
var _carols: AudioStreamWAV


func _ready() -> void:
	name = "ChristmasAudio"
	# Prepare once on mod load. Neither a new flyby nor a volume change
	# should spend a render frame synthesizing samples.
	_chime_stream = _synth_sleigh_bells(1.45, 5, 0.22)
	_flyby_stream = _synth_sleigh_bells(2.1, 8, 0.20)
	if DisplayServer.get_name() != "headless":
		_carols = _synth_carols()
	_music_player = _player()
	_sfx_player = _player()


func _player() -> AudioStreamPlayer:
	var p := AudioStreamPlayer.new()
	p.stream = AudioStreamPolyphonic.new()
	add_child(p)
	return p


# Voice gain leaves the playing AudioStreamPlayer's bus details alone.
func _gain_db(slider: String) -> float:
	var gain := float(game_audio.get_volume(slider)) if is_instance_valid(game_audio) else 1.0
	return linear_to_db(gain) if gain > 0.0 else -80.0


func _process(_delta: float) -> void:
	if menu_music_playing:
		var playback := _music_player.get_stream_playback() as AudioStreamPlaybackPolyphonic
		playback.set_stream_volume(_carol_voice, -15.0 + _gain_db("music"))


func start_menu_carols() -> void:
	if _carols == null or menu_music_playing:
		return
	if is_instance_valid(game_audio) and game_audio.is_music_playing():
		game_audio.stop_music(false)
	_music_player.play()
	var playback := _music_player.get_stream_playback() as AudioStreamPlaybackPolyphonic
	_carol_voice = playback.play_stream(_carols, 0.0, -15.0 + _gain_db("music"))
	menu_music_playing = _carol_voice != AudioStreamPlaybackPolyphonic.INVALID_ID


func stop_menu_carols() -> void:
	menu_music_playing = false
	_music_player.stop()


func play_welcome_chime() -> void:
	_play_sfx(_chime_stream, -17.0)


func play_sleigh_flyby_bells() -> void:
	_play_sfx(_flyby_stream, -19.0)


func stop_all() -> void:
	stop_menu_carols()
	_sfx_player.stop()


func _play_sfx(stream: AudioStreamWAV, level: float) -> void:
	if not is_instance_valid(game_audio) or DisplayServer.get_name() == "headless":
		return
	if not _sfx_player.playing:
		_sfx_player.play()
	var playback := _sfx_player.get_stream_playback() as AudioStreamPlaybackPolyphonic
	playback.play_stream(stream, 0.0, level + _gain_db("sound"))


static func _midi_to_hz(midi: int) -> float:
	if midi <= 0:
		return 0.0
	return 440.0 * pow(2.0, float(midi - 69) / 12.0)


static func _synth_carols() -> AudioStreamWAV:
	var pcm := PackedByteArray()
	var dt := 1.0 / SAMPLE_RATE
	var mel_phase := 0.0
	var bass_phase := 0.0
	var bell_phase := 0.0
	for song in [[CAROL_GREENSLEEVES, 0.42], [CAROL_DECK, 0.34], [CAROL_GENTLEMEN, 0.36]]:
		var notes: Array = song[0]
		for note_idx in notes.size():
			var n: Array = notes[note_idx]
			var mel_freq := _midi_to_hz(n[0])
			var bass_freq := _midi_to_hz(n[1])
			var frames := roundi(n[2] * song[1] * SAMPLE_RATE)
			var start := pcm.size()
			pcm.resize(start + 2 * frames)
			for i in frames:
				var note_time := i * dt
				var s := 0.0
				# Voice 1: warm crystalline celesta / medieval harp melody
				if mel_freq > 1.0:
					mel_phase = fmod(mel_phase + TAU * mel_freq * dt, TAU)
					var env := (1.0 - exp(-note_time * 95.0)) * exp(-note_time * 3.1)
					var tone := (
						sin(mel_phase) * 0.62
						+ sin(mel_phase * 2.0) * 0.24
						+ sin(mel_phase * 3.0) * 0.10
						+ sin(mel_phase * 4.0) * 0.04
					)
					s += tone * env * 0.28
				# Voice 2: gentle plucked lute/harp bass foundation
				if bass_freq > 1.0:
					bass_phase = fmod(bass_phase + TAU * bass_freq * dt, TAU)
					var b_env := (1.0 - exp(-note_time * 65.0)) * exp(-note_time * 2.2)
					var b_tone := sin(bass_phase) * 0.70 + sin(bass_phase * 2.0) * 0.22 + sin(bass_phase * 3.0) * 0.08
					s += b_tone * b_env * 0.20
				# Subtle sleigh-bell sparkle on strong beats
				if note_idx % 4 == 0 and note_time < 0.22:
					bell_phase = fmod(bell_phase + TAU * 3135.96 * dt, TAU)
					var bell_env := (1.0 - exp(-note_time * 210.0)) * exp(-note_time * 16.0)
					s += (sin(bell_phase) * 0.6 + sin(bell_phase * 2.02) * 0.4) * bell_env * 0.06
				pcm.encode_s16(start + i * 2, roundi(clampf(s, -0.85, 0.85) * 32767.0))
	var wav := _wrap_wav(pcm)
	wav.loop_mode = AudioStreamWAV.LOOP_FORWARD
	wav.loop_end = pcm.size() >> 1
	return wav


static func _synth_sleigh_bells(duration_sec: float, strikes: int, amplitude: float) -> AudioStreamWAV:
	var n := maxi(1, int(duration_sec * SAMPLE_RATE))
	var pcm := PackedByteArray()
	pcm.resize(n * 2)
	var step := duration_sec / float(maxi(strikes, 1))
	for i in n:
		var t := float(i) / float(SAMPLE_RATE)
		var sample := 0.0
		for k in strikes:
			var onset := float(k) * step * 0.68
			if t < onset:
				continue
			var dt := t - onset
			if dt > 0.75:
				continue
			var env := (1.0 - exp(-dt * 180.0)) * exp(-dt * (6.2 + float(k % 3) * 1.1))
			var base_f: float = BELL_FREQS[k % BELL_FREQS.size()]
			var tone := (
				sin(TAU * base_f * dt) * 0.52
				+ sin(TAU * base_f * 2.013 * dt + 0.4) * 0.30
				+ sin(TAU * base_f * 2.987 * dt + 1.1) * 0.18
			)
			sample += tone * env
		pcm.encode_s16(i * 2, int(round(clampf(sample * amplitude, -0.95, 0.95) * 32767.0)))
	return _wrap_wav(pcm)


static func _wrap_wav(pcm: PackedByteArray) -> AudioStreamWAV:
	var wav := AudioStreamWAV.new()
	wav.format = AudioStreamWAV.FORMAT_16_BITS
	wav.mix_rate = SAMPLE_RATE
	wav.stereo = false
	wav.data = pcm
	return wav
