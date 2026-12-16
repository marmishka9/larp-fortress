# Critic report — `M47-LOOP-01`

- task: `M47-LOOP-01`
- commit: `d4af774b..e5961f91` (`e5961f91a9aa89d83d6c4bd00373ecc947f7c290`)
- zone: `["src/main.cpp"]`
- date: `2026-12-16`
- critic: `critic`

По сравнению с первым ревью (`tasks/reviews/M47-LOOP-01.d4af774b.md`) в коммите
`e5961f91` изменены `src/main.cpp` (178 строк диффа) и три лога
`tasks/evidence/M47-LOOP-01.worktree.*.log`; тесты/контракты/UI/локали в этом
коммите не трогались. В базе уже лежат `M47-MAIN-BALANCE` (sidecar v15),
`M47-UI-START-01`, `M47-UI-HUD-01`, `M47-UI-PANELS-01` — проверка учитывает
их взаимодействие с v14/v15 и `goal_current_index`. Evidence взято из логов
(`build` rc 0, `test` 85/85 rc 0, `bench` check-godot ok + selftest_panels 409
checks rc 0), заново ничего не перезапускалось.

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | §7.1: на свежем старте (normal, seed 20261213) goal_done — 14 false, goal_progress[0..9] ниже goal_target, sc_milestones_done == 0, goal_current_index == 0; ни одна цель не выполнена на тике 0 | выполнено (статически; отдельным тестом не подтверждено) | `reset_extra_systems()` по-прежнему сбрасывает счётчики/tutorial/цели после `setup_family`/очистки `farms_` и зовёт `evaluate_milestones()` (`src/main.cpp:3704-3708`); `trade_days_=0` в `setup_trade()` (`:3549`); живая популяция 20. Новое: стартовые 24 копки `setup_work()` запоминаются в `showcase_job_ids_` (`:2466-2476`) и исключаются из `sc_completed_jobs_`/цели `work` при завершении (`:4591-4610`), поэтому `sc_completed_jobs_=0` на старте и цель 1 больше не автозакрывается от копок витрины. |
| 2 | §7.2: порядок и пороги 10 основных целей: work 25 (sc_completed_jobs), shelter 8 (sc_built_tiles), farm 4 (sc_farms), pop25 25 (sc_population), bars 10 (sc_stock_bars), trade 3 (trade_days), families 3 (sc_families), raid 1 (sc_raid_survived), pop50 50, pop100 100; goal_keys/progress/target/done — массивы длины 14, tutorial_* — длины 7 | выполнено | `kGoalKeys`/`kGoalTargets` (`:748-778`), `kGoalKeys` 14, `kTutorialKeys`/`kTutorialTargets` 7 (`:779-792`), `values[]` (`:2509-2524`), `get_status` (`:6441-6501`) не менялись с прошлого ревью и совпадают с §7.2/§4.1; 14 `goal.*.title` и 7 `tutorial.*.title` есть в `locales/ru.json`/`en.json`. `sc_completed_jobs` теперь считает завершения без 24 showcase-копок — это согласовано с целью `work` (`goal_progress[work] = sc_completed_jobs_`). |
| 3 | §7.3: цели проверяются не реже раза в 20 тиков и сразу после start_new_game/load; при выполнении goal_done[i]=true, goal_progress[i]>=goal_target[i], goal_current_index сдвигается на следующую невыполненную, goal_notice_seq растёт на 1, в event_log добавляется строка цели на активном языке | выполнено (с оговоркой) | Проверка в конце `advance_clock()` при `clock_.tick % 20 == 0` (`:4461-4466`) и после `start_new_game` (`reset_extra_systems` → `evaluate_milestones`); при выполнении — `done=true`, `progress=max(values,target)`, `++goal_notice_seq_`, локализованная строка через `hud.goal_done`+`goal.<id>.title` в `event_log`/`io` (`:2525-2544`). Оговорка: для v14/v15 `load()` теперь не зовёт `evaluate_milestones()`, а только `refresh_progress_arrays()` (`:7604-7611`) — порог, пересечённый между 20-тиковыми проверками до save, после load закроется на ближайшей проверке (≤20 тиков), а не в момент load; это сознательный размен ради §7.9 (см. `minor`). Для v1–v13 load проверяет сразу. |
| 4 | §7.9: save/load round-trip по D-017 сохраняет goal_done[14], tutorial_enabled, tutorial_step, tutorial_done, difficulty и счётчики player_digs/player_builds/built_tiles/completed_jobs; после load sc_milestones_done, goal_current_index и tutorial_step те же; sidecar v1–v13 читаются без ошибок, битый блок отвергает sidecar | выполнено (статически; round-trip/reject тестом не подтверждены) | (а) round-trip: v14/v15 `load()` восстанавливает `goal_done_`, `tutorial_done_`, `tutorial_step_` из файла и вызывает `refresh_progress_arrays()` вместо `evaluate_milestones()` (`:7568-7608`, `:2608-2664`) — `goal_done`/`tutorial_step`/`goal_current_index`/`sc_milestones_done` не меняются от load, save состояние не мутирует; (б) `tutorial_step` теперь сохраняется в `loaded_m47_tutorial_step_` (`:9181-9182`) и восстанавливается как есть (`:7580`); (в) строгая валидация D-017 (`:9146-9162`): `enabled=0` → `mask=0, step=7`; `enabled=1, step 0..6` → `mask == (1<<step)-1`; `enabled=1, step 7` → `mask == 0x7F`, плюс прежние проверки старших битов/`difficulty`/счётчиков `>1e9`/обрезки; (г) v1–v13 по-прежнему доходят до ранней ветки `< kDemoStateVersionM47` (`:9110-9113`), `load()` для них ставит normal/обучение вкл и `evaluate_milestones()` пересчитывает; v15 (M47-MAIN-BALANCE) читает v14-блок тем же путём, `loaded_m47_valid_` true. Оговорка: поведенческого теста round-trip/v13/corrupt-v14 в evidence нет. |
| 5 | §7.12: сложности calm/normal/harsh задают старт (food, water, stone, wood, raiders) = (900,1000,400,150,4) / (600,800,300,100,8) / (400,600,200,60,12); проверяется через get_status (sc_food, sc_water, sc_stone, sc_wood, sc_raiders) сразу после start_new_game(seed, d) для d=0,1,2; start_demo(seed) = normal, обучение вкл, без паузы | выполнено (статически; полный прогон d=0,1,2 не приложен) | `kDifficultyPresets` (`:795-800`) без изменений; `start_new_game` ставит `difficulty_index_` до `start_demo_impl` (`:2090-2095`), `place_raiders`/`setup_stockpile`/`reset_extra_systems` берут пресет; `get_status` отдаёт `sc_food`/`sc_water` (запас, `:6679-6680`), `sc_stone`/`sc_wood` (`:6391-6392`), `sc_raiders` (`:6518`), `difficulty`/`difficulty_index` (`:6494-6495`). Косвенно подтверждено `godot/ui/selftest_start.gd:490-571` (реальный `NeonDepths` через `main.gd`: calm → `difficulty_index=0`, harsh → `2`, `tutorial_step=0`/`-1`), но полной матрицы 5 значений для d=0,1,2 в evidence нет. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | `4` | Все четыре замечания прошлого ревью закрыты кодом: round-trip больше не «догоняет» цели при load, `tutorial_step` восстанавливается и строго валидируется (D-017), повторная разметка не накручивает `sc_player_digs/builds`, 24 стартовые копки исключены из `sc_completed_jobs`/цели work; плюс убран дублирующий путь локали. Остались мелочи: v14/v15 load не проверяет цели сразу (≤20 тиков ожидания), `D-024` в комментарии не существует, прогресс может показать `p>=t` при `done=false` до проверки. |
| tests | `3` | Evidence зелёный (build rc 0; ctest 85/85; check-godot ok + selftest_panels 409 checks rc 0) и в дереве уже есть `selftest_start.gd`, пробегающий реальный `NeonDepths` на calm/harsh/обучении, но ни один лог `M47-LOOP-01` не проверяет цели 10+4 и их прогресс, шаги обучения 0→7, save/load round-trip v14 (включая save между eval-тиками), чтение v13, reject битого v14, `ui_text`/fallback и полную матрицу d=0,1,2; `ctest` main.cpp не покрывает, `selftest_panels` — на sample-статусе. Задачи `M47-TEST-01` (`tools/scenarios/m47_loop`) в `tasks/` всё ещё нет. Логи сняты из `build/debug`, а не из `checks` (`build/tasks/M47-LOOP-01`). |
| zone | `5` | Изменены только `src/main.cpp` (зона задачи) и три лога `tasks/evidence/M47-LOOP-01.*`; контракты/схемы/UI/локали/тесты не тронуты, новых зависимостей нет. |
| need | `5` | Фундамент M47: без него не работают стартовый экран, HUD, панели O/H и ru/en; теперь цель 1 не закрывается сама и шаг обучения не накручивается повторными кликами. |
| loop/balance | `4` | Пресеты меняют ровно 5 стартовых значений (D-008), пороги целей/шагов = §4.1; цель «work 25» теперь требует работы игрока (стартовые 24 копки витрины исключены). Шаг 2 обучения по-прежнему закрывается по 5 назначенным (уже разным) клеткам, а не по построенным — соответствует §7.6, но подсказка «Убежище» опережает факт постройки (minor). |
| ux/clarity | `4` | `goal_notice_seq`, локализованный `event_log`, `ui_text`/fallback `en → ключ`, `set_language("en")` без `en.json` и `get_status` §5.7 работают; UI-задачи уже читают `goal_current_index == 10` (`selftest_hud.gd:415`, `panels.gd:1425-1444`). Осталась документационная нестыковка: §5.7 спеки всё ещё говорит `-1`, а комментарий в коде ссылается на несуществующую запись `D-024`. |

## code

```text
[major] tasks/evidence/M47-LOOP-01.* + tasks/M47/ — поведенческое покрытие
  новой логики по-прежнему нулевое и не заведена задача-исполнитель:
  ctest 85/85 и selftest_panels (409 проверок, sample-статус/FakeSim) не
  создают реальный NeonDepths; selftest_start.gd из M47-UI-START-01 трогает
  только calm/harsh, tutorial_step и get_language. Ни цели 10+4 (§7.1–7.3),
  ни прогресс шагов 0→7, ни round-trip v14/v15 (в т.ч. save между
  eval-тиками), ни чтение v13, ни reject битого v14 (включая новую строгую
  проверку маски/шага), ни ui_text-откат, ни полная матрица d=0,1,2 (5
  значений) нигде не проверяются. В `tasks/` нет `M47-TEST-01`/`m47_loop`
  (спека §10, волна 3). Это не ломает игру, но без отдельной tester-задачи
  acceptance подтверждён только чтением кода; оркестратор обязан завести
  и закрыть `M47-TEST-01` до закрытия M47 (см. actions 1).

[minor] src/main.cpp:2551-2552 — комментарий ссылается на «doc-fix D-024»,
  которого в docs/design/DECISIONS.md нет (журнал заканчивается D-023), а
  таблица §5.7 спеки (`docs/design/m47-player-loop-goals.md:278`) всё ещё
  требует `-1 если все 10 готовы`, хотя код/§7.4/UI используют 10
  (`selftest_hud.gd:415`, `panels.gd:1425-1444`). Сейчас все три места
  согласованы на 10, кроме текста спеки и висячей ссылки — designer'у нужно
  выпустить D-024 либо поправить §5.7 и ссылку, иначе следующий ревьюер
  снова откроет это как противоречие.

[minor] src/main.cpp:7604-7611 — для v14/v15 load() больше не вызывает
  evaluate_milestones(), только refresh_progress_arrays(): §7.3 буквально
  говорит «цели проверяются ... сразу после ... load». Сценарий: игрок
  завершил 25-ю работу на тике, не кратном 20 (условие выполнено,
  goal_done=false), сохранился и загрузился — после load цель остаётся
  незакрытой до следующей 20-тиковой проверки (≤20 тиков, в паузе на
  загрузке — до первого tick). Round-trip §7.9 при этом соблюдён. Чистое
  решение, закрывающее оба пункта: вызывать evaluate_milestones() перед
  записью в save_demo_state()/save() (состояние в файле уже актуально), а
  refresh_progress_arrays() в load оставить как страховку.

[minor] src/main.cpp:2608-2664 — refresh_progress_arrays() пересчитывает
  progress по текущим значениям: если до save условие цели было выполнено,
  но 20-тиковая проверка ещё не наступила (goal_done=false), после load
  получим goal_progress >= goal_target при goal_done=false и
  goal_current_index на этой цели. Это не нарушает acceptance §7.9 (там
  перечислены done/step/index), но UI (панель/HUD) не должен считать
  «p >= t» признаком выполнения; на ближайшей проверке всё сойдётся.
  Аналогично tutorial_progress может обогнать tutorial_done.

[minor] src/main.cpp:6430-6465 — шаг 2 обучения по-прежнему закрывается по
  sc_player_builds_ (5 новых различных назначений Build/Door/Floor/Ramp), а
  не по построенным клеткам: дубликат по одной клетке теперь не считается
  (is_new через designation_at до add_*), это главное — исправлено; но
  игрок может поставить 5 приказов на разные клетки и закрыть «Убежище»
  до появления первой стены (цель shelter ещё 0/8). Это соответствует
  §7.6 (player_builds>=5), поэтому не блокер; при следующей правке спеки
  стоит либо закрывать шаг по sc_built_tiles>=5, либо назвать шаг «назначь 5
  клеток» — отдельной записью D-0NN.

[minor] tasks/evidence/M47-LOOP-01.worktree.{build,test,bench}.log — снова
  сняты из build/debug (не из `build/tasks/M47-LOOP-01` как в checks), а
  check-godot.sh и selftest_panels записаны в файл с именем `.bench.log`
  (bench-проверки в задаче нет). rc 0 у всех, на закрытие не влияет; в
  `M47-TEST-01` стоит снимать ровно командами checks и в dedicated build.

зона: ok — src/main.cpp (зона задачи) + 3 лога evidence; контракты, схемы,
  тесты, UI и локали не тронуты.
тесты: главный долг — поведенческий сценарий M47-TEST-01 (см. major и
  actions): fresh start arrays; difficulty d=0/1/2 все 5 ключей; tutorial
  0→7 и step=-1 при disable; save между eval-тиками → round-trip; v13
  читается как normal+tutorial вкл; reject v14 (старшие биты, step>7,
  difficulty>2, счётчик>1e9, несогласованная маска/шаг, обрезка); showcase
  копки не двигают sc_completed_jobs; set_language("de")==false,
  ru↔en, ui_text-откат; 3600 тиков normal.
риски: (1) exported-build locales по-прежнему держится на cwd/__FILE__
  (открытый вопрос §9; деградация безопасная — ключи и одна ошибка в
  stdout, но нечитаемый UI; нужен прогон экспорта); (2) без M47-TEST-01
  регрессии в целях/обучении/v14 легко вернутся незамеченными; (3) висячая
  ссылка D-024 и `-1` в §5.7 могут снова разойтись с UI-задачами, если
  designer не закроет doc-fix; (4) v14/v15 load без evaluate: в паузе
  (загрузка до первого tick) цель, «созревшая» между проверками,
  останется незакрытой до первого тика — желательно evaluate перед save.
```

## design

```text
[minor] Шаг 2 обучения «shelter» закрывается по назначению 5 разных клеток,
  а не по постройке: игрок может разметить 5 стен, шаг сменится на «Грядки»,
  а цель shelter всё ещё 0/8 и стен нет. Соответствует принятому §7.6
  (player_builds>=5), поэтому не пересматриваю как blocker; после
  исправления дубликатов эксплойт «5 кликов по одной клетке» закрыт.
  Альтернатива на следующий этап: закрывать шаг по sc_built_tiles>=5
  (согласовано с целью shelter 8) и/или переименовать шаг в «назначь 5
  клеток» записью D-0NN.

[minor] Цель 1 «work 25» теперь честная: стартовые 24 копки витрины
  (setup_work) исключены через showcase_job_ids_, и sc_completed_jobs_ не
  растёт без приказов игрока. Побочный эффект: если игрок размечает копку
  на клетке, уже входящей в стартовую витрину, это не new-приказ (is_new
  false) и не считается — мелочь, не мешает цели 25.

[minor] goal_current_index = 10 после 10/10 (а не -1 из таблицы §5.7) —
  правильное решение для UI (индексы 10..13 указывают на дальние вехи, HUD
  и панель O уже так и читают), но оно должно быть закреплено записью D-024
  и правкой §5.7/§7.6, иначе спека и код снова разойдутся.

[minor] Сложность меняет только пять стартовых запасов (D-008, принятый
  риск слабой ощутимости) — не пересматриваем. «одной кнопки» нет: порядок
  целей свободный, обучение не блокирует ввод, рейд — решение игрока.

нужность: высокая — без этой задачи не работают экран старта, HUD, панели
  O/H, ru/en и пресеты сложности; четыре замечания прошлого ревью закрыты,
  и петля теперь ведёт игрока честно (цель 1 не автозакрывается).
игровой цикл: усиливает «высадку/старт», «убежище», «выживание», «людей»,
  «производство», «торговлю», «оборону», «рост»; цель 1 привязана к работе
  игрока, шаги обучения — к его действиям; дублирования с существующими
  панелями нет (надстройка над ключами get_status, milestone_* — алиасы).
баланс: пресеты (900,1000,400,150,4)/(600,800,300,100,8)/(400,600,200,60,12)
  без скрытых множителей; v14-блок 26 байт в конец (v15 поверх — 16 байт
  fresh/stored, суммарно ≤64 к v13); счётчики клампятся 1e9; пороги §4.1.
  Риск застревания обучения на 4 грядках/25 жителях всё ещё ждёт прогона
  3600 тиков в M47-TEST-01.
фан: одна активная подсказка/цель (UI), решения за игроком; F9 и старт дают
  выбор языка/сложности; после исправления цель 1 и шаги обучения отвечают
  на «зачем действовать», а не закрываются сами.
упростить: в v14 можно было бы не хранить отдельный байт tutorial_step
  (выводить из маски), но раз он сохраняется и строго валидируется —
  оставить; строки `goal.<id>.title` в get_status собираются каждый кадр,
  при желании закешировать (замеров проблемы нет).
выбросить: ничего; фича нужна и соответствует D-006..D-009/D-017.
```

## verdict

`approve`

Условие: в `code`/`design` нет `blocker`, acceptance §7.1–§7.12 выполнен по
диффу; `[major]` (отсутствие поведенческого теста и задачи `M47-TEST-01`)
оркестратор обязан закрыть отдельной tester-задачей (`tools/scenarios/m47_loop`,
зона `tests/integration/**` + `tools/scenarios/**`) **до** закрытия M47 —
без неё major остаётся открытым. Остальные замечания — minor (D-024/§5.7,
оценка перед save, шаг 2 обучения, формат evidence).

## actions

1. Оркестратору завести и запланировать `M47-TEST-01` по §10 спеки
   (`tools/scenarios/m47_loop`, зона `tests/integration/**` +
   `tools/scenarios/**`): сценарий обязан проверить §7.1 (14 целей false на
   тике 0), §7.2 (пороги/массивы 14 и 7, showcase-копки не двигают
   `sc_completed_jobs`), §7.3 (рост и `goal_notice_seq`/event_log через 20
   тиков), §7.6–7.7 (шаги 0→7, `set_tutorial_enabled(false)`), §7.9 (save
   между eval-тиками → round-trip `goal_done/tutorial_step/current_index`;
   v13 читается как normal+обучение вкл; reject v14 на каждом мусорном поле
   и на несогласованной маске/шаге), §7.10–7.12 (d=0/1/2 — все пять
   значений `sc_food/sc_water/sc_stone/sc_wood/sc_raiders`, `start_demo` =
   normal/обучение/без паузы), §7.23–7.24 (`set_language("de")==false`,
   ru↔en, `ui_text`-откат при отсутствии ключа/каталога) и §7.25 (3600
   тиков); запуск через `scripts/check-godot.sh`.
2. Designer/оркестратору закрыть doc-fix: выпустить запись `D-024`
   (`goal_current_index == 10` после 10/10; §5.7 «-1» устарела; UI читает
   10) и поправить `docs/design/m47-player-loop-goals.md:278` (и §7.6 про
   шаг 2 — «назначено 5 клеток» или перевести на `sc_built_tiles>=5`
   отдельной записью), либо убрать висячую ссылку «doc-fix D-024» из
   `src/main.cpp:2552`; синхронизировать acceptance UI-задач (уже на 10).
3. Доработать (не блокер, можно отдельной правкой `src/main.cpp` до/после
   закрытия): вызывать `evaluate_milestones()` перед записью в
   `save_demo_state()`/`save()` — тогда §7.3 «сразу после load» выполняется
   без 20-тикового лага, а `refresh_progress_arrays()` остаётся страховкой
   round-trip; переснять evidence `M47-LOOP-01` командами `checks` из
   `build/tasks/M47-LOOP-01` (и не называть лог check-godot/selftest
   `bench`, если bench-проверки в задаче нет).

## evidence

- `tasks/evidence/M47-LOOP-01.worktree.build.log` — rc 0 (2026-12-16
  23:06:23), команда `cmake --build build/debug --target neon_depths -j 2`;
  `[139/141]` `src/main.cpp.o`, `[140/141]` линковка
  `libneon_depths.template_debug.dylib`; warning ld о дублирующихся
  библиотеках не ошибка. Команда не из `checks` (`build/tasks/M47-LOOP-01`).
- `tasks/evidence/M47-LOOP-01.worktree.test.log` — rc 0 (23:07:08),
  `ctest --test-dir build/debug --output-on-failure` → 85/85 passed, 100%,
  45.54 s; ни одна цель не создаёт `NeonDepths` и не проверяет новую логику.
- `tasks/evidence/M47-LOOP-01.worktree.bench.log` — rc 0 (23:07:54),
  фактически `bash scripts/check-godot.sh` (`NeonDepths ready`,
  `check-godot: ok`) и `godot --headless --path godot -s
  res://ui/selftest_panels.gd` → `SELFTEST OK: 409 checks passed (18
  panels, 1000 residents, 60 milestones)`; это не bench и не проверка
  `NeonDepths` (selftest_panels на sample-статусе).
- `git show --stat e5961f91` — `src/main.cpp` (+178 суммарно с логами) и три
  лога `tasks/evidence/M47-LOOP-01.worktree.*.log`; тестов/контрактов/yaml
  в коммите нет. В базе до фикса: `M47-MAIN-BALANCE` (v15), `M47-UI-START-01`
  (`selftest_start.gd`), `M47-UI-HUD-01`, `M47-UI-PANELS-01` (`panels.gd`,
  `selftest_panels.gd`).
- Прочитано: `src/main.cpp` (дифф `e5961f91`; `:1510-1516`, `:1808-1815`,
  `:1914-1985`, `:2007-2110`, `:2434-2478`, `:2500-2664`, `:3690-3710`,
  `:4460-4612`, `:6420-6475`, `:7555-7630`, `:8160-8240`, `:8300-8340`,
  `:9100-9220`), `src/sim/work/work_system.cpp:205-324`,
  `src/data/loc/locale_table.{hpp,cpp}`, `locales/ru.json`/`en.json`
  (`goal.*.title`, `tutorial.*.title`, `hud.goal_done`),
  `godot/ui/selftest_panels.gd:39-99,195-215`,
  `godot/ui/selftest_start.gd:490-580`, `godot/ui/selftest_hud.gd:260-420`,
  `godot/ui/panels.gd:1395-1469`, `godot/ui/ascii_view.gd:1350-1370`,
  `docs/design/m47-player-loop-goals.md` (§2, §4–§5, §7, §10),
  `docs/design/DECISIONS.md` (D-006..D-009, D-017, журнал до D-023),
  `tasks/M47/{player_loop,ui_start,ui_hud,ui_panels}.yaml`,
  `tasks/reviews/M47-LOOP-01.d4af774b.md`.
