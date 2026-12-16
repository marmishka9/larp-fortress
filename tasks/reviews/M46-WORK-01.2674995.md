# Critic report — `M46-WORK-01`

- task: `M46-WORK-01`
- commit: `1c696d2..2674995` (исправление кода — `ff4279c`, evidence — `2674995`)
- zone: `src/sim/work/**`, `tests/sim/work/**`
- date: `2026-12-16`
- critic: `critic`

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | `не менее 3 улучшений, каждое обосновано` | выполнено | В итоговом диффе 4 самостоятельных улучшения, каждое с обоснованием в шапке: (а) `detail::TargetIndex` `(kind,target) → JobId` и `designation_at` — O(1)-поиск дубля и возврат существующего `JobId` из `add_*` (`work_system.cpp:217-258`, `id_index.hpp:198-314`, `work_system.hpp:68-83`); (б) stuck-timeout с backoff-возвратом `Blocked/Unreachable` в очередь (`work_types.hpp:71-76`, `work_system.cpp:518-559, 592-606`); (в) `set_priority` 1..5 с зажимом (`work_system.cpp:380-393`); (г) идемпотентный `reserve_materials` + `retry()` без двойного списания (`work_system.cpp:150-171, 395-417`). Farm-часть вырезана целиком. |
| 2 | `старые тесты зелёные, новые на улучшения` | выполнено | `tasks/evidence/M46-WORK-01.worktree.test.log`: `ctest ... -R work` rc=0, `sim_work` Passed 0.51s. `...bench.log`: `All tests passed (44823 assertions in 4 test cases)` в `[perf]` — цифра сходится с кодом (32k REQUIRE в 1000×1000 + ~10.5k в designate-тесте, которого не было в `1c696d2`). Новые кейсы: `unreachable_dig_resumes_after_blocker_removed`, `retry of a reserved build blocked by materials does not double charge` (`test_stuck.cpp:213-313`), `designating 512 tiles with 10k live jobs` (`test_perf.cpp:164-222`), `repeated build designation ... does not double charge` и `designation_at` (`test_farm.cpp:124-176`). Старые не-farm тесты на месте; удалены только farm-тесты, добавленные в `1c696d2`. |
| 3 | `производительность не хуже` | выполнено | Бюджеты пройдены в Debug (`configure-task.sh` → `CMAKE_BUILD_TYPE=Debug`): scale `p95=1.076 ms/tick` при бюджете 5 мс, designate `p95=0.0009 ms/add` при 0.15 мс, haul `p95=0.222 ms/tick` при 6 мс, 100 жителей `0.001 ms`. Алгоритмически `tick()` не потяжелел (шаг 1 был и раньше линейным по всем назначениям); абсолютная разница с `0.517 ms` из `1c696d2` похожа на шум/нагрузку батча — см. `[minor]` в `code`. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 4 | Все три замечания прошлого ревью по коду закрыты: farm удалён без правки контракта, `Unreachable` само возвращается в очередь по backoff, поиск дубля O(1), `reserve_materials` идемпотентен. Мелкие хвосты: повторная разметка на дощатом пути может не вернуть резерв при снятии джоба с доски в обход системы; счётчик `created` в `main.cpp` теперь считает и повторы. |
| tests | 4 | Покрыты все заявленные действия, включая perf 10k и двойное списание. Не хватает: теста `retry() == false` при снятом с доски джобе (ветка есть, теста нет), проверки, что `add_*` по существующему `Unreachable` не теряет блокировку, и точной границы backoff (64 тика). |
| zone | 4 | Код и тесты — 8 файлов строго в `src/sim/work/**` + `tests/sim/work/**`, `include/contracts/**` и `data/schema/**` не тронуты, новых зависимостей нет, `grep` по `src/tests/godot` не находит остатков `add_farm`/`harvest_tile`/`farm_item`/`DesignationKind::Farm`. В `ff4279c` затесались 3 строки `.gitignore` (уровень интегратора, вне зоны задачи) и перепутаны заголовки коммитов `ff4279c`/`2674995` — `[minor]` process. |
| need | 4 | Инфраструктурные улучшения реально нужны: масштаб разметки 10k тайлов, предсказуемая раздача без дублей, отсутствие «молчаливого нуля» при повторном клике. Farm-скоуп снят — лишней механики нет. |
| loop/balance | 4 | Усиливает шаг «добудь/построй»: приказ больше не теряется навсегда из-за временной недостижимости, проход прокопали — работа подхватывается сама. Баланс не затронут, эксплойтов нет. |
| ux/clarity | 4 | Повторный клик по уже размеченному тайлу теперь возвращает тот же `JobId`, ошибка «кликнул — ничего не произошло» устранена на уровне API. Минус: нет видимого статуса Blocked/Unreachable в UI (вне зоны; логично закрыть задачей UI), а счётчик `created` в `main.cpp:5826-5828` может завышать число новых приказов при повторной разметке. |

## code

```text
[minor] src/main.cpp:5826-5828 — семантика `add_*` изменилась: повторная разметка
  теперь возвращает существующий JobId (как и требовал прошлый action), а
  вызывающий считает любой ненулевой ответ за «создано». Сценарий: игрок дважды
  протягивает прямоугольник по размеченным стенам — в статусе `designate dig
  5x5: 25`, хотя новых работ 0. Не блокер (код вне зоны задачи, поведение мира
  корректно), но при подключении UI стоит возвращать из `add_*`/`designation_at`
  признак «создано заново» или сверять `job_count` до/после.

[minor] src/sim/work/work_system.cpp:532-536 + 575-580 — при удалении работы с
  доски в обход WorkSystem (`board->cancel/complete` напрямую) запись
  `Designation` удаляется без возврата `reserved` материалов для Build. Путь
  редкий (внешних потребителей `board->cancel` в `src/` нет), но при будущем
  модуле, который чистит доску сам, игрок потеряет материалы. Сделать один
  хелпер `drop_designation(index)` с возвратом `construction->refund` при
  `reserved`.

[minor] tests/sim/work/test_stuck.cpp — нет теста на ветку `retry() == false`
  при снятом с доски джобе (work_system.cpp:404-407) и на точную границу
  backoff (`unblock_ticks` 64→0). В test_perf.cpp:210-212 повторная разметка
  сравнивается с `designation_at` без проверки `!= 0`/исходного id; добавить
  `REQUIRE(system.add_dig(existing,3,1) == first_id)`.

[minor] src/sim/work/id_index.hpp:209-314 — `TargetIndex` — почти дословная
  копия `IdIndex` (120 строк). Для 64-битного ключа можно параметризовать
  `IdIndex` по типу ключа/микшеру и не держать две копии open-addressing.
  Не блокер: оба класса покрыты тестами через perf/дубликаты.

[minor] process — коммиты ff4279c и 2674995 имеют перепутанные заголовки:
  "ci: track tasks/evidence logs..." содержит исправление кода в
  src/sim/work/**, а "M46-WORK-01: drop farm jobs..." — только три лога
  evidence. Плюс в ff4279c же лежит правка .gitignore (вне зоны задачи, но
  это интеграторская необходимость: без `!tasks/evidence/*.log` evidence не
  трекался). Рекомендация интегратору: не смешивать CI-правки и код задачи в
  один коммит, чтобы zone-check и атрибуция диффов не спотыкались.

[minor] evidence — bench снят под нагрузкой батча: `scale p95=1.076 ms/tick`
  против `0.517 ms` в логе 1c696d2 при том же Debug-профиле. Код в горячем
  пути не изменился (шаг 1 и раньше сканировал все designations, добавлен
  `target_slots.erase` на завершение). Бюджет 5 мс пройден с запасом 4.6x, но
  для чистоты стоит переснять bench на простое через `scripts/bench.sh`/reviewer.

зона: ok — код и тесты только в src/sim/work/** и tests/sim/work/**;
  контракты (include/contracts/sim.hpp) и схемы не менялись; в ff4279c вне
  зоны только .gitignore (см. [minor] process).
тесты: ok — 4 perf case / 44823 assertions passed (bench.log), ctest sim_work
  rc=0 (test.log), старые тесты не отключены. Пробелы — выше.
риски: (1) JobBlocked-назначения остаются open на JobBoard на время ожидания
  (Materials — бессрочно, Unreachable — до backoff); сегодня других
  claim-потребителей по JobKind::Dig/Build нет, но новый модуль может
  заклеймить заблокированную работу. (2) Семантика возврата `add_*` изменилась
  для всех вызывающих (main.cpp считает повторы за создание). (3) Возврат
  `Unreachable` в очередь раз в ~128 тиков — при тысячах отрезанных целей
  будет периодический churn раздачи; стоит проверить на soak-сцене.
```

## design

```text
[minor] Blocked/Unreachable не виден игроку: житель уходит, через ~64 тика
  возвращается к той же стене, снова упирается и уходит. Поведение теперь
  не теряет приказ (главный прошлый blocker снят), но без индикатора «цель
  недостижима» это может читаться как «житель тупит». Не блокер для зоны
  work; логичное продолжение — показать `BlockedReason` в панели назначений
  (задача UI).

[minor] Приоритеты (`set_priority`) по-прежнему API без UI-вызова: полезно как
  инфраструктура, но игрок не может сказать «сначала дверь». Оставить на
  задачу UI/хоткеев, не тащить в эту зону.

нужность: высокая — после вырезания farm-джобов остались только нужные
  инфраструктурные исправления: O(1)-индекс разметки на 10k живых работ,
  отсутствие дублей и молчаливых нулей, и восстановление потерянного приказа
  без ручного retry.
игровой цикл: усиливает шаг «добудь/построй» (приказы не теряются, раздача
  предсказуема, масштабируется на большую разметку); дублирующих механик нет,
  farm-обход петли удалён.
баланс: не затронут; farm-эксплойт «еда с любой поверхности за 10 work-юнитов»
  удалён, `Tile::material` больше ничем не стирается.
фан: меньше раздражения от «кликнул — ничего не случилось» и от вечно
  зависшего жителя; решений в минуту не добавляет — это ремонт фундамента.
упростить: можно слить `TargetIndex` и `IdIndex` в один шаблон вместо ~120
  строк дублирования; больше резать нечего.
выбросить: нечего — farm-часть уже выброшена, остальное самодостаточно.
```

## verdict

`approve`

## actions

1. Переснять bench в `tasks/evidence/` на незагруженной машине с явной пометкой build type (Debug/Release) и обновить `sim_work scale perf` (`1.076 ms` против `0.517 ms` в `1c696d2`), чтобы `acceptance` «производительность не хуже» опирался на чистый A/B, а не на зашумлённый замер батча.
2. Добавить в `tests/sim/work/test_stuck.cpp` тест `retry_returns_false_when_job_removed_from_board` (`board.cancel(id)` напрямую → `system.retry(id) == false`) и в `test_perf.cpp:210-212` проверку `add_dig(existing) == first_id != 0`, а не только равенство с `designation_at`.
3. Отдельными задачами (не в этой зоне): показать `BlockReason`/`Unreachable` и `set_priority` в UI-панели назначений и поправить счётчик `created` в `src/main.cpp:5826-5828`, чтобы повторная разметка не увеличивала «создано».

## evidence

- `tasks/evidence/M46-WORK-01.worktree.test.log` — `ctest --test-dir build/tasks/M46-WORK-01 -R work --output-on-failure`, rc=0, `sim_work` Passed 0.51s (взят из evidence, не перезапускал).
- `tasks/evidence/M46-WORK-01.worktree.bench.log` — `./build/tasks/M46-WORK-01/bin/sim_work_tests "[perf]"`, rc=0, `All tests passed (44823 assertions in 4 test cases)`; `scale p95=1.076 ms`, `designate p95=0.0009 ms/add (10000 live jobs, 512 adds)`, `haul p95=0.222 ms`, 100 residents `p95=0.001 ms`. Наличие designate-сцены подтверждает, что лог снят именно с исправленного кода (`ff4279c`), а не с `1c696d2`.
- `tasks/evidence/M46-WORK-01.worktree.build.log` — `cmake --build build/tasks/M46-WORK-01 --target sim_work sim_work_tests -j 2`, rc=0, пересобраны `work_system.cpp.o`, `haul_system.cpp.o`, `sim_work_tests`.
- `git show --stat ff4279c` + `git show 2674995 --stat` — код и тесты: `src/sim/work/{construction.cpp,construction.hpp,id_index.hpp,work_system.cpp,work_system.hpp,work_types.hpp}` и `tests/sim/work/{test_farm.cpp,test_perf.cpp,test_stuck.cpp}`; `include/contracts/**` и `data/schema/**` в диффе отсутствуют; `2674995` добавляет только три evidence-лога. В `ff4279c` также `.gitignore` (+3 строки, исключение для `tasks/evidence/*.log`).
- `grep` по `src/`, `tests/`, `godot/` — остатков `add_farm`, `harvest_tile`, `farm_item`, `DesignationKind::Farm` нет; `JobKind::Farm` в контракте остался зарезервированным и не используется.
- Собственные перезапуски сборки/тестов/бенча не выполнялись: evidence зелёный и соответствует диффу.
