extends SceneTree
## Headless-самопроверка HUD-строки, локализации ascii_view и F9 (M47-UI-HUD-01).
##
## Запуск из корня репозитория:
##   "${GODOT_BIN:-godot}" --headless --path godot -s res://ui/selftest_hud.gd
## Код возврата 0 — все проверки прошли, 1 — есть провал (строки FAIL в логе).
##
## Проверяет acceptance задачи:
##   §7.17: HUD-строка под картой: ОБУЧЕНИЕ i/7 (+ Space при паузе) → ЦЕЛЬ i/10
##          p/t → ДАЛЬШЕ → ВСЕ ЦЕЛИ ВЫПОЛНЕНЫ; баннер ЦЕЛЬ ВЫПОЛНЕНА 8 с;
##          после load баннер не проигрывается; layout 80×25 без перекрытий.
##   §7.21: при locale=en отрисованные строки ascii_view (TopBar, правое меню,
##          HUD, BottomLog chrome, StatusLine-режим) без кириллицы.
##   §7.22: F9 переключает ru↔en за один кадр через _host.toggle_language()
##          и через fallback _sim.set_language, без потери состояния мира;
##          правое меню, HUD и статус перерисовываются.
##   §7.25: упаковка UI-строк ascii_view с 1000 жителей укладывается в 1 мс.
##
## FakeSim читает настоящие locales/ru.json и locales/en.json (если файлы
## доступны), чтобы проверять реальные переводы без C++-расширения.

const VIEW_SCRIPT := preload("res://ui/ascii_view.gd")
const VIEW_W := 1280
const VIEW_H := 800
const SMALL_W := 640
const SMALL_H := 400
const PERF_FRAMES := 200
const PERF_BUDGET_MS := 1.0


class FakeSim extends Object:
	var language: String = "ru"
	var status: Dictionary = {}
	var locales: Dictionary = {}
	var set_language_calls: int = 0
	var world_marker: int = 42

	const FALLBACK_RU := {
		"hud.tutorial_step": "ОБУЧЕНИЕ {index}/{total}: {title}",
		"hud.goal": "ЦЕЛЬ {index}/{total}: {title} {progress}/{target}",
		"hud.goal_done": "ЦЕЛЬ ВЫПОЛНЕНА: {title}",
		"hud.goal_distant": "ДАЛЬШЕ: {title} {progress}/{target}",
		"hud.goal_all_done": "ВСЕ ЦЕЛИ ВЫПОЛНЕНЫ · O — цели",
		"hud.paused_hint": "Space — продолжить",
		"ui.menu.title": "МЕНЮ",
		"ui.menu.panels": "ПАНЕЛИ",
		"ui.menu.state": "СОСТОЯНИЕ",
		"ui.menu.event": "СОБЫТИЕ",
		"ui.menu.no_events": "нет событий",
		"ui.designation.off": "выкл",
		"ui.designation.label": "РЕЖИМ: {mode}",
		"ui.topbar.title": "ГЛУБИНА",
		"ui.log.event": "событие",
		"ui.log.chronicle": "хроника",
		"ui.log.legends": "легенды",
		"weather.clear": "Ясно",
		"weather.season.spring": "Весна",
		"ui.topbar.wind": "ветер",
	}
	const FALLBACK_EN := {
		"hud.tutorial_step": "TUTORIAL {index}/{total}: {title}",
		"hud.goal": "GOAL {index}/{total}: {title} {progress}/{target}",
		"hud.goal_done": "GOAL COMPLETE: {title}",
		"hud.goal_distant": "NEXT: {title} {progress}/{target}",
		"hud.goal_all_done": "ALL GOALS COMPLETE · O — goals",
		"hud.paused_hint": "Space — resume",
		"ui.menu.title": "MENU",
		"ui.menu.panels": "PANELS",
		"ui.menu.state": "STATE",
		"ui.menu.event": "EVENT",
		"ui.menu.no_events": "no events",
		"ui.designation.off": "off",
		"ui.designation.label": "MODE: {mode}",
		"ui.topbar.title": "NEON DEPTHS",
		"ui.log.event": "event",
		"ui.log.chronicle": "chronicle",
		"ui.log.legends": "legends",
		"weather.clear": "Clear",
		"weather.season.spring": "Spring",
		"ui.topbar.wind": "wind",
	}

	func _init() -> void:
		_load_locales()

	func _load_locales() -> void:
		var base := ProjectSettings.globalize_path("res://")
		for code in ["ru", "en"]:
			var candidates: Array = [
				base.path_join("../locales/%s.json" % code),
				base + "../locales/%s.json" % code,
				base + "locales/%s.json" % code,
				"../locales/%s.json" % code,
				"locales/%s.json" % code,
				"res://../locales/%s.json" % code,
			]
			for raw_path in candidates:
				var path := str(raw_path)
				if not FileAccess.file_exists(path):
					continue
				var file := FileAccess.open(path, FileAccess.READ)
				if file == null:
					continue
				var parsed: Variant = JSON.parse_string(file.get_as_text())
				if parsed is Dictionary:
					locales[code] = parsed
					break

	func ui_text(key: String) -> String:
		var table: Dictionary = locales.get(language, {})
		if table.has(key):
			return str(table[key])
		var en_table: Dictionary = locales.get("en", {})
		if en_table.has(key):
			return str(en_table[key])
		var fallback_table: Dictionary = FALLBACK_EN if language == "en" else FALLBACK_RU
		if fallback_table.has(key):
			return str(fallback_table[key])
		return key

	func get_status() -> Dictionary:
		var copy: Dictionary = status.duplicate(true)
		copy["language"] = language
		return copy

	func set_language(code: String) -> bool:
		if code != "ru" and code != "en":
			return false
		language = code
		set_language_calls += 1
		return true

	func get_language() -> String:
		return language

	func set_status(next: Dictionary) -> void:
		status = next
		language = str(next.get("language", language))


class FakeHost extends Node:
	var paused: bool = true
	var toggle_calls: int = 0
	var frame_requests: int = 0
	var sim: Object = null

	func toggle_language() -> void:
		toggle_calls += 1
		if sim != null and sim.has_method("set_language"):
			var current := str(sim.call("get_language"))
			sim.call("set_language", "en" if current != "en" else "ru")
		request_frame()

	func request_frame() -> void:
		frame_requests += 1


## Хост без toggle_language: проверяет fallback F9 → _sim.set_language.
class FakeHostPlain extends Node:
	var paused: bool = true
	var frame_requests: int = 0

	func request_frame() -> void:
		frame_requests += 1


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


func _has_cyrillic(text: String) -> bool:
	for i in text.length():
		var code := text.unicode_at(i)
		if code >= 0x0400 and code <= 0x04FF:
			return true
	return false


func _first_cyrillic(text: String) -> String:
	for i in text.length():
		var code := text.unicode_at(i)
		if code >= 0x0400 and code <= 0x04FF:
			var start := maxi(0, i - 12)
			var finish := mini(text.length(), i + 16)
			return text.substr(start, finish - start)
	return ""


func _base_status(language: String = "ru") -> Dictionary:
	var goal_keys: Array = [
		"work", "shelter", "farm", "pop25", "bars", "trade", "families",
		"raid", "pop50", "pop100", "stone500", "bars500", "pop500", "pop1000",
	]
	var goal_target: Array = [25, 8, 4, 25, 10, 3, 3, 1, 50, 100, 500, 500, 500, 1000]
	var goal_done: Array = []
	var goal_progress: Array = []
	for i in goal_keys.size():
		goal_done.append(false)
		goal_progress.append(0)
	var tutorial_keys: Array = [
		"dig", "shelter", "farm", "people", "production", "trade", "defense",
	]
	var tutorial_target: Array = [1, 5, 4, 25, 5, 1, 1]
	var tutorial_done: Array = []
	var tutorial_progress: Array = []
	for i in tutorial_keys.size():
		tutorial_done.append(false)
		tutorial_progress.append(0)
	return {
		"language": language,
		"tick": 100,
		"world_z": 64,
		"surface_z": 40,
		"camera_x": 0,
		"camera_y": 0,
		"month": 1,
		"weather": "clear",
		"season": "spring",
		"weather_wind_x": 1.0,
		"weather_wind_y": 2.0,
		"weather_precip": 0.0,
		"sc_residents": 20,
		"sc_population": 20,
		"sc_food": 600,
		"sc_water": 800,
		"sc_power_served": 0,
		"sc_power_demand": 0,
		"sc_designations": 0,
		"sc_families": 0,
		"sc_children": 0,
		"sc_births": 0,
		"sc_eating": 0,
		"sc_graves": 0,
		"sc_farms": 0,
		"sc_stone": 300,
		"sc_wood": 100,
		"sc_stock_bars": 0,
		"sc_raiders": 0,
		"io": "save ok",
		"event_log": ["[neon-depths] ready"],
		"history_recent": ["y1 start"],
		"legend_recent": ["hero 1"],
		"event_pending": false,
		"goal_keys": goal_keys,
		"goal_done": goal_done,
		"goal_progress": goal_progress,
		"goal_target": goal_target,
		"goal_core_count": 10,
		"goal_current_index": 0,
		"goal_notice_seq": 0,
		"tutorial_keys": tutorial_keys,
		"tutorial_done": tutorial_done,
		"tutorial_progress": tutorial_progress,
		"tutorial_target": tutorial_target,
		"tutorial_step": 0,
		"tutorial_enabled": true,
		"tutorial_done_count": 0,
		"difficulty": "normal",
		"difficulty_index": 1,
		"residents": [],
		"raiders": [],
	}


func _make_view(holder: Control, sim: Object, host: Node) -> Variant:
	holder.name = "SelftestHudRoot"
	root.add_child(holder)
	holder.position = Vector2.ZERO
	holder.size = Vector2(VIEW_W, VIEW_H)
	var view: Variant = VIEW_SCRIPT.new()
	view.name = "AsciiViewSelftest"
	holder.add_child(view)
	view.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	view.setup(sim, host)
	return view


func _rects_overlap(a: Rect2, b: Rect2) -> bool:
	var eps := 0.001
	return (a.position.x < b.position.x + b.size.x - eps
		and a.position.x + a.size.x > b.position.x + eps
		and a.position.y < b.position.y + b.size.y - eps
		and a.position.y + a.size.y > b.position.y + eps)


func _check_layout(view: Variant, label: String) -> void:
	var frame_rect: Rect2 = view._frame_panel.get_global_rect()
	var hud_rect: Rect2 = view._hud_panel.get_global_rect()
	var bottom_rect: Rect2 = view._bottom_panel.get_global_rect()
	var status_rect: Rect2 = view._status_panel.get_global_rect()
	var right_rect: Rect2 = view._right_panel.get_global_rect()
	_check(view._hud_panel != null and view._hud_label != null,
		"%s: HUD-узлы не созданы" % label)
	_check(absf(hud_rect.size.y - 22.0) <= 0.1,
		"%s: HUD height=%.2f, expected 22" % [label, hud_rect.size.y])
	_check(hud_rect.size.x > 1.0 and hud_rect.size.x <= bottom_rect.size.x + 0.01,
		"%s: HUD width=%.2f не на ширину карты (лог %.2f)" % [
			label, hud_rect.size.x, bottom_rect.size.x,
		])
	_check(not _rects_overlap(frame_rect, hud_rect),
		"%s: HUD перекрывает карту frame=%s hud=%s" % [label, str(frame_rect), str(hud_rect)])
	_check(not _rects_overlap(hud_rect, bottom_rect),
		"%s: HUD перекрывает BottomLog hud=%s log=%s" % [label, str(hud_rect), str(bottom_rect)])
	_check(not _rects_overlap(hud_rect, status_rect),
		"%s: HUD перекрывает StatusLine" % label)
	_check(not _rects_overlap(frame_rect, bottom_rect),
		"%s: карта перекрывает BottomLog" % label)
	_check(not _rects_overlap(frame_rect, status_rect),
		"%s: карта перекрывает StatusLine" % label)
	_check(not _rects_overlap(hud_rect, right_rect),
		"%s: HUD перекрывает правое меню" % label)
	_check(frame_rect.position.y + frame_rect.size.y <= hud_rect.position.y + 0.01,
		"%s: карта ниже HUD (frame.end=%.2f hud.y=%.2f)" % [
			label, frame_rect.position.y + frame_rect.size.y, hud_rect.position.y,
		])
	_check(hud_rect.position.y + hud_rect.size.y <= bottom_rect.position.y + 0.01,
		"%s: HUD ниже BottomLog" % label)
	_check(bottom_rect.position.y + bottom_rect.size.y <= status_rect.position.y + 0.01,
		"%s: BottomLog ниже StatusLine" % label)
	_check(view._hud_label.size.x > 0.0 and view.rows >= 1,
		"%s: HUD label/сетка вырождены (label_w=%.2f rows=%d)" % [
			label, view._hud_label.size.x, view.rows,
		])


func _run() -> void:
	root.size = Vector2i(VIEW_W, VIEW_H)
	var holder := Control.new()
	var sim := FakeSim.new()
	var host := FakeHost.new()
	host.sim = sim
	var view: Variant = _make_view(holder, sim, host)
	await process_frame
	await process_frame
	await process_frame

	_check(sim.locales.has("ru") and sim.locales.has("en"),
		"locales/ru.json и locales/en.json не найдены рядом с проектом")
	_check(view.panels != null, "оверлей-панели не созданы")
	if view.panels != null:
		_check(view.panels.PANEL_ORDER.size() == 18,
			"PANEL_ORDER size=%d, expected 18" % view.panels.PANEL_ORDER.size())
	view.set_date("Year 1 / Month 1 / Day 1")
	view.set_report(0)

	# --- §7.17: HUD-строка ---------------------------------------------------
	host.paused = true
	var base := _base_status("ru")
	sim.set_status(base)
	view.set_panels_status(sim.get_status())
	await process_frame
	var hud_text := str(view._hud_label.text)
	_check(hud_text.find("ОБУЧЕНИЕ 1/7:") != -1,
		"HUD обучение: '%s'" % hud_text)
	_check(hud_text.find("Space — продолжить") != -1,
		"HUD обучение при паузе без подсказки Space: '%s'" % hud_text)
	host.paused = false
	view.set_panels_status(sim.get_status())
	hud_text = str(view._hud_label.text)
	_check(hud_text.find("ОБУЧЕНИЕ 1/7:") != -1,
		"HUD обучение без паузы: '%s'" % hud_text)
	_check(hud_text.find("Space — продолжить") == -1,
		"HUD обучение без паузы показывает подсказку Space: '%s'" % hud_text)

	# Обучение выключено — только строка цели.
	var goal_status := _base_status("ru")
	goal_status["tutorial_enabled"] = false
	goal_status["tutorial_step"] = -1
	goal_status["goal_progress"][0] = 2
	sim.set_status(goal_status)
	view.set_panels_status(sim.get_status())
	hud_text = str(view._hud_label.text)
	_check(hud_text.find("ЦЕЛЬ 1/10:") != -1 and hud_text.find("2/25") != -1,
		"HUD цель: '%s'" % hud_text)

	# Обучение завершено (step = -1) — тоже строка цели.
	var done_tutorial := goal_status.duplicate(true)
	done_tutorial["tutorial_enabled"] = true
	done_tutorial["tutorial_step"] = -1
	done_tutorial["tutorial_done_count"] = 7
	sim.set_status(done_tutorial)
	view.set_panels_status(sim.get_status())
	hud_text = str(view._hud_label.text)
	_check(hud_text.find("ЦЕЛЬ 1/10:") != -1,
		"HUD после обучения: '%s'" % hud_text)

	# 10/10 основных — дальняя веха «ДАЛЬШЕ».
	var distant := _base_status("ru")
	distant["tutorial_enabled"] = false
	distant["tutorial_step"] = -1
	for i in 10:
		distant["goal_done"][i] = true
		distant["goal_progress"][i] = int(distant["goal_target"][i])
	distant["goal_current_index"] = 10
	distant["goal_progress"][10] = 120
	sim.set_status(distant)
	view.set_panels_status(sim.get_status())
	hud_text = str(view._hud_label.text)
	_check(hud_text.find("ДАЛЬШЕ:") != -1 and hud_text.find("120/500") != -1,
		"HUD дальняя веха: '%s'" % hud_text)

	# Все 14 выполнены.
	var all_done := distant.duplicate(true)
	for i in 14:
		all_done["goal_done"][i] = true
		all_done["goal_progress"][i] = int(all_done["goal_target"][i])
	sim.set_status(all_done)
	view.set_panels_status(sim.get_status())
	hud_text = str(view._hud_label.text)
	_check(hud_text.find("ВСЕ ЦЕЛИ ВЫПОЛНЕНЫ · O — цели") != -1,
		"HUD все цели: '%s'" % hud_text)

	# Баннер выполнения цели 8 (raid): seq вырос с 0 до 1.
	sim.set_status(goal_status)
	view.set_panels_status(sim.get_status())
	var banner_status := goal_status.duplicate(true)
	banner_status["goal_done"][7] = true
	banner_status["goal_progress"][7] = 1
	banner_status["goal_notice_seq"] = 1
	sim.set_status(banner_status)
	view.set_panels_status(sim.get_status())
	hud_text = str(view._hud_label.text)
	_check(hud_text.find("ЦЕЛЬ ВЫПОЛНЕНА:") != -1,
		"HUD баннер выполнения цели: '%s'" % hud_text)
	_check(view.GOAL_NOTICE_MS == 8000,
		"GOAL_NOTICE_MS=%d, expected 8000" % int(view.GOAL_NOTICE_MS))
	_check(int(view._goal_notice_until_ms) > Time.get_ticks_msec(),
		"баннер не активен по таймеру")
	# Таймер баннера истекает — возврат к строке цели.
	view._goal_notice_until_ms = Time.get_ticks_msec() - 1
	view._refresh_hud()
	hud_text = str(view._hud_label.text)
	_check(hud_text.find("ЦЕЛЬ ВЫПОЛНЕНА:") == -1,
		"баннер не исчез после 8 с: '%s'" % hud_text)

	# load/сброс seq: баннер не проигрывается.
	var reset_status := goal_status.duplicate(true)
	reset_status["goal_notice_seq"] = 0
	sim.set_status(reset_status)
	view.set_panels_status(sim.get_status())
	var load_status := reset_status.duplicate(true)
	load_status["goal_done"][7] = true
	load_status["goal_progress"][7] = 1
	load_status["goal_notice_seq"] = 0
	sim.set_status(load_status)
	view.set_panels_status(sim.get_status())
	hud_text = str(view._hud_label.text)
	_check(hud_text.find("ЦЕЛЬ ВЫПОЛНЕНА:") == -1,
		"после load баннер проигран: '%s'" % hud_text)

	# --- §7.22: F9 ru → en через _host.toggle_language() ---------------------
	sim.set_status(goal_status)
	view.set_panels_status(sim.get_status())
	view.slice_z = 33
	var marker_before := sim.world_marker
	var tick_before := int(sim.status["tick"])
	view._input(_key(KEY_F9))
	hud_text = str(view._hud_label.text)
	_check(host.toggle_calls == 1, "F9 не вызвал host.toggle_language (calls=%d)" % host.toggle_calls)
	_check(sim.get_language() == "en", "F9 не переключил sim на en: '%s'" % sim.get_language())
	_check(sim.world_marker == marker_before and int(view._status["tick"]) == tick_before,
		"F9 потерял состояние мира")
	_check(view.slice_z == 33, "F9 сбросил slice_z")
	_check(hud_text.find("GOAL 1/10:") != -1,
		"F9 HUD не перерисован на en: '%s'" % hud_text)
	var title_text := str(view._title_label.text)
	var top_text := str(view._top_right.text)
	var menu_text := str(view._right_menu.text)
	var log_text := str(view._bottom_log.text)
	var mode_text := str(view.designation_label())
	_check(title_text.find("NEON DEPTHS") != -1, "TopBar title en: '%s'" % title_text)
	_check(menu_text.find("MENU") != -1 and menu_text.find("PANELS") != -1
		and menu_text.find("CONTROLS") != -1 and menu_text.find("STATE") != -1
		and menu_text.find("EVENT") != -1 and menu_text.find("no events") != -1,
		"правое меню не переведено на en")
	_check(log_text.find("event") != -1, "BottomLog chrome en: '%s'" % log_text)
	_check(mode_text.find("MODE:") != -1, "StatusLine режим en: '%s'" % mode_text)
	_check(top_text.find("Report: 0") != -1 and top_text.find("wind") != -1
		and top_text.find("Clear") != -1 and top_text.find("Spring") != -1,
		"TopBar en не переведён: '%s'" % top_text)
	# §7.21: 0 кириллицы в отрисованных строках ascii_view (locale=en).
	for pair in [
		["title", title_text],
		["topbar", top_text],
		["right_menu", menu_text],
		["hud", hud_text],
		["bottom_log", log_text],
		["designation", mode_text],
	]:
		var label := str(pair[0])
		var value := str(pair[1])
		_check(not _has_cyrillic(value),
			"en %s содержит кириллицу: '%s'" % [label, _first_cyrillic(value)])
	view.set_status("tick %d · %s" % [tick_before, view.designation_label()])
	_check(not _has_cyrillic(str(view._status_label.text)),
		"en StatusLine содержит кириллицу: '%s'" % str(view._status_label.text))

	# F9 обратно en → ru, без перезапуска и потери тика/маркера.
	view._input(_key(KEY_F9))
	_check(host.toggle_calls == 2, "повторный F9 не вызвал host (calls=%d)" % host.toggle_calls)
	_check(sim.get_language() == "ru", "F9 не вернул ru: '%s'" % sim.get_language())
	_check(sim.world_marker == marker_before and int(view._status["tick"]) == tick_before,
		"обратный F9 потерял состояние мира")
	menu_text = str(view._right_menu.text)
	hud_text = str(view._hud_label.text)
	_check(menu_text.find("МЕНЮ") != -1 and menu_text.find("ПАНЕЛИ") != -1,
		"правое меню не вернулось на ru")
	_check(hud_text.find("ЦЕЛЬ 1/10:") != -1,
		"HUD не вернулся на ru: '%s'" % hud_text)
	_check(str(view.designation_label()).find("РЕЖИМ:") != -1,
		"StatusLine не вернулся на ru: '%s'" % str(view.designation_label()))

	# Fallback: хост без toggle_language — F9 зовёт _sim.set_language.
	var plain_host := FakeHostPlain.new()
	view._host = plain_host
	sim.set_status(goal_status)
	view.set_panels_status(sim.get_status())
	sim.set_language_calls = 0
	view._input(_key(KEY_F9))
	_check(sim.get_language() == "en" and sim.set_language_calls == 1,
		"F9 fallback не вызвал sim.set_language (lang=%s calls=%d)" % [
			sim.get_language(), sim.set_language_calls,
		])
	_check(str(view._right_menu.text).find("MENU") != -1,
		"F9 fallback не перерисовал правое меню")
	_check(not _has_cyrillic(str(view._hud_label.text)),
		"F9 fallback HUD содержит кириллицу: '%s'" % str(view._hud_label.text))
	view._input(_key(KEY_F9))
	_check(sim.get_language() == "ru", "F9 fallback не вернул ru")

	# Существующие хоткеи назначений не сломаны (1..8/0).
	view._host = host
	view._input(_key(KEY_2))
	_check(str(view.designation_mode) == "chop",
		"хоткей 2 (рубить) сломан: '%s'" % str(view.designation_mode))
	view._input(_key(KEY_0))
	_check(str(view.designation_mode) == "",
		"хоткей 0 (отмена) сломан: '%s'" % str(view.designation_mode))

	# --- §7.17 layout: окно 80×25 не перекрывает карту/лог/статус --------
	view._apply_layout()
	_check_layout(view, "%dx%d" % [VIEW_W, VIEW_H])
	holder.size = Vector2(SMALL_W, SMALL_H)
	await process_frame
	await process_frame
	view._apply_layout()
	_check_layout(view, "80x25")
	holder.size = Vector2(VIEW_W, VIEW_H)
	await process_frame
	await process_frame
	view._apply_layout()

	# --- §7.25: упаковка UI ascii_view не выходит за 1 мс -------------------
	var perf_status := _base_status("ru")
	perf_status["tutorial_enabled"] = false
	perf_status["tutorial_step"] = -1
	var residents: Array = []
	for i in 1000:
		residents.append(Vector3i(i % 60, int(i / 60) % 40, 5))
	perf_status["residents"] = residents
	sim.set_status(perf_status)
	view.set_panels_status(perf_status)
	var perf_start := Time.get_ticks_usec()
	for i in PERF_FRAMES:
		view.set_panels_status(perf_status)
	var perf_elapsed := Time.get_ticks_usec() - perf_start
	var avg_ms := float(perf_elapsed) / float(PERF_FRAMES) / 1000.0
	print("SELFTEST perf: ascii_view refresh=%.3f ms/frame (1000 residents, budget %.1f ms)" % [
		avg_ms, PERF_BUDGET_MS,
	])
	_check(avg_ms < PERF_BUDGET_MS,
		"упаковка UI ascii_view %.3f ms > %.1f ms" % [avg_ms, PERF_BUDGET_MS])

	# Освобождаем узлы и объекты до quit (без ObjectDB leak).
	holder.free()
	host.free()
	plain_host.free()
	sim.free()

	if _failures.is_empty():
		print("SELFTEST OK: %d checks passed (HUD, locale, F9, layout, perf)" % _passes)
		quit(0)
	else:
		print("SELFTEST FAILED: %d passed, %d failed" % [_passes, _failures.size()])
		quit(1)
