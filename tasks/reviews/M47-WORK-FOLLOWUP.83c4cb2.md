# Critic report — `M47-WORK-FOLLOWUP`

- task: `M47-WORK-FOLLOWUP`
- commit: `83c4cb2`
- zone: `src/sim/work/**`, `tests/sim/work/**`
- date: `2026-12-16`
- critic: `critic`

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | `tests/sim/work/test_stuck.cpp: тест retry_returns_false_when_job_removed_from_board (board.cancel(id) -> system.retry(id) == false) и проверка границы backoff` | выполнено | Добавлен `sim_work: retry returns false when job removed from board` (`test_stuck.cpp:318-360`): блокировка по таймауту, `board.cancel(id)`, `REQUIRE_FALSE(system.retry(id))`, состояние остаётся `Blocked/Unreachable`, затем `tick()` удаляет осиротевшую запись (`designation(id) == nullptr`, `job_count() == 0`, `completed_count() == 0`) — совпадает с `work_system.cpp:405-407` и `work_system.cpp:532-537`. Граница backoff (`test_stuck.cpp:362-415`): `unblock_ticks` стартует с 64, на тиках 1..63 остаётся `Blocked` с убыванием 63..1, ровно на 64-м тике переходит в `Queued` и в том же тике раздаётся (`Active`, `assignee == worker(1)`, `worker->job == id`) — совпадает с `work_system.cpp:538-547, 656-689`. ctest `sim_work` Passed (test.log). |
| 2 | `tests/sim/work/test_perf.cpp: add_dig(existing) == first_id != 0, а не только равенство с designation_at` | выполнено | `test_perf.cpp:198-221`: `first_id` запоминается на `i == 0` (`to_tile(kLive)`), затем `existing = to_tile(kLive)`, проверяются `REQUIRE(first_id != 0)`, `REQUIRE(repeated != 0)`, `REQUIRE(repeated == first_id)` и дополнительно `repeated == designation_at(...)`; `job_count` не растёт. В bench-логе 44826 assertions против 44823 до правки — +3 соответствует новым `REQUIRE` в perf-тесте, то есть лог снят с бинарника, включающего правку. |
| 3 | `bench sim_work переснят на незагруженной машине с явной пометкой build type (Debug/Release), perf не хуже бюджета` | частично | Числа в `M47-WORK-FOLLOWUP.worktree.bench.log` в бюджете и чище прошлого замера (`scale p95=0.761 ms/tick` против `1.076 ms`, `designate p95=0.0006 ms/add`, `haul p95=0.157 ms`, `100 residents p95=0.000 ms`), но явной пометки build type в логе нет: задача-каталог `build/tasks/M47-WORK-FOLLOWUP` по `scripts/configure-task.sh:23-24` конфигурируется `-DCMAKE_BUILD_TYPE=Debug`, однако в самом evidence-логе и команде это не зафиксировано, а команда — прямой запуск бинарника, не `scripts/bench.sh`. Требование «с явной пометкой build type» не закрыто. |
| 4 | `счётчик created в src/main.cpp и UI-статус Blocked/Unreachable вынесены отдельными задачами (зоны main.cpp и godot/ui/**), не в этой зоне` | частично | «Не в этой зоне» соблюдено: дифф `83c4cb2` трогает только `tests/sim/work/**` и `tasks/evidence/**` (`git show --stat`), `src/main.cpp` и `godot/ui/**` не изменены. Но отдельных задач с упоминанием счётчика `created` или статуса `Blocked/Unreachable` в `tasks/M47/*.yaml` и на доске нет: существующие `M47-UI-FOLLOWUP` (Tab/resize/перф `_compose`/кэш миникарты) и `M47-MAIN-UPKEEP` (upkeep/выпас, integration-пробы, D-020) их не покрывают. `grep` по `tasks/` находит `Blocked/Unreachable`/`created` только в `work_followup.yaml` и ревью `M46-WORK-01`. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 5 | Оба теста точно соответствуют веткам `work_system.cpp`: `retry()` возвращает `false` при отсутствии джоба на доске, не меняя `Blocked`; backoff списывается ровно за 64 тика с возвратом в `Queued` и раздачей в том же тике; повторная разметка возвращает тот же ненулевой `JobId`. |
| tests | 4 | Покрыты обе дыры из ревью `M46-WORK-01` (ветка `retry()==false` и точная граница backoff, усилена проверка повторной разметки). Мелкая шероховатость: `REQUIRE(nd::work::kUnreachableRetryTicks == 64)` жёстко связывает тест с константой; это сознательная фиксация границы, не блокер. |
| zone | 5 | Только `tests/sim/work/test_stuck.cpp`, `tests/sim/work/test_perf.cpp` и три evidence-лога `tasks/evidence/M47-WORK-FOLLOWUP.worktree.*.log`; контракты `include/contracts/sim.hpp`, схемы и `src/` не тронуты, новых зависимостей нет. |
| need | 4 | Тесты закрывают реальные пробелы ревью и защищают от регрессий `retry()`/backoff/O(1)-поиск дубля; bench переснят с лучшими числами. Но follow-up по `created` и UI-статусу не заведён отдельными задачами, хотя acceptance #4 это требует. |
| loop/balance | 5 | Механика не меняется: тесты фиксируют уже принятое поведение `Blocked/Unreachable` и повторной разметки; баланс и цикл не затронуты. |
| ux/clarity | 3 | Остаётся не назначенным в задачу видимый игроку статус `Blocked/Unreachable` и счётчик `created` в `main.cpp`: без отдельной задачи они рискуют потеряться, как уже было с follow-up из `m46-rework`. |

## code

```text
[major] tasks/M47/work_followup.yaml:20 (acceptance #4) — пункт требует, чтобы
  счётчик created в src/main.cpp и UI-статус Blocked/Unreachable были вынесены
  отдельными задачами, но таких задач нет: M47-UI-FOLLOWUP занят Tab/resize/
  _compose/кэшем миникарты, M47-MAIN-UPKEEP — upkeep/выпас и integration-пробами.
  Сценарий: обе правки из action 3 ревью M46-WORK-01 снова не имеют владельца
  и останутся долгом, как уже случилось между M46 и M47. Исправить: завести
  draft-задачи с зонами src/main.cpp и godot/ui/** (или явно сослаться на
  существующие id, если оркестратор считает их покрытыми) и обновить строку
  acceptance ссылками на id.

[major] tasks/evidence/M47-WORK-FOLLOWUP.worktree.bench.log:1-16 — числа в
  Debug-бюджете (scale 0.761 мс при 5 мс, designate 0.0006 мс/add при 0.15,
  haul 0.157 мс при 6), но acceptance #3 и action 1 прошлого ревью требуют
  явной пометки build type, а в логе её нет: команда идёт напрямую в бинарник
  task-каталога без configure, из вывода NDEBUG/Debug не виден. Сценарий:
  через месяц нельзя будет отличить Debug-замер от Release-замера и сравнить
  с прежними логами. Исправить: переснять лог с явной строкой `build type:
  Debug` (взять `CMAKE_BUILD_TYPE` из
  build/tasks/M47-WORK-FOLLOWUP/CMakeCache.txt / вывести в скрипте) либо
  через scripts/bench.sh с той же пометкой.

[minor] tasks/evidence/M47-WORK-FOLLOWUP.worktree.build.log:3-10 — команда
  evidence не содержит шага configure из checks.build и вывод `ninja: no work
  to do`; сам лог не доказывает, что бинарник собран после правок. Косвенно
  это подтверждает bench-лог: 44826 assertions против 44823 (+3 новых REQUIRE
  в test_perf.cpp). Для чистого доказательства переснять build после
  configure-task.sh/изменения файла, чтобы в логе была компиляция, а не
  `no work to do`.

[minor] tests/sim/work/test_stuck.cpp:390 — `REQUIRE(kUnreachableRetryTicks ==
  64)` дублирует значение константы в тесте; если backoff сознательно поменяют
  (например, 32/128), тест сломается дважды — и по циклу, и по этой строке.
  Достаточно оставить проверку значения как контрактной (как сейчас), но
  пометить комментарием, что 64 — ожидаемая контрактная величина, либо
  проверять только относительную границу `unblock_ticks` без магической 64.
  Вкусовщина, не блокер.

зона: ok — tests/sim/work/test_stuck.cpp, tests/sim/work/test_perf.cpp и
  tasks/evidence/M47-WORK-FOLLOWUP.worktree.*.log; src/, include/contracts/**,
  data/schema/** в диффе отсутствуют.
тесты: ok — ctest -R work: sim_work Passed (test.log); bench [perf]: 4 test
  case / 44826 assertions, rc=0, все p95 в бюджете (bench.log). Новые кейсы
  не отключают старые; test_stuck дополнен двумя самостоятельными тестами,
  test_perf усилен до `repeated == first_id != 0`.
риски: (1) Логи evidence имеют суффикс `.worktree`, хотя коммит уже
  `83c4cb2`; после пересъёмки bench лучше назвать `M47-WORK-FOLLOWUP.83c4cb2.*`.
  (2) Если отдельные задачи по created/UI не завести сейчас, это третий круг
  потери одного и того же follow-up. (3) Тест границы закрепляет 64 в коде
  теста; при изменении баланса backoff правка теста обязательна — это
  сознательно, но стоит держать в голове при следующем тюнинге.
```

## design

```text
[minor] Правка не меняет механик и игровой опыт: это тесты и evidence к уже
  принятому поведению WorkSystem плюс переснятый замер. Ценности для игрока
  напрямую нет, но она закрывает контракт качества для шага «добудь/построй»:
  без теста ветка retry()==false и граница 64 тика могут тихо сломаться при
  следующей правке WorkSystem, и игрок снова увидит «житель ушёл в стену и
  завис» или потерю приказа. Альтернатива — ничего не резать; единственное,
  что стоит довести, это вынести оставшиеся UI/created follow-up в задачи,
  чтобы обещание action 3 прошлого ревью не осталось на бумаге.

нужность: высокая — закрывает 2 из 3 пунктов action прошлого ревью по
  коду/тестам и защищает от регрессий уже исправленные баги; сама задача
  ничего лишнего в игру не добавляет.
игровой цикл: не меняет петлю; фиксирует корректность шага «добудь/построй»
  (приказ не теряется после снятия джоба и возвращается в очередь ровно по
  backoff, повторная разметка не создаёт дубль).
баланс: не затронут — только тесты и замеры.
фан: без изменений; косвенно меньше риска вернуть раздражающее поведение
  «кликнул — ничего не произошло» / «житель тупит у стены».
упростить: в диффе резать нечего — 2 теста + 3 строки REQUIRE в perf-тесте
  + evidence; всё по acceptance.
выбросить: нечего; незакрытый хвост — не код, а отсутствие отдельных задач
  по created и UI-статусу Blocked/Unreachable.
```

## verdict

`needs work`

## actions

1. Завести отдельные draft-задачи с зонами `src/main.cpp` (счётчик `created`, чтобы повторная разметка не увеличивала «создано») и `godot/ui/**` (показ `BlockReason::Unreachable`/`Blocked` в панели назначений) и обновить `tasks/M47/work_followup.yaml:20`, добавив в acceptance ссылки на их id; без этого acceptance #4 не закрыт.
2. Переснять `tasks/evidence/M47-WORK-FOLLOWUP.worktree.bench.log` с явной строкой `build type: Debug` (взять `CMAKE_BUILD_TYPE` из `build/tasks/M47-WORK-FOLLOWUP/CMakeCache.txt` или снимать через `scripts/bench.sh`) и заодно переснять build-лог после `scripts/configure-task.sh`, чтобы в нём была компиляция, а не `ninja: no work to do`; bench-лог переименовать под `M47-WORK-FOLLOWUP.83c4cb2.*`.
3. Обновить `tasks/M47/work_followup.yaml`: добавить bench-команду в `checks` (`./build/tasks/M47-WORK-FOLLOWUP/bin/sim_work_tests '[perf]'`), прописать `evidence` на три лога и `critic.report: tasks/reviews/M47-WORK-FOLLOWUP.83c4cb2.md` после пересъёмки, затем перевызвать `critic` на исправленный дифф.

## evidence

- `tasks/evidence/M47-WORK-FOLLOWUP.worktree.build.log` — `cmake --build build/tasks/M47-WORK-FOLLOWUP --target sim_work sim_work_tests -j 2`, rc=0, `ninja: no work to do` (взят как есть, перезапуск не делал; отмечено в `code`).
- `tasks/evidence/M47-WORK-FOLLOWUP.worktree.test.log` — `ctest --test-dir build/tasks/M47-WORK-FOLLOWUP -R work --output-on-failure`, rc=0, `sim_work` Passed 0.09 sec (взят из evidence, не перезапускал).
- `tasks/evidence/M47-WORK-FOLLOWUP.worktree.bench.log` — `./build/tasks/M47-WORK-FOLLOWUP/bin/sim_work_tests '[perf]'`, rc=0, `All tests passed (44826 assertions in 4 test cases)`; 100 residents p95=0.000 ms, scale 0.761 ms/tick, designate 0.0006 ms/add, haul 0.157 ms/tick — все в Debug-бюджетах; явной пометки build type в логе нет.
- `git show --stat 83c4cb2` + `git show 83c4cb2 -- tests/sim/work/test_stuck.cpp tests/sim/work/test_perf.cpp` — дифф: 2 файла тестов (+118/-4) и 3 evidence-лога; `src/`, `include/contracts/**`, `data/schema/**` отсутствуют.
- `src/sim/work/work_system.cpp:395-417, 526-559, 592-606, 656-695` — сверено поведение `retry()`, очистки осиротевшей записи, backoff и раздачи; совпадает с утверждениями новых тестов.
- `tasks/M47/*.yaml`, `tasks/board.md`, `grep` по `tasks/` — отдельных задач по счётчику `created` и UI-статусу `Blocked/Unreachable` не найдено.
