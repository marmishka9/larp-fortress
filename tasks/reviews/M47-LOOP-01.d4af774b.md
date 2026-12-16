# Critic report — `M47-LOOP-01`

- task: `M47-LOOP-01`
- commit: `ff1cd65..d4af774b` (`d4af774bc73102406215f08cb487941f3eb3589f`)
- zone: `["src/main.cpp"]`
- date: `2026-12-16`
- critic: `critic`

Проверка: `git show --stat d4af774` — `src/main.cpp` (679+/76−, 755 изменённых
строк) и три новых лога `tasks/evidence/M47-LOOP-01.worktree.{build,test,bench}.log`;
тесты, контракты, схемы и yaml-задачи в коммите не менялись. Отчёт кодера в
задании не приложен; evidence взят из `tasks/evidence/`, проверки заново не
перезапускались (брались из логов, т.к. rc 0 и сняты до коммита). Поведение
новой логики проверено чтением диффа и окружающих вызовов в `src/main.cpp`,
`src/sim/work/**`, `src/data/loc/**`, `locales/{ru,en}.json`, `godot/ui/**`.

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | §7.1: на свежем старте (normal, seed 20261213) goal_done — 14 false, goal_progress[0..9] ниже goal_target, sc_milestones_done == 0, goal_current_index == 0; ни одна цель не выполнена на тике 0 | выполнено (статически, тестом не подтверждено) | Порядок `rebuild_world → setup_work → reset_extra_systems` (`src/main.cpp:2251-2268`, `3636-3709`): `reset_player_progress_counters()`/`reset_tutorial_state()` до `setup_milestones()`/`evaluate_milestones()`; `trade_days_ = 0` в `setup_trade()` (`:3549`), `farms_` очищаются `:3702`, `setup_family()` после `family_.clear()`, живая популяция 20 (`living_count()` по `resident_vitals_`, `:4189`). Отдельного прогона/теста, печатающего `goal_*` тика 0, нет (см. `tests`). |
| 2 | §7.2: порядок и пороги 10 основных целей: work 25 (sc_completed_jobs), shelter 8 (sc_built_tiles), farm 4 (sc_farms), pop25 25 (sc_population), bars 10 (sc_stock_bars), trade 3 (trade_days), families 3 (sc_families), raid 1 (sc_raid_survived), pop50 50, pop100 100; goal_keys/progress/target/done — массивы длины 14, tutorial_* — длины 7 | выполнено | `kGoalKeys`/`kGoalTargets` (`src/main.cpp:748-778`) и `values[]` (`:2451-2466`) совпадают с §7.2/§4.1 построчно; дальние — stone 500, bars 500, pop 500, pop 1000; `kTutorialKeys`/`kTutorialTargets` (`:779-792`) — 7 шагов `dig/shelter/farm/people/production/trade/defense`, цели 1,5,4,25,5,1,1. `get_status` (`:6441-6501`) отдаёт 4 массива по 14 и 4+`tutorial_step`/`tutorial_enabled`/`tutorial_done_count` по 7, `milestone_text/done/sc_milestones_done` — алиасы 10 основных, тексты через `goal.<id>.title`; все 14 `goal.*.title` и 7 `tutorial.*.title` есть в `locales/ru.json` и `en.json` (строки 387–427). |
| 3 | §7.3: цели проверяются не реже раза в 20 тиков и сразу после start_new_game/load; при выполнении goal_done[i]=true, goal_progress[i]>=goal_target[i], goal_current_index сдвигается на следующую невыполненную, goal_notice_seq растёт на 1, в event_log добавляется строка цели на активном языке | выполнено (статически) | Проверка в конце `advance_clock()` при `clock_.tick % 20 == 0` (`src/main.cpp:4461-4466`), вызовы в `reset_extra_systems()` (`:3708`) и в конце `load()` (`:7261`); при выполнении `goal_done_[i]=true`, `goal_progress_[i]=max(values[i],target)`, `++goal_notice_seq_`, `push_log_line("[neon-depths] "+hud.goal_done с goal.<id>.title на текущем языке)` + `set_io_message` (`:2467-2498`). `goal_current_index_` — первая невыполненная основная (10, если все 10 готовы, см. `major` про §5.7). |
| 4 | §7.9: save/load round-trip по D-017 сохраняет goal_done[14], tutorial_enabled, tutorial_step, tutorial_done, difficulty и счётчики player_digs/player_builds/built_tiles/completed_jobs; после load sc_milestones_done, goal_current_index и tutorial_step те же; sidecar v1–v13 читаются без ошибок, битый блок отвергает sidecar | частично | Формат v14 — 26 байт в конец (`src/main.cpp:7834-7887`), маски/счётчики/сложность пишутся; v1–v13 доходят до `return in.good()` на ветке `< kDemoStateVersionM47` (`:8745-8750`), `load()` для них выставляет normal/обучение вкл и пересчитывает цели (`:7227-7260`); перечисленные в §7.10 мусорные значения (`goal_mask > 16383`, старший бит `tutorial_mask`, `enabled > 1`, `step > 7`, `difficulty > 2`, счётчик `> 1e9`, обрезка) отвергают файл (`:8770-8793`). Но: (а) `save()` не вызывает `evaluate_milestones()` перед записью, а `load()` вызывает его сразу — если сохранить между 20-тиковыми проверками после достижения порога, `tutorial_step`/`goal_done`/`goal_current_index`/`goal_notice_seq` после загрузки изменятся (нарушено «те же»); (б) сохранённый `tutorial_step` читается только для проверки `> 7` и игнорируется, несовместимые `enabled`/`tutorial_mask`/`step` не отвергаются; (в) round-trip и reject не покрыты ни одним тестом/пробой. |
| 5 | §7.12: сложности calm/normal/harsh задают старт (food, water, stone, wood, raiders) = (900,1000,400,150,4) / (600,800,300,100,8) / (400,600,200,60,12); проверяется через get_status (sc_food, sc_water, sc_stone, sc_wood, sc_raiders) сразу после start_new_game(seed, d) для d=0,1,2; start_demo(seed) = normal, обучение вкл, без паузы | выполнено (статически, тестом не подтверждено) | `kDifficultyPresets` (`src/main.cpp:795-800`) — ровно указанные пятёрки; `start_new_game` ставит `difficulty_index_` до `start_demo_impl` (`:2090-2095`), `place_raiders()` и `setup_stockpile()`/`reset_extra_systems()` читают `difficulty_preset()` (`:2728-2741`, `:2697-2700`, `:3645-3648`); `get_status` отдаёт `sc_food`/`sc_water` (последним значением — запас, `:6679-6680`), `sc_stone`/`sc_wood` из склада (`:6391-6392`), `sc_raiders` — `raiders_.size()` (`:6518`), `difficulty`/`difficulty_index` (`:6494-6495`). `start_demo` выставляет normal + `tutorial_enabled_=true` без паузы (`:2084-2088`; пауза — вне зоны `main.cpp`). Поведенческого прогона d=0/1/2 нет. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | `3` | Основная арифметика целей/шагов, пресеты, ключи `get_status`, алиасы и формат v14 совпадают со спекой; но round-trip может разойтись с состоянием до save, `tutorial_step` в v14 не восстанавливается/не согласуется с маской, а `sc_player_builds_`/`sc_player_digs_` считают и повторную разметку существующего приказа. |
| tests | `2` | Ни одного нового теста/headless-пробы: `ctest 85/85` и `check-godot`/`selftest_panels` (306 проверок) не создают `NeonDepths` (selftest использует `FakeSim`), т.е. не проверяют ни одну из 5 acceptance. `tasks/M47/test_*` для `m47_loop` нет (M47-TEST-01 из §10 не заведена). Evidence снят командами из `build/debug`, а не из `checks` (`build/tasks/M47-LOOP-01`), а `check-godot`/selftest записаны в лог с именем `bench`. |
| zone | `5` | Изменены только `src/main.cpp` (зона задачи) и три лога `tasks/evidence/M47-LOOP-01.*` (зона агента проверки); `include/contracts/**`, `data/schema/**`, `godot/ui/**`, `locales/**`, `tests/**` не тронуты, новых зависимостей нет. |
| need | `5` | Фундамент всей волны M47: без `start_new_game`/пресетов/`set_language`/`ui_text`/`tutorial_*`/`goal_*`/v14 не стартуют экран старта, HUD, панели O/H и локализация. |
| loop/balance | `3` | Цели 10+4 и обучение 7 шагов ложатся на все шаги петли (копать → убежище → грядки → люди → слитки → торговля → рейд → рост), сложность меняет только 5 стартовых значений (D-008). Но цель 1 «work 25» закрывается сама от 24 предразмеченных `setup_work()` копок, а шаг 2 «shelter» закрывается по приказам, а не по построенным клеткам. |
| ux/clarity | `4` | `goal_notice_seq`, локализованная строка `event_log`, `event_log`-уведомление и стабильные ключи §5.7 дают UI всё нужное; мешает неоднозначность `goal_current_index` (§5.7 `-1` против §7.4/кода `10`) и то, что шаг «убежище» проходит до появления стен. |

## code

```text
[major] src/main.cpp:7261 + save_demo_state (save()) — round-trip меняет
  tutorial_step/goal_done/goal_current_index. save() пишет состояние без
  evaluate_milestones(), а load() в конце сразу вызывает evaluate_milestones()
  (проверка идёт только раз в 20 тиков, :4464). Сценарий: игрок кликом
  копает тайл на тике 7 (sc_player_digs_=1), сразу жмёт S (save) и загружает
  сейв до тика 20 — в файле tutorial_step=0, mask=0; после load
  evaluate_tutorial() закрывает шаг 0 и tutorial_step становится 1 (то же с
  goal_done: 25-е завершение работы на тике, не кратном 20, — после load
  цель закрывается, goal_notice_seq растёт, в event_log добавляется строка).
  Это прямо нарушает acceptance §7.9 «после load ... tutorial_step те же» и
  «save/load round-trip сохраняет goal_done». Фикс: вызывать
  evaluate_milestones() перед сериализацией (в save_demo_state/save) либо
  не «догонять» прогресс в load для v14-файла; после фикса — тест
  save_load_between_eval_ticks_preserves_step.

[major] src/main.cpp:8758-8800 — v14: сохранённый tutorial_step читается,
  проверяется только `> 7` и нигде не используется; несовместимые маски не
  отвергаются. Сценарий: правленый/битый sidecar с tutorial_enabled=0 и
  tutorial_mask!=0, или enabled=1, mask=0, tutorial_step=7 (завершено)
  проходит load() и молча превращается в шаг 0/активное обучение вместо
  reject всего sidecar (D-017: «строгий reject всего sidecar при мусоре»).
  Фикс: валидировать согласованность (mask — префикс done; step 7 <=> mask
  == 0x7F или enabled==0; при enabled==0 mask==0; step == first_open или -1),
  иначе return false; либо убрать поле step из формата и проверять только
  маску. Проверить тестом corrupt_v14_* для каждого случая.

[major] src/main.cpp:6193-6219 — sc_player_builds_/sc_player_digs_ считают
  и повторную разметку уже существующего приказа: add_build/add_dig при
  дубликате возвращает существующий JobId (src/sim/work/work_system.cpp:221-
  227), а `created` инкрементируется на любой `job != 0`. Сценарий: игрок 5
  раз кликает build по одной и той же клетке — sc_player_builds_=5, tutorial
  шаг 2 «убежище» закрыт, хотя ни одна стена не построена (цель 2 shelter
  при этом всё ещё 0/8). Спека §4.1 называет кноб tutorial_build_target_tiles
  (клетки), а не «клики». Фикс: считать только новые приказы (проверять
  designation_at(kind,pos) до add_*) и/или закрывать шаг 2 по
  sc_built_tiles_ >= 5 (отдельное решение D-0NN, т.к. §7.6 говорит
  player_builds>=5).

[major] src/main.cpp:2493-2497 — при всех 10 основных целях
  goal_current_index_ = 10, тогда как §5.7 таблица «новые ключи get_status»
  требует `-1 если все 10 готовы`. Комментарий кодера признаёт расхождение,
  но записи D-0NN нет. Сценарий: M47-UI-HUD-01/M47-UI-PANELS-01 пишут ветку
  по §5.7 (`if idx < 0`) и на этом значении показывают «ЦЕЛЬ 11/10» или
  выходят за границу goal_keys. Фикс: designer/orchestrator фиксирует одно
  значение (лучше 10 — оно же в §7.4 — и поправить §5.7/таблицу), либо
  вернуть -1 и дать UI отдельное правило; в acceptance UI-задач сослаться.

[minor] src/main.cpp:1949-2006 — путь к locales/ в экспортируемой сборке
  держится на cwd/родителе cwd и на compile-time `__FILE__` (абсолютный путь
  машины сборки); третья кандидат `cwd/godot/../locales` дублирует первую.
  При запуске из другого каталога/на другой машине загрузка упадёт, но
  деградация корректная: одна строка «locales load failed» в stdout и
  ui_text вернёт ключи (acceptance §7.23 не падает). Открытый вопрос §9
  остаётся за архитектором — до релиза нужен явный путь рядом с бинарником
  и прогон экспорта.

[minor] src/main.cpp:2013-2034 — set_language("en") возвращает false, если
  таблица загружена, но файла en.json нет (например, в каталоге только ru);
  по §4.3/§7.23 отсутствующий en должен давать откат en → ключ. Сейчас
  язык остаётся ru. Край редкий (load_directory обычно содержит оба файла),
  но ветку `else if (!locale_table_.locales().empty()) return false` стоит
  снять и позволить language_="en" с откатом на ключ.

[minor] tasks/evidence/M47-LOOP-01.worktree.*.log: build снят из
  build/debug --target neon_depths, test — ctest --test-dir build/debug, а не
  командами checks (build/tasks/M47-LOOP-01); `check-godot.sh` и
  selftest_panels лежат в файле .bench.log, который не bench. rc 0 у всех,
  на закрытие не влияет, но формат/команды стоит привести к checks.

зона: ok — src/main.cpp (зона) + 3 лога evidence; контракты/схемы/UI/локали
  и тесты не тронуты.
тесты: не хватает всего поведенческого покрытия новой логики: (1)
  fresh_start_goals_all_false (§7.1); (2) difficulty_presets_0_1_2 через
  get_status (§7.12); (3) tutorial_progress 0→7 и tutorial_step=-1 при
  disable (§7.6/7.7); (4) save/load v14 round-trip, включая save между
  eval-тиками; (5) v13-файл читается как normal+tutorial вкл; (6) reject
  битого v14 (каждый перечисленный случай + несогласованная маска);
  (7) set_language("de")==false/ru↔en/ui_text-откат (§7.24/§7.23). В зоне
  задачи тестов нет — это работа M47-TEST-01 (см. actions), но до неё
  acceptance фактически подтверждён только чтением кода.
риски: (1) exported-build locales — UI покажет сырые ключи, никто не
  заметит до прогона экспорта; (2) расхождение §5.7 (-1) и §7.4 (10) уедет
  в две UI-задачи; (3) счётчики-дубликаты можно накрутить кликами, и тогда
  обучение «проходится» без постройки убежища; (4) v14-блок без теста
  reject/совместимости и без проверки байт-детерминизма двух save подряд.
```

## design

```text
[major] Цель 1 «work 25 (sc_completed_jobs)» закрывается сама в первые
  минуты: setup_work() при новом мире ставит 24 dig-заказа на вырезание
  кармана/штольни (src/main.cpp:2400-2421), жители их выполняют без участия
  игрока, и sc_completed_jobs_ доходит до 25 без единого действия. Игрок
  читает шаг обучения 1, а ему уже приходит «ЦЕЛЬ ВЫПОЛНЕНА: Раскопки» и
  строка в event_log — первая цель не учит и не служит причиной действовать.
  Альтернатива: цель 1 считать по копкам, назначенным игроком (отдельный
  счётчик завершённых игровых приказов или sc_player_digs с порогом 25), либо
  поднять порог/не считать автозаказы; это правка спеки/числа §4.1, нужна
  запись D-0NN.

[major] Шаг обучения 2 «shelter» закрывается по sc_player_builds >= 5, т.е.
  в момент разметки 5 приказов (и даже по 5 повторным кликам по одной
  клетке), до появления хотя бы одной стены. Сценарий: игрок назначает 5
  стен, шаг «Убежище» тут же сменяется на «Грядки», цель 2 shelter ещё 0/8,
  рейд с шагом 7 приходит в колонию без стен; подсказка «убежище» соврала.
  Альтернатива: закрывать шаг по sc_built_tiles >= 5 (как цель 2 — 8), а
  название/подсказку оставить про постройку; §7.6 и acceptance шага 2
  поправить новой записью D-0NN (сейчас прибито player_builds>=5).

[major] goal_current_index: §5.7 говорит -1 после 10/10, §7.4 и код — 10.
  Для игрока это ветка HUD «ЦЕЛЬ i/10»/«ДАЛЬШЕ» и панель O; две UI-задачи
  (HUD/PANELS) читают спеку вразнобой и покажут «ЦЕЛЬ 11/10» или неверный
  заголовок дальней вехи. Альтернатива: зафиксировать 10 (согласуется с
  индексами 10..13 дальних целей), поправить §5.7 и явно вписать в
  acceptance UI-задач; либо -1 и отдельное правило. Не оставлять комментарий
  в коде единственным носителем решения.

[minor] Сложность, меняющая только пять стартовых запасов (D-008), ощущается
  слабо (принятый риск, не пересматриваем). «одной кнопки» нет: цели
  линейны только в подсказке, порядок выполнения свободен, обучение не
  блокирует ввод.

[minor] В `evaluate_milestones` строка цели уходит и в event_log, и в
  set_io_message; при закрытии нескольких целей в одном тике (например,
  v13-сейв с населением 60) ai_message/журнал получат пачку строк и
  goal_notice_seq прыгнет на +N — UI-баннер покажет только последнюю.
  Приемлемо, но UI-задаче стоит трактовать рост как «показать последнюю».

нужность: высокая — без этой задачи у стартового экрана, HUD, панелей O/H и
  локали нет ни API, ни состояния; она закрывает вход в петлю и делает
  выживание/стройку/людей/производство/торговлю/оборону/рост наблюдаемыми.
игровой цикл: усиливает «высадку/старт» (язык, сложность, сид, обучение),
  «убежище», «выживание», «люди», «производство», «торговлю», «оборону» и
  «рост» через подсказки и цели; ничего не дублирует — надстройка над
  существующими ключами `get_status`, старые `milestone_*` оставлены
  алиасами. Ослабляют два места: цель 1 решается сама, шаг 2 проходит до
  постройки.
баланс: пресеты calm/normal/harsh меняют ровно (900,1000,400,150,4) /
  (600,800,300,100,8) / (400,600,200,60,12), без скрытых множителей;
  sidecar растёт на 26 байт (≤64), счётчики клампятся 1e9; пороги целей и
  шагов равны §4.1. Риск тупика обучения на 4 грядках/25 жителях остаётся
  проверяемым только прогоном 3600 тиков (M47-TEST-01 §7.25), в этой
  задаче не измерен.
фан: у игрока одна активная подсказка/цель на экране (UI-волна), решения
  остаются за ним — что строить сначала, когда звать рейд; F9 и старт дают
  выбор языка/сложности. Первая цель сейчас пассивна — это минус, но после
  правки цель 1/шаг 2 дадут понятную причину действовать.
упростить: в v14 не хранить отдельный байт tutorial_step (выводить из маски)
  либо строго валидировать его согласованность; в ensure_locales_loaded
  убрать дублирующий кандидат `cwd/godot/../locales`; строки
  `goal.<id>.title` кэшировать/собирать без аллокаций на каждый кадр (не
  обязательно, замер не показывает проблемы).
выбросить: ничего; фича нужна и соответствует D-006/D-007/D-008/D-009/D-017.
```

## verdict

`needs work`

Причина: acceptance #4 (§7.9) выполнен частично — save без предварительной
проверки целей даёт расхождение round-trip (`tutorial_step`/`goal_done` после
load отличаются), сохранённый `tutorial_step` не восстанавливается и маска не
валидируется на согласованность; кроме того, счётчики обучения считают
повторную разметку, а `goal_current_index` расходится с §5.7 без записи D-0NN.
Блокеров-падений/выхода за зону/поломки контрактов нет, но перечисленные
major'ы должны быть закрыты до закрытия задачи.

## actions

1. Починить round-trip и валидацию v14 в `src/main.cpp`: вызвать
   `evaluate_milestones()` до записи состояния в `save_demo_state()`/`save()`;
   в `load_demo_state()`/`load()` проверять согласованность
   `tutorial_enabled`/`tutorial_mask`/`tutorial_step` (enabled=0 → mask=0;
   mask — префикс done; step == first_open или 7/-1 при всех закрытых) и
   отвергать весь sidecar при любом расхождении, а не молча пересчитывать
   шаг; покрыть это headless-пробой (как `scripts/probe_m42_culture.gd`) и
   положить логи в `tasks/evidence/`.
2. Исправить счётчики и определения целей: в `designate_rect()` не
   инкрементировать `sc_player_digs_`/`sc_player_builds_` для уже
   существующего назначения (проверять `designation_at` до `add_*`), шаг 2
   обучения закрывать по `sc_built_tiles_ >= 5` (или явно переименовать шаг
   в «назначь 5 стен»), и решить через новую запись D-0NN: цель 1 «work 25»
   не должна автозакрываться от 24 стартовых копок `setup_work()`;
   зафиксировать одно значение `goal_current_index` после 10/10 (10 против
   §5.7) в спеке/DECISIONS и сослаться на него в acceptance UI-задач.
3. Оркестратору завести и запланировать `M47-TEST-01` (`tools/scenarios/m47_loop`,
   зона `tests/integration/**`, `tools/scenarios/**`) по §10 спеки: сценарий
   проверяет §7.1, §7.6–7.7, §7.9 (включая save между eval-тиками), §7.10
   (v13 + каждый corrupt v14 + несогласованная маска), §7.12 (d=0/1/2 через
   `get_status`), §7.23–7.24 (set_language/ui_text) и §7.25 (3600 тиков);
   evidence `M47-LOOP-01` переснять командами `checks` из
   `build/tasks/M47-LOOP-01` и передать задачу на повторный `critic` после
   правок.

## evidence

- `tasks/evidence/M47-LOOP-01.worktree.build.log` — rc 0; команда
  `cmake --build build/debug --target neon_depths -j 2` (не dedicated
  `build/tasks/M47-LOOP-01` из `checks.build`); `[139/141]` сборка
  `src/main.cpp`, `[140/141]` линковка `libneon_depths.template_debug.dylib`
  (есть warning ld о дублирующихся библиотеках, не ошибка).
- `tasks/evidence/M47-LOOP-01.worktree.test.log` — rc 0;
  `ctest --test-dir build/debug --output-on-failure` → 85/85 passed, 100%,
  47.84 s. Ни одна из 85 целей не покрывает новую логику `NeonDepths`
  (goals/tutorial/v14/difficulty/locale).
- `tasks/evidence/M47-LOOP-01.worktree.bench.log` — rc 0; фактически
  `bash scripts/check-godot.sh` (вывод `[neon-depths] NeonDepths ready`,
  `check-godot: ok`) и
  `godot --headless --path godot -s res://ui/selftest_panels.gd`
  (`SELFTEST OK: 306 checks passed (18 panels, 1000 residents, 60 milestones)`);
  это не bench и не проверяет `NeonDepths` (selftest_panels использует
  `FakeSim`/sample-статус).
- `git show --stat d4af774` — только `src/main.cpp` (679+/76−) и три лога
  `tasks/evidence/M47-LOOP-01.worktree.*.log`; тестов/yaml/контрактов в
  коммите нет.
- Прочитано для сверки: `src/main.cpp` (дифф + `:1940-2095`, `:2204-2421`,
  `:2424-2543`, `:2691-2742`, `:3636-3709`, `:4330-4467`, `:5855-6260`,
  `:6380-6520`, `:6825-7264`, `:7831-7887`, `:8745-8800`),
  `src/data/loc/locale_table.{hpp,cpp}`, `src/sim/work/work_system.cpp:205-324`,
  `locales/ru.json`/`en.json` (`goal.*.title`, `tutorial.*.title`,
  `hud.goal_done`), `godot/ui/selftest_panels.gd:39-99`,
  `godot/ui/{main,panels}.gd` (grep), `docs/design/m47-player-loop-goals.md`
  (§2, §4–§5, §7, §9–§10), `docs/design/DECISIONS.md` (D-006..D-009,
  D-017), `tasks/M47/{player_loop,ui_start,ui_hud,ui_panels}.yaml`.
