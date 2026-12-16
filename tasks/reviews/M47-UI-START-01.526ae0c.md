# Critic report — `M47-UI-START-01`

- task: `M47-UI-START-01`
- commit: `526ae0c` (`526ae0cf1973dee326866c8f67beb1850cc8015a`)
- zone: `["godot/ui/main.gd", "godot/ui/start_screen.gd", "godot/ui/selftest_start.gd"]`
- date: `2026-12-16`
- critic: `critic`

Проверен дифф `526ae0c` (`git show --stat`: `godot/ui/main.gd` +264/−36,
`godot/ui/start_screen.gd` +692, `godot/ui/selftest_start.gd` +591, плюс два
лога `tasks/evidence/M47-UI-START-01.worktree.{build,godot}.log`; 5 файлов).
Код только в зоне задачи, контракты/схемы/локали/`src/**`/`godot/main.tscn`
не тронуты (в worktree отдельно правится `src/main.cpp` другим агентом —
к этой задаче не относится). Evidence взят из
`tasks/evidence/M47-UI-START-01.worktree.{build,godot}.log`: `build` — `rc: 0`,
`[139/141] src/main.cpp`, `[140/141] libneon_depths.template_debug.dylib`
(только ld-предупреждение о дублях библиотек); `godot` — `rc: 0`,
`SELFTEST OK: 144 checks passed (start screen, prefs, main start/load)`,
`SCRIPT ERROR` нет. Тесты/Godot заново не запускал: evidence зелёный, снят
после правок, команда совпадает с `checks.test` по второй части (первая часть,
`scripts/check-godot.sh`, в логе отсутствует — см. code/minor).

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | §7.15: стартовый экран `godot/ui/start_screen.gd` до генерации мира: язык, сложность, сид (цифры, нечисловой не запускает), обучение, Начать/Продолжить (неактивна без сейва)/Выход; ↑/↓/←/→/Enter/мышь/клик; Esc не запускает и не закрывает окно | выполнено | `start_screen.gd:41-57,301-351,605-692` — 7 строк, `selected_row`, `_request_start` блокирует невалидный сид (`start.error_seed`), `_request_continue` проверяет `_has_save()`, Esc возвращает `true` без действия; `main.gd:66-83,86-110` — экран создаётся до любого `start_*`, `AsciiView` скрыт и `set_process_input(false)`, `_process/_refresh` до старта не идут. `selftest_start.gd:220-378` — 7 строк, defaults, Esc (`host.starts` пуст, `quits==0`, экран виден), ↑/↓/←/→/Enter, клики по Языку/Продолжить/Выходу, сид пустой/`12x3`/буквы/Backspace, Продолжить без сейва не эмитит сигнал; `:441-488` — реальный `main.tscn`: `_game_started=false`, экран виден, view скрыт, Esc не стартует. В evidence 144 checks passed. |
| 2 | §7.16: prefs `user://neon_depths_prefs.cfg` сохраняет и переживает перезапуск language/tutorial/difficulty/seed; битый/отсутствующий файл → значения по умолчанию (ru, обучение вкл, normal, seed 20261213) без ошибки | частично | Сохранение/перезапуск/дефолты подтверждены: `start_screen.gd:116-183` (секция `[prefs]`, ключи `language/tutorial/difficulty/seed`, неверные типы отбрасываются), `selftest_start.gd:380-437` (запись en/harsh/off/777, повторный экран читает их; нет файла → ru/on/normal/20261213). Но «без ошибки» не выполнено: при битом prefs Godot печатает в лог `ERROR: ConfigFile parse error at user://neon_depths_selftest_start_broken_prefs.cfg:0` из `cfg.load(prefs_path)` (`start_screen.gd:125`), это видно в `M47-UI-START-01.worktree.godot.log:11-17` (не SCRIPT ERROR, rc 0, дефолты применены). Тот же `cfg.load` без предпроверки — в `write_language_pref` (`:178-181`). |
| 3 | §7.7: новый старт с обучением — пауза, HUD «ОБУЧЕНИЕ 1/7» + Space; обучение выключено — `tutorial_enabled=false`, `tutorial_step=-1`, `tutorial_done_count=0`, не на паузе, HUD только строка цели | выполнено | `main.gd:351-372` — `start_new_game(seed, difficulty_index)` и `set_tutorial_enabled(tutorial_enabled)` через `has_method`, `paused = tutorial_enabled`; `:444-450` — `set_tutorial_enabled(false)` снимает паузу. `selftest_start.gd:490-525` — реальный sim: calm(0), `paused=true`, `tutorial_enabled=true`, `tutorial_step=0`, `tutorial_done_count=0`, HUD `ОБУЧЕНИЕ 1/7` + `Space`; после `set_tutorial_enabled(false)` — `tutorial_step=-1`, счётчик 0, `paused=false`; `:530-577` — старт без обучения/Суровый(2)/seed 12345: `paused=false`, HUD без «ОБУЧЕНИЕ», есть «ЦЕЛЬ». |
| 4 | §7.12 (часть start): `start_new_game(seed, difficulty_index)` для calm/normal/harsh как 0/1/2 и `set_tutorial_enabled(bool)`; «Продолжить» вызывает `load_demo()` и при ошибке остаётся на экране с локализованной ошибкой | выполнено | `main.gd:364-372` — вызовы через `has_method`, fallback `start_demo` для старого sim; `:386-400` — `load_demo()` при `false` скрывает загрузку, снимает busy, `show_error("start.error_load")`, остаётся на экране. `selftest_start.gd:475-488` — реальный `main.tscn`, битый сейв: `_game_started=false`, экран виден, `_error_label.text == "Не удалось загрузить сохранение"`; `:348-353,491-512,540-571` — сигнал несёт difficulty 1, реальный старт даёт `difficulty=calm/0` и `harsh/2`, seed 20261213/12345. Успешный сценарий «Продолжить» с валидным сейвом тестом не покрыт (см. tests). |
| 5 | §7.22 (часть start): F9 на стартовом экране переключает ru↔en за один кадр; выбор сохраняется в prefs и применяется при следующем запуске; `selftest_start.gd` headless rc 0, 0 SCRIPT ERROR | выполнено | `start_screen.gd:458-480,621-623` — F9 → `_cycle_language` → `host.set_language`/`sim.set_language`, `save_prefs()`, `_refresh()`; `main.gd:465-489` — `set_language` пишет prefs (`write_language_pref`), `toggle_language` для AsciiView. `selftest_start.gd:264-278` — F9 ru→en без `await`: `sim.lang=en`, заголовок `NEON DEPTHS`, строка `Language`, prefs `language=en`; `:462-473` — реальный `main.tscn` с LocaleTable: `get_language()==en`, `NEON DEPTHS`, prefs=en; `:402-420` — перезапуск экрана читает en/harsh/off/777. Evidence: `rc: 0`, `SELFTEST OK: 144 checks passed`, `SCRIPT ERROR` нет. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 4 | Поток «старт → loading → старт/продолжить → игра» корректен: экран до генерации, `AsciiView` выключен до старта, `paused = tutorial_enabled`, `start_new_game/set_tutorial_enabled/set_language/ui_text` только через `has_method`, prefs и overwrite-семантика seed при невалидном вводе разумны, повторный клик/Enter защищён `busy`/`_busy`. Минус — движковый `ERROR: ConfigFile parse error` на битом prefs (`start_screen.gd:125`, `write_language_pref:180`), что расходится с «без ошибки» в §7.16; плюс `write_language_pref` на битом файле тихо теряет tutorial/difficulty/seed. |
| tests | 4 | 144 проверки в `selftest_start.gd`: FakeSim/FakeHost юнит-сценарии + реальный `main.tscn` и реальный `NeonDepths` (calm/harsh/seed, пауза, tutorial off, битый сейв, F9 с LocaleTable); тестовые файлы изолированы в `user://neon_depths_selftest_start_*` и чистятся (`:583-584`). Не хватает: поведенческого теста `main.start_demo(seed)` (§5.7/§7.13 — сейчас только `has_method`), успешного `Продолжить` с валидным v14-сейвом, prefs с валидным синтаксисом но мусорными значениями (`difficulty=99`, `tutorial="maybe"`, `seed=-1`), проверки HUD после динамического `set_tutorial_enabled(false)` и проверки, что в логе нет `ERROR:` при битом prefs. |
| zone | 5 | Код только `godot/ui/{main,start_screen,selftest_start}.gd` — точно зона yaml; `godot/main.tscn`, `locales/**`, контракты, схемы, CMake не тронуты. `tasks/evidence/**` в коммите — штатные логи проверок этой задачи (как в `M47-UI-FOLLOWUP`), но формально `zone-check.sh <yaml> <baseline>` на этом коммите их отметит — см. code/minor. |
| need | 5 | Вход в игру и шаг «выбор участка/высадка» из §2 спеки: без этого экрана нет выбора языка/сложности/сида/обучения, `ru/en` этапа 10 не закрывается, а игрок падает в демо без объяснений. D-006/D-008/D-009 реализованы буквально. |
| loop/balance | 4 | Стартовый экран усиливает шаг «высадка» и первый шаг обучения (пауза с включённым обучением не даёт колонии есть, пока игрок читает `Space — продолжить`); выключенное обучение стартует без паузы — нет ложного «зависания». Баланс не тронут: сложность только передаёт индекс 0/1/2 в `start_new_game`, пресеты остаются в `src/main.cpp` по D-008. Ничего не дублирует. |
| ux/clarity | 4 | Безопасный дефолтный фокус на «Язык», а не на «Начать»; невалидный сид красный + «Сид должен быть числом» + блокировка старта; неактивная «Продолжить» приглушена; Esc не выходит; подсказка управления внизу; локализация строк через ключи. Мелочи: один клик по «Выход» сразу закрывает игру (подтверждения нет), а у сложности нет пояснения, что меняются стартовые запасы и число рейдеров. |

## code

```text
[blocker] нет.

[major] godot/ui/start_screen.gd:124-126 (и static write_language_pref :178-181)
  — битый prefs даёт не «без ошибки», а строку `ERROR: ConfigFile parse error`
  в лог Godot: `cfg.load()` печатает её сам (подтверждено
  tasks/evidence/M47-UI-START-01.worktree.godot.log:11-17 при прогоне
  selftest_start с PREFS_BROKEN). Сценарии: (а) пользовательский
  user://neon_depths_prefs.cfg обрезан при сбое питания — при каждом запуске
  в логе ERROR; (б) `scripts/check-godot.sh` (он входит в checks.test)
  запускает `godot --headless --path godot --quit`, т.е. main.tscn с
  start_screen, и падает на `grep -n 'ERROR'` (`check-godot.sh:54-57`), если
  в user:// лежит битый prefs; (в) `write_language_pref` на битом файле
  молча перезаписывает его одним `language`, теряя tutorial/difficulty/seed.
  Фикс: перед `cfg.load(path)` прочитать сырой текст через FileAccess и
  проверить, что каждая непустая/некомментарная строка — `[section]` или
  `key = value`; если нет — сразу вернуть false/дефолты, не вызывая парсер
  Godot. То же в `write_language_pref` (не загружать битый файл, начинать с
  чистого ConfigFile). Тест: после сценария с битым prefs в логе 0 строк
  `ERROR:`.

[minor] tasks/evidence/M47-UI-START-01.worktree.godot.log + checks.test
  — в evidence нет лога `bash scripts/check-godot.sh`, хотя `checks.test` его
  включает; файлы названы `*.worktree.*` при наличии коммита `526ae0c`.
  Также `tasks/M47/ui_start.yaml`: `state: draft`, нет `evidence`/`critic`
  (закрытие — оркестратор). Не блокирует код, но для `--strict` дочистить.

[minor] godot/ui/start_screen.gd:292-297 — fallback `host.ui_text` не может
  сработать: `main.gd` не имеет `ui_text`, и если у `sim` нет метода,
  `_t()` сразу вернёт ключ. Либо убрать ветку, либо в `main.gd` сделать
  прокси `ui_text(key)` (пригодится для тестов/старых sim).

[minor] godot/ui/start_screen.gd:101-112 — публичный `configure()` нигде не
  используется (main и selftest присваивают поля напрямую), это мёртвый API;
  либо использовать его в main.gd/selftest, либо удалить.

[minor] godot/ui/main.gd:485-489 — `toggle_language()` игнорирует результат
  `set_language()` и возвращает `target` даже при `false` (например, если sim
  не принял язык); вернуть `""`/текущий язык или пробросить bool.

[minor] godot/ui/start_screen.gd:507-515 — 18-значный сид хранится в prefs как
  int (`save_prefs:170`), поэтому ведущие нули теряются при перезапуске
  («007» → 7); на старте `_append_seed_digit` возвращает `true` на любые
  цифры; допустимо, но стоит либо запретить ведущий ноль, либо писать сид
  строкой (сейчас контракт prefs `seed=20261213` допускает и строку).

[minor] godot/ui/start_screen.gd:610-613 — `key.echo` отбрасывается, поэтому
  удержание Backspace/стрелок/Enter не повторяет действие; для 8-значного
  сида это 8 нажатий. Мелочь UX.

[major] godot/ui/selftest_start.gd — тестовые пробелы: (1) `start_demo(seed)`
  проверен только `has_method` (`:578`), поведение §7.13/§5.7 (normal,
  обучение вкл, без паузы, экран скрыт) не проверено; (2) успешный
  «Продолжить» с валидным сейвом не проверен (только битый); (3) prefs с
  валидным синтаксисом, но мусорными значениями (`difficulty=99`,
  `tutorial="maybe"`, `seed=-1`, `language="de"`) не проверены; (4) HUD после
  динамического `main.set_tutorial_enabled(false)` не сверяется (сверяется
  только `status` и `paused`). Это не блокер при 144 зелёных проверках, но
  именно эти ветки — наиболее вероятные регрессии при следующем батче
  (HUD/панели/LOOP-фиксы).

зона: ok — `godot/ui/{main,start_screen,selftest_start}.gd` + штатные логи
      evidence; контракты/схемы/локали/`main.tscn`/`src/**` не тронуты.
      `scripts/ci.sh` по-прежнему гоняет только `selftest_panels.gd`, а
      `selftest_start.gd` в CI не подключён (зона integrator, не блокер этой
      задачи, но новый тест иначе не защищает от регрессий).
тесты: 144 проверки, покрывают §7.7/§7.12(старт)/§7.15/§7.16/§7.22; не
      хватает кейсов из major выше.
риски: (1) битый prefs печатает ERROR и может валить `check-godot.sh` на
      машине с испорченным user://; (2) `main.tscn` больше не стартует мир
      сразу — если у кого-то остался headless-скрипт, ждущий демо после
      загрузки main.tscn, он сломается (в репо таких нет: единственный
      потребитель — selftest_start.gd, но внешние пробы/доки надо проверить);
      (3) `selftest_start.gd` не в `scripts/ci.sh`; (4) `start_screen`
      держит весь UI строками-ключами — при отсутствии `locales/` экран
      покажет сырые ключи (по спеке §5.5 это допустимо, но без подсказки
      выглядит как поломка).
```

## design

```text
[blocker|major] нет.

[minor] Один клик мышью по строке «Выход» сразу вызывает `get_tree().quit()`
  (`main.gd:403-404`); Esc защищён спекой, но случайный клик по нижней строке
  закрывает игру без подтверждения (префы не теряются — сохраняются сразу при
  выборе). Альтернатива: для «Выход» требовать Enter/второй клик или
  подтверждение в строке ошибки «Нажмите Enter ещё раз».

[minor] У сложности нет пояснения, что calm/normal/harsh меняют только
  стартовые запасы и число рейдеров (D-008). Новый игрок выбирает «Суровый»
  по названию и узнаёт о последствиях через голод/рейд. Альтернатива: одна
  строка-подсказка под списком для выбранной сложности (ключи `start.hint.*`
  уже можно дописать в locales, не меняя контрактов).

нужность: высокая. Это единственное место, где игрок до генерации мира
  выбирает язык, сложность, сид и обучение; закрывает требование ru/en этапа
  10 и делает петлю «выбор участка/высадка» из §2 спеки реальной, а не
  автозапуском демо.
игровой цикл: усиливает вход в петлю (высадка) и первый шаг обучения —
  пауза при включённом обучении даёт прочитать «Space — продолжить» без
  голодающей колонии, выключение обучения убирает паузу. Ничего не
  дублирует: язык/сложность/сид/обучение иначе не задать; панели O/H и HUD
  получают готовые ключи статуса.
баланс: не меняет (D-008): индекс сложности уходит в `start_new_game`, числа
  пресетов остаются в `src/main.cpp`; дефолт normal / обучение вкл / seed
  20261213 совпадает со спекой; «Продолжить» недоступно без сейва — нет
  тупика.
фан: у игрока появляется осмысленный выбор в начале партии (сложность, сид,
  язык, обучение) — решений на старте больше, чем ноль; сам экран — раз за
  запуск, в минуту решений не добавляет и не должен. Руками: выбрать
  сложность/сид/обучение и нажать «Начать»; само: дефолты, сохранение
  prefs, локализация подписей и переключение F9.
упростить: убрать мёртвый `configure()` и `host.ui_text`-ветку; вместо
  трёх строк состояния сложности/языка можно не плодить отдельные ключи
  `start.tutorial_on/off`, если `common.yes/no` уже есть (не обязательно).
выбросить: ничего; экран и prefs — минимум для D-006/D-008/D-009, всё
  остальное (выбор участка, настройки, эффекты) уже явно вне рамок §6.
```

## verdict

`needs work`

Причина: acceptance #2 (§7.16) выполнен частично — при битом prefs в логе
пишется движковый `ERROR: ConfigFile parse error` (`start_screen.gd:125`,
подтверждено evidence-логом), а критерий и §5.1 требуют значения по умолчанию
«без ошибки»; тот же незащищённый `cfg.load` в `write_language_pref` теряет
остальные prefs. Блокеров поломки игры и выхода за зону нет; после фикса
парсинга prefs и дочистки evidence/тестов задача готова к `approve`.

## actions

1. В `godot/ui/start_screen.gd:116-183` добавить предпроверку сырого текста
   prefs (`FileAccess.get_file_as_string`, строки `[section]`/`key = value`)
   до `cfg.load()` и такой же guard в `write_language_pref`, чтобы битый файл
   давал дефолты без строки `ERROR:` в логе; в `selftest_start.gd` после
   кейса с `PREFS_BROKEN` проверять, что в логе нет `ERROR:` (например,
   вынести запуск в отдельный подпроцесс или проверять в скрипте снятия
   evidence `grep -c '^ERROR' == 0`).
2. В `godot/ui/selftest_start.gd` добавить кейсы: вызов
   `main2.start_demo(20261213)` на свежем экземпляре (`_game_started=true`,
   `paused=false`, `difficulty=normal`, `tutorial_enabled=true`, стартовый
   экран скрыт); успешный «Продолжить» (сохранить валидный сейв через
   `sim.save`, вернуться на экран, Enter на «Продолжить» → `_game_started`,
   `paused=false`, статус совпал); prefs с валидным синтаксисом и мусорными
   значениями (`language=de`, `difficulty=99`, `tutorial=maybe`, `seed=-1`)
   → дефолты ru/normal/вкл/20261213 без ошибки.
3. Переснять evidence командами из `tasks/M47/ui_start.yaml` (отдельный лог
   `bash scripts/check-godot.sh` с `rc: 0` и без `ERROR`, отдельный лог
   `selftest_start.gd` с чистым логом), при закрытии обновить
   `tasks/M47/ui_start.yaml` (`state`, `evidence`, `critic.verdict/report`)
   и прогнать `scripts/zone-check.sh` + `scripts/validate-tasks.sh --strict`;
   оркестратору/integrator — добавить `selftest_start.gd` в `scripts/ci.sh`
   рядом с `selftest_panels.gd` (сейчас CI проверяет только 18 панелей).

## evidence

- `git show --stat 526ae0c` — 5 файлов: `godot/ui/main.gd` (+264/−36),
  `godot/ui/start_screen.gd` (+692), `godot/ui/selftest_start.gd` (+591),
  `tasks/evidence/M47-UI-START-01.worktree.{build,godot}.log`.
- `tasks/evidence/M47-UI-START-01.worktree.build.log` — `rc: 0`,
  `[139/141] src/main.cpp`, `[140/141] libneon_depths.template_debug.dylib`
  (только `ld: warning: ignoring duplicate libraries`).
- `tasks/evidence/M47-UI-START-01.worktree.godot.log` — `rc: 0`,
  `SELFTEST OK: 144 checks passed (start screen, prefs, main start/load)`;
  строка 11 — `ERROR: ConfigFile parse error at
  user://neon_depths_selftest_start_broken_prefs.cfg:0` из
  `load_prefs (start_screen.gd:125)`; `SCRIPT ERROR` отсутствует.
- `git status --porcelain -uall` — в worktree только `M src/main.cpp` (зона
  M47-LOOP, не эта задача).
- `godot/ui/start_screen.gd:41-692`, `godot/ui/main.gd:1-529`,
  `godot/ui/selftest_start.gd:1-591`, `godot/ui/ascii_view.gd:1229-1254`.
- `tasks/M47/ui_start.yaml:1-24`, `docs/design/m47-player-loop-goals.md`
  §2, §5.1, §5.7, §7 (строки 7, 12, 15–16, 22), D-006/D-008/D-009,
  `locales/ru.json`/`en.json:364-380,701-724` (все `start.*`, `ui.status.*`,
  `ui.topbar.title`, `common.language.*` есть в обоих файлах в одинаковом
  порядке), `scripts/check-godot.sh:54-57`, `scripts/ci.sh:51-89`,
  `scripts/zone-check.sh:34-53`.
