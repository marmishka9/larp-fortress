extends Control
## Оверлеи-панели «Глубины»: жители (U), работы (K), энергия/добыча (E),
## здоровье (V), хроника (C), производство (F), колония (G), легенды (Y),
## мини-карта (M), журнал (N), торговля (T), цели (O), хозяйство (J),
## правосудие (L), животные (P), культура (I), разговор (Q), справка (?/H),
## M8-UI-02 / M11-UI-03 / M11-UI-05 / M11-UI-06 / M11-UI-07 / M11-UI-08 /
## M11-UI-09 / M32-UI-05 / M33-UI-06 / M34-UI-07 / M35-UI-01 / M36-UI-02 /
## M38-UI-03 / M40-UI-04.
##
## Зона: godot/ui/** . Панели — только отображение Dictionary из
## NeonDepths.get_status(); игровое состояние не хранится и не меняется.
## Исключение — панель Q: реплику отдаёт хост (main.gd) через get_dialogue(),
## панель лишь хранит последний Dictionary {name,text,tone,index}.
##
## Ввод: панели перехватывают только свои клавиши (U/K/E/V/C/F/G/Y/M/N/T/O/J/
## L/P/I/Q/H/?) и Esc. WASD, стрелки, пробел, +/-, [ ], S и мышь уходят дальше
## как раньше; загрузка демо переехала на Shift+L (см. ascii_view.gd), потому
## что L теперь открывает правосудие.
## Overlay имеет mouse_filter=IGNORE, поэтому ЛКМ по карте работает и под панелью.
##
## M46-UI-01: у панели появился заголовок (название + подсказка), а тело
## прокручивается окном по PgUp/PgDn/Home/End и колесом (ascii_view зовёт
## scroll_panel). Tab/Shift+Tab листают панели, не заставляя помнить 18
## хоткеев. Полный текст строится в _body_lines, на экран попадает только
## окно — длинная справка и списки (жители, цели, хроника, легенды) больше не
## обрезаются молча: в окно влезает то, что влезает, остальное — прокруткой.
## M47-UI-FOLLOWUP: _compose тяжёлых списков (U/O) кэшируется по дешёвому
## ключу, кэш мини-карты учитывает seed/отпечатки точек и сбрасывается
## invalidate_caches() (load/setup), окно ниже строки даёт page=0 без обрезки,
## позиция N/18 в подсказке, признак layout готовится и по факту высоты Label.
## M47-UI-PANELS-01: 15 переводимых панелей (кроме T/I/L — hardcoded ru по
## D-009/D-014) и заголовки всех 18 идут через _t()/ui_text с фолбэком и
## прочерком при отсутствии ключа; панель O — 10 основных целей + 4 дальние
## вехи, панель H — [ПЕРВЫЕ ШАГИ] и F9; кэш U/O/мини-карты учитывает язык.
## M47-UI-WORKSTATUS: панель K показывает sc_jobs_created, sc_jobs_blocked
## (Blocked/Materials), sc_jobs_unreachable (Blocked/Unreachable) и idle_count
## отдельными строками; отсутствующий ключ статуса/локали — прочерк.

const FONT_NAMES := ["Menlo", "DejaVu Sans Mono", "Consolas", "Courier New", "monospace"]
const PANEL_WIDTH := 380.0
const FONT_SIZE := 16
## Заголовок панели крупнее тела, подсказка справа — мельче и приглушённее.
const TITLE_FONT_SIZE := 18
const HINT_FONT_SIZE := 12
const DASH := "—"
const RULE := "------------------------------"
## Журнал: длина io-строки в глифах; более длинный путь сохранения обрезается.
const IO_MAX_CHARS := 34
## Мини-карта: сетка в глифах и масштаб (мировых тайлов на глиф). Срез z
## приходит из вида (AsciiView.slice_z) — в статусе симуляции его нет.
const MINIMAP_COLUMNS := 60
const MINIMAP_ROWS := 24
const MINIMAP_SCALE := 2
const MINIMAP_FONT_SIZE := 12
const MINIMAP_BACKGROUND := "."
const MINIMAP_RESIDENT := "d"
const MINIMAP_RAIDER := "r"
const MINIMAP_CAMERA := "@"
## Ключи панели E: если хотя бы один не отдан, внизу печатается прочерк-пояснение.
const POWER_KEYS := [
	"sc_power_gen", "sc_power_demand", "sc_power_served", "sc_battery_pct",
	"sc_mined_items", "sc_mined_litres", "sc_mining_working", "sc_belt_items",
]
## Ключи оборота еды/воды и роста культур в панели J: если хотя бы один не
## отдан, внизу печатается прочерк-пояснение (по строке это уже видно).
const HOUSEHOLD_FLOW_KEYS := [
	"sc_food_produced", "sc_food_eaten", "sc_water_produced",
	"sc_water_drunk", "sc_crop_growth",
]
## Панель Q: ширина переноса реплики в глифах. Текстовое поле панели — 360 px
## при моноширинном 16 px (≈9.6 px/глиф), поэтому 32 глифа с запасом.
const DIALOGUE_WRAP_CHARS := 32
## Тон реплики из C++ (dialogue_tone_name) → русская подпись в панели Q.
const DIALOGUE_TONES := {
	"neutral": "нейтральный",
	"cheerful": "бодрый",
	"grim": "мрачный",
	"stressed": "напряжённый",
}
## Порядок Tab-листания: тот же, что в правом меню (M46-UI-01).
const PANEL_ORDER := [
	"residents", "jobs", "power", "health", "chronicle", "production",
	"colony", "legends", "minimap", "journal", "trade", "milestones",
	"household", "justice", "animals", "culture", "dialogue", "help",
]
## Короткие подписи для строки «открыта: …» в правом меню.
const PANEL_TITLES := {
	"residents": "ЖИТЕЛИ [U]",
	"jobs": "РАБОТЫ [K]",
	"power": "ЭНЕРГИЯ [E]",
	"health": "ЗДОРОВЬЕ [V]",
	"chronicle": "ХРОНИКА [C]",
	"production": "ПРОИЗВОДСТВО [F]",
	"colony": "КОЛОНИЯ [G]",
	"legends": "ЛЕГЕНДЫ [Y]",
	"minimap": "МИНИ-КАРТА [M]",
	"journal": "ЖУРНАЛ [N]",
	"trade": "ТОРГОВЛЯ [T]",
	"milestones": "ЦЕЛИ [O]",
	"household": "ХОЗЯЙСТВО [J]",
	"justice": "ПРАВОСУДИЕ [L]",
	"animals": "ЖИВОТНЫЕ [P]",
	"culture": "КУЛЬТУРА [I]",
	"dialogue": "РАЗГОВОР [Q]",
	"help": "СПРАВКА [H]",
}

## Имя открытой панели: "", "residents", "jobs", "power", "health",
## "chronicle", "production", "colony", "legends", "minimap", "journal",
## "trade", "milestones", "household", "justice", "animals", "culture",
## "dialogue" или "help".
var active: String = ""

var _sim: Object = null
## Хост (main.gd) владеет get_dialogue(); может быть ещё не передан — панель Q
## тогда показывает заглушку «диалоги недоступны».
var _host: Node = null
var _font: Font = null
var _panel: PanelContainer = null
var _title_label: Label = null
var _hint_label: Label = null
var _label: Label = null
var _minimap_panel: PanelContainer = null
var _minimap_label: Label = null
## Узлы рамки тела: _box и _rule нужны, чтобы до первого layout посчитать
## высоту тела по их фактическим метрикам, а не по магическим px.
var _box: VBoxContainer = null
var _rule: ColorRect = null
var _last_text: String = ""
## Последние применённые к Label значения page/высоты тела: по ним окно
## пересчитывается после первого layout или ресайза, даже если полный текст
## не изменился и _render вышел бы по _last_text (M46-UI-01).
var _last_page: int = -1
var _last_body_h: float = -1.0
## Явный признак готового layout тела: выставляется, когда контейнер уже
## выдал Label настоящую высоту (сигнал resized при видимой панели), и
## сбрасывается при ресайзе. До этого _body_height() считает по fallback.
var _body_layout_ready: bool = false
## Сколько кадров ждать после ресайза/показа, прежде чем признать layout тела
## готовым по факту _label.size.y >= line_h — даже если сигнал _label.resized
## не пришёл (высота Label совпала с прежней). _process крутится только пока
## счётчик > 0 (M47-UI-FOLLOWUP).
var _layout_check_frames: int = 0
## Кэш _compose тяжёлых панелей (U — 1000 жителей, O — цели): _render сверяет
## дешёвый ключ (активная панель, тик, срез, камера, длины массивов и
## отпечаток точек/целей) и не пересобирает полный текст, пока данные не
## изменились. Сбрасывается при toggle/close/_cycle_panel/setup.
var _compose_valid: bool = false
var _compose_key: String = ""
var _compose_active: String = ""
## Тело открытой панели без заголовка и линии-разделителя; на экран попадает
## только окно [_scroll, _scroll + _visible_lines()).
var _body_lines: PackedStringArray = PackedStringArray()
## Первая видимая строка тела. Сбрасывается при смене панели.
var _scroll: int = 0
## Последняя реплика панели Q: {name, text, tone, index}. Хранится, чтобы
## update_status не дёргал get_dialogue каждый кадр.
var _dialogue: Dictionary = {}
## Ключ-суффикс пояснения под заголовком Q, когда реплики нет:
## "unavailable" / "none" / "silent" (переводится при отрисовке по текущему
## языку, поэтому F9 перерисовывает и открытую панель Q).
var _dialogue_note: String = ""
## Текущий срез z вида; асинхронный fallback, когда статус пришёл без slice_z.
var _slice_z: int = 0
## Клик по строке жителя в панели U: номер строки Label → индекс residents.
var _resident_rows: Dictionary = {}
var _resident_positions: Array = []
## Кэш мини-карты: дешёвый ключ (срез, камера, тик, seed, длины массивов и
## отпечатки точек) вместо поэлементного дампа позиций. Перестраиваем сетку
## 60×24 только когда ключ изменился (M46-UI-01, M47-UI-FOLLOWUP).
var _minimap_slice: int = -2147483647
var _minimap_cam_x: int = 0
var _minimap_cam_y: int = 0
var _minimap_camera_shown: bool = false
var _minimap_tick: int = -2147483647
var _minimap_seed: int = -2147483647
var _minimap_residents_len: int = -1
var _minimap_raiders_len: int = -1
## Отпечатки точек: ловят смену позиций при том же тике (load/start_demo/
## телепорт), поэтому кэш мини-карты не отдаёт старую сетку (M47-UI-FOLLOWUP).
var _minimap_residents_stamp: int = 0
var _minimap_raiders_stamp: int = 0
var _minimap_language: String = ""
var _minimap_cache: String = ""


func _ready() -> void:
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	set_anchors_preset(Control.PRESET_FULL_RECT)
	_font = SystemFont.new()
	(_font as SystemFont).font_names = PackedStringArray(FONT_NAMES)
	_build()
	_build_minimap()
	resized.connect(_on_resized)
	# _process нужен только на пару кадров после ресайза/показа панели (см.
	# _schedule_layout_check); в покое не крутим проверку каждый кадр.
	set_process(false)


## Связывается из AsciiView.setup(): sim нужен только для чтения статуса при
## открытии панели, шрифт — чтобы не дублировать моноширинный подбор.
func setup(sim: Object, font: Font = null) -> void:
	_sim = sim
	# Новый sim/загрузка состояния: прошлые кэши текста и мини-карты невалидны.
	invalidate_caches()
	if font != null:
		_font = font
		if _label != null:
			_label.add_theme_font_override("font", _font)
		if _title_label != null:
			_title_label.add_theme_font_override("font", _font)
		if _hint_label != null:
			_hint_label.add_theme_font_override("font", _font)
		if _minimap_label != null:
			_minimap_label.add_theme_font_override("font", _font)


## Хост (main.gd) для панели Q: у него живёт get_dialogue() (M35-INT-01).
## Метод может ещё не существовать — панель проверяет has_method.
func set_host(host: Node) -> void:
	_host = host


## Срез z рисуемого кадра: вид зовёт каждый кадр, мини-карта только читает.
func set_slice(z: int) -> void:
	_slice_z = z


func is_open() -> bool:
	return active != ""


## Сброс кэшей текста/мини-карты при смене состояния (load/start_demo/новый
## sim). Ключи кэша и так покрывают данные, но явный сброс гарантирует свежий
## кадр после загрузки сохранения (M47-UI-FOLLOWUP).
func invalidate_caches() -> void:
	_compose_valid = false
	_compose_key = ""
	_compose_active = ""
	_minimap_cache = ""
	_minimap_slice = -2147483647
	_minimap_cam_x = 0
	_minimap_cam_y = 0
	_minimap_camera_shown = false
	_minimap_tick = -2147483647
	_minimap_seed = -2147483647
	_minimap_residents_len = -1
	_minimap_raiders_len = -1
	_minimap_residents_stamp = 0
	_minimap_raiders_stamp = 0
	_minimap_language = ""


## true — клавиша обработана панелями и не должна идти в AsciiView.
func handle_key(key: InputEventKey) -> bool:
	if key == null or not key.pressed or key.echo:
		return false
	if key.ctrl_pressed or key.alt_pressed or key.meta_pressed:
		return false
	var code: int = key.keycode
	if code == KEY_ESCAPE:
		if active == "":
			return false
		close()
		return true
	# Прокрутка и листание работают только при открытой панели; PgUp/PgDn,
	# Home/End и Tab в карте свободны, поэтому конфликта с зумом/панорамой нет.
	if active != "":
		if code == KEY_TAB:
			_cycle_panel(-1 if key.shift_pressed else 1)
			return true
		if code == KEY_PAGEUP:
			_scroll_page(-1)
			return true
		if code == KEY_PAGEDOWN:
			_scroll_page(1)
			return true
		if code == KEY_HOME:
			_scroll_to(0)
			return true
		if code == KEY_END:
			_scroll_to(-1)
			return true
	if code == KEY_H or code == KEY_QUESTION or key.unicode == 63:
		toggle("help")
		return true
	if code == KEY_U:
		toggle("residents")
		return true
	if code == KEY_K:
		toggle("jobs")
		return true
	if code == KEY_E:
		toggle("power")
		return true
	if code == KEY_V:
		toggle("health")
		return true
	if code == KEY_C:
		toggle("chronicle")
		return true
	if code == KEY_F:
		toggle("production")
		return true
	if code == KEY_G:
		toggle("colony")
		return true
	if code == KEY_Y:
		toggle("legends")
		return true
	if code == KEY_M:
		toggle("minimap")
		return true
	if code == KEY_N:
		toggle("journal")
		return true
	if code == KEY_T:
		toggle("trade")
		return true
	if code == KEY_O:
		toggle("milestones")
		return true
	if code == KEY_J:
		toggle("household")
		return true
	if code == KEY_L:
		toggle("justice")
		return true
	if code == KEY_P:
		toggle("animals")
		return true
	if code == KEY_I:
		toggle("culture")
		return true
	if code == KEY_Q:
		# Q не закрывает открытую панель: повторное нажатие листает жителей.
		toggle("dialogue")
		return true
	return false


## Клик по панели U. true — клик внутри панели (не копаем карту под ней).
## Клик по строке жителя центрирует камеру через sim.move_camera.
func handle_click(global_pos: Vector2) -> bool:
	if active != "residents" or _panel == null or _label == null:
		return false
	if not _panel.get_global_rect().has_point(global_pos):
		return false
	var label_rect := _label.get_global_rect()
	if not label_rect.has_point(global_pos):
		return true
	var line_h := _line_height()
	if line_h <= 0.0:
		return true
	var local := global_pos - label_rect.position
	var line: int = _scroll + int(floor(local.y / line_h))
	if line < 0 or line >= _body_lines.size():
		return true
	if _resident_rows.has(line):
		var index: int = int(_resident_rows[line])
		if index >= 0 and index < _resident_positions.size():
			_center_on_resident(_resident_positions[index])
	return true


## Высота одной строки Label: метрика шрифта + тема line_spacing (в Godot 4
## Label рисует строки с этим межстрочным интервалом, по умолчанию 3 px).
func _line_height() -> float:
	if _font == null:
		return 0.0
	var spacing := 0.0
	if _label != null:
		spacing = float(maxi(0, _label.get_theme_constant("line_spacing")))
	return _font.get_height(FONT_SIZE) + spacing


## Ставит камеру так, чтобы житель оказался в центре кадра (move_camera).
func _center_on_resident(value: Variant) -> void:
	var parsed: Variant = _pos_of(value)
	if parsed == null or _sim == null:
		return
	if not _sim.has_method("get_status") or not _sim.has_method("move_camera"):
		return
	var status_value: Variant = _sim.get_status()
	if not (status_value is Dictionary):
		return
	var status: Dictionary = status_value
	var cam_x := _int_of(status.get("camera_x", 0))
	var cam_y := _int_of(status.get("camera_y", 0))
	var pos: Vector3i = parsed
	_sim.move_camera(pos.x - cam_x, pos.y - cam_y)


func toggle(panel: String) -> void:
	if active == panel:
		# Панель Q: Q/q в открытом состоянии — следующая реплика, а не закрытие.
		if panel == "dialogue":
			_fetch_dialogue()
			_last_text = ""
			_compose_valid = false
			_scroll = 0
			_render({})
			return
		close()
		return
	active = panel
	_last_text = ""
	_compose_valid = false
	_scroll = 0
	if panel == "dialogue":
		_fetch_dialogue()
	_sync_visibility()
	_render({})


func close() -> void:
	active = ""
	_last_text = ""
	_compose_valid = false
	_scroll = 0
	_sync_visibility()


## Короткое название открытой панели для правого меню; "" — панель закрыта.
## Заголовок переводится через panel.<panel>; PANEL_TITLES остаётся
## русским фолбэком для sim без ui_text.
func active_title() -> String:
	if active == "":
		return ""
	var fallback: String = str(PANEL_TITLES.get(active, active))
	return _t("panel." + active, fallback)


## Прокрутка тела открытой панели (колесо/скрипт). true — ввод забрала панель
## И сдвиг реально произошёл (у предела лишний кадр не запрашивается).
## Мини-карта не прокручивается: её сетка фиксированного размера.
func scroll_panel(delta: int) -> bool:
	if active == "" or active == "minimap" or delta == 0:
		return false
	return _scroll_to(_scroll + delta)


func _scroll_page(direction: int) -> void:
	_scroll_to(_scroll + direction * maxi(1, _visible_lines() - 1))


## target < 0 — в конец тела. true — окно реально сдвинулось.
func _scroll_to(target: int) -> bool:
	var limit := _max_scroll()
	var next: int = limit if target < 0 else clampi(target, 0, limit)
	if next == _scroll:
		return false
	_scroll = next
	_apply_window()
	return true


## Tab/Shift+Tab: следующая/предыдущая панель по PANEL_ORDER, по кругу.
func _cycle_panel(direction: int) -> void:
	var count := PANEL_ORDER.size()
	if count == 0:
		return
	var index := PANEL_ORDER.find(active)
	if index < 0:
		index = 0
	var next: int = (index + direction + count) % count
	active = str(PANEL_ORDER[next])
	_last_text = ""
	_compose_valid = false
	_scroll = 0
	if active == "dialogue":
		_fetch_dialogue()
	_sync_visibility()
	_render({})


## Окно тела зависит от высоты панели: при ресайзе пересчитываем только срез,
## полный текст (_body_lines) не перестраивается.
func _on_resized() -> void:
	# Размер панели изменился: до следующей сортировки контейнера верим только
	# расчётной высоте (fallback), даже если Label сохранил старый размер.
	_body_layout_ready = false
	# Даже если сигнал _label.resized не придёт (высота Label совпала с
	# прежней), через пару кадров признаем layout готовым по факту
	# _label.size.y >= line_h (minor M46-UI-01).
	_schedule_layout_check()
	if active == "" or active == "minimap":
		return
	_apply_window()


## Планирует проверку готовности layout тела через _process (2 кадра): не
## заводит корутин и не зависит от того, придёт ли _label.resized.
func _schedule_layout_check() -> void:
	_layout_check_frames = 2
	set_process(true)


func _process(_delta: float) -> void:
	if _layout_check_frames <= 0:
		set_process(false)
		return
	_layout_check_frames -= 1
	if _layout_check_frames > 0:
		return
	set_process(false)
	if _label == null or _panel == null:
		return
	if _panel.visible and _label.size.y >= _line_height():
		_body_layout_ready = true
	if active == "" or active == "minimap":
		return
	_apply_window_if_stale()


## Label тела получил настоящую высоту после первого layout/ресайза: если
## page или высота тела разошлись с применёнными, пересчитываем срез окна.
func _on_body_resized() -> void:
	if _label == null or _panel == null:
		return
	if _panel.visible and _label.size.y >= _line_height():
		_body_layout_ready = true
	if active == "" or active == "minimap":
		return
	_apply_window_if_stale()


## У мини-карты своя плашка (другая ширина/шрифт), поэтому видимость панелей
## разводится по active, а не одним флагом.
func _sync_visibility() -> void:
	if _panel != null:
		_panel.visible = active != "" and active != "minimap"
		if _panel.visible:
			_schedule_layout_check()
	if _minimap_panel != null:
		_minimap_panel.visible = active == "minimap"


## main.gd зовёт каждый кадр с уже полученным статусом: лишний get_status не
## нужен, панель перерисовывается только при изменении текста.
func update_status(status: Dictionary) -> void:
	if active != "":
		_render(status)


func _build() -> void:
	_panel = PanelContainer.new()
	_panel.name = "Overlay"
	_panel.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_panel.anchor_left = 0.0
	_panel.anchor_top = 0.0
	_panel.anchor_right = 0.0
	_panel.anchor_bottom = 1.0
	_panel.offset_left = 8.0
	_panel.offset_top = 8.0
	_panel.offset_right = 8.0 + PANEL_WIDTH
	_panel.offset_bottom = -40.0
	_panel.grow_horizontal = Control.GROW_DIRECTION_END
	_panel.grow_vertical = Control.GROW_DIRECTION_BOTH
	_panel.visible = false
	add_child(_panel)

	# ASCII-стиль: тёмная плашка с тонкой бирюзовой рамкой, без ассетов.
	_panel.add_theme_stylebox_override("panel", _make_style())

	# Заголовок-строка (название + подсказка), линия-разделитель и тело.
	# Разделитель рисуется, а не печатается дефисами: тело начинается сразу
	# с полезной строки, поэтому в окно влезает на две строки больше.
	_box = VBoxContainer.new()
	_box.name = "Box"
	_box.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_box.add_theme_constant_override("separation", 4)
	_panel.add_child(_box)

	var header := HBoxContainer.new()
	header.name = "Header"
	header.mouse_filter = Control.MOUSE_FILTER_IGNORE
	header.add_theme_constant_override("separation", 6)
	_box.add_child(header)

	_title_label = Label.new()
	_title_label.name = "Title"
	_title_label.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_title_label.autowrap_mode = TextServer.AUTOWRAP_OFF
	_title_label.clip_text = true
	_title_label.vertical_alignment = VERTICAL_ALIGNMENT_CENTER
	_title_label.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_title_label.add_theme_font_size_override("font_size", TITLE_FONT_SIZE)
	_title_label.add_theme_color_override("font_color", Color(0.333, 1.0, 1.0))
	if _font != null:
		_title_label.add_theme_font_override("font", _font)
	header.add_child(_title_label)

	_hint_label = Label.new()
	_hint_label.name = "Hint"
	_hint_label.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_hint_label.autowrap_mode = TextServer.AUTOWRAP_OFF
	_hint_label.clip_text = true
	_hint_label.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	_hint_label.vertical_alignment = VERTICAL_ALIGNMENT_CENTER
	_hint_label.add_theme_font_size_override("font_size", HINT_FONT_SIZE)
	_hint_label.add_theme_color_override("font_color", Color(0.55, 0.75, 0.55))
	if _font != null:
		_hint_label.add_theme_font_override("font", _font)
	header.add_child(_hint_label)

	_rule = ColorRect.new()
	_rule.name = "Rule"
	_rule.color = Color(0.24, 0.42, 0.24)
	_rule.custom_minimum_size = Vector2(0.0, 1.0)
	_rule.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_box.add_child(_rule)

	_label = Label.new()
	_label.name = "Text"
	_label.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_label.autowrap_mode = TextServer.AUTOWRAP_OFF
	_label.clip_text = true
	_label.vertical_alignment = VERTICAL_ALIGNMENT_TOP
	_label.size_flags_vertical = Control.SIZE_EXPAND_FILL
	_label.add_theme_font_size_override("font_size", FONT_SIZE)
	_label.add_theme_color_override("font_color", Color(0.667, 0.667, 0.667))
	if _font != null:
		_label.add_theme_font_override("font", _font)
	_box.add_child(_label)
	# Контейнер выставит Label фактическую высоту только после сортировки
	# (первый показ панели/ресайз). Ловим это и пересчитываем окно, не
	# дожидаясь update_status и не блокируясь на _last_text.
	_label.resized.connect(_on_body_resized)


## Мини-карта — отдельная плашка по центру: сетка 60×24 не влезает в узкую
## колонку остальных панелей, а уменьшенный шрифт сохраняет выравнивание сетки.
func _build_minimap() -> void:
	_minimap_panel = PanelContainer.new()
	_minimap_panel.name = "Minimap"
	_minimap_panel.mouse_filter = Control.MOUSE_FILTER_IGNORE
	# Точка-якорь в центре + GROW_BOTH: размер плашки задаёт содержимое, поэтому
	# смещения не нужны, а окно любого размера держит её по центру экрана.
	_minimap_panel.anchor_left = 0.5
	_minimap_panel.anchor_top = 0.5
	_minimap_panel.anchor_right = 0.5
	_minimap_panel.anchor_bottom = 0.5
	_minimap_panel.offset_left = 0.0
	_minimap_panel.offset_top = 0.0
	_minimap_panel.offset_right = 0.0
	_minimap_panel.offset_bottom = 0.0
	_minimap_panel.grow_horizontal = Control.GROW_DIRECTION_BOTH
	_minimap_panel.grow_vertical = Control.GROW_DIRECTION_BOTH
	_minimap_panel.visible = false
	_minimap_panel.add_theme_stylebox_override("panel", _make_style())
	add_child(_minimap_panel)

	_minimap_label = Label.new()
	_minimap_label.name = "MinimapText"
	_minimap_label.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_minimap_label.autowrap_mode = TextServer.AUTOWRAP_OFF
	_minimap_label.vertical_alignment = VERTICAL_ALIGNMENT_TOP
	_minimap_label.add_theme_font_size_override("font_size", MINIMAP_FONT_SIZE)
	_minimap_label.add_theme_color_override("font_color", Color(0.667, 0.667, 0.667))
	if _font != null:
		_minimap_label.add_theme_font_override("font", _font)
	_minimap_panel.add_child(_minimap_label)


func _make_style() -> StyleBoxFlat:
	var style := StyleBoxFlat.new()
	# DF-стиль: непрозрачная чёрная плашка и тонкая серо-зелёная рамка.
	style.bg_color = Color(0.0, 0.0, 0.0, 0.97)
	style.border_color = Color(0.4, 0.667, 0.4, 0.95)
	style.set_border_width_all(1)
	style.set_corner_radius_all(0)
	style.set_content_margin_all(10.0)
	return style


func _render(status: Dictionary) -> void:
	if active == "":
		return
	var data: Dictionary = status
	if data.is_empty() and _sim != null and _sim.has_method("get_status"):
		var fetched: Variant = _sim.get_status()
		if fetched is Dictionary:
			data = fetched
	if active == "minimap":
		# Срез z живёт в виде, а не в статусе симуляции: подставляем, если нет.
		if not data.has("slice_z") or data["slice_z"] == null:
			data = data.duplicate()
			data["slice_z"] = _slice_z
		var map_text := _text_minimap(data)
		if map_text == _last_text:
			return
		_last_text = map_text
		if _minimap_label != null:
			_minimap_label.text = map_text
		return
	var heavy := active == "residents" or active == "milestones"
	var text_key := ""
	if heavy:
		text_key = _text_key(active, data)
		if _compose_valid and active == _compose_active and text_key == _compose_key:
			# Данные не изменились: 1000 строк не пересобираем (M47-UI-FOLLOWUP).
			_apply_window_if_stale()
			return
	var text := _compose(data)
	if heavy:
		_compose_valid = true
		_compose_active = active
		_compose_key = text_key
	if text != _last_text:
		_last_text = text
		_set_panel_text(text)
		return
	# Текст тот же (например, справка), но первый layout после показа панели
	# мог изменить высоту тела и page: пересчитываем окно, не выходя по
	# _last_text (M46-UI-01).
	_apply_window_if_stale()


## Дешёвый ключ кэша _compose для тяжёлых панелей (U — жители, O — цели):
## тик, срез, камера, длины массивов, отпечаток точек/целей и используемые
## скаляры. Строится без форматирования текста, поэтому кэш-хит на 1000
## жителях заметно дешевле полной сборки. Отпечаток ловит смену позиций при
## том же тике (load/телепорт), чтобы строки не залипали (M47-UI-FOLLOWUP).
func _text_key(panel: String, data: Dictionary) -> String:
	var parts := PackedStringArray()
	parts.append(panel)
	parts.append(str(_int_of(data.get("tick", -2147483647))))
	parts.append(str(_slice_of(data)))
	parts.append(str(_int_of(data.get("camera_x", 0))))
	parts.append(str(_int_of(data.get("camera_y", 0))))
	# Язык входит в ключ: F9 меняет locale за один кадр, и кэш обязан
	# пересобрать переведённые строки открытой панели.
	parts.append("lang=" + _language_code(data))
	if panel == "residents":
		var positions: Variant = data.get("residents", null)
		var length: int = -1
		var stamp: int = 0
		if positions is Array:
			length = (positions as Array).size()
			stamp = _points_stamp(positions as Array)
		parts.append(str(length))
		parts.append(str(stamp))
		for key in [
			"sc_residents", "sc_raiders", "sc_props", "sc_hunger",
			"sc_thirst", "sc_sleep", "sc_stress",
		]:
			parts.append(_scalar_key(data, str(key)))
		return "|".join(parts)
	var texts_value: Variant = data.get("milestone_text", null)
	var done_value: Variant = data.get("milestone_done", null)
	var texts_len: int = -1
	var done_len: int = -1
	if texts_value is Array:
		texts_len = (texts_value as Array).size()
	if done_value is Array:
		done_len = (done_value as Array).size()
	parts.append(str(texts_len))
	parts.append(str(done_len))
	parts.append(str(_milestones_stamp(texts_value, done_value)))
	parts.append(_scalar_key(data, "sc_milestones_done"))
	for key in [
		"goal_keys", "goal_done", "goal_progress", "goal_target",
		"goal_core_count", "goal_current_index", "difficulty",
		"difficulty_index", "language",
	]:
		parts.append(_scalar_key(data, str(key)))
		parts.append(str(_array_text_stamp(data.get(str(key), null))))
	return "|".join(parts)


## Скаляр статуса для ключа кэша: отсутствие/null — "-", числа — строкой.
func _scalar_key(data: Dictionary, key: String) -> String:
	if not data.has(key):
		return "-"
	var value: Variant = data[key]
	if value == null:
		return "-"
	var kind := typeof(value)
	if kind == TYPE_INT or kind == TYPE_BOOL:
		return str(int(value))
	if kind == TYPE_FLOAT:
		return "%.2f" % float(value)
	return str(value)


## Отпечаток массива точек (Vector3i/Vector3/[x,y,z]) для ключей кэша:
## любая смена координат меняет сумму-хеш, стоимость — один проход без строк.
func _points_stamp(entries: Array) -> int:
	var h: int = 0
	for entry in entries:
		var parsed: Variant = _pos_of(entry)
		if parsed == null:
			h = (h * 31 + 7) & 0x7fffffff
			continue
		var pos: Vector3i = parsed
		h = (h * 31 + ((pos.x * 73856093) ^ (pos.y * 19349663) ^ (pos.z * 83492791))) & 0x7fffffff
	return h


## Отпечаток целей: тексты (String.hash) и флаги выполнения.
func _milestones_stamp(texts_value: Variant, done_value: Variant) -> int:
	var h: int = 0
	if texts_value is Array:
		for entry in (texts_value as Array):
			h = (h * 31 + (str(entry).hash() & 0x7fffffff)) & 0x7fffffff
	if done_value is Array:
		for entry in (done_value as Array):
			h = (h * 31 + (1 if _truthy(entry) else 0)) & 0x7fffffff
	return h


## Отпечаток произвольного массива статуса (строки/числа/флаги) для ключа
## кэша O: числа берутся значением, остальное — String.hash; не массив — 0.
func _array_text_stamp(value: Variant) -> int:
	var h: int = 0
	if value is Array:
		for entry in (value as Array):
			var kind := typeof(entry)
			if kind == TYPE_INT or kind == TYPE_BOOL:
				h = (h * 31 + int(entry)) & 0x7fffffff
			elif kind == TYPE_FLOAT:
				h = (h * 31 + int(round(float(entry) * 100.0))) & 0x7fffffff
			else:
				h = (h * 31 + (str(entry).hash() & 0x7fffffff)) & 0x7fffffff
	return h


## Полный текст активной панели (заголовок + RULE + тело), как раньше; разбором
## на заголовок/тело и окном прокрутки занимается _set_panel_text.
func _compose(data: Dictionary) -> String:
	if active == "residents":
		return _text_residents(data)
	if active == "jobs":
		return _text_jobs(data)
	if active == "power":
		return _text_power(data)
	if active == "health":
		return _text_health(data)
	if active == "chronicle":
		return _text_chronicle(data)
	if active == "production":
		return _text_production(data)
	if active == "colony":
		return _text_colony(data)
	if active == "legends":
		return _text_legends(data)
	if active == "journal":
		return _text_journal(data)
	if active == "trade":
		return _text_trade(data)
	if active == "milestones":
		return _text_milestones(data)
	if active == "household":
		return _text_household(data)
	if active == "justice":
		return _text_justice(data)
	if active == "animals":
		return _text_animals(data)
	if active == "culture":
		return _text_culture(data)
	if active == "dialogue":
		return _text_dialogue()
	if active == "help":
		return _text_help(data)
	return ""


## Разбирает полный текст: строка 0 — заголовок, строка 1 — RULE (её заменяет
## нарисованная линия), остальное — тело. Тело хранится целиком, на экран
## попадает окно _scroll.._scroll+page, поэтому текст больше не обрезается молча.
func _set_panel_text(raw: String) -> void:
	var lines := raw.split("\n", true)
	var title := ""
	if not lines.is_empty():
		title = lines[0]
	var body := PackedStringArray()
	var index := 2
	while index < lines.size():
		body.append(lines[index])
		index += 1
	_body_lines = body
	_scroll = clampi(_scroll, 0, _max_scroll())
	if _title_label != null:
		_title_label.text = _clean_title(title)
	_apply_window()


## Заголовок без хвоста «· Esc закрыть»: подсказку рисует _hint_label справа.
func _clean_title(raw: String) -> String:
	var cut := raw.find(" · Esc")
	if cut < 0:
		return raw
	return raw.substr(0, cut)


func _apply_window() -> void:
	if _label == null:
		return
	var page := _visible_lines()
	_last_page = page
	_last_body_h = _body_height()
	var limit := maxi(0, _body_lines.size() - page)
	_scroll = clampi(_scroll, 0, limit)
	var visible := PackedStringArray()
	if page > 0:
		var stop := mini(_body_lines.size(), _scroll + page)
		for index in range(_scroll, stop):
			visible.append(_body_lines[index])
	_label.text = "\n".join(visible)
	_update_hint(page, limit)


## Пересчитывает окно, только если page или высота тела изменились после
## последнего применения. Дешёвая проверка для каждого кадра с тем же
## текстом и для сигнала _label.resized.
func _apply_window_if_stale() -> void:
	if _label == null:
		return
	var page := _visible_lines()
	if page == _last_page and is_equal_approx(_body_height(), _last_body_h):
		return
	_apply_window()


## Правая подсказка заголовка: «3/18 · Esc» или «3/18 · 1–24/40 · Esc», если
## есть прокрутка. Позиция N/18 помогает при Tab-листании не считать панели
## вслепую (minor M46-UI-01).
func _update_hint(page: int, limit: int) -> void:
	if _hint_label == null:
		return
	var pos_text := ""
	var order_index := PANEL_ORDER.find(active)
	if order_index >= 0:
		pos_text = "%d/%d · " % [order_index + 1, PANEL_ORDER.size()]
	if limit <= 0 or page <= 0:
		_hint_label.text = pos_text + "Esc"
		return
	var stop := mini(_body_lines.size(), _scroll + page)
	_hint_label.text = "%s%d–%d/%d · Esc" % [
		pos_text, _scroll + 1, stop, _body_lines.size(),
	]


## Сколько строк тела влезает в панель. После layout берём фактическую высоту
## Label (она не зависит от текста: clip_text + autowrap off + expand fill), а
## до первого layout — оценку по измеренным метрикам контейнера, без
## магических констант. page * _line_height() всегда <= высоты тела.
func _visible_lines() -> int:
	var line_h := _line_height()
	if line_h <= 0.0:
		return 0
	var body_h := _body_height()
	# Окно ниже одной строки (body_h < line_h или body_h <= 0): 0 строк, чтобы
	# инвариант page * line_h <= body_h сохранялся и строка не обрезалась
	# (minor M46-UI-01). _apply_window/_update_hint безопасно работают с page=0.
	if body_h < line_h:
		return 0
	return int(floor(body_h / line_h))


## Высота тела: Label считается источником истины только при готовом layout.
## До сортировки контейнера Label имеет лишь минимальную высоту (~19 px при
## line_h 22) — это не высота тела, поэтому берём _fallback_body_height().
func _body_height() -> float:
	var line_h := _line_height()
	if (_body_layout_ready and _label != null and _panel != null
			and _panel.size.y > 1.0 and _label.size.y >= line_h):
		return _label.size.y
	return _fallback_body_height()


## Высота тела до первого layout: высота панели минус content margins стиля,
## высота заголовка (фактический минимум Label), линия-разделитель и два
## разделителя VBox (заголовок — линия — тело).
func _fallback_body_height() -> float:
	var panel_h := 0.0
	if _panel != null:
		panel_h = _panel.size.y
		if panel_h <= 1.0:
			var view_h := get_viewport_rect().size.y
			panel_h = view_h + _panel.offset_bottom - _panel.offset_top
	if panel_h <= 0.0:
		panel_h = get_viewport_rect().size.y
	var margins := 0.0
	if _panel != null:
		var style := _panel.get_theme_stylebox("panel")
		if style != null:
			margins = style.get_content_margin(SIDE_TOP) + style.get_content_margin(SIDE_BOTTOM)
	var separation := 0.0
	if _box != null:
		separation = float(maxi(0, _box.get_theme_constant("separation")))
	var header_h := 0.0
	if _title_label != null and _hint_label != null:
		header_h = maxf(_title_label.get_minimum_size().y, _hint_label.get_minimum_size().y)
	if header_h <= 0.0 and _font != null:
		header_h = maxf(_font.get_height(TITLE_FONT_SIZE), _font.get_height(HINT_FONT_SIZE))
	var rule_h := 1.0
	if _rule != null:
		rule_h = maxf(0.0, _rule.custom_minimum_size.y)
	return panel_h - margins - header_h - rule_h - separation * 2.0


func _max_scroll() -> int:
	return maxi(0, _body_lines.size() - _visible_lines())


## --- текст панелей ---------------------------------------------------------

## Заголовок панели: panel.<panel> через ui_text, фолбэк — русский заголовок
## из PANEL_TITLES; хвост «· Esc» срезает _clean_title, подсказку рисует
## _hint_label справа.
func _panel_header(panel_name: String, fallback: String) -> String:
	return "%s · Esc" % _t("panel." + panel_name, fallback)


## Источник ui_text (sim или хост), у которого есть bound-метод; null — метода
## ещё нет (старый sim/юнит-самотест без локали).
func _locale_source() -> Object:
	for source in [_sim, _host]:
		if source == null:
			continue
		var obj: Object = source
		if not is_instance_valid(obj):
			continue
		if obj.has_method("ui_text"):
			return obj
	return null


## Есть ли у sim/хоста bound-метод ui_text (M47-LOOP-01/D-009). Проверяется
## отдельно от _ui_text, чтобы отличить «ключ отсутствует» (прочерк) от
## «локали ещё нет» (русский фолбэк в юнит-самотестах).
func _has_ui_text() -> bool:
	return _locale_source() != null


## Перевод ключа через ui_text() симуляции/хоста; пустая строка — ключа нет
## (ui_text вернул сам ключ или пусто), вызывающий решает прочерк/фолбэк.
func _ui_text(key: String) -> String:
	var source := _locale_source()
	if source == null:
		return ""
	var value: Variant = source.ui_text(key)
	var text := "" if value == null else str(value)
	if text != "" and text != key:
		return text
	return ""


## Перевод строки панели (§7.21): при наличии ui_text отсутствующий ключ даёт
## прочерк DASH (без вывода сырого ключа и без кириллицы в en); если bound-
## метода ещё нет (старый sim/самотест), возвращается русский фолбэк.
func _t(key: String, fallback: String = "") -> String:
	var translated := _ui_text(key)
	if translated != "":
		return translated
	if _has_ui_text():
		return DASH
	if fallback != "":
		return fallback
	return DASH


## Перевод шаблона с подстановкой {name} из params; прочерк при отсутствии
## ключа сохраняет правило _t().
func _fmt(key: String, params: Dictionary, fallback: String = "") -> String:
	var pattern := _t(key, fallback)
	for name in params.keys():
		pattern = pattern.replace("{" + str(name) + "}", str(params[name]))
	return pattern


## Код активного языка: из статуса (get_status["language"]), иначе у sim/хоста.
func _language_code(status: Dictionary) -> String:
	if status.has("language") and status["language"] != null:
		return str(status["language"])
	if _sim != null and is_instance_valid(_sim) and _sim.has_method("get_language"):
		return str(_sim.get_language())
	if _host != null and is_instance_valid(_host) and _host.has_method("get_language"):
		return str(_host.get_language())
	return ""


## Отображаемое имя языка (common.language.ru|en → RU/EN).
func _language_text(status: Dictionary) -> String:
	var code := _language_code(status)
	if code == "":
		return DASH
	return _t("common.language." + code, code.to_upper())


## Отображаемое имя сложности (common.difficulty.calm|normal|harsh).
func _difficulty_text(status: Dictionary) -> String:
	var name_text := ""
	if status.has("difficulty") and status["difficulty"] != null:
		name_text = str(status["difficulty"]).to_lower()
	elif status.has("difficulty_index") and status["difficulty_index"] != null:
		var index := clampi(_int_of(status["difficulty_index"]), 0, 2)
		name_text = ["calm", "normal", "harsh"][index]
	if name_text == "":
		return DASH
	var fallback := {"calm": "Спокойный", "normal": "Обычный", "harsh": "Суровый"}
	return _t("common.difficulty." + name_text, str(fallback.get(name_text, name_text)))


func _text_residents(status: Dictionary) -> String:
	_resident_rows.clear()
	_resident_positions.clear()
	var lines := PackedStringArray()
	lines.append(_panel_header("residents", "ЖИТЕЛИ [U]"))
	lines.append(RULE)
	lines.append("%s %s · %s %s · %s %s" % [
		_t("ui.residents.total", "всего"), _residents_count(status),
		_t("ui.residents.raiders", "рейдеры"), _num_text(status, "sc_raiders", 0),
		_t("ui.residents.props", "объекты"), _num_text(status, "sc_props", 0),
	])
	lines.append("")
	lines.append(_t("ui.residents.needs", "потребности (среднее):"))
	lines.append("  %s %s · %s %s" % [
		_t("ui.residents.hunger", "голод"), _num_text(status, "sc_hunger", 1),
		_t("ui.residents.thirst", "жажда"), _num_text(status, "sc_thirst", 1),
	])
	lines.append("  %s %s · %s %s" % [
		_t("ui.residents.sleep", "сон"), _num_text(status, "sc_sleep", 1),
		_t("ui.residents.stress", "стресс"), _num_text(status, "sc_stress", 1),
	])
	lines.append("")
	lines.append(_t("ui.residents.positions", "позиции:"))
	var positions: Variant = status.get("residents", null)
	if not (positions is Array):
		lines.append("  %s" % _t("common.no_data", DASH + " (нет данных)"))
		return "\n".join(lines)
	var residents: Array = positions
	if residents.is_empty():
		lines.append("  %s" % _t("ui.residents.empty", "нет жителей"))
		return "\n".join(lines)
	_resident_positions = residents.duplicate()
	# Список не режем: полный состав попадает в _body_lines, окно отдаст
	# нужный срез (M46-UI-01). Клик по строке работает для любого жителя.
	for index in residents.size():
		# _set_panel_text срезает заголовок и RULE, поэтому строка тела = -2.
		_resident_rows[lines.size() - 2] = index
		lines.append("  %2d  %s" % [index + 1, _vec_text(residents[index])])
	return "\n".join(lines)


func _text_jobs(status: Dictionary) -> String:
	var lines := PackedStringArray()
	lines.append(_panel_header("jobs", "РАБОТЫ [K]"))
	lines.append(RULE)
	lines.append("%s  %s" % [_t("ui.jobs.queued", "в очереди"), _num_text(status, "sc_jobs", 0)])
	lines.append("%s  %s" % [_t("ui.jobs.created", "создано"), _num_text(status, "sc_jobs_created", 0)])
	lines.append("%s  %s" % [_t("ui.jobs.completed", "выполнено"), _num_text(status, "sc_completed_jobs", 0)])
	# Blocked/Materials («ждут материалы») и Blocked/Unreachable («нет пути») —
	# разные сигналы, поэтому отдельные строки и разные ключи (M47-UI-WORKSTATUS).
	lines.append("%s  %s" % [_t("ui.jobs.blocked", "ждут материалы"), _num_text(status, "sc_jobs_blocked", 0)])
	lines.append("%s  %s" % [_t("ui.jobs.unreachable", "нет пути"), _num_text(status, "sc_jobs_unreachable", 0)])
	lines.append("%s  %s" % [_t("ui.jobs.idle", "простаивают"), _num_text(status, "idle_count", 0)])
	lines.append("")
	lines.append("%s    %s" % [_t("ui.jobs.digs", "копаний"), _num_text(status, "dig_count", 0)])
	lines.append("")
	lines.append(_t("ui.jobs.hint_dig_center", "D — копать в центре кадра,"))
	lines.append(_t("ui.jobs.hint_dig_cursor", "ЛКМ — копать под курсором."))
	return "\n".join(lines)


func _text_power(status: Dictionary) -> String:
	var lines := PackedStringArray()
	lines.append(_panel_header("power", "ЭНЕРГИЯ [E]"))
	lines.append(RULE)
	lines.append(_t("ui.power.energy", "энергия"))
	lines.append("  %s  %s" % [_t("ui.power.generation", "генерация"), _unit_text(status, "sc_power_gen", 0, " W")])
	lines.append("  %s  %s" % [_t("ui.power.demand", "спрос"), _unit_text(status, "sc_power_demand", 0, " W")])
	lines.append("  %s  %s" % [_t("ui.power.served", "покрыто"), _unit_text(status, "sc_power_served", 0, " W")])
	lines.append("  %s  %s" % [_t("ui.power.battery", "батарея"), _unit_text(status, "sc_battery_pct", 0, "%")])
	lines.append("")
	lines.append(_t("ui.power.mining", "добыча"))
	lines.append("  %s  %s" % [_t("ui.power.items", "предметы"), _num_text(status, "sc_mined_items", 0)])
	lines.append("  %s  %s" % [_t("ui.power.litres", "литры"), _unit_text(status, "sc_mined_litres", 1, " L")])
	lines.append("  %s  %s" % [_t("ui.power.working", "работают"), _num_text(status, "sc_mining_working", 0)])
	lines.append("")
	lines.append(_t("ui.power.belts", "ленты"))
	lines.append("  %s  %s" % [_t("ui.power.items", "предметы"), _num_text(status, "sc_belt_items", 0)])
	if not _all_present(status, POWER_KEYS):
		lines.append("")
		lines.append(_t("ui.power.missing", DASH + " — системы нет или ключ не отдан"))
	return "\n".join(lines)


func _text_health(status: Dictionary) -> String:
	var lines := PackedStringArray()
	lines.append(_panel_header("health", "ЗДОРОВЬЕ [V]"))
	lines.append(RULE)
	lines.append("%s  %s" % [_t("ui.health.wounded", "раненых"), _num_text(status, "sc_wounded", 0)])
	lines.append("%s  %s" % [_t("ui.health.treated", "леченых"), _num_text(status, "sc_treated", 0)])
	lines.append("%s  %s" % [_t("ui.health.dead", "погибших"), _num_text(status, "sc_deaths", 0)])
	lines.append("")
	lines.append("%s  %s" % [_t("ui.health.average", "среднее здоровье"), _ratio_text(status, "sc_health_avg")])
	return "\n".join(lines)


func _text_chronicle(status: Dictionary) -> String:
	var lines := PackedStringArray()
	lines.append(_panel_header("chronicle", "ХРОНИКА [C]"))
	lines.append(RULE)
	lines.append("%s  %s" % [_t("ui.chronicle.events", "событий"), _num_text(status, "history_events", 0)])
	lines.append("%s  %s" % [_t("ui.chronicle.years", "лет"), _num_text(status, "history_years", 0)])
	lines.append("%s  %s" % [_t("ui.chronicle.factions", "фракций"), _num_text(status, "history_factions", 0)])
	lines.append("%s  %s" % [_t("ui.chronicle.settlements", "поселений"), _num_text(status, "history_settlements", 0)])
	lines.append("%s  %s" % [_t("ui.chronicle.wars", "войн"), _num_text(status, "history_wars", 0)])
	lines.append("%s  %s" % [_t("ui.chronicle.plagues", "эпидемий"), _num_text(status, "history_plagues", 0)])
	lines.append("")
	lines.append(_t("ui.chronicle.recent", "последние события:"))
	lines.append_array(_recent_lines(status.get("history_recent", null)))
	return "\n".join(lines)


func _text_production(status: Dictionary) -> String:
	var lines := PackedStringArray()
	lines.append(_panel_header("production", "ПРОИЗВОДСТВО [F]"))
	lines.append(RULE)
	lines.append(_t("ui.production.energy", "энергия"))
	lines.append("  %s  %s" % [_t("ui.production.generation", "генерация"), _unit_text(status, "sc_power_gen", 0, " W")])
	lines.append("  %s  %s" % [_t("ui.production.demand", "спрос"), _unit_text(status, "sc_power_demand", 0, " W")])
	lines.append("  %s  %s" % [_t("ui.production.served", "покрыто"), _unit_text(status, "sc_power_served", 0, " W")])
	lines.append("  %s  %s" % [_t("ui.production.battery", "батарея"), _unit_text(status, "sc_battery_pct", 0, "%")])
	lines.append("")
	lines.append(_t("ui.production.mining", "добыча"))
	lines.append("  %s  %s" % [_t("ui.production.items", "предметы"), _num_text(status, "sc_mined_items", 0)])
	lines.append("  %s  %s" % [_t("ui.production.litres", "литры"), _unit_text(status, "sc_mined_litres", 1, " L")])
	lines.append("  %s  %s" % [_t("ui.production.working", "работают"), _num_text(status, "sc_mining_working", 0)])
	lines.append("")
	lines.append(_t("ui.production.belt_smelt", "лента и плавка"))
	lines.append("  %s  %s" % [_t("ui.production.on_belt", "на ленте"), _num_text(status, "sc_belt_items", 0)])
	lines.append("  %s  %s" % [_t("ui.production.ore", "руда"), _num_text(status, "sc_stock_ore", 0)])
	lines.append("  %s  %s" % [_t("ui.production.bars", "слитки"), _num_text(status, "sc_stock_bars", 0)])
	lines.append("  %s  %s" % [_t("ui.production.smelted", "выплавлено"), _num_text(status, "sc_bars_smelted", 0)])
	lines.append("  %s  %s" % [_t("ui.production.smelters", "печи"), _num_text(status, "sc_smelters", 0)])
	return "\n".join(lines)


func _text_colony(status: Dictionary) -> String:
	var lines := PackedStringArray()
	lines.append(_panel_header("colony", "КОЛОНИЯ [G]"))
	lines.append(RULE)
	lines.append(_t("ui.colony.population", "население"))
	lines.append("  %s  %s" % [_t("ui.colony.total", "всего"), _num_text(status, "sc_population", 0)])
	lines.append("  %s  %s" % [_t("ui.colony.cap", "лимит"), _num_text(status, "sc_population_cap", 0)])
	lines.append("  %s  %s" % [_t("ui.colony.migrants", "мигранты"), _num_text(status, "sc_migrants", 0)])
	lines.append("  %s  %s" % [_t("ui.colony.eating", "едят"), _num_text(status, "sc_eating", 0)])
	lines.append("  %s  %s" % [_t("ui.colony.families", "семьи"), _num_text(status, "sc_families", 0)])
	lines.append("  %s  %s" % [_t("ui.colony.children", "детей"), _num_text(status, "sc_children", 0)])
	lines.append("  %s  %s" % [_t("ui.colony.births", "рождений"), _num_text(status, "sc_births", 0)])
	lines.append("  %s  %s" % [_t("ui.colony.farms", "фермы"), _num_text(status, "sc_farms", 0)])
	lines.append("")
	lines.append(_t("ui.colony.stock", "запасы"))
	lines.append("  %s  %s" % [_t("ui.colony.food", "еда"), _num_text(status, "sc_food", 0)])
	lines.append("  %s  %s" % [_t("ui.colony.water", "вода"), _num_text(status, "sc_water", 0)])
	lines.append("  %s  %s" % [_t("ui.colony.fed", "кормлений"), _num_text(status, "sc_fed", 0)])
	lines.append("  %s  %s" % [_t("ui.colony.watered", "питей"), _num_text(status, "sc_watered", 0)])
	lines.append("")
	lines.append(_t("ui.colony.state", "состояние"))
	lines.append("  %s  %s" % [_t("ui.colony.starving", "голодают"), _num_text(status, "sc_starving", 0)])
	lines.append("  %s  %s" % [_t("ui.colony.dehydrated", "обезвожены"), _num_text(status, "sc_dehydrated", 0)])
	lines.append("  %s  %s" % [_t("ui.colony.exhausted", "истощены"), _num_text(status, "sc_exhausted", 0)])
	lines.append("")
	lines.append(_t("ui.colony.health", "здоровье"))
	lines.append("  %s  %s" % [_t("ui.colony.wounded", "раненых"), _num_text(status, "sc_wounded", 0)])
	lines.append("  %s  %s" % [_t("ui.colony.treated", "леченых"), _num_text(status, "sc_treated", 0)])
	lines.append("  %s  %s" % [_t("ui.colony.dead", "погибших"), _num_text(status, "sc_deaths", 0)])
	lines.append("  %s  %s" % [_t("ui.colony.graves", "могил"), _num_text(status, "sc_graves", 0)])
	lines.append("  %s  %s" % [_t("ui.colony.average", "среднее"), _ratio_text(status, "sc_health_avg")])
	return "\n".join(lines)


func _text_legends(status: Dictionary) -> String:
	var lines := PackedStringArray()
	lines.append(_panel_header("legends", "ЛЕГЕНДЫ [Y]"))
	lines.append(RULE)
	lines.append("%s  %s" % [_t("ui.legends.heroes", "героев"), _num_text(status, "legend_heroes", 0)])
	lines.append("%s  %s" % [_t("ui.legends.artifacts", "артефактов"), _num_text(status, "legend_artifacts", 0)])
	lines.append("%s  %s" % [_t("ui.legends.sieges", "осад"), _num_text(status, "legend_sieges", 0)])
	lines.append("")
	lines.append(_t("ui.legends.recent", "последние предания:"))
	lines.append_array(_recent_lines(status.get("legend_recent", null)))
	return "\n".join(lines)


## Журнал N: io-сообщение, торговля, производство и последние записи истории
## и легенд — сводка того, что уже отдают history_recent/legend_recent.
func _text_journal(status: Dictionary) -> String:
	var lines := PackedStringArray()
	lines.append(_panel_header("journal", "ЖУРНАЛ [N]"))
	lines.append(RULE)
	lines.append("io  %s" % _io_text(status))
	lines.append("")
	lines.append(_t("ui.journal.trade", "торговля"))
	lines.append("  %s  %s" % [_t("ui.journal.caravans", "караваны"), _num_text(status, "trade_caravans", 0)])
	lines.append("  %s  %s" % [_t("ui.journal.contracts", "контракты"), _num_text(status, "trade_contracts", 0)])
	lines.append("  %s  %s" % [_t("ui.journal.days", "дни"), _num_text(status, "trade_days", 0)])
	lines.append("")
	lines.append(_t("ui.journal.stock_smelt", "запасы и плавка"))
	lines.append("  %s  %s" % [_t("ui.journal.smelted", "выплавлено"), _num_text(status, "sc_bars_smelted", 0)])
	lines.append("  %s  %s" % [_t("ui.journal.food", "еда"), _num_text(status, "sc_food", 0)])
	lines.append("  %s  %s" % [_t("ui.journal.water", "вода"), _num_text(status, "sc_water", 0)])
	lines.append("")
	lines.append(_t("ui.journal.colony", "колония"))
	lines.append("  %s  %s" % [_t("ui.journal.eating", "едят"), _num_text(status, "sc_eating", 0)])
	lines.append("  %s  %s" % [_t("ui.journal.graves", "могил"), _num_text(status, "sc_graves", 0)])
	lines.append("")
	lines.append(_t("ui.journal.last_death", "последняя смерть:"))
	lines.append("  %s" % _last_event_note(status))
	lines.append("")
	lines.append(_t("ui.journal.events", "события:"))
	lines.append_array(_recent_lines(status.get("history_recent", null)))
	lines.append("")
	lines.append(_t("ui.journal.legends", "легенды:"))
	lines.append_array(_recent_lines(status.get("legend_recent", null)))
	return "\n".join(lines)


## Панель T: торговля и связанные запасы. M38-UI-03 добавляет поставки
## караванов (sc_caravans/sc_trade_food/sc_trade_stone); отсутствующие ключи
## показываются прочерком через _num_text.
func _text_trade(status: Dictionary) -> String:
	var lines := PackedStringArray()
	# D-009/D-014: тело панели T остаётся hardcoded ru, переводится только
	# заголовок (panel.trade) — ключей ui.trade.* в локали нет намеренно.
	lines.append(_panel_header("trade", "ТОРГОВЛЯ [T]"))
	lines.append(RULE)
	lines.append("караваны   %s" % _num_text(status, "trade_caravans", 0))
	lines.append("контракты  %s" % _num_text(status, "trade_contracts", 0))
	lines.append("дни        %s" % _num_text(status, "trade_days", 0))
	lines.append("")
	lines.append("поставки караванов")
	lines.append("  караваны   %s" % _num_text(status, "sc_caravans", 0))
	lines.append("  еда        %s" % _num_text(status, "sc_trade_food", 0))
	lines.append("  камень     %s" % _num_text(status, "sc_trade_stone", 0))
	lines.append("")
	lines.append("запасы")
	lines.append("  слитки     %s" % _num_text(status, "sc_stock_bars", 0))
	lines.append("  выплавлено %s" % _num_text(status, "sc_bars_smelted", 0))
	lines.append("  камень     %s" % _num_text(status, "sc_stone", 0))
	lines.append("  дерево     %s" % _num_text(status, "sc_wood", 0))
	lines.append("")
	lines.append("T — торговля, Esc закрыть.")
	return "\n".join(lines)


## Подвал панели O: «сложность: … · язык: …» (ui.milestones.footer). Показывается
## только когда статус отдал difficulty/difficulty_index/language — старый
## статус без них сохраняет прежний размер тела (обратная совместимость).
func _milestones_footer_lines(status: Dictionary) -> PackedStringArray:
	var out := PackedStringArray()
	if not (status.has("difficulty") or status.has("difficulty_index") or status.has("language")):
		return out
	out.append("")
	out.append(_fmt("ui.milestones.footer", {
		"difficulty": _difficulty_text(status),
		"language": _language_text(status),
	}, "сложность: {difficulty} · язык: {language}"))
	return out


## Строка цели: [x]/[ ]/→, номер, локализованный заголовок goal.<key>.title,
## прогресс min(progress,target)/target. Индексы — в пределах массивов
## (вызывающий ограничивает цикл минимальной длиной).
func _goal_row(status: Dictionary, keys: Array, done: Array, prog: Array,
		target: Array, index: int, current: int) -> String:
	var key := str(keys[index])
	var mark := "[ ]"
	if _truthy(done[index]):
		mark = "[x]"
	elif index == current:
		mark = "→"
	var fallback_title := key
	var texts_value: Variant = status.get("milestone_text", null)
	if texts_value is Array and index < 10 and index < (texts_value as Array).size():
		fallback_title = str((texts_value as Array)[index])
	var title := _t("goal." + key + ".title", fallback_title)
	var target_value := _int_of(target[index])
	var progress_value := _int_of(prog[index])
	if target_value > 0:
		progress_value = clampi(progress_value, 0, target_value)
	else:
		progress_value = maxi(0, progress_value)
	return _fmt("ui.milestones.row", {
		"mark": mark, "index": str(index + 1), "title": title,
		"progress": str(progress_value), "target": str(target_value),
	}, "{mark} {index}. {title} {progress}/{target}")


## Панель O (M47-UI-PANELS-01): 10 основных целей с [x]/[ ]/→ и p/t,
## счётчик «основные N/10», после 10/10 — 4 дальние вехи и строка о
## продолжении игры, подвал сложность/язык. Пустой/битый статус без массивов
## goal_* — «— (нет данных)»; массивы разной длины читаются по минимальной;
## старый статус только с milestone_text/milestone_done рисуется как раньше
## (обратная совместимость алиасов D-007).
func _text_milestones(status: Dictionary) -> String:
	var lines := PackedStringArray()
	lines.append(_panel_header("milestones", "ЦЕЛИ [O]"))
	lines.append(RULE)
	var keys_v: Variant = status.get("goal_keys", null)
	var done_v: Variant = status.get("goal_done", null)
	var prog_v: Variant = status.get("goal_progress", null)
	var target_v: Variant = status.get("goal_target", null)
	if keys_v is Array and done_v is Array and prog_v is Array and target_v is Array:
		var keys: Array = keys_v
		var done: Array = done_v
		var prog: Array = prog_v
		var target: Array = target_v
		var limit: int = mini(mini(keys.size(), done.size()), mini(prog.size(), target.size()))
		var core_count := 10
		if status.has("goal_core_count") and status["goal_core_count"] != null:
			core_count = _int_of(status["goal_core_count"])
		if core_count <= 0:
			core_count = 10
		var core_rows: int = mini(core_count, limit)
		var done_core := 0
		for index in core_rows:
			if _truthy(done[index]):
				done_core += 1
		if status.has("sc_milestones_done") and status["sc_milestones_done"] != null:
			done_core = _int_of(status["sc_milestones_done"])
		lines.append(_fmt("ui.milestones.counter", {
			"done": str(done_core), "total": str(core_count),
		}, "основные {done}/{total}"))
		lines.append("")
		if limit <= 0:
			lines.append("  %s" % _t("ui.milestones.empty", "целей нет"))
			lines.append_array(_milestones_footer_lines(status))
			return "\n".join(lines)
		var current := -1
		if status.has("goal_current_index") and status["goal_current_index"] != null:
			current = _int_of(status["goal_current_index"])
		else:
			for index in core_rows:
				if not _truthy(done[index]):
					current = index
					break
		for index in core_rows:
			lines.append("  " + _goal_row(status, keys, done, prog, target, index, current))
		var core_complete: bool = core_rows >= core_count and done_core >= core_count
		if core_complete:
			lines.append("")
			lines.append(_t("ui.milestones.distant", "дальше:"))
			var distant_end: int = mini(limit, core_rows + 4)
			for index in range(core_count, distant_end):
				lines.append("  " + _goal_row(status, keys, done, prog, target, index, current))
			lines.append("")
			lines.append(_t("ui.milestones.all_core", "основные цели пройдены — игра продолжается, летопись пишется"))
		lines.append_array(_milestones_footer_lines(status))
		return "\n".join(lines)
	var texts_value: Variant = status.get("milestone_text", null)
	if texts_value is Array:
		# Старый статус (только алиасы): прежний вид 2 + N строк.
		lines.append("%s  %s" % [_t("ui.milestones.done", "выполнено"), _num_text(status, "sc_milestones_done", 0)])
		lines.append("")
		var texts: Array = texts_value
		if texts.is_empty():
			lines.append("  %s" % _t("ui.milestones.empty", "целей нет"))
			lines.append_array(_milestones_footer_lines(status))
			return "\n".join(lines)
		var legacy_done_value: Variant = status.get("milestone_done", null)
		var legacy_done: Array = []
		if legacy_done_value is Array:
			legacy_done = legacy_done_value
		for index in texts.size():
			var mark := "[ ]"
			if index < legacy_done.size() and _truthy(legacy_done[index]):
				mark = "[x]"
			lines.append("  %s %s" % [mark, _recent_text(texts[index])])
		lines.append_array(_milestones_footer_lines(status))
		return "\n".join(lines)
	lines.append("  " + _t("common.no_data", DASH + " (нет данных)"))
	lines.append_array(_milestones_footer_lines(status))
	return "\n".join(lines)


func _truthy(value: Variant) -> bool:
	if value == null:
		return false
	var kind := typeof(value)
	if kind == TYPE_BOOL:
		return bool(value)
	if kind == TYPE_INT or kind == TYPE_FLOAT:
		return int(value) != 0
	if kind == TYPE_STRING or kind == TYPE_STRING_NAME:
		var text := String(value).to_lower()
		return text == "1" or text == "true" or text == "yes" or text == "done"
	return false


## Панель J: хозяйство — фермы, еда/вода, едят, могилы, семьи/дети/рождения,
## беременности и очередь лечения (M36-UI-02), оборот еды/воды за сессию
## (M33-UI-06). Счётчики приходят из статуса
## (sc_food_produced/sc_food_eaten/sc_water_produced/sc_water_drunk), рост
## культур — среднее по грядкам sc_crop_growth (0..1, два знака). Труд
## (M40-UI-04): фермеры sc_farmers, пастухи sc_herders и фактор труда
## sc_labor_factor (0..1, два знака) стоят в секции производства/расхода.
## Отсутствующие ключи (sc_pregnancies/sc_treatment_queue/sc_farmers/...) —
## прочерк.
func _text_household(status: Dictionary) -> String:
	var lines := PackedStringArray()
	lines.append(_panel_header("household", "ХОЗЯЙСТВО [J]"))
	lines.append(RULE)
	lines.append("  %s  %s" % [_t("ui.household.farms", "фермы"), _num_text(status, "sc_farms", 0)])
	lines.append("  %s  %s" % [_t("ui.household.food", "еда"), _num_text(status, "sc_food", 0)])
	lines.append("  %s  %s" % [_t("ui.household.water", "вода"), _num_text(status, "sc_water", 0)])
	lines.append("  %s  %s" % [_t("ui.household.eating", "едят"), _num_text(status, "sc_eating", 0)])
	lines.append("  %s  %s" % [_t("ui.household.graves", "могил"), _num_text(status, "sc_graves", 0)])
	lines.append("  %s  %s" % [_t("ui.household.families", "семьи"), _num_text(status, "sc_families", 0)])
	lines.append("  %s  %s" % [_t("ui.household.children", "детей"), _num_text(status, "sc_children", 0)])
	lines.append("  %s  %s" % [_t("ui.household.births", "рождений"), _num_text(status, "sc_births", 0)])
	lines.append("  %s  %s" % [_t("ui.household.pregnancies", "беременные"), _num_text(status, "sc_pregnancies", 0)])
	lines.append("  %s  %s" % [_t("ui.household.treatment", "лечение"), _num_text(status, "sc_treatment_queue", 0)])
	lines.append("")
	# Приход/расход: пара «произведено / съедено (выпито)» в одной строке,
	# чтобы панель не разрасталась; рост культур — среднее по всем грядкам.
	lines.append(_t("ui.household.flow", "производство / расход"))
	lines.append("  %s  %s / %s" % [
		_t("ui.household.food", "еда"),
		_num_text(status, "sc_food_produced", 0),
		_num_text(status, "sc_food_eaten", 0),
	])
	lines.append("  %s  %s / %s" % [
		_t("ui.household.water", "вода"),
		_num_text(status, "sc_water_produced", 0),
		_num_text(status, "sc_water_drunk", 0),
	])
	lines.append("  %s  %s" % [_t("ui.household.crops", "культуры"), _num_text(status, "sc_crop_growth", 2)])
	# Труд (M40-UI-04): рабочие на фермах/скоте и общий фактор 0..1. Строки
	# живут в этой же секции, чтобы не заводить отдельный блок и не раздувать
	# панель; отсутствующие ключи дают прочерк через _num_text.
	lines.append("  %s  %s" % [_t("ui.household.farmers", "фермеры"), _num_text(status, "sc_farmers", 0)])
	lines.append("  %s  %s" % [_t("ui.household.herders", "пастухи"), _num_text(status, "sc_herders", 0)])
	lines.append("  %s  %s" % [_t("ui.household.labor", "труд"), _num_text(status, "sc_labor_factor", 2)])
	if not _all_present(status, HOUSEHOLD_FLOW_KEYS):
		lines.append("")
		lines.append(_t("ui.household.missing", DASH + " — счётчиков нет или ключ не отдан"))
	return "\n".join(lines)


## Панель L: правосудие — дела, приговоры, убийства, заключённые и изгнанные.
## Все ключи необязательны: до мержа sim/main они показываются прочерком.
## D-009/D-014: тело панели L остаётся hardcoded ru (ключей ui.justice.* нет).
func _text_justice(status: Dictionary) -> String:
	var lines := PackedStringArray()
	lines.append(_panel_header("justice", "ПРАВОСУДИЕ [L]"))
	lines.append(RULE)
	lines.append("  дела        %s" % _num_text(status, "sc_justice_cases", 0))
	lines.append("  приговоры   %s" % _num_text(status, "sc_verdicts", 0))
	lines.append("  убийства    %s" % _num_text(status, "sc_murders", 0))
	lines.append("  заключённые %s" % _num_text(status, "sc_prisoners", 0))
	lines.append("  изгнаны     %s" % _num_text(status, "sc_exiled", 0))
	return "\n".join(lines)


## Панель P: животные — живые, приручённые, продукция (молоко/яйца) и число
## успешных атак за сессию. Новые строки покрытия/корма/выпаса показываются
## только при наличии соответствующих ключей статуса (M47-D-013).
func _text_animals(status: Dictionary) -> String:
	var lines := PackedStringArray()
	lines.append(_panel_header("animals", "ЖИВОТНЫЕ [P]"))
	lines.append(RULE)
	lines.append("  %s  %s" % [_t("ui.animals.total", "всего"), _num_text(status, "sc_animals", 0)])
	lines.append("  %s  %s" % [_t("ui.animals.tamed", "приручено"), _num_text(status, "sc_tamed", 0)])
	lines.append("  %s  %s" % [_t("ui.animals.milk", "молоко"), _num_text(status, "sc_milk", 0)])
	lines.append("  %s  %s" % [_t("ui.animals.eggs", "яйца"), _num_text(status, "sc_eggs", 0)])
	lines.append("  %s  %s" % [_t("ui.animals.attacks", "атак"), _num_text(status, "sc_animal_attacks", 0)])
	if status.has("sc_herd_covered"):
		lines.append("  %s  %s" % [_t("ui.animals.covered", "покрыто"), _num_text(status, "sc_herd_covered", 0)])
	if status.has("sc_herd_feed"):
		lines.append("  %s  %s" % [_t("ui.animals.feed", "корм"), _num_text(status, "sc_herd_feed", 0)])
	if status.has("sc_grazed"):
		lines.append("  %s  %s" % [_t("ui.animals.pasture", "выпас"), _num_text(status, "sc_grazed", 0)])
	return "\n".join(lines)


## Панель I: культура — дневной бонус (очки настроения) и число праздников.
## D-009/D-014: тело панели I остаётся hardcoded ru (ключей ui.culture.* нет).
func _text_culture(status: Dictionary) -> String:
	var lines := PackedStringArray()
	lines.append(_panel_header("culture", "КУЛЬТУРА [I]"))
	lines.append(RULE)
	# Бонус культуры — дробные очки настроения, поэтому один знак после запятой.
	lines.append("  бонус      %s" % _num_text(status, "sc_culture_bonus", 1))
	lines.append("  праздники  %s" % _num_text(status, "sc_festivals", 0))
	return "\n".join(lines)


## Панель Q: имя, тон и текст реплики жителя (M35-UI-01). Реплику отдаёт
## main.gd через get_dialogue(); панель хранит последний Dictionary, поэтому
## update_status не дёргает хост каждый кадр. Длинный текст переносится по
## словам — Label с AUTOWRAP_OFF иначе уезжает за плашку.
func _text_dialogue() -> String:
	var lines := PackedStringArray()
	lines.append(_panel_header("dialogue", "РАЗГОВОР [Q]"))
	lines.append(RULE)
	if _dialogue.is_empty():
		lines.append("  %s" % _dialogue_note_text())
		return "\n".join(lines)
	var default_resident := _t("ui.dialogue.resident", "житель")
	var name_text := str(_dialogue.get("name", default_resident))
	var index: int = _int_of(_dialogue.get("index", 0))
	lines.append("%s  ·  #%d" % [name_text, index + 1])
	var tone_text := _dialogue_tone_text(str(_dialogue.get("tone", "")))
	if tone_text != "":
		lines.append("%s: %s" % [_t("ui.dialogue.tone", "тон"), tone_text])
	lines.append("")
	for part in _wrap_text(str(_dialogue.get("text", "")), DIALOGUE_WRAP_CHARS):
		lines.append("  %s" % part)
	lines.append("")
	lines.append(_t("ui.dialogue.next", "Q — следующий житель"))
	return "\n".join(lines)


## Текст-заглушка панели Q по ключу-суффиксу _dialogue_note (none/
## unavailable/silent), переводится при отрисовке под текущий язык.
func _dialogue_note_text() -> String:
	var key := _dialogue_note
	if key == "":
		key = "none"
	var fallback := {
		"none": "нет собеседника",
		"unavailable": "диалоги недоступны",
		"silent": "житель молчит",
	}
	return _t("ui.dialogue." + key, str(fallback.get(key, fallback["none"])))


## Запрос следующей реплики у хоста (M35-INT-01). Пока get_dialogue() нет,
## панель показывает заглушку «диалоги недоступны» и не падает.
func _fetch_dialogue() -> void:
	_dialogue = {}
	if _host == null or not is_instance_valid(_host) or not _host.has_method("get_dialogue"):
		_dialogue_note = "unavailable"
		return
	var value: Variant = _host.get_dialogue()
	if not (value is Dictionary):
		_dialogue_note = "unavailable"
		return
	var reply: Dictionary = value
	if reply.is_empty():
		_dialogue_note = "none"
		return
	var name_text := _reply_text(reply, "name")
	var line_text := _reply_text(reply, "text")
	if line_text == "":
		_dialogue_note = "silent"
		return
	if name_text == "":
		name_text = _t("ui.dialogue.resident", "житель")
	_dialogue_note = ""
	_dialogue = {
		"name": name_text,
		"text": line_text,
		"tone": _reply_text(reply, "tone"),
		"index": _int_of(reply.get("index", 0)),
	}


## Поле реплики как строка; отсутствующий/чужой ключ — пустая строка.
func _reply_text(reply: Dictionary, key: String) -> String:
	if not reply.has(key) or reply[key] == null:
		return ""
	return str(reply[key]).strip_edges()


## Тон реплики из ui.dialogue.tone.<tone> (фолбэк — русская подпись
## DIALOGUE_TONES); неизвестный тон показываем как есть.
func _dialogue_tone_text(raw: String) -> String:
	var key := raw.to_lower()
	if DIALOGUE_TONES.has(key):
		return _t("ui.dialogue.tone." + key, str(DIALOGUE_TONES[key]))
	return raw


## Перенос текста реплики по словам в строки не длиннее width глифов.
## Слишком длинные слова (без пробелов) режутся принудительно.
func _wrap_text(body: String, width: int) -> PackedStringArray:
	var lines := PackedStringArray()
	var source := body.strip_edges()
	if source == "":
		return lines
	if width <= 0:
		lines.append(source)
		return lines
	var current := ""
	for word in source.split(" ", false):
		var piece := str(word)
		while piece.length() > width:
			if current != "":
				lines.append(current)
				current = ""
			lines.append(piece.substr(0, width))
			piece = piece.substr(width)
		if piece == "":
			continue
		if current == "":
			current = piece
		elif current.length() + 1 + piece.length() <= width:
			current += " " + piece
		else:
			lines.append(current)
			current = piece
	if current != "":
		lines.append(current)
	return lines


func _text_minimap(status: Dictionary) -> String:
	var slice: int = _slice_of(status)
	var camera_shown: bool = _has_value(status, "camera_x") and _has_value(status, "camera_y")
	var cam_x: int = _int_of(status.get("camera_x", 0))
	var cam_y: int = _int_of(status.get("camera_y", 0))
	# Сетка 60×24 и склейка строк — самая дорогая часть оверлея. Ключ кэша:
	# срез, камера, тик симуляции, seed, длины массивов и отпечатки точек.
	# Отпечатки ловят смену состояния/load/start_demo при совпавшем тике и
	# длине (иначе после загрузки можно было получить старую сетку). Пока
	# ключ тот же — отдаём прошлый текст (M46-UI-01, M47-UI-FOLLOWUP);
	# поэлементного дампа позиций и пересборки сетки каждый кадр нет.
	var tick: int = _int_of(status.get("tick", -2147483647))
	var seed_value: int = _int_of(status.get("seed", -2147483647))
	var language := _language_code(status)
	var residents_len: int = _array_len(status, "residents")
	var raiders_len: int = _array_len(status, "raiders")
	var residents_stamp: int = _array_stamp(status, "residents")
	var raiders_stamp: int = _array_stamp(status, "raiders")
	if (_minimap_cache != "" and slice == _minimap_slice and cam_x == _minimap_cam_x
			and cam_y == _minimap_cam_y and camera_shown == _minimap_camera_shown
			and tick == _minimap_tick and seed_value == _minimap_seed
			and language == _minimap_language
			and residents_len == _minimap_residents_len
			and raiders_len == _minimap_raiders_len
			and residents_stamp == _minimap_residents_stamp
			and raiders_stamp == _minimap_raiders_stamp):
		return _minimap_cache
	var cells: Array = _empty_grid()
	var residents: int = _place_points(cells, status, "residents", MINIMAP_RESIDENT, slice, cam_x, cam_y, camera_shown)
	var raiders: int = _place_points(cells, status, "raiders", MINIMAP_RAIDER, slice, cam_x, cam_y, camera_shown)
	if camera_shown:
		var line: Array = cells[MINIMAP_ROWS / 2]
		line[MINIMAP_COLUMNS / 2] = MINIMAP_CAMERA

	var lines := PackedStringArray()
	lines.append("%s · z=%s · %s · Esc" % [
		_t("panel.minimap", "МИНИ-КАРТА [M]"), str(slice),
		_fmt("ui.minimap.scale", {"scale": str(MINIMAP_SCALE)}, "масштаб {scale} тайла/глиф"),
	])
	for row in cells:
		var glyphs: PackedStringArray = PackedStringArray()
		for cell in (row as Array):
			glyphs.append(str(cell))
		lines.append("".join(glyphs))
	lines.append(_fmt("ui.minimap.legend", {
		"camera": MINIMAP_CAMERA, "resident": MINIMAP_RESIDENT,
		"residents": str(residents), "raider": MINIMAP_RAIDER,
		"raiders": str(raiders),
	}, "{camera} центр · {resident} жители ({residents}) · {raider} рейдеры ({raiders})"))
	if not camera_shown:
		lines.append(_t("ui.minimap.no_camera", DASH + " камера не отдана — сетка пустая"))
	var text := "\n".join(lines)
	_minimap_slice = slice
	_minimap_cam_x = cam_x
	_minimap_cam_y = cam_y
	_minimap_camera_shown = camera_shown
	_minimap_tick = tick
	_minimap_seed = seed_value
	_minimap_language = language
	_minimap_residents_len = residents_len
	_minimap_raiders_len = raiders_len
	_minimap_residents_stamp = residents_stamp
	_minimap_raiders_stamp = raiders_stamp
	_minimap_cache = text
	return text


## Длина массива точек status[key] для дешёвого ключа кэша мини-карты; не массив — -1.
func _array_len(status: Dictionary, key: String) -> int:
	var value: Variant = status.get(key, null)
	if not (value is Array):
		return -1
	return (value as Array).size()


## Отпечаток массива точек status[key] для ключа кэша мини-карты; не массив — 0.
func _array_stamp(status: Dictionary, key: String) -> int:
	var value: Variant = status.get(key, null)
	if not (value is Array):
		return 0
	return _points_stamp(value as Array)


## Сетка 60×24 из фоновых глифов; ячейки меняются точками юнитов.
func _empty_grid() -> Array:
	var cells: Array = []
	for row in MINIMAP_ROWS:
		var line: Array = []
		line.resize(MINIMAP_COLUMNS)
		line.fill(MINIMAP_BACKGROUND)
		cells.append(line)
	return cells


## Кладёт позиции из status[key] в сетку вокруг камеры. z сравнивается со
## срезом: жители других слоёв в кадр не попадают. Возвращает число точек,
## реально поставленных в сетку (за пределами кадра — не считаются).
func _place_points(cells: Array, status: Dictionary, key: String, glyph: String,
		slice: int, cam_x: int, cam_y: int, camera_shown: bool) -> int:
	if not camera_shown:
		return 0
	var positions: Variant = status.get(key, null)
	if not (positions is Array):
		return 0
	var half_col: int = MINIMAP_COLUMNS / 2
	var half_row: int = MINIMAP_ROWS / 2
	var placed: int = 0
	for value in (positions as Array):
		var parsed: Variant = _pos_of(value)
		if parsed == null:
			continue
		var pos: Vector3i = parsed
		if pos.z != slice:
			continue
		var col: int = half_col + int(floor(float(pos.x - cam_x) / float(MINIMAP_SCALE)))
		var row: int = half_row + int(floor(float(pos.y - cam_y) / float(MINIMAP_SCALE)))
		if col < 0 or row < 0 or col >= MINIMAP_COLUMNS or row >= MINIMAP_ROWS:
			continue
		var line: Array = cells[row]
		var current: String = str(line[col])
		# Рейдер важнее жителя, камера важнее всех (ставится после).
		if current == MINIMAP_CAMERA or current == MINIMAP_RAIDER:
			continue
		line[col] = glyph
		placed += 1
	return placed


## Vector3i/Vector3/[x,y,z] из статуса; null — элемент чужого формата.
func _pos_of(value: Variant) -> Variant:
	var kind := typeof(value)
	if kind == TYPE_VECTOR3I:
		return value
	if kind == TYPE_VECTOR3:
		var pos_f: Vector3 = value
		return Vector3i(int(round(pos_f.x)), int(round(pos_f.y)), int(round(pos_f.z)))
	if kind == TYPE_ARRAY:
		var parts: Array = value
		if parts.size() >= 2:
			var z := 0
			if parts.size() >= 3:
				z = _int_of(parts[2])
			return Vector3i(_int_of(parts[0]), _int_of(parts[1]), z)
	return null


func _has_value(status: Dictionary, key: String) -> bool:
	return status.has(key) and status[key] != null


## Срез z: из статуса, иначе последний переданный видом (AsciiView.slice_z).
func _slice_of(status: Dictionary) -> int:
	if _has_value(status, "slice_z"):
		return _int_of(status["slice_z"])
	return _slice_z


func _int_of(value: Variant) -> int:
	var kind := typeof(value)
	if kind == TYPE_INT or kind == TYPE_BOOL:
		return int(value)
	if kind == TYPE_FLOAT:
		return int(round(float(value)))
	if kind == TYPE_STRING or kind == TYPE_STRING_NAME:
		var text := String(value)
		if text.is_valid_int():
			return int(text)
	return 0


## Панель H (M47-UI-PANELS-01): [ПЕРВЫЕ ШАГИ] — чек-лист 7 шагов обучения
## (виден всегда как памятка; пустой tutorial_keys даёт «—»), затем секции
## help.*, строка F9 — язык RU/EN, все 18 пар панелей и подвал прокрутки.
## Последняя строка (help.footer.wheel) достижима PgDn/End.
func _text_help(status: Dictionary) -> String:
	var lines := PackedStringArray()
	lines.append(_panel_header("help", "СПРАВКА [H]"))
	lines.append(RULE)
	lines.append(_t("help.section.steps", "[ПЕРВЫЕ ШАГИ]"))
	var tutorial_rows := 0
	var tkeys: Array = []
	var tdone: Array = []
	var tprog: Array = []
	var ttarg: Array = []
	var tkeys_v: Variant = status.get("tutorial_keys", null)
	var tdone_v: Variant = status.get("tutorial_done", null)
	var tprog_v: Variant = status.get("tutorial_progress", null)
	var ttarg_v: Variant = status.get("tutorial_target", null)
	if tkeys_v is Array and tdone_v is Array and tprog_v is Array and ttarg_v is Array:
		tkeys = tkeys_v
		tdone = tdone_v
		tprog = tprog_v
		ttarg = ttarg_v
		tutorial_rows = mini(mini(tkeys.size(), tdone.size()), mini(tprog.size(), ttarg.size()))
	if tutorial_rows <= 0:
		lines.append("  " + _t("help.steps_empty", DASH))
	else:
		for index in tutorial_rows:
			var mark := "[x]" if _truthy(tdone[index]) else "[ ]"
			var step_key := str(tkeys[index])
			var step_title := _t("tutorial." + step_key + ".title", step_key)
			lines.append("  %s %d. %s %d/%d" % [
				mark, index + 1, step_title, _int_of(tprog[index]), _int_of(ttarg[index]),
			])
	lines.append("")
	lines.append(_t("help.section.camera", "[КАМЕРА И КУРСОР]"))
	lines.append("  " + _t("help.camera.pan", "стрелки — панорама"))
	lines.append("  " + _t("help.camera.pan_mouse", "MMB / RMB — панорама мышью"))
	lines.append("  " + _t("help.camera.zoom", "Ctrl/Shift+колесо — размер карты"))
	lines.append("  " + _t("help.camera.hover", "наведение — тайл под курсором"))
	lines.append("")
	lines.append(_t("help.section.commands", "[ПРИКАЗЫ]"))
	lines.append("  " + _t("help.command.dig", "ЛКМ / D — копать"))
	lines.append("  " + _t("help.command.dig_chop", "1 / 2 — копать / рубить"))
	lines.append("  " + _t("help.command.build_remove", "3 / 4 — стена / снести"))
	lines.append("  " + _t("help.command.door_floor", "5 / 6 — дверь / пол"))
	lines.append("  " + _t("help.command.stair_farm", "7 / 8 — лестница / ферма"))
	lines.append("  " + _t("help.command.cancel", "0 / Esc — отменить режим"))
	lines.append("  " + _t("help.command.drag", "драг ЛКМ — прямоугольник"))
	lines.append("")
	lines.append(_t("help.section.time", "[ВРЕМЯ, СЕЙВ, СОБЫТИЯ]"))
	lines.append("  " + _t("help.time.pause", "Space — пауза"))
	lines.append("  " + _t("help.time.speed", "+ / - — скорость"))
	lines.append("  " + _t("help.time.save_load", "S / Shift+L — сохранить / загрузить"))
	lines.append("  " + _t("help.time.slice", "[ / ] — срез по z"))
	lines.append("  " + _t("help.time.raid", "R — рейд"))
	lines.append("  " + _t("help.time.event", "F1 / F2 — принять / отказать"))
	lines.append("  " + _t("help.time.sound", "F10 — звук вкл/выкл"))
	lines.append("  " + _t("help.language", "F9 — язык RU/EN"))
	lines.append("")
	lines.append(_t("help.section.panels", "[ПАНЕЛИ]"))
	lines.append(_help_panel_row("U", _t("ui.menu.residents", "жители"), "K", _t("ui.menu.jobs", "работы")))
	lines.append(_help_panel_row("E", _t("ui.menu.power", "энергия"), "V", _t("ui.menu.health", "здоровье")))
	lines.append(_help_panel_row("C", _t("ui.menu.chronicle", "хроника"), "F", _t("ui.menu.production", "производство")))
	lines.append(_help_panel_row("G", _t("ui.menu.colony", "колония"), "Y", _t("ui.menu.legends", "легенды")))
	lines.append(_help_panel_row("M", _t("ui.menu.minimap", "карта"), "N", _t("ui.menu.journal", "журнал")))
	lines.append(_help_panel_row("T", _t("ui.menu.trade", "торговля"), "O", _t("ui.menu.milestones", "цели")))
	lines.append(_help_panel_row("J", _t("ui.menu.household", "хозяйство"), "L", _t("ui.menu.justice", "правосудие")))
	lines.append(_help_panel_row("P", _t("ui.menu.animals", "животные"), "I", _t("ui.menu.culture", "культура")))
	lines.append(_help_panel_row("Q", _t("ui.menu.dialogue", "разговор"), "H", _t("ui.menu.help", "помощь")))
	lines.append("")
	lines.append(_t("help.footer.tab", "Tab/Shift+Tab  панель вперёд/назад"))
	lines.append(_t("help.footer.scroll", "PgUp/PgDn      прокрутка · Home/End"))
	lines.append(_t("help.footer.wheel", "колесо         прокрутка панели"))
	return "\n".join(lines)


## Дополнение строки пробелами до ширины (моноширинный столбец справки).
func _pad_text(text: String, width: int) -> String:
	if text.length() >= width:
		return text
	return text + " ".repeat(width - text.length())


## Строка справки с выровненным столбцом клавиш (моноширинный шрифт).
func _help_line(key: String, label: String) -> String:
	return "  %s %s" % [_pad_text(key, 16), label]


## Две панели в одной строке справки: 18 хоткеев влезают в 9 строк.
func _help_panel_row(key1: String, label1: String, key2: String, label2: String) -> String:
	var left := _pad_text("%s %s" % [key1, label1], 17)
	return "  %s%s %s" % [left, key2, label2]


## --- чтение статуса --------------------------------------------------------

## Число из Dictionary как строка; отсутствующий/чужой ключ — прочерк. Нужно,
## чтобы панель не падала на статусе без sc_* (системы ещё не подняты).
## decimals: 0 — целое, 1–2 — знаки после запятой (больше панели не нужны;
## 2 используются для роста культур sc_crop_growth).
func _num_text(status: Dictionary, key: String, decimals: int) -> String:
	if not status.has(key):
		return DASH
	var value: Variant = status[key]
	if value == null:
		return DASH
	var kind := typeof(value)
	if kind == TYPE_INT or kind == TYPE_BOOL:
		if decimals <= 0:
			return str(int(value))
		return _fixed_text(float(value), decimals)
	if kind == TYPE_FLOAT:
		return _fixed_text(float(value), decimals)
	return DASH


## Число с фиксированным числом знаков: 0/1/2 (см. _num_text).
func _fixed_text(value: float, decimals: int) -> String:
	if decimals <= 0:
		return "%.0f" % value
	if decimals == 1:
		return "%.1f" % value
	return "%.2f" % value


func _unit_text(status: Dictionary, key: String, decimals: int, unit: String) -> String:
	var text := _num_text(status, key, decimals)
	if text == DASH:
		return DASH
	return text + unit


## Все ли ключи реально отданы (нет ключа или null) — гейт для прочерк-пояснения.
func _all_present(status: Dictionary, keys: Array) -> bool:
	for key in keys:
		if not status.has(key) or status[key] == null:
			return false
	return true


## Доля 0..1 из статуса как проценты: 0.87 -> "87%". Нет ключа — прочерк.
func _ratio_text(status: Dictionary, key: String) -> String:
	if not status.has(key):
		return DASH
	var value: Variant = status[key]
	if value == null:
		return DASH
	var kind := typeof(value)
	if kind == TYPE_INT or kind == TYPE_FLOAT or kind == TYPE_BOOL:
		return "%.0f%%" % (float(value) * 100.0)
	return DASH


## Элемент history_recent как строка; null — прочерк.
func _recent_text(value: Variant) -> String:
	if value == null:
		return DASH
	return str(value)


## Список последних записей: "  1. текст", прочерк без данных. Все записи
## попадают в тело (лимит снят — окно панели само отдаст нужный срез);
## общий для хроники (C), легенд (Y) и журнала (N).
func _recent_lines(value: Variant) -> PackedStringArray:
	var lines := PackedStringArray()
	if not (value is Array):
		lines.append("  %s" % DASH)
		return lines
	var entries: Array = value
	if entries.is_empty():
		lines.append("  %s" % DASH)
		return lines
	for index in entries.size():
		lines.append("  %d. %s" % [index + 1, _recent_text(entries[index])])
	return lines


## Последняя смерть из event_log как есть; нет смерти/ключа — прочерк.
func _last_event_note(status: Dictionary) -> String:
	var value: Variant = status.get("event_log", null)
	if not (value is Array):
		return DASH
	var entries: Array = value
	if entries.is_empty():
		return DASH
	for index in range(entries.size() - 1, -1, -1):
		var text := _recent_text(entries[index])
		if text == DASH:
			continue
		var lower := text.to_lower()
		if (lower.find("умер") != -1 or lower.find("погиб") != -1
				or lower.find("death") != -1 or lower.find("died") != -1):
			return text
	return DASH


## io-сообщение моста: путь сохранения бывает длинным, поэтому обрезаем по
## глифам — панель не должна вылезать за плашку.
func _io_text(status: Dictionary) -> String:
	if not _has_value(status, "io"):
		return DASH
	var text := str(status["io"])
	if text.length() <= IO_MAX_CHARS:
		return text
	return text.substr(0, IO_MAX_CHARS - 1) + "…"


func _residents_count(status: Dictionary) -> String:
	var count := _num_text(status, "sc_residents", 0)
	if count != DASH:
		return count
	var positions: Variant = status.get("residents", null)
	if positions is Array:
		var residents: Array = positions
		return str(residents.size())
	return DASH


func _vec_text(value: Variant) -> String:
	var kind := typeof(value)
	if kind == TYPE_VECTOR3I:
		var pos_i: Vector3i = value
		return "x=%d y=%d z=%d" % [pos_i.x, pos_i.y, pos_i.z]
	if kind == TYPE_VECTOR3:
		var pos_f: Vector3 = value
		return "x=%.0f y=%.0f z=%.0f" % [pos_f.x, pos_f.y, pos_f.z]
	if kind == TYPE_ARRAY:
		var parts: Array = value
		if parts.size() >= 3:
			return "x=%s y=%s z=%s" % [str(parts[0]), str(parts[1]), str(parts[2])]
	return DASH
