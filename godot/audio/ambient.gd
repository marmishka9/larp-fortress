extends Node
## godot/audio/ambient.gd — процедурный эмбиент и сигналы событий (M21-AUDIO-01).
## AudioStreamGenerator без внешних ассетов; в headless/disable звук выключен.

const MIX_RATE := 22050.0
const BUFFER_SECONDS := 0.2
const VOLUME_DB := -28.0
const MUTE_DB := -80.0
const MAX_VOICES := 8

class EventVoice:
	var phase: float = 0.0
	var freq: float = 220.0
	var freq_end: float = 220.0
	var duration: float = 0.3
	var t: float = 0.0
	var amp: float = 0.2
	var noise: float = 0.0
	var dead: bool = false

var _player: AudioStreamPlayer = null
var _playback: AudioStreamGeneratorPlayback = null
var _active: bool = false
var _muted: bool = false
## Настроенная громкость (dB). Mute подменяет её на MUTE_DB, не теряя значение.
var _volume_db: float = VOLUME_DB

var _rng := RandomNumberGenerator.new()

var _wind: float = 0.2
var _rain: float = 0.0
var _rumble: float = 0.0
var _bright: float = 0.15
var _t_wind: float = 0.2
var _t_rain: float = 0.0
var _t_rumble: float = 0.0
var _t_bright: float = 0.15

var _wind_lp: float = 0.0
var _wind_lp2: float = 0.0
var _rain_lp: float = 0.0
var _rumble_lp: float = 0.0
var _gust_phase: float = 0.0
var _hum_phase: float = 0.0
var _drop_env: float = 0.0
var _drop_timer: float = 0.0
var _dc_in: float = 0.0
var _dc_out: float = 0.0

var _voices: Array[EventVoice] = []


func _ready() -> void:
	_rng.seed = 0x5EED_A0D1
	_player = AudioStreamPlayer.new()
	_player.name = "AmbientPlayer"
	_player.volume_db = _volume_db
	_player.process_mode = PROCESS_MODE_ALWAYS
	add_child(_player)

	var generator := AudioStreamGenerator.new()
	generator.mix_rate = MIX_RATE
	generator.buffer_length = BUFFER_SECONDS
	_player.stream = generator

	if not _audio_available():
		return

	_player.play()
	_playback = _player.get_stream_playback() as AudioStreamGeneratorPlayback
	_active = _playback != null


func _exit_tree() -> void:
	# ObjectDB leak (M29-AUDIO-02): при выходе сразу после stop() ссылка на
	# AudioStreamGeneratorPlayback остаётся в очереди звукового сервера, и
	# Godot печатает "1 ObjectDB instance leaked". Порядок: stop -> дать
	# аудиопотоку обработать stop (≈ буфер 60 мс) -> stream = null -> free.
	# Иначе говоря, это детерминированная развязка гонки движка, а не утечка
	# нашего узла (сам AudioStreamPlayer — дочерний и освобождается здесь же).
	_active = false
	_playback = null
	_voices.clear()
	if _player != null:
		_player.stop()
		OS.delay_msec(60)
		_player.stream = null
		_player.free()
		_player = null


func _audio_available() -> bool:
	if DisplayServer.get_name() == "headless":
		return false
	if AudioServer.has_method("get_driver_name"):
		if AudioServer.get_driver_name().to_lower() == "dummy":
			return false
	return true


func set_weather(kind: String, precip: float, wind_x: float, wind_y: float) -> void:
	var p := clampf(precip, 0.0, 1.0)
	var wind := clampf(sqrt(wind_x * wind_x + wind_y * wind_y) / 7.0, 0.0, 1.0)
	match kind.to_lower():
		"clear":
			_t_wind = 0.12 + 0.10 * wind
			_t_rain = 0.0
			_t_rumble = 0.0
			_t_bright = 0.12 + 0.10 * wind
		"cloudy":
			_t_wind = 0.22 + 0.18 * wind
			_t_rain = 0.0
			_t_rumble = 0.04
			_t_bright = 0.15 + 0.10 * wind
		"rain":
			_t_wind = 0.30 + 0.30 * wind
			_t_rain = clampf(maxf(p, 0.4), 0.0, 1.0)
			_t_rumble = 0.06
			_t_bright = 0.25 + 0.20 * wind
		"storm":
			_t_wind = 0.55 + 0.40 * wind
			_t_rain = clampf(maxf(p, 0.6), 0.0, 1.0)
			_t_rumble = 0.35 + 0.35 * p
			_t_bright = 0.35 + 0.25 * wind
		"snow":
			_t_wind = 0.18 + 0.15 * wind
			_t_rain = 0.0
			_t_rumble = 0.05
			_t_bright = 0.06
		_:
			_t_wind = 0.2
			_t_rain = 0.0
			_t_rumble = 0.0
			_t_bright = 0.15


func play_event(name: String) -> void:
	var cfg := _event_config(name.to_lower())
	if cfg.is_empty():
		return
	var voice := EventVoice.new()
	voice.freq = float(cfg["freq"])
	voice.freq_end = float(cfg["freq_end"])
	voice.duration = float(cfg["duration"])
	voice.amp = float(cfg["amp"])
	voice.noise = float(cfg["noise"])
	_voices.append(voice)
	while _voices.size() > MAX_VOICES:
		_voices.remove_at(0)


func _event_config(name: String) -> Dictionary:
	match name:
		"raid":
			return {"freq": 130.0, "freq_end": 90.0, "duration": 0.7, "amp": 0.22, "noise": 0.05}
		"death":
			return {"freq": 200.0, "freq_end": 80.0, "duration": 0.9, "amp": 0.20, "noise": 0.03}
		"petition":
			return {"freq": 660.0, "freq_end": 880.0, "duration": 0.35, "amp": 0.16, "noise": 0.0}
		"battle":
			return {"freq": 300.0, "freq_end": 140.0, "duration": 0.5, "amp": 0.22, "noise": 0.30}
	return {}


func toggle_mute() -> void:
	set_muted(not _muted)


func set_muted(muted: bool) -> void:
	_muted = muted
	if _player != null:
		_player.volume_db = MUTE_DB if _muted else _volume_db


func is_muted() -> bool:
	return _muted


## Настроенная (не mute) громкость в dB. Сеттер клампит в [-60, 0]; mute
## продолжает действовать, пока снят, — значение запомнится для возврата.
func volume_db() -> float:
	return _volume_db


func set_volume_db(db: float) -> void:
	_volume_db = clampf(db, -60.0, 0.0)
	if _player != null and not _muted:
		_player.volume_db = _volume_db


func _process(delta: float) -> void:
	if not _active or _playback == null:
		return
	var k := clampf(delta * 2.0, 0.0, 1.0)
	_wind = lerp(_wind, _t_wind, k)
	_rain = lerp(_rain, _t_rain, k)
	_rumble = lerp(_rumble, _t_rumble, k)
	_bright = lerp(_bright, _t_bright, k)
	_fill_buffer()


func _fill_buffer() -> void:
	var frames := _playback.get_frames_available()
	if frames <= 0:
		return
	var dt := 1.0 / MIX_RATE
	var buffer := PackedVector2Array()
	buffer.resize(frames)
	for i in frames:
		var white := _rng.randf_range(-1.0, 1.0)

		var wind_cut := clampf(0.01 + _bright * 0.08 + _wind * 0.03, 0.008, 0.2)
		_wind_lp += (white - _wind_lp) * wind_cut
		_wind_lp2 += (_wind_lp - _wind_lp2) * wind_cut
		_gust_phase = fmod(_gust_phase + TAU * (0.06 + 0.09 * _wind) * dt, TAU)
		var gust := 0.65 + 0.35 * sin(_gust_phase)
		var wind_sample := _wind_lp2 * _wind * gust

		_hum_phase = fmod(_hum_phase + TAU * (48.0 + 18.0 * _wind) * dt, TAU)
		var hum := sin(_hum_phase) * 0.015 * _wind

		_rain_lp += (white - _rain_lp) * 0.30
		var rain_hiss := (white - _rain_lp) * _rain * 0.12
		_drop_timer -= dt
		if _drop_timer <= 0.0:
			if _rain > 0.02:
				_drop_env = 1.0
				_drop_timer = lerp(0.5, 0.05, _rain) * _rng.randf_range(0.6, 1.4)
			else:
				_drop_timer = 0.2
		_drop_env *= 0.996
		var drop := white * _drop_env * _rain * 0.10

		_rumble_lp += (white - _rumble_lp) * 0.0025
		var rumble := _rumble_lp * _rumble * 2.0

		var sample := wind_sample * 0.9 + hum + rain_hiss + drop + rumble

		if not _voices.is_empty():
			for voice in _voices:
				if voice.dead:
					continue
				voice.t += dt
				var u := voice.t / voice.duration
				if u >= 1.0:
					voice.dead = true
					continue
				var freq := lerpf(voice.freq, voice.freq_end, u)
				voice.phase = fmod(voice.phase + TAU * freq * dt, TAU)
				var env := minf(1.0, u * 20.0) * pow(1.0 - u, 1.5)
				var voice_sample := sin(voice.phase) * voice.amp * env
				if voice.noise > 0.0:
					voice_sample += white * voice.noise * voice.amp * env
				sample += voice_sample

		_dc_out = sample - _dc_in + 0.995 * _dc_out
		_dc_in = sample
		var out := clampf(_dc_out, -1.0, 1.0)
		buffer[i] = Vector2(out, out)

	_playback.push_buffer(buffer)
	if not _voices.is_empty():
		var alive: Array[EventVoice] = []
		for voice in _voices:
			if not voice.dead:
				alive.append(voice)
		_voices = alive
