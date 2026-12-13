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

@onready var sim: NeonDepths = $NeonDepths
@onready var view: Control = $AsciiView

var speed: float = 1.0
var paused: bool = false

var _accumulator: float = 0.0
var _last_tick: int = -1
var _last_log_tick: int = 0
var _frame_requested: bool = true


func _ready() -> void:
	# Витрина должна быть видна сразу: окно часто открывается позади браузера.
	var window := get_window()
	window.title = "Глубина"
	if DisplayServer.get_name() != "headless":
		window.size = Vector2i(1440, 900)
	DisplayServer.window_move_to_foreground()
	window.grab_focus()
	sim.start_demo(SEED)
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
