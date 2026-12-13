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
	window.title = "Глубина — showcase 128×128×96"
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
	view.set_sidebar(_sidebar_text(status))
	view.set_panels_status(status)
	if tick - _last_log_tick >= LOG_EVERY_TICKS:
		_last_log_tick = tick
		print("[demo] tick=%d z=%d fps=%d" % [tick, view.slice_z, Engine.get_frames_per_second()])


func _status_text(status: Dictionary) -> String:
	var tick_in_day: int = int(status["tick_in_day"])
	var total_minutes: int = int(float(tick_in_day) / 1200.0 * 1440.0)
	var clock := "%02d:%02d" % [total_minutes / 60, total_minutes % 60]
	var speed_text := "paused" if paused else ("x%s" % str(speed))
	return "tick %d · %d Hz %s · day %d %s · z=%d · FPS %d · seed %d · LMB/D dig · arrows pan · %s" % [
		int(status["tick"]), int(status["tick_hz"]), speed_text,
		int(status["day"]), clock, view.slice_z,
		Engine.get_frames_per_second(), int(status["seed"]), str(status["io"]),
	]


## Текст правой панели-витрины: сводка мира и легенда глифов. Данные витрины
## (sc_*) может ещё не отдавать вторая зона — недостающие ключи читаются как 0,
## поэтому панель не падает, пока get_status() растёт.
func _sidebar_text(status: Dictionary) -> String:
	var tick_in_day: int = _safe_int(status, "tick_in_day")
	var total_minutes: int = int(float(tick_in_day) / 1200.0 * 1440.0)
	var clock := "%02d:%02d" % [total_minutes / 60, total_minutes % 60]

	var residents_count: int = _safe_int(status, "sc_residents")
	if residents_count == 0:
		var residents_value: Variant = status.get("residents", null)
		if residents_value is Array:
			residents_count = (residents_value as Array).size()

	var lines := PackedStringArray()
	lines.append("ГЛУБИНА — SHOWCASE")
	lines.append("world %dx%dx%d · surface z=%d · seed %d" % [
		_safe_int(status, "world_x"), _safe_int(status, "world_y"), _safe_int(status, "world_z"),
		_safe_int(status, "surface_z"), _safe_int(status, "seed"),
	])
	lines.append("tick %d · day %d %s · z=%d · FPS %d" % [
		_safe_int(status, "tick"), _safe_int(status, "day"), clock, view.slice_z,
		Engine.get_frames_per_second(),
	])
	lines.append("residents %d · raiders %d · props %d" % [
		residents_count, _safe_int(status, "sc_raiders"), _safe_int(status, "sc_props"),
	])
	lines.append("ore %d · water %d · ruins %d · loot %d · power %d" % [
		_safe_int(status, "sc_ore"), _safe_int(status, "sc_water"), _safe_int(status, "sc_ruins"),
		_safe_int(status, "sc_loot"), _safe_int(status, "sc_power"),
	])
	lines.append("machines %d · belts %d · raid %s" % [
		_safe_int(status, "sc_machines"), _safe_int(status, "sc_belts"),
		"YES" if bool(status.get("sc_raid", false)) else "no",
	])
	lines.append("hunger %d · thirst %d · sleep %d · stress %d" % [
		_safe_int(status, "sc_hunger"), _safe_int(status, "sc_thirst"),
		_safe_int(status, "sc_sleep"), _safe_int(status, "sc_stress"),
	])
	lines.append("power %d/%d W · battery %d%%" % [
		_safe_int(status, "sc_power_served"), _safe_int(status, "sc_power_demand"),
		_safe_int(status, "sc_battery_pct"),
	])
	lines.append("mined %d items · %d L · working %d" % [
		_safe_int(status, "sc_mined_items"), _safe_int(status, "sc_mined_litres"),
		_safe_int(status, "sc_mining_working"),
	])
	lines.append("belt items %d" % _safe_int(status, "sc_belt_items"))
	lines.append("jobs %d · done %d" % [
		_safe_int(status, "sc_jobs"), _safe_int(status, "sc_completed_jobs"),
	])
	lines.append("")
	lines.append("LMB/D dig · arrows pan · R raid")
	lines.append("Space pause · +/- speed")
	lines.append("S/L save/load · [ ] z")
	lines.append("U жители · K работы · E энергия")
	lines.append("V здоровье · C хроника · M карта")
	lines.append("F производство · G колония · N журнал")
	lines.append("Y легенды · N журнал · ? справка")
	lines.append("")
	lines.append("@ вы · d житель · r рейдер")
	lines.append("V караван · S/A/R/M станки")
	lines.append("G/B энергия · T турель")
	lines.append("= лента · P/O трубы/бак")
	lines.append("D бур · W насос · ? лут")
	lines.append("! питание · X ИИ · F огонь")
	lines.append("~ газ · R радиация")
	lines.append("# , . тайлы")
	return "\n".join(lines)


## Читает целое из словаря статуса, не падая на отсутствующем/чужом ключе.
func _safe_int(source: Dictionary, key: String) -> int:
	if not source.has(key):
		return 0
	var value: Variant = source[key]
	if value == null:
		return 0
	var value_type := typeof(value)
	if value_type == TYPE_INT or value_type == TYPE_FLOAT or value_type == TYPE_BOOL:
		return int(value)
	if value_type == TYPE_STRING or value_type == TYPE_STRING_NAME:
		return int(String(value))
	return 0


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
