# Critic report — `M47-UI-START-01` (повторное ревью)

- task: `M47-UI-START-01`
- commit: `526ae0c..d57ee1f` (`d57ee1f69388ccc56e92f35340de3501d441673e`)
- zone: `["godot/ui/main.gd", "godot/ui/start_screen.gd", "godot/ui/selftest_start.gd"]`
- date: `2026-12-17`
- critic: `critic`

Проверен коммит `d57ee1f` поверх `526ae0c` (`git show --stat`: `godot/ui/main.gd`
+5/−1, `godot/ui/start_screen.gd` +253/−? (ручной парсер prefs, подсказка
сложности), `godot/ui/selftest_start.gd` +270, плюс три лога evidence).
Код только в зоне задачи; контракты, схемы, локали, `godot/main.tscn`,
`src/**` и CMake не тронуты. Evidence: `build` — `rc: 0`, `[140/141]`
линковка `libneon_depths.template_debug.dylib` (только `ld: warning` о дублях
библиотек); `godot` — `rc: 0`, `SELFTEST OK: 198 checks passed (start screen,
prefs, main start/load)`, в выводе нет `ERROR`/`SCRIPT ERROR`/`WARNING`;
`bench` — фактически `bash scripts/check-godot.sh`, `rc: 0`,
`check-godot: ok`, без ошибок. Тесты/Godot заново не запускал: evidence
зелёный, снят после правок, команды совпадают с `checks` по существу.

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | §7.15: стартовый экран `godot/ui/start_screen.gd` до генерации мира: язык, сложность, сид (цифры, нечисловой не запускает), обучение, Начать/Продолжить (неактивна без сейва)/Выход; ↑/↓/←/→/Enter/мышь/клик; Esc не запускает и не закрывает окно | выполнено | `start_screen.gd:47-63,377-441,696-787` — 7 строк, Esc возвращает `true` без действия, невалидный сид красный + `start.error_seed` блокирует `start_requested`, «Продолжить» проверяет `_has_save()`; `main.gd:66-110` — экран создаётся до любого `start_*`, `AsciiView` скрыт и `set_process_input(false)`. `selftest_start.gd:308-470,614-661` — defaults, Esc (сигналов нет, экран виден), ↑/↓/←/→/Enter, клики по Языку/Продолжить/Выходу, сид пустой/`12x3`/буквы/Backspace, Продолжить без сейва не эмитит; `:614-661` — реальный `main.tscn`: `_game_started=false`, экран виден, view скрыт, Esc не стартует. |
| 2 | §7.16: prefs `user://neon_depths_prefs.cfg` сохраняет и переживает перезапуск language/tutorial/difficulty/seed; битый/отсутствующий файл → значения по умолчанию (ru, обучение вкл, normal, seed 20261213) без ошибки | выполнено | `start_screen.gd:109-255` — `ConfigFile.load` на сыром файле убран: `FileAccess.get_as_text` + ручной разбор `[section]`/`key = value`/кавычки/валидация полей (`_parse_prefs_text:169-232`), неизвестные строки и значения молча игнорируются, `write_language_pref:138-143` читает prefs тем же парсером, меняет только `language` и пишет полный валидный конфиг (`_write_prefs:235-255`). `selftest_start.gd:472-612` — сохранение/перезапуск en/harsh/off/777; `write_language_pref` сохраняет tutorial/difficulty/seed (ru/harsh/off/777) и на битом файле даёт валидный prefs (en/1/normal/20261213); битый, мусорный (`language="de"`, `tutorial="maybe"`, `difficulty=99`, `seed=-1`) и частичный prefs → дефолты/валидные поля; отдельный дочерний Godot probe (`--probe-load-prefs`/`--probe-write-language`, `:161-211,585-612`) проверяет `rc==0`, `PROBE_*_RESULT` и отсутствие `ERROR` в выводе. В `M47-UI-START-01.worktree.godot.log` строк `ERROR`/`SCRIPT ERROR` нет, `rc: 0`, 198 checks passed. |
| 3 | §7.7: новый старт с обучением — пауза, HUD «ОБУЧЕНИЕ 1/7» + Space; обучение выключено — `tutorial_enabled=false`, `tutorial_step=-1`, `tutorial_done_count=0`, не на паузе, HUD только строка цели | выполнено | `main.gd:351-372` — `start_new_game(seed, difficulty_index)` и `set_tutorial_enabled(bool)` через `has_method`, `paused = tutorial_enabled`; `:444-450` — `set_tutorial_enabled(false)` снимает паузу. `selftest_start.gd:663-707` — реальный sim: calm(0), `paused=true`, `tutorial_enabled=true`, `tutorial_step=0`, `tutorial_done_count=0`, HUD `ОБУЧЕНИЕ 1/7` + `Space`; после `main.set_tutorial_enabled(false)` — `tutorial_step=-1`, счётчик 0, `paused=false`, после 2 кадров HUD без «ОБУЧЕНИЕ» и с «ЦЕЛЬ»; `:712-760` — старт без обучения/Суровый(2)/seed 12345: `paused=false`, HUD без «ОБУЧЕНИЕ» и с «ЦЕЛЬ». |
| 4 | §7.12 (часть start): `start_new_game(seed, difficulty_index)` для calm/normal/harsh как 0/1/2 и `set_tutorial_enabled(bool)`; «Продолжить» вызывает `load_demo()` и при ошибке остаётся на экране с локализованной ошибкой | выполнено | `main.gd:364-372` — вызовы через `has_method`, fallback `start_demo`; `:386-400` — при `load_demo()==false` скрывает загрузку, снимает busy, `show_error("start.error_load")`, остаётся на экране. `selftest_start.gd:648-661` — битый сейв в реальном `main.tscn`: `_game_started=false`, экран виден, `_error_label == "Не удалось загрузить сохранение"`; `:762-797` — валидный сейв harsh/off/seed 12345 сохранён `save_demo()`, новый экземпляр `main.tscn` жмёт «Продолжить»: `_game_started=true`, `paused=false`, экран скрыт, ошибки нет, статус совпал (harsh/2, tutorial off, step -1, seed 12345); `:434-445,663-685,712-753` — сигнал несёт difficulty 1, реальный старт calm(0)/harsh(2) и seed 20261213/12345. |
| 5 | §7.22 (часть start): F9 на стартовом экране переключает ru↔en за один кадр; выбор сохраняется в prefs и применяется при следующем запуске; `selftest_start.gd` headless rc 0, 0 SCRIPT ERROR | выполнено | `start_screen.gd:549-571,716-718` — F9 → `_cycle_language` → `host.set_language`/`sim.set_language`, `save_prefs()`, `_refresh()`; `main.gd:465-489` — `set_language` пишет prefs, `toggle_language` теперь возвращает фактический язык при отказе. `selftest_start.gd:356-370` — F9 ru→en без `await`: `sim.lang=en`, заголовок `NEON DEPTHS`, строка `Language`, кириллицы нет, prefs `language=en`; `:494-512` — перезапуск экрана читает en/harsh/off/777; `:635-646` — реальный `main.tscn` с LocaleTable: `get_language()==en`, `NEON DEPTHS`, prefs=en, обратно ru. Evidence: `rc: 0`, `SELFTEST OK: 198 checks passed`, `ERROR`/`SCRIPT ERROR` отсутствуют. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 5 | Оба major из прошлого ревью закрыты по существу: ручной парсер prefs (`start_screen.gd:109-255`) читает сырой текст без `ConfigFile.load` на битом файле, валидирует поля, неизвестное/мусорное отбрасывает; `write_language_pref` сохраняет все 4 поля и на битом файле пишет валидный ConfigFile; `toggle_language` возвращает фактический язык (`main.gd:485-489`); мёртвые `configure()`/`host.ui_text` удалены; echo-повтор разрешён только для навигации/Backspace (`start_screen.gd:706-711`). Дочерний probe подтверждает 0 `ERROR` на битом/мусорном prefs. |
| tests | 5 | 198 проверок: FakeSim/FakeHost юнит-кейсы + реальный `main.tscn`/`NeonDepths`; добавлены частичный/мусорный prefs, сохранение полей при `write_language_pref`, probe на отсутствие `ERROR` в отдельном процессе, HUD после динамического `set_tutorial_enabled(false)`, успешное «Продолжить» с реальным `save_demo()`, `start_demo(20261213)` (normal/обучение вкл/без паузы/экран скрыт), подсказка сложности. Изоляция `user://neon_depths_selftest_start_*` и очистка сохранены (`:822-832`). Мелочь: `start_demo` проверен на уже запущенном `main3`, а не на свежем инстансе с видимым стартовым экраном (см. minor). |
| zone | 5 | Изменены только `godot/ui/{main,start_screen,selftest_start}.gd` (зона yaml) и штатные логи `tasks/evidence/M47-UI-START-01.*`; контракты/схемы/локали/`main.tscn`/`src/**` не тронуты. `tasks/M47/ui_start.yaml` всё ещё `state: draft` без `evidence`/`critic` — на закрытии обновляет оркестратор. |
| need | 5 | Стартовый экран — вход в петлю и шаг «выбор участка/высадка» §2: язык/сложность/сид/обучение до генерации мира, ru/en этапа 10, обратная совместимость `start_demo`. D-006/D-008/D-009 реализованы и подтверждены. |
| loop/balance | 4 | Усиливает «высадку» и первый шаг обучения: пауза при включённом обучении с подсказкой `Space — продолжить`, без обучения — без паузы; сложность только передаёт индекс в `start_new_game`, пресеты остаются в `src/main.cpp` (D-008), ничего не дублирует. Подсказка сложности теперь явно перечисляет запасы/рейдеров. |
| ux/clarity | 4 | Безопасный дефолтный фокус на «Язык», красный невалидный сид + локализованная ошибка, приглушённая «Продолжить» без сейва, Esc не выходит, подсказка управления и пояснение сложности, полная локализация строк. Мелочи: один клик по «Выход» сразу закрывает игру (без подтверждения — допустимо спекой, но риск случайного клика), сид с ведущими нулями нормализуется при записи (`007` → `7`). |

## code

```text
[blocker] нет.

[major] нет.

[minor] godot/ui/start_screen.gd:40-45 — числа пресетов сложности
  (`DIFFICULTY_FOOD/WATER/STONE/WOOD/RAIDERS`) продублированы из
  `src/main.cpp` (D-008). Если числа поменяют в `src/main.cpp`, подсказка на
  старте будет врать, а selftest (`selftest_start.gd:336-338`) проверяет
  собственные константы экрана, а не пресеты sim. Вариант: брать текущий
  пресет у sim (read-only ключи `preset_*` в `get_status` или отдельный
  метод) либо заменить числа качественной подсказкой; пока числа совпадают
  со спекой §4.2 — не блокер.

[minor] godot/ui/start_screen.gd:235-255 — `_write_prefs` пишет только 4
  известных ключа (ConfigFile.save создаёт файл с нуля), а `_read_prefs`
  неизвестные ключи из `[prefs]` отбрасывает. Сценарий: в следующем
  батче в prefs добавят ключ (например, `volume_db`/`hints`), и любой F9
  или смена сложности молча сотрёт его. Вариант: сохранять неизвестные
  ключи `[prefs]` в словаре и переписывать их обратно, либо явно
  версионировать prefs и документировать потерю.

[minor] godot/ui/selftest_start.gd:799-817 — `start_demo(20261213)`
  вызывается на `main3`, где игра уже запущена через «Продолжить» и
  стартовый экран скрыт. Проверяются статус normal/обучение вкл/без паузы,
  но не путь «свежий main.tscn, стартовый экран виден → start_demo скрывает
  его и включает `_game_started`». Дешёво добавить отдельный свежий
  инстанс (или переиспользовать `main2` до старта).

[minor] tasks/evidence/M47-UI-START-01.worktree.* + tasks/M47/ui_start.yaml
  — лог `bash scripts/check-godot.sh` лежит в `*.bench.log` с `check: bench`
  (это не bench, а `checks.test`), название `*.worktree.*` при наличии
  коммита; yaml всё ещё `state: draft` без `evidence`/`critic`. Код не
  блокирует; на закрытии переложить лог как проверку `check-godot`/test,
  обновить yaml и прогнать `zone-check.sh` + `validate-tasks.sh --strict`.

[minor] godot/ui/start_screen.gd:598-606 — сид по-прежнему пишется в prefs
  как int (`_write_prefs:251-254`), поэтому `007` после перезапуска станет
  `7`; на практике безвредно (значение сида то же), но если важна точная
  строка, хранить `seed` строкой.

зона: ok — только `godot/ui/{main,start_screen,selftest_start}.gd` + штатные
      логи evidence; контракты/схемы/локали/`main.tscn`/`src/**` не тронуты.
тесты: 198 проверок; закрыты прежние пробелы (мусорный/частичный prefs,
      write_language_pref, probe без ERROR, HUD после динамического
      отключения обучения, успешное «Продолжить», start_demo). Остались
      только minor-кейсы (свежий инстанс для start_demo, ведущие нули).
риски: (1) дублирование чисел пресетов сложности между `start_screen.gd` и
      `src/main.cpp` — при тюнинге D-008 подсказка разойдётся; (2)
      `_write_prefs` сотрёт будущие неизвестные ключи prefs; (3)
      `selftest_start.gd` пока не в `scripts/ci.sh` (CI гоняет только
      `selftest_panels.gd`) — без подключения 198 проверок не защищают
      от регрессий при следующих батчах; (4) `main.tscn` больше не стартует
      мир сам — внешние пробы, ждущие демо сразу после загрузки сцены,
      должны знать про стартовый экран (в репо таких нет).
```

## design

```text
[blocker|major] нет.

[minor] Один клик мышью по строке «Выход» сразу вызывает `get_tree().quit()`
  (`main.gd:403-404`): случайный клик по нижней строке закрывает игру без
  подтверждения (префы сохраняются сразу, потерь нет). Альтернатива:
  требовать Enter/второй клик для «Выход» или показывать подтверждение в
  строке ошибки. Спекой не запрещено, не блокер.

[minor] Подсказка сложности показывает пять чисел одной строкой (еда/вода/
  камень/дерево/рейдеры) — для первого экрана это довольно плотно, но
  даёт игроку понять D-008 до старта. Альтернатива на следующий этап:
  оставить только «больше/меньше запасов и рейдеров» или разбить на две
  строки; текущий вариант читаем и локализован (ru/en).

нужность: высокая. Экран — единственное место, где игрок до генерации мира
  выбирает язык, сложность, сид и обучение; закрывает требование ru/en этапа
  10 и делает шаг «выбор участка/высадка» §2 реальным вместо автозапуска
  демо.
игровой цикл: усиливает вход в петлю (высадка) и первый шаг обучения —
  пауза при включённом обучении даёт прочитать «Space — продолжить» без
  голодающей колонии, выключение обучения убирает паузу. Ничего не
  дублирует: панели O/H и HUD получают готовые ключи статуса и локали.
баланс: не меняет (D-008): индекс сложности уходит в `start_new_game`,
  числа пресетов остаются в `src/main.cpp`; дефолт normal / обучение вкл /
  seed 20261213 совпадает со спекой; «Продолжить» недоступно без сейва —
  тупика нет; «Продолжить» на валидном сейве поднимает сохранённые
  сложность/обучение/сид без паузы.
фан: у игрока появляется осмысленный выбор в начале партии (сложность, сид,
  язык, обучение) и понятная цена сложности (запасы/рейдеры). Сам экран —
  раз за запуск, в минуту решений не добавляет и не должен. Руками: выбрать
  сложность/сид/обучение, нажать «Начать»; само: дефолты, сохранение prefs,
  локализация подписей, переключение F9.
упростить: убрать дублирование чисел пресетов (взять из sim или
  качественная подсказка); сохранять неизвестные ключи prefs, чтобы не
  плодить скрытые потери.
выбросить: ничего; экран и prefs — минимум для D-006/D-008/D-009, всё
  остальное (выбор участка, настройки, эффекты) уже явно вне рамок §6.
```

## verdict

`approve`

Оба major из прошлого ревью (`ERROR: ConfigFile parse error` на битом prefs и
потеря полей в `write_language_pref`, плюс пробелы selftest) закрыты: ручной
парсер prefs не вызывает `ConfigFile.load` на сыром файле, дочерний probe
подтверждает 0 `ERROR`, 198 проверок `selftest_start.gd` и `check-godot: ok`
зелёные, все пункты acceptance выполнены. Остались только `minor`
(дублирование чисел пресетов сложности, потеря будущих неизвестных ключей
prefs, `start_demo` на уже запущенном инстансе, процедура закрытия
yaml/evidence, одноклик «Выход»), закрытию не мешают.

## actions

1. Оркестратору на закрытии: обновить `tasks/M47/ui_start.yaml`
   (`state: review/done`, `evidence` на
   `tasks/evidence/M47-UI-START-01.worktree.{build,godot,bench}.log`,
   `critic.verdict: approve`, `critic.report:
   tasks/reviews/M47-UI-START-01.d57ee1f.md`), переложить лог
   `check-godot.sh` из `*.bench.log` в лог проверки test (или оставить как
   есть с пометкой в батче), прогнать `scripts/zone-check.sh` и
   `scripts/validate-tasks.sh --strict`.
2. Integrator: добавить `godot/ui/selftest_start.gd` в `scripts/ci.sh`
   рядом с `selftest_panels.gd` (проверка `rc == 0`, `SELFTEST OK`, нет
   `SELFTEST FAIL`/`SCRIPT ERROR`/`ERROR` в логе), чтобы 198 проверок и
   probe на битый prefs шли в CI на каждом батче.
3. Отдельным follow-up (не блокирует закрытие): убрать дублирование
   пресетов сложности в `godot/ui/start_screen.gd:40-45` (брать числа из
   `src/main.cpp` через статус/метод либо заменить качественной
   подсказкой), сохранять неизвестные ключи `[prefs]` в `_write_prefs`
   и добавить в `selftest_start.gd` кейс `start_demo(20261213)` на свежем
   инстансе `main.tscn` с видимым стартовым экраном.

## evidence

- `git show --stat d57ee1f` — 6 файлов: `godot/ui/main.gd` (+5/−1),
  `godot/ui/start_screen.gd`, `godot/ui/selftest_start.gd` (+270),
  `tasks/evidence/M47-UI-START-01.worktree.{bench,build,godot}.log`.
- `tasks/evidence/M47-UI-START-01.worktree.build.log` — `rc: 0`,
  `[139/141] src/main.cpp`, `[140/141] libneon_depths.template_debug.dylib`
  (только `ld: warning: ignoring duplicate libraries`).
- `tasks/evidence/M47-UI-START-01.worktree.godot.log` — `rc: 0`,
  `SELFTEST OK: 198 checks passed (start screen, prefs, main start/load)`;
  `ERROR`/`SCRIPT ERROR`/`WARNING` в выводе отсутствуют (в т.ч. строка
  `[demo] load ... -> failed` — ожидаемый информационный лог теста битого
  сейва, не ERROR).
- `tasks/evidence/M47-UI-START-01.worktree.bench.log` — `rc: 0`,
  `bash scripts/check-godot.sh` → `[neon-depths] NeonDepths ready`,
  `check-godot: ok`.
- Прочитано для сверки: `godot/ui/start_screen.gd:1-787`,
  `godot/ui/selftest_start.gd:1-839`, дифф `godot/ui/main.gd:485-489`,
  `locales/ru.json`/`en.json` (`ui.menu.food/water/stone/wood/raiders`
  строки 673-684, `start.*` 364-380, `ui.status.*` 704-708,
  `common.language.*` 723-724), `tasks/M47/ui_start.yaml`,
  `docs/design/m47-player-loop-goals.md` §5.1/§5.7/§7 (7, 12, 15–16, 22),
  D-006/D-008/D-009, предыдущий отчёт
  `tasks/reviews/M47-UI-START-01.526ae0c.md`.
