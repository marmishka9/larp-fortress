extends SceneTree
## Headless-самопроверка стартового экрана и prefs (M47-UI-START-01).
##
## Запуск из корня репозитория:
##   "${GODOT_BIN:-godot}" --headless --path godot -s res://ui/selftest_start.gd
## Код возврата 0 — все проверки прошли, 1 — есть провал (строки FAIL в логе).
##
## Проверяет §7.7, §7.12 (часть start), §7.15, §7.16, §7.22 (часть start):
##   * start_screen.gd показывает до генерации мира 7 строк (язык, сложность,
##     сид, обучение, Начать, Продолжить, Выход);
##   * ↑/↓/←/→/Enter/мышь/клик работают, Esc не запускает игру и не скрывает
##     экран, Продолжить без сейва неактивна;
##   * сид редактируется цифрами/Backspace, пустой/нечисловой красный и не
##     запускает (start.error_seed), нецифровой ввод игнорируется;
##   * F9 переключает ru↔en за один кадр (симуляция + все подписи), выбор
##     пишется в prefs;
##   * prefs user://neon_depths_prefs.cfg переживает перезапуск (language,
##     tutorial, difficulty, seed); битый/отсутствующий/мусорный/частичный
##     файл читается безопасным парсером без ConfigFile.load на сыром тексте:
##     дефолты (ru, обучение вкл, normal, seed 20261213) без ERROR в логе;
##   * write_language_pref сохраняет tutorial/difficulty/seed валидного prefs
##     и пишет полный валидный конфиг на битом, без ERROR (проверка отдельным
##     процессом: в выводе нет ERROR/SCRIPT ERROR);
##   * main.gd: новый старт с обучением → paused=true, start_new_game(seed, 0)
##     (Спокойный) + set_tutorial_enabled(true), статус tutorial_step=0/0;
##     старт без обучения + Суровый → difficulty_index=2, tutorial_enabled
##     false, tutorial_step=-1, tutorial_done_count=0, paused=false;
##     main.set_tutorial_enabled(false) снимает паузу и HUD показывает цель;
##   * «Продолжить» на битом сейве остаётся на экране с start.error_load;
##     успешное «Продолжить» с валидным v14-сейвом грузит партию (harsh,
##     обучение выкл, seed 12345) без паузы; main.start_demo(20261213) —
##     normal, обучение вкл, без паузы, экран скрыт;
##   * HUD-строка: ОБУЧЕНИЕ 1/7 + Space с обучением, затем только строка цели;
##   * стартовый экран показывает подсказку о влиянии сложности (запасы и
##     рейдеры, D-008).

const START_SCREEN_SCRIPT := preload("res://ui/start_screen.gd")
const MAIN_SCENE_PATH := "res://main.tscn"
const PREFS_UNIT := "user://neon_depths_selftest_start_unit_prefs.cfg"
const SAVE_UNIT := "user://neon_depths_selftest_start_unit.ndw"
const PREFS_BROKEN := "user://neon_depths_selftest_start_broken_prefs.cfg"
const PREFS_BROKEN_WRITE := "user://neon_depths_selftest_start_broken_write_prefs.cfg"
const PREFS_GARBAGE := "user://neon_depths_selftest_start_garbage_prefs.cfg"
const PREFS_PARTIAL := "user://neon_depths_selftest_start_partial_prefs.cfg"
const PREFS_MAIN := "user://neon_depths_selftest_start_main_prefs.cfg"
const SAVE_MAIN := "user://neon_depths_selftest_start_main.ndw"
const VIEW_W := 1440
const VIEW_H := 900


## Поддельная симуляция для модульных проверок экрана: язык, ui_text, prefs.
class FakeSim extends RefCounted:
	var lang: String = "ru"
	var texts_ru: Dictionary = {
		"start.title": "ГЛУБИНА",
		"start.language": "Язык",
		"start.difficulty": "Сложность",
		"start.seed": "Сид",
		"start.tutorial": "Обучение",
		"start.start": "Начать",
		"start.continue": "Продолжить",
		"start.quit": "Выход",
		"start.error_seed": "Сид должен быть числом",
		"start.error_load": "Не удалось загрузить сохранение",
		"start.difficulty.calm": "Спокойный",
		"start.difficulty.normal": "Обычный",
		"start.difficulty.harsh": "Суровый",
		"start.tutorial_on": "вкл",
		"start.tutorial_off": "выкл",
		"start.controls": "↑/↓ — выбор · ←/→ — значение · Enter — действие · мышь — клик",
		"common.language.ru": "RU",
		"common.language.en": "EN",
		"ui.menu.food": "еда",
		"ui.menu.water": "вода",
		"ui.menu.stone": "камень",
		"ui.menu.wood": "дерево",
		"ui.menu.raiders": "рейдеры",
	}
	var texts_en: Dictionary = {
		"start.title": "NEON DEPTHS",
		"start.language": "Language",
		"start.difficulty": "Difficulty",
		"start.seed": "Seed",
		"start.tutorial": "Tutorial",
		"start.start": "Start",
		"start.continue": "Continue",
		"start.quit": "Quit",
		"start.error_seed": "Seed must be a number",
		"start.error_load": "Failed to load save",
		"start.difficulty.calm": "Calm",
		"start.difficulty.normal": "Normal",
		"start.difficulty.harsh": "Harsh",
		"start.tutorial_on": "on",
		"start.tutorial_off": "off",
		"start.controls": "Up/Down — select · Left/Right — value · Enter — action · mouse — click",
		"common.language.ru": "RU",
		"common.language.en": "EN",
		"ui.menu.food": "food",
		"ui.menu.water": "water",
		"ui.menu.stone": "stone",
		"ui.menu.wood": "wood",
		"ui.menu.raiders": "raiders",
	}

	func set_language(code: String) -> bool:
		if code != "ru" and code != "en":
			return false
		lang = code
		return true

	func get_language() -> String:
		return lang

	func ui_text(key: String) -> String:
		var table: Dictionary = texts_ru if lang == "ru" else texts_en
		if table.has(key):
			return str(table[key])
		return key


## Поддельный хост: ловит сигналы экрана и вызовы set_language.
class FakeHost extends RefCounted:
	var set_language_calls: Array = []
	var starts: Array = []
	var continues: int = 0
	var quits: int = 0
	var sim = null

	func set_language(code: String) -> bool:
		set_language_calls.append(code)
		if code != "ru" and code != "en":
			return false
		if sim != null:
			sim.set_language(code)
		return true

	func _on_start(seed: int, difficulty_index: int, tutorial_enabled: bool) -> void:
		starts.append([seed, difficulty_index, tutorial_enabled])

	func _on_continue() -> void:
		continues += 1

	func _on_quit() -> void:
		quits += 1


var _passes: int = 0
var _failures: PackedStringArray = PackedStringArray()


func _initialize() -> void:
	var args := OS.get_cmdline_user_args()
	if args.size() >= 2 and (args[0] == "--probe-load-prefs" or args[0] == "--probe-write-language"):
		_run_probe(args)
		return
	_run()


## Дочерний режим: проверяет prefs в отдельном процессе, чтобы родитель мог
## убедиться, что в логе Godot нет движковых `ERROR`/`SCRIPT ERROR`.
func _run_probe(args: PackedStringArray) -> void:
	if args[0] == "--probe-load-prefs":
		for i in range(1, args.size()):
			var screen: Variant = START_SCREEN_SCRIPT.new()
			screen.prefs_path = args[i]
			screen.load_prefs()
			print("PROBE_LOAD_RESULT:%s:%s:%d:%s:%s" % [
				str(screen.language),
				"true" if bool(screen.tutorial_enabled) else "false",
				int(screen.difficulty_index),
				str(screen.seed_text),
				args[i],
			])
			screen.free()
		quit(0)
		return
	if args[0] == "--probe-write-language":
		for i in range(1, args.size()):
			var ok := START_SCREEN_SCRIPT.write_language_pref(args[i], "en")
			print("PROBE_WRITE_RESULT:%s:%s" % ["ok" if ok else "fail", args[i]])
		quit(0)
		return
	quit(2)


func _run_child(mode: String, paths: Array) -> Dictionary:
	var output: Array = []
	var args := PackedStringArray([
		"--headless",
		"--path",
		ProjectSettings.globalize_path("res://"),
		"-s",
		"res://ui/selftest_start.gd",
		"--",
		mode,
	])
	for path in paths:
		args.append(str(path))
	var rc := OS.execute(OS.get_executable_path(), args, output, true)
	var text := ""
	for line in output:
		text += str(line) + "\n"
	return {"rc": int(rc), "output": text}


func _log_has_error(text: String) -> bool:
	for raw_line in text.split("\n"):
		var line := str(raw_line)
		if line.find("ERROR") != -1:
			return true
	return false


func _check(cond: bool, message: String) -> void:
	if cond:
		_passes += 1
	else:
		_failures.append(message)
		print("SELFTEST FAIL: " + message)


func _key(code: int, unicode: int = 0) -> InputEventKey:
	var ev := InputEventKey.new()
	ev.keycode = code
	ev.physical_keycode = code
	ev.pressed = true
	ev.unicode = unicode
	return ev


func _click(position: Vector2) -> InputEventMouseButton:
	var ev := InputEventMouseButton.new()
	ev.button_index = MOUSE_BUTTON_LEFT
	ev.pressed = true
	ev.position = position
	return ev


func _press(screen: Variant, code: int, unicode: int = 0) -> void:
	screen.handle_key_event(_key(code, unicode))


func _row_center(screen: Variant, row: int) -> Vector2:
	var rect: Rect2 = screen.get_row_rect(row)
	return rect.position + rect.size * 0.5


func _remove_file(path: String) -> void:
	if FileAccess.file_exists(path):
		DirAccess.remove_absolute(ProjectSettings.globalize_path(path))


func _write_text(path: String, text: String) -> void:
	var file := FileAccess.open(path, FileAccess.WRITE)
	if file != null:
		file.store_string(text)
		file.close()


func _make_screen(
	host: FakeHost, sim: FakeSim, prefs_path: String, save_path: String
) -> Array:
	var holder := Control.new()
	holder.name = "SelftestStartHolder"
	root.add_child(holder)
	holder.position = Vector2.ZERO
	holder.size = Vector2(VIEW_W, VIEW_H)
	var screen: Variant = START_SCREEN_SCRIPT.new()
	screen.name = "StartScreen"
	screen.host = host
	screen.sim = sim
	screen.prefs_path = prefs_path
	screen.save_path = save_path
	holder.add_child(screen)
	screen.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	screen.connect("start_requested", Callable(host, "_on_start"))
	screen.connect("continue_requested", Callable(host, "_on_continue"))
	screen.connect("quit_requested", Callable(host, "_on_quit"))
	return [holder, screen]


func _wait_busy(main_scene: Node, max_ms: int = 30000) -> void:
	var deadline := Time.get_ticks_msec() + max_ms
	while bool(main_scene.get("_busy")) and Time.get_ticks_msec() < deadline:
		await process_frame


func _wait_started(main_scene: Node, max_ms: int = 60000) -> void:
	var deadline := Time.get_ticks_msec() + max_ms
	while not bool(main_scene.get("_game_started")) and Time.get_ticks_msec() < deadline:
		await process_frame


func _run() -> void:
	root.size = Vector2i(VIEW_W, VIEW_H)
	for path in [
		PREFS_UNIT,
		SAVE_UNIT,
		PREFS_BROKEN,
		PREFS_BROKEN_WRITE,
		PREFS_GARBAGE,
		PREFS_PARTIAL,
		PREFS_MAIN,
		SAVE_MAIN,
	]:
		_remove_file(path)

	# --- 1. Экран старта: defaults, строки, Esc, навигация, F9 ----------------
	var sim := FakeSim.new()
	var host := FakeHost.new()
	host.sim = sim
	var hub: Array = _make_screen(host, sim, PREFS_UNIT, SAVE_UNIT)
	var holder: Control = hub[0]
	var screen: Variant = hub[1]
	await process_frame
	await process_frame
	await process_frame

	_check(str(screen.language) == "ru", "defaults: language=%s, expected ru" % str(screen.language))
	_check(bool(screen.tutorial_enabled), "defaults: tutorial должен быть вкл")
	_check(int(screen.difficulty_index) == 1, "defaults: difficulty=%d, expected normal(1)" % int(screen.difficulty_index))
	_check(str(screen.seed_text) == "20261213", "defaults: seed=%s" % str(screen.seed_text))
	_check(screen._row_labels.size() == 7, "строк экрана %d, expected 7" % screen._row_labels.size())
	_check(str(screen._title_label.text) == "ГЛУБИНА", "title='%s'" % str(screen._title_label.text))
	_check(screen.get_row_text(0).find("Язык") != -1 and screen.get_row_text(0).find("RU") != -1,
		"row0='%s'" % screen.get_row_text(0))
	_check(screen.get_row_text(1).find("Обычный") != -1, "row1='%s'" % screen.get_row_text(1))
	_check(screen.get_row_text(2).find("20261213") != -1, "row2='%s'" % screen.get_row_text(2))
	_check(screen.get_row_text(3).find("Обучение: вкл") != -1, "row3='%s'" % screen.get_row_text(3))
	_check(screen.get_row_text(4) == "Начать", "row4='%s'" % screen.get_row_text(4))
	_check(screen.get_row_text(5) == "Продолжить", "row5='%s'" % screen.get_row_text(5))
	_check(screen.get_row_text(6) == "Выход", "row6='%s'" % screen.get_row_text(6))
	_check(not bool(screen.can_continue()), "Продолжить активна без сейва")
	_check(not bool(screen.continue_available), "continue_available без сейва")
	var hint_text := str(screen._hint_label.text)
	_check(hint_text.find("Обычный") != -1 and hint_text.find("600") != -1,
		"hint сложности='%s'" % hint_text)
	_check(hint_text.find("рейдеры 8") != -1, "hint без рейдеров: '%s'" % hint_text)

	# Esc не запускает игру и не закрывает экран.
	_check(bool(screen.handle_key_event(_key(KEY_ESCAPE))), "Esc не потреблён")
	_check(host.starts.is_empty() and host.quits == 0, "Esc запустил/закрыл игру")
	_check(bool(screen.visible), "Esc скрыл стартовый экран")

	# ↑/↓ выбор строк.
	screen.select_row(0)
	_press(screen, KEY_DOWN)
	_check(int(screen.selected_row) == 1, "Down: selected=%d" % int(screen.selected_row))
	_press(screen, KEY_DOWN)
	_check(int(screen.selected_row) == 2, "Down: selected=%d" % int(screen.selected_row))
	_press(screen, KEY_UP)
	_check(int(screen.selected_row) == 1, "Up: selected=%d" % int(screen.selected_row))
	_press(screen, KEY_UP)
	_check(int(screen.selected_row) == 0, "Up: selected=%d" % int(screen.selected_row))

	# F9: ru↔en за один кадр (без await между нажатием и проверкой).
	_press(screen, KEY_F9)
	_check(str(sim.lang) == "en", "F9: sim.lang=%s" % str(sim.lang))
	_check(str(screen.language) == "en", "F9: screen.language=%s" % str(screen.language))
	_check(str(screen._title_label.text) == "NEON DEPTHS", "F9: title='%s'" % str(screen._title_label.text))
	_check(screen.get_row_text(0).find("Language") != -1, "F9: row0='%s'" % screen.get_row_text(0))
	_check(screen.get_row_text(0).find("Язык") == -1, "F9: в en осталась кириллица")
	_check(host.set_language_calls.has("en"), "F9: host.set_language не вызван")
	var cfg_saved := ConfigFile.new()
	_check(cfg_saved.load(PREFS_UNIT) == OK, "F9: prefs не сохранён")
	_check(str(cfg_saved.get_value("prefs", "language", "")) == "en",
		"F9: prefs language='%s'" % str(cfg_saved.get_value("prefs", "language", "")))
	_press(screen, KEY_F9)
	_check(str(sim.lang) == "ru" and str(screen.language) == "ru", "F9 назад: не ru")
	_check(str(screen._title_label.text) == "ГЛУБИНА", "F9 назад: title='%s'" % str(screen._title_label.text))

	# ←/→ и Enter на сложности: normal(1) → harsh(2) → calm(0) → ...
	screen.select_row(1)
	_press(screen, KEY_RIGHT)
	_check(int(screen.difficulty_index) == 2, "Right: difficulty=%d" % int(screen.difficulty_index))
	_check(screen.get_row_text(1).find("Суровый") != -1, "Right: row1='%s'" % screen.get_row_text(1))
	_press(screen, KEY_RIGHT)
	_check(int(screen.difficulty_index) == 0, "Right wrap: difficulty=%d" % int(screen.difficulty_index))
	_check(screen.get_row_text(1).find("Спокойный") != -1, "Right wrap: row1='%s'" % screen.get_row_text(1))
	_press(screen, KEY_LEFT)
	_check(int(screen.difficulty_index) == 2, "Left wrap: difficulty=%d" % int(screen.difficulty_index))
	_press(screen, KEY_LEFT)
	_check(int(screen.difficulty_index) == 1, "Left: difficulty=%d" % int(screen.difficulty_index))
	_press(screen, KEY_ENTER)
	_check(int(screen.difficulty_index) == 2, "Enter difficulty: difficulty=%d" % int(screen.difficulty_index))

	# Обучение вкл/выкл (Enter на строке 3).
	screen.select_row(3)
	_press(screen, KEY_ENTER)
	_check(not bool(screen.tutorial_enabled), "tutorial: не выключилось")
	_check(screen.get_row_text(3).find("выкл") != -1, "tutorial off row='%s'" % screen.get_row_text(3))
	_press(screen, KEY_ENTER)
	_check(bool(screen.tutorial_enabled), "tutorial: не включилось")
	_check(screen.get_row_text(3).find("вкл") != -1, "tutorial on row='%s'" % screen.get_row_text(3))

	# Сид: пустой/нечисловой красный и не запускает; цифры/Backspace работают.
	screen.select_row(2)
	for i in 8:
		_press(screen, KEY_BACKSPACE)
	_check(str(screen.seed_text) == "", "seed backspace: '%s'" % str(screen.seed_text))
	_check(not bool(screen.is_seed_valid()), "пустой сид должен быть невалиден")
	_check(str(screen._error_label.text) == "Сид должен быть числом",
		"seed error='%s'" % str(screen._error_label.text))
	var seed_color: Color = screen._row_labels[2].get_theme_color("font_color")
	_check(seed_color.r > 0.9 and seed_color.g < 0.6, "строка сида не красная: %s" % str(seed_color))
	var before_seed := str(screen.seed_text)
	screen.handle_key_event(_key(KEY_A, 97))
	_check(str(screen.seed_text) == before_seed, "буква изменила сид")
	screen.select_row(4)
	_press(screen, KEY_ENTER)
	_check(host.starts.is_empty(), "нечисловой сид запустил игру")
	_check(str(screen._error_label.text) == "Сид должен быть числом", "нет start.error_seed")
	# Валидные цифры + Backspace.
	screen.select_row(2)
	_press(screen, KEY_4, 52)
	_press(screen, KEY_2, 50)
	_check(str(screen.seed_text) == "42", "seed digits: '%s'" % str(screen.seed_text))
	_check(bool(screen.is_seed_valid()), "42 должен быть валиден")
	_check(str(screen._error_label.text) == "", "ошибка не снята после валидного сида")
	# Программный нечисловой сид тоже блокирует.
	screen.seed_text = "12x3"
	screen._refresh()
	_check(not bool(screen.is_seed_valid()), "12x3 должен быть невалиден")
	screen.select_row(4)
	_press(screen, KEY_ENTER)
	_check(host.starts.is_empty(), "12x3 запустил игру")
	# Восстанавливаем валидный сид через Backspace/цифры (77 → 777).
	screen.seed_text = "777"
	screen._refresh()
	screen.select_row(2)
	_press(screen, KEY_BACKSPACE)
	_check(str(screen.seed_text) == "77" and bool(screen.is_seed_valid()), "backspace 777")

	# Normal + обучение вкл + сид 77 → Начать.
	screen.select_row(1)
	_press(screen, KEY_LEFT)
	_check(int(screen.difficulty_index) == 1, "difficulty normal перед стартом")
	screen.select_row(4)
	_press(screen, KEY_ENTER)
	_check(host.starts.size() == 1, "Начать: сигнал не пришёл (%d)" % host.starts.size())
	if host.starts.size() == 1:
		var start_call: Array = host.starts[0]
		_check(int(start_call[0]) == 77, "start seed=%d, expected 77" % int(start_call[0]))
		_check(int(start_call[1]) == 1, "start difficulty=%d, expected 1" % int(start_call[1]))
		_check(bool(start_call[2]), "start tutorial должен быть true")

	# Продолжить без сейва неактивна; с файлом — эмитит сигнал; мышь/клик.
	screen.select_row(5)
	_press(screen, KEY_ENTER)
	_check(host.continues == 0, "Продолжить без сейва эмитит сигнал")
	_write_text(SAVE_UNIT, "dummy save")
	screen.refresh_continue()
	_check(bool(screen.can_continue()) and bool(screen.continue_available),
		"Продолжить не активна при существующем сейве")
	var cont_rect: Rect2 = screen.get_row_rect(5)
	_check(cont_rect.size.x > 0.0 and cont_rect.size.y > 0.0, "row5 rect пустой: %s" % str(cont_rect))
	_check(bool(screen.handle_input(_click(_row_center(screen, 5)))),
		"клик по Продолжить не обработан")
	_check(host.continues == 1, "клик по Продолжить не эмитит сигнал")
	_remove_file(SAVE_UNIT)
	screen.refresh_continue()
	_check(not bool(screen.can_continue()), "Продолжить активна без файла после удаления")
	# Клик по строке языка переключает язык; по строке Выход — quit_requested.
	screen.select_row(0)
	_check(bool(screen.handle_input(_click(_row_center(screen, 0)))), "клик по Языку")
	_check(str(screen.language) == "en", "клик по Языку: language=%s" % str(screen.language))
	screen.handle_click(_row_center(screen, 0))
	_check(str(screen.language) == "ru", "повторный клик по Языку: language=%s" % str(screen.language))
	_check(bool(screen.handle_input(_click(_row_center(screen, 6)))), "клик по Выходу")
	_check(host.quits == 1, "клик по Выходу не эмитит quit")

	# --- 2. Prefs: сохранение и переживание перезапуска ------------------------
	# Состояние: en, harsh, обучение off, seed 777.
	if str(screen.language) != "en":
		_press(screen, KEY_F9)
	screen.select_row(1)
	_press(screen, KEY_RIGHT)
	_check(int(screen.difficulty_index) == 2, "persist: difficulty=%d" % int(screen.difficulty_index))
	screen.select_row(3)
	_press(screen, KEY_ENTER)
	_check(not bool(screen.tutorial_enabled), "persist: tutorial не off")
	screen.select_row(2)
	_press(screen, KEY_7, 55)
	_check(str(screen.seed_text) == "777", "persist: seed='%s'" % str(screen.seed_text))
	var cfg_final := ConfigFile.new()
	_check(cfg_final.load(PREFS_UNIT) == OK, "persist: prefs не читаются")
	_check(str(cfg_final.get_value("prefs", "language", "")) == "en", "persist: language")
	_check(int(cfg_final.get_value("prefs", "tutorial", -1)) == 0, "persist: tutorial")
	_check(str(cfg_final.get_value("prefs", "difficulty", "")) == "harsh", "persist: difficulty")
	_check(int(cfg_final.get_value("prefs", "seed", 0)) == 777, "persist: seed")
	holder.free()
	await process_frame

	var sim2 := FakeSim.new()
	var host2 := FakeHost.new()
	host2.sim = sim2
	var hub2: Array = _make_screen(host2, sim2, PREFS_UNIT, SAVE_UNIT)
	var holder2: Control = hub2[0]
	var screen2: Variant = hub2[1]
	await process_frame
	await process_frame
	await process_frame
	_check(str(screen2.language) == "en" and str(sim2.lang) == "en",
		"restart: language=%s sim=%s" % [str(screen2.language), str(sim2.lang)])
	_check(int(screen2.difficulty_index) == 2, "restart: difficulty=%d" % int(screen2.difficulty_index))
	_check(not bool(screen2.tutorial_enabled), "restart: tutorial не off")
	_check(str(screen2.seed_text) == "777", "restart: seed='%s'" % str(screen2.seed_text))
	_check(str(screen2._title_label.text) == "NEON DEPTHS", "restart: title='%s'" % str(screen2._title_label.text))
	_check(screen2.get_row_text(0).find("Language") != -1, "restart: row0='%s'" % screen2.get_row_text(0))
	_check(screen2.get_row_text(1).find("Harsh") != -1, "restart: row1='%s'" % screen2.get_row_text(1))
	_check(screen2.get_row_text(2).find("Seed: 777") != -1, "restart: row2='%s'" % screen2.get_row_text(2))
	_check(screen2.get_row_text(3).find("Tutorial: off") != -1, "restart: row3='%s'" % screen2.get_row_text(3))
	# write_language_pref обновляет только язык и не теряет остальные поля.
	_check(bool(START_SCREEN_SCRIPT.write_language_pref(PREFS_UNIT, "ru")),
		"write_language_pref вернул false")
	var cfg_preserve := ConfigFile.new()
	_check(cfg_preserve.load(PREFS_UNIT) == OK, "write_language_pref: prefs не читаются")
	_check(str(cfg_preserve.get_value("prefs", "language", "")) == "ru",
		"write_language_pref: language")
	_check(int(cfg_preserve.get_value("prefs", "tutorial", -1)) == 0,
		"write_language_pref потерял tutorial")
	_check(str(cfg_preserve.get_value("prefs", "difficulty", "")) == "harsh",
		"write_language_pref потерял difficulty")
	_check(int(cfg_preserve.get_value("prefs", "seed", 0)) == 777,
		"write_language_pref потерял seed")
	holder2.free()
	await process_frame

	# --- 3. Битый/мусорный/частичный prefs → дефолты без ERROR в логе ----------
	_write_text(PREFS_BROKEN, "not a config [[[ ===\n\tlanguage = ???\n")
	var sim3 := FakeSim.new()
	var host3 := FakeHost.new()
	host3.sim = sim3
	var hub3: Array = _make_screen(host3, sim3, PREFS_BROKEN, SAVE_UNIT)
	var holder3: Control = hub3[0]
	var screen3: Variant = hub3[1]
	await process_frame
	await process_frame
	_check(str(screen3.language) == "ru", "broken prefs: language=%s" % str(screen3.language))
	_check(bool(screen3.tutorial_enabled), "broken prefs: tutorial должен быть вкл")
	_check(int(screen3.difficulty_index) == 1, "broken prefs: difficulty=%d" % int(screen3.difficulty_index))
	_check(str(screen3.seed_text) == "20261213", "broken prefs: seed='%s'" % str(screen3.seed_text))
	holder3.free()
	await process_frame

	# Валидный синтаксис, мусорные значения → дефолты без ошибки.
	_write_text(
		PREFS_GARBAGE,
		"[prefs]\nlanguage=\"de\"\ntutorial=\"maybe\"\ndifficulty=99\nseed=-1\n"
	)
	var sim4 := FakeSim.new()
	var host4 := FakeHost.new()
	host4.sim = sim4
	var hub4: Array = _make_screen(host4, sim4, PREFS_GARBAGE, SAVE_UNIT)
	var holder4: Control = hub4[0]
	var screen4: Variant = hub4[1]
	await process_frame
	await process_frame
	_check(str(screen4.language) == "ru", "garbage prefs: language=%s" % str(screen4.language))
	_check(bool(screen4.tutorial_enabled), "garbage prefs: tutorial должен быть вкл")
	_check(int(screen4.difficulty_index) == 1,
		"garbage prefs: difficulty=%d" % int(screen4.difficulty_index))
	_check(str(screen4.seed_text) == "20261213",
		"garbage prefs: seed='%s'" % str(screen4.seed_text))
	holder4.free()
	await process_frame

	# Частично валидный prefs: валидные поля применяются, остальные — дефолты.
	_write_text(PREFS_PARTIAL, "[prefs]\nlanguage = \"en\"\nseed=4242\n")
	var sim5 := FakeSim.new()
	var host5 := FakeHost.new()
	host5.sim = sim5
	var hub5: Array = _make_screen(host5, sim5, PREFS_PARTIAL, SAVE_UNIT)
	var holder5: Control = hub5[0]
	var screen5: Variant = hub5[1]
	await process_frame
	await process_frame
	_check(str(screen5.language) == "en", "partial prefs: language=%s" % str(screen5.language))
	_check(str(screen5.seed_text) == "4242", "partial prefs: seed='%s'" % str(screen5.seed_text))
	_check(bool(screen5.tutorial_enabled), "partial prefs: tutorial должен быть default")
	_check(int(screen5.difficulty_index) == 1, "partial prefs: difficulty должен быть default")
	holder5.free()
	await process_frame

	# Отдельный процесс: load_prefs/write_language_pref на битом и мусорном
	# prefs не печатают ERROR/SCRIPT ERROR (ConfigFile.load не вызывается).
	_write_text(PREFS_BROKEN_WRITE, "not a config [[[ ===\n\tlanguage = ???\n")
	var probe_load := _run_child("--probe-load-prefs", [PREFS_BROKEN, PREFS_GARBAGE])
	_check(int(probe_load["rc"]) == 0, "prefs probe rc=%d" % int(probe_load["rc"]))
	var probe_load_text := str(probe_load["output"])
	_check(not _log_has_error(probe_load_text),
		"в логе есть ERROR при битом/мусорном prefs: %s" % probe_load_text)
	_check(probe_load_text.count("PROBE_LOAD_RESULT:ru:true:1:20261213") >= 2,
		"prefs probe defaults: %s" % probe_load_text)
	var probe_write := _run_child("--probe-write-language", [PREFS_BROKEN_WRITE])
	_check(int(probe_write["rc"]) == 0, "prefs write probe rc=%d" % int(probe_write["rc"]))
	var probe_write_text := str(probe_write["output"])
	_check(not _log_has_error(probe_write_text),
		"в логе есть ERROR при write_language_pref: %s" % probe_write_text)
	_check(probe_write_text.find("PROBE_WRITE_RESULT:ok:") != -1,
		"write probe marker: %s" % probe_write_text)
	var cfg_broken_write := ConfigFile.new()
	_check(cfg_broken_write.load(PREFS_BROKEN_WRITE) == OK,
		"write_language_pref не создал валидный prefs")
	_check(str(cfg_broken_write.get_value("prefs", "language", "")) == "en",
		"write_language_pref на битом: language")
	_check(int(cfg_broken_write.get_value("prefs", "tutorial", -1)) == 1,
		"write_language_pref на битом: tutorial")
	_check(str(cfg_broken_write.get_value("prefs", "difficulty", "")) == "normal",
		"write_language_pref на битом: difficulty")
	_check(int(cfg_broken_write.get_value("prefs", "seed", 0)) == 20261213,
		"write_language_pref на битом: seed")

	# --- 4. main.gd: старт с обучением, сложность 0 (calm), пауза, ошибка load ---
	var main_packed: PackedScene = load(MAIN_SCENE_PATH)
	var main_scene: Node = main_packed.instantiate()
	main_scene.set("prefs_path", PREFS_MAIN)
	main_scene.set("save_path", SAVE_MAIN)
	root.add_child(main_scene)
	await process_frame
	await process_frame
	_check(not bool(main_scene.get("_game_started")),
		"main: игра стартовала до выбора на стартовом экране")
	var main_screen: Variant = main_scene.get("_start_screen")
	_check(main_screen != null, "main: нет стартового экрана")
	_check(bool(main_screen.visible), "main: стартовый экран не виден")
	var main_view: Variant = main_scene.get("view")
	var main_sim: Variant = main_scene.get("sim")
	_check(not bool(main_view.visible), "main: AsciiView виден до старта")
	main_screen.handle_key_event(_key(KEY_ESCAPE))
	await process_frame
	_check(not bool(main_scene.get("_game_started")), "main: Esc запустил игру")
	_check(bool(main_screen.visible), "main: Esc скрыл стартовый экран")

	# F9 на стартовом экране с настоящей LocaleTable: один кадр.
	main_screen.handle_key_event(_key(KEY_F9))
	_check(str(main_sim.call("get_language")) == "en", "main F9: язык не en")
	_check(str(main_screen._title_label.text) == "NEON DEPTHS",
		"main F9: title='%s'" % str(main_screen._title_label.text))
	var cfg_main := ConfigFile.new()
	_check(cfg_main.load(PREFS_MAIN) == OK, "main F9: prefs не сохранён")
	_check(str(cfg_main.get_value("prefs", "language", "")) == "en", "main F9: prefs language")
	main_screen.handle_key_event(_key(KEY_F9))
	_check(str(main_sim.call("get_language")) == "ru", "main F9 назад: язык не ru")
	_check(str(main_screen._title_label.text) == "ГЛУБИНА",
		"main F9 назад: title='%s'" % str(main_screen._title_label.text))

	# «Продолжить» на битом сейве: остаёмся на экране с локализованной ошибкой.
	_write_text(SAVE_MAIN, "definitely not a sidecar")
	main_screen.refresh_continue()
	_check(bool(main_screen.can_continue()), "main: Продолжить не активна при файле сейва")
	main_screen.select_row(5)
	main_screen.handle_key_event(_key(KEY_ENTER))
	await _wait_busy(main_scene)
	_check(not bool(main_scene.get("_game_started")), "main: битый сейв запустил игру")
	_check(bool(main_screen.visible), "main: после ошибки load экран скрыт")
	_check(str(main_screen._error_label.text) == "Не удалось загрузить сохранение",
		"main: ошибка загрузки='%s'" % str(main_screen._error_label.text))
	_remove_file(SAVE_MAIN)
	main_screen.refresh_continue()
	_check(not bool(main_screen.can_continue()), "main: Продолжить активна без сейва")

	# старт: Спокойный (0) + обучение вкл → пауза, tutorial_step=0.
	main_screen.select_row(1)
	main_screen.handle_key_event(_key(KEY_LEFT))
	_check(int(main_screen.difficulty_index) == 0, "main: difficulty=%d" % int(main_screen.difficulty_index))
	_check(main_screen.get_row_text(1).find("Спокойный") != -1,
		"main: row1='%s'" % main_screen.get_row_text(1))
	main_screen.select_row(4)
	main_screen.handle_key_event(_key(KEY_ENTER))
	await _wait_started(main_scene)
	_check(bool(main_scene.get("_game_started")), "main: старт не завершился")
	_check(bool(main_scene.get("paused")), "main: старт с обучением должен быть на паузе")
	_check(not bool(main_screen.visible), "main: стартовый экран не скрыт после старта")
	_check(bool(main_view.visible), "main: AsciiView не виден после старта")
	var status: Dictionary = main_sim.call("get_status")
	_check(int(status.get("difficulty_index", -1)) == 0,
		"main: difficulty_index=%s" % str(status.get("difficulty_index", "?")))
	_check(str(status.get("difficulty", "")) == "calm",
		"main: difficulty=%s" % str(status.get("difficulty", "?")))
	_check(bool(status.get("tutorial_enabled", false)), "main: tutorial_enabled=false")
	_check(int(status.get("tutorial_step", -99)) == 0,
		"main: tutorial_step=%s" % str(status.get("tutorial_step", "?")))
	_check(int(status.get("tutorial_done_count", 99)) == 0, "main: tutorial_done_count")
	_check(int(status.get("seed", 0)) == 20261213, "main: seed=%s" % str(status.get("seed", "?")))
	var hud: Variant = main_view.get("_hud_label")
	_check(hud != null, "main: HUD-строка отсутствует")
	if hud != null:
		var hud_text := str(hud.text)
		_check(hud_text.find("ОБУЧЕНИЕ 1/7") != -1, "main: HUD='%s'" % hud_text)
		_check(hud_text.find("Space") != -1, "main: HUD без Space: '%s'" % hud_text)

	# set_tutorial_enabled(false) снимает паузу, шаг -1, счётчик 0 и обновляет HUD.
	main_scene.call("set_tutorial_enabled", false)
	status = main_sim.call("get_status")
	_check(not bool(status.get("tutorial_enabled", true)), "main: set_tutorial_enabled(false) не применился")
	_check(int(status.get("tutorial_step", 0)) == -1, "main: tutorial_step != -1")
	_check(int(status.get("tutorial_done_count", -1)) == 0, "main: tutorial_done_count != 0")
	_check(not bool(main_scene.get("paused")), "main: set_tutorial_enabled(false) оставил паузу")
	await process_frame
	await process_frame
	if hud != null:
		var hud_after := str(hud.text)
		_check(hud_after.find("ОБУЧЕНИЕ") == -1,
			"main: HUD после отключения обучения='%s'" % hud_after)
		_check(hud_after.find("ЦЕЛЬ") != -1,
			"main: HUD после отключения обучения без цели: '%s'" % hud_after)
	main_scene.queue_free()
	await process_frame
	await process_frame

	# --- 5. main.gd: старт без обучения, Суровый (2), свой сид ----------------
	_remove_file(PREFS_MAIN)
	_remove_file(SAVE_MAIN)
	var main2: Node = main_packed.instantiate()
	main2.set("prefs_path", PREFS_MAIN)
	main2.set("save_path", SAVE_MAIN)
	root.add_child(main2)
	await process_frame
	await process_frame
	var screen_m2: Variant = main2.get("_start_screen")
	_check(screen_m2 != null, "main2: нет стартового экрана")
	screen_m2.select_row(1)
	screen_m2.handle_key_event(_key(KEY_RIGHT))
	_check(int(screen_m2.difficulty_index) == 2, "main2: difficulty=%d" % int(screen_m2.difficulty_index))
	_check(screen_m2.get_row_text(1).find("Суровый") != -1,
		"main2: row1='%s'" % screen_m2.get_row_text(1))
	screen_m2.select_row(3)
	screen_m2.handle_key_event(_key(KEY_ENTER))
	_check(not bool(screen_m2.tutorial_enabled), "main2: tutorial не выключено")
	screen_m2.select_row(2)
	for i in 8:
		screen_m2.handle_key_event(_key(KEY_BACKSPACE))
	var digits := "12345"
	for i in digits.length():
		var digit_code := digits.unicode_at(i)
		screen_m2.handle_key_event(_key(KEY_0 + int(digit_code - 48), digit_code))
	_check(str(screen_m2.seed_text) == "12345", "main2: seed='%s'" % str(screen_m2.seed_text))
	screen_m2.select_row(4)
	screen_m2.handle_key_event(_key(KEY_ENTER))
	await _wait_started(main2)
	_check(bool(main2.get("_game_started")), "main2: старт не завершился")
	_check(not bool(main2.get("paused")), "main2: старт без обучения не должен быть на паузе")
	var main2_sim: Variant = main2.get("sim")
	var status2: Dictionary = main2_sim.call("get_status")
	_check(int(status2.get("difficulty_index", -1)) == 2,
		"main2: difficulty_index=%s" % str(status2.get("difficulty_index", "?")))
	_check(str(status2.get("difficulty", "")) == "harsh",
		"main2: difficulty=%s" % str(status2.get("difficulty", "?")))
	_check(not bool(status2.get("tutorial_enabled", true)), "main2: tutorial_enabled=true")
	_check(int(status2.get("tutorial_step", 0)) == -1, "main2: tutorial_step != -1")
	_check(int(status2.get("tutorial_done_count", -1)) == 0, "main2: tutorial_done_count")
	_check(int(status2.get("seed", 0)) == 12345, "main2: seed=%s" % str(status2.get("seed", "?")))
	var main2_view: Variant = main2.get("view")
	var hud2: Variant = main2_view.get("_hud_label")
	_check(hud2 != null, "main2: HUD-строка отсутствует")
	if hud2 != null:
		var hud2_text := str(hud2.text)
		_check(hud2_text.find("ОБУЧЕНИЕ") == -1, "main2: HUD с обучением: '%s'" % hud2_text)
		_check(hud2_text.find("ЦЕЛЬ") != -1, "main2: HUD без строки цели: '%s'" % hud2_text)
	_check(main2.has_method("start_demo"), "main2: совместимый start_demo пропал")
	# Сохраняем валидный v14-сейв для успешного «Продолжить» на новом экземпляре.
	_check(bool(main2.call("save_demo")), "main2: save_demo вернул false")
	_check(FileAccess.file_exists(SAVE_MAIN), "main2: файл сейва не создан")
	main2.queue_free()
	await process_frame
	await process_frame

	# --- 6. main.gd: успешное «Продолжить» с валидным сейвом + start_demo ----
	_remove_file(PREFS_MAIN)
	var main3: Node = main_packed.instantiate()
	main3.set("prefs_path", PREFS_MAIN)
	main3.set("save_path", SAVE_MAIN)
	root.add_child(main3)
	await process_frame
	await process_frame
	_check(not bool(main3.get("_game_started")), "main3: игра стартовала до выбора")
	var screen_m3: Variant = main3.get("_start_screen")
	_check(screen_m3 != null, "main3: нет стартового экрана")
	_check(bool(screen_m3.can_continue()), "main3: Продолжить не активна при валидном сейве")
	screen_m3.select_row(5)
	screen_m3.handle_key_event(_key(KEY_ENTER))
	await _wait_started(main3)
	_check(bool(main3.get("_game_started")), "main3: Продолжить не загрузил игру")
	_check(not bool(main3.get("paused")), "main3: после Продолжить не должно быть паузы")
	_check(not bool(screen_m3.visible), "main3: стартовый экран не скрыт после Продолжить")
	_check(str(screen_m3._error_label.text) == "", "main3: ошибка после успешного Продолжить")
	var main3_sim: Variant = main3.get("sim")
	var status3: Dictionary = main3_sim.call("get_status")
	_check(int(status3.get("difficulty_index", -1)) == 2,
		"main3: difficulty_index=%s" % str(status3.get("difficulty_index", "?")))
	_check(str(status3.get("difficulty", "")) == "harsh",
		"main3: difficulty=%s" % str(status3.get("difficulty", "?")))
	_check(not bool(status3.get("tutorial_enabled", true)), "main3: tutorial_enabled")
	_check(int(status3.get("tutorial_step", 0)) == -1, "main3: tutorial_step != -1")
	_check(int(status3.get("tutorial_done_count", -1)) == 0, "main3: tutorial_done_count")
	_check(int(status3.get("seed", 0)) == 12345, "main3: seed=%s" % str(status3.get("seed", "?")))

	# start_demo(seed): normal, обучение вкл, без паузы, экран скрыт.
	main3.call("start_demo", 20261213)
	await process_frame
	_check(bool(main3.get("_game_started")), "start_demo: игра не запущена")
	_check(not bool(main3.get("paused")), "start_demo: не должно быть паузы")
	_check(not bool(screen_m3.visible), "start_demo: стартовый экран не скрыт")
	var status4: Dictionary = main3_sim.call("get_status")
	_check(str(status4.get("difficulty", "")) == "normal",
		"start_demo: difficulty=%s" % str(status4.get("difficulty", "?")))
	_check(int(status4.get("difficulty_index", -1)) == 1,
		"start_demo: difficulty_index=%s" % str(status4.get("difficulty_index", "?")))
	_check(bool(status4.get("tutorial_enabled", false)), "start_demo: обучение должно быть вкл")
	_check(int(status4.get("seed", 0)) == 20261213,
		"start_demo: seed=%s" % str(status4.get("seed", "?")))
	var main3_view: Variant = main3.get("view")
	var hud3: Variant = main3_view.get("_hud_label")
	if hud3 != null:
		var hud3_text := str(hud3.text)
		_check(hud3_text.find("ОБУЧЕНИЕ") != -1, "start_demo: HUD='%s'" % hud3_text)
	main3.queue_free()
	await process_frame
	await process_frame

	for path in [
		PREFS_UNIT,
		SAVE_UNIT,
		PREFS_BROKEN,
		PREFS_BROKEN_WRITE,
		PREFS_GARBAGE,
		PREFS_PARTIAL,
		PREFS_MAIN,
		SAVE_MAIN,
	]:
		_remove_file(path)

	if _failures.is_empty():
		print("SELFTEST OK: %d checks passed (start screen, prefs, main start/load)" % _passes)
		quit(0)
	else:
		print("SELFTEST FAILED: %d passed, %d failed" % [_passes, _failures.size()])
		quit(1)
