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
	sim.start_demo(SEED)
	view.setup(sim, self)
	var status: Dictionary = sim.get_status()
	view.slice_z = int(status["surface_z"])
	print("[demo] world %dx%dx%d seed %d surface z=%d" % [
		int(status["world_x"]), int(status["world_y"]), int(status["world_z"]),
		int(status["seed"]), int(status["surface_z"]),
	])
	print("[demo] controls: LMB/D dig · arrows pan · Space pause · +/- speed · S/L save/load · [ ] z-slice")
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
