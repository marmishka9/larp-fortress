extends Node
## Связка C++-симуляции (NeonDepths) и ASCII-вида (AsciiView), M8-UI-01.
##
## Зона: godot/** (integrator). Симуляция идёт по реальному времени: база —
## Clock 20 Гц (docs/ARCHITECTURE.md §12), множитель скорости задаётся клавишами
## +/-. GDScript не хранит игровое состояние: только накопленное время, паузу и
## скорость, то есть ровно UI-кэш.
##
## M47-UI-START-01: до генерации мира показывается стартовый экран
## (godot/ui/start_screen.gd): язык, сложность, сид, обучение, Начать /
## Продолжить / Выход. Язык и прочие prefs лежат в user://neon_depths_prefs.cfg.
## «Начать» вызывает start_new_game(seed, difficulty_index) и
## set_tutorial_enabled(bool); с включённым обучением игра стартует на паузе,
## без обучения — сразу идёт. start_demo(seed) сохранён для совместимости.

const TICK_HZ := 20.0
const SEED := 20261213
const SAVE_PATH := "user://neon_depths_demo.ndw"
const PREFS_PATH := "user://neon_depths_prefs.cfg"
const LOG_EVERY_TICKS := 20
const SPEED_STEPS := [0.25, 0.5, 1.0, 2.0, 4.0, 8.0, 16.0]
## Процедурный эмбиент (M21-AUDIO-01) живёт отдельным узлом в godot/audio/**.
const AMBIENT_SCRIPT_PATH := "res://audio/ambient.gd"
const START_SCREEN_SCRIPT := preload("res://ui/start_screen.gd")

@onready var sim: NeonDepths = $NeonDepths
@onready var view: Control = $AsciiView

var speed: float = 1.0
var paused: bool = false
## Пути prefs/сейва вынесены в поля, чтобы headless-самотесты не трогали
## пользовательские файлы.
var prefs_path: String = PREFS_PATH
var save_path: String = SAVE_PATH

var _accumulator: float = 0.0
var _last_tick: int = -1
var _last_log_tick: int = 0
var _frame_requested: bool = true
var _game_started: bool = false
var _busy: bool = false
var _start_screen: Variant = null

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
	_setup_audio()
	_setup_start_screen()


## Стартовый экран строится программно до генерации мира; AsciiView до старта
## скрыт и не перехватывает ввод.
func _setup_start_screen() -> void:
	if view != null:
		view.visible = false
		view.set_process_input(false)
	var screen: Variant = START_SCREEN_SCRIPT.new()
	screen.name = "StartScreen"
	screen.host = self
	screen.sim = sim
	screen.prefs_path = prefs_path
	screen.save_path = save_path
	add_child(screen)
	if screen.has_method("set_anchors_and_offsets_preset"):
		screen.call("set_anchors_and_offsets_preset", Control.PRESET_FULL_RECT)
	screen.connect("start_requested", Callable(self, "_on_start_requested"))
	screen.connect("continue_requested", Callable(self, "_on_continue_requested"))
	screen.connect("quit_requested", Callable(self, "_on_quit_requested"))
	_start_screen = screen
	_refresh_window_title()


func _process(delta: float) -> void:
	if not _game_started:
		return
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
	if key.keycode == KEY_F10 and _game_started:
		if ambient != null and ambient.has_method("toggle_mute"):
			ambient.call("toggle_mute")
			_frame_requested = true
		get_viewport().set_input_as_handled()


## Перерисовывает кадр при смене тика или по запросу ввода, статус — каждый
## кадр (в нём FPS).
func _refresh(force: bool) -> void:
	if not _game_started or sim == null or view == null:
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


## Перевод ключа через LocaleTable (ui_text); без метода/ключа — сам ключ.
func _t(key: String) -> String:
	if sim != null and sim.has_method("ui_text"):
		var raw: Variant = sim.call("ui_text", key)
		if raw != null:
			var text := str(raw)
			if text != "":
				return text
	return key


## _t(key) с подстановкой {name} (совместимо с LocaleTable::tr).
func _t_format(key: String, args: Dictionary) -> String:
	var text := _t(key)
	for arg_name in args.keys():
		text = text.replace("{" + str(arg_name) + "}", str(args[arg_name]))
	return text


func _status_text(status: Dictionary) -> String:
	var speed_text: String = _t("ui.status.paused") if paused else ("x%s" % str(speed))
	var world_z: int = maxi(1, _safe_int(status, "world_z", 1))
	var parts := PackedStringArray()
	parts.append("tick %d" % _safe_int(status, "tick"))
	parts.append(speed_text)
	parts.append("z=%d/%d" % [view.slice_z, world_z])
	parts.append("FPS %d" % Engine.get_frames_per_second())
	parts.append("seed %d" % _safe_int(status, "seed"))
	parts.append(view.designation_label())
	parts.append(_t_format("ui.status.orders", {"count": _safe_int(status, "sc_designations")}))
	var sound := _audio_status_text()
	if sound != "":
		parts.append(sound)
	var cursor := _cursor_text(status)
	if cursor != "":
		parts.append(cursor)
	return " · ".join(parts)


## Дата для верхней строки: "Год N / Месяц N / День N" (ключ ui.status.date).
func _date_text(status: Dictionary) -> String:
	return _t_format("ui.status.date", {
		"year": _safe_int(status, "year"),
		"month": _safe_int(status, "month"),
		"day": _safe_int(status, "day"),
	})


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


## --- заставка генерации -----------------------------------------------------

var _loading: Control = null


func _setup_loading() -> void:
	_hide_loading()
	var root := Control.new()
	root.name = "Loading"
	root.set_anchors_preset(Control.PRESET_FULL_RECT)
	root.mouse_filter = Control.MOUSE_FILTER_STOP
	add_child(root)
	var bg := ColorRect.new()
	bg.color = Color(0, 0, 0, 1)
	bg.set_anchors_preset(Control.PRESET_FULL_RECT)
	root.add_child(bg)
	var label := Label.new()
	label.text = "%s\n\n%s" % [_t("start.title"), _t("start.loading")]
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
		return _t("ui.status.sound_off")
	var db := -28.0
	if ambient.has_method("volume_db"):
		db = float(ambient.call("volume_db"))
	return _t_format("ui.status.sound_on", {"db": int(round(db))})


## --- стартовый экран и запуск партии ---------------------------------------

func _on_start_requested(seed_value: int, difficulty_index: int, tutorial_enabled: bool) -> void:
	if _busy or _game_started:
		return
	_busy = true
	if _start_screen != null and _start_screen.has_method("set_busy"):
		_start_screen.call("set_busy", true)
	_setup_loading()
	# 256^3 генерируется ~2 c: даём кадру показать заставку, иначе окно
	# выглядит зависшим.
	await get_tree().process_frame
	await get_tree().process_frame
	if not is_inside_tree():
		return
	if sim.has_method("start_new_game"):
		sim.call("start_new_game", seed_value, difficulty_index)
	else:
		sim.call("start_demo", seed_value)
	if sim.has_method("set_tutorial_enabled"):
		sim.call("set_tutorial_enabled", tutorial_enabled)
	paused = tutorial_enabled
	_accumulator = 0.0
	_finish_start()


func _on_continue_requested() -> void:
	if _busy or _game_started:
		return
	_busy = true
	if _start_screen != null and _start_screen.has_method("set_busy"):
		_start_screen.call("set_busy", true)
	_setup_loading()
	await get_tree().process_frame
	await get_tree().process_frame
	if not is_inside_tree():
		return
	var ok: bool = load_demo()
	if not ok:
		_hide_loading()
		_busy = false
		if _start_screen != null:
			if _start_screen.has_method("set_busy"):
				_start_screen.call("set_busy", false)
			if _start_screen.has_method("show_error"):
				_start_screen.call("show_error", "start.error_load")
			if _start_screen.has_method("refresh_continue"):
				_start_screen.call("refresh_continue")
		return
	paused = false
	_accumulator = 0.0
	_finish_start()


func _on_quit_requested() -> void:
	get_tree().quit()


func _finish_start() -> void:
	_hide_loading()
	_busy = false
	_game_started = true
	if _start_screen != null:
		if _start_screen.has_method("set_busy"):
			_start_screen.call("set_busy", false)
		if _start_screen.has_method("set_active"):
			_start_screen.call("set_active", false)
		else:
			_start_screen.visible = false
	if view != null:
		view.visible = true
		view.set_process_input(true)
		view.setup(sim, self)
	var status: Dictionary = sim.get_status()
	if view != null:
		view.slice_z = int(status.get("surface_z", view.slice_z))
	print("[demo] world %dx%dx%d seed %d surface z=%d" % [
		int(status.get("world_x", 0)), int(status.get("world_y", 0)), int(status.get("world_z", 0)),
		int(status.get("seed", 0)), int(status.get("surface_z", 0)),
	])
	print("[demo] controls: LMB/D dig · arrows pan · Space pause · +/- speed · S/L save/load · F9 language · H help")
	_refresh(true)


## Обратная совместимость: старый запуск демо без стартового экрана —
## normal, обучение включено, без паузы.
func start_demo(seed_value: int = SEED) -> void:
	if sim.has_method("start_demo"):
		sim.call("start_demo", seed_value)
	paused = false
	_accumulator = 0.0
	_finish_start()


## Включение/выключение обучения извне (при выключении игра не на паузе).
func set_tutorial_enabled(enabled: bool) -> void:
	if sim != null and sim.has_method("set_tutorial_enabled"):
		sim.call("set_tutorial_enabled", enabled)
	if not enabled:
		paused = false
	_accumulator = 0.0
	_frame_requested = true


## --- язык (F9 / стартовый экран) -------------------------------------------

func get_language() -> String:
	if sim != null and sim.has_method("get_language"):
		var raw: Variant = sim.call("get_language")
		if raw != null:
			return str(raw)
	return "ru"


## set_language("ru"|"en") — применяет язык, сохраняет выбор в prefs и
## перерисовывает стартовый экран/окно. Неизвестный код возвращает false.
func set_language(code: String) -> bool:
	if code != "ru" and code != "en":
		return false
	var ok := false
	if sim != null and sim.has_method("set_language"):
		var raw: Variant = sim.call("set_language", code)
		ok = raw != null and bool(raw)
	else:
		ok = true
	if not ok:
		return false
	if prefs_path != "":
		START_SCREEN_SCRIPT.write_language_pref(prefs_path, code)
	if _start_screen != null and _start_screen.visible and _start_screen.has_method("apply_language"):
		_start_screen.call("apply_language", code)
	_refresh_window_title()
	_frame_requested = true
	return true


func toggle_language() -> String:
	var current := get_language()
	var target := "en" if current == "ru" else "ru"
	if set_language(target):
		return target
	return current


func _refresh_window_title() -> void:
	var window := get_window()
	if window != null:
		window.title = _t("ui.topbar.title")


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
	var ok: bool = sim.save(ProjectSettings.globalize_path(save_path))
	print("[demo] save %s -> %s" % [save_path, "ok" if ok else "failed"])
	_frame_requested = true
	return ok


func load_demo() -> bool:
	var ok: bool = sim.load(ProjectSettings.globalize_path(save_path))
	print("[demo] load %s -> %s" % [save_path, "ok" if ok else "failed"])
	_frame_requested = true
	return ok
