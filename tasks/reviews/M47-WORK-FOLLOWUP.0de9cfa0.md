# Critic report — `M47-WORK-FOLLOWUP`

- task: `M47-WORK-FOLLOWUP`
- commit: `83c4cb2..0de9cfa0` (фикс-коммит `0de9cfa0`, база — `83c4cb2`)
- zone: `src/sim/work/**`, `tests/sim/work/**`
- date: `2026-12-16`
- critic: `critic`

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | `tests/sim/work/test_stuck.cpp: тест retry_returns_false_when_job_removed_from_board (board.cancel(id) -> system.retry(id) == false) и проверка границы backoff` | выполнено | Из `83c4cb2` без изменений: `sim_work: retry returns false when job removed from board` (`test_stuck.cpp:318-360`) проверяет `board.cancel(id)` → `system.retry(id) == false`, сохранение `Blocked/Unreachable` и очистку записи следующим `tick()` (`job_count()==0`, `completed_count()==0`), совпадает с `work_system.cpp:405-407`, `532-537`. Граница (`test_stuck.cpp:362-415`): `unblock_ticks` стартует с 64, на тиках 1..63 остаётся `Blocked` с убыванием 63..1, ровно на 64-м переходит в `Queued` и в том же тике раздаётся (`Active`, `assignee == worker(1)`, `worker->job == id`), совпадает с `work_system.cpp:538-547, 656-689`. `ctest -R work`: `sim_work` Passed 0.62 sec (test.log). |
| 2 | `tests/sim/work/test_perf.cpp: add_dig(existing) == first_id != 0, а не только равенство с designation_at` | выполнено | Из `83c4cb2`: `test_perf.cpp:198-221` запоминает `first_id` на `to_tile(kLive)`, затем проверяет `first_id != 0`, `repeated != 0`, `repeated == first_id` и `repeated == designation_at(...)`; `job_count` не растёт. В фикс-коммите к этому добавлен `config=%s` в каждую perf-строку (`kBuildConfig`: `Debug` без `NDEBUG`, `Release(NDEBUG)` с `NDEBUG`); вывод в bench.log — `config=Debug`, 44826 assertions in 4 test cases (как и до правки, +3 к 44823 из-за новых REQUIRE). |
| 3 | `bench sim_work переснят на незагруженной машине с явной пометкой build type (Debug/Release), perf не хуже бюджета` | выполнено | `M47-WORK-FOLLOWUP.worktree.bench.log` переснят 21:55:04, все четыре строки содержат `config=Debug`; числа в Debug-бюджете: 100 residents `p95=0.000 ms`, scale `p95=0.634 ms/tick` (бюджет 5), designate `p95=0.0006 ms/add` (бюджет 0.15 при 10k живых), haul `p95=0.155 ms/tick` (бюджет 6). Сборка перед этим — `--clean-first` (`M47-WORK-FOLLOWUP.worktree.build.log`, 205 шагов, включая `test_perf.cpp.o` и линковку `sim_work_tests`, rc=0), так что лог снят с заново собранного бинарника. |
| 4 | `счётчик created в src/main.cpp и UI-статус Blocked/Unreachable вынесены отдельными задачами (зоны main.cpp и godot/ui/**), не в этой зоне` | выполнено | Созданы `tasks/M47/main_work.yaml` — `M47-MAIN-WORK`, owner integrator, зона `src/main.cpp`, acceptance про `sc_jobs_created`/`sc_completed_jobs` при повторном `add_dig/add_build` и возврате `Unreachable`, `parallel_safe: false` с reason; и `tasks/M47/ui_work_status.yaml` — `M47-UI-WORKSTATUS`, owner coder, зона `godot/ui/**`, acceptance про показ `blocked/unreachable/idle` из `get_status` в панели K/правом меню с проверкой в `selftest_panels.gd`, `depends_on: [M47-MAIN-WORK]`. `src/main.cpp` и `godot/ui/**` в диффе `0de9cfa0` не тронуты: тест-код только `tests/sim/work/test_perf.cpp`, остальное — `tasks/M47/*.yaml` и evidence. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 5 | `test_perf.cpp` изменён только выводом `config=%s`; форматы и аргументы `printf` во всех четырёх сценариях согласованы, `kBuildConfig` корректен для `NDEBUG`/не-`NDEBUG`. `test_stuck.cpp` из `83c4cb2` соответствует веткам `retry()`/backoff/очистки `WorkSystem`. |
| tests | 5 | Покрыты `retry()==false`, точная граница 64 тика и повторная разметка `repeated == first_id != 0`; `ctest -R work` зелёный, bench `44826 assertions` соответствует диффу. Явная пометка `config=Debug` теперь в каждой perf-строке. |
| zone | 5 | Дифф `0de9cfa0`: `tests/sim/work/test_perf.cpp` (зона задачи), `tasks/evidence/M47-WORK-FOLLOWUP.*.log` (логи проверок), `tasks/M47/main_work.yaml`, `tasks/M47/ui_work_status.yaml` (отдельные dashboard-задачи для acceptance #4). `src/`, `include/contracts/**`, `data/schema/**` не изменены, новых зависимостей нет. |
| need | 4 | Задача закрывает все 4 пункта acceptance: тесты, переснятый с пометкой конфигурации bench, и реально заведённые отдельные задачи по `created` и UI-статусу. Сама правка — инфраструктура тестов/логов, игровой ценности напрямую не добавляет, но нужна для качества review-контура. |
| loop/balance | 5 | Механика не меняется: тесты фиксируют уже принятое поведение `Blocked/Unreachable` и повторной разметки; баланс и цикл не затронуты. |
| ux/clarity | 4 | Видимый игроку статус `Blocked/Unreachable` и счётчик `created` теперь не потеряны, а имеют владельцев в `M47-UI-WORKSTATUS` (зависит от `M47-MAIN-WORK`) и `M47-MAIN-WORK`; сама реализация этих правок — вне этой задачи и будет проверяться отдельно. |

## code

```text
[minor] process — tasks/M47/work_followup.yaml всё ещё не обновлён под
  закрытие: в нём `state: draft`, нет `evidence` с тремя логами, нет
  `critic.report`, а в `checks` только build/test (bench-команда
  `./build/tasks/M47-WORK-FOLLOWUP/bin/sim_work_tests '[perf]'` отсутствует,
  хотя acceptance #3 требует bench). Не влияет на корректность тестов и
  acceptance, но оркестратору нужно дозаполнить yaml при переводе в review/done,
  иначе validate-tasks --strict / DoD не увидят эту проверку в описании задачи.

[minor] process — evidence-логи называются
  `tasks/evidence/M47-WORK-FOLLOWUP.worktree.*.log`, хотя сняты уже на
  коммите/после фикса; по `tasks/evidence/README.md` для снятого на коммите
  лога ожидается `<short-sha>`. Имена не меняем задним числом (evidence не
  редактируется), но при следующей пересъёмке лучше назвать под `0de9cfa0`
  либо зафиксировать, что `worktree` — снимок до коммита, и сослаться на него
  из yaml.

[major] нет.
[blocker] нет.

зона: ok — tests/sim/work/test_perf.cpp, tasks/evidence/M47-WORK-FOLLOWUP.*.log,
  tasks/M47/main_work.yaml, tasks/M47/ui_work_status.yaml; src/,
  include/contracts/**, data/schema/** не тронуты.
тесты: ok — build `--clean-first` rc=0 (205 шагов, пересобраны test_stuck.cpp.o,
  test_perf.cpp.o, слинкован sim_work_tests); ctest -R work: sim_work Passed
  0.62 sec, 1/1; bench: rc=0, 44826 assertions in 4 test cases, все p95 в
  Debug-бюджетах, config=Debug.
риски: (1) `kBuildConfig` определяется по `NDEBUG` — для нестандартных
  профилей (RelWithDebInfo с NDEBUG) будет печататься Release(NDEBUG), это
  ожидаемо, но в логе важно снимать вместе с CMakeCache при разборе
  расхождений. (2) M47-UI-WORKSTATUS зависит от M47-MAIN-WORK: если
  M47-MAIN-WORK не отдаст ключи blocked/unreachable/idle в get_status,
  UI-задача заблокируется — это зафиксировано depends_on, отдельного действия
  не требует. (3) именование evidence `.worktree` при коммите — косметика
  процесса, см. [minor].
```

## design

```text
[minor] Правка не меняет механик и игровой опыт: это усиление тестов,
  явная пометка build config в perf-выводе и заведение двух follow-up-задач.
  Польза для игрока — косвенная: тесты держат шаг «добудь/построй» от
  регрессий (`retry()` после снятия джоба, возврат по backoff 64 тика,
  отсутствие дублей при повторной разметке), а UI-статус Blocked/Unreachable
  и счётчик created теперь имеют отдельных владельцев, а не теряются между
  батчами. Альтернатива (ничего не резать) здесь правильная; дальнейшая работа
  идёт в M47-MAIN-WORK и M47-UI-WORKSTATUS.

нужность: высокая — закрывает все 4 acceptance-пункта follow-up и долг
  action 3 ревью M46-WORK-01 по заведению задач; лишней механики не вводит.
игровой цикл: не меняет петлю; фиксирует корректность шага «добудь/построй»
  и назначает задаче UI показать игроку причину «застрявшего» назначения.
баланс: не затронут — только тесты, evidence и draft-задачи.
фан: без изменений; косвенно снижает риск возврата раздражающего «кликнул —
  ничего не произошло» / «житель тупит у стены».
упростить: в диффе резать нечего — вывод config в четырёх строках printf,
  два yaml-файла задач и переснятые логи.
выбросить: нечего; всё соответствует acceptance, дальнейшие правки — в
  отдельных задачах M47-MAIN-WORK/M47-UI-WORKSTATUS.
```

## verdict

`approve`

## actions

1. Оркестратору обновить `tasks/M47/work_followup.yaml`: добавить в `checks` bench-команду `./build/tasks/M47-WORK-FOLLOWUP/bin/sim_work_tests '[perf]'`, прописать `evidence` на три лога `M47-WORK-FOLLOWUP.worktree.{build,test,bench}.log`, `critic.report: tasks/reviews/M47-WORK-FOLLOWUP.0de9cfa0.md` и перевести `state` в `review` (затем `done` после `validate-tasks --strict`).
2. Интегратору этот же фикс-коммит `0de9cfa0` учитывать вместе с `83c4cb2` при атрибуции M47-WORK-FOLLOWUP; при следующей пересъёмке логов назвать их `M47-WORK-FOLLOWUP.0de9cfa0.*` по `tasks/evidence/README.md`, старые `.worktree`-логи не переписывать.
3. В следующий батч взять `M47-MAIN-WORK` (`src/main.cpp`, счётчик `created` и статусы Blocked/Unreachable в `get_status`) и после неё `M47-UI-WORKSTATUS` (`godot/ui/**`, показ blocked/unreachable/idle в панели K/правом меню) — они уже заведены с зонами и acceptance; в M47-WORK-FOLLOWUP их код не тащить.

## evidence

- `tasks/evidence/M47-WORK-FOLLOWUP.worktree.build.log` — `cmake --build build/tasks/M47-WORK-FOLLOWUP --target sim_work sim_work_tests --clean-first -j 2`, rc=0, 205 шагов: пересобраны `test_stuck.cpp.o`, `test_perf.cpp.o`, слинкован `sim_work_tests` (взят из evidence, перезапуск не делал).
- `tasks/evidence/M47-WORK-FOLLOWUP.worktree.test.log` — `ctest --test-dir build/tasks/M47-WORK-FOLLOWUP -R work --output-on-failure`, rc=0, `sim_work` Passed 0.62 sec, 1/1 (взят из evidence).
- `tasks/evidence/M47-WORK-FOLLOWUP.worktree.bench.log` — `./build/tasks/M47-WORK-FOLLOWUP/bin/sim_work_tests '[perf]'`, rc=0, `All tests passed (44826 assertions in 4 test cases)`; все четыре строки `config=Debug`: 100 residents p95=0.000 ms, scale 0.634 ms/tick, designate 0.0006 ms/add, haul 0.155 ms/tick.
- `git show --stat 0de9cfa0` + `git show 0de9cfa0 -- tests/sim/work/test_perf.cpp` — дифф: `tasks/M47/main_work.yaml` (+22), `tasks/M47/ui_work_status.yaml` (+20), три evidence-лога, `tests/sim/work/test_perf.cpp` (+15/-10, только вывод `config=%s` и `kBuildConfig`).
- `tasks/M47/main_work.yaml`, `tasks/M47/ui_work_status.yaml` — отдельные draft-задачи с зонами `src/main.cpp` и `godot/ui/**`, acceptance про счётчик `created`/статусы `Blocked/Unreachable` и показ в панели K/правом меню.
- `src/sim/work/work_system.cpp:395-417, 526-559, 592-606, 656-695` — сверено поведение `retry()`, очистки осиротевшей записи, backoff и раздачи (без изменений с прошлого ревью); собственных перезапусков сборки/тестов/бенча не выполнял.
