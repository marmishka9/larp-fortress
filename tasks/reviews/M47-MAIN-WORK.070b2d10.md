# Critic report — `M47-MAIN-WORK`

- task: `M47-MAIN-WORK`
- commit: `e5961f9..070b2d10` (критикуемый коммит `070b2d10`, база — `e5961f9`)
- zone: `src/main.cpp`
- date: `2026-12-17`
- critic: `critic`

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | `sc_jobs_created/sc_completed_jobs в get_status не увеличиваются при повторном add_dig/add_build существующего назначения и при возврате Unreachable в Queued` | выполнено (статически; тестом не подтверждено) | `src/main.cpp:6446-6473`: `sc_jobs_created_` растёт только при `job != 0 && is_new`, где `is_new = designation_at(kind, pos) == 0` до `add_*`; повторный клик возвращает существующий `record.job` (`work_system.cpp:219-227`) при `designation_at != 0` → `is_new == false`. Возврат `Blocked/Unreachable → Queued` идёт в `WorkSystem::tick` (`work_system.cpp:538-545`) без `JobBoard::create` и без вызова `designate_rect` → `sc_jobs_created_` не меняется. `sc_completed_jobs_` инкрементится только в `take_completion` и для не-showcase (`main.cpp:4599-4606`), возврат в очередь завершением не является. Стартовые 24 копки зовут `work_->add_dig` напрямую (`main.cpp:2478`), `sc_jobs_created_` не трогают. |
| 2 | `после отмены назначения и повторной разметки счётчик соответствует фактически созданным джобам` | выполнено (статически; отдельного теста нет) | `WorkSystem::cancel` удаляет запись из `target_slots` и снимает джоб с доски (`work_system.cpp:350-377`), затем `designate_rect` снова видит `designation_at == 0` и создаёт новый джоб → `sc_jobs_created_` = 2 для двух фактически созданных джобов. Оговорка: в демо-API `main.cpp` метода отмены назначения нет (`grep` по `main.cpp`: только `treatment_queue_.cancel`), поэтому сценарий проверяется только через `WorkSystem`/будущий UI, не через витрину. |
| 3 | `сборка/тесты зоны и integration зелёные, save v13 не ломается` | выполнено (по evidence) | `M47-MAIN-WORK.worktree.build.log`: `cmake --preset debug && cmake --build build/debug -j 2`, `src/main.cpp.o` (шаг 139) собран, `libneon_depths.template_debug.dylib` слинкован (шаг 140); по условию задачи rc=0. `M47-MAIN-WORK.worktree.test.log`: `contracts`, `sim_integration`, `sim_work` — 3/3 Passed. `M47-MAIN-WORK.worktree.alltests.log`: 85/85 Passed, включая `save` и `save_world`. Формат файлов evidence не соответствует `tasks/evidence/README.md` (см. `[major]` в `code`). |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 4 | `sc_jobs_created_`/`sc_jobs_blocked`/`sc_jobs_unreachable` логически верны и согласованы с `WorkSystem`/`JobBoard`; минусы — `sc_jobs_created_` не сохраняется и после load обнуляется при восстановленном `sc_completed_jobs_`, и `get_status` теперь сортирует все open-джобы каждый кадр. |
| tests | 2 | Ни один тест в evidence не исполняет новый C++-код: `ctest` не загружает GDExtension, а `main.cpp` в тестах не вызывается; поведенческих тестов на `sc_jobs_created`/`sc_jobs_blocked`/`sc_jobs_unreachable` нет. Логи без обязательного заголовка `rc`. |
| zone | 5 | Дифф `070b2d10`: только `src/main.cpp` (+37) и три лога в `tasks/evidence/**` (зона исполняющего проверку). `include/contracts/**`, `data/schema/**`, `src/sim/**`, `src/save/**` не тронуты, новых зависимостей нет. |
| need | 4 | Закрывает acceptance #4 `M47-WORK-FOLLOWUP` и разблокирует `M47-UI-WORKSTATUS` (ключи `sc_jobs_blocked`/`sc_jobs_unreachable` + существующий `idle_count`). Прямой игровой ценности без UI-задачи пока нет, но это корректный слой статуса. |
| loop/balance | 4 | Механика не меняется; счётчики честно разделяют игрока и showcase, блокировки не считаются выполнением. Баланс не затронут. |
| ux/clarity | 4 | Ключи понятные, но `idle_count` без префикса `sc_` рядом с `sc_jobs_*`, а `sc_jobs_blocked` смешивает `Blocked/Materials` и любые не-Unreachable `Blocked`; UI-задаче нужно точное имя ключа и разделение формулировок. |

## code

```text
[major] src/main.cpp:1812-1817, 2133, 7605-7635, 8221-8271 — sc_jobs_created_
  не сохраняется в sidecar и не восстанавливается: load_demo_state зовёт
  reset_player_progress_counters() (main.cpp:7364) и затем восстанавливает
  sc_completed_jobs_ из v14 (main.cpp:7613), а sc_jobs_created_ остаётся 0.
  Сценарий: игрок создал 10 назначений, выполнил 6, сохранился, загрузился —
  get_status отдаёт sc_jobs_created=0, sc_completed_jobs=6 (created < completed),
  цель/панель прогресса будут показывать невозможное состояние. Acceptance #3
  («save v13 не ломается») формально не нарушен (формат не менялся), поэтому не
  blocker, но нужна отдельная задача на v16-блок по D-017 (designer/architect)
  либо явно задокументировать, что счётчик сессионный.

[major] src/main.cpp:6671-6687 — get_status() вызывается каждый кадр UI
  (godot/ui/main.gd:86-95,115-128 → sim.get_status()), а новый код на каждом
  вызове делает job_board_->query(JobKind::Count, 0, JobRegion{}, open_jobs):
  локальная аллокация vector + скан ВСЕХ джобов + sort O(n log n) по
  (priority,id) + hash-lookup designation на каждый open-джоб. Сценарий: игрок
  разметил несколько прямоугольников по 512 клеток, часть заблокирована —
  тысячи open-джобов, и каждый кадр сортируются целиком, хотя значения
  меняются максимум раз в 20 тиков. Альтернатива без правки контракта:
  кешировать blocked/unreachable в полях main.cpp и пересчитывать не чаще
  раза в тик (по clock_.tick) и после designate_rect/work_->tick; либо
  добавить счётчик в WorkSystem через contract_request архитектору.

[major] tasks/evidence/M47-MAIN-WORK.worktree.*.log — логи не соответствуют
  tasks/evidence/README.md §Формат: нет обязательных task/check/command/cwd/
  date/rc, вывод не обрезан до tail 40 (build 285 строк, alltests 201), имя
  `.worktree` вместо `.070b2d10` (логи сняты уже на этом коде). Без строки
  `rc:` DoD «evidence проверок (rc + хвост вывода)» не выполнен, и
  validate-tasks --strict проверит только существование файлов. Переснять
  обёрткой из README, старые логи не редактировать.

[minor] src/main.cpp:6679-6683 — `else { ++blocked_jobs; }` считает
  Blocked-назначения с любым `BlockReason`, кроме `Unreachable` (сейчас это
  Materials, но `BlockReason::None` тоже попадёт в blocked). Лучше явно
  `blocked == BlockReason::Materials`, иначе `None` и `Unreachable` → 0.

[minor] src/main.cpp:6664-6687 + tasks/M47/ui_work_status.yaml:16 — имена
  ключей для UI: `sc_jobs_blocked`, `sc_jobs_unreachable` (с префиксом sc_),
  а `idle_count` — без него (существующий). В acceptance UI-задачи написано
  «blocked/unreachable/idle» — зафиксировать точные имена и что
  `sc_jobs_blocked` — это Blocked/Materials (стройка без камня), а не
  «недостижимо», чтобы панель не пугала игрока.

[minor] tasks/M47/main_work.yaml — не обновлён под закрытие: `state: draft`,
  нет `evidence` со списком трёх логов и нет `critic.report`; оркестратору
  дозаполнить при переводе в review/done.

[blocker] нет.

зона: ok — commit 070b2d10: src/main.cpp, tasks/evidence/M47-MAIN-WORK.*.log;
  контракты/схемы/соседние зоны не тронуты.
тесты: не хватает поведенческого теста на новые ключи и счётчики (сейчас
  evidence-прогоны main.cpp вообще не исполняют).
риски: (1) после load created=0 при непустом completed — см. [major];
  (2) per-frame query+sort в get_status на тысячах open-джобов — см. [major];
  (3) при появлении отмены назначения в UI нужно помнить, что created — это
  суммарно созданные джобы, а не число активных (долг живёт в completed).
```

## design

```text
[major] UI/статус — sc_jobs_blocked смешивает Blocked/Materials (обычная
  стройка, ждущая камень) и любой другой Blocked, а sc_jobs_unreachable
  отдельно; для игрока «застряло у стены» и «ждёт материалы» — разные сигналы.
  Не блокер этой задачи (в main.cpp разделение уже есть по Unreachable), но
  M47-UI-WORKSTATUS должен подписать их по-разному, иначе панель будет
  показывать «заблокировано» на нормальной стройке. Альтернатива: в панели
  выводить «ждут материалы» и «нет пути» отдельными строками.

нужность: высокая — это то, что разблокирует UI-задачу (игрок видит
  застрявшие назначения) и закрывает acceptance #4 follow-up по счётчику
  created; без этого панель K/правое меню не могут показать Blocked/Unreachable,
  а счётчик созданных работ нельзя сопоставить с завершёнными.
игровой цикл: усиливает шаг «добудь/построй» — игрок видит, что приказ создан
  (created), завершён (completed) или застрял (blocked/unreachable), а не
  думает, что жители тупят; новых механик и дублирования нет.
баланс: не затронут — только чтение состояния WorkSystem/JobBoard; никакие
  лимиты, стоимости и очереди не меняются.
фан: косвенно положительно: меньше «кликнул — тишина», плюс честный счёт
  созданных/завершённых работ без автонакрутки от 24 стартовых копок.
упростить: вместо query+sort всех open-джобов каждый кадр — пересчёт
  blocked/unreachable максимум раз в тик и кеш в двух int64-полях main.cpp;
  это дешевле и не требует контракта.
выбросить: нечего; в диффе только счётчик created (+2 ключа статуса).
  Отдельного кандидата на выброс нет; персистентность created — в v16.
```

## verdict

`approve`

Условия: `[blocker]` в `code`/`design` нет, acceptance выполнен по коду/evidence.
Открытые `[major]` (персистентность `sc_jobs_created` в v16, перф
`get_status` раз в кадр и формат evidence) оркестратор обязан закрыть
отдельными задачами/пересъёмкой до закрытия M47 — иначе они остаются
открытыми.

## actions

1. Tester/оркестратору завести поведенческий тест (в зоне `tests/integration/**`/`tools/scenarios/**` или `godot/ui/selftest_*` через реальный `NeonDepths`): старт → `designate_rect` 2×2 dig даёт `sc_jobs_created==4`, повторный тот же прямоугольник оставляет 4, 24 showcase-копки не двигают `sc_jobs_created/sc_completed_jobs`, `Blocked/Unreachable → Queued` по backoff не меняет оба счётчика, отмена+повторная разметка даёт +1 created, `sc_jobs_blocked`/`sc_jobs_unreachable` отражают `Blocked/Materials` и `Blocked/Unreachable`, и отдельная задача на v16-sidecar для сохранения `sc_jobs_created` по D-017 (иначе после load created=0 при completed>0).
2. Интегратору переснять evidence обёрткой из `tasks/evidence/README.md` (строки `task/check/command/cwd/date/rc` + tail 40) под именами `tasks/evidence/M47-MAIN-WORK.070b2d10.{build,test,alltests}.log`, старые `.worktree`-логи не править, и дозаполнить `tasks/M47/main_work.yaml` (`state`, `evidence`, `critic.report: tasks/reviews/M47-MAIN-WORK.070b2d10.md`).
3. Интегратору (зона `src/main.cpp`) закешировать `blocked_jobs`/`unreachable_jobs` и пересчитывать их не чаще раза в тик (по `clock_.tick`, после `work_->tick`/`designate_rect`), вместо `job_board_->query` + `sort` всех open-джобов на каждом кадре `get_status`; заодно явно считать `blocked` только при `BlockReason::Materials` и приложить в `M47-UI-WORKSTATUS` точные имена ключей (`sc_jobs_blocked`, `sc_jobs_unreachable`, `idle_count`) с разными подписями «ждут материалы»/«нет пути».

## evidence

- `tasks/evidence/M47-MAIN-WORK.worktree.build.log` — `cmake --preset debug && cmake --build build/debug -j 2`: `src/main.cpp.o` (шаг 139) и линковка `libneon_depths.template_debug.dylib` (шаг 140), по условию rc=0 (взято из evidence, перезапуск не делал; заголовок с `rc:` отсутствует — см. `[major]`).
- `tasks/evidence/M47-MAIN-WORK.worktree.test.log` — 3/3 Passed: `contracts`, `sim_integration`, `sim_work` (взято из evidence).
- `tasks/evidence/M47-MAIN-WORK.worktree.alltests.log` — 85/85 Passed, включая `save` и `save_world` (взято из evidence).
- `git show 070b2d10 --stat` — `src/main.cpp` (+37), три лога `tasks/evidence/M47-MAIN-WORK.worktree.*.log`; `git show 070b2d10 -- src/main.cpp` — поля `sc_jobs_created_`, сброс, инкремент при `job != 0 && is_new`, ключи `sc_jobs_created/sc_jobs_blocked/sc_jobs_unreachable` в `get_status`.
- `src/main.cpp:2471-2482, 4599-4606, 6441-6475, 6657-6691, 7077` — showcase-копки идут мимо `designate_rect`, `sc_completed_jobs_` считает только не-showcase завершения, `idle_count` уже отдаётся.
- `src/sim/work/work_system.cpp:217-257, 335-348, 350-377, 395-431, 518-559, 661-693` — `queue` возвращает существующий джоб, `designation_at` по `target_slots`, `cancel`/`retry`, возврат `Unreachable→Queued` без создания джоба, `designation(id)` через hash `index_of` (O(1)).
- `src/sim/jobs/job_board.cpp:258-341` — `query` возвращает только open-джобы (release делает `assignee = kNoEntity`), `Kind::Count` = все виды, `region.radius == 0` = весь мир, сортировка по (priority,id).
- `godot/ui/main.gd:86-95, 115-128` — `get_status()` вызывается каждый кадр `_refresh(false)`; `godot/ui/panels.gd:1149-1150` — панель работ читает `sc_jobs/sc_completed_jobs`; `tasks/M47/ui_work_status.yaml` — зависимость и acceptance UI.
- `src/main.cpp:7364, 7605-7635` — `load_demo_state` сбрасывает счётчики и восстанавливает только `sc_completed_jobs_` (v14).
