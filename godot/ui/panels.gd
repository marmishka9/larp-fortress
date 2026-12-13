extends Control
## Оверлеи-панели «Глубины»: жители (U), работы (K), энергия/добыча (E),
## здоровье (V), хроника (C), производство (F), колония (G), легенды (Y),
## справка (?/H), M8-UI-02 / M11-UI-03 / M11-UI-05 / M11-UI-06 / M11-UI-07.
##
## Зона: godot/ui/** . Панели — только отображение Dictionary из
## NeonDepths.get_status(); игровое состояние не хранится и не меняется.
##
## Ввод: панели перехватывают только свои клавиши (U/K/E/V/C/F/G/Y/H/?) и Esc. WASD,
## стрелки, пробел, +/-, [ ], S/L и мышь уходят дальше как раньше. Overlay
## имеет mouse_filter=IGNORE, поэтому ЛКМ по карте работает и под панелью.

const FONT_NAMES := ["Menlo", "DejaVu Sans Mono", "Consolas", "Courier New", "monospace"]
const PANEL_WIDTH := 380.0
const FONT_SIZE := 16
const DASH := "—"
const RULE := "------------------------------"
const MAX_RESIDENTS_LINES := 14
const MAX_HISTORY_LINES := 5
const MAX_LEGEND_LINES := 5
## Ключи панели E: если хотя бы один не отдан, внизу печатается прочерк-пояснение.
const POWER_KEYS := [
	"sc_power_gen", "sc_power_demand", "sc_power_served", "sc_battery_pct",
	"sc_mined_items", "sc_mined_litres", "sc_mining_working", "sc_belt_items",
]

## Имя открытой панели: "", "residents", "jobs", "power", "health",
## "chronicle", "production", "colony", "legends" или "help".
var active: String = ""

var _sim: Object = null
var _font: Font = null
var _panel: PanelContainer = null
var _label: Label = null
var _last_text: String = ""


func _ready() -> void:
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	set_anchors_preset(Control.PRESET_FULL_RECT)
	_font = SystemFont.new()
	(_font as SystemFont).font_names = PackedStringArray(FONT_NAMES)
	_build()


## Связывается из AsciiView.setup(): sim нужен только для чтения статуса при
## открытии панели, шрифт — чтобы не дублировать моноширинный подбор.
func setup(sim: Object, font: Font = null) -> void:
	_sim = sim
	if font != null:
		_font = font
		if _label != null:
			_label.add_theme_font_override("font", _font)


func is_open() -> bool:
	return active != ""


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
	return false


func toggle(panel: String) -> void:
	if active == panel:
		close()
		return
	active = panel
	_last_text = ""
	if _panel != null:
		_panel.visible = true
	_render({})


func close() -> void:
	active = ""
	_last_text = ""
	if _panel != null:
		_panel.visible = false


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
	var style := StyleBoxFlat.new()
	style.bg_color = Color(0.03, 0.05, 0.07, 0.94)
	style.border_color = Color(0.25, 0.75, 0.80, 0.85)
	style.set_border_width_all(1)
	style.set_corner_radius_all(4)
	style.set_content_margin_all(12.0)
	_panel.add_theme_stylebox_override("panel", style)

	_label = Label.new()
	_label.name = "Text"
	_label.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_label.autowrap_mode = TextServer.AUTOWRAP_OFF
	_label.vertical_alignment = VERTICAL_ALIGNMENT_TOP
	_label.add_theme_font_size_override("font_size", FONT_SIZE)
	_label.add_theme_color_override("font_color", Color(0.75, 0.95, 0.90))
	if _font != null:
		_label.add_theme_font_override("font", _font)
	_panel.add_child(_label)


func _render(status: Dictionary) -> void:
	if _label == null or active == "":
		return
	var data: Dictionary = status
	if data.is_empty() and _sim != null and _sim.has_method("get_status"):
		var fetched: Variant = _sim.get_status()
		if fetched is Dictionary:
			data = fetched
	var text := ""
	if active == "residents":
		text = _text_residents(data)
	elif active == "jobs":
		text = _text_jobs(data)
	elif active == "power":
		text = _text_power(data)
	elif active == "health":
		text = _text_health(data)
	elif active == "chronicle":
		text = _text_chronicle(data)
	elif active == "production":
		text = _text_production(data)
	elif active == "colony":
		text = _text_colony(data)
	elif active == "legends":
		text = _text_legends(data)
	elif active == "help":
		text = _text_help()
	if text == _last_text:
		return
	_last_text = text
	_label.text = text


## --- текст панелей ---------------------------------------------------------

func _text_residents(status: Dictionary) -> String:
	var lines := PackedStringArray()
	lines.append("ЖИТЕЛИ [U] · Esc закрыть")
	lines.append(RULE)
	lines.append("всего %s · рейдеры %s · объекты %s" % [
		_residents_count(status), _num_text(status, "sc_raiders", 0),
		_num_text(status, "sc_props", 0),
	])
	lines.append("")
	lines.append("потребности (среднее):")
	lines.append("  голод %s · жажда %s" % [
		_num_text(status, "sc_hunger", 1), _num_text(status, "sc_thirst", 1),
	])
	lines.append("  сон %s · стресс %s" % [
		_num_text(status, "sc_sleep", 1), _num_text(status, "sc_stress", 1),
	])
	lines.append("")
	lines.append("позиции:")
	var positions: Variant = status.get("residents", null)
	if not (positions is Array):
		lines.append("  %s (нет данных)" % DASH)
		return "\n".join(lines)
	var residents: Array = positions
	if residents.is_empty():
		lines.append("  нет жителей")
		return "\n".join(lines)
	var shown: int = mini(residents.size(), MAX_RESIDENTS_LINES)
	for index in shown:
		lines.append("  %2d  %s" % [index + 1, _vec_text(residents[index])])
	if residents.size() > shown:
		lines.append("  … ещё %d" % (residents.size() - shown))
	return "\n".join(lines)


func _text_jobs(status: Dictionary) -> String:
	var lines := PackedStringArray()
	lines.append("РАБОТЫ [K] · Esc закрыть")
	lines.append(RULE)
	lines.append("в очереди  %s" % _num_text(status, "sc_jobs", 0))
	lines.append("выполнено  %s" % _num_text(status, "sc_completed_jobs", 0))
	lines.append("")
	lines.append("копаний    %s" % _num_text(status, "dig_count", 0))
	lines.append("")
	lines.append("D — копать в центре кадра,")
	lines.append("ЛКМ — копать под курсором.")
	return "\n".join(lines)


func _text_power(status: Dictionary) -> String:
	var lines := PackedStringArray()
	lines.append("ЭНЕРГИЯ / ДОБЫЧА [E] · Esc закрыть")
	lines.append(RULE)
	lines.append("энергия")
	lines.append("  генерация  %s" % _unit_text(status, "sc_power_gen", 0, " W"))
	lines.append("  спрос      %s" % _unit_text(status, "sc_power_demand", 0, " W"))
	lines.append("  покрыто    %s" % _unit_text(status, "sc_power_served", 0, " W"))
	lines.append("  батарея    %s" % _unit_text(status, "sc_battery_pct", 0, "%"))
	lines.append("")
	lines.append("добыча")
	lines.append("  предметы   %s" % _num_text(status, "sc_mined_items", 0))
	lines.append("  литры      %s" % _unit_text(status, "sc_mined_litres", 1, " L"))
	lines.append("  работают   %s" % _num_text(status, "sc_mining_working", 0))
	lines.append("")
	lines.append("ленты")
	lines.append("  предметы   %s" % _num_text(status, "sc_belt_items", 0))
	if not _all_present(status, POWER_KEYS):
		lines.append("")
		lines.append("%s — системы нет или ключ не отдан" % DASH)
	return "\n".join(lines)


func _text_health(status: Dictionary) -> String:
	var lines := PackedStringArray()
	lines.append("ЗДОРОВЬЕ [V] · Esc закрыть")
	lines.append(RULE)
	lines.append("раненых    %s" % _num_text(status, "sc_wounded", 0))
	lines.append("леченых    %s" % _num_text(status, "sc_treated", 0))
	lines.append("погибших   %s" % _num_text(status, "sc_deaths", 0))
	lines.append("")
	lines.append("среднее здоровье  %s" % _ratio_text(status, "sc_health_avg"))
	return "\n".join(lines)


func _text_chronicle(status: Dictionary) -> String:
	var lines := PackedStringArray()
	lines.append("ХРОНИКА [C] · Esc закрыть")
	lines.append(RULE)
	lines.append("событий    %s" % _num_text(status, "history_events", 0))
	lines.append("лет        %s" % _num_text(status, "history_years", 0))
	lines.append("фракций    %s" % _num_text(status, "history_factions", 0))
	lines.append("поселений  %s" % _num_text(status, "history_settlements", 0))
	lines.append("войн       %s" % _num_text(status, "history_wars", 0))
	lines.append("эпидемий   %s" % _num_text(status, "history_plagues", 0))
	lines.append("")
	lines.append("последние события:")
	var recent: Variant = status.get("history_recent", null)
	if not (recent is Array):
		lines.append("  %s" % DASH)
		return "\n".join(lines)
	var events: Array = recent
	if events.is_empty():
		lines.append("  %s" % DASH)
		return "\n".join(lines)
	var shown: int = mini(events.size(), MAX_HISTORY_LINES)
	for index in shown:
		lines.append("  %d. %s" % [index + 1, _recent_text(events[index])])
	if events.size() > shown:
		lines.append("  … ещё %d" % (events.size() - shown))
	return "\n".join(lines)


func _text_production(status: Dictionary) -> String:
	var lines := PackedStringArray()
	lines.append("ПРОИЗВОДСТВО [F] · Esc закрыть")
	lines.append(RULE)
	lines.append("энергия")
	lines.append("  генерация  %s" % _unit_text(status, "sc_power_gen", 0, " W"))
	lines.append("  спрос      %s" % _unit_text(status, "sc_power_demand", 0, " W"))
	lines.append("  покрыто    %s" % _unit_text(status, "sc_power_served", 0, " W"))
	lines.append("  батарея    %s" % _unit_text(status, "sc_battery_pct", 0, "%"))
	lines.append("")
	lines.append("добыча")
	lines.append("  предметы   %s" % _num_text(status, "sc_mined_items", 0))
	lines.append("  литры      %s" % _unit_text(status, "sc_mined_litres", 1, " L"))
	lines.append("  работают   %s" % _num_text(status, "sc_mining_working", 0))
	lines.append("")
	lines.append("лента и плавка")
	lines.append("  на ленте   %s" % _num_text(status, "sc_belt_items", 0))
	lines.append("  руда       %s" % _num_text(status, "sc_stock_ore", 0))
	lines.append("  слитки     %s" % _num_text(status, "sc_stock_bars", 0))
	lines.append("  выплавлено %s" % _num_text(status, "sc_bars_smelted", 0))
	lines.append("  печи       %s" % _num_text(status, "sc_smelters", 0))
	return "\n".join(lines)


func _text_colony(status: Dictionary) -> String:
	var lines := PackedStringArray()
	lines.append("КОЛОНИЯ [G] · Esc закрыть")
	lines.append(RULE)
	lines.append("население")
	lines.append("  всего      %s" % _num_text(status, "sc_population", 0))
	lines.append("  лимит      %s" % _num_text(status, "sc_population_cap", 0))
	lines.append("  мигранты   %s" % _num_text(status, "sc_migrants", 0))
	lines.append("")
	lines.append("запасы")
	lines.append("  еда        %s" % _num_text(status, "sc_food", 0))
	lines.append("  вода       %s" % _num_text(status, "sc_water", 0))
	lines.append("  кормлений  %s" % _num_text(status, "sc_fed", 0))
	lines.append("  питей      %s" % _num_text(status, "sc_watered", 0))
	lines.append("")
	lines.append("состояние")
	lines.append("  голодают   %s" % _num_text(status, "sc_starving", 0))
	lines.append("  обезвожены %s" % _num_text(status, "sc_dehydrated", 0))
	lines.append("  истощены   %s" % _num_text(status, "sc_exhausted", 0))
	lines.append("")
	lines.append("здоровье")
	lines.append("  раненых    %s" % _num_text(status, "sc_wounded", 0))
	lines.append("  леченых    %s" % _num_text(status, "sc_treated", 0))
	lines.append("  погибших   %s" % _num_text(status, "sc_deaths", 0))
	lines.append("  среднее    %s" % _ratio_text(status, "sc_health_avg"))
	return "\n".join(lines)


func _text_legends(status: Dictionary) -> String:
	var lines := PackedStringArray()
	lines.append("ЛЕГЕНДЫ [Y] · Esc закрыть")
	lines.append(RULE)
	lines.append("героев     %s" % _num_text(status, "legend_heroes", 0))
	lines.append("артефактов %s" % _num_text(status, "legend_artifacts", 0))
	lines.append("осад       %s" % _num_text(status, "legend_sieges", 0))
	lines.append("")
	lines.append("последние предания:")
	var recent: Variant = status.get("legend_recent", null)
	if not (recent is Array):
		lines.append("  %s" % DASH)
		return "\n".join(lines)
	var events: Array = recent
	if events.is_empty():
		lines.append("  %s" % DASH)
		return "\n".join(lines)
	var shown: int = mini(events.size(), MAX_LEGEND_LINES)
	for index in shown:
		lines.append("  %d. %s" % [index + 1, _recent_text(events[index])])
	if events.size() > shown:
		lines.append("  … ещё %d" % (events.size() - shown))
	return "\n".join(lines)


func _text_help() -> String:
	var lines := PackedStringArray()
	lines.append("СПРАВКА [H / ?] · Esc закрыть")
	lines.append(RULE)
	lines.append("ЛКМ / D    копать")
	lines.append("стрелки    панорама")
	lines.append("Space      пауза")
	lines.append("+ / -      скорость")
	lines.append("S / L      сохранить / загрузить")
	lines.append("[ / ]      срез по z")
	lines.append("R          рейд")
	lines.append("")
	lines.append("U          жители")
	lines.append("K          работы")
	lines.append("E          энергия / добыча")
	lines.append("V          здоровье")
	lines.append("C          хроника")
	lines.append("F          производство")
	lines.append("G          колония")
	lines.append("Y          легенды")
	lines.append("H / ?      справка")
	lines.append("Esc        закрыть панель")
	return "\n".join(lines)


## --- чтение статуса --------------------------------------------------------

## Число из Dictionary как строка; отсутствующий/чужой ключ — прочерк. Нужно,
## чтобы панель не падала на статусе без sc_* (системы ещё не подняты).
## decimals: 0 — целое, >0 — один знак после запятой (больше панели не нужны).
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
		return "%.1f" % float(value)
	if kind == TYPE_FLOAT:
		if decimals <= 0:
			return "%.0f" % float(value)
		return "%.1f" % float(value)
	return DASH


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
