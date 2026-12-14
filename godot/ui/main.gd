extends Node
## Связка C++-симуляции (NeonDepths) и ASCII-вида (AsciiView), M8-UI-01.
##
## Зона: godot/** (integrator). Симуляция идёт по реальному времени: база —
## Clock 20 Гц (docs/ARCHITECTURE.md §12), множитель скорости задаётся клавишами
## +/-. GDScript не хранит игровое состояние: только накопленное время, паузу и
## скорость, то есть ровно UI-кэш.

const TICK_HZ := 20.0
const SEED := 20261213
const SAVE_PATH := "user://neon_depths_demo.ndw"
const LOG_EVERY_TICKS := 20
const SPEED_STEPS := [0.25, 0.5, 1.0, 2.0, 4.0, 8.0, 16.0]
## Процедурный эмбиент (M21-AUDIO-01) живёт отдельным узлом в godot/audio/**.
const AMBIENT_SCRIPT_PATH := "res://audio/ambient.gd"

@onready var sim: NeonDepths = $NeonDepths
@onready var view: Control = $AsciiView

var speed: float = 1.0
var paused: bool = false

var _accumulator: float = 0.0
var _last_tick: int = -1
var _last_log_tick: int = 0
var _frame_requested: bool = true

## Узел эмбиента (godot/audio/ambient.gd) и кэш прошлого статуса для событий.
var ambient: Node = null
var _audio_initialized: bool = false
var _last_audio_deaths: int = 0
var _last_audio_pending: bool = false
var _last_audio_raid: bool = false


func _ready() -> void:
	# Витрина должна быть видна сразу: окно часто открывается позади браузера.
	var window := get_window()
	window.title = "Глубина"
	if DisplayServer.get_name() != "headless":
		window.size = Vector2i(1440, 900)
	DisplayServer.window_move_to_foreground()
	window.grab_focus()
	_setup_loading()
	# 256^3 генерируется ~2 c: даём кадру показать заставку, иначе окно
	# выглядит зависшим.
	await get_tree().process_frame
	await get_tree().process_frame
	_setup_audio()
	sim.start_demo(SEED)
	_hide_loading()
	view.setup(sim, self)
	var status: Dictionary = sim.get_status()
	view.slice_z = int(status["surface_z"])
	print("[demo] world %dx%dx%d seed %d surface z=%d" % [
		int(status["world_x"]), int(status["world_y"]), int(status["world_z"]),
		int(status["seed"]), int(status["surface_z"]),
	])
	print("[demo] controls: LMB/D dig · arrows pan · Space pause · +/- speed · S/L save/load · [ ] z-slice · U/K/E/V/C/F/G/Y/M/N/? panels")
	_refresh(true)


func _process(delta: float) -> void:
	if not paused and sim != null:
		_accumulator += delta * TICK_HZ * speed
		var ticks: int = int(_accumulator)
		if ticks > 0:
			_accumulator -= float(ticks)
			sim.tick(ticks)
	_refresh(false)


## F10 — включить/выключить звук. Остальные клавиши уходят в AsciiView как
## раньше; событие помечаем обработанным только для F10.
func _input(event: InputEvent) -> void:
	if not (event is InputEventKey):
		return
	var key := event as InputEventKey
	if key == null or not key.pressed or key.echo:
		return
	if key.keycode == KEY_F10:
		if ambient != null and ambient.has_method("toggle_mute"):
			ambient.call("toggle_mute")
			_frame_requested = true
		get_viewport().set_input_as_handled()


## Перерисовывает кадр при смене тика или по запросу ввода, статус — каждый
## кадр (в нём FPS).
func _refresh(force: bool) -> void:
	if sim == null or view == null:
		return
	var status: Dictionary = sim.get_status()
	var tick: int = int(status["tick"])
	view.slice_z = clampi(view.slice_z, 0, max(0, int(status["world_z"]) - 1))
	if force or _frame_requested or tick != _last_tick:
		_last_tick = tick
		_frame_requested = false
		view.draw_frame(sim.get_frame_bbcode(view.columns, view.rows, view.slice_z))
	view.set_status(_status_text(status))
	view.set_date(_date_text(status))
	view.set_report(_report_count(status))
	view.set_panels_status(status)
	_update_audio(status)
	if tick - _last_log_tick >= LOG_EVERY_TICKS:
		_last_log_tick = tick
		print("[demo] tick=%d z=%d fps=%d" % [tick, view.slice_z, Engine.get_frames_per_second()])


func _status_text(status: Dictionary) -> String:
	var speed_text := "paused" if paused else ("x%s" % str(speed))
	var world_z: int = maxi(1, _safe_int(status, "world_z", 1))
	var parts := PackedStringArray()
	parts.append("tick %d" % _safe_int(status, "tick"))
	parts.append(speed_text)
	parts.append("z=%d/%d" % [view.slice_z, world_z])
	parts.append("FPS %d" % Engine.get_frames_per_second())
	parts.append("seed %d" % _safe_int(status, "seed"))
	parts.append(view.designation_label())
	parts.append("назначений %d" % _safe_int(status, "sc_designations"))
	var sound := _audio_status_text()
	if sound != "":
		parts.append(sound)
	var cursor := _cursor_text(status)
	if cursor != "":
		parts.append(cursor)
	return " · ".join(parts)


## Дата для верхней строки: "Год N / Месяц N / День N".
func _date_text(status: Dictionary) -> String:
	return "Год %d / Месяц %d / День %d" % [
		_safe_int(status, "year"), _safe_int(status, "month"), _safe_int(status, "day"),
	]


## Report: N. M12-MAIN-01 отдаёт report_count; до него — число событий истории.
func _report_count(status: Dictionary) -> int:
	return _safe_int(status, "report_count", _safe_int(status, "history_events"))


## Курсор из статуса: координаты и tile_desc, если integrator уже их отдал.
func _cursor_text(status: Dictionary) -> String:
	var sx: int = _safe_int(status, "selected_x", -1)
	var sy: int = _safe_int(status, "selected_y", -1)
	var sz: int = _safe_int(status, "selected_z", -1)
	if sx < 0 or sy < 0:
		return ""
	var text := "x=%d y=%d z=%d" % [sx, sy, sz]
	if status.has("tile_desc") and status["tile_desc"] != null:
		var desc := str(status["tile_desc"])
		if desc != "":
			text += " " + desc
	return text


## Читает целое из словаря статуса, не падая на отсутствующем/чужом ключе.
func _safe_int(source: Dictionary, key: String, fallback: int = 0) -> int:
	if not source.has(key):
		return fallback
	var value: Variant = source[key]
	if value == null:
		return fallback
	var value_type := typeof(value)
	if value_type == TYPE_INT or value_type == TYPE_FLOAT or value_type == TYPE_BOOL:
		return int(value)
	if value_type == TYPE_STRING or value_type == TYPE_STRING_NAME:
		var text := String(value)
		if text.is_valid_int():
			return int(text)
	return fallback


## Читает float из статуса (погода/осадки), не падая на чужом типе.
func _safe_float(source: Dictionary, key: String, fallback: float = 0.0) -> float:
	if not source.has(key):
		return fallback
	var value: Variant = source[key]
	if value == null:
		return fallback
	var value_type := typeof(value)
	if value_type == TYPE_FLOAT:
		return float(value)
	if value_type == TYPE_INT or value_type == TYPE_BOOL:
		return float(value)
	if value_type == TYPE_STRING or value_type == TYPE_STRING_NAME:
		var text := String(value)
		if text.is_valid_float():
			return float(text)
	return fallback


## Флаг из статуса: bool/int/float/строка ("1", "true", "pending", ...).
func _status_flag(source: Dictionary, key: String) -> bool:
	if not source.has(key):
		return false
	var value: Variant = source[key]
	if value == null:
		return false
	var value_type := typeof(value)
	if value_type == TYPE_BOOL:
		return bool(value)
	if value_type == TYPE_INT or value_type == TYPE_FLOAT:
		return int(value) != 0
	if value_type == TYPE_STRING or value_type == TYPE_STRING_NAME:
		var text := String(value).to_lower()
		return text == "1" or text == "true" or text == "yes" or text == "pending"
	return false


## --- звук (M21-AUDIO-01) ---------------------------------------------------

## Эмбиент — отдельный узел godot/audio/ambient.gd. Если скрипта ещё нет
## (зона audio не собрана/недоступна), игра идёт молча, без ошибок.
## --- заставка генерации -----------------------------------------------------

var _loading: Control = null


func _setup_loading() -> void:
	var root := Control.new()
	root.name = "Loading"
	root.set_anchors_preset(Control.PRESET_FULL_RECT)
	root.mouse_filter = Control.MOUSE_FILTER_IGNORE
	add_child(root)
	var bg := ColorRect.new()
	bg.color = Color(0, 0, 0, 1)
	bg.set_anchors_preset(Control.PRESET_FULL_RECT)
	root.add_child(bg)
	var label := Label.new()
	label.text = "ГЛУБИНА\n\nГЕНЕРАЦИЯ МИРА 256×256×192…"
	label.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	label.vertical_alignment = VERTICAL_ALIGNMENT_CENTER
	label.set_anchors_preset(Control.PRESET_FULL_RECT)
	var font := SystemFont.new()
	font.font_names = PackedStringArray(["Menlo", "DejaVu Sans Mono", "monospace"])
	label.add_theme_font_override("font", font)
	label.add_theme_font_size_override("font_size", 22)
	label.add_theme_color_override("font_color", Color(0.65, 0.95, 0.85))
	root.add_child(label)
	_loading = root


func _hide_loading() -> void:
	if _loading != null:
		_loading.queue_free()
		_loading = null


func _setup_audio() -> void:
	if not ResourceLoader.exists(AMBIENT_SCRIPT_PATH):
		return
	var script: Variant = load(AMBIENT_SCRIPT_PATH)
	if script == null:
		return
	var instance: Variant = script.new()
	if not (instance is Node):
		return
	ambient = instance
	ambient.name = "Ambient"
	add_child(ambient)


## Передаёт погоду каждый _refresh и превращает изменения статуса в сигналы:
## рост sc_deaths → death, появление петиции → petition, старт рейда → raid.
func _update_audio(status: Dictionary) -> void:
	if ambient == null:
		return
	if ambient.has_method("set_weather"):
		ambient.call(
			"set_weather",
			str(status.get("weather", "clear")),
			_safe_float(status, "weather_precip", 0.0),
			_safe_float(status, "weather_wind_x", 0.0),
			_safe_float(status, "weather_wind_y", 0.0)
		)
	var deaths := _safe_int(status, "sc_deaths", 0)
	var pending := _status_flag(status, "event_pending")
	var raid := _status_flag(status, "sc_raid")
	if _audio_initialized and ambient.has_method("play_event"):
		if deaths > _last_audio_deaths:
			ambient.call("play_event", "death")
		if pending and not _last_audio_pending:
			ambient.call("play_event", "petition")
		if raid and not _last_audio_raid:
			ambient.call("play_event", "raid")
	_last_audio_deaths = deaths
	_last_audio_pending = pending
	_last_audio_raid = raid
	_audio_initialized = true


## Строка статуса звука; пустая, пока нет узла эмбиента. M29-AUDIO-02:
## показываем настроенную громкость (dB), при mute — явный маркер.
func _audio_status_text() -> String:
	if ambient == null or not ambient.has_method("is_muted"):
		return ""
	if bool(ambient.call("is_muted")):
		return "звук выкл"
	var db := -28.0
	if ambient.has_method("volume_db"):
		db = float(ambient.call("volume_db"))
	return "звук вкл (%d dB)" % int(round(db))


## --- команды для AsciiView (ввод) -----------------------------------------

func toggle_pause() -> void:
	paused = not paused
	_accumulator = 0.0
	_frame_requested = true


func change_speed(direction: int) -> void:
	var index: int = SPEED_STEPS.find(speed)
	if index < 0:
		index = SPEED_STEPS.find(1.0)
	speed = SPEED_STEPS[clampi(index + direction, 0, SPEED_STEPS.size() - 1)]
	_frame_requested = true


func request_frame() -> void:
	_frame_requested = true


func save_demo() -> bool:
	var ok: bool = sim.save(ProjectSettings.globalize_path(SAVE_PATH))
	print("[demo] save %s -> %s" % [SAVE_PATH, "ok" if ok else "failed"])
	_frame_requested = true
	return ok


func load_demo() -> bool:
	var ok: bool = sim.load(ProjectSettings.globalize_path(SAVE_PATH))
	print("[demo] load %s -> %s" % [SAVE_PATH, "ok" if ok else "failed"])
	_frame_requested = true
	return ok
