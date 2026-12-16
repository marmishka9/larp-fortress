extends SceneTree
## Headless-самопроверка панелей и окна прокрутки (M46-UI-01).
##
## Запуск из корня репозитория:
##   "${GODOT_BIN:-godot}" --headless --path godot -s res://ui/selftest_panels.gd
## Код возврата 0 — все проверки прошли, 1 — есть провал (строки FAIL в логе).
##
## Проверяет все 18 панелей из PANEL_ORDER:
##   * toggle открывает панель, тело не пустое, в подсказке есть Esc;
##   * page * line_height <= фактическая высота тела Label (_label.size.y),
##     line_height включает line_spacing;
##   * PgDn до конца доходит до _max_scroll(), последняя строка тела видна
##     в _label.text и строк в Label не больше page;
##   * Home/End работают, колесо у предела возвращает false (нет лишнего кадра);
##   * справка: последняя строка тела («колесо … прокрутка панели») достижима;
##   * 1000 жителей: все 1000 строк в _body_lines, обрезки «… ещё» нет, клик
##     по строке последнего жителя центрирует камеру на 1000-м жителе;
##   * 60 целей: все строки в _body_lines;
##   * мини-карта: одна строка «центр», кэш отдаёт тот же текст на том же тике
##     и перестраивается при смене камеры/тика.

const PANELS_SCRIPT := preload("res://ui/panels.gd")
const VIEW_W := 1440
const VIEW_H := 900
const RESIDENT_COUNT := 1000
const MILESTONE_COUNT := 60


class FakeSim extends Object:
	var moved := Vector3i.ZERO

	func get_status() -> Dictionary:
		return {"camera_x": 0, "camera_y": 0}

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
		milestones.append("цель %d: построить и заселить сектор" % (i + 1))
		done.append(i % 2 == 0)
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
		"history_recent": ["y1 основание", "y2 семья", "y3 голод", "y4 рейд", "y5 мир"],
		"legend_recent": ["герой 1", "артефакт 2", "осада 3"],
		"event_log": ["[neon-depths] житель умер"],
		"io": "save ok",
	}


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
