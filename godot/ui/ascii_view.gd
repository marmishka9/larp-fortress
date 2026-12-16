extends Control
## ASCII-вид «Глубины» в стиле классического Dwarf Fortress (M12-UI-01).
##
## Зона: godot/ui/** . Сцена godot/main.tscn принадлежит integrator, поэтому
## весь DF-layout собирается здесь программно и раскладывается явными rect'ами.
## Карта живёт в собственной клиппированной области, а TopBar / RightMenu /
## BottomLog / StatusLine — непрозрачные чёрные полосы поверх неё.
##
## Раскладка:
##   TopBar      — «ГЛУБИНА», дата/Report и строка погоды (сезон, °C, ветер);
##   Frame       — карта в тонкой серой рамке, clip_contents;
##   RightMenu   — непрозрачная чёрная панель: меню, состояние, СОБЫТИЕ;
##   HudLine     — строка обучения/цели/баннера (M47-UI-HUD-01);
##   BottomLog   — 3 строки: io, событие/тревога/хроника, легенды;
##   StatusLine  — tick / скорость / FPS / seed / z / курсор.
##
## M47-UI-HUD-01: UI chrome (TopBar/RightMenu/HudLine/BottomLog/StatusLine)
## переводится через _t()/ui_text(key) текущего языка; F9 переключает ru↔en
## за один кадр через _host.toggle_language() (fallback _sim.set_language).
##
## Управление:
##   D       — копать в центре кадра
##   Space   — пауза; + / - — скорость; S — save, Shift+L — load
##   F9      — язык RU/EN; [ / ] — срез по z; R — рейд; стрелки — панорама
##   Ctrl/Shift + колесо — размер шрифта карты (11..22)
##   колесо — прокрутка тела открытой панели (PgUp/PgDn/Home/End тоже)
##   средняя/правая кнопка — панорама карты
##   F1 / F2 — принять / отказать событие колонии
##   U/K/E/V/C/F/G/Y/M/N/T/O/J/L/P/I/Q/?/H — оверлеи-панели (panels.gd), Esc
##   закрывает. L занят панелью правосудия, поэтому загрузка демо — Shift+L.
##   Q — разговор: открывает реплику жителя, повторный Q — следующий житель.
##   ЛКМ     — копать тайл под курсором; движение мыши подсвечивает тайл

## Прямоугольник выделения рисуется отдельным Control поверх карты, но до
## непрозрачных полос меню/лога, поэтому не перекрывает их.
class SelectionOverlay extends Control:
	var rect_px: Rect2 = Rect2()
	var line_color: Color = Color(1.0, 1.0, 1.0)

	func _draw() -> void:
		if rect_px.size.x <= 0.0 or rect_px.size.y <= 0.0:
			return
		draw_rect(rect_px, Color(line_color.r, line_color.g, line_color.b, 0.16), true)
		draw_rect(rect_px, line_color, false, 1.0)


const PANELS_SCRIPT := preload("res://ui/panels.gd")
const FONT_NAMES := ["Menlo", "DejaVu Sans Mono", "Consolas", "Courier New", "monospace"]
const FONT_SIZE_DEFAULT := 15
const FONT_SIZE_MIN := 11
const FONT_SIZE_MAX := 22
const MENU_FONT_SIZE := 14
const LOG_FONT_SIZE := 13
const STATUS_FONT_SIZE := 13
const TITLE_FONT_SIZE := 20
const TOP_RIGHT_FONT_SIZE := 13
const HUD_FONT_SIZE := 13

const TOP_BAR_HEIGHT := 46.0
const BOTTOM_LOG_HEIGHT := 60.0
const STATUS_LINE_HEIGHT := 22.0
## HUD-строка цели/обучения (M47-UI-HUD-01): одна строка между картой и логом.
const HUD_LINE_HEIGHT := 22.0
const HUD_PANEL_PAD := 2.0
## Баннер «ЦЕЛЬ ВЫПОЛНЕНА» — 8 с реального времени (пауза не мешает).
const GOAL_NOTICE_MS := 8000
## Ширина правой панели-меню в стиле DF.
const RIGHT_MENU_WIDTH := 360.0
const MARGIN := 8.0
## Внутренний отступ рамки карты (PanelContainer content margin).
const FRAME_CONTENT_MARGIN := 8.0
const RIGHT_PANEL_PAD := 10.0
const LOG_PANEL_PAD := 4.0
const STATUS_PANEL_PAD := 2.0

const MIN_COLUMNS := 40
const MAX_COLUMNS := 160
const MIN_ROWS := 15
const MAX_ROWS := 60

## Две колонки меню: ширина в глифах под моноширинный шрифт.
const MENU_COL_WIDTH := 17
## Узкая ячейка строки L/P/I: три панели в одну строку меню, чтобы не
## увеличивать высоту правого меню (M32-UI-05). 3×13 глифов влезают в 340 px.
const MENU_NARROW_COL_WIDTH := 13
const BOTTOM_MAX_CHARS := 120
## Текст события в правом меню: длинное описание обрезаем под 360px.
const EVENT_TEXT_MAX_CHARS := 34
## Колесо без Ctrl/Shift при открытой панели прокручивает её тело (M46-UI-01).
const PANEL_WHEEL_LINES := 3

## DF-палитра (BBCode hex). Заголовки — cyan/yellow, hotkeys — light green,
## опасность — light red, подписи — white/gray.
const DF_BLACK := "000000"
const DF_DBLUE := "0000aa"
const DF_GREEN := "00aa00"
const DF_CYAN := "00aaaa"
const DF_DRED := "aa0000"
const DF_MAGENTA := "aa00aa"
const DF_BROWN := "aa5500"
const DF_GRAY := "aaaaaa"
const DF_DGRAY := "555555"
const DF_LBLUE := "5555ff"
const DF_LGREEN := "55ff55"
const DF_LCYAN := "55ffff"
const DF_LRED := "ff5555"
const DF_LMAGENTA := "ff55ff"
const DF_YELLOW := "ffff55"
const DF_WHITE := "ffffff"

## Размер кадра в глифах (пересчитывается по размеру области карты).
var columns: int = 80
var rows: int = 25
## Размер шрифта карты; меняется Ctrl/Shift + колесом мыши.
var font_size: int = FONT_SIZE_DEFAULT
## Срез z, который рисуется. Верхнюю границу зажимает main.gd по world_z.
var slice_z: int = 20
## Оверлей-панели (M8-UI-02); создаются в _ready, если их нет в сцене.
var panels: Control = null

var _sim: Object = null
var _host: Node = null
var _mono_font: SystemFont = null
var _advance: float = 0.0
var _line_height: float = 0.0

var _background: ColorRect = null
var _top_panel: Panel = null
var _title_label: Label = null
var _top_right: RichTextLabel = null
var _frame_panel: PanelContainer = null
var _frame_label: RichTextLabel = null
var _right_panel: Panel = null
var _right_menu: RichTextLabel = null
var _menu_hover_rect: ColorRect = null
var _hud_panel: Panel = null
var _hud_label: Label = null
var _bottom_panel: Panel = null
var _bottom_log: RichTextLabel = null
var _status_panel: Panel = null
var _status_label: Label = null
var _cursor: ColorRect = null
var _selection_overlay: SelectionOverlay = null

## Режим назначения: "" — выкл, иначе dig/chop/build/remove.
var designation_mode: String = ""

var _status: Dictionary = {}
var _date_text: String = ""
var _report_count: int = 0
var _last_top: String = ""
var _last_menu: String = ""
var _last_log: String = ""
var _last_hud: String = ""

## Кэш локализации: ключ → текст текущего языка. Чистится при смене языка,
## чтобы каждый кадр не дёргать ui_text() из C++ (бюджет упаковки UI 1 мс).
var _tr_cache: Dictionary = {}
var _ui_language: String = ""

## HUD-баннер выполнения цели (UI-кэш, как _last_text): seq замечает рост,
## 8 с реального времени показывается «ЦЕЛЬ ВЫПОЛНЕНА: <название>».
var _last_goal_notice_seq: int = 0
var _goal_notice_initialized: bool = false
var _goal_notice_until_ms: int = 0
var _goal_notice_key: String = ""
var _prev_goal_done: Array = []
var _hud_banner_shown: bool = false

## Кликабельные строки правого меню: индекс строки → массив action (1..3).
var _menu_click_rows: Dictionary = {}
## Ширина ячейки для строк, отличающихся от MENU_COL_WIDTH (строка L/P/I).
var _menu_row_widths: Dictionary = {}
var _menu_line_height: float = 0.0
var _menu_advance: float = 0.0
var _menu_pressed_action: String = ""

var _hover_col: int = -1
var _hover_row: int = -1
var _hover_x: int = 0
var _hover_y: int = 0
var _hover_valid: bool = false
var _cursor_cleared: bool = true
var _last_sim_x: int = 0
var _last_sim_y: int = 0
var _last_sim_z: int = 0

var _selecting: bool = false
var _select_kind: String = ""
var _select_start_col: int = 0
var _select_start_row: int = 0
var _select_cur_col: int = 0
var _select_cur_row: int = 0

var _panning: bool = false
var _pan_button: int = -1
var _pan_last: Vector2 = Vector2.ZERO
var _pan_accum: Vector2 = Vector2.ZERO


func _ready() -> void:
	# Моноширинный шрифт нужен, чтобы сетка глифов не «поехала». SystemFont
	# берёт первый найденный из списка; пропорциональный fallback испортил бы
	# выравнивание, поэтому список начинается с моноширинных семейств.
	_mono_font = SystemFont.new()
	_mono_font.font_names = PackedStringArray(FONT_NAMES)
	mouse_filter = Control.MOUSE_FILTER_STOP

	_build_background()
	_build_frame()
	_build_cursor()
	_build_selection_overlay()
	_build_top_bar()
	_build_right_menu()
	_build_hud()
	_build_bottom_log()
	_build_status_line()
	_setup_panels()

	resized.connect(_on_resized)
	mouse_exited.connect(_on_mouse_exited)
	_apply_layout()
	_recompute_grid()


## Чёрный фон на весь виджет: у DF нет «обоев», только глифы и рамки.
func _build_background() -> void:
	_background = ColorRect.new()
	_background.name = "Background"
	_background.color = Color(0.0, 0.0, 0.0)
	_background.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_background.z_index = -10
	add_child(_background)


## Тонкая рамка вокруг карты + отдельный клиппирующий контейнер.
func _build_frame() -> void:
	_frame_panel = PanelContainer.new()
	_frame_panel.name = "FramePanel"
	_frame_panel.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_frame_panel.clip_contents = true
	var style := StyleBoxFlat.new()
	style.bg_color = Color(0.0, 0.0, 0.0)
	style.border_color = Color(0.667, 0.667, 0.667)
	style.set_border_width_all(1)
	style.set_corner_radius_all(0)
	style.set_content_margin_all(FRAME_CONTENT_MARGIN)
	_frame_panel.add_theme_stylebox_override("panel", style)
	add_child(_frame_panel)

	_frame_label = get_node_or_null("Frame") as RichTextLabel
	if _frame_label == null:
		_frame_label = RichTextLabel.new()
		_frame_label.name = "Frame"
	var old_parent: Node = _frame_label.get_parent()
	if old_parent != null and old_parent != _frame_panel:
		old_parent.remove_child(_frame_label)
	if _frame_label.get_parent() == null:
		_frame_panel.add_child(_frame_label)
	_frame_label.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_frame_label.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_frame_label.bbcode_enabled = true
	_frame_label.scroll_active = false
	_frame_label.fit_content = false
	_frame_label.autowrap_mode = TextServer.AUTOWRAP_OFF
	_frame_label.clip_contents = true
	_frame_label.add_theme_font_override("normal_font", _mono_font)
	_frame_label.add_theme_font_size_override("normal_font_size", font_size)
	_frame_label.add_theme_stylebox_override("normal", StyleBoxEmpty.new())
	_frame_label.text = ""


## Курсор-подсветка тайла. Стоит поверх карты, но до непрозрачных полос,
## поэтому меню/лог/статус рисуются выше и курсор их не перекрывает.
func _build_cursor() -> void:
	_cursor = ColorRect.new()
	_cursor.name = "Cursor"
	_cursor.color = Color(1.0, 1.0, 1.0, 0.0) # фон рисует C++ в кадре
	_cursor.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_cursor.visible = false
	add_child(_cursor)


## Отдельный Control для рамки выделения: рисуется поверх карты, но под
## непрозрачными полосами TopBar/RightMenu/BottomLog/StatusLine.
func _build_selection_overlay() -> void:
	_selection_overlay = SelectionOverlay.new()
	_selection_overlay.name = "Selection"
	_selection_overlay.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_selection_overlay.clip_contents = true
	add_child(_selection_overlay)


## Верхняя строка: непрозрачная чёрная полоса с нижней серой линией.
func _build_top_bar() -> void:
	_top_panel = Panel.new()
	_top_panel.name = "TopBar"
	_top_panel.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_top_panel.clip_contents = true
	_top_panel.add_theme_stylebox_override("panel", _panel_style(0, 1, 0, Color(0.333, 0.333, 0.333), 0.0))
	add_child(_top_panel)

	_title_label = Label.new()
	_title_label.name = "TitleBar"
	_title_label.text = ""
	_title_label.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	_title_label.vertical_alignment = VERTICAL_ALIGNMENT_CENTER
	_title_label.clip_text = true
	_title_label.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_title_label.add_theme_font_override("font", _mono_font)
	_title_label.add_theme_font_size_override("font_size", TITLE_FONT_SIZE)
	_title_label.add_theme_color_override("font_color", Color(0.333, 1.0, 1.0))
	_top_panel.add_child(_title_label)

	_top_right = RichTextLabel.new()
	_top_right.name = "TopRight"
	_top_right.bbcode_enabled = true
	_top_right.scroll_active = false
	_top_right.fit_content = false
	_top_right.autowrap_mode = TextServer.AUTOWRAP_OFF
	_top_right.clip_contents = true
	_top_right.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_top_right.add_theme_font_override("normal_font", _mono_font)
	_top_right.add_theme_font_size_override("normal_font_size", TOP_RIGHT_FONT_SIZE)
	_top_right.add_theme_stylebox_override("normal", StyleBoxEmpty.new())
	_top_panel.add_child(_top_right)


## Правое меню: непрозрачная чёрная панель с рамкой поверх карты.
func _build_right_menu() -> void:
	_right_panel = Panel.new()
	_right_panel.name = "RightPanel"
	_right_panel.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_right_panel.clip_contents = true
	_right_panel.add_theme_stylebox_override("panel", _panel_style(1, 1, 1, Color(0.4, 0.667, 0.4), 0.0))
	add_child(_right_panel)

	# Подсветка строки под курсором: лежит под текстом меню (RichTextLabel
	# прозрачный), поэтому DF-цвета остаются читаемыми.
	_menu_hover_rect = ColorRect.new()
	_menu_hover_rect.name = "MenuHover"
	_menu_hover_rect.color = Color(0.25, 0.5, 0.25, 0.22)
	_menu_hover_rect.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_menu_hover_rect.visible = false
	_right_panel.add_child(_menu_hover_rect)

	_right_menu = RichTextLabel.new()
	_right_menu.name = "RightMenu"
	_right_menu.bbcode_enabled = true
	_right_menu.scroll_active = false
	_right_menu.fit_content = false
	_right_menu.autowrap_mode = TextServer.AUTOWRAP_OFF
	_right_menu.clip_contents = true
	_right_menu.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_right_menu.add_theme_font_override("normal_font", _mono_font)
	_right_menu.add_theme_font_size_override("normal_font_size", MENU_FONT_SIZE)
	_right_menu.add_theme_stylebox_override("normal", StyleBoxEmpty.new())
	_right_panel.add_child(_right_menu)

	_menu_advance = _mono_font.get_string_size(
		"M".repeat(128), HORIZONTAL_ALIGNMENT_LEFT, -1, MENU_FONT_SIZE
	).x / 128.0
	_menu_line_height = _mono_font.get_height(MENU_FONT_SIZE)


## HUD-строка под картой (M47-UI-HUD-01): одна строка обучения/цели/баннера,
## непрозрачная чёрная полоса на всю ширину карты, между Frame и BottomLog.
func _build_hud() -> void:
	_hud_panel = Panel.new()
	_hud_panel.name = "HudPanel"
	_hud_panel.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_hud_panel.clip_contents = true
	_hud_panel.add_theme_stylebox_override("panel", _panel_style(1, 0, 0, Color(0.333, 0.333, 0.333), 0.0))
	add_child(_hud_panel)

	_hud_label = Label.new()
	_hud_label.name = "HudLine"
	_hud_label.horizontal_alignment = HORIZONTAL_ALIGNMENT_LEFT
	_hud_label.vertical_alignment = VERTICAL_ALIGNMENT_CENTER
	_hud_label.autowrap_mode = TextServer.AUTOWRAP_OFF
	_hud_label.clip_text = true
	_hud_label.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_hud_label.add_theme_font_override("font", _mono_font)
	_hud_label.add_theme_font_size_override("font_size", HUD_FONT_SIZE)
	_hud_label.add_theme_color_override("font_color", Color(0.65, 0.9, 0.75))
	_hud_label.text = ""
	_hud_panel.add_child(_hud_label)


## Нижний лог: отдельная непрозрачная полоса, 3 цветные строки.
func _build_bottom_log() -> void:
	_bottom_panel = Panel.new()
	_bottom_panel.name = "BottomPanel"
	_bottom_panel.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_bottom_panel.clip_contents = true
	_bottom_panel.add_theme_stylebox_override("panel", _panel_style(1, 0, 0, Color(0.333, 0.333, 0.333), 0.0))
	add_child(_bottom_panel)

	_bottom_log = RichTextLabel.new()
	_bottom_log.name = "BottomLog"
	_bottom_log.bbcode_enabled = true
	_bottom_log.scroll_active = false
	_bottom_log.fit_content = false
	_bottom_log.autowrap_mode = TextServer.AUTOWRAP_OFF
	_bottom_log.clip_contents = true
	_bottom_log.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_bottom_log.add_theme_font_override("normal_font", _mono_font)
	_bottom_log.add_theme_font_size_override("normal_font_size", LOG_FONT_SIZE)
	_bottom_log.add_theme_stylebox_override("normal", StyleBoxEmpty.new())
	_bottom_panel.add_child(_bottom_log)


## Строка статуса: отдельная полоса на всю ширину; Label из сцены переезжает
## внутрь неё (main.tscn не правим).
func _build_status_line() -> void:
	_status_panel = Panel.new()
	_status_panel.name = "StatusPanel"
	_status_panel.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_status_panel.clip_contents = true
	_status_panel.add_theme_stylebox_override("panel", _panel_style(1, 0, 0, Color(0.333, 0.333, 0.333), 0.0))
	add_child(_status_panel)

	_status_label = get_node_or_null("Status") as Label
	if _status_label == null:
		_status_label = Label.new()
		_status_label.name = "StatusLine"
	var old_parent: Node = _status_label.get_parent()
	if old_parent != null and old_parent != _status_panel:
		old_parent.remove_child(_status_label)
	if _status_label.get_parent() == null:
		_status_panel.add_child(_status_label)
	_status_label.set_anchors_and_offsets_preset(Control.PRESET_TOP_LEFT)
	_status_label.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_status_label.autowrap_mode = TextServer.AUTOWRAP_OFF
	_status_label.clip_text = true
	_status_label.vertical_alignment = VERTICAL_ALIGNMENT_CENTER
	_status_label.add_theme_font_override("font", _mono_font)
	_status_label.add_theme_font_size_override("font_size", STATUS_FONT_SIZE)
	_status_label.add_theme_color_override("font_color", Color(0.667, 0.667, 0.667))
	_status_label.text = ""

	# Sidebar из старой сцены больше не нужен: меню рисует RightMenu.
	var sidebar: Node = get_node_or_null("Sidebar")
	if sidebar is Control:
		(sidebar as Control).visible = false
		(sidebar as Control).mouse_filter = Control.MOUSE_FILTER_IGNORE


## Оверлеи-панели поднимаются из скрипта, а не из main.tscn: общий файл сцены
## принадлежит integrator, а панели — зона godot/ui/** (M8-UI-02).
func _setup_panels() -> void:
	panels = PANELS_SCRIPT.new() as Control
	panels.name = "Panels"
	add_child(panels)
	panels.setup(_sim, _mono_font)
	panels.set_host(_host)


## Связывает вид с мостом C++ и хостом (main.gd), который владеет паузой,
## скоростью и счётчиком накопленных тиков.
func setup(sim: Object, host: Node) -> void:
	_sim = sim
	_host = host
	_tr_cache.clear()
	_ui_language = ""
	_last_top = ""
	_last_menu = ""
	_last_log = ""
	_last_hud = ""
	if panels != null:
		panels.setup(sim, _mono_font)
		# Q зовёт host.get_dialogue() (M35-INT-01): панель проверяет has_method.
		panels.set_host(host)
	_refresh_title()
	_recompute_grid()


func draw_frame(bbcode: String) -> void:
	if _frame_label != null:
		_frame_label.text = bbcode


func set_status(text: String) -> void:
	if _status_label != null:
		_status_label.text = text


## Оставлено для совместимости со сценой M8: правое меню теперь строится из
## status в _refresh_right_menu(), а не из простого текста Sidebar.
func set_sidebar(_text: String) -> void:
	pass


## Дата из main.gd: "Год N / Месяц N / День N".
func set_date(text: String) -> void:
	_date_text = text
	_refresh_top_bar()


## Report: N из main.gd (report_count или запасной history_events).
func set_report(count: int) -> void:
	_report_count = count
	_refresh_top_bar()


## Текущий режим назначения для StatusLine: "РЕЖИМ: копать" / "MODE: off".
func designation_label() -> String:
	return _tf("ui.designation.label", {"mode": _designation_name(designation_mode)})


## 1/2/3/4/0: переключение режима; Esc и 0 также отменяют текущий драг.
func _set_designation(kind: String) -> void:
	designation_mode = kind
	_cancel_selection()
	_refresh_right_menu()
	if _host != null:
		_host.request_frame()


func _cancel_selection() -> void:
	_selecting = false
	_select_kind = ""
	_update_selection_overlay()


func _designation_name(kind: String) -> String:
	var suffix := "off"
	match kind:
		"dig", "chop", "build", "remove", "door", "floor", "stair", "farm":
			suffix = kind
	return _t("ui.designation." + suffix)


func _designation_hex(kind: String) -> String:
	match kind:
		"dig":
			return DF_LGREEN
		"chop":
			return DF_LCYAN
		"build":
			return DF_YELLOW
		"remove":
			return DF_LRED
		"door":
			return DF_LBLUE
		"floor":
			return DF_BROWN
		"stair":
			return DF_LMAGENTA
		"farm":
			return DF_GREEN
	return DF_DGRAY


func _designation_color(kind: String) -> Color:
	match kind:
		"dig":
			return Color(0.333, 1.0, 0.333)
		"chop":
			return Color(0.333, 1.0, 1.0)
		"build":
			return Color(1.0, 1.0, 0.333)
		"remove":
			return Color(1.0, 0.333, 0.333)
		"door":
			return Color(0.333, 0.333, 1.0)
		"floor":
			return Color(0.667, 0.333, 0.0)
		"stair":
			return Color(1.0, 0.333, 1.0)
		"farm":
			return Color(0.0, 0.667, 0.0)
	return Color(0.667, 0.667, 0.667)


## Прокидывает статус в открытую панель и обновляет DF-меню/лог.
## Срез z живёт здесь, а не в статусе симуляции — мини-карте он нужен каждый кадр.
func set_panels_status(status: Dictionary) -> void:
	_status = status
	_sync_language()
	_update_goal_notice()
	if panels != null:
		panels.set_slice(slice_z)
		panels.update_status(status)
	_refresh_right_menu()
	_refresh_bottom_log()
	_refresh_top_bar()
	_refresh_hud()


func _on_resized() -> void:
	_apply_layout()
	_recompute_grid()
	_update_cursor()
	_update_selection_overlay()
	if _host != null:
		_host.request_frame()


func _on_mouse_exited() -> void:
	_hide_cursor()
	# Если кнопку отпустили за окном, не оставляем залипшую панораму/драг.
	if _panning:
		_panning = false
		_pan_button = -1
		_pan_accum = Vector2.ZERO
	if _selecting:
		_cancel_selection()
	if _menu_hover_rect != null:
		_menu_hover_rect.visible = false
	_menu_pressed_action = ""


## Явная раскладка: AsciiView занимает весь экран, все полосы получают
## фиксированные rect'ы, а карта — только левую область между ними.
func _apply_layout() -> void:
	if _background == null or _top_panel == null:
		return
	var view_size := _view_size()
	var width := view_size.x
	var height := view_size.y
	var right_x := width - RIGHT_MENU_WIDTH - MARGIN
	var map_right := right_x - MARGIN
	if map_right < MARGIN + 120.0:
		map_right = width - MARGIN
	var map_top := TOP_BAR_HEIGHT + MARGIN
	var status_y := height - STATUS_LINE_HEIGHT
	var log_y := status_y - BOTTOM_LOG_HEIGHT
	var hud_y := log_y - HUD_LINE_HEIGHT
	var map_bottom := hud_y - MARGIN
	var map_width := maxf(1.0, map_right - MARGIN)
	var map_height := maxf(1.0, map_bottom - map_top)
	var right_panel_height := maxf(1.0, status_y - MARGIN - map_top)

	_background.position = Vector2.ZERO
	_background.size = Vector2(width, height)

	# TopBar — отдельная непрозрачная полоса на всю ширину.
	_top_panel.position = Vector2.ZERO
	_top_panel.size = Vector2(width, TOP_BAR_HEIGHT)
	_title_label.position = Vector2(MARGIN, 0.0)
	_title_label.size = Vector2(map_width, TOP_BAR_HEIGHT)
	_top_right.position = Vector2(right_x, 0.0)
	_top_right.size = Vector2(RIGHT_MENU_WIDTH, TOP_BAR_HEIGHT)

	# Карта — только левая область.
	_frame_panel.position = Vector2(MARGIN, map_top)
	_frame_panel.size = Vector2(map_width, map_height)
	if _selection_overlay != null:
		_selection_overlay.position = _frame_panel.position + Vector2(
			FRAME_CONTENT_MARGIN, FRAME_CONTENT_MARGIN
		)
		_selection_overlay.size = Vector2(
			maxf(1.0, map_width - FRAME_CONTENT_MARGIN * 2.0),
			maxf(1.0, map_height - FRAME_CONTENT_MARGIN * 2.0)
		)

	# Правое меню — непрозрачная панель поверх всего правого края.
	_right_panel.position = Vector2(right_x, map_top)
	_right_panel.size = Vector2(RIGHT_MENU_WIDTH, right_panel_height)
	_right_menu.position = Vector2(RIGHT_PANEL_PAD, RIGHT_PANEL_PAD)
	_right_menu.size = Vector2(
		max(1.0, RIGHT_MENU_WIDTH - RIGHT_PANEL_PAD * 2.0),
		max(1.0, right_panel_height - RIGHT_PANEL_PAD * 2.0)
	)
	_update_menu_hover()

	# HUD-строка — между рамкой карты и нижним логом, на всю ширину карты.
	if _hud_panel != null:
		_hud_panel.position = Vector2(MARGIN, hud_y)
		_hud_panel.size = Vector2(map_width, HUD_LINE_HEIGHT)
	if _hud_label != null:
		_hud_label.position = Vector2(HUD_PANEL_PAD, 0.0)
		_hud_label.size = Vector2(
			max(1.0, map_width - HUD_PANEL_PAD * 2.0),
			HUD_LINE_HEIGHT
		)

	# Нижний лог — отдельная полоса под картой.
	_bottom_panel.position = Vector2(MARGIN, log_y)
	_bottom_panel.size = Vector2(map_width, BOTTOM_LOG_HEIGHT)
	_bottom_log.position = Vector2(LOG_PANEL_PAD, LOG_PANEL_PAD)
	_bottom_log.size = Vector2(
		max(1.0, map_width - LOG_PANEL_PAD * 2.0),
		max(1.0, BOTTOM_LOG_HEIGHT - LOG_PANEL_PAD * 2.0)
	)

	# Статус — отдельная полоса на всю ширину.
	_status_panel.position = Vector2(0.0, status_y)
	_status_panel.size = Vector2(width, STATUS_LINE_HEIGHT)
	_status_label.position = Vector2(MARGIN + STATUS_PANEL_PAD, 0.0)
	_status_label.size = Vector2(
		max(1.0, width - MARGIN * 2.0 - STATUS_PANEL_PAD * 2.0),
		STATUS_LINE_HEIGHT
	)

	if _cursor != null:
		_cursor.size = Vector2(_advance, _line_height)


func _view_size() -> Vector2:
	var view_size := size
	if view_size.x <= 1.0 or view_size.y <= 1.0:
		view_size = get_viewport_rect().size
	return view_size


## Сколько глифов влезает в область карты при текущем размере окна и шрифте.
## Считаем по внутренней области рамки, не дожидаясь layout дочернего Frame.
func _recompute_grid() -> void:
	if _frame_panel == null or _mono_font == null:
		return
	# Один "M" округляется до 10 px, реальный шаг RichTextLabel — дробный
	# (≈9.03). Меряем длинную строку и делим: иначе сетка/курсор уезжают.
	var advance_sample := "M".repeat(128)
	_advance = _mono_font.get_string_size(advance_sample, HORIZONTAL_ALIGNMENT_LEFT, -1,
		font_size).x / 128.0
	_line_height = _mono_font.get_height(font_size)
	if _advance <= 0.0 or _line_height <= 0.0:
		return
	var area := _frame_panel.size - Vector2(FRAME_CONTENT_MARGIN * 2.0, FRAME_CONTENT_MARGIN * 2.0)
	if area.x <= 0.0 or area.y <= 0.0:
		return
	# Один столбец про запас: RichTextLabel добавляет внутренние отступы и
	# перенос последнего символа строки ломает сетку.
	columns = clampi(int(floor(area.x / _advance)) - 1, MIN_COLUMNS, MAX_COLUMNS)
	rows = clampi(int(floor(area.y / _line_height)), MIN_ROWS, MAX_ROWS)
	if _cursor != null:
		_cursor.size = Vector2(_advance, _line_height)


## --- ввод ------------------------------------------------------------------

func _input(event: InputEvent) -> void:
	if not (event is InputEventKey):
		return
	var key := event as InputEventKey
	if key == null or not key.pressed or key.echo:
		return
	if key.keycode == KEY_F9:
		# До setup() (стартовый экран) F9 обрабатывает сам стартовый экран.
		if _sim != null or _host != null:
			_toggle_language()
		return
	if _sim == null or _host == null:
		return
	# Панели забирают только U/K/E/V/C/F/G/Y/M/N/T/O/J/L/P/I/?/H и Esc; когда
	# закрыты, остальное (WASD, стрелки, Space, +/-, [ ], S) уходит в match ниже.
	# M32-UI-05: L открывает правосудие, поэтому загрузка демо — Shift+L.
	if key.keycode == KEY_L and key.shift_pressed:
		if panels != null:
			panels.invalidate_caches()
		_host.load_demo()
		return
	if panels != null and panels.handle_key(key):
		return
	match key.keycode:
		KEY_D:
			_dig()
		KEY_1:
			_set_designation("dig")
		KEY_2:
			_set_designation("chop")
		KEY_3:
			_set_designation("build")
		KEY_4:
			_set_designation("remove")
		KEY_5:
			_set_designation("door")
		KEY_6:
			_set_designation("floor")
		KEY_7:
			_set_designation("stair")
		KEY_8:
			_set_designation("farm")
		KEY_0:
			_set_designation("")
		KEY_ESCAPE:
			_set_designation("")
		KEY_SPACE:
			_host.toggle_pause()
		KEY_EQUAL, KEY_KP_ADD:
			_host.change_speed(1)
		KEY_MINUS, KEY_KP_SUBTRACT:
			_host.change_speed(-1)
		KEY_S:
			_host.save_demo()
		KEY_F1:
			_resolve_colony_event(true)
		KEY_F2:
			_resolve_colony_event(false)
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


## Мышь приходит сюда, потому что все дочерние Control имеют MOUSE_FILTER_IGNORE.
func _gui_input(event: InputEvent) -> void:
	if event is InputEventMouseMotion:
		_update_menu_hover()
		if _panning:
			_update_pan(get_local_mouse_position())
		elif _selecting:
			_update_selection_from_mouse()
		_update_cursor()
		return
	if event is InputEventMouseButton:
		var mouse := event as InputEventMouseButton
		match mouse.button_index:
			MOUSE_BUTTON_WHEEL_UP:
				if mouse.pressed:
					if mouse.ctrl_pressed or mouse.shift_pressed:
						_set_map_font_size(font_size + 1)
					elif panels != null and panels.scroll_panel(-PANEL_WHEEL_LINES):
						if _host != null:
							_host.request_frame()
				return
			MOUSE_BUTTON_WHEEL_DOWN:
				if mouse.pressed:
					if mouse.ctrl_pressed or mouse.shift_pressed:
						_set_map_font_size(font_size - 1)
					elif panels != null and panels.scroll_panel(PANEL_WHEEL_LINES):
						if _host != null:
							_host.request_frame()
				return
			MOUSE_BUTTON_MIDDLE, MOUSE_BUTTON_RIGHT:
				if mouse.pressed:
					_begin_pan(mouse.button_index)
				else:
					_end_pan(mouse.button_index)
				return
			MOUSE_BUTTON_LEFT:
				if _panning:
					return
				_update_menu_hover()
				if mouse.pressed:
					if panels != null and panels.handle_click(get_global_mouse_position()):
						if _host != null:
							_host.request_frame()
						return
					var pressed_action := _menu_action_at_mouse()
					if pressed_action != "" and not _selecting:
						_menu_pressed_action = pressed_action
						return
					_menu_pressed_action = ""
					_begin_left_click()
				else:
					if _menu_pressed_action != "":
						var released_action := _menu_action_at_mouse()
						if released_action == _menu_pressed_action:
							_activate_menu(released_action)
						_menu_pressed_action = ""
						return
					_finish_left_click()
				return


## Ctrl/Shift + колесо: размер шрифта карты 11..22 с шагом 1. После смены
## пересчитываем сетку, курсор и рамку выделения, не давая им «уехать».
func _set_map_font_size(next_size: int) -> void:
	var clamped := clampi(next_size, FONT_SIZE_MIN, FONT_SIZE_MAX)
	if clamped == font_size:
		return
	font_size = clamped
	if _frame_label != null:
		_frame_label.add_theme_font_size_override("normal_font_size", font_size)
	_recompute_grid()
	if _selecting:
		_update_selection_from_mouse()
	_update_cursor()
	_update_selection_overlay()
	if _host != null:
		_host.request_frame()


## --- панорама средней/правой кнопкой ---------------------------------------

func _begin_pan(button: int) -> void:
	if _sim == null or _host == null:
		return
	_panning = true
	_pan_button = button
	_pan_last = get_local_mouse_position()
	_pan_accum = Vector2.ZERO
	# ЛКМ-драг назначения не должен продолжаться во время панорамы.
	_cancel_selection()


func _end_pan(button: int) -> void:
	if not _panning or button != _pan_button:
		return
	_panning = false
	_pan_button = -1
	_pan_accum = Vector2.ZERO


## Драг карты: мышь тянет содержимое, камера идёт в обратную сторону.
## Переводим накопленный пиксельный сдвиг в шаги по тайлам через advance.
func _update_pan(local: Vector2) -> void:
	if not _panning or _sim == null:
		return
	if _advance <= 0.0 or _line_height <= 0.0:
		_pan_last = local
		return
	_pan_accum += local - _pan_last
	_pan_last = local
	var step_x := int(_pan_accum.x / _advance)
	var step_y := int(_pan_accum.y / _line_height)
	if step_x == 0 and step_y == 0:
		return
	_pan_accum -= Vector2(float(step_x) * _advance, float(step_y) * _line_height)
	_sim.move_camera(-step_x, -step_y)
	var fresh: Variant = _sim.get_status()
	if fresh is Dictionary:
		_status = fresh
	if _host != null:
		_host.request_frame()


func _dig() -> void:
	var status: Dictionary = _sim.get_status()
	var dug: bool = _sim.dig(int(status["camera_x"]), int(status["camera_y"]), slice_z)
	if not dug:
		print("[demo] dig at z=%d: nothing to dig" % slice_z)
	_host.request_frame()


## F1/F2: принять/отказать петицию. Метод появляется в M13-INT-01, поэтому
## до его мержа клавиши безопасно игнорируются (has_method).
func _resolve_colony_event(accept: bool) -> void:
	if _sim == null:
		return
	if _sim.has_method("resolve_colony_event"):
		_sim.resolve_colony_event(accept)
	var fresh: Variant = _sim.get_status()
	if fresh is Dictionary:
		_status = fresh
		_refresh_right_menu()
		_refresh_bottom_log()
		_refresh_top_bar()
	if _host != null:
		_host.request_frame()


func _dig_at_cursor() -> void:
	if _sim == null or _host == null:
		return
	_update_cursor()
	if not _hover_valid:
		return
	_sim.dig(_hover_x, _hover_y, slice_z)
	_host.request_frame()


## --- назначения мышью ------------------------------------------------------

func _begin_left_click() -> void:
	if _sim == null or _host == null or _panning:
		return
	_update_cursor()
	if not _hover_valid:
		return
	if designation_mode == "":
		# Режим выключен: сохраняем прежнее поведение — клик копает тайл.
		_dig_at_cursor()
		return
	if _selecting:
		return
	_selecting = true
	_select_kind = designation_mode
	_select_start_col = _hover_col
	_select_start_row = _hover_row
	_select_cur_col = _hover_col
	_select_cur_row = _hover_row
	_update_selection_overlay()


func _finish_left_click() -> void:
	if not _selecting:
		return
	var kind := _select_kind
	_selecting = false
	var x0 := _world_x(_select_start_col)
	var y0 := _world_y(_select_start_row)
	var x1 := _world_x(_select_cur_col)
	var y1 := _world_y(_select_cur_row)
	var x_min := mini(x0, x1)
	var x_max := maxi(x0, x1)
	var y_min := mini(y0, y1)
	var y_max := maxi(y0, y1)
	_select_kind = ""
	_update_selection_overlay()
	if kind != "":
		_designate_rect(x_min, y_min, x_max, y_max, kind)
	if _host != null:
		_host.request_frame()
	_refresh_status_from_sim()


func _update_selection_from_mouse() -> void:
	if _frame_label == null or _advance <= 0.0 or _line_height <= 0.0:
		return
	if columns <= 0 or rows <= 0:
		return
	var local: Vector2 = _frame_label.get_local_mouse_position()
	_select_cur_col = clampi(int(floor(local.x / _advance)), 0, columns - 1)
	_select_cur_row = clampi(int(floor(local.y / _line_height)), 0, rows - 1)
	_update_selection_overlay()


func _update_selection_overlay() -> void:
	if _selection_overlay == null:
		return
	# Рамка должна совпадать с реальным origin текста Frame (дробный advance,
	# content margin рамки), а не с приблизительным rect панели.
	if _frame_label != null:
		_selection_overlay.position = _frame_label.get_global_rect().position - get_global_rect().position
		_selection_overlay.size = _frame_label.size
	if not _selecting:
		_selection_overlay.rect_px = Rect2()
		_selection_overlay.queue_redraw()
		return
	var col0 := mini(_select_start_col, _select_cur_col)
	var col1 := maxi(_select_start_col, _select_cur_col)
	var row0 := mini(_select_start_row, _select_cur_row)
	var row1 := maxi(_select_start_row, _select_cur_row)
	var pos := Vector2(float(col0) * _advance, float(row0) * _line_height)
	var area := Vector2(
		float(col1 - col0 + 1) * _advance,
		float(row1 - row0 + 1) * _line_height
	)
	# Не даём рамке вылезти за область карты (дробный advance/округления).
	area.x = minf(area.x, maxf(0.0, _selection_overlay.size.x - pos.x))
	area.y = minf(area.y, maxf(0.0, _selection_overlay.size.y - pos.y))
	_selection_overlay.rect_px = Rect2(pos, area)
	_selection_overlay.line_color = _designation_color(_select_kind)
	_selection_overlay.queue_redraw()


func _world_x(col: int) -> int:
	return _stat_int("camera_x", 0) + col - columns / 2


func _world_y(row: int) -> int:
	return _stat_int("camera_y", 0) + row - rows / 2


## designate_rect(x0,y0,x1,y1,z,kind): kind — int 0..3 (DesignationKind).
func _designate_rect(x0: int, y0: int, x1: int, y1: int, kind: String) -> void:
	if _sim == null or not _sim.has_method("designate_rect"):
		return
	_sim.designate_rect(x0, y0, x1, y1, slice_z, _designation_index(kind))


## C++ DesignationKind: Dig=0, Chop=1, Build=2, Remove=3, Door=4, Floor=5,
## Stair=6 (C++ kDesignationRamp; в UI подпись «лестница»), Farm=7.
func _designation_index(kind: String) -> int:
	match kind:
		"dig":
			return 0
		"chop":
			return 1
		"build":
			return 2
		"remove":
			return 3
		"door":
			return 4
		"floor":
			return 5
		"stair":
			return 6
		"farm":
			return 7
	return 0


func _refresh_status_from_sim() -> void:
	if _sim == null:
		return
	var fresh: Variant = _sim.get_status()
	if fresh is Dictionary:
		_status = fresh
		_refresh_right_menu()
		_refresh_bottom_log()
		_refresh_top_bar()


func _shift_slice(step: int) -> void:
	slice_z = max(0, slice_z + step)
	_cursor_cleared = true
	_set_sim_cursor()
	if _host != null:
		_host.request_frame()


## Сдвиг камеры стрелками. После сдвига координаты под курсором меняются,
## поэтому статус перечитывается один раз на нажатие.
func _pan(dx: int, dy: int) -> void:
	_sim.move_camera(dx, dy)
	var fresh: Variant = _sim.get_status()
	if fresh is Dictionary:
		_status = fresh
	_update_cursor()
	if _host != null:
		_host.request_frame()


## --- курсор ----------------------------------------------------------------

func _update_cursor() -> void:
	if _frame_label == null or _advance <= 0.0 or _line_height <= 0.0:
		_hide_cursor()
		return
	var local: Vector2 = _frame_label.get_local_mouse_position()
	var col: int = int(floor(local.x / _advance))
	var row: int = int(floor(local.y / _line_height))
	if col < 0 or row < 0 or col >= columns or row >= rows:
		_hide_cursor()
		return
	_hover_col = col
	_hover_row = row
	var cam_x := _stat_int("camera_x", 0)
	var cam_y := _stat_int("camera_y", 0)
	_hover_x = cam_x + col - columns / 2
	_hover_y = cam_y + row - rows / 2
	_hover_valid = true

	var origin: Vector2 = _frame_label.get_global_rect().position - get_global_rect().position
	_cursor.position = origin + Vector2(float(col) * _advance, float(row) * _line_height)
	_cursor.size = Vector2(_advance, _line_height)
	_cursor.visible = true
	_set_sim_cursor()
	if _host != null:
		_host.request_frame()


func _set_sim_cursor() -> void:
	if _sim == null or not _hover_valid:
		return
	if not _cursor_cleared and _hover_x == _last_sim_x and _hover_y == _last_sim_y and slice_z == _last_sim_z:
		return
	if _sim.has_method("set_cursor"):
		_sim.set_cursor(_hover_x, _hover_y, slice_z)
	_last_sim_x = _hover_x
	_last_sim_y = _hover_y
	_last_sim_z = slice_z
	_cursor_cleared = false


func _hide_cursor() -> void:
	_hover_valid = false
	_hover_col = -1
	_hover_row = -1
	if _cursor != null:
		_cursor.visible = false
	if not _cursor_cleared:
		if _sim != null and _sim.has_method("clear_cursor"):
			_sim.clear_cursor()
		_cursor_cleared = true
		if _host != null:
			_host.request_frame()


## --- локаль и F9 (M47-UI-HUD-01) ------------------------------------------

func _current_language() -> String:
	if _status.has("language") and _status["language"] != null:
		var from_status := str(_status["language"]).to_lower()
		if from_status != "":
			return from_status
	if _sim != null and _sim.has_method("get_language"):
		var raw: Variant = _sim.call("get_language")
		if raw != null:
			var from_sim := str(raw).to_lower()
			if from_sim != "":
				return from_sim
	return ""


func _sync_language() -> void:
	var lang := _current_language()
	if lang == _ui_language:
		return
	_ui_language = lang
	_tr_cache.clear()
	_last_top = ""
	_last_menu = ""
	_last_log = ""
	_last_hud = ""


## Перевод ключа через ui_text() текущего языка с кэшем на кадр/язык.
## Нет метода или ключа — возвращается сам ключ (как LocaleTable::tr).
func _t(key: String) -> String:
	if _tr_cache.has(key):
		return str(_tr_cache[key])
	var text := key
	if _sim != null and _sim.has_method("ui_text"):
		var raw: Variant = _sim.call("ui_text", key)
		if raw != null:
			var value := str(raw)
			if value != "":
				text = value
	_tr_cache[key] = text
	return text


## _t(key) с подстановкой {name} из args (LocaleTable::format-совместимо).
func _tf(key: String, args: Dictionary) -> String:
	var text := _t(key)
	for arg_name in args.keys():
		text = text.replace("{" + str(arg_name) + "}", str(args[arg_name]))
	return text


## F9: ru↔en за один кадр. Основной путь — _host.toggle_language(), иначе
## сами зовём _sim.set_language() и сразу перерисовываем chrome.
func _toggle_language() -> void:
	if _host != null and _host.has_method("toggle_language"):
		_host.call("toggle_language")
	elif _sim != null and _sim.has_method("set_language"):
		var current := _current_language()
		var next := "en" if current != "en" else "ru"
		_sim.call("set_language", next)
	_refresh_after_language_toggle()


func _refresh_after_language_toggle() -> void:
	# Свежий статус даёт новый language и обновлённые поля без перезапуска;
	# состояние мира при этом не трогаем.
	if _sim != null and _sim.has_method("get_status"):
		var fresh: Variant = _sim.call("get_status")
		if fresh is Dictionary:
			_status = fresh
	_tr_cache.clear()
	_ui_language = _current_language()
	_last_top = ""
	_last_menu = ""
	_last_log = ""
	_last_hud = ""
	if panels != null:
		if panels.has_method("invalidate_caches"):
			panels.invalidate_caches()
		if not _status.is_empty():
			panels.update_status(_status)
	_refresh_title()
	_refresh_top_bar()
	_refresh_right_menu()
	_refresh_bottom_log()
	_refresh_hud()
	if _host != null and _host.has_method("request_frame"):
		_host.request_frame()


## --- HUD-строка под картой (M47-UI-HUD-01) --------------------------------

## Замечает рост goal_notice_seq и включает баннер на 8 с. Первый статус и
## сброс счётчика (load/новая партия) баннер не проигрывают.
func _update_goal_notice() -> void:
	var seq := _stat_int("goal_notice_seq", 0)
	var done := _stat_array("goal_done")
	if not _goal_notice_initialized:
		_goal_notice_initialized = true
		_last_goal_notice_seq = seq
		_prev_goal_done = done.duplicate()
		return
	if seq > _last_goal_notice_seq:
		var newly_key := _newly_done_goal_key(done)
		if newly_key != "":
			_goal_notice_key = newly_key
			_goal_notice_until_ms = Time.get_ticks_msec() + GOAL_NOTICE_MS
		_prev_goal_done = done.duplicate()
	elif seq < _last_goal_notice_seq:
		_goal_notice_until_ms = 0
		_goal_notice_key = ""
		_prev_goal_done = done.duplicate()
	elif done != _prev_goal_done:
		# load с тем же seq=0: запоминаем флаги без баннера.
		_prev_goal_done = done.duplicate()
	_last_goal_notice_seq = seq


func _newly_done_goal_key(done: Array) -> String:
	var keys := _stat_array("goal_keys")
	var count := mini(keys.size(), done.size())
	for i in count:
		if not _array_bool(done, i):
			continue
		if i < _prev_goal_done.size() and _array_bool(_prev_goal_done, i):
			continue
		return str(keys[i])
	return ""


func _goal_title(prefix: String, key: String) -> String:
	if key == "":
		return ""
	return _t("%s.%s.title" % [prefix, key])


func _hud_step_text(prefix: String, key: String) -> String:
	if key == "":
		return ""
	var title := _t("%s.%s.title" % [prefix, key])
	var hint_key := "%s.%s.hint" % [prefix, key]
	var hint := _t(hint_key)
	if hint == hint_key:
		hint = ""
	if hint == "":
		return title
	return title + " · " + hint


func _goal_progress_value(progress: Array, target: Array, index: int) -> Vector2i:
	var t := _array_int(target, index)
	var p := _array_int(progress, index)
	if t > 0 and p > t:
		p = t
	return Vector2i(p, t)


func _host_paused() -> bool:
	if _host == null:
		return false
	var value: Variant = _host.get("paused")
	if value == null:
		return false
	var kind := typeof(value)
	if kind == TYPE_BOOL:
		return bool(value)
	if kind == TYPE_INT or kind == TYPE_FLOAT:
		return int(value) != 0
	return false


## Основной текст HUD по текущему состоянию мира: обучение → основная цель →
## дальняя веха → «все цели выполнены». Только отображение, состояние — в C++.
func _hud_line() -> String:
	var tut_enabled := _stat_bool("tutorial_enabled", false)
	var tut_step := _stat_int("tutorial_step", -1)
	if tut_enabled and tut_step >= 0:
		var tkeys := _stat_array("tutorial_keys")
		var total := tkeys.size()
		if total <= 0:
			total = 7
		var key := ""
		if tkeys.size() > 0:
			key = str(tkeys[clampi(tut_step, 0, tkeys.size() - 1)])
		var body := _hud_step_text("tutorial", key)
		var line := _tf("hud.tutorial_step", {
			"index": tut_step + 1,
			"total": total,
			"title": body,
		})
		if tut_step == 0 and _host_paused():
			line += " · " + _t("hud.paused_hint")
		return line
	var keys := _stat_array("goal_keys")
	if keys.is_empty():
		return ""
	var done := _stat_array("goal_done")
	var progress := _stat_array("goal_progress")
	var target := _stat_array("goal_target")
	var total_goals := keys.size()
	var core := clampi(_stat_int("goal_core_count", 10), 0, total_goals)
	if core <= 0:
		core = mini(10, total_goals)
	var current := -1
	for i in core:
		if not _array_bool(done, i):
			current = i
			break
	if current >= 0:
		var p := _goal_progress_value(progress, target, current)
		return _tf("hud.goal", {
			"index": current + 1,
			"total": core,
			"title": _goal_title("goal", str(keys[current])),
			"progress": p.x,
			"target": p.y,
		})
	var distant := -1
	for i in range(core, total_goals):
		if not _array_bool(done, i):
			distant = i
			break
	if distant >= 0:
		var dp := _goal_progress_value(progress, target, distant)
		return _tf("hud.goal_distant", {
			"title": _goal_title("goal", str(keys[distant])),
			"progress": dp.x,
			"target": dp.y,
		})
	return _t("hud.goal_all_done")


func _refresh_hud() -> void:
	if _hud_label == null:
		return
	var now := Time.get_ticks_msec()
	var banner := _goal_notice_key != "" and now < _goal_notice_until_ms
	var text := ""
	if banner:
		text = _tf("hud.goal_done", {"title": _goal_title("goal", _goal_notice_key)})
	else:
		text = _hud_line()
	if text != _last_hud:
		_last_hud = text
		_hud_label.text = text
	if banner != _hud_banner_shown:
		_hud_banner_shown = banner
		_hud_label.add_theme_color_override(
			"font_color",
			Color(1.0, 1.0, 0.333) if banner else Color(0.65, 0.9, 0.75)
		)


## --- верхняя строка --------------------------------------------------------

func _refresh_title() -> void:
	if _title_label == null:
		return
	var title := _t("ui.topbar.title")
	if _title_label.text != title:
		_title_label.text = title


func _refresh_top_bar() -> void:
	if _top_right == null:
		return
	_refresh_title()
	var date_part := _date_text if _date_text != "" else "—"
	var report := _tf("ui.topbar.report", {"count": _report_count})
	var line1 := "[color=#%s]%s[/color]   [color=#%s]%s[/color]" % [
		DF_LCYAN, _bbcode_escape(date_part), DF_YELLOW, _bbcode_escape(report),
	]
	var line2 := _weather_line()
	var text := "[right]%s[/right]\n[right]%s[/right]" % [line1, line2]
	if text != _last_top:
		_last_top = text
		_top_right.text = text


## Вторая строка TopBar: погода · сезон · температура · ветер · осадки.
## Ключи M13-INT-01 необязательны: до их появления строка деградирует в «—».
func _weather_line() -> String:
	var weather := _weather_name(_stat_str("weather", ""))
	var season := _season_name()
	var temp := "—"
	if _status.has("weather_temp_dk") and _status["weather_temp_dk"] != null:
		var dk := _stat_float("weather_temp_dk", 0.0)
		temp = "%.1f°C" % (dk / 10.0 - 273.15)
	var wind := _t("ui.topbar.wind") + " —"
	if (_status.has("weather_wind_x") and _status.has("weather_wind_y")
			and _status["weather_wind_x"] != null and _status["weather_wind_y"] != null):
		wind = "%s %.0f/%.0f" % [
			_t("ui.topbar.wind"),
			_stat_float("weather_wind_x", 0.0), _stat_float("weather_wind_y", 0.0),
		]
	var precip := ""
	if _status.has("weather_precip") and _status["weather_precip"] != null:
		# В C++ WeatherState.precipitation — доля 0..1; в UI показываем %.
		precip = " · %d%%" % int(round(_stat_float("weather_precip", 0.0) * 100.0))
	return "[color=#%s]%s[/color] · [color=#%s]%s[/color] · [color=#%s]%s[/color] · [color=#%s]%s%s[/color]" % [
		DF_LCYAN, _bbcode_escape(weather), DF_YELLOW, season, DF_WHITE, temp,
		DF_GRAY, wind, precip,
	]


## weather: clear/cloudy/rain/storm/snow → подпись из локали.
func _weather_name(raw: String) -> String:
	var names := ["clear", "cloudy", "rain", "storm", "snow"]
	var lowered := raw.to_lower()
	if lowered == "unknown" or lowered == "":
		return "—"
	if names.has(lowered):
		return _t("weather." + lowered)
	if raw.is_valid_int():
		var index := int(raw)
		if index >= 0 and index < names.size():
			return _t("weather." + str(names[index]))
	return raw


## season: 0..3 (или строка spring/summer/...); при отсутствии — по месяцу.
func _season_name() -> String:
	var seasons := ["spring", "summer", "autumn", "winter"]
	if _status.has("season") and _status["season"] != null:
		var value: Variant = _status["season"]
		var kind := typeof(value)
		if kind == TYPE_STRING or kind == TYPE_STRING_NAME:
			var raw := String(value).to_lower()
			if raw == "fall":
				raw = "autumn"
			if seasons.has(raw):
				return _t("weather.season." + raw)
			if raw.is_valid_int():
				return _t("weather.season." + str(seasons[clampi(int(raw), 0, 3)]))
		if kind == TYPE_INT or kind == TYPE_FLOAT or kind == TYPE_BOOL:
			return _t("weather.season." + str(seasons[clampi(int(value), 0, 3)]))
	var month := _stat_int("month", 1)
	return _t("weather.season." + str(seasons[clampi(int(floor(float(month - 1) / 3.0)), 0, 3)]))


## --- правое меню -----------------------------------------------------------

func _refresh_right_menu() -> void:
	if _right_menu == null:
		return
	var population := _stat_int("sc_population", _stat_int("sc_residents", 0))
	var food := _stat_int("sc_food", 0)
	var water := _stat_int("sc_water", 0)
	var served := _stat_int("sc_power_served", 0)
	var demand := _stat_int("sc_power_demand", 0)
	var designations := _stat_int("sc_designations", 0)
	var world_z := maxi(1, _stat_int("world_z", 1))
	var raiders := _stat_int("sc_raiders", 0)
	var season := _season_name()
	var energy_color := DF_WHITE
	if demand > 0 and served < demand:
		energy_color = DF_LRED

	var lines := PackedStringArray()
	var click_rows: Dictionary = {}
	var row_widths: Dictionary = {}
	lines.append("[color=#%s]%s[/color]" % [DF_LCYAN, _t("ui.menu.title")])
	lines.append("[color=#%s]────────────────────────────[/color]" % DF_DGRAY)
	# Открытая панель видна в заголовке строки ПАНЕЛИ (высота меню не растёт):
	# игрок не забудет, куда ушёл, пока смотрит на карту (M46-UI-01).
	var panels_heading := "[color=#%s]%s[/color]" % [DF_YELLOW, _t("ui.menu.panels")]
	if panels != null:
		var open_title := str(panels.active_title())
		if open_title != "":
			panels_heading += " [color=#%s]%s[/color]" % [
				DF_LCYAN, _tf("ui.menu.open_panel", {"title": open_title}),
			]
	lines.append(panels_heading)
	click_rows[lines.size()] = ["panel:residents", "panel:jobs"]
	lines.append(_menu_line("U", _t("ui.menu.residents"), "K", _t("ui.menu.jobs")))
	click_rows[lines.size()] = ["panel:power", "panel:health"]
	lines.append(_menu_line("E", _t("ui.menu.power"), "V", _t("ui.menu.health")))
	click_rows[lines.size()] = ["panel:chronicle", "panel:production"]
	lines.append(_menu_line("C", _t("ui.menu.chronicle"), "F", _t("ui.menu.production")))
	click_rows[lines.size()] = ["panel:colony", "panel:legends"]
	lines.append(_menu_line("G", _t("ui.menu.colony"), "Y", _t("ui.menu.legends")))
	click_rows[lines.size()] = ["panel:minimap", "panel:journal"]
	lines.append(_menu_line("M", _t("ui.menu.minimap"), "N", _t("ui.menu.journal")))
	click_rows[lines.size()] = ["panel:trade", "panel:help"]
	lines.append(_menu_line("T", _t("ui.menu.trade"), "?", _t("ui.menu.help")))
	click_rows[lines.size()] = ["panel:household", "panel:milestones"]
	lines.append(_menu_line("J", _t("ui.menu.household"), "O", _t("ui.menu.milestones")))
	click_rows[lines.size()] = ["panel:justice", "panel:animals", "panel:culture"]
	row_widths[lines.size()] = MENU_NARROW_COL_WIDTH
	lines.append(_menu_line3(
		"L", _t("ui.menu.justice"), "P", _t("ui.menu.animals"), "I", _t("ui.menu.culture")
	))
	lines.append("[color=#%s]────────────────────────────[/color]" % DF_DGRAY)
	lines.append("[color=#%s]%s[/color]" % [DF_YELLOW, _t("ui.menu.control")])
	click_rows[lines.size()] = ["pause", "speed_up"]
	lines.append(_menu_line("Space", _t("ui.menu.pause"), "+", _t("ui.menu.speed")))
	click_rows[lines.size()] = ["speed_down"]
	lines.append(_menu_line("-", _t("ui.menu.speed"), "", ""))
	click_rows[lines.size()] = ["save", "load"]
	lines.append(_menu_line("S", _t("ui.menu.save"), "Shift+L", _t("ui.menu.load")))
	click_rows[lines.size()] = ["z_down", "z_up"]
	lines.append(_menu_line("[lb]", _t("ui.menu.z_down"), "[rb]", _t("ui.menu.z_up")))
	# Q стоит второй колонкой в строке рейда: панель разговора не добавляет
	# строку и не увеличивает высоту правого меню (M35-UI-01).
	click_rows[lines.size()] = ["raid", "panel:dialogue"]
	lines.append(_menu_line("R", _t("ui.menu.raid"), "Q", _t("ui.menu.dialogue")))
	lines.append("[color=#%s]%s[/color]" % [DF_YELLOW, _t("ui.menu.orders")])
	click_rows[lines.size()] = ["design:dig", "design:chop"]
	lines.append(_menu_line("1", _t("ui.menu.order.dig"), "2", _t("ui.menu.order.chop")))
	click_rows[lines.size()] = ["design:build", "design:remove"]
	lines.append(_menu_line("3", _t("ui.menu.order.build"), "4", _t("ui.menu.order.remove")))
	click_rows[lines.size()] = ["design:door", "design:floor"]
	lines.append(_menu_line("5", _t("ui.menu.order.door"), "6", _t("ui.menu.order.floor")))
	click_rows[lines.size()] = ["design:stair", "design:farm"]
	lines.append(_menu_line("7", _t("ui.menu.order.stair"), "8", _t("ui.menu.order.farm")))
	click_rows[lines.size()] = ["design:off"]
	lines.append(_menu_line("0/Esc", _t("ui.menu.order.off"), "", ""))
	lines.append("[color=#%s]%s[/color] [color=#%s]%s[/color] [color=#%s]%s[/color]" % [
		DF_GRAY, _t("ui.menu.mode"),
		_designation_hex(designation_mode), _designation_name(designation_mode),
		DF_DGRAY, _t("ui.menu.wall_cost"),
	])
	lines.append("[color=#%s]────────────────────────────[/color]" % DF_DGRAY)
	lines.append("[color=#%s]%s[/color]" % [DF_YELLOW, _t("ui.menu.state")])
	lines.append(_kv_line(_t("ui.menu.population"), str(population), DF_WHITE))
	lines.append("[color=#%s]%s[/color] [color=#%s]%s[/color] · [color=#%s]%s[/color] [color=#%s]%s[/color] · [color=#%s]%s[/color] [color=#%s]%s[/color]" % [
		DF_GRAY, _t("ui.menu.families"), DF_WHITE, _stat_count("sc_families"),
		DF_GRAY, _t("ui.menu.children"), DF_WHITE, _stat_count("sc_children"),
		DF_GRAY, _t("ui.menu.births"), DF_WHITE, _stat_count("sc_births"),
	])
	lines.append(_kv_line(_t("ui.menu.food"), str(food), _stock_color(food)))
	lines.append(_kv_line(_t("ui.menu.water"), str(water), _stock_color(water)))
	lines.append(_kv_line(_t("ui.menu.energy"), "%d/%d W" % [served, demand], energy_color))
	lines.append(_kv_line(_t("ui.menu.stone"), _stat_count("sc_stone"), DF_WHITE))
	lines.append(_kv_line(_t("ui.menu.wood"), _stat_count("sc_wood"), DF_WHITE))
	lines.append(_kv_line(_t("ui.menu.bars"), _stat_count("sc_stock_bars"), DF_WHITE))
	lines.append(_kv_line(_t("ui.menu.designations"), str(designations), DF_WHITE))
	lines.append("[color=#%s]%s[/color] [color=#%s]%s[/color] · [color=#%s]%s[/color] [color=#%s]%s[/color] · [color=#%s]%s[/color] [color=#%s]%s[/color]" % [
		DF_GRAY, _t("ui.menu.eating"), DF_WHITE, _stat_count("sc_eating"),
		DF_GRAY, _t("ui.menu.graves"), DF_WHITE, _stat_count("sc_graves"),
		DF_GRAY, _t("ui.menu.farms"), DF_WHITE, _stat_count("sc_farms"),
	])
	lines.append(_kv_line(_t("ui.menu.season"), season, DF_LCYAN))
	if raiders > 0:
		lines.append(_kv_line(_t("ui.menu.raiders"), str(raiders), DF_LRED))
	var alerts := _menu_alert_parts()
	if alerts != "":
		lines.append("[color=#%s]! %s[/color]" % [DF_LRED, alerts])
	lines.append("[color=#%s]────────────────────────────[/color]" % DF_DGRAY)
	lines.append("[color=#%s]%s[/color]" % [DF_YELLOW, _t("ui.menu.event")])
	if _event_pending():
		var event_text := _stat_str("event_text", "—")
		lines.append("[color=#%s]%s[/color]" % [
			DF_WHITE, _bbcode_escape(_clip(event_text, EVENT_TEXT_MAX_CHARS)),
		])
		var details := PackedStringArray()
		var people := _event_people()
		if people > 0:
			details.append(_tf("ui.menu.event_people", {"count": people}))
		var importance := _event_importance()
		if importance > 0:
			details.append(_tf("ui.menu.event_importance", {"count": importance}))
		if not details.is_empty():
			lines.append("[color=#%s]%s[/color]" % [DF_GRAY, " · ".join(details)])
		click_rows[lines.size()] = ["event_accept", "event_decline"]
		lines.append(_menu_line("F1", _t("ui.menu.accept"), "F2", _t("ui.menu.decline")))
	else:
		lines.append("[color=#%s]%s[/color]" % [DF_DGRAY, _t("ui.menu.no_events")])
	lines.append("[color=#%s]────────────────────────────[/color]" % DF_DGRAY)
	lines.append("[color=#%s]z[/color] [color=#%s]%d/%d[/color] · [color=#%s]%s[/color] [color=#%s]%d[/color]" % [
		DF_LCYAN, DF_WHITE, slice_z, world_z, DF_LCYAN, _t("ui.menu.pop"), DF_WHITE, population,
	])
	_menu_click_rows = click_rows
	_menu_row_widths = row_widths
	var text := "\n".join(lines)
	if text != _last_menu:
		_last_menu = text
		_right_menu.text = text
	_update_menu_hover()


## Одна колонка меню: hotkey light green, подпись white, добивка пробелами
## до фиксированной ширины (шрифт моноширинный).
func _menu_cell(key: String, label: String, width: int) -> String:
	var plain := key + " " + label
	var padded := _pad_text(plain, width)
	var spaces := padded.substr(plain.length())
	return "[color=#%s]%s[/color] [color=#%s]%s[/color]%s" % [
		DF_LGREEN, key, DF_WHITE, label, spaces,
	]


func _menu_line(key_left: String, label_left: String, key_right: String, label_right: String) -> String:
	var left := _menu_cell(key_left, label_left, MENU_COL_WIDTH)
	if key_right == "":
		return left
	return left + _menu_cell(key_right, label_right, MENU_COL_WIDTH)


## Строка из трёх узких ячеек (L/P/I): экономит одну строку высоты меню.
func _menu_line3(key1: String, label1: String, key2: String, label2: String,
		key3: String, label3: String) -> String:
	return _menu_cell(key1, label1, MENU_NARROW_COL_WIDTH) \
		+ _menu_cell(key2, label2, MENU_NARROW_COL_WIDTH) \
		+ _menu_cell(key3, label3, MENU_NARROW_COL_WIDTH)


## --- клики по правому меню -------------------------------------------------

func _menu_line_at_mouse() -> int:
	if _right_menu == null or _menu_line_height <= 0.0:
		return -1
	var local: Vector2 = _right_menu.get_local_mouse_position()
	if local.x < 0.0 or local.y < 0.0 or local.x >= _right_menu.size.x or local.y >= _right_menu.size.y:
		return -1
	return int(floor(local.y / _menu_line_height))


func _menu_action_at_mouse() -> String:
	var line := _menu_line_at_mouse()
	if line < 0 or not _menu_click_rows.has(line):
		return ""
	var actions_value: Variant = _menu_click_rows[line]
	if not (actions_value is Array):
		return ""
	var actions: Array = actions_value
	if actions.is_empty():
		return ""
	if actions.size() == 1:
		return str(actions[0])
	# Строки с нестандартной шириной ячейки (L/P/I) делятся по своей ширине;
	# для обычных двух колонок результат прежний.
	var width := MENU_COL_WIDTH
	if _menu_row_widths.has(line):
		width = int(_menu_row_widths[line])
	var local: Vector2 = _right_menu.get_local_mouse_position()
	var column := 0
	if width > 0 and _menu_advance > 0.0:
		column = int(floor(local.x / (float(width) * _menu_advance)))
	return str(actions[clampi(column, 0, actions.size() - 1)])


func _update_menu_hover() -> void:
	if _menu_hover_rect == null or _right_menu == null:
		return
	if _selecting or _panning:
		_menu_hover_rect.visible = false
		return
	var line := _menu_line_at_mouse()
	if line < 0 or not _menu_click_rows.has(line):
		_menu_hover_rect.visible = false
		return
	_menu_hover_rect.position = _right_menu.position + Vector2(
		0.0, float(line) * _menu_line_height
	)
	_menu_hover_rect.size = Vector2(_right_menu.size.x, _menu_line_height)
	_menu_hover_rect.visible = true


func _activate_menu(action: String) -> void:
	if action.begins_with("panel:"):
		if panels != null:
			panels.toggle(action.substr(6))
		return
	if action.begins_with("design:"):
		var kind := action.substr(7)
		_set_designation("" if kind == "off" else kind)
		return
	match action:
		"pause":
			if _host != null:
				_host.toggle_pause()
		"speed_up":
			if _host != null:
				_host.change_speed(1)
		"speed_down":
			if _host != null:
				_host.change_speed(-1)
		"save":
			if _host != null:
				_host.save_demo()
		"load":
			if _host != null:
				if panels != null:
					panels.invalidate_caches()
				_host.load_demo()
		"z_down":
			_shift_slice(-1)
		"z_up":
			_shift_slice(1)
		"raid":
			if _sim != null:
				_sim.toggle_raid()
			if _host != null:
				_host.request_frame()
		"event_accept":
			_resolve_colony_event(true)
		"event_decline":
			_resolve_colony_event(false)


func _kv_line(label: String, value: String, value_color: String) -> String:
	return "[color=#%s]%s[/color] [color=#%s]%s[/color]" % [
		DF_GRAY, _pad_text(label, 12), value_color, value,
	]


## --- нижний лог ------------------------------------------------------------

func _refresh_bottom_log() -> void:
	if _bottom_log == null:
		return
	var io_text := _stat_str("io", "—")
	var io_color := DF_GRAY
	var lower := io_text.to_lower()
	if lower.find("fail") != -1 or lower.find("error") != -1 or lower.find("out of bounds") != -1:
		io_color = DF_LRED
	var lines := PackedStringArray()
	lines.append("[color=#%s]io[/color] [color=#%s]%s[/color]" % [
		DF_YELLOW, io_color, _bbcode_escape(_clip(io_text, BOTTOM_MAX_CHARS)),
	])
	var event_line := _last_event_log()
	if event_line != "":
		lines.append("[color=#%s]%s[/color] [color=#%s]%s[/color]" % [
			DF_YELLOW, _t("ui.log.event"), DF_WHITE,
			_bbcode_escape(_clip(event_line, BOTTOM_MAX_CHARS - 10)),
		])
	else:
		var alerts := _alert_parts()
		if alerts != "":
			lines.append("[color=#%s]! %s[/color]" % [
				DF_LRED, _bbcode_escape(_clip(alerts, BOTTOM_MAX_CHARS)),
			])
		else:
			lines.append(_recent_line("history_recent", _t("ui.log.chronicle"), DF_CYAN))
	lines.append(_recent_line("legend_recent", _t("ui.log.legends"), DF_YELLOW))
	var text := "\n".join(lines)
	if text != _last_log:
		_last_log = text
		_bottom_log.text = text


func _recent_line(key: String, title: String, color: String) -> String:
	var entry := _stat_array_last(key)
	if entry == "":
		return "[color=#%s]%s[/color] [color=#%s]—[/color]" % [DF_DGRAY, title, DF_DGRAY]
	return "[color=#%s]%s[/color] [color=#%s]%s[/color]" % [
		DF_DGRAY, title, color, _bbcode_escape(_clip(entry, BOTTOM_MAX_CHARS - 14)),
	]


## --- событие колонии -------------------------------------------------------

## event_pending может прийти bool/int/string; всё остальное считаем false.
func _event_pending() -> bool:
	if not _status.has("event_pending"):
		return false
	var value: Variant = _status["event_pending"]
	if value == null:
		return false
	var kind := typeof(value)
	if kind == TYPE_BOOL:
		return bool(value)
	if kind == TYPE_INT or kind == TYPE_FLOAT:
		return int(value) != 0
	if kind == TYPE_STRING or kind == TYPE_STRING_NAME:
		var text := String(value).to_lower()
		return text == "1" or text == "true" or text == "yes" or text == "pending"
	return false


## Люди/участники события: интегратор может назвать ключ по-разному.
func _event_people() -> int:
	for key in ["event_people", "event_migrants", "event_count"]:
		var name := str(key)
		if _status.has(name) and _status[name] != null:
			return _stat_int(name, 0)
	return 0


## Важность 1..5: event_importance или event_severity.
func _event_importance() -> int:
	for key in ["event_importance", "event_severity", "event_weight"]:
		var name := str(key)
		if _status.has(name) and _status[name] != null:
			return _stat_int(name, 0)
	return 0


## Последняя запись event_log: строка или словарь с text/message.
func _last_event_log() -> String:
	if not _status.has("event_log"):
		return ""
	var value: Variant = _status["event_log"]
	if value is PackedStringArray:
		var packed: PackedStringArray = value
		if packed.is_empty():
			return ""
		return packed[packed.size() - 1]
	if not (value is Array):
		return ""
	var entries: Array = value
	if entries.is_empty():
		return ""
	var last: Variant = entries[entries.size() - 1]
	if last is Dictionary:
		var entry: Dictionary = last
		for key in ["text", "event_text", "message", "line", "title"]:
			var name := str(key)
			if entry.has(name) and entry[name] != null:
				return str(entry[name])
		return str(entry)
	return str(last)


## Короткие тревоги для правого меню: без чисел, чтобы не вылезать за 360px.
func _menu_alert_parts() -> String:
	var parts := PackedStringArray()
	if bool(_status.get("sc_raid", false)):
		parts.append(_t("ui.alert.raid"))
	if _stat_int("sc_starving", 0) > 0:
		parts.append(_t("ui.alert.hunger"))
	if _stat_int("sc_dehydrated", 0) > 0:
		parts.append(_t("ui.alert.thirst"))
	if _stat_int("sc_wounded", 0) > 0:
		parts.append(_t("ui.alert.wounds"))
	var served := _stat_int("sc_power_served", 0)
	var demand := _stat_int("sc_power_demand", 0)
	if demand > 0 and served < demand:
		parts.append(_t("ui.alert.energy"))
	return " · ".join(parts)


func _alert_parts() -> String:
	var parts := PackedStringArray()
	if bool(_status.get("sc_raid", false)):
		parts.append(_t("ui.alert.raid"))
	var starving := _stat_int("sc_starving", 0)
	if starving > 0:
		parts.append("%s %d" % [_t("ui.alert.hunger"), starving])
	var dehydrated := _stat_int("sc_dehydrated", 0)
	if dehydrated > 0:
		parts.append("%s %d" % [_t("ui.alert.thirst"), dehydrated])
	var wounded := _stat_int("sc_wounded", 0)
	if wounded > 0:
		parts.append("%s %d" % [_t("ui.alert.wounded"), wounded])
	var served := _stat_int("sc_power_served", 0)
	var demand := _stat_int("sc_power_demand", 0)
	if demand > 0 and served < demand:
		parts.append("%s %d/%d" % [_t("ui.alert.energy"), served, demand])
	return " · ".join(parts)


func _stock_color(value: int) -> String:
	if value <= 0:
		return DF_LRED
	if value < 10:
		return DF_YELLOW
	return DF_WHITE


func _clip(text: String, max_chars: int) -> String:
	if max_chars <= 1:
		return ""
	if text.length() <= max_chars:
		return text
	return text.substr(0, max_chars - 1) + "…"


## Динамический текст (io, event_log) может содержать "[neon-depths]";
## экранируем только открывающую скобку, чтобы BBCode не съел строку.
func _bbcode_escape(text: String) -> String:
	return text.replace("[", "[lb]")


func _pad_text(text: String, width: int) -> String:
	if text.length() >= width:
		return text
	return text + " ".repeat(width - text.length())


## --- чтение статуса --------------------------------------------------------

func _stat_int(key: String, fallback: int = 0) -> int:
	if not _status.has(key):
		return fallback
	var value: Variant = _status[key]
	if value == null:
		return fallback
	var kind := typeof(value)
	if kind == TYPE_INT or kind == TYPE_BOOL:
		return int(value)
	if kind == TYPE_FLOAT:
		return int(round(float(value)))
	if kind == TYPE_STRING or kind == TYPE_STRING_NAME:
		var text := String(value)
		if text.is_valid_int():
			return int(text)
	return fallback


## Число-запас для меню: отсутствующий ключ показываем как «—».
func _stat_count(key: String) -> String:
	if not _status.has(key) or _status[key] == null:
		return "—"
	return str(_stat_int(key, 0))


func _stat_float(key: String, fallback: float = 0.0) -> float:
	if not _status.has(key):
		return fallback
	var value: Variant = _status[key]
	if value == null:
		return fallback
	var kind := typeof(value)
	if kind == TYPE_FLOAT:
		return float(value)
	if kind == TYPE_INT or kind == TYPE_BOOL:
		return float(value)
	if kind == TYPE_STRING or kind == TYPE_STRING_NAME:
		var text := String(value)
		if text.is_valid_float():
			return float(text)
	return fallback


func _stat_str(key: String, fallback: String) -> String:
	if not _status.has(key):
		return fallback
	var value: Variant = _status[key]
	if value == null:
		return fallback
	return str(value)


func _stat_array_last(key: String) -> String:
	if not _status.has(key):
		return ""
	var value: Variant = _status[key]
	if not (value is Array):
		return ""
	var entries: Array = value
	if entries.is_empty():
		return ""
	return str(entries[entries.size() - 1])


func _stat_bool(key: String, fallback: bool = false) -> bool:
	if not _status.has(key) or _status[key] == null:
		return fallback
	var value: Variant = _status[key]
	var kind := typeof(value)
	if kind == TYPE_BOOL:
		return bool(value)
	if kind == TYPE_INT or kind == TYPE_FLOAT:
		return int(value) != 0
	if kind == TYPE_STRING or kind == TYPE_STRING_NAME:
		var text := String(value).to_lower()
		if text == "true" or text == "1" or text == "yes":
			return true
		if text == "false" or text == "0" or text == "no" or text == "":
			return false
	return fallback


func _stat_array(key: String) -> Array:
	if not _status.has(key) or _status[key] == null:
		return []
	var value: Variant = _status[key]
	if value is Array:
		return value
	if value is PackedStringArray:
		var converted: Array = []
		for item in value:
			converted.append(item)
		return converted
	return []


func _array_bool(source: Array, index: int, fallback: bool = false) -> bool:
	if index < 0 or index >= source.size() or source[index] == null:
		return fallback
	var value: Variant = source[index]
	var kind := typeof(value)
	if kind == TYPE_BOOL:
		return bool(value)
	if kind == TYPE_INT or kind == TYPE_FLOAT:
		return int(value) != 0
	if kind == TYPE_STRING or kind == TYPE_STRING_NAME:
		var text := String(value).to_lower()
		return text == "true" or text == "1" or text == "yes"
	return fallback


func _array_int(source: Array, index: int, fallback: int = 0) -> int:
	if index < 0 or index >= source.size() or source[index] == null:
		return fallback
	var value: Variant = source[index]
	var kind := typeof(value)
	if kind == TYPE_INT or kind == TYPE_BOOL:
		return int(value)
	if kind == TYPE_FLOAT:
		return int(round(float(value)))
	if kind == TYPE_STRING or kind == TYPE_STRING_NAME:
		var text := String(value)
		if text.is_valid_int():
			return int(text)
	return fallback


## --- стили -----------------------------------------------------------------

## Стиль непрозрачной полосы: чёрный фон + рамка сверху/снизу/по бокам.
func _panel_style(border_top: int, border_bottom: int, border_sides: int,
		border_color: Color, pad: float) -> StyleBoxFlat:
	var style := StyleBoxFlat.new()
	style.bg_color = Color(0.0, 0.0, 0.0)
	style.border_color = border_color
	style.border_width_top = border_top
	style.border_width_bottom = border_bottom
	style.border_width_left = border_sides
	style.border_width_right = border_sides
	style.set_corner_radius_all(0)
	style.set_content_margin_all(pad)
	return style
