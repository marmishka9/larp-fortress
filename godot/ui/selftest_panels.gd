extends SceneTree
## Headless-самопроверка панелей и окна прокрутки (M46-UI-01, M47-UI-FOLLOWUP,
## M47-UI-PANELS-01).
##
## Запуск из корня репозитория:
##   "${GODOT_BIN:-godot}" --headless --path godot -s res://ui/selftest_panels.gd
## Код возврата 0 — все проверки прошли, 1 — есть провал (строки FAIL в логе).
##
## Проверяет все 18 панелей из PANEL_ORDER:
##   * toggle открывает панель, тело не пустое, в подсказке есть Esc и позиция N/18;
##   * page * line_height <= фактическая высота тела Label (_label.size.y),
##     line_height включает line_spacing;
##   * PgDn до конца доходит до _max_scroll(), последняя строка тела видна
##     в _label.text и строк в Label не больше page;
##   * Home/End работают, колесо у предела возвращает false (нет лишнего кадра);
##   * справка: последняя строка тела («колесо … прокрутка панели») достижима;
##   * 1000 жителей: все 1000 строк в _body_lines, обрезки «… ещё» нет, клик
##     по строке последнего жителя центрирует камеру на 1000-м жителе;
##   * 60 целей (legacy-статус только с milestone_*): все строки в _body_lines;
##   * мини-карта: одна строка «центр», кэш отдаёт тот же текст на том же тике
##     и перестраивается при смене камеры/тика/позиций/seed/setup;
##   * Tab/Shift+Tab: _cycle_panel идёт по PANEL_ORDER по кругу (с обёрткой),
##     сбрасывает _scroll и заполняет тело; active_title() пуст у закрытой
##     панели и равен PANEL_TITLES[active] у открытой (в ru);
##   * кэш _compose панели U (1000 жителей) и O (цели): повторный update_status
##     не пересобирает текст (замер cached/full печатается в лог), смена
##     позиций при том же тике и смена флагов целей обновляют строки;
##   * ресайз окна: holder 1440×200 пересчитывает _visible_lines() и окно,
##     page * line_h <= _label.size.y; на крошечном окне (body_h < line_h)
##     page = 0 и Label пуст (без обрезки одной строки), после возврата
##     размера окно восстанавливается;
##   * M47-UI-PANELS-01: панель O (10 основных целей с [x]/[ ]/→ и p/t,
##     счётчик «основные N/10», 4 дальние вехи после 10/10, подвал
##     сложность/язык, пустой и короткий статус без падения); панель H
##     ([ПЕРВЫЕ ШАГИ] 7 шагов, F9, все 18 пар, «—» без шагов); locale=en —
##     в 15 переводимых панелях (кроме hardcoded T/I/L по D-009) и заголовках
##     всех 18 нет кириллицы, отсутствующий ключ даёт прочерк; F9 ru↔en
##     перерисовывает открытую панель/цели/справку за один кадр;
##   * M47-UI-WORKSTATUS: панель K показывает sc_jobs_created/sc_jobs_blocked/
##     sc_jobs_unreachable/idle_count, отсутствующий ключ статуса/локали даёт
##     прочерк, с добавленными ключами ui.jobs.* строки переводятся ru/en.

const PANELS_SCRIPT := preload("res://ui/panels.gd")
const VIEW_W := 1440
const VIEW_H := 900
const RESIDENT_COUNT := 1000
const MILESTONE_COUNT := 60
const GOAL_KEYS := [
	"work", "shelter", "farm", "pop25", "bars", "trade", "families",
	"raid", "pop50", "pop100", "stone500", "bars500", "pop500", "pop1000",
]
const GOAL_TARGETS := [25, 8, 4, 25, 10, 3, 3, 1, 50, 100, 500, 500, 500, 1000]
const TUTORIAL_KEYS := [
	"dig", "shelter", "farm", "people", "production", "trade", "defense",
]
const TUTORIAL_TARGETS := [1, 5, 4, 25, 5, 1, 1]
## T/I/L остаются hardcoded ru (D-009/D-014), их тела не проверяются на
## кириллицу при locale=en; заголовки всех 18 переводятся через panel.*.
const HARDCODED_RU_PANELS := ["trade", "justice", "culture"]


class FakeSim extends Object:
	var moved := Vector3i.ZERO
	var language: String = "ru"
	var _texts: Dictionary = {}

	func _init() -> void:
		_texts["ru"] = _load_locale("ru")
		_texts["en"] = _load_locale("en")

	func _load_locale(code: String) -> Dictionary:
		var base := ProjectSettings.globalize_path("res://")
		var candidates: Array = [
			base.path_join("../locales/%s.json" % code).simplify_path(),
			"locales/%s.json" % code,
			"../locales/%s.json" % code,
		]
		for raw_path in candidates:
			var candidate := str(raw_path)
			if not FileAccess.file_exists(candidate):
				continue
			var file := FileAccess.open(candidate, FileAccess.READ)
			if file == null:
				continue
			var parsed: Variant = JSON.parse_string(file.get_as_text())
			file.close()
			if parsed is Dictionary:
				var table: Dictionary = parsed
				return table
		return {}

	func get_language() -> String:
		return language

	func set_language(code: String) -> bool:
		if code != "ru" and code != "en":
			return false
		language = code
		return true

	func ui_text(key: String) -> String:
		var table_v: Variant = _texts.get(language, {})
		if table_v is Dictionary:
			var table: Dictionary = table_v
			if table.has(key):
				return str(table[key])
		# Откат LocaleTable: en, затем сам ключ (D-009/§7.23).
		if language != "en":
			var en_v: Variant = _texts.get("en", {})
			if en_v is Dictionary:
				var en_table: Dictionary = en_v
				if en_table.has(key):
					return str(en_table[key])
		return key

	func get_status() -> Dictionary:
		return {"camera_x": 0, "camera_y": 0, "language": language}

	func move_camera(dx: int, dy: int) -> void:
		moved = Vector3i(dx, dy, 0)


var _passes: int = 0
var _failures: PackedStringArray = PackedStringArray()


func _initialize() -> void:
	_run()


func _check(cond: bool, message: String) -> void:
	if cond:
		_passes += 1
	else:
		_failures.append(message)
		print("SELFTEST FAIL: " + message)


func _key(code: int, shift: bool = false) -> InputEventKey:
	var ev := InputEventKey.new()
	ev.keycode = code
	ev.physical_keycode = code
	ev.pressed = true
	ev.shift_pressed = shift
	return ev


func _sample_status() -> Dictionary:
	var residents: Array = []
	for i in RESIDENT_COUNT:
		residents.append(Vector3i(i % 60, int(i / 60) % 40, 5))
	var milestones: Array = []
	var done: Array = []
	for i in MILESTONE_COUNT:
		milestones.append("goal %d: build and settle sector" % (i + 1))
		done.append(i % 2 == 0)
	# Динамические поля (milestone_text/history/legend/event_log) — ASCII, чтобы
	# sample-статус не содержал кириллицы и проверка locale=en была честной.
	return {
		"tick": 7,
		"slice_z": 5,
		"camera_x": 10,
		"camera_y": 10,
		"sc_residents": RESIDENT_COUNT,
		"sc_raiders": 0,
		"residents": residents,
		"raiders": [],
		"milestone_text": milestones,
		"milestone_done": done,
		"sc_milestones_done": MILESTONE_COUNT / 2,
		"history_recent": ["y1 founded", "y2 family", "y3 hunger", "y4 raid", "y5 peace"],
		"legend_recent": ["hero 1", "artifact 2", "siege 3"],
		"event_log": ["[neon-depths] resident died"],
		"io": "save ok",
	}


## Статус M47 для панелей O/H/локализации: 14 целей (10 основных + 4 дальние),
## 7 шагов обучения, сложность и язык. done_core — сколько основных целей
## закрыто; current_index — индекс текущей цели (указатель →).
func _goals_status(done_core: int = 4, current_index: int = 4, language: String = "ru") -> Dictionary:
	var status := _sample_status()
	var goal_done: Array = []
	var goal_progress: Array = []
	for index in GOAL_KEYS.size():
		var target: int = int(GOAL_TARGETS[index])
		var is_done: bool = index < 10 and index < done_core
		goal_done.append(is_done)
		var progress := 0
		if is_done:
			progress = target
		elif index < 10:
			progress = 0 if index == 0 else mini(target - 1, 2)
		else:
			progress = mini(target - 1, 100)
		goal_progress.append(progress)
	var tutorial_done: Array = []
	var tutorial_progress: Array = []
	for index in TUTORIAL_KEYS.size():
		var step_done: bool = index < 2
		tutorial_done.append(step_done)
		tutorial_progress.append(int(TUTORIAL_TARGETS[index]) if step_done else 0)
	status["goal_keys"] = GOAL_KEYS.duplicate()
	status["goal_done"] = goal_done
	status["goal_progress"] = goal_progress
	status["goal_target"] = GOAL_TARGETS.duplicate()
	status["goal_core_count"] = 10
	status["goal_current_index"] = current_index
	status["goal_notice_seq"] = 0
	status["sc_milestones_done"] = done_core
	status["tutorial_keys"] = TUTORIAL_KEYS.duplicate()
	status["tutorial_done"] = tutorial_done
	status["tutorial_progress"] = tutorial_progress
	status["tutorial_target"] = TUTORIAL_TARGETS.duplicate()
	status["tutorial_step"] = 2
	status["tutorial_enabled"] = true
	status["tutorial_done_count"] = 2
	status["difficulty"] = "normal"
	status["difficulty_index"] = 1
	status["language"] = language
	return status


## Кириллица в отрисованной строке (§7.21): основной и расширенный блоки.
func _has_cyrillic(text: String) -> bool:
	for index in text.length():
		var code := text.unicode_at(index)
		if (code >= 0x0400 and code <= 0x04FF) or (code >= 0x0500 and code <= 0x052F):
			return true
	return false


## Реально отрисованный текст панели: заголовок, тело, подсказка; у мини-карты
## своя плашка _minimap_label (тело и заголовок основного Label не используются).
func _rendered_text(panel: Variant, panel_name: String) -> String:
	if panel_name == "minimap":
		return str(panel._minimap_label.text)
	var parts := PackedStringArray()
	parts.append(str(panel._title_label.text))
	parts.append(str("\n".join(panel._body_lines)))
	parts.append(str(panel._hint_label.text))
	return "\n".join(parts)


## Создаёт панель в обычном Control-контейнере (как в игре), а не прямым
## ребёнком Window: иначе Godot ругается WARNING'ом про anchors/size.
## Возвращает [holder, panel]; holder освобождает панель вместе с собой.
func _make_panel(holder_name: String) -> Array:
	var holder := Control.new()
	holder.name = holder_name
	root.add_child(holder)
	holder.position = Vector2.ZERO
	holder.size = Vector2(VIEW_W, VIEW_H)
	var panel: Variant = PANELS_SCRIPT.new()
	panel.name = "PanelsSelftest"
	holder.add_child(panel)
	panel.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	return [holder, panel]


func _run() -> void:
	root.size = Vector2i(VIEW_W, VIEW_H)
	var hub: Array = _make_panel("SelftestRoot")
	var holder: Control = hub[0]
	var panel: Variant = hub[1]
	var status := _sample_status()
	var fake := FakeSim.new()
	panel._sim = fake
	await process_frame
	await process_frame
	await process_frame

	var order: Array = panel.PANEL_ORDER
	_check(order.size() == 18, "PANEL_ORDER size=%d, expected 18" % order.size())
	_check(panel.PANEL_TITLES.size() == 18, "PANEL_TITLES size=%d, expected 18" % panel.PANEL_TITLES.size())
	for raw_name in order:
		_check(panel.PANEL_TITLES.has(str(raw_name)), "PANEL_TITLES missing %s" % str(raw_name))

	var panel_font_size: int = panel._label.get_theme_font_size("font_size")
	var font_h: float = panel._font.get_height(panel_font_size)
	var line_h: float = panel._line_height()
	_check(line_h > 0.0, "line_height=%.2f" % line_h)
	_check(line_h >= font_h, "line_height=%.2f < font height=%.2f" % [line_h, font_h])

	var metrics_printed := false
	for raw_name in order:
		var panel_name := str(raw_name)
		panel.toggle(panel_name)
		if panel_name == str(order[0]):
			# Самая первая открытая в сессии панель: сразу после toggle, до
			# layout и без update_status окно не должно схлопнуться в строку.
			var first_pre_page: int = panel._visible_lines()
			_check(first_pre_page >= 2,
				"first %s: pre-layout page=%d" % [panel_name, first_pre_page])
			var first_pre_shown: PackedStringArray = str(panel._label.text).split("\n", true)
			_check(first_pre_shown.size() > 1,
				"first %s: первая отрисовка однострочная" % panel_name)
		await process_frame
		if panel_name == str(order[0]):
			# Тот же первый кадр после layout, ещё без update_status.
			var first_line_h: float = panel._line_height()
			var first_body_h: float = panel._label.size.y
			var first_page: int = panel._visible_lines()
			_check(first_line_h <= first_body_h + 0.001,
				"first %s: line_h=%.2f > body_h=%.2f" % [panel_name, first_line_h, first_body_h])
			_check(first_page >= 2,
				"first %s: page=%d" % [panel_name, first_page])
			_check(float(first_page) * first_line_h <= first_body_h + 0.001,
				"first %s: page*line_h=%.2f > body=%.2f" % [
					panel_name, float(first_page) * first_line_h, first_body_h,
				])
			var first_body: PackedStringArray = panel._body_lines
			var first_shown: PackedStringArray = str(panel._label.text).split("\n", true)
			_check(first_shown.size() > 1,
				"first %s: тело однострочное (%d строк)" % [panel_name, first_shown.size()])
			_check(first_shown.size() <= first_page,
				"first %s: строк %d > page %d" % [panel_name, first_shown.size(), first_page])
			_check(first_shown.size() > 0 and first_body.size() > 0
				and first_shown[first_shown.size() - 1] == first_body[first_body.size() - 1],
				"first %s: короткое тело не показано целиком" % panel_name)
		if not metrics_printed:
			metrics_printed = true
			print("SELFTEST metrics: body_h=%.2f line_h=%.2f font_h=%.2f page=%d" % [
				panel._label.size.y, panel._line_height(), font_h, panel._visible_lines(),
			])
		if panel_name != "dialogue":
			panel.update_status(status)
			await process_frame
		_check(str(panel.active) == panel_name, "%s: не открылась" % panel_name)
		var body: PackedStringArray = panel._body_lines
		_check(body.size() > 0, "%s: пустое тело" % panel_name)
		var page: int = panel._visible_lines()
		var line_h_now: float = panel._line_height()
		var label_h: float = panel._label.size.y
		_check(page >= 1, "%s: page=%d" % [panel_name, page])
		_check(float(page) * line_h_now <= label_h + 0.001,
			"%s: page*line_h=%.2f > body=%.2f" % [panel_name, float(page) * line_h_now, label_h])
		_check(line_h_now >= panel._font.get_height(panel_font_size),
			"%s: line_h без line_spacing" % panel_name)
		var hint := str(panel._hint_label.text)
		_check(hint.find("Esc") != -1, "%s: hint без Esc: '%s'" % [panel_name, hint])

		# PgDn до упора: окно должно дойти до последней строки тела.
		var guard := 0
		while int(panel._scroll) < int(panel._max_scroll()) and guard < body.size() + 8:
			panel.handle_key(_key(KEY_PAGEDOWN))
			guard += 1
		_check(int(panel._scroll) == int(panel._max_scroll()),
			"%s: PgDn не дошёл до конца (%d/%d)" % [panel_name, int(panel._scroll), int(panel._max_scroll())])
		var shown: PackedStringArray = str(panel._label.text).split("\n", true)
		_check(shown.size() <= page,
			"%s: в Label %d строк > page %d" % [panel_name, shown.size(), page])
		_check(shown.size() > 0 and shown[shown.size() - 1] == body[body.size() - 1],
			"%s: последняя строка тела не видна" % panel_name)
		# Колесо у нижнего предела не двигает окно (нет лишнего кадра).
		if body.size() > page:
			_check(not bool(panel.scroll_panel(3)),
				"%s: scroll_panel(3) у предела вернул true" % panel_name)
		# Home / колесо / End.
		panel.handle_key(_key(KEY_HOME))
		_check(int(panel._scroll) == 0, "%s: Home не сбросил scroll" % panel_name)
		if body.size() > page:
			var expected_step: int = mini(3, int(panel._max_scroll()))
			_check(bool(panel.scroll_panel(3)), "%s: scroll_panel(3) наверху не сдвинул" % panel_name)
			_check(int(panel._scroll) == expected_step,
				"%s: scroll_panel(3) scroll=%d, expected %d" % [panel_name, int(panel._scroll), expected_step])
			panel.handle_key(_key(KEY_HOME))
		panel.handle_key(_key(KEY_END))
		_check(int(panel._scroll) == int(panel._max_scroll()), "%s: End не дошёл до конца" % panel_name)

		if panel_name == "help":
			var last_line: String = shown[shown.size() - 1]
			_check(last_line.find("колесо") != -1 and last_line.find("прокрутка панели") != -1,
				"help: последняя строка не про колесо: '%s'" % last_line)
		elif panel_name == "residents":
			_check(body.size() == 7 + RESIDENT_COUNT,
				"residents: body=%d, expected %d" % [body.size(), 7 + RESIDENT_COUNT])
			_check(panel._resident_rows.size() == RESIDENT_COUNT,
				"residents: _resident_rows=%d" % panel._resident_rows.size())
			_check(str(panel._label.text).find("… ещё") == -1, "residents: осталась обрезка «… ещё»")
			# Клик по строке последнего жителя (видна после End) центрирует 1000-го.
			var max_index := -1
			var last_row := -1
			for row_key in panel._resident_rows.keys():
				var idx := int(panel._resident_rows[row_key])
				if idx > max_index:
					max_index = idx
					last_row = int(row_key)
			_check(max_index == RESIDENT_COUNT - 1, "residents: max mapped index=%d" % max_index)
			var label_rect: Rect2 = panel._label.get_global_rect()
			var visible_row: int = last_row - int(panel._scroll)
			var click_pos := label_rect.position + Vector2(6.0, (float(visible_row) + 0.4) * line_h_now)
			fake.moved = Vector3i(-999, -999, -999)
			panel.handle_click(click_pos)
			var last_pos: Vector3i = status["residents"][RESIDENT_COUNT - 1]
			_check(fake.moved == Vector3i(last_pos.x, last_pos.y, 0),
				"residents: клик по последнему жителю дал %s, expected %s" % [
					str(fake.moved), str(Vector3i(last_pos.x, last_pos.y, 0)),
				])
		elif panel_name == "milestones":
			_check(body.size() == 2 + MILESTONE_COUNT,
				"milestones: body=%d, expected %d" % [body.size(), 2 + MILESTONE_COUNT])
			_check(str(panel._label.text).find("… ещё") == -1, "milestones: осталась обрезка «… ещё»")

	# Мини-карта: без дубля «центр» и с дешёвым кэшем.
	panel.toggle("minimap")
	await process_frame
	var map_status := _sample_status()
	var map1: String = panel._text_minimap(map_status)
	var map2: String = panel._text_minimap(map_status)
	_check(map1 == map2 and map1 != "", "minimap: текст пуст или нестабилен")
	var center_lines := 0
	for line in map1.split("\n"):
		if str(line).find("центр") != -1:
			center_lines += 1
	_check(center_lines == 1, "minimap: строк про «центр» %d, expected 1" % center_lines)
	var moved_status := map_status.duplicate()
	moved_status["camera_x"] = 40
	var map3: String = panel._text_minimap(moved_status)
	_check(map3 != map1, "minimap: смена камеры не перестроила карту")
	var tick_status := map_status.duplicate()
	tick_status["tick"] = 8
	tick_status["residents"] = [Vector3i(12, 12, 5)]
	var map4: String = panel._text_minimap(tick_status)
	_check(map4 != map1, "minimap: смена тика/точек не перестроила карту")
	# Смена состояния/load/start_demo при том же тике, камере и длине массива:
	# другая позиция жителя обязана перестроить кэш (отпечаток точек).
	var map_warm: String = panel._text_minimap(map_status)
	_check(map_warm == map1, "minimap: тёплый кэш после смены тика не совпал")
	var state_status := map_status.duplicate()
	var state_residents: Array = (map_status["residents"] as Array).duplicate()
	# Свободная от жителей клетка сетки (y=30 вне их диапазона y<=16): новая
	# точка 'd' реально меняет сетку, даже если старая клетка занята другими.
	state_residents[0] = Vector3i(30, 30, 5)
	state_status["residents"] = state_residents
	var map5: String = panel._text_minimap(state_status)
	_check(map5 != map1, "minimap: смена позиций при том же тике не сбросила кэш")
	# seed входит в ключ, а setup()/invalidate_caches() явно чистят кэш (load).
	var seed_status := map_status.duplicate()
	seed_status["seed"] = 99
	panel._text_minimap(map_status)
	panel._text_minimap(seed_status)
	_check(int(panel._minimap_seed) == 99, "minimap: seed не попал в ключ кэша")
	panel.setup(fake)
	_check(str(panel._minimap_cache) == "", "minimap: setup не сбросил _minimap_cache")

	# active_title(): пустой у закрытой панели, короткое имя у открытой.
	panel.close()
	_check(str(panel.active_title()) == "", "active_title: у закрытой панели не пусто")
	panel.toggle("residents")
	await process_frame
	_check(str(panel.active_title()) == str(panel.PANEL_TITLES["residents"]),
		"active_title: '%s' != '%s'" % [str(panel.active_title()), str(panel.PANEL_TITLES["residents"])])
	_check(str(panel._hint_label.text).find("1/18") != -1,
		"hint: нет позиции 1/18: '%s'" % str(panel._hint_label.text))

	# Tab/Shift+Tab: _cycle_panel меняет active по PANEL_ORDER по кругу и
	# сбрасывает _scroll (реальный путь навигации по 18 панелям).
	panel.update_status(status)
	await process_frame
	panel.handle_key(_key(KEY_END))
	_check(int(panel._scroll) > 0, "Tab: End не сдвинул scroll перед Tab")
	panel.handle_key(_key(KEY_TAB))
	await process_frame
	_check(str(panel.active) == "jobs", "Tab: active=%s, expected jobs" % str(panel.active))
	_check(int(panel._scroll) == 0, "Tab: scroll=%d не сброшен" % int(panel._scroll))
	_check(str(panel._title_label.text) != "", "Tab: пустой заголовок после листания")
	_check(panel._body_lines.size() > 0, "Tab: пустое тело после листания")
	panel.handle_key(_key(KEY_TAB, true))
	await process_frame
	_check(str(panel.active) == "residents",
		"Shift+Tab: active=%s, expected residents" % str(panel.active))
	_check(int(panel._scroll) == 0, "Shift+Tab: scroll=%d не сброшен" % int(panel._scroll))
	panel.update_status(status)
	await process_frame
	panel.handle_key(_key(KEY_END))
	_check(int(panel._scroll) > 0, "Shift+Tab wrap: End не сдвинул scroll")
	panel.handle_key(_key(KEY_TAB, true))
	await process_frame
	_check(str(panel.active) == str(order[order.size() - 1]),
		"Shift+Tab wrap: active=%s, expected %s" % [
			str(panel.active), str(order[order.size() - 1]),
		])
	_check(int(panel._scroll) == 0, "Shift+Tab wrap: scroll=%d не сброшен" % int(panel._scroll))
	panel.update_status(status)
	await process_frame
	panel.handle_key(_key(KEY_END))
	_check(int(panel._scroll) > 0, "Tab wrap: End не сдвинул scroll на help")
	panel.handle_key(_key(KEY_TAB))
	await process_frame
	_check(str(panel.active) == "residents",
		"Tab wrap: active=%s, expected residents" % str(panel.active))
	_check(int(panel._scroll) == 0, "Tab wrap: scroll=%d не сброшен" % int(panel._scroll))

	# Кэш _compose панели U (1000 жителей): повторный update_status тем же
	# статусом не пересобирает строки (замер cached vs full), а смена позиций
	# при том же тике обновляет строку (отпечаток точек в ключе).
	panel.update_status(status)
	await process_frame
	var res_body_size: int = panel._body_lines.size()
	_check(bool(panel._compose_valid), "residents: кэш _compose не активирован")
	var cached_start: int = Time.get_ticks_usec()
	for i in 50:
		panel.update_status(status)
	var cached_us: float = float(Time.get_ticks_usec() - cached_start) / 50.0
	var full_start: int = Time.get_ticks_usec()
	for i in 10:
		panel._compose(status)
	var full_us: float = float(Time.get_ticks_usec() - full_start) / 10.0
	print("SELFTEST perf: residents 1000 cached=%.1f us/frame, full_compose=%.1f us/frame, speedup=%.1fx" % [
		cached_us, full_us, full_us / maxf(cached_us, 0.001),
	])
	_check(cached_us < full_us,
		"residents: кэш не быстрее полного compose (%.1f vs %.1f us)" % [cached_us, full_us])
	_check(panel._body_lines.size() == res_body_size,
		"residents: размер тела изменился после кэш-хитов")
	var moved_residents: Array = (status["residents"] as Array).duplicate()
	moved_residents[7] = Vector3i(59, 39, 5)
	var moved_pos_status: Dictionary = status.duplicate()
	moved_pos_status["residents"] = moved_residents
	panel.update_status(moved_pos_status)
	await process_frame
	_check(panel._body_lines.size() == res_body_size,
		"residents: смена позиций сломала размер тела")
	_check(str(panel._body_lines[7 + 7]).find("x=59 y=39 z=5") != -1,
		"residents: строка 8 не обновилась при смене позиции: '%s'" % str(panel._body_lines[7 + 7]))
	panel.update_status(status)
	await process_frame
	_check(str(panel._body_lines[7 + 7]).find("x=7 y=0 z=5") != -1,
		"residents: строка 8 не вернулась после восстановления: '%s'" % str(panel._body_lines[7 + 7]))

	# Кэш _compose панели O (60 целей): смена флага при том же тике обновляет строку.
	panel.toggle("milestones")
	await process_frame
	panel.update_status(status)
	await process_frame
	_check(bool(panel._compose_valid) and str(panel._compose_active) == "milestones",
		"milestones: кэш _compose не активирован")
	_check(panel._body_lines.size() == 2 + MILESTONE_COUNT,
		"milestones: body=%d, expected %d" % [panel._body_lines.size(), 2 + MILESTONE_COUNT])
	_check(str(panel._body_lines[2]).find("[x]") != -1,
		"milestones: первая цель не отмечена [x]: '%s'" % str(panel._body_lines[2]))
	var changed_done: Array = (status["milestone_done"] as Array).duplicate()
	changed_done[0] = false
	var changed_done_status: Dictionary = status.duplicate()
	changed_done_status["milestone_done"] = changed_done
	panel.update_status(changed_done_status)
	await process_frame
	_check(str(panel._body_lines[2]).find("[ ]") != -1,
		"milestones: смена флага при том же тике не обновила строку: '%s'" % str(panel._body_lines[2]))
	panel.update_status(status)
	await process_frame
	_check(str(panel._body_lines[2]).find("[x]") != -1,
		"milestones: флаг не вернулся после восстановления: '%s'" % str(panel._body_lines[2]))

	# Ресайз окна: holder 1440×200 уменьшает page, окно пересчитывается и
	# инвариант page * line_h <= _label.size.y держится.
	panel.toggle("help")
	await process_frame
	panel.update_status(status)
	await process_frame
	var big_page: int = panel._visible_lines()
	_check(big_page >= 2, "resize: исходный page=%d" % big_page)
	holder.size = Vector2(1440, 200)
	await process_frame
	await process_frame
	await process_frame
	var small_line_h: float = panel._line_height()
	var small_page: int = panel._visible_lines()
	var small_body_h: float = panel._label.size.y
	_check(small_body_h < 300.0,
		"resize 1440x200: Label не уменьшился (%.2f)" % small_body_h)
	_check(small_page >= 1, "resize 1440x200: page=%d" % small_page)
	_check(small_page < big_page,
		"resize 1440x200: page=%d не уменьшился (было %d)" % [small_page, big_page])
	_check(float(small_page) * small_line_h <= small_body_h + 0.001,
		"resize 1440x200: page*line_h=%.2f > body=%.2f" % [
			float(small_page) * small_line_h, small_body_h,
		])
	_check(bool(panel._body_layout_ready),
		"resize 1440x200: _body_layout_ready не выставлен после layout")
	var small_shown: PackedStringArray = str(panel._label.text).split("\n", true)
	_check(small_shown.size() <= small_page,
		"resize 1440x200: строк %d > page %d" % [small_shown.size(), small_page])

	# Крошечное окно (body_h < line_h): page = 0, Label пуст, никакой
	# обрезанной строки и инвариант page * line_h <= body_h.
	holder.size = Vector2(1440, 60)
	await process_frame
	await process_frame
	await process_frame
	var tiny_line_h: float = panel._line_height()
	var tiny_page: int = panel._visible_lines()
	var tiny_body_h: float = panel._label.size.y
	_check(tiny_page == 0, "tiny 1440x60: page=%d, expected 0" % tiny_page)
	_check(float(tiny_page) * tiny_line_h <= tiny_body_h + 0.001,
		"tiny 1440x60: page*line_h=%.2f > body=%.2f" % [
			float(tiny_page) * tiny_line_h, tiny_body_h,
		])
	_check(str(panel._label.text) == "",
		"tiny 1440x60: при page=0 в Label остался текст: '%s'" % str(panel._label.text))
	panel.handle_key(_key(KEY_PAGEDOWN))
	panel.handle_key(_key(KEY_HOME))
	_check(panel._visible_lines() == 0, "tiny 1440x60: page изменился после клавиш")

	# Возврат размера окна восстанавливает окно прокрутки.
	holder.size = Vector2(VIEW_W, VIEW_H)
	await process_frame
	await process_frame
	await process_frame
	var restored_line_h: float = panel._line_height()
	var restored_page: int = panel._visible_lines()
	var restored_body_h: float = panel._label.size.y
	_check(restored_page >= 2, "resize restore: page=%d" % restored_page)
	_check(float(restored_page) * restored_line_h <= restored_body_h + 0.001,
		"resize restore: page*line_h=%.2f > body=%.2f" % [
			float(restored_page) * restored_line_h, restored_body_h,
		])

	# Свежий экземпляр: первое открытие в сессии — справка, без update_status и
	# без sim. До первого layout окно не должно быть однострочным; после
	# layout справка обязана показать несколько строк и докрутиться до «колесо».
	var fresh_hub: Array = _make_panel("SelftestFreshRoot")
	var fresh_holder: Control = fresh_hub[0]
	var fresh: Variant = fresh_hub[1]
	await process_frame
	fresh.toggle("help")
	var fresh_pre_page: int = fresh._visible_lines()
	_check(fresh_pre_page >= 2,
		"fresh help: pre-layout page=%d" % fresh_pre_page)
	var fresh_pre_shown: PackedStringArray = str(fresh._label.text).split("\n", true)
	_check(fresh_pre_shown.size() > 1,
		"fresh help: первая отрисовка однострочная (%d строк)" % fresh_pre_shown.size())
	# Ждём реальный layout, намеренно не вызывая update_status.
	await process_frame
	var fresh_line_h: float = fresh._line_height()
	var fresh_body_h: float = fresh._label.size.y
	var fresh_page: int = fresh._visible_lines()
	_check(fresh_line_h > 0.0, "fresh help: line_h=%.2f" % fresh_line_h)
	_check(fresh_line_h <= fresh_body_h + 0.001,
		"fresh help: line_h=%.2f > body_h=%.2f" % [fresh_line_h, fresh_body_h])
	_check(fresh_page >= 2, "fresh help: page=%d, expected >= 2" % fresh_page)
	_check(float(fresh_page) * fresh_line_h <= fresh_body_h + 0.001,
		"fresh help: page*line_h=%.2f > body=%.2f" % [
			float(fresh_page) * fresh_line_h, fresh_body_h,
		])
	var fresh_body: PackedStringArray = fresh._body_lines
	var fresh_shown: PackedStringArray = str(fresh._label.text).split("\n", true)
	_check(fresh_shown.size() > 1,
		"fresh help: справка осталась однострочной (%d строк)" % fresh_shown.size())
	_check(fresh_shown.size() <= fresh_page,
		"fresh help: строк %d > page %d" % [fresh_shown.size(), fresh_page])
	_check(fresh_shown.size() > 0 and fresh_body.size() > 0
		and fresh_shown[0] == fresh_body[0],
		"fresh help: первая строка тела не показана")
	var fresh_guard := 0
	while int(fresh._scroll) < int(fresh._max_scroll()) and fresh_guard < fresh_body.size() + 8:
		fresh.handle_key(_key(KEY_PAGEDOWN))
		fresh_guard += 1
	_check(int(fresh._scroll) == int(fresh._max_scroll()),
		"fresh help: PgDn не дошёл до конца (%d/%d)" % [
			int(fresh._scroll), int(fresh._max_scroll()),
		])
	var fresh_end: PackedStringArray = str(fresh._label.text).split("\n", true)
	_check(fresh_end.size() > 0 and fresh_body.size() > 0
		and fresh_end[fresh_end.size() - 1] == fresh_body[fresh_body.size() - 1],
		"fresh help: последняя строка тела не видна после PgDn")
	_check(fresh_end.size() > 0
		and fresh_end[fresh_end.size() - 1].find("колесо") != -1
		and fresh_end[fresh_end.size() - 1].find("прокрутка панели") != -1,
		"fresh help: последняя строка не про колесо")

	# --- M47-UI-PANELS-01: панель O «ЦЕЛИ» (10 основных + 4 дальние вехи) ---
	var goals_status := _goals_status(4, 4, "ru")
	panel.toggle("milestones")
	await process_frame
	panel.update_status(goals_status)
	await process_frame
	var goal_body: PackedStringArray = panel._body_lines
	_check(str(panel.active) == "milestones", "goals: панель O не открылась")
	_check(goal_body.size() >= 12, "goals: тело=%d, ожидалось >=12" % goal_body.size())
	_check(goal_body.size() > 0 and str(goal_body[0]).find("основные 4/10") != -1,
		"goals: счётчик не «основные 4/10»: '%s'" % (str(goal_body[0]) if goal_body.size() > 0 else ""))
	_check(goal_body.size() > 2 and str(goal_body[2]).find("[x] 1.") != -1,
		"goals: первая цель не [x] 1.: '%s'" % (str(goal_body[2]) if goal_body.size() > 2 else ""))
	_check(goal_body.size() > 2 and str(goal_body[2]).find("25/25") != -1,
		"goals: прогресс закрытой цели не 25/25: '%s'" % (str(goal_body[2]) if goal_body.size() > 2 else ""))
	_check(goal_body.size() > 6 and str(goal_body[6]).find("→ 5.") != -1,
		"goals: текущая цель (индекс 4) не помечена → 5.: '%s'" % (str(goal_body[6]) if goal_body.size() > 6 else ""))
	_check(goal_body.size() > 6 and str(goal_body[6]).find("2/10") != -1,
		"goals: прогресс текущей цели не 2/10: '%s'" % (str(goal_body[6]) if goal_body.size() > 6 else ""))
	_check(goal_body.size() > 7 and str(goal_body[7]).find("[ ] 6.") != -1,
		"goals: незакрытая цель не [ ] 6.: '%s'" % (str(goal_body[7]) if goal_body.size() > 7 else ""))
	var goal_text := str("\n".join(goal_body))
	_check(goal_text.find("дальше:") == -1, "goals: дальние вехи показаны до 10/10")
	_check(goal_text.find("сложность: Обычный · язык: RU") != -1,
		"goals: подвал без «сложность: Обычный · язык: RU»")
	# После 10/10: 4 дальние вехи, «дальше:» и строка о продолжении игры.
	var goals_done_status := _goals_status(10, 10, "ru")
	panel.update_status(goals_done_status)
	await process_frame
	var done_body: PackedStringArray = panel._body_lines
	var done_text := str("\n".join(done_body))
	_check(done_text.find("основные 10/10") != -1, "goals 10/10: нет счётчика 10/10")
	_check(done_text.find("дальше:") != -1, "goals 10/10: нет строки «дальше:»")
	for distant_title in ["Камень 500", "Слитки 500", "Население 500", "Население 1000"]:
		_check(done_text.find(distant_title) != -1,
			"goals 10/10: нет дальней вехи '%s'" % distant_title)
	_check(done_text.find("основные цели пройдены") != -1,
		"goals 10/10: нет строки о продолжении игры")
	_check(done_text.find("→ 11.") != -1,
		"goals 10/10: текущая дальняя веха (индекс 10) не помечена → 11.")
	_check(done_text.find("сложность: Обычный · язык: RU") != -1,
		"goals 10/10: подвал со сложностью/языком пропал")
	# Пустой статус и короткие массивы — «— (нет данных)»/обрезка без падения.
	panel.update_status({"tick": 11})
	await process_frame
	var empty_text := str("\n".join(panel._body_lines))
	_check(empty_text.find("— (нет данных)") != -1,
		"goals empty: нет «— (нет данных)»: '%s'" % empty_text)
	var short_status := {
		"tick": 12,
		"goal_keys": GOAL_KEYS.duplicate(),
		"goal_done": [false, true],
		"goal_progress": [1, 2],
		"goal_target": [25, 8],
	}
	panel.update_status(short_status)
	await process_frame
	var short_body: PackedStringArray = panel._body_lines
	_check(short_body.size() > 0 and str(short_body[0]).find("основные 1/10") != -1,
		"goals short: счётчик не «основные 1/10»: '%s'" % (str(short_body[0]) if short_body.size() > 0 else ""))
	_check(str("\n".join(short_body)).find("2.") != -1, "goals short: короткие массивы не отрисованы")

	# --- панель H: [ПЕРВЫЕ ШАГИ], F9, 18 пар панелей, пустой чек-лист ---
	panel.toggle("help")
	await process_frame
	panel.update_status(goals_status)
	await process_frame
	var help_body: PackedStringArray = panel._body_lines
	var help_text := str("\n".join(help_body))
	_check(help_text.find("[ПЕРВЫЕ ШАГИ]") != -1, "help: нет секции [ПЕРВЫЕ ШАГИ]")
	var steps_marks := 0
	for line in help_body:
		var row := str(line)
		if row == "[КАМЕРА И КУРСОР]":
			break
		if row.find("[x]") != -1 or row.find("[ ]") != -1:
			steps_marks += 1
	_check(steps_marks == 7, "help: чек-лист шагов=%d, expected 7" % steps_marks)
	_check(help_text.find("1. Копать 1/1") != -1, "help: нет шага 1 «Копать 1/1»")
	_check(help_text.find("F9 — язык RU/EN") != -1, "help: нет строки F9 — язык RU/EN")
	var panels_section_at := help_text.find("[ПАНЕЛИ]")
	_check(panels_section_at != -1, "help: нет секции [ПАНЕЛИ]")
	if panels_section_at != -1:
		var after_panels := help_text.substr(panels_section_at)
		var before_footer := after_panels
		var footer_at := after_panels.find("Tab/Shift+Tab")
		if footer_at != -1:
			before_footer = after_panels.substr(0, footer_at)
		var pairs_rows := 0
		for line in before_footer.split("\n", true):
			var row := str(line)
			if row.begins_with("  ") and row.strip_edges() != "":
				pairs_rows += 1
		_check(pairs_rows == 9, "help: строк пар панелей=%d, expected 9 (18 pairs)" % pairs_rows)
		for hotkey in ["U", "K", "E", "V", "C", "F", "G", "Y", "M", "N", "T", "O", "J", "L", "P", "I", "Q", "H"]:
			_check(before_footer.find(hotkey) != -1, "help: нет хоткея панели %s" % hotkey)
	# Пустой tutorial_keys — секция [ПЕРВЫЕ ШАГИ] показывает «—».
	var no_tutorial_status := goals_status.duplicate(true)
	no_tutorial_status["tutorial_keys"] = []
	no_tutorial_status["tutorial_done"] = []
	no_tutorial_status["tutorial_progress"] = []
	no_tutorial_status["tutorial_target"] = []
	panel.update_status(no_tutorial_status)
	await process_frame
	var nt_body: PackedStringArray = panel._body_lines
	_check(nt_body.size() > 1 and str(nt_body[0]) == "[ПЕРВЫЕ ШАГИ]" and str(nt_body[1]) == "  —",
		"help empty tutorial: секция не показывает «—»")

	# --- M47-UI-WORKSTATUS: панель K показывает created/blocked/unreachable/idle ---
	panel.toggle("jobs")
	await process_frame
	var jobs_status := _sample_status()
	jobs_status["sc_jobs"] = 5
	jobs_status["sc_jobs_created"] = 17
	jobs_status["sc_completed_jobs"] = 3
	jobs_status["sc_jobs_blocked"] = 2
	jobs_status["sc_jobs_unreachable"] = 1
	jobs_status["idle_count"] = 4
	jobs_status["dig_count"] = 6
	panel.update_status(jobs_status)
	await process_frame
	var jobs_body: PackedStringArray = panel._body_lines
	_check(str(panel.active) == "jobs", "jobs: панель K не открылась")
	_check(jobs_body.size() >= 11, "jobs: тело=%d, ожидалось >=11" % jobs_body.size())
	if jobs_body.size() >= 6:
		_check(str(jobs_body[0]).ends_with(" 5"), "jobs: sc_jobs не 5: '%s'" % str(jobs_body[0]))
		_check(str(jobs_body[1]).ends_with(" 17"), "jobs: sc_jobs_created не 17: '%s'" % str(jobs_body[1]))
		_check(str(jobs_body[2]).ends_with(" 3"), "jobs: sc_completed_jobs не 3: '%s'" % str(jobs_body[2]))
		_check(str(jobs_body[3]).ends_with(" 2"), "jobs: sc_jobs_blocked не 2: '%s'" % str(jobs_body[3]))
		_check(str(jobs_body[4]).ends_with(" 1"), "jobs: sc_jobs_unreachable не 1: '%s'" % str(jobs_body[4]))
		_check(str(jobs_body[5]).ends_with(" 4"), "jobs: idle_count не 4: '%s'" % str(jobs_body[5]))
		# Ключей ui.jobs.* для новых строк пока нет в locales/ — подпись обязана
		# быть прочерком, а не сырым ключом/кириллицей (D-024/§7.21).
		for new_row in [1, 3, 4, 5]:
			_check(str(jobs_body[new_row]).begins_with(str(panel.DASH)),
				"jobs: подпись строки %d не прочерк: '%s'" % [new_row, str(jobs_body[new_row])])
		# В ru старые строки (queued/completed) законно кириллические; новые
		# строки без ключей обязаны быть прочерком без кириллицы.
		for new_row in [1, 3, 4, 5]:
			_check(not _has_cyrillic(str(jobs_body[new_row])),
				"jobs: новая строка %d содержит кириллицу без ключа: '%s'" % [new_row, str(jobs_body[new_row])])
	# Отсутствующие ключи статуса (старый sim/get_status) — прочерк в значении.
	panel.update_status(_sample_status())
	await process_frame
	var empty_jobs_body: PackedStringArray = panel._body_lines
	_check(empty_jobs_body.size() >= 6, "jobs empty: тело=%d" % empty_jobs_body.size())
	if empty_jobs_body.size() >= 6:
		for row_index in 6:
			var row_text := str(empty_jobs_body[row_index])
			_check(row_text.ends_with("  " + str(panel.DASH)),
				"jobs empty: строка %d без прочерка: '%s'" % [row_index, row_text])
	# С добавленными ключами ui.jobs.* локализация идёт через _t()/ui_text: ru/en.
	var ru_table: Dictionary = fake._texts["ru"]
	var en_table: Dictionary = fake._texts["en"]
	var injected_keys: Array = [
		"ui.jobs.created", "ui.jobs.blocked", "ui.jobs.unreachable", "ui.jobs.idle",
	]
	ru_table["ui.jobs.created"] = "создано"
	ru_table["ui.jobs.blocked"] = "ждут материалы"
	ru_table["ui.jobs.unreachable"] = "нет пути"
	ru_table["ui.jobs.idle"] = "простаивают"
	en_table["ui.jobs.created"] = "created"
	en_table["ui.jobs.blocked"] = "waiting for materials"
	en_table["ui.jobs.unreachable"] = "no path"
	en_table["ui.jobs.idle"] = "idle"
	panel.update_status(jobs_status)
	await process_frame
	var jobs_ru_text := _rendered_text(panel, "jobs")
	for ru_label in ["создано", "ждут материалы", "нет пути", "простаивают"]:
		_check(jobs_ru_text.find(ru_label) != -1,
			"jobs ru: нет подписи '%s': '%s'" % [ru_label, jobs_ru_text])
	fake.set_language("en")
	var en_jobs_status := jobs_status.duplicate(true)
	en_jobs_status["language"] = "en"
	panel.update_status(en_jobs_status)
	await process_frame
	var jobs_en_text := _rendered_text(panel, "jobs")
	for en_label in ["created", "waiting for materials", "no path", "idle"]:
		_check(jobs_en_text.find(en_label) != -1,
			"jobs en: нет подписи '%s': '%s'" % [en_label, jobs_en_text])
	_check(not _has_cyrillic(jobs_en_text),
		"jobs en: подписи с кириллицей: '%s'" % jobs_en_text)
	# Возвращаем FakeSim к реальным locales/*.json и ru — дальше §7.21.
	fake.set_language("ru")
	for injected_key in injected_keys:
		ru_table.erase(str(injected_key))
		en_table.erase(str(injected_key))
	panel.update_status(goals_status)
	await process_frame

	# --- §7.21: locale=en — 0 кириллицы в 15 переводимых панелях + заголовках ---
	_check(bool(fake.set_language("en")), "locale: set_language(en) вернул false")
	var en_status := _goals_status(4, 4, "en")
	for raw_name in order:
		var panel_name := str(raw_name)
		panel.toggle(panel_name)
		await process_frame
		panel.update_status(en_status)
		await process_frame
		var title_text := str(panel.active_title())
		_check(not _has_cyrillic(title_text),
			"locale en: заголовок %s содержит кириллицу: '%s'" % [panel_name, title_text])
		if HARDCODED_RU_PANELS.has(panel_name):
			continue
		var rendered := _rendered_text(panel, panel_name)
		_check(not _has_cyrillic(rendered),
			"locale en: панель %s содержит кириллицу: '%s'" % [panel_name, rendered])
		_check(rendered.strip_edges() != "", "locale en: панель %s пуста" % panel_name)
	# Отсутствующий ключ при наличии ui_text — прочерк, не сырой ключ/фолбэк.
	_check(str(panel._t("ui.does_not_exist", "фолбэк")) == str(panel.DASH),
		"locale: отсутствующий ключ не дал прочерк: '%s'" % str(panel._t("ui.does_not_exist", "фолбэк")))

	# --- §7.22: переключение ru↔en перерисовывает открытую панель/цели/справку ---
	fake.set_language("ru")
	panel.toggle("milestones")
	await process_frame
	panel.update_status(goals_status)
	await process_frame
	var ru_goal_text := _rendered_text(panel, "milestones")
	_check(ru_goal_text.find("основные 4/10") != -1,
		"F9: ru-цели не отрисованы: '%s'" % ru_goal_text.substr(0, 60))
	fake.set_language("en")
	var switched_status := goals_status.duplicate(true)
	switched_status["language"] = "en"
	panel.update_status(switched_status)
	var en_goal_text := _rendered_text(panel, "milestones")
	_check(en_goal_text != ru_goal_text, "F9: цели не перерисованы при смене языка")
	_check(en_goal_text.find("core 4/10") != -1 and not _has_cyrillic(en_goal_text),
		"F9: en-цели не 'core 4/10'/с кириллицей: '%s'" % en_goal_text.substr(0, 80))
	fake.set_language("ru")
	panel.update_status(goals_status)
	await process_frame
	var back_text := _rendered_text(panel, "milestones")
	_check(back_text.find("основные 4/10") != -1,
		"F9: обратный ru не вернул русские цели")
	panel.toggle("help")
	await process_frame
	panel.update_status(goals_status)
	await process_frame
	var ru_help_text := _rendered_text(panel, "help")
	fake.set_language("en")
	var en_help_status := goals_status.duplicate(true)
	en_help_status["language"] = "en"
	panel.update_status(en_help_status)
	var en_help_text := _rendered_text(panel, "help")
	_check(en_help_text != ru_help_text and en_help_text.find("[FIRST STEPS]") != -1,
		"F9: справка не перерисована на en за кадр")
	_check(not _has_cyrillic(en_help_text), "F9: en-справка содержит кириллицу")
	fake.set_language("ru")
	panel.update_status(goals_status)
	await process_frame

	panel.close()
	await process_frame
	_check(not bool(panel.is_open()), "close: панель осталась открытой")

	# Освобождаем все узлы и FakeSim до quit, чтобы не было ObjectDB leak.
	holder.free()
	fresh_holder.free()
	fake.free()

	if _failures.is_empty():
		print("SELFTEST OK: %d checks passed (18 panels, 1000 residents, 60 milestones)" % _passes)
		quit(0)
	else:
		print("SELFTEST FAILED: %d passed, %d failed" % [_passes, _failures.size()])
		quit(1)
