extends Control
## Стартовый экран «Глубины» (M47-UI-START-01, спека §5.1, D-006/D-008/D-009).
##
## Строится программно, как _setup_loading() в main.gd; godot/main.tscn не
## трогаем. Показывается до генерации мира и до start_demo/start_new_game.
##
## Строки (↑/↓ — выбор, ←/→ — значение, Enter — действие, мышь — клик):
##   1. Язык: RU / EN           — применяется сразу (set_language);
##   2. Сложность: Спокойный / Обычный / Суровый (индексы 0/1/2);
##   3. Сид: 20261213           — цифры/Backspace; пустой/нечисловой блокирует;
##   4. Обучение: вкл / выкл;
##   5. Начать; 6. Продолжить (только при существующем сейве); 7. Выход.
##
## Esc на стартовом экране не запускает игру и не закрывает окно. F9
## переключает ru↔en за один кадр и сохраняет выбор в prefs.
## Prefs: user://neon_depths_prefs.cfg (ConfigFile, секция [prefs]) с ключами
## language=ru|en, tutorial=1|0, difficulty=normal, seed=20261213.
## Битый или отсутствующий файл даёт значения по умолчанию без ошибки.

signal start_requested(seed: int, difficulty_index: int, tutorial_enabled: bool)
signal continue_requested
signal quit_requested

const PREFS_SECTION := "prefs"
const PREFS_PATH := "user://neon_depths_prefs.cfg"
const SAVE_PATH := "user://neon_depths_demo.ndw"

const DEFAULT_LANGUAGE := "ru"
const DEFAULT_TUTORIAL := true
const DEFAULT_DIFFICULTY_INDEX := 1
const DEFAULT_SEED_TEXT := "20261213"
const MAX_SEED_DIGITS := 18

const DIFFICULTY_IDS := ["calm", "normal", "harsh"]
const DIFFICULTY_LABEL_KEYS := [
	"start.difficulty.calm",
	"start.difficulty.normal",
	"start.difficulty.harsh",
]

const ROW_LANGUAGE := 0
const ROW_DIFFICULTY := 1
const ROW_SEED := 2
const ROW_TUTORIAL := 3
const ROW_START := 4
const ROW_CONTINUE := 5
const ROW_QUIT := 6
const ROW_COUNT := 7
const ROW_NAMES := [
	"RowLanguage",
	"RowDifficulty",
	"RowSeed",
	"RowTutorial",
	"RowStart",
	"RowContinue",
	"RowQuit",
]

const COLOR_NORMAL := Color(0.85, 0.95, 0.9)
const COLOR_SELECTED := Color(1.0, 0.95, 0.35)
const COLOR_DISABLED := Color(0.4, 0.4, 0.4)
const COLOR_DISABLED_SELECTED := Color(0.55, 0.55, 0.35)
const COLOR_ERROR := Color(1.0, 0.35, 0.35)
const COLOR_TITLE := Color(0.65, 0.95, 0.85)
const COLOR_HINT := Color(0.55, 0.6, 0.6)

var host: Object = null
var sim: Object = null
var prefs_path: String = PREFS_PATH
var save_path: String = SAVE_PATH

var language: String = DEFAULT_LANGUAGE
var difficulty_index: int = DEFAULT_DIFFICULTY_INDEX
var seed_text: String = DEFAULT_SEED_TEXT
var tutorial_enabled: bool = DEFAULT_TUTORIAL
var selected_row: int = ROW_LANGUAGE
var error_key: String = ""
var continue_available: bool = false
var busy: bool = false

var _last_valid_seed: String = DEFAULT_SEED_TEXT
var _ui_built: bool = false
var _title_label: Label = null
var _error_label: Label = null
var _controls_label: Label = null
var _row_labels: Array[Label] = []


func _ready() -> void:
	mouse_filter = Control.MOUSE_FILTER_STOP
	set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	load_prefs()
	_apply_language_to_sim()
	_build_ui()
	_ui_built = true
	set_process_input(true)
	_refresh()


## Позволяет main.gd/самотестам задать зависимости до или после _ready.
func configure(p_host: Object, p_sim: Object, p_prefs_path: String = "", p_save_path: String = "") -> void:
	host = p_host
	sim = p_sim
	if p_prefs_path != "":
		prefs_path = p_prefs_path
	if p_save_path != "":
		save_path = p_save_path
	if _ui_built:
		load_prefs()
		_apply_language_to_sim()
		_refresh()


## --- prefs ------------------------------------------------------------------

func load_prefs() -> void:
	language = DEFAULT_LANGUAGE
	tutorial_enabled = DEFAULT_TUTORIAL
	difficulty_index = DEFAULT_DIFFICULTY_INDEX
	seed_text = DEFAULT_SEED_TEXT
	_last_valid_seed = DEFAULT_SEED_TEXT
	if prefs_path == "" or not FileAccess.file_exists(prefs_path):
		return
	var cfg := ConfigFile.new()
	if cfg.load(prefs_path) != OK:
		return
	var lang_raw: Variant = cfg.get_value(PREFS_SECTION, "language", DEFAULT_LANGUAGE)
	if typeof(lang_raw) == TYPE_STRING or typeof(lang_raw) == TYPE_STRING_NAME:
		var lang_candidate := str(lang_raw)
		if lang_candidate == "ru" or lang_candidate == "en":
			language = lang_candidate
	tutorial_enabled = _parse_bool_pref(
		cfg.get_value(PREFS_SECTION, "tutorial", 1), DEFAULT_TUTORIAL
	)
	var diff_raw: Variant = cfg.get_value(PREFS_SECTION, "difficulty", "normal")
	if typeof(diff_raw) == TYPE_STRING or typeof(diff_raw) == TYPE_STRING_NAME:
		var diff_index := DIFFICULTY_IDS.find(str(diff_raw))
		if diff_index >= 0:
			difficulty_index = diff_index
	elif typeof(diff_raw) == TYPE_INT or typeof(diff_raw) == TYPE_FLOAT:
		var raw_index := int(diff_raw)
		if raw_index >= 0 and raw_index < DIFFICULTY_IDS.size():
			difficulty_index = raw_index
	var seed_raw: Variant = cfg.get_value(PREFS_SECTION, "seed", DEFAULT_SEED_TEXT)
	var seed_candidate := ""
	match typeof(seed_raw):
		TYPE_INT:
			seed_candidate = str(int(seed_raw))
		TYPE_FLOAT:
			seed_candidate = str(int(seed_raw))
		TYPE_STRING, TYPE_STRING_NAME:
			seed_candidate = str(seed_raw)
	if is_valid_seed_text(seed_candidate):
		seed_text = seed_candidate
		_last_valid_seed = seed_candidate


func save_prefs() -> bool:
	if prefs_path == "":
		return false
	var cfg := ConfigFile.new()
	cfg.set_value(PREFS_SECTION, "language", language)
	cfg.set_value(PREFS_SECTION, "tutorial", 1 if tutorial_enabled else 0)
	cfg.set_value(
		PREFS_SECTION,
		"difficulty",
		str(DIFFICULTY_IDS[clampi(difficulty_index, 0, DIFFICULTY_IDS.size() - 1)])
	)
	var saved_seed := seed_text if is_seed_valid() else _last_valid_seed
	cfg.set_value(PREFS_SECTION, "seed", int(saved_seed))
	return cfg.save(prefs_path) == OK


## Обновляет только language в существующих prefs (in-game F9 из main.gd).
static func write_language_pref(path: String, code: String) -> bool:
	if path == "" or (code != "ru" and code != "en"):
		return false
	var cfg := ConfigFile.new()
	if FileAccess.file_exists(path):
		if cfg.load(path) != OK:
			cfg = ConfigFile.new()
	cfg.set_value(PREFS_SECTION, "language", code)
	return cfg.save(path) == OK


static func _parse_bool_pref(value: Variant, fallback: bool) -> bool:
	match typeof(value):
		TYPE_BOOL:
			return bool(value)
		TYPE_INT, TYPE_FLOAT:
			return int(value) != 0
		TYPE_STRING, TYPE_STRING_NAME:
			var text := str(value).strip_edges().to_lower()
			if text == "1" or text == "true" or text == "on" or text == "yes":
				return true
			if text == "0" or text == "false" or text == "off" or text == "no":
				return false
	return fallback


func _apply_language_to_sim() -> void:
	if sim != null and sim.has_method("set_language"):
		sim.call("set_language", language)


## --- построение UI ----------------------------------------------------------

func _build_ui() -> void:
	var bg := ColorRect.new()
	bg.name = "StartBackground"
	bg.color = Color(0.043, 0.047, 0.055, 1.0)
	bg.mouse_filter = Control.MOUSE_FILTER_IGNORE
	bg.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	add_child(bg)

	var center := CenterContainer.new()
	center.name = "StartCenter"
	center.mouse_filter = Control.MOUSE_FILTER_IGNORE
	center.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	add_child(center)

	var vbox := VBoxContainer.new()
	vbox.name = "StartRows"
	vbox.alignment = BoxContainer.ALIGNMENT_CENTER
	vbox.add_theme_constant_override("separation", 10)
	vbox.mouse_filter = Control.MOUSE_FILTER_IGNORE
	center.add_child(vbox)

	var font := SystemFont.new()
	font.font_names = PackedStringArray(["Menlo", "DejaVu Sans Mono", "monospace"])

	_title_label = Label.new()
	_title_label.name = "StartTitle"
	_title_label.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	_title_label.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_title_label.add_theme_font_override("font", font)
	_title_label.add_theme_font_size_override("font_size", 30)
	_title_label.add_theme_color_override("font_color", COLOR_TITLE)
	vbox.add_child(_title_label)

	var spacer := Control.new()
	spacer.custom_minimum_size = Vector2(0.0, 18.0)
	spacer.mouse_filter = Control.MOUSE_FILTER_IGNORE
	vbox.add_child(spacer)

	_row_labels.clear()
	for i in ROW_COUNT:
		var label := Label.new()
		label.name = str(ROW_NAMES[i])
		label.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
		label.mouse_filter = Control.MOUSE_FILTER_IGNORE
		label.add_theme_font_override("font", font)
		label.add_theme_font_size_override("font_size", 22)
		label.custom_minimum_size = Vector2(720.0, 30.0)
		vbox.add_child(label)
		_row_labels.append(label)

	var error_spacer := Control.new()
	error_spacer.custom_minimum_size = Vector2(0.0, 10.0)
	error_spacer.mouse_filter = Control.MOUSE_FILTER_IGNORE
	vbox.add_child(error_spacer)

	_error_label = Label.new()
	_error_label.name = "StartError"
	_error_label.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	_error_label.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_error_label.add_theme_font_override("font", font)
	_error_label.add_theme_font_size_override("font_size", 18)
	_error_label.add_theme_color_override("font_color", COLOR_ERROR)
	_error_label.text = ""
	vbox.add_child(_error_label)

	_controls_label = Label.new()
	_controls_label.name = "StartControls"
	_controls_label.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	_controls_label.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_controls_label.add_theme_font_override("font", font)
	_controls_label.add_theme_font_size_override("font_size", 15)
	_controls_label.add_theme_color_override("font_color", COLOR_HINT)
	vbox.add_child(_controls_label)


## --- отображение ------------------------------------------------------------

func _t(key: String) -> String:
	if sim != null and sim.has_method("ui_text"):
		var raw: Variant = sim.call("ui_text", key)
		if raw != null:
			var text := str(raw)
			if text != "":
				return text
	if host != null and host.has_method("ui_text"):
		var raw_host: Variant = host.call("ui_text", key)
		if raw_host != null:
			var host_text := str(raw_host)
			if host_text != "":
				return host_text
	return key


func _row_texts() -> Array[String]:
	var texts: Array[String] = []
	texts.append("%s: %s" % [
		_t("start.language"), _t("common.language." + language),
	])
	var diff_index := clampi(difficulty_index, 0, DIFFICULTY_IDS.size() - 1)
	texts.append("%s: %s" % [
		_t("start.difficulty"), _t(str(DIFFICULTY_LABEL_KEYS[diff_index])),
	])
	texts.append("%s: %s" % [_t("start.seed"), seed_text])
	var tutorial_value := "start.tutorial_on" if tutorial_enabled else "start.tutorial_off"
	texts.append("%s: %s" % [_t("start.tutorial"), _t(tutorial_value)])
	texts.append(_t("start.start"))
	texts.append(_t("start.continue"))
	texts.append(_t("start.quit"))
	return texts


func _row_color(row: int) -> Color:
	if row == ROW_SEED and not is_seed_valid():
		return COLOR_ERROR
	if row == ROW_CONTINUE and not continue_available:
		if row == selected_row:
			return COLOR_DISABLED_SELECTED
		return COLOR_DISABLED
	if row == selected_row:
		return COLOR_SELECTED
	return COLOR_NORMAL


func _refresh() -> void:
	if not _ui_built:
		return
	continue_available = _has_save()
	if _title_label != null:
		_title_label.text = _t("start.title")
	var texts := _row_texts()
	for i in _row_labels.size():
		var label: Label = _row_labels[i]
		if label == null:
			continue
		label.text = texts[i] if i < texts.size() else ""
		label.add_theme_color_override("font_color", _row_color(i))
	if _error_label != null:
		var shown_error := error_key
		if shown_error == "" and not is_seed_valid():
			shown_error = "start.error_seed"
		_error_label.text = "" if shown_error == "" else _t(shown_error)
	if _controls_label != null:
		_controls_label.text = _t("start.controls")


func refresh_continue() -> void:
	_refresh()


func apply_language(code: String) -> void:
	if code != "ru" and code != "en":
		return
	language = code
	_refresh()


func show_error(key: String) -> void:
	error_key = key
	_refresh()


func clear_error() -> void:
	error_key = ""
	_refresh()


func set_busy(value: bool) -> void:
	busy = value


func set_active(active: bool) -> void:
	visible = active
	set_process_input(active)
	if active:
		_refresh()


## --- значения и действия ----------------------------------------------------

func _has_save() -> bool:
	if save_path == "":
		return false
	return FileAccess.file_exists(save_path)


func can_continue() -> bool:
	return _has_save()


func is_tutorial_enabled() -> bool:
	return tutorial_enabled


func get_language() -> String:
	return language


func get_difficulty_index() -> int:
	return difficulty_index


func get_difficulty_id() -> String:
	return str(DIFFICULTY_IDS[clampi(difficulty_index, 0, DIFFICULTY_IDS.size() - 1)])


func get_seed_text() -> String:
	return seed_text


func get_selected_row() -> int:
	return selected_row


func get_row_rect(row: int) -> Rect2:
	if row < 0 or row >= _row_labels.size():
		return Rect2()
	return _row_labels[row].get_global_rect()


func get_row_text(row: int) -> String:
	if row < 0 or row >= _row_labels.size():
		return ""
	return _row_labels[row].text


static func is_valid_seed_text(text: String) -> bool:
	if text.is_empty():
		return false
	for i in text.length():
		var code := text.unicode_at(i)
		if code < 48 or code > 57:
			return false
	if not text.is_valid_int():
		return false
	return text.to_int() >= 0


func is_seed_valid() -> bool:
	return is_valid_seed_text(seed_text)


func can_start() -> bool:
	return is_seed_valid()


func select_row(row: int) -> void:
	selected_row = posmod(row, ROW_COUNT)
	_refresh()


func _cycle_language() -> void:
	var target := "en" if language == "ru" else "ru"
	_set_language_code(target)


func _set_language_code(code: String) -> bool:
	if code != "ru" and code != "en":
		return false
	var ok := false
	if host != null and host.has_method("set_language"):
		var raw: Variant = host.call("set_language", code)
		ok = raw != null and bool(raw)
	elif sim != null and sim.has_method("set_language"):
		var raw_sim: Variant = sim.call("set_language", code)
		ok = raw_sim != null and bool(raw_sim)
	else:
		ok = true
	if not ok:
		return false
	language = code
	save_prefs()
	_refresh()
	return true


func _set_difficulty_index(value: int) -> void:
	var next := posmod(value, DIFFICULTY_IDS.size())
	if next == difficulty_index:
		_refresh()
		return
	difficulty_index = next
	save_prefs()
	_refresh()


func _set_tutorial_enabled(value: bool) -> void:
	if value == tutorial_enabled:
		_refresh()
		return
	tutorial_enabled = value
	save_prefs()
	_refresh()


func _clear_seed_error() -> void:
	if error_key == "start.error_seed":
		error_key = ""


func _append_seed_digit(digit: int) -> void:
	if seed_text.length() >= MAX_SEED_DIGITS:
		return
	seed_text += str(digit)
	_clear_seed_error()
	if is_seed_valid():
		_last_valid_seed = seed_text
		save_prefs()
	_refresh()


func _backspace_seed() -> void:
	if seed_text.is_empty():
		_refresh()
		return
	seed_text = seed_text.substr(0, seed_text.length() - 1)
	_clear_seed_error()
	if is_seed_valid():
		_last_valid_seed = seed_text
		save_prefs()
	_refresh()


func _request_start() -> void:
	if busy:
		return
	if not is_seed_valid():
		error_key = "start.error_seed"
		_refresh()
		return
	error_key = ""
	_last_valid_seed = seed_text
	save_prefs()
	_refresh()
	start_requested.emit(seed_text.to_int(), difficulty_index, tutorial_enabled)


func _request_continue() -> void:
	if busy:
		return
	continue_available = _has_save()
	if not continue_available:
		_refresh()
		return
	error_key = ""
	_refresh()
	continue_requested.emit()


func _request_quit() -> void:
	if busy:
		return
	quit_requested.emit()


func _activate_row(row: int) -> void:
	match row:
		ROW_LANGUAGE:
			_cycle_language()
		ROW_DIFFICULTY:
			_set_difficulty_index(difficulty_index + 1)
		ROW_SEED:
			_refresh()
		ROW_TUTORIAL:
			_set_tutorial_enabled(not tutorial_enabled)
		ROW_START:
			_request_start()
		ROW_CONTINUE:
			_request_continue()
		ROW_QUIT:
			_request_quit()


func _adjust_row(row: int, delta: int) -> void:
	if delta == 0:
		return
	var step := 1 if delta > 0 else -1
	match row:
		ROW_LANGUAGE:
			_cycle_language()
		ROW_DIFFICULTY:
			_set_difficulty_index(difficulty_index + step)
		ROW_TUTORIAL:
			_set_tutorial_enabled(not tutorial_enabled)


## --- ввод -------------------------------------------------------------------

func _digit_from_key(key: InputEventKey, code: int) -> int:
	if key.unicode >= 48 and key.unicode <= 57:
		return int(key.unicode - 48)
	if code >= KEY_0 and code <= KEY_9:
		return code - KEY_0
	if code >= KEY_KP_0 and code <= KEY_KP_9:
		return code - KEY_KP_0
	return -1


func handle_key_event(key: InputEventKey) -> bool:
	if key == null:
		return false
	if busy:
		return true
	if not key.pressed:
		return true
	if key.echo:
		return true
	var code: int = key.keycode
	if code == 0:
		code = key.physical_keycode
	match code:
		KEY_ESCAPE:
			# Защита от случайного выхода: Esc не запускает игру и не закрывает окно.
			return true
		KEY_F9:
			_cycle_language()
			return true
		KEY_UP:
			select_row(selected_row - 1)
			return true
		KEY_DOWN:
			select_row(selected_row + 1)
			return true
		KEY_LEFT:
			_adjust_row(selected_row, -1)
			return true
		KEY_RIGHT:
			_adjust_row(selected_row, 1)
			return true
		KEY_ENTER, KEY_KP_ENTER:
			_activate_row(selected_row)
			return true
		KEY_BACKSPACE:
			if selected_row == ROW_SEED:
				_backspace_seed()
				return true
			return true
	if selected_row == ROW_SEED:
		var digit := _digit_from_key(key, code)
		if digit >= 0:
			_append_seed_digit(digit)
			return true
	return false


func _row_at(position: Vector2) -> int:
	for i in _row_labels.size():
		var label: Label = _row_labels[i]
		if label == null:
			continue
		if label.get_global_rect().has_point(position):
			return i
	return -1


func handle_click(position: Vector2) -> bool:
	if busy:
		return true
	var row := _row_at(position)
	if row < 0:
		return false
	selected_row = row
	_refresh()
	_activate_row(row)
	return true


func handle_input(event: InputEvent) -> bool:
	if event is InputEventKey:
		return handle_key_event(event as InputEventKey)
	if event is InputEventMouseButton:
		var mouse := event as InputEventMouseButton
		if mouse.pressed and mouse.button_index == MOUSE_BUTTON_LEFT:
			return handle_click(mouse.position)
		return true
	return false


func _input(event: InputEvent) -> void:
	if not visible:
		return
	if event is InputEventKey or event is InputEventMouseButton:
		handle_input(event)
		var viewport := get_viewport()
		if viewport != null:
			viewport.set_input_as_handled()
