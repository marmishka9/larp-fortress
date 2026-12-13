extends Control
## ASCII-вид «Глубины»: кадр из C++ рисуется моноширинным шрифтом (M8-UI-01).
##
## Зона: godot/ui/** . Здесь только кэш для отображения и ввод; игровое
## состояние живёт в NeonDepths (C++), см. docs/ARCHITECTURE.md §12.
##
## Управление:
##   D       — копать в центре кадра (camera_x/camera_y из статуса, текущий z)
##   Space   — пауза
##   + / -   — скорость симуляции
##   S / L   — сохранить / загрузить мир (user://neon_depths_demo.ndw)
##   [ / ]   — срез по z (вниз / вверх)
##   U/K/E/V/C/F/G/Y/M/N/?/H — оверлеи-панели (см. panels.gd), Esc закрывает активную

const PANELS_SCRIPT := preload("res://ui/panels.gd")
const FONT_NAMES := ["Menlo", "DejaVu Sans Mono", "Consolas", "Courier New", "monospace"]
const FONT_SIZE := 18
const SIDEBAR_FONT_SIZE := 16
## Ширина правой панели-витрины и запас, на который уезжает Frame.
const SIDEBAR_WIDTH := 340.0
const SIDEBAR_RESERVE := 352.0
const MIN_COLUMNS := 40
const MAX_COLUMNS := 160
const MIN_ROWS := 15
const MAX_ROWS := 60

## Размер кадра в глифах (пересчитывается по размеру виджета и метрикам шрифта).
var columns: int = 80
var rows: int = 25
## Срез z, который рисуется. Верхнюю границу зажимает main.gd по world_z.
var slice_z: int = 20
## Оверлей-панели (M8-UI-02); создаются в _ready, если их нет в сцене.
var panels: Control = null

var _sim: NeonDepths = null
var _host: Node = null
var _frame_label: RichTextLabel = null
var _status_label: Label = null
var _sidebar_label: Label = null
var _mono_font: SystemFont = null
var _advance: float = 0.0
var _line_height: float = 0.0


func _ready() -> void:
	# Моноширинный шрифт нужен, чтобы сетка глифов не «поехала». SystemFont
	# берёт первый найденный из списка; пропорциональный fallback испортил бы
	# выравнивание, поэтому список начинается с моноширинных семейств.
	_mono_font = SystemFont.new()
	_mono_font.font_names = PackedStringArray(FONT_NAMES)

	_frame_label = get_node_or_null("Frame") as RichTextLabel
	_status_label = get_node_or_null("Status") as Label
	if _frame_label != null:
		_frame_label.add_theme_font_override("normal_font", _mono_font)
		_frame_label.add_theme_font_size_override("normal_font_size", FONT_SIZE)
		_frame_label.text = ""
	if _status_label != null:
		_status_label.add_theme_font_override("font", _mono_font)
		_status_label.add_theme_font_size_override("font_size", FONT_SIZE)

	_setup_sidebar()
	_setup_panels()
	resized.connect(_on_resized)
	_recompute_grid()


## Правая панель-витрина. В сцене (godot/main.tscn) узел Sidebar создаёт
## integrator; если его ещё нет, панель поднимается здесь, чтобы витрина
## работала и без правки общего файла сцены. Frame при этом уезжает влево на
## ширину панели, Status остаётся внизу.
func _setup_sidebar() -> void:
	_sidebar_label = get_node_or_null("Sidebar") as Label
	if _sidebar_label == null:
		_sidebar_label = Label.new()
		_sidebar_label.name = "Sidebar"
		add_child(_sidebar_label)
		_sidebar_label.anchor_left = 1.0
		_sidebar_label.anchor_right = 1.0
		_sidebar_label.anchor_bottom = 1.0
		_sidebar_label.offset_left = -(SIDEBAR_WIDTH + 8.0)
		_sidebar_label.offset_top = 8.0
		_sidebar_label.offset_right = -8.0
		_sidebar_label.offset_bottom = -40.0
		_sidebar_label.grow_horizontal = Control.GROW_DIRECTION_BEGIN
		_sidebar_label.grow_vertical = Control.GROW_DIRECTION_BOTH
	_sidebar_label.autowrap_mode = TextServer.AUTOWRAP_OFF
	_sidebar_label.horizontal_alignment = HORIZONTAL_ALIGNMENT_LEFT
	_sidebar_label.add_theme_font_override("font", _mono_font)
	_sidebar_label.add_theme_font_size_override("font_size", SIDEBAR_FONT_SIZE)
	if _frame_label != null:
		_frame_label.offset_right = -SIDEBAR_RESERVE


## Оверлеи-панели поднимаются из скрипта, а не из main.tscn: общий файл сцены
## принадлежит integrator, а панели — зона godot/ui/** (M8-UI-02).
func _setup_panels() -> void:
	panels = PANELS_SCRIPT.new() as Control
	panels.name = "Panels"
	add_child(panels)
	panels.setup(_sim, _mono_font)


## Связывает вид с мостом C++ и хостом (main.gd), который владеет паузой,
## скоростью и счётчиком накопленных тиков.
func setup(sim: NeonDepths, host: Node) -> void:
	_sim = sim
	_host = host
	if panels != null:
		panels.setup(sim, _mono_font)
	_recompute_grid()


func draw_frame(bbcode: String) -> void:
	if _frame_label != null:
		_frame_label.text = bbcode


func set_status(text: String) -> void:
	if _status_label != null:
		_status_label.text = text


func set_sidebar(text: String) -> void:
	if _sidebar_label != null:
		_sidebar_label.text = text


## Прокидывает статус в открытую панель (main.gd зовёт его каждый кадр уже
## после sim.get_status(), поэтому панели не делают собственных запросов).
## Срез z живёт здесь, а не в статусе симуляции — мини-карте он нужен каждый кадр.
func set_panels_status(status: Dictionary) -> void:
	if panels != null:
		panels.set_slice(slice_z)
		panels.update_status(status)


func _on_resized() -> void:
	_recompute_grid()
	if _host != null:
		_host.request_frame()


## Сколько глифов влезает в область кадра при текущем размере окна и шрифте.
func _recompute_grid() -> void:
	if _frame_label == null or _mono_font == null:
		return
	_advance = _mono_font.get_string_size("M", HORIZONTAL_ALIGNMENT_LEFT, -1, FONT_SIZE).x
	_line_height = _mono_font.get_height(FONT_SIZE)
	var area: Vector2 = _frame_label.size
	if _advance <= 0.0 or _line_height <= 0.0 or area.x <= 0.0 or area.y <= 0.0:
		return
	# Один столбец про запас: RichTextLabel добавляет внутренние отступы и
	# перенос последнего символа строки ломает сетку.
	columns = clampi(int(floor(area.x / _advance)) - 1, MIN_COLUMNS, MAX_COLUMNS)
	rows = clampi(int(floor(area.y / _line_height)), MIN_ROWS, MAX_ROWS)


func _input(event: InputEvent) -> void:
	if _sim == null or _host == null or not (event is InputEventKey):
		return
	var key := event as InputEventKey
	if key == null or not key.pressed or key.echo:
		return
	# Панели забирают только U/K/E/V/C/F/G/Y/M/N/?/H и Esc; когда закрыты,
	# остальное (WASD, стрелки, Space, +/-, [ ], S/L) уходит в match ниже.
	if panels != null and panels.handle_key(key):
		return
	match key.keycode:
		KEY_D:
			_dig()
		KEY_SPACE:
			_host.toggle_pause()
		KEY_EQUAL, KEY_KP_ADD:
			_host.change_speed(1)
		KEY_MINUS, KEY_KP_SUBTRACT:
			_host.change_speed(-1)
		KEY_S:
			_host.save_demo()
		KEY_L:
			_host.load_demo()
		KEY_BRACKETLEFT:
			_shift_slice(-1)
		KEY_BRACKETRIGHT:
			_shift_slice(1)
		KEY_R:
			_sim.toggle_raid()
			_host.request_frame()
		KEY_LEFT:
			_pan(-1, 0)
		KEY_RIGHT:
			_pan(1, 0)
		KEY_UP:
			_pan(0, -1)
		KEY_DOWN:
			_pan(0, 1)


func _dig() -> void:
	var status: Dictionary = _sim.get_status()
	var dug: bool = _sim.dig(int(status["camera_x"]), int(status["camera_y"]), slice_z)
	if not dug:
		print("[demo] dig at z=%d: nothing to dig" % slice_z)
	_host.request_frame()


func _shift_slice(step: int) -> void:
	slice_z = max(0, slice_z + step)
	_host.request_frame()


## Сдвиг камеры стрелками.
func _pan(dx: int, dy: int) -> void:
	_sim.move_camera(dx, dy)
	_host.request_frame()


## ЛКМ по карте: копать тайл под курсором.
func _gui_input(event: InputEvent) -> void:
	if _sim == null or _host == null:
		return
	if not (event is InputEventMouseButton):
		return
	var mouse := event as InputEventMouseButton
	if not mouse.pressed or mouse.button_index != MOUSE_BUTTON_LEFT:
		return
	if _advance <= 0.0 or _line_height <= 0.0:
		return
	# Сцену может собрать integrator без узла Frame — тогда коорды клика брать не из чего.
	if _frame_label == null:
		return
	var local: Vector2 = _frame_label.get_local_mouse_position()
	var col: int = int(local.x / _advance)
	var row: int = int(local.y / _line_height)
	if col < 0 or row < 0 or col >= columns or row >= rows:
		return
	var status: Dictionary = _sim.get_status()
	var x: int = int(status["camera_x"]) + col - columns / 2
	var y: int = int(status["camera_y"]) + row - rows / 2
	_sim.dig(x, y, slice_z)
	_host.request_frame()
